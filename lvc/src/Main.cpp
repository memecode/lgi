#include "lgi/common/Lgi.h"
#include "lgi/common/TableLayout.h"
#include "lgi/common/TextLog.h"
#include "lgi/common/Button.h"
#include "lgi/common/XmlTreeUi.h"
#include "lgi/common/Tree.h"
#include "lgi/common/FileSelect.h"
#include "lgi/common/StructuredLog.h"
#include "lgi/common/PopupNotification.h"
#include "lgi/common/TextLabel.h"
#include "lgi/common/CheckBox.h"
#include "lgi/common/PopupNotification.h"

#include "Lvc.h"
#include "GraphProfile.h"
#include "resdefs.h"
#include "BranchEditDlg.h"
#include "CherryPickDlg.h"
#ifdef WINDOWS
#include "resource.h"
#endif

//////////////////////////////////////////////////////////////////
const char *AppName =			"Lvc";
#define DEFAULT_BUILD_FIX_MSG	"Build fix."
#define OPT_Hosts				"Hosts"
#define OPT_Host				"Host"
#define OPT_AcceptCert			"AcceptCert"

LString toHex(LArray<unsigned char> &certId);

struct AcceptedCerts
{
	LOptionsFile &options;
	LXmlTag *tag;

	AcceptedCerts(LOptionsFile &opts, bool create = false)
		: options(opts)
		, tag(options.LockTag(OPT_AcceptCert, _FL))
	{
		if (!tag && create && options.CreateTag(OPT_AcceptCert))
			tag = options.LockTag(OPT_AcceptCert, _FL);
	}
	
	~AcceptedCerts()
	{
		if (tag)
			options.Unlock();
	}

	AcceptedCerts(const AcceptedCerts&) = delete;
	AcceptedCerts& operator=(const AcceptedCerts&) = delete;

	LXmlTag *FindHost(const char *hostName)
	{
		if (!tag)
			return nullptr;

		for (auto c: tag->Children)
		{
			if (!c->IsTag(OPT_Host))
				continue;
			if (auto name = c->GetAttr("name"))
			{
				if (LString(hostName).Equals(name))
					return c;
			}
		}
		
		return nullptr;
	}

	bool Has(const char *hostName, LArray<unsigned char> &certId)
	{
		auto hostTag = FindHost(hostName);
		return hostTag &&
			hostTag->GetContent() &&
			LString(toHex(certId)).Equals(hostTag->GetContent());
	}

	bool Set(const char *hostName, LArray<unsigned char> &certId)
	{
		if (!tag)
			return false;

		auto hostTag = FindHost(hostName);
		if (!hostTag)
		{
			hostTag = new LXmlTag(OPT_Host);
			hostTag->SetAttr("name", hostName);
			tag->InsertTag(hostTag);
		}

		if (hostTag)
			hostTag->SetContent(toHex(certId));

		return true;
	}
};

LString toHex(LArray<unsigned char> &certId)
{
	return LHex(LString((char*)certId.AddressOf(), certId.Length()));
}

AppPriv::TSshConn *AppPriv::GetConn(LSsh::THostInfo *conn)
{
	TSshConn *res = nullptr;
	for (auto c: sshConnections)
	{
		if (c->info.hostName.Equals(conn->hostName))
		{
			res = c;
			break;
		}
	}
		
	if (!res)
	{	
		if ((res = new TSshConn))
		{
			res->info = *conn;
			sshConnections.Add(res);
		}
		else return nullptr;
	}
	
	res->events.Add(LCurrentThreadId(), new TSshConn::TThread(conn->cancel));
	return res;
}

void AppPriv::TSshConn::setResult(int id)
{
	result = id;
	for (auto p: events)
		p.value->event.Signal();
}

AppPriv::AppPriv() :
	Opts(LOptionsFile::DesktopMode, AppName),		
	#if 1 // network structured logging:
		sLog(LStructuredLog::TNetworkEndpoint, LStructuredLog::sDefaultEndpoint, true)
	#else // file structured logging:
		sLog(LStructuredLog::TFile, "Lvc.slog")
	#endif
{		
	sLog.Clear();

	// This is NOT called in the GUI thread:
	sshCallback = [this](auto &hostInfo)
	{
		if (IsCertAccepted(hostInfo))
			return LSsh::SshConnect;

		auto wnd = Log->GetWindow();
		auto threadId = LCurrentThreadId();
		auto conn = GetConn(&hostInfo);		
		if (!conn)
		{
			LAssert(!"No connect obj.");
			return LSsh::SshDisconnect;
		}
		
		wnd->RunCallback([this, conn, threadId]()
			{
				printf("%s:%i - gui: msg...\n", _FL);
				
				if (!capsBar)
					if ((capsBar = new LMissingCapsBar()))
					{
						capsBar->Set(nullptr,
							LString::Fmt("%s: %s (key=%s)",
										conn->info.hostName.Get(),
										conn->info.msg.Get(),
										toHex(conn->info.certId).Get())
						);
										
						capsBar->GetCss(true)->BackgroundColor("orange");

						capsBar->Action("Accept Once", [this, conn]()
							{
								conn->setResult(IDYES);
							});
						
						capsBar->Action("Accept Always", [this, conn]()
							{
								AlwaysAcceptCert(conn->info);
								conn->setResult(IDYES);
							});
							
						capsBar->Action("Disconnect", [this, conn]()
							{
								conn->setResult(IDNO);
							});
							
						mainBox->AddView(capsBar, 1);
						mainBox->AttachChildren();
						if (auto w = mainBox->GetWindow())
						{
							w->PourAll();
							w->Invalidate();
						}
					}
			},
			_FL);
			
		if (auto threadObj = conn->events.Find(threadId))
		{
			printf("sshConn " LPrintfThreadId ": waiting on %p...\n", threadId, &threadObj->event);
			LThreadEvent::WaitStatus res;
			while (!threadObj->cancel || !threadObj->cancel->IsCancelled())
			{
				res = threadObj->event.Wait(50);
				if (res != LThreadEvent::WaitStatus::WaitTimeout)
					break;
			}			
			printf("sshConn " LPrintfThreadId ": wait %p = %i.\n", threadId, &threadObj->event, res);
		}
		else
		{
			LAssert(!"No event?");
			return LSsh::SshDisconnect;
		}
		
		wnd->RunCallback([&]()
			{
				DeleteObj(capsBar);
				if (auto w = mainBox->GetWindow())
				{
					w->PourAll();
					w->Invalidate();
				}
			},
			_FL);
		
		return conn->result == IDYES ? LSsh::SshConnect : LSsh::SshDisconnect;
	};
}

AppPriv::~AppPriv()
{
	#if HAS_LIBSSH
	for (auto p: Connections)
		DeleteObj(p.value);
	#endif

	if (CurFolder)
		CurFolder->Empty();
}

bool AppPriv::IsCertAccepted(LSsh::THostInfo &certId)
{
	return AcceptedCerts(Opts).Has(certId.hostName, certId.certId);
}

void AppPriv::AlwaysAcceptCert(LSsh::THostInfo &hostInfo)
{
	if (!AcceptedCerts(Opts, true).Set(hostInfo.hostName, hostInfo.certId))
	{
		Log->Print("Failed to store accepted certificate for '%s'.\n", hostInfo.hostName.Get());
		return;
	}
	if (!Opts.SerializeFile(true))
		Log->Print("Failed to save accepted certificate: %s\n", Opts.GetError());
}
	
#if HAS_LIBSSH
SshConnection *AppPriv::GetConnection(const char *Uri, const char *Prompt, bool Create)
{
	LUri u(Uri);
	u.sPath.Empty();
	auto s = u.ToString();
	auto Conn = Connections.Find(s);
	if (!Conn && Create)
	{
		if (!Prompt)
		{
			// Sanitize the Uri
			LUri u(Uri);
			if (u.sPass)
				u.sPass = "*******";
			Log->Print("Warning: No remote prompt defined for '%s'\n", u.ToString().Get());
		}
		Connections.Add(s, Conn = new SshConnection(sshCallback, Log, s, Prompt ? Prompt : "*$ "));
	}
	return Conn;
}
#endif

