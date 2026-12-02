#pragma once

#include "lgi/common/ClipBoard.h"
#include "lgi/common/List.h"

class BranchEditDlg : public LDialog
{
	LList *lst = nullptr;
	VcFolder *folder = nullptr;
	LString curBranch;
	LString filterStr;

	void Default()
	{
		SetCtrlName(ID_NAME, "branches/");
	}

public:
	BranchEditDlg(VcFolder *f) :
		folder(f)
	{
		auto loaded = LoadFromResource(ID_BRANCHES);
		LAssert(loaded);

		auto v = f->GetTree();
		MoveSameScreen(v);

		if (GetViewById(ID_LIST, lst))
		{
			lst->AddColumn("name", 500);
			curBranch = f->GetCurrentBranch();			
			auto &cache = f->GetBranchCache();

			for (auto p: cache)
			{
				if (auto item = new LListItem)
				{
					item->SetText(p.key);
					item->User.Int = p.value->Remote;
					lst->Insert(item);
					item->Select(curBranch.Equals(p.key));
				}
			}
			
			lst->Sort(0 /*column*/);
			lst->ResizeColumnsToContent();
			UpdateFilter();
		}
		else LAssert(0);
		Default();
	}
	
	void SyncBranches()
	{
		LHashTbl<ConstStrKey<char,false>, LListItem*> map;
		LArray<LListItem*> all;
		if (lst->GetAll(all))
		{
			for (auto i: all)
				map.Add(i->GetText(), i);
		}

		for (auto p: folder->GetBranchCache())
		{
			auto item = map.Find(p.key);
			if (!item)
			{
				if ((item = new LListItem(p.key)))
				{
					map.Add(item->GetText(), item);
					lst->Insert(item);
				}
			}
			if (item)
				item->User.Int = p.value->Remote;
		}

		lst->Sort(0 /*column*/);
		lst->ResizeColumnsToContent();
		UpdateFilter();
	}
	
	void UpdateFilter()
	{
		LArray<LListItem*> all;
		if (lst->GetAll(all))
		{
			for (auto i: all)
			{
				auto txt = i->GetText();
				auto vis = (!i->User.Int || GetCtrlValue(ID_SHOW_REMOTE) != 0) &&
					(!filterStr || Stristr(txt, filterStr.Get()) != nullptr);
				i->GetCss(true)->Display(vis ? LCss::DispBlock : LCss::DispNone);
				if (!vis && i->Select())
					i->Select(false);
			}
		}
		
		lst->UpdateAllItems();
	}

	int OnNotify(LViewI *Ctrl, const LNotification &n) override
	{
		switch (Ctrl->GetId())
		{
			case ID_CHECKOUT:
			{
				if (auto sel = lst->GetSelected())
				{
					if (LString name = sel->GetText())
					{
						LString sep("/");
						auto parts = name.Split(sep);
						if (parts[0].Equals("origin"))
						{
							parts.DeleteAt(0, true);
							name = sep.Join(parts);
						}
						folder->Checkout(name, true);
					}
				}
				break;
			}
			case ID_DELETE:
			{
				if (auto sel = lst->GetSelected())
				{
					if (auto name = sel->GetText())
					{
						folder->DeleteBranch(name, [this, sel](auto code, auto str)
							{
								LAssert(InThread());
								if (code == 0)
								{
									delete sel;
									folder->GetBranches(true);
								}
								else LgiMsg(this, "%s", Name(), MB_OK, str.Get());
							});
					}
				}
				break;
			}
			case ID_MERGE:
			{
				if (auto sel = lst->GetSelected())
				{
					if (auto name = sel->GetText())
					{
						folder->MergeBranch(name, [this](auto code, auto str)
							{
								LAssert(InThread());
								if (code)
								{
									// Manage conflicts here?
								}
							});
					}
				}
				break;
			}
			case ID_CREATE:
			{
				if (auto name = GetCtrlName(ID_NAME))
				{
					folder->CreateBranch(name, [this, name = LString(name)](auto code, auto str)
						{
							if (!code)
							{
								lst->Insert(new LListItem(name));
								Default();

								// Then, update the branches, then set the current branch...
								auto params = new ParseParams([this, name](auto code, auto str)
									{
										folder->SetCurrentBranch(name);
									});
								folder->GetBranches(true, params);
							}
							else LgiMsg(this, "%s", Name(), MB_OK, str.Get());
						});
				}
				break;
			}
			case ID_SHOW_REMOTE:
			{
				UpdateFilter();
				LView *edit;
				if (GetViewById(ID_FILTER, edit))
					edit->Focus(true);
				if (!GetCtrlValue(ID_SHOW_REMOTE))
					break;

				if (auto params = new ParseParams([this](auto code, auto str)
					{
						if (code)
							LgiTrace("%s:%i show remote failed: %i\n", _FL, code);
						else
							SyncBranches();
					}))
				{
					folder->GetBranches(true, true, params);
				}
				break;
			}
			case ID_FILTER:
			{
				if (n.Type == LNotifyEscapeKey)
				{
					filterStr.Empty();
					SetCtrlName(ID_FILTER, nullptr);
				}
				else
				{
					LString f = Ctrl->Name();
					if (filterStr != f)
					{
						filterStr = f;
						UpdateFilter();
					}
				}
				
				SetCtrlEnabled(ID_CLEAR_FILTER, !filterStr.IsEmpty());
				break;
			}
			case ID_CLOSE:
			{
				EndModal(0);
				break;
			}
			case ID_COPY_NAME:
			{
				if (auto i = lst ? lst->GetSelected() : nullptr)
				{
					LClipBoard clip(this);
					clip.Text(i->GetText());
				}				
				break;
			}
		}
		return 0;
	}
};