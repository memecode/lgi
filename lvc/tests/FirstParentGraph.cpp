#include "../src/Lvc.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#define CHECK(condition) \
	do { if (!(condition)) { \
		std::fprintf(stderr, "Line %d: %s\n", __LINE__, #condition); \
		return false; \
	} } while (false)

class TestFolder : public VcFolder
{
public:
	TestFolder(AppPriv *priv) : VcFolder(priv, "file:///tmp/")
	{
		Type = VcGit;
	}

	VcCommit *Add(const char *revision, const char *parents)
	{
		auto commit = new VcCommit(d, this);
		auto text = LString::Fmt("1 %s\n%sauthor Test <test@example.invalid> 1 +0000\n\n    message\n",
			revision, parents);
		if (!commit->GitParse(text, true))
		{
			delete commit;
			return nullptr;
		}
		Log.Add(commit);
		return commit;
	}

	void Build() { LinkParents(); }
	bool LoadHistory(LString data) { return ParseRevList(0, data, nullptr); }
	size_t CommitCount() const { return Log.Length(); }
	bool HasDrawnEdge(const char *childHash, const char *parentHash)
	{
		VcCommit *child = nullptr, *parent = nullptr;
		for (auto commit: Log)
		{
			if (commit->IsRev(childHash))
				child = commit;
			if (commit->IsRev(parentHash))
				parent = commit;
		}
		if (!child || !parent)
			return false;
		for (auto edge: child->Edges)
		{
			if (edge->Parent != parent || edge->Child != child)
				continue;
			for (int i = edge->Top()->Idx; i <= edge->Bottom()->Idx; i++)
				if (Log[i]->Pos.Find(edge) < 0)
					return false;
			return true;
		}
		return false;
	}
};

static bool TestGraph(AppPriv &app)
{
	TestFolder folder(&app);
	auto merge = folder.Add("merge", "parent main\nparent side\n");
	auto main = folder.Add("main", "parent base\n");
	auto side = folder.Add("side", "parent base\n");
	auto base = folder.Add("base", "");
	CHECK(merge && main && side && base);

	folder.Build();
	CHECK(merge->GetParents()->Length() == 2);
	CHECK(merge->Edges.Length() == 2);
	CHECK(side->Edges.Length() == 2);
	CHECK(base->Edges.Length() == 2);
	return true;
}

static bool TestMissingFirstParent(AppPriv &app)
{
	TestFolder folder(&app);
	auto merge = folder.Add("merge", "parent missing\nparent side\n");
	auto side = folder.Add("side", "");
	CHECK(merge && side);
	folder.Build();
	CHECK(merge->Edges.Length() == 1);
	CHECK(side->Edges.Length() == 1);
	CHECK(merge->Edges[0]->Parent == side);
	return true;
}

static bool TestParentBeforeChild(AppPriv &app)
{
	TestFolder folder(&app);
	auto parent = folder.Add("parent", "");
	auto middle = folder.Add("middle", "");
	auto merge = folder.Add("merge", "parent missing\nparent parent\n");
	CHECK(parent && middle && merge);
	folder.Build();
	CHECK(merge->Edges.Length() == 1);
	auto edge = merge->Edges[0];
	CHECK(edge->Parent == parent && edge->Child == merge);
	CHECK(edge->Top() == parent && edge->Bottom() == merge);
	CHECK(parent->Pos.Find(edge) >= 0);
	CHECK(middle->Pos.Find(edge) >= 0);
	CHECK(merge->Pos.Find(edge) >= 0);
	return true;
}

int main(int argc, const char **argv)
{
	OsAppArguments args(argc, argv);
	LApp app(args, "LvcFirstParentGraphTest");
	AppPriv priv;
	if (!TestGraph(priv) || !TestMissingFirstParent(priv) || !TestParentBeforeChild(priv))
		return 1;
	std::puts("First-parent graph tests passed.");
	if (argc > 1 && argv[1][0] != '-')
	{
		std::ifstream input(argv[1], std::ios::binary);
		if (!input)
			return 1;
		std::string contents((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
		LString data;
		data.Set(contents.data(), contents.size());
		TestFolder folder(&priv);
		if (!folder.LoadHistory(data))
			return 1;
		std::printf("commits=%zu lanes=%d\n", folder.CommitCount(), folder.GraphLanes);
		if (argc > 3 && !folder.HasDrawnEdge(argv[2], argv[3]))
		{
			std::fprintf(stderr, "Requested parent edge is not drawn.\n");
			return 1;
		}
	}
	return 0;
}