void AppPriv::SortCommits(int col)
{
	Commits->Sort([this, col](auto a, auto b)
		{
			auto A = dynamic_cast<VcCommit*>(a);
			auto B = dynamic_cast<VcCommit*>(b);

			if (A == NULL || B == NULL)
			{
				// The null ptr will be the 'UncommitedItem' (or 0)
				return (A ? 1 : 0) - (B ? 1 : 0);
			}

			auto f = A->GetFolder();
			auto flds = f->GetFields();
			if (!flds.Length())
			{
				LgiTrace("%s:%i - No fields?\n", _FL);
				return (int)(a - b);
			}
		
			auto fld = flds[col];
			switch (fld)
			{
				case LGraph:
				case LIndex:
				case LParents:
				default:
				{
					auto diff = B->GetIndex() - A->GetIndex();
					if (diff)
						return (int)diff;
					break;
				}
				
				case LBranch:
				case LAuthor:
				case LMessageTxt:
				case LRevision:
				{
					auto diff = Stricmp(A->GetFieldText(fld), B->GetFieldText(fld));
					if (diff)
						return (int)diff;
					break;
				}

				case LTime:
				{
					auto diff = B->GetTs().Compare(&A->GetTs());
					if (diff)
						return (int)diff;
					break;
				}
			}

			return (int)(a - b);
		}
	);
}

VersionCtrl AppPriv::DetectVcs(VcFolder *Fld)
{
	char p[MAX_PATH_LEN];
	LUri u = Fld->GetUri();

	if (!u.IsFile() || !u.sPath)
	{
		#if !HAS_LIBSSH
			return VcError;
		#endif
		auto c = GetConnection(u.ToString(), Fld->GetRemotePrompt());
		if (!c)
			return VcError;
			
		auto type = c->Types.Find(u.sPath);
		if (type)
			return type;

		c->DetectVcs(Fld);
		Fld->GetCss(true)->Color(LColour::Blue);
		Fld->Update();

		return VcPending;
	}

	auto Path = LUri::DecodeStr(u.sPath).RStrip("/");
	#if WINDOWS
	Path = Path.LStrip("/");
	#endif
	if (!Path)
	{
		LgiTrace("%s:%i - empty Path for '%s'\n", _FL, u.ToString().Get());
		return VcError;
	}

	auto simpleCheck = [&](LString in)
		{
			if (LMakePath(p, sizeof(p), in, ".git") &&
				LDirExists(p))
				return VcGit;

			if (LMakePath(p, sizeof(p), in, ".svn") &&
				LDirExists(p))
				return VcSvn;

			if (LMakePath(p, sizeof(p), in, ".hg") &&
				LDirExists(p))
				return VcHg;

			if (LMakePath(p, sizeof(p), in, "CVS") &&
				LDirExists(p))
				return VcCvs;

			return VcNone;
		};
	
	auto vcs = simpleCheck(Path);
	if (vcs != VcNone)
		return vcs;

	// Check all the parent folders... submodule?
	LFile::Path parent(Path);
	while (parent.PopLast())
	{
		vcs = simpleCheck(parent.GetFull());
		if (vcs == VcGit)
		{
			// Is it a sub-module?
			if (auto modules = LReadFile((parent / ".gitmodules").c_str()))
			{
				for (auto subs: modules.Split("[submodule"))
				{
					const char *s = subs.Get();
					auto relPath = LTokLStr(s);
					auto fullPath = (parent / relPath).GetFull().Strip("/");
					if (fullPath.Equals(Path))
					{
						Fld->SetParentRepo(parent.GetFull(), relPath);
						return vcs;
					}
				}
			}
		}
	}

	return VcNone;
}

class EditAuthor : public LDialog
{
	VcFolder *folder = NULL;

public:
	EditAuthor(VcFolder *f) : folder(f)
	{
		auto wnd = folder->GetTree()->GetWindow();
		SetParent(wnd);
		LoadFromResource(ID_AUTHOR);
		MoveSameScreen(wnd);

		f->GetAuthor(true, [this](auto author)
		{
			SetCtrlName(IDC_LOCAL_NAME, author.name);
			SetCtrlName(IDC_LOCAL_EMAIL, author.email);
		});

		f->GetAuthor(false, [this](auto author)
		{
			SetCtrlName(IDC_GLOBAL_NAME, author.name);
			SetCtrlName(IDC_GLOBAL_EMAIL, author.email);
		});
	}

	int OnNotify(LViewI *Ctrl, const LNotification &n) override
	{
		switch (Ctrl->GetId())
		{
			case IDOK:
			{
				folder->SetAuthor(true,  { GetCtrlName(IDC_LOCAL_NAME), GetCtrlName(IDC_LOCAL_EMAIL) });
				folder->SetAuthor(false, { GetCtrlName(IDC_GLOBAL_NAME), GetCtrlName(IDC_GLOBAL_EMAIL) });
				// fall through
			}
			case IDCANCEL:
			{
				EndModal(Ctrl->GetId() == IDOK);
				break;
			}
		}

		return 0;
	}
};

class ToolBar : public LLayout, public LResourceLoad
{
public:
	ToolBar()
	{
		LString Name;
		LRect Pos;
		if (LoadFromResource(ID_TOOLBAR, this, &Pos, &Name))
		{
			OnPosChange();
		}
		else LAssert(!"Missing toolbar resource");
	}

	void OnCreate()
	{
		AttachChildren();
	}

	void OnPosChange()
	{
		LRect Cli = GetClient();

		LTableLayout *v;
		if (GetViewById(ID_TABLE, v))
		{
			v->SetPos(Cli);
				
			v->OnPosChange();
			auto r = v->GetUsedArea();
			if (r.Y() <= 1)
				r.Set(0, 0, 30, 30);
			
			// printf("Used = %s\n", r.GetStr());
			LCss::Len NewSz(LCss::LenPx, (float)r.Y()+3);
			auto OldSz = GetCss(true)->Height();
			if (OldSz != NewSz)
			{
				GetCss(true)->Height(NewSz);
				SendNotify(LNotifyTableLayoutRefresh);
			}
		}
		else LAssert(!"Missing table ctrl");
	}

	void OnPaint(LSurface *pDC)
	{
		pDC->Colour(LColour(L_MED));
		pDC->Rectangle();
	}
};

class CommitCtrls : public LLayout, public LResourceLoad
{
public:
	CommitCtrls()
	{
		LString Name;
		LRect Pos;
		if (LoadFromResource(ID_COMMIT, this, &Pos, &Name))
		{
			LTableLayout *v;
			if (GetViewById(IDC_COMMIT_TABLE, v))
			{
				v->GetCss(true)->PaddingRight("8px");
				LRect r = v->GetPos();
				r.Offset(-r.x1, -r.y1);
				r.x2++;
				v->SetPos(r);
				
				v->OnPosChange();
				r = v->GetUsedArea();
				if (r.Y() <= 1)
					r.Set(0, 0, 30, 30);
				GetCss(true)->Height(LCss::Len(LCss::LenPx, (float)r.Y()));
			}
			else LAssert(!"Missing table ctrl");
		}
		else LAssert(!"Missing toolbar resource");
	}

	void OnPosChange()
	{
		LTableLayout *v;
		if (GetViewById(IDC_COMMIT_TABLE, v))
			v->SetPos(GetClient());
	}

	void OnCreate()
	{
		AttachChildren();
	}
};

LString::Array GetProgramsInPath(const char *Program)
{
	LString::Array Bin;
	LString Prog = Program;
	#ifdef WINDOWS
	Prog += LGI_EXECUTABLE_EXT;
	#endif

	LString::Array a = LGetPath();
	for (auto p : a)
	{
		LFile::Path c(p, Prog);
		if (c.Exists())
			Bin.New() = c.GetFull();
	}

	return Bin;
}

class OptionsDlg : public LDialog, public LXmlTreeUi
{
	LOptionsFile &Opts;
	LList *CertLst = nullptr;

	struct HostItem : public LListItem
	{
		LString host, cert;
		
		bool XmlIo(class LXmlTag *tag, bool write) override
		{
			if (write)
			{
				tag->SetContent(cert);
				tag->SetAttr("name", host);
			}
			else
			{
				host = tag->GetAttr("name");
				if (!host)
					host = tag->GetAttr("host");
				cert = tag->GetContent();
			}
			
			return false;
		}
		
