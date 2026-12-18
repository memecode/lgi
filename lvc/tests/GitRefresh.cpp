#include "../src/Lvc.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <stdexcept>

#define CHECK(condition) \
	do { if (!(condition)) { \
		std::fprintf(stderr, "Line %d: %s\n", __LINE__, #condition); \
		return false; \
	} } while (false)

static LString Git(const std::filesystem::path &repo, const char *args)
{
	LSubProcess process("git", args);
	process.SetInitFolder(repo.string().c_str());
	LStringPipe output;
	if (!process.Start() || process.Communicate(&output) != 0)
		throw std::runtime_error(std::string("git ") + args + " failed");
	return output.NewLStr().Strip();
}

struct TestRepo
{
	std::filesystem::path Path;
	LString Old, Head;

	TestRepo()
	{
		auto id = std::chrono::steady_clock::now().time_since_epoch().count();
		Path = std::filesystem::temp_directory_path() / ("lvc-git-refresh-" + std::to_string(id));
		if (!std::filesystem::create_directory(Path))
			throw std::runtime_error("Cannot create test repository");
	}

	~TestRepo()
	{
		std::error_code error;
		std::filesystem::remove_all(Path, error);
		if (error)
			std::fprintf(stderr, "Cannot remove test repository: %s\n", error.message().c_str());
	}

	void Init()
	{
		Git(Path, "init -b main");
		Git(Path, "config user.name Test");
		Git(Path, "config user.email test@example.invalid");
		Git(Path, "-c commit.gpgsign=false commit --allow-empty -m old");
		Old = Git(Path, "rev-parse HEAD");
		Git(Path, "-c commit.gpgsign=false commit --allow-empty -m head");
		Head = Git(Path, "rev-parse HEAD");
		MoveRemote(Old);
	}

	void MoveRemote(LString hash)
	{
		Git(Path, LString::Fmt("update-ref refs/remotes/origin/main %s", hash.Get()));
	}

	LString Uri()
	{
		LUri uri;
		uri.SetFile((Path.string() + "/").c_str());
		return uri.ToString();
	}
};

class RecordingList : public LList
{
public:
	int Refreshes = 0;
	RecordingList() : LList(3) {}
	void UpdateAllItems() override
	{
		Refreshes++;
		LList::UpdateAllItems();
	}
};

class TestFolder : public VcFolder
{
public:
	TestFolder(AppPriv *app, TestRepo &repo) : VcFolder(app, repo.Uri())
	{
		app->Tree->Insert(this);
		CurrentCommit = repo.Head;
	}

	bool Drain()
	{
		auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
		while (Cmds.Length() && std::chrono::steady_clock::now() < deadline)
		{
			OnPulse();
			LSleep(1);
		}
		return Cmds.Length() == 0;
	}

	void LoadBranches(LString output)
	{
		IsBranches = StatusActive;
		ParseBranches(0, output, nullptr);
	}
	void FailBranches() { ParseBranches(1, "branch query failed", nullptr); }
	void BeginOldQuery() { IsBranches = StatusActive; }
	bool Pending() const { return GitRefsRefreshPending; }
	size_t Commands() const { return Cmds.Length(); }
	LString Names(LString hash) { return GetGitNames(hash); }
	bool Dirty() const { return CommitListDirty; }
	bool HasHead() const { return !CurrentCommit.IsEmpty(); }
	LString Head() { return CurrentCommit; }
	void BeginOldHeadQuery() { IsIdent = StatusActive; }
	void CompleteHead(LString hash) { ParseInfo(0, hash, nullptr); }
	void ResetHistory() { CommitListDirty = false; CurrentCommit = "cached-head"; }
	bool PushComplete() { return ParsePush(0, LString(), nullptr); }
	bool PullComplete(bool update, int result = 0)
	{
		ParseParams params(update ? "update" : "");
		return ParsePull(result, result ? "merge failed after fetch" : "", &params);
	}

	VcCommit *Add(LString hash, LString parent = LString())
	{
		auto commit = new VcCommit(d, this);
		auto parentLine = parent ? LString::Fmt("parent %s\n", parent.Get()) : LString();
		auto text = LString::Fmt("1 %s\n%sauthor Test <test@example.invalid> 1 +0000\n\n    message\n",
			hash.Get(), parentLine ? parentLine.Get() : "");
		if (!commit->GitParse(text, true))
		{
			delete commit;
			return nullptr;
		}
		Log.Add(commit);
		return commit;
	}

	void Build() { LinkParents(); }
	void Show()
	{
		d->CurFolder = this;
		LTreeItem::Select(true);
	}
};

static bool TestPushAndOverlap(AppPriv &app, TestRepo &repo, RecordingList &list)
{
	TestFolder folder(&app, repo);
	folder.LoadBranches(Git(repo.Path, "branch -v -a"));
	auto head = folder.Add(repo.Head, repo.Old);
	auto old = folder.Add(repo.Old);
	CHECK(head && old);
	folder.Build();
	CHECK(head->Edges.Length() == 1);
	auto edge = head->Edges[0];
	CHECK(folder.Names(repo.Old) == "origin/main");
	CHECK(folder.Names(repo.Head) == "main");
	folder.Show();
	auto refreshes = list.Refreshes;

	auto stale = Git(repo.Path, "branch -v -a");
	folder.BeginOldQuery();
	repo.MoveRemote(repo.Head);
	CHECK(folder.PushComplete());
	CHECK(folder.PushComplete());
	CHECK(folder.Pending());
	CHECK(folder.Commands() == 0);
	folder.LoadBranches(stale);
	CHECK(!folder.Pending());
	CHECK(folder.Commands() == 1);
	CHECK(folder.Names(repo.Old) == "origin/main");
	CHECK(list.Refreshes == refreshes);
	CHECK(folder.Drain());
	CHECK(list.Refreshes == refreshes + 1);
	CHECK(!folder.Names(repo.Old));
	auto names = LString(head->GetFieldText(LBranch)).Split(",");
	CHECK(names.HasItem("origin/main") && names.HasItem("main"));
	CHECK(!folder.Dirty() && folder.HasHead());
	CHECK(head->Edges.Length() == 1 && head->Edges[0] == edge);
	CHECK(edge->Parent == old && edge->Child == head);

	repo.MoveRemote(repo.Old);
	CHECK(folder.PushComplete());
	CHECK(folder.Commands() == 1);
	CHECK(folder.Drain());
	CHECK(list.Refreshes == refreshes + 2);
	CHECK(folder.Names(repo.Old) == "origin/main");
	CHECK(folder.Names(repo.Head) == "main");
	return true;
}

static bool TestFetchAndPull(AppPriv &app, TestRepo &repo)
{
	TestFolder folder(&app, repo);
	folder.LoadBranches(Git(repo.Path, "branch -v -a"));
	repo.MoveRemote(repo.Head);
	CHECK(!folder.PullComplete(false));
	CHECK(!folder.Dirty() && folder.HasHead());
	CHECK(folder.Drain());
	CHECK(!folder.Names(repo.Old));
	CHECK(folder.Names(repo.Head).Find("origin/main") >= 0);

	LVariant value;
	value = false;
	CHECK(app.Opts.SetValue(OPT_GitLocalBranchesOnly, value));
	CHECK(folder.PullComplete(false));
	CHECK(folder.Dirty() && folder.HasHead());
	CHECK(folder.Drain());
	value = true;
	CHECK(app.Opts.SetValue(OPT_GitLocalBranchesOnly, value));

	folder.ResetHistory();
	folder.BeginOldHeadQuery();
	CHECK(folder.PullComplete(true));
	CHECK(folder.Dirty() && !folder.HasHead());
	folder.CompleteHead(repo.Old);
	CHECK(!folder.HasHead());
	CHECK(folder.Drain());
	CHECK(folder.Head() == repo.Head);

	folder.ResetHistory();
	repo.MoveRemote(repo.Old);
	CHECK(folder.PullComplete(true, 1));
	CHECK(folder.Dirty() && !folder.HasHead());
	CHECK(folder.Drain());
	CHECK(folder.Names(repo.Old) == "origin/main");
	return true;
}

static bool TestBranchFailure(AppPriv &app, TestRepo &repo)
{
	TestFolder folder(&app, repo);
	folder.LoadBranches(Git(repo.Path, "branch -v -a"));
	CHECK(folder.Names(repo.Old) == "origin/main");
	folder.FailBranches();
	CHECK(folder.Names(repo.Old) == "origin/main");
	CHECK(folder.Names(repo.Head) == "main");
	return true;
}

int main(int argc, const char **argv)
{
	#ifdef __GTK_H__
	if (!Gtk::gtk_init_check(nullptr, nullptr))
		return 1;
	#endif
	OsAppArguments args(argc, argv);
	LApp application(args, "LvcGitRefreshTest");
	AppPriv app;
	LWindow window;
	app.Tree = new LTree(1);
	app.Log = new LTextLog(2);
	auto list = new RecordingList;
	app.Commits = list;
	app.Tabs = new LTabView;
	window.AddView(app.Tree);
	window.AddView(app.Log);
	window.AddView(app.Commits);
	window.AddView(app.Tabs);
	try
	{
		TestRepo repo;
		repo.Init();
		if (!TestPushAndOverlap(app, repo, *list))
			return 1;
		auto refreshes = list->Refreshes;
		if (!TestFetchAndPull(app, repo) || !TestBranchFailure(app, repo))
			return 1;
		if (list->Refreshes != refreshes)
			throw std::runtime_error("Background repository refreshed the active list");
	}
	catch (const std::exception &error)
	{
		std::fprintf(stderr, "%s\n", error.what());
		return 1;
	}
	std::puts("Git refresh tests passed.");
	return 0;
}
