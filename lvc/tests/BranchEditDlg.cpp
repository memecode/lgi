#include "../src/Lvc.h"
#include "../resources/resdefs.h"
#include "../src/BranchEditDlg.h"
#include "lgi/common/LgiRes.h"

#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "Line %d: %s\n", __LINE__, #x); return 1; } } while (false)

class TestFolder : public VcFolder
{
public:
	TestFolder(AppPriv *app) : VcFolder(app, "file:///tmp/")
	{
		Type = VcGit;
	}
	void Add(const char *name, bool remote)
	{
		auto branch = new VcBranch(name);
		branch->Remote = remote;
		GetBranchCache().Add(name, branch);
	}
};

int main(int argc, const char **argv)
{
#ifdef __GTK_H__
	if (!Gtk::gtk_init_check(nullptr, nullptr))
		return 1;
#endif
	OsAppArguments args(argc, argv);
	LApp application(args, "BranchDialogTest");
	LResources resources("resources/Lvc.lr8");
	AppPriv app;
	LWindow window;
	app.Tree = new LTree(1);
	window.AddView(app.Tree);
	CHECK(window.Attach(nullptr));
	auto folder = new TestFolder(&app);
	app.Tree->Insert(folder);
	folder->Add("main", false);
	folder->Add("origin/local", false);
	folder->Add("upstream/main", true);
	BranchEditDlg dialog(folder);
	LList *list = nullptr;
	CHECK(dialog.GetViewById(ID_LIST, list));
	LArray<LListItem*> items;
	CHECK(list->GetAll(items));
	LListItem *local = nullptr, *remote = nullptr;
	for (auto item : items)
	{
		if (LString(item->GetText()) == "origin/local") local = item;
		if (LString(item->GetText()) == "upstream/main") remote = item;
	}
	CHECK(local && remote);
	CHECK(local->GetCss()->Display() != LCss::DispNone);
	CHECK(remote->GetCss()->Display() == LCss::DispNone);
	dialog.SetCtrlValue(ID_SHOW_REMOTE, 1);
	dialog.UpdateFilter();
	CHECK(remote->GetCss()->Display() != LCss::DispNone);
	remote->Select(true);
	dialog.SetCtrlValue(ID_SHOW_REMOTE, 0);
	dialog.OnNotify(dialog.FindControl(ID_SHOW_REMOTE), LNotification());
	CHECK(remote->GetCss()->Display() == LCss::DispNone);
	CHECK(!remote->Select());
	folder->Add("upstream/other", true);
	dialog.SyncBranches();
	CHECK(list->GetAll(items));
	LListItem *other = nullptr;
	for (auto item : items)
		if (LString(item->GetText()) == "upstream/other") other = item;
	CHECK(other && other->GetCss()->Display() == LCss::DispNone);
	dialog.SetCtrlValue(ID_SHOW_REMOTE, 1);
	dialog.UpdateFilter();
	CHECK(other->GetCss()->Display() != LCss::DispNone);
	auto filter = dialog.FindControl(ID_FILTER);
	CHECK(filter);
	filter->Name("other");
	dialog.OnNotify(filter, LNotification());
	CHECK(other->GetCss()->Display() != LCss::DispNone);
	CHECK(remote->GetCss()->Display() == LCss::DispNone);
	dialog.SetCtrlValue(ID_SHOW_REMOTE, 0);
	dialog.OnNotify(dialog.FindControl(ID_SHOW_REMOTE), LNotification());
	CHECK(other->GetCss()->Display() == LCss::DispNone);
	std::puts("Branch dialog tests passed.");
	return 0;
}