		const char *GetText(int col) override
		{
			switch (col)
			{
				case 0: return host;
				case 1: return cert;
				default: break;
			}
			return nullptr;
		}
	};

public:
	OptionsDlg(LViewI *Parent, LOptionsFile &opts) : Opts(opts)
	{
		SetParent(Parent);

		Map(OPT_SvnPath, IDC_SVN, GV_STRING);
		Map(OPT_SvnLimit, IDC_SVN_LIMIT);

		Map(OPT_GitPath, IDC_GIT, GV_STRING);
		Map(OPT_GitLimit, IDC_GIT_LIMIT);

		Map(OPT_HgPath, IDC_HG, GV_STRING);
		Map(OPT_HgLimit, IDC_HG_LIMIT);

		Map(OPT_CvsPath, IDC_CVS, GV_STRING);
		Map(OPT_CvsLimit, IDC_CVS_LIMIT);

		Map(OPT_DiffPad, ID_DIFF_PAD);
		
		Map(OPT_AcceptCert, ID_CERT_LST, OPT_Host,
			[this]()
			{
				return new HostItem();
			});

		if (LoadFromResource(ID_OPTIONS))
		{
			MoveSameScreen(Parent);			
			
			if (GetViewById(ID_CERT_LST, CertLst))
			{
				CertLst->AddColumn("host");
				CertLst->AddColumn("cert");
			}
			
			Convert(&Opts, this, true);
		}
	}

	void Browse(int EditId)
	{
		auto s = new LFileSelect;
		s->Parent(this);
		s->Open([this, EditId](auto s, auto status)
		{
			if (status)
				SetCtrlName(EditId, s->Name());
		});
	}

	void BrowseFiles(LViewI *Ctrl, const char *Bin, int EditId)
	{
		LRect Pos = Ctrl->GetPos();
		LPoint Pt(Pos.x1, Pos.y2 + 1);
		PointToScreen(Pt);
		
		LSubMenu s;

		LString::Array Bins = GetProgramsInPath(Bin);
		for (unsigned i=0; i<Bins.Length(); i++)
		{
			s.AppendItem(Bins[i], 1000+i);
		}

		if (Bins.Length() == 0)
		{
			Browse(EditId);
		}
		else
		{
			s.AppendSeparator();
			s.AppendItem("Browse...", 1);
			int Cmd = s.Float(this, Pt.x, Pt.y, LSubMenu::BtnLeft);
			switch (Cmd)
			{
				case 1:
					Browse(EditId);
					break;
				default:
					if (Cmd >= 1000)
					{
						LString Bin = Bins[Cmd - 1000];
						if (Bin)
							SetCtrlName(EditId, Bin);
					}
					break;
			}
		}
	}

	int OnNotify(LViewI *Ctrl, const LNotification &n) override
	{
		switch (Ctrl->GetId())
		{
			case IDC_SVN_BROWSE:
				BrowseFiles(Ctrl, "svn", IDC_SVN);
				break;
			case IDC_GIT_BROWSE:
				BrowseFiles(Ctrl, "git", IDC_GIT);
				break;
			case IDC_HG_BROWSE:
				BrowseFiles(Ctrl, "hg", IDC_HG);
				break;
			case IDC_CVS_BROWSE:
				BrowseFiles(Ctrl, "cvs", IDC_CVS);
				break;
			case IDOK:
				Convert(&Opts, this, false);
				// fall
			case IDCANCEL:
			{
				EndModal(Ctrl->GetId() == IDOK);
				break;
			}
		}

		return LDialog::OnNotify(Ctrl, n);
	}
};

int CommitDataCmp(VcCommit **_a, VcCommit **_b)
{
	auto a = *_a;
	auto b = *_b;
	return a->GetTs().Compare(&b->GetTs());
}

LString::Array AppPriv::GetCommitRange()
{
	LString::Array r;

	if (Commits)
	{
		LArray<VcCommit*> Sel;
		Commits->GetSelection(Sel);
		if (Sel.Length() > 1)
		{
			Sel.Sort(CommitDataCmp);
			r.Add(Sel[0]->GetRev());
			r.Add(Sel.Last()->GetRev());
		}
		else if (Sel.Length() == 1)
		{
			r.Add(Sel[0]->GetRev());
		}
	}
	else LAssert(!"No commit list ptr");

	return r;
}

LArray<VcCommit*> AppPriv::GetRevs(LString::Array &Revs)
{
	LArray<VcCommit*> a;
	
	for (auto i = Commits->begin(); i != Commits->end(); i++)
	{
		VcCommit *c = dynamic_cast<VcCommit*>(*i);
		if (c)
		{
			for (auto r: Revs)
			{
				if (r.Equals(c->GetRev()))
				{
					a.Add(c);
					break;
				}
			}
		}
	}

	return a;
}

class CommitList : public LList
{
public:
	CommitList(int id) : LList(id, 0, 0, 200, 200)
	{
	}

	void OnPaint(LSurface *pDC) override
	{
		GraphPaintProfile profile;
		LList::OnPaint(pDC);
	}

	void SelectRevisions(LString::Array &Revs, const char *BranchHint = NULL)
	{
		VcCommit *Scroll = NULL;
		LArray<VcCommit*> Matches;
		for (auto i: *this)
		{
			VcCommit *item = dynamic_cast<VcCommit*>(i);
			if (!item)
				continue;

			bool IsMatch = false;
			for (auto r: Revs)
			{
				if (item->IsRev(r))
				{
					IsMatch = true;
					break;
				}
			}
			if (IsMatch)
				Matches.Add(item);
			else if (i->Select())
				i->Select(false);
		}

		for (auto item: Matches)
		{
			auto b = item->GetBranch();
			if (BranchHint)
			{
				if (!b || Stricmp(b, BranchHint))
					continue;
			}
			else if (b)
			{
				continue;
			}

			if (!Scroll)
				Scroll = item;
			item->Select(true);
		}
		if (!Scroll && Matches.Length() > 0)
		{
			Scroll = Matches[0];
			Scroll->Select(true);
		}

		if (Scroll)
			Scroll->ScrollTo();
	}

	bool OnKey(LKey &k) override
	{
		switch (k.c16)
		{
			case 'p':
			case 'P':
			{
				if (k.Down())
				{
					LArray<VcCommit*> Sel;
					GetSelection(Sel);
					if (Sel.Length())
					{
						auto first = Sel[0];
						auto branch = first->GetBranch();
						auto p = first->GetParents();
						if (p->Length() == 0)
							break;

						for (auto c:Sel)
							c->Select(false);

						SelectRevisions(*p, branch);
					}
				}
				return true;
			}
			case 'c':
			case 'C':
			{
				if (k.Down())
				{
					LArray<VcCommit*> Sel;
					GetSelection(Sel);
					if (Sel.Length())
					{
						LHashTbl<StrKey<char>,VcCommit*> Map;
						for (auto s:Sel)
							Map.Add(s->GetRev(), s);
						
						LString::Array n;
						for (auto it = begin(); it != end(); it++)
						{
							VcCommit *c = dynamic_cast<VcCommit*>(*it);
							if (c)
							{
								for (auto r:*c->GetParents())
								{
									if (Map.Find(r))
									{
										n.Add(c->GetRev());
										break;
									}
								}
							}
						}

						for (auto c:Sel)
							c->Select(false);

						SelectRevisions(n, Sel[0]->GetBranch());
					}
				}
				return true;
			}
		}

		return LList::OnKey(k);
	}
};

int _LstCmp(LListItem *a, LListItem *b, int Col)
{
	VcCommit *A = dynamic_cast<VcCommit*>(a);
	VcCommit *B = dynamic_cast<VcCommit*>(b);

	if (A == NULL || B == NULL)
	{
		return (A ? 1 : -1) - (B ? 1 : -1);
	}

	auto f = A->GetFolder();
	auto flds = f->GetFields();
	if (!flds.Length())
	{
		LgiTrace("%s:%i - No fields?\n", _FL);
		return 0;
	}
		
	auto fld = flds[Col];
	switch (fld)
	{
		case LGraph:
		case LIndex:
		case LParents:
		case LRevision:
		default:
			return (int) (B->GetIndex() - A->GetIndex());

		case LBranch:
		case LAuthor:
		case LMessageTxt:
			return Stricmp(A->GetFieldText(fld), B->GetFieldText(fld));

		case LTime:
			return B->GetTs().Compare(&A->GetTs());
	}

	return 0;
}

struct TestThread : public LThread
{
public:
    TestThread() : LThread("test")
    {
        Run();
    }
    
    int Main()
    {
        auto Path = LGetPath();
        LSubProcess p("python", "/Users/matthew/CodeLib/test.py");
        
        auto t = LString(LGI_PATH_SEPARATOR).Join(Path);
        for (auto s: Path)
            printf("s: %s\n", s.Get());
        p.SetEnvironment("PATH", t);
        if (p.Start())
        {
            LStringPipe s;
            p.Communicate(&s);
            printf("Test: %s\n", s.NewLStr().Get());
        }
        return 0;
    }
};

class RemoteFolderDlg : public LDialog
{
	class App *app;
	LTree *tree;
	struct SshHost *root, *newhost;
	LXmlTreeUi Ui;

public:
	LString Uri;
	LString RemotePrompt;

	RemoteFolderDlg(App *application);
	~RemoteFolderDlg();

	int OnNotify(LViewI *Ctrl, const LNotification &n) override;
};

class VcDiffFile : public LTreeItem
{
	AppPriv *d;
	LString File;
	uint64 modTime = 0;
	
public:
	VcDiffFile(AppPriv *priv, LString file) : d(priv), File(file)
	{
	}
	
	const char *GetText(int i = 0) override
	{
		return i ? NULL : File.Get();
	}
	
	LString StripFirst(LString s)
	{
		return s.Replace("\\","/").SplitDelimit("/", 1).Last();
	}
	
	void Reload()
	{
		Select(true);
	}
	
	void OnPulse() override
	{
		LDirectory dir;
		if (dir.First(File))
		{
			if (modTime)
			{
				if (modTime != dir.GetLastWriteTime())
				{
					modTime = dir.GetLastWriteTime();
					Reload();
				}
			}
			else
			{
				modTime = dir.GetLastWriteTime();
			}
		}
		// else LgiTrace("%s:%i couldn't get stat for '%s'\n", _FL, File.Get());
	}
	
	void OnMouseClick(LMouse &m) override
	{
		if (m.IsContextMenu())
		{
			LSubMenu s;
			s.AppendItem("Remove", IDM_DELETE);
			switch (s.Float(GetTree(), m))
			{
				case IDM_DELETE:
				{
					if (LTreeItem::Select())
						d->Files->Empty();
					delete this;
					return;
				}
			}
		}
	}

	void Select(bool selected) override
	{
		LTreeItem::Select(selected);
		if (!selected)
			return;

		d->Files->Empty();
		d->Diff->Name(NULL);
			
		LFile in(File, O_READ);
		LString s = in.Read();
		if (!s)
			return;
			
		LString NewLine("\n");
		LString::Array a = s.Replace("\r").Split("\n");
		LArray<LString> index;
		LString oldName, newName;
		LString::Array Diff;
		VcFile *f = NULL;
		bool InPreamble = false;
		bool InDiff = false;
		for (unsigned i=0; i<a.Length(); i++)
		{
			const char *Ln = a[i];
			if (!Strnicmp(Ln, "diff ", 5))
			{
				if (f)
				{
					f->SetDiff(NewLine.Join(Diff));
					f->Select(false);
				}

				Diff.Empty();
				oldName.Empty();
				newName.Empty();
				InDiff = false;
				InPreamble = true;
			}
			else if (!Strnicmp(Ln, "Index", 5))
			{
				if (InPreamble)
					index = a[i].SplitDelimit(": ", 1).Slice(1);
			}
			else if (!strncmp(Ln, "--- ", 4))
			{
				auto p = a[i].SplitDelimit(" \t", 1);
				if (p.Length() > 1)
					oldName = p[1];
			}
			else if (!strncmp(Ln, "+++ ", 4))
			{
				auto p = a[i].SplitDelimit(" \t", 1);
				if (p.Length() > 1)
					newName = p[1];

				if (oldName && newName)
				{
					InDiff = true;
					InPreamble = false;

					f = d->FindFile(newName);
					if (!f)
						f = new VcFile(d, NULL, LString(), false);

					const char *nullFn = "dev/null";
					auto Path = StripFirst(oldName);
					f->SetUri(LString("file:///") + Path);
					if (newName.Find(nullFn) >= 0)
					{
						// Delete
						f->SetText(Path, COL_FILENAME);
						f->SetText("D", COL_STATE);
					}
					else
					{
						f->SetText(Path, COL_FILENAME);
						if (oldName.Find(nullFn) >= 0)
							// Add
							f->SetText("A", COL_STATE);
						else
							// Modify
							f->SetText("M", COL_STATE);
					}

					f->GetStatus();
					d->Files->Insert(f);
				}
			}
			else if (!_strnicmp(Ln, "------", 6))
			{
				InPreamble = !InPreamble;
			}
			else if (!_strnicmp(Ln, "======", 6))
			{
				InPreamble = false;
				InDiff = true;
			}
			else if (InDiff)
			{
				Diff.Add(a[i]);
			}
		}
		if (f && Diff.Length())
		{
			f->SetDiff(NewLine.Join(Diff));
			Diff.Empty();
		}
	}
};

class GetVcsVersions : public LThread
{
	AppPriv *d = NULL;

public:
	GetVcsVersions(AppPriv *priv) : LThread("GetVcsVersions")
	{
		d = priv;
		Run();
	}

	bool ParseVersion(int Result, VersionCtrl type, LString s)
	{
		if (Result)
			return false;

		// printf("s=%s\n", s.Get());
		auto p = s.SplitDelimit();
		switch (type)
		{
			case VcGit:
			{
				if (p.Length() > 2)
				{
					ToolVersion[type] = Ver2Int(p[2]);
					d->Log->Print("Git version: %s\n", p[2].Get());
				}
				break;
			}
			case VcSvn:
			{
				if (p.Length() > 2)
				{
					ToolVersion[type] = Ver2Int(p[2]);
					d->Log->Print("Svn version: %s\n", p[2].Get());
				}
				break;
			}
			case VcHg:
			{
				if (p.Length() >= 5)
				{
					auto Ver = p[4].Strip("()");
					ToolVersion[type] = Ver2Int(Ver);
					d->Log->Print("Hg version: %s\n", Ver.Get());
				}
				break;
			}
			case VcCvs:
			{
				if (p.Length() > 1)
				{
					auto Ver = p[2];
					ToolVersion[type] = Ver2Int(Ver);
					d->Log->Print("Cvs version: %s\n", Ver.Get());
				}
				break;
			}
			default:
				break;
		}

		return false;
	}


	int Main()
	{
		VersionCtrl types[] = {
			VcCvs,
			VcSvn,
			VcHg,
			VcGit
		};

		for (int i=0; i<CountOf(types); i++)
		{
			auto Exe = d->GetVcName(types[i]);
			LSubProcess sub(Exe, "--version");
			if (sub.Start())
			{
				LStringPipe p;
				auto result = sub.Communicate(&p);
				ParseVersion(result, types[i], p.NewLStr());
			}
		}
		
		printf("GetVcsVersions finished.\n");

		return 0;
	}
};

class SshTestThread : public LThread, public LCancel
{
	AppPriv *d;
	
public:
	SshTestThread(AppPriv *priv) :
		LThread("SshTestThread"),
		d(priv)
	{
		Run();
	}
	
	~SshTestThread()
	{
		Cancel();
		WaitForExit();
	}
	
	int Main()
	{
		LSsh ssh([this](auto &hostInfo)
			{
				return LSsh::SshConnect;
			},
			d->Log,
			this);
			
		auto res = ssh.Open("haiku", "user", NULL, true);
		if (!res)
			d->Log->Print("ssh: Open=%i\n", res);
		
		auto c = ssh.CreateConsole(false);
		if (!c)
			d->Log->Print("ssh: c=%p\n", c.Get());
		
		auto ls = c->Command("ls -l");
		d->Log->Print("ssh: ls=%s\n", ls.Get());

		auto ls2 = c->Command("ls -l code");
		d->Log->Print("ssh: ls2=%s\n", ls2.Get());
		
		return 0;
	}
};

class App :
	public LWindow,
	public AppPriv,
	public LDocumentEnv
{
	LAutoPtr<LImageList> ImgLst;
	LBox *FoldersBox = NULL;
	LAutoPtr<SshTestThread> Test;

	bool CallMethod(const char *MethodName, LScriptArguments &Args) override
	{
		if (!Stricmp(MethodName, METHOD_GetContext))
		{
			*Args.GetReturn() = (AppPriv*)this;
			return true;
		}

		return false;
	}

	int ID_OPEN_IN_VSCODE = -1;
	bool AppendItems(LSubMenu *Menu, const char *Param, int Base = 1000) override
	{
		if (!Menu)
			return false;

		Menu->AppendSeparator();
		Menu->AppendItem("Open in vscode", ID_OPEN_IN_VSCODE = Base++);
		return true;
	}

	bool OnMenu(LDocView *View, int Id, void *Context) override
	{
		if (Diff && Id == ID_OPEN_IN_VSCODE)
		{
			LgiTrace("%s:%i - open in vscode\n", _FL);
			
			auto txt = Diff->NameW();
			auto pos = Diff->GetCaret();
					
			auto lnStart = [&]()
			{
				while (	pos > 0 &&
						txt[pos-1] != '\n')
					pos--;
				return txt + pos;
			};
					
			LString ref;
			int add = 2;
			while (auto s = lnStart())
			{
				if (s[0] == '@' && s[1] == '@')
				{
					auto e = Strchr(s, '\n');
					ref = LString(s, e - s);
					break;
				}
						
				if (s == txt)
					break;
				else
					pos--;
				add++;
			}
					
			if (ref)
			{
				auto parts = ref.Strip("@ ").SplitDelimit(" ,-+");
				auto ln = (parts[2].Int() + add);

				// Get currently select file...
				if (auto curFile = Files->GetSelected())
				{
					auto fileLn = LString::Fmt("%s:%i", curFile->GetText(COL_FILENAME), ln);
					LPopupNotification::Message(this, fileLn);

					if (!CommsBus)
					{
						CommsBus.Reset(new LCommsBus(Log));
					}
					if (CommsBus)
					{
						Log->Print("Sending vscode the file/line: %s\n", fileLn.Get());
						CommsBus->SendMsg("vscode.goto", fileLn);
					}
				}
			}

			return true;
		}
      
		return false;
	}

public:
	App()
	{
		LString AppRev;
		AppRev.Printf("%s v%s", AppName, APP_VERSION);
		Name(AppRev);

		LRect r(0, 0, 1400, 800);
		SetPos(r);
		MoveToCenter();
		SetQuitOnClose(true);

		Opts.SerializeFile(false);
		SerializeState(&Opts, "WndPos", true);

		#ifdef WINDOWS
			SetIcon(MAKEINTRESOURCEA(IDI_ICON1));
		#else
			SetIcon("icon32.png", "Development;RevisionControl;");
		#endif

		ImgLst.Reset(LLoadImageList("image-list.png", 16, 16));

		if (Attach(0))
		{
			SetPulse(200);
			DropTarget(true);
			Visible(true);
			
			// Test.Reset(new SshTestThread(this));
		}
	}

	~App()
	{
		Test.Reset();
		SerializeState(&Opts, "WndPos", false);
		SaveFolders();

		// Haiku: wait for the window thread to shutdown cleanly.
		WaitThread();
	}
	
	void OnCreate() override
	{
		if ((Menu = new LMenu))
		{
			Menu->SetPrefAndAboutItems(IDM_OPTIONS, IDM_ABOUT);
			Menu->Attach(this);
			Menu->Load(this, "IDM_MENU");
			if (auto item = Menu->FindItem(IDM_GIT_LOCAL_BRANCHES))
				item->Checked(GitLocalBranchesOnly());
			if (auto item = Menu->FindItem(IDM_GIT_FIRST_PARENT))
				item->Checked(GitFirstParentOnly());
		}

		mainBox      	= new LBox(IDC_TOOLS_BOX,   true,  "ToolsBox");
		FoldersBox      = new LBox(IDC_FOLDERS_BOX, false, "FoldersBox");
		auto CommitsBox = new LBox(IDC_COMMITS_BOX, true,  "CommitsBox");

		auto Tools = new ToolBar;

		mainBox->Attach(this);
		Tools->Attach(mainBox);
		FoldersBox->Attach(mainBox);

		auto FolderLayout = new LTableLayout(IDC_FOLDER_TBL);
		auto c = FolderLayout->GetCell(0, 0, true, 2);
			Tree = new LTree(IDC_TREE, 0, 0, 320, 200);
			Tree->SetImageList(ImgLst, false);
			Tree->ColumnHeaders(true);
			Tree->AddColumn("Folder", 250);
			Tree->AddColumn("Counts", 50);
			Tree->SetDragItem(LItemContainer::ITEM_DRAG_REORDER);
			c->Add(Tree);
		c = FolderLayout->GetCell(0, 1);
			c->Add(new LEdit(IDC_FILTER_FOLDERS));
		c = FolderLayout->GetCell(1, 1);
			c->Add(new LButton(IDC_CLEAR_FILTER_FOLDERS, 0, 0, -1, -1, "x"));
		FolderLayout->Attach(FoldersBox);
		CommitsBox->Attach(FoldersBox);

		int commitCols = 4;
		auto CommitsLayout = new LTableLayout(IDC_COMMITS_TBL);
		c = CommitsLayout->GetCell(0, 0, true, commitCols);
			Commits = new CommitList(IDC_LIST);
			c->Add(Commits);
		c = CommitsLayout->GetCell(0, 1);
			c->Add(new LEdit(IDC_FILTER_COMMITS));
		c = CommitsLayout->GetCell(1, 1);
			c->Add(new LButton(IDC_CLEAR_FILTER_COMMITS, 0, 0, -1, -1, "x"));
		c = CommitsLayout->GetCell(2, 1);
			c->VerticalAlign(LCss::VerticalMiddle);
			c->Add(new LCheckBox(ID_LOCAL_BRANCHES, "Local branches", GitLocalBranchesOnly()));
		c = CommitsLayout->GetCell(3, 1);
			c->PaddingRight("8px");
			c->Add(new LButton(ID_FILTER_BY_AUTHOR, 0, 0, -1, -1, "@author"));
		CommitsLayout->Attach(CommitsBox);
		CommitsLayout->GetCss(true)->Height("40%");

		auto FilesBox = new LBox(IDC_FILES_BOX, false);
		FilesBox->Attach(CommitsBox);

		auto FilesLayout = new LTableLayout(IDC_FILES_TBL);
		c = FilesLayout->GetCell(0, 0, true, 2);
			Files = new LList(IDC_FILES, 0, 0, 200, 200);
			Files->AddColumn("[ ]", 30);
			Files->AddColumn("State", 100);
			Files->AddColumn("Name", 400);
			c->Add(Files);
		c = FilesLayout->GetCell(0, 1);
			c->Add(new LEdit(IDC_FILTER_FILES));
		c = FilesLayout->GetCell(1, 1);
			c->Add(new LButton(IDC_CLEAR_FILTER_FILES, 0, 0, -1, -1, "x"));
		FilesLayout->GetCss(true)->Width("35%");
		FilesLayout->Attach(FilesBox);

		auto MsgBox = new LBox(IDC_MSG_BOX, true);
		MsgBox->Attach(FilesBox);
		
		auto Commit = new CommitCtrls;
		Commit->Attach(MsgBox);
		Commit->GetCss(true)->Height("30%");
		if (Commit->GetViewById(IDC_MSG, Msg))
		{
			auto Tv = dynamic_cast<LTextView3*>(Msg);
			if (Tv)
			{
				Tv->Sunken(true);
				Tv->SetWrapType(L_WRAP_NONE);
			}
		}
		else LAssert(!"No ctrl?");

		Tabs = new LTabView(IDC_TAB_VIEW);
		Tabs->Attach(MsgBox);
		auto Style = "Padding: 0px 8px 8px 0px";
		Tabs->GetCss(true)->Parse(Style);

		auto p = Tabs->Append("Diff");
		p->Append(Diff = new DiffView(IDC_TXT));
		Diff->SetEnv(this);
		Diff->SetWrapType(L_WRAP_NONE);

		p = Tabs->Append("Log");
		p->Append(Log = new LTextLog(IDC_LOG));
		// Log->Sunken(true);
		Log->SetWrapType(L_WRAP_NONE);
		
		SetCtrlValue(ID_UPDATE, true);

		AttachChildren();

		auto f = Opts.LockTag(OPT_Folders, _FL);
		if (!f)
		{
			Opts.CreateTag(OPT_Folders);
			f = Opts.LockTag(OPT_Folders, _FL);
		}
		if (!f)
			return;

		new GetVcsVersions(this);

		for (auto c: f->Children)
		{
			if (c->IsTag(OPT_Folder))
			{
				auto f = new VcFolder(this, c);
				Tree->Insert(f);
			}
		}
		Opts.Unlock();
		
		LRect Large(0, 0, 2000, 200);
		Tree->SetPos(Large);
		Tree->ResizeColumnsToContent();
		
		LItemColumn *col;
		int i = 0, px = 0;
		while ((col = Tree->ColumnAt(i++)))
		{
			px += col->Width();
		}
		
		FoldersBox->Value(MAX(320, px + 20));
		
		// new TestThread();

		// Process command line options
		LString selectFolder;
		if (LAppInst->GetOption("select", selectFolder))
		{
			for (auto item = Tree->GetChild(); item; item = item->GetNext())
			{
				if (auto f = dynamic_cast<VcFolder*>(item))
				{
					auto local = f->GetUri().sPath.RStrip("/");
					printf("paths: '%s' - '%s'\n", local.Get(), selectFolder.Get());
					if (local == selectFolder)
					{
						f->Select(true);
						
						LString gotoItem;
						if (LAppInst->GetOption("goto", gotoItem))
						{
							f->GotoItem(gotoItem);
						}
					}
				}
			}
		}
	}
	
	void SaveFolders()
	{
		auto f = Opts.LockTag(OPT_Folders, _FL);
		if (!f)
			return;

		if (f)
			f->EmptyChildren();

		if (Tree)
		{
			for (auto i: *Tree)
			{
				auto vcf = dynamic_cast<VcFolder*>(i);
				if (vcf)
					f->InsertTag(vcf->Save());
			}
		}

		Opts.Unlock();
		Opts.SerializeFile(true);
	}

	LMessage::Result OnEvent(LMessage *Msg) override
	{
		switch (Msg->Msg())
		{
			#if HAS_LIBSSH
			case M_RESPONSE:
			{
				SshConnection::HandleMsg(Msg);
				break;
			}
			#endif
			case M_HANDLE_CALLBACK:
			{
				LAutoPtr<ProcessCallback> Pc((ProcessCallback*)Msg->A());
				if (Pc)
					Pc->OnComplete();
				break;
			}
		}

		return LWindow::OnEvent(Msg);
	}

	void OnReceiveFiles(LArray<const char*> &Files) override
	{
		for (auto f : Files)
		{
			if (LDirExists(f))
				OpenLocalFolder(f);
		}
	}

	int OnCommand(int Cmd, int Event, OsView Wnd) override
	{
		switch (Cmd)
		{
			case IDM_PATCH_VIEWER:
			{
				OpenPatchViewer(this, &Opts);
				break;
			}
			case IDM_OPEN_LOCAL:
			{
				OpenLocalFolder();
				break;
			}
			case IDM_OPEN_REMOTE:
			{
				OpenRemoteFolder();
				break;
			}
			case IDM_OPEN_DIFF:
			{
				auto s = new LFileSelect;
				s->Parent(this);
				s->Open([this](auto dlg, auto status)
				{
					if (status)
						OpenDiff(dlg->Name());
				});
				break;
			}
			case IDM_OPTIONS:
			{
				auto Dlg = new OptionsDlg(this, Opts);
				Dlg->DoModal(NULL);
				break;
			}
			case IDM_FIND:
			{
				auto i = new LInput(this, "", "Search string:");
				i->DoModal([this, i](auto dlg, auto ctrlId)
				{
					if (ctrlId == IDOK)
					{
						LString::Array Revs;
						Revs.Add(i->GetStr());

						CommitList *cl;
						if (GetViewById(IDC_LIST, cl))
							cl->SelectRevisions(Revs);
					}
				});
				break;
			}
			case IDM_UNTRACKED:
			{
				auto mi = GetMenu()->FindItem(IDM_UNTRACKED);
				if (!mi)
					break;

				// The control is the source of truth: setting its value notifies
				// OnNotify, which mirrors the menu check and refreshes the listing.
				SetCtrlValue(ID_UNTRACKED, !mi->Checked());
				break;
			}
			case IDM_GIT_LOCAL_BRANCHES:
			{
				auto mi = GetMenu()->FindItem(IDM_GIT_LOCAL_BRANCHES);
				if (!mi)
					break;
				SetCtrlValue(ID_LOCAL_BRANCHES, !mi->Checked());
				break;
			}
			case IDM_GIT_FIRST_PARENT:
			{
				auto mi = GetMenu()->FindItem(IDM_GIT_FIRST_PARENT);
				if (!mi)
					break;

				bool enabled = !GitFirstParentOnly();
				LVariant value;
				value = enabled;
				if (!Opts.SetValue(OPT_GitFirstParentOnly, value))
				{
					Log->Print("Failed to update Git history filter.\n");
					mi->Checked(!enabled);
					break;
				}
				mi->Checked(enabled);
				if (!Opts.SerializeFile(true))
					Log->Print("Failed to save Git history filter: %s\n", Opts.GetError());
				if (CurFolder)
					CurFolder->Select(true);
				break;
			}
			case IDM_REFRESH:
			{
				LArray<VcFolder*> Flds;
				Tree->GetSelection(Flds);
				for (auto f: Flds)
					f->Refresh();
				break;
			}
			case IDM_PULL:
			{
				LArray<VcFolder*> Flds;
				Tree->GetSelection(Flds);
				for (auto f: Flds)
					f->Pull();
				break;
			}
			case IDM_PUSH:
			{
				LArray<VcFolder*> Flds;
				Tree->GetSelection(Flds);
				for (auto f: Flds)
					f->Push();
				break;
			}
			case IDM_STATUS:
			{
				LArray<VcFolder*> Flds;
				Tree->GetSelection(Flds);
				for (auto f: Flds)
					f->FolderStatus();
				break;
			}
			case IDM_UPDATE_SUBS:
			{
				LArray<VcFolder*> Flds;
				Tree->GetSelection(Flds);
				for (auto f: Flds)
					f->UpdateSubs();
				break;
				break;
			}
			case IDM_EXIT:
			{
				LCloseApp();
				break;
			}
		}

		return 0;
	}

	void OnPulse() override
	{
		if (Tree)
		{
			for (auto i: *Tree)
				i->OnPulse();
		}
	}

	void OpenLocalFolder(const char *Fld = NULL)
	{
		auto Load = [this](const char *Fld)
		{
			// Check the folder isn't already loaded...
			VcFolder *Has = NULL;
			LArray<VcFolder*> Folders;
			Tree->GetAll(Folders);
			for (auto f: Folders)
			{
				if (f->GetUri().IsFile() &&
					!Stricmp(f->LocalPath().Get(), Fld))
				{
					Has = f;
					break;
				}
			}

			if (Has)
			{
				Has->Select(true);
				LPopupNotification::Message(this,
											LString::Fmt("'%s' is already open",
														Has->LocalPath().Get()));
			}
			else
			{
				LUri u;
				u.SetFile(Fld);
				
				auto f = new VcFolder(this, u.ToString());
				if (f)
				{
					Tree->Insert(f);
					SaveFolders();
				}
			}
		};

		if (!Fld)
		{
			auto s = new LFileSelect;
			s->Parent(this);
			s->OpenFolder([this, Load](auto s, auto status)
			{
				if (status)
					Load(s->Name());
			});
		}
		else Load(Fld);
	}

	void OpenRemoteFolder()
	{
		auto Dlg = new RemoteFolderDlg(this);
		Dlg->DoModal([this, Dlg](auto dlg, auto status)
		{
			if (status)
			{
				auto u = Dlg->Uri;
				if (u(-1) != '/')
					u += "/";

				if (auto f = new VcFolder(this, u))
				{
					f->SetRemotePrompt(Dlg->RemotePrompt);
					Tree->Insert(f);
					SaveFolders();
				}
			}
		});
	}
	
	void OpenDiff(const char *File)
	{
		Tree->Insert(new VcDiffFile(this, File));
	}

	void OnFilterFolders()
	{
		if (!Tree)
			return;

		for (auto i = Tree->GetChild(); i; i = i->GetNext())
		{
			auto n = i->GetText();
			bool vis = !FolderFilter || Stristr(n, FolderFilter.Get()) != NULL;
			i->GetCss(true)->Display(vis ? LCss::DispBlock : LCss::DispNone);
		}

		Tree->UpdateAllItems();
		Tree->Invalidate();
	}

	void OnFilterCommits()
	{
		if (!Commits || !CurFolder)
			return;

		if (CommitFilter)
		{
			// Filtered logging:
			CurFolder->LogFilter(CommitFilter);
		}
		else
		{
			// Regular full logging:
			CurFolder->ClearLog();
			CurFolder->Select(true);
		}
			
	}

	void OnFilterFiles()
	{
		if (auto f = dynamic_cast<VcFolder*>(Tree->Selection()))
		{
			Log->Print("FilterCurrentFiles: %s\n", __FUNCTION__);
			f->FilterCurrentFiles();
		}
	}

	VcFolder *GetCurrent()
	{
		if (!Tree)
			return NULL;
		return dynamic_cast<VcFolder*>(Tree->Selection());
	}

	void SetAuthorFilter(LString email)
	{
		Log->Print("%s:%i - got author '%s'.\n",
			_FL, email.Get());

		if (!email)
			return;

		LViewI *filt;
		if (GetViewById(IDC_FILTER_COMMITS, filt))
		{
			auto p = email.SplitDelimit("@");
			filt->Name(LString("@") + p[0]);
			OnNotify(filt, LNotifyItemClick);
		}
	}

	int OnNotify(LViewI *c, const LNotification &n) override
	{
		switch (c->GetId())
		{
			case IDC_CLEAR_FILTER_FOLDERS:
			{
				SetCtrlName(IDC_FILTER_FOLDERS, nullptr);
				// Fall through
			}
			case IDC_FILTER_FOLDERS:
			{
				if (n.Type == LNotifyEscapeKey)
					SetCtrlName(IDC_FILTER_FOLDERS, nullptr);
					
				LString n = GetCtrlName(IDC_FILTER_FOLDERS);
				if (n != FolderFilter)
				{
					FolderFilter = n;
					OnFilterFolders();
				}
				break;
			}
			case ID_FILTER_BY_AUTHOR:
			{
				if (auto f = GetCurrent())
				{
					Log->Print("%s:%i - getting author...\n", _FL);

					f->GetAuthor(true, [this, f](auto author)
						{
							if (!author.email)
								f->GetAuthor(false, [this](auto &author)
									{
										SetAuthorFilter(author.email);
									});
							else
								SetAuthorFilter(author.email);
						});
				}
				else Log->Print("%s:%i - no current folder.\n", _FL);
				break;
			}
			case IDC_CLEAR_FILTER_COMMITS:
			{
				SetCtrlName(IDC_FILTER_COMMITS, nullptr);
				// Fall through
			}
			case IDC_FILTER_COMMITS:
			{
				if (n.Type == LNotifyEscapeKey)
					SetCtrlName(IDC_FILTER_COMMITS, nullptr);

				LString txt = GetCtrlName(IDC_FILTER_COMMITS);
				if (txt != CommitFilter)
					CommitFilter = txt;

				if (n.Type == LNotifyReturnKey ||
					n.Type == LNotifyItemClick)
					OnFilterCommits();
				break;
			}
			case IDC_CLEAR_FILTER_FILES:
			{
				SetCtrlName(IDC_FILTER_FILES, nullptr);
				// Fall through
			}
			case IDC_FILTER_FILES:
			{
				if (n.Type == LNotifyEscapeKey)
					SetCtrlName(IDC_FILTER_FILES, nullptr);

				LString n = GetCtrlName(IDC_FILTER_FILES);
				if (n != FileFilter)
				{
					FileFilter = n;
					OnFilterFiles();
				}
				break;
			}
			case IDC_FILES:
			{
				switch (n.Type)
				{
					case LNotifyItemColumnClicked:
					{
						int Col = -1;
						LMouse m;
						if (Files->GetColumnClickInfo(Col, m))
						{
							if (Col == 0)
							{
								// Select / deselect all check boxes..
								List<VcFile> n;
								if (Files->GetAll(n))
								{
									bool Checked = false;
									for (auto f: n)
										Checked |= f->Checked() > 0;
									for (auto f: n)
										f->Checked(Checked ? 0 : 1);
								}
							}
							else if (Col == COL_STATE)
							{
								Files->Sort(COL_STATE);
							}
						}
						break;
					}
					default:
						break;
				}
				break;
			}
			case ID_OPEN:
			{
				OpenLocalFolder();
				break;
			}
			case IDC_TREE:
			{
				switch ((int)n.Type)
				{
					case LNotifyContainerClick:
					{
						LMouse m;
						c->GetMouse(m);
						if (m.Right())
						{
							LSubMenu s;
							s.AppendItem("Add Local", IDM_ADD_LOCAL);
							s.AppendItem("Add Remote", IDM_ADD_REMOTE);
							s.AppendItem("Add Diff File", IDM_ADD_DIFF_FILE);
							int Cmd = s.Float(c->GetLView(), m);
							switch (Cmd)
							{
								case IDM_ADD_LOCAL:
								{
									OpenLocalFolder();
									break;
								}
								case IDM_ADD_REMOTE:
								{
									OpenRemoteFolder();
									break;
								}
								case IDM_ADD_DIFF_FILE:
								{
									auto s = new LFileSelect;
									s->Parent(this);
									s->Open([this](auto dlg, auto status)
									{
										if (status)
											OpenDiff(dlg->Name());
									});
									break;
								}
							}
						}
						break;
					}
					case LvcCommandStart:
					{
						SetCtrlEnabled(ID_PUSH, false);
						SetCtrlEnabled(ID_PULL, false);
						SetCtrlEnabled(ID_PULL_ALL, false);
						break;
					}
					case LvcCommandEnd:
					{
						SetCtrlEnabled(ID_PUSH, true);
						SetCtrlEnabled(ID_PULL, true);
						SetCtrlEnabled(ID_PULL_ALL, true);
						break;
					}
					default:
						break;
				}
				break;
			}
			case IDC_COMMIT_AND_PUSH:
			case IDC_COMMIT:
			{
				auto BuildFix = GetCtrlValue(IDC_BUILD_FIX);
				const char *Msg = GetCtrlName(IDC_MSG);
				if (BuildFix || ValidStr(Msg))
				{
					auto Sel = Tree->Selection();
					if (Sel)
					{
						VcFolder *f = dynamic_cast<VcFolder*>(Sel);
						if (!f)
						{
							for (auto p = Sel->GetParent(); p; p = p->GetParent())
							{
								f = dynamic_cast<VcFolder*>(p);
								if (f)
									break;
							}
						}
						if (f)
						{
							auto Branch = GetCtrlName(IDC_BRANCH);
							bool AndPush = c->GetId() == IDC_COMMIT_AND_PUSH;
							f->Commit(BuildFix ? DEFAULT_BUILD_FIX_MSG : Msg, ValidStr(Branch) ? Branch : NULL, AndPush);
						}
					}
				}
				else LgiMsg(this, "No message for commit.", AppName);
				break;
			}
			case IDC_EDIT_AUTHOR:
			{
				if (auto f = GetCurrent())
				{
					auto dlg = new EditAuthor(f);
					dlg->DoModal(NULL);
				}
				break;
			}
			case ID_PUSH:
			{
				if (auto f = GetCurrent())
					f->Push();
				break;
			}
			case ID_PULL:
			{
				if (auto f = GetCurrent())
					f->Pull();
				break;
			}
			case ID_PULL_ALL:
			{
				LArray<VcFolder*> Folders;
				Tree->GetAll(Folders);
				bool AndUpdate = GetCtrlValue(ID_UPDATE) != 0;
				
				for (auto f : Folders)
				{
					f->Pull(AndUpdate, LogSilo);
				}
				break;
			}
			case ID_STATUS:
			{
				LArray<VcFolder*> Folders;
				Tree->GetAll(Folders);
				for (auto f : Folders)
				{
					f->FolderStatus();
				}
				break;
			}
			case ID_BRANCHES:
			{
				if (n.Type == LNotifyValueChanged)
				{
					auto f = dynamic_cast<VcFolder*>(Tree->Selection());
					auto branch = c->Name();
					if (!f || !branch)
					{
						Log->Print("%s:%i - Missing param: %p %p\n", _FL, f, branch);
						break;
					}
					
					if (f->GetCurrentBranch() != branch)
						f->Checkout(branch, true);
				}
				break;
			}
			case ID_BRANCH_EDIT:
			{
				if (n.Type == LNotifyItemClick)
				{
					LArray<VcFolder*> sel;
					if (Tree->GetSelection(sel))
					{
						auto dlg = new BranchEditDlg(sel.First());
						dlg->DoModal(nullptr);
					}
				}
				break;
			}
			case ID_CHERRY_PICK:
			{
				LArray<VcFolder*> sel;
				if (Tree->GetSelection(sel))
				{
					if (auto dlg = new CherryPickDlg(sel.First()))
						dlg->DoModal([this, dlg, folder = sel.First()](auto autoPtr, auto code)
							{
								if (!code)
									return;
								
								folder->CherryPick(dlg->commit.hash, dlg->commit.message, dlg->mergeParentIdx);
							});
				}
				else LPopupNotification::Message(this, "Select a folder first...");
				break;
			}
			case IDC_LIST:
			{
				switch (n.Type)
				{
					case LNotifyItemColumnClicked:
					{
						int Col = -1;
						LMouse Ms;
						Commits->GetColumnClickInfo(Col, Ms);
						SortCommits(Col);
						break;
					}
					case LNotifyItemDoubleClick:
					{
						auto f = dynamic_cast<VcFolder*>(Tree->Selection());
						if (!f)
							break;

						LArray<VcCommit*> s;
						if (Commits->GetSelection(s) && s.Length() == 1)
							f->Checkout(s[0]->GetRev(), false);
						break;
					}
					default:
						break;
				}
				break;
			}
			case ID_LOCAL_BRANCHES:
			{
				if (n.Type != LNotifyValueChanged)
					break;

				bool enabled = c->Value() != 0;
				if (enabled == GitLocalBranchesOnly())
					break;

				LVariant value;
				value = enabled;
				if (!Opts.SetValue(OPT_GitLocalBranchesOnly, value))
				{
					Log->Print("Failed to update Git history filter.\n");
					c->Value(!enabled);
					break;
				}
				if (auto m = GetMenu())
					if (auto mi = m->FindItem(IDM_GIT_LOCAL_BRANCHES))
						mi->Checked(enabled);
				if (!Opts.SerializeFile(true))
					Log->Print("Failed to save Git history filter: %s\n", Opts.GetError());
				if (CurFolder)
					CurFolder->Select(true);
				break;
			}
			case ID_UNTRACKED:
			{
				if (n.Type != LNotifyValueChanged)
					break;

				if (auto m = GetMenu())
					if (auto mi = m->FindItem(IDM_UNTRACKED))
						mi->Checked(c->Value() != 0);

				LArray<VcFolder*> Flds;
				Tree->GetSelection(Flds);
				for (auto f : Flds)
					f->Refresh();

				break;
			}
		}

		return 0;
	}
};

struct SshHost : public LTreeItem
{
	LXmlTag *t;
	LString Host, User, Pass, RemotePrompt;

	SshHost(LXmlTag *tag = NULL)
	{
		t = tag;
		if (t)
		{
			Serialize(false);
			SetText(Host);
		}
	}

	void Serialize(bool WriteToTag)
	{
		if (WriteToTag)
		{
			LUri u;
			u.sProtocol = "ssh";
			u.sHost = Host;
			u.sUser = User;
			u.sPass = Pass;
			t->SetContent(u.ToString());
			t->SetAttr(OPT_RemotePrompt, RemotePrompt);
		}
		else
		{
			LUri u(t->GetContent());
			if (!Stricmp(u.sProtocol.Get(), "ssh"))
			{
				Host = u.sHost;
				User = u.sUser;
				Pass = u.sPass;
			}

			if (auto s = t->GetAttr(OPT_RemotePrompt))
				RemotePrompt = s;
			else
				RemotePrompt.Empty();
		}
	}
};

RemoteFolderDlg::RemoteFolderDlg(App *application) : app(application), root(NULL), newhost(NULL), tree(NULL)
{
	SetParent(app);
	LoadFromResource(ID_REMOTE_FOLDER);

	if (GetViewById(ID_HOSTS, tree))
	{
		printf("tree=%p\n", tree);

		tree->Insert(root = new SshHost());
		root->SetText("Ssh Hosts");
	}
	else return;
	
	LViewI *v;
	if (GetViewById(ID_HOSTNAME, v))
		v->Focus(true);

	Ui.Map("Host", ID_HOSTNAME);
	Ui.Map("User", ID_USER);
	Ui.Map("Password", ID_PASS);

	if (auto hosts = app->Opts.LockTag(OPT_Hosts, _FL))
	{
		SshHost *h;
		for (auto c: hosts->Children)
			if (c->IsTag(OPT_Host) && (h = new SshHost(c)))
				root->Insert(h);
		app->Opts.Unlock();
	}

	root->Insert(newhost = new SshHost());
	newhost->SetText("New Host");
	root->Expanded(true);
	newhost->Select(true);
}

RemoteFolderDlg::~RemoteFolderDlg()
{
}

int RemoteFolderDlg::OnNotify(LViewI *Ctrl, const LNotification &n)
{
	SshHost *cur = tree ? dynamic_cast<SshHost*>(tree->Selection()) : NULL;

	#define CHECK_SPECIAL() \
		if (cur == newhost) \
		{ \
			root->Insert(cur = new SshHost()); \
			cur->Select(true); \
		} \
		if (cur == root) \
			break;

	switch (Ctrl->GetId())
	{
		case ID_HOSTS:
		{
			switch (n.Type)
			{
				case LNotifyItemSelect:
				{
					bool isRoot = cur == root;
					SetCtrlEnabled(ID_HOSTNAME, !isRoot);
					SetCtrlEnabled(ID_USER, !isRoot);
					SetCtrlEnabled(ID_PASS, !isRoot);
					SetCtrlEnabled(ID_DELETE, !isRoot && !(cur == newhost));
					
					SetCtrlName(ID_HOSTNAME, cur ? cur->Host.Get() : NULL);
					SetCtrlName(ID_USER, cur ? cur->User.Get() : NULL);
					SetCtrlName(ID_PASS, cur ? cur->Pass.Get() : NULL);
					SetCtrlName(ID_REMOTE_PROMPT, cur ? cur->RemotePrompt.Get() : NULL);
					break;
				}
				default:
					break;
			}			
			break;
		}
		case ID_HOSTNAME:
		{
			CHECK_SPECIAL()
			if (cur)
			{
				cur->Host = Ctrl->Name();
				cur->SetText(cur->Host ? cur->Host : "<empty>");
			}
			break;
		}
		case IDC_DELETE:
		{
			auto sel = tree ? dynamic_cast<SshHost*>(tree->Selection()) : NULL;
			if (!sel)
				break;

			LXmlTag *hosts = app->Opts.LockTag(OPT_Hosts, _FL);
			if (!hosts)
			{
				LAssert(!"Couldn't lock tag.");
				break;
			}

			if (hosts->Children.HasItem(sel->t))
			{
				sel->t->RemoveTag();
				DeleteObj(sel->t);
				delete sel;
			}
			
			app->Opts.Unlock();
			break;
		}
		case ID_USER:
		{
			CHECK_SPECIAL()
			if (cur)
				cur->User = Ctrl->Name();
			break;
		}
		case ID_PASS:
		{
			CHECK_SPECIAL()
			if (cur)
				cur->Pass = Ctrl->Name();
			break;
		}
		case ID_REMOTE_PROMPT:
		{
			CHECK_SPECIAL()
			if (cur)
				cur->RemotePrompt = Ctrl->Name();
			break;
		}
		case IDOK:
		{
			LXmlTag *hosts;
			if (!(hosts = app->Opts.LockTag(OPT_Hosts, _FL)))
			{
				if (!(app->Opts.CreateTag(OPT_Hosts) && (hosts = app->Opts.LockTag(OPT_Hosts, _FL))))
					break;
			}
			LAssert(hosts != NULL);
			
			for (auto i = root->GetChild(); i; i = i->GetNext())
			{
				SshHost *h = dynamic_cast<SshHost*>(i);
				if (!h || h == newhost)
					continue;

				if (h->t)
					;
				else if ((h->t = new LXmlTag(OPT_Host)))
					hosts->InsertTag(cur->t);
				else
					return false;

				h->Serialize(true);
			}

			app->Opts.Unlock();

			LUri u;
			u.sProtocol = "ssh";
			u.sHost = GetCtrlName(ID_HOSTNAME);
			u.sUser = GetCtrlName(ID_USER);
			u.sPass = GetCtrlName(ID_PASS);
			u.sPath = GetCtrlName(ID_REMOTE_PATH);
			Uri = u.ToString();
			RemotePrompt = GetCtrlName(ID_REMOTE_PROMPT);

			// Fall through
		}
		case IDCANCEL:
		{
			EndModal(Ctrl->GetId() == IDOK);
			break;
		}
	}

	return 0;
}

const char* toString(VersionCtrl v)
{
	switch (v)
	{
		case VcCvs: return "VcCvs";
		case VcSvn: return "VcSvn";
		case VcGit: return "VcGit";
		case VcHg:  return "VcHg";

		case VcPending: return "VcPending";
		case VcError: return "VcError";
		
		default: break;
	}

	return "VcNone";
}

//////////////////////////////////////////////////////////////////
#include "lgi/common/IniFile.h"
void LIniFileTest()
{
	auto fn = "C:\\Users\\Matthew\\temp\\mercurial.ini";
	LIniFile ini(nullptr, fn);
	LAssert(ini);
	auto user = ini.Get("ui", "username");
	LAssert(user.Find("fret@memecode.com")>=0);
	ini.Set("ui", "username", "Matthew Allen2 <fret@memecode.com>");
	auto res = ini.Write();
	LAssert(res);
}

int LgiMain(OsAppArguments &AppArgs)
{
	LApp a(AppArgs, AppName);
	if (a.IsOk())
	{
		// LStructuredLog::UnitTest();
		// LIniFileTest();

		a.AppWnd = new App;
		a.Run();
		
		DeleteObj(a.AppWnd);
	}

	LAssert(VcCommit::Instances == 0);
	return 0;
}
