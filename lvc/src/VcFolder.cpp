#include "Lvc.h"
#include "GraphProfile.h"
#include "GraphGeometry.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "lgi/common/ClipBoard.h"
#include "lgi/common/Json.h"
#include "lgi/common/ProgressDlg.h"
#include "lgi/common/IniFile.h"
#include "lgi/common/PopupNotification.h"
#include "lgi/common/Http.h"

#include "resdefs.h"

#ifndef CALL_MEMBER_FN
#define CALL_MEMBER_FN(object,ptrToMember)  ((object).*(ptrToMember))
#endif

#define MAX_AUTO_RESIZE_ITEMS	2000
#define PROFILE_FN				0
#if PROFILE_FN
#define PROF(s) Prof.Add(s)
#else
#define PROF(s)
#endif

static void TraceFiles(const char *event, const char *folder, const char *format, ...)
{
	static const bool enabled = std::getenv("LVC_TRACE_FILES") != nullptr;
	if (!enabled)
		return;

	std::fprintf(stderr, "[lvc-files] %s folder='%s' ", event, folder ? folder : "");
	va_list args;
	va_start(args, format);
	std::vfprintf(stderr, format, args);
	va_end(args);
	std::fputc('\n', stderr);
}

static const char *LocalGitStatusCommand(bool showUntracked)
{
	return showUntracked ?
		"status --porcelain -z --untracked-files=all" :
		"status --porcelain -z --untracked-files=no";
}

class LRemoteUrl : public LDialog
{
public:
	LString url;

	LRemoteUrl(LView *parent, LString init)
	{
		SetParent(parent);
		url = init;
		
		LoadFromResource(ID_REMOTE_DLG);
		SetCtrlName(ID_URL, url);
	}
	
	int OnNotify(LViewI *Ctrl, const LNotification &n) override
	{
		switch (Ctrl->GetId())
		{
			case ID_COPY:
			{
				LClipBoard clip(this);
				clip.Text(url = GetCtrlName(ID_URL));
				break;
			}
			case ID_CHANGE:
			{
				url = GetCtrlName(ID_URL);
				EndModal(true);
				break;
			}
			case IDOK:
			{
				EndModal(false);
				break;
			}
		}
		
		return 0;
	}
};

class TmpFile : public LFile
{
	int Status;
	LString Hint;
	
public:
	TmpFile(const char *hint = nullptr)
	{
		Status = 0;
		if (hint)
			Hint = hint;
		else
			Hint = "_lvc";
	}
	
	LFile &Create()
	{
		LFile::Path p(LSP_TEMP);
		p += Hint;
		
		do
		{
			char s[256];
			sprintf_s(s, sizeof(s), "../%s%i.tmp", Hint.Get(), LRand());
			p += s;
		}
		while (p.Exists());
	
		Status = LFile::Open(p.GetFull(), O_READWRITE);
		return *this;
	}
};

bool TerminalAt(LString Path)
{
	#if defined(MAC)
		const char *Locations[] = {
			"/System/Applications/Utilities/Terminal.app",
			"/Applications/Utilities/Terminal.app",
			NULL
		};
		for (size_t i=0; Locations[i]; i++)
		{
			if (LFileExists(Locations[i]))
			{
				LString term;
				term.Printf("%s/Contents/MacOS/Terminal", Locations[i]);
				return LExecute(term, Path);
			}
		}
	#elif defined(WINDOWS)
		TCHAR w[MAX_PATH_LEN];
		auto r = GetWindowsDirectory(w, CountOf(w));
		if (r > 0)
		{
			LFile::Path p = LString(w);
			p += "system32\\cmd.exe";
			FileDev->SetCurrentFolder(Path);
			return LExecute(p.c_str());
		}
	#elif defined(LINUX)
	    if (!LExecute("xdg-terminal-exec", nullptr, Path))
			LExecute("gnome-terminal", nullptr, Path);
	#endif

	return false;
}

int Ver2Int(LString v)
{
	auto p = v.Split(".");
	int i = 0;
	for (auto s : p)
	{
		auto Int = s.Int();
		if (Int < 256)
		{
			i <<= 8;
			i |= (uint8_t)Int;
		}
		else
		{
			LAssert(0);
			return 0;
		}
	}
	return i;
}

int ToolVersion[VcMax] = {0};

#define DEBUG_READER_THREAD		0
#if DEBUG_READER_THREAD
	#define LOG_READER(...) printf(__VA_ARGS__)
#else
	#define LOG_READER(...)
#endif

ReaderThread::ReaderThread(VersionCtrl vcs, LAutoPtr<LSubProcess> p, LStream *out)
	: LThread("ReaderThread")
	#if DEBUG_SLOG
	, sLog(LStructuredLog::TNetworkEndpoint, LStructuredLog::sDefaultEndpoint, true)
	#endif
{
	Vcs = vcs;
	Process = p;
	Out = out;
	Result = -1;
	FilterCount = 0;

	// We don't start this thread immediately... because the number of threads is scaled to the system
	// resources, particularly CPU cores.
}

ReaderThread::~ReaderThread()
{
	Out = NULL;
	while (!IsExited())
		LSleep(1);
}

const char *HgFilter = "We\'re removing Mercurial support";
const char *CvsKill = "No such file or directory";

int ReaderThread::OnLine(char *s, ssize_t len)
{
	switch (Vcs)
	{
		case VcHg:
		{
			if (strnistr(s, HgFilter, len))
				FilterCount = 4;
			if (FilterCount > 0)
			{
				FilterCount--;
				return 0;
			}
			else if (LString(s, len).Strip().Equals("remote:"))
			{
				return 0;
			}
			break;
		}
		case VcCvs:
		{
			if (strnistr(s, CvsKill, len))
				return -1;
			break;
		}
		default:
			break;
	}

	return 1;
}

bool ReaderThread::OnData(char *Buf, ssize_t &r)
{
	#if DEBUG_SLOG
	sLog.Log("OnData:", LString(Buf, r));
	#else
	LOG_READER("OnData %i\n", (int)r);
	#endif
	
	#if 1
	char *Start = Buf;
	for (char *c = Buf; c < Buf + r;)
	{
		bool nl = *c == '\n';
		c++;
		if (nl)
		{
			int Result = OnLine(Start, c - Start);
			if (Result < 0)
			{
				// Kill process and exit thread.
				Process->Kill();
				return false;
			}
			if (Result == 0)
			{
				ssize_t LineLen = c - Start;
				ssize_t NextLine = c - Buf;
				ssize_t Remain = r - NextLine;
				if (Remain > 0)
					memmove(Start, Buf + NextLine, Remain);
				r -= LineLen;
				c = Start;
			}
			else Start = c;
		}
	}
	#endif

	Out->Write(Buf, r);
	return true;
}

int ReaderThread::Main()
{
	bool b = Process->Start(true, false);
	if (!b)
	{
		LString s("Process->Start failed.\n");
		Out->Write(s.Get(), s.Length(), ErrSubProcessFailed);
		return ErrSubProcessFailed;
	}

	char Buf[4 << 10];
	ssize_t r;
	
	#if DEBUG_SLOG
	sLog.Log("ReaderThread starting loop", LCurrentThreadId());
	#else
	LOG_READER("%s:%i - starting reader loop, pid=%i\n", _FL, Process->Handle());
	#endif
	while (Process->IsRunning())
	{
		if (Out)
		{
			#if DEBUG_SLOG
			sLog.Log("starting read.");
			#else
			LOG_READER("%s:%i - starting read.\n", _FL);
			#endif
			
			r = Process->Read(Buf, sizeof(Buf));
			
			#if DEBUG_SLOG
			sLog.Log("read:", LString(Buf, r));
			#else
			LOG_READER("%s:%i - read=%i.\n", _FL, (int)r);
			#endif
			
			if (r > 0)
			{
				if (!OnData(Buf, r))
					return -1;
			}
		}
		else
		{
			Process->Kill();
			return -1;
			break;
		}
	}

	#if DEBUG_SLOG
	sLog.Log("process loop done");
	#else
	LOG_READER("%s:%i - process loop done.\n", _FL);
	#endif
	if (Out)
	{
		while ((r = Process->Read(Buf, sizeof(Buf))) > 0)
		{
			#if DEBUG_SLOG
			sLog.Log("post loop read:", LString(Buf, r));
			#endif
			OnData(Buf, r);
		}
	}

	#if DEBUG_SLOG
	sLog.Log("loop done");
	#else
	LOG_READER("%s:%i - loop done.\n", _FL);
	#endif
	Result = (int) Process->GetExitValue();
	#if _DEBUG
	if (Result)
	{
		#if DEBUG_SLOG
		sLog.Log("process exit code:", Result);
		#else
		printf("%s:%i - Process err: %i 0x%x\n", _FL, Result, Result);
		#endif
	}
	#endif
	
	return Result;
}

/////////////////////////////////////////////////////////////////////////////////////////////
int VcFolder::CmdMaxThreads = 0;
int VcFolder::CmdActiveThreads = 0;

void VcFolder::Init(AppPriv *priv)
{
	if (!CmdMaxThreads)
		CmdMaxThreads = LAppInst->GetCpuCount();

	d = priv;

	Expanded(false);
	Insert(Tmp = new LTreeItem);
	Tmp->SetText("Loading...");

	LAssert(d != NULL);
}

VcFolder::VcFolder(AppPriv *priv, const char *uri)
{
	Init(priv);
	Uri.Set(uri);
	GetType();
}

VcFolder::VcFolder(AppPriv *priv, LXmlTag *t)
{
	Init(priv);
	Serialize(t, false);
}

VcFolder::~VcFolder()
{
	if (d->CurFolder == this)
		d->CurFolder = NULL;

	Log.DeleteObjects();
}

VersionCtrl VcFolder::GetType()
{
	if (Type == VcNone)
		Type = d->DetectVcs(this);
	return Type;
}

LUri VcFolder::GetUri()
{
	// Check the path ends in a dir separator, other adding paths to the URI 
	// won't work correctly.
	if (Uri.sPath.Length() > 0)
		LAssert(Uri.sPath(-1) == '/');

	return Uri;
}

bool VcFolder::IsLocal()
{
	return Uri.IsProtocol("file");
}

LString VcFolder::LocalPath()
{
	if (!Uri.IsProtocol("file") || Uri.sPath.IsEmpty())
	{
		LAssert(!"Shouldn't call this if not a file path.");
		return LString();
	}

	return Uri.LocalPath();
}

const char *VcFolder::GetText(int Col)
{
	switch (Col)
	{
		case 0:
		{
			if (Uri.IsFile())
				Cache = LocalPath();
			else
				Cache.Printf("%s%s", Uri.sHost.Get(), Uri.sPath.Get());

			if (Cmds.Length())
				Cache += " (...)";

			return Cache;
		}
		case 1:
		{
			CountCache.Printf("%i/%i", Unpulled, Unpushed);
			CountCache = CountCache.Replace("-1", "--");
			return CountCache;
		}
	}

	return NULL;
}

bool VcFolder::Serialize(LXmlTag *t, bool Write)
{
	if (Write)
	{
		t->SetContent(Uri.ToString());
		t->SetAttr(OPT_RemotePrompt, RemotePrompt);
	}
	else
	{
		LString s = t->GetContent();
		bool isUri = s.Find("://") >= 0;
		if (isUri)
			Uri.Set(s);
		else
			Uri.SetFile(s);

		if (Uri.sPath.Length() > 0)
		{
			if (Uri.sPath(-1) != '/')
				Uri.sPath += "/";
		}

		if (auto s = t->GetAttr(OPT_RemotePrompt))
			RemotePrompt = s;
		else
			RemotePrompt.Empty();
	}
	return true;
}

LXmlTag *VcFolder::Save()
{
	auto t = new LXmlTag(OPT_Folder);
	if (t)
		Serialize(t, true);
	return t;
}

const char *VcFolder::GetVcName()
{
	if (!VcCmd)
		VcCmd = d->GetVcName(GetType());
	return VcCmd;
}

char VcFolder::GetPathSep()
{
	if (Uri.IsFile())
		return DIR_CHAR;

	return '/'; // FIXME: Assumption is that the remote system is unix based.
}

bool VcFolder::RunCmd(const char *Args, LoggingType Logging, std::function<void(Result)> Callback)
{
	Result Ret;
	Ret.Code = -1;

	const char *Exe = GetVcName();
	if (!Exe || CmdErrors > 2)
		return false;

	if (Uri.IsFile())
	{
		new ProcessCallback(Exe,
							Args,
							LocalPath(),
							Logging == LogNone ? d->Log : NULL, 
							GetTree()->GetWindow(),
							Callback);
	}
	else
	{
		LAssert(!"Impl me.");
		return false;
	}

	return true;
}

#if HAS_LIBSSH
SshConnection::LoggingType Convert(LoggingType t)
{
	switch (t)
	{
		case LogNormal:
		case LogSilo:
			return SshConnection::LogInfo;
		case LogDebug:
			return SshConnection::LogDebug;
		default:
			break;
	}
	return SshConnection::LogNone;
}
#endif

bool VcFolder::StartCmd(const char *RawArgs, ParseFn Parser, ParseParams *Params, LoggingType Logging)
{
	const char *Exe = GetVcName();
	if (!Exe)
		return false;
	if (CmdErrors > 2)
		return false;

	LString Args;
	if (auto NoPipe = NoPipeOpt())
		Args.Printf("%s%s", NoPipe, RawArgs);
	else
		Args = RawArgs;

	if (Uri.IsFile())
	{
		if (d->Log && Logging != LogSilo)
			d->Log->Print("%s %s\n", Exe, Args.Get());

		LAutoPtr<LSubProcess> Process(new LSubProcess(Exe, Args));
		if (!Process)
			return false;

		Process->SetInitFolder(Params && Params->AltInitPath ? Params->AltInitPath : LocalPath());
		#if 0//def MAC
			// Mac GUI apps don't share the terminal path, so this overrides that and make it work
			auto Path = LGetPath();
			if (Path.Length())
			{
				LString Tmp = LString(LGI_PATH_SEPARATOR).Join(Path);
				printf("Tmp='%s'\n", Tmp.Get());
				Process->SetEnvironment("PATH", Tmp);
			}
		#endif

		LString::Array Ctx;
		Ctx.SetFixedLength(false);
		Ctx.Add(LocalPath());
		Ctx.Add(Exe);
		Ctx.Add(Args);
		LAutoPtr<Cmd> c(new Cmd(Ctx, Logging, d->Log));
		if (!c)
			return false;

		c->PostOp = Parser;
		c->Params.Reset(Params);
		c->Rd.Reset(new ReaderThread(GetType(), Process, c));
		Cmds.Add(c.Release());
	}
	else
	{
		#if HAS_LIBSSH
		auto c = d->GetConnection(Uri.ToString(), RemotePrompt);
		if (!c)
			return false;
		
		LString exeLeaf = LGetLeaf(Exe);
		if (!c->Command(this, exeLeaf, Args, Parser, Params, Convert(Logging)))
			return false;
		#endif
	}

	Update();
	return true;
}

int LogDateCmp(LListItem *a, LListItem *b, NativeInt Data)
{
	auto A = dynamic_cast<VcCommit*>(a);
	auto B = dynamic_cast<VcCommit*>(b);

	if ((A != NULL) ^ (B != NULL))
	{
		// This handles keeping the "working folder" list item at the top
		return (A != NULL) - (B != NULL);
	}

	// Sort the by date from most recent to least
	return -A->GetTs().Compare(&B->GetTs());
}

void VcFolder::AddGitName(LString Hash, LString Name)
{
	if (!Hash || !Name)
	{
		LAssert(!"Param error");
		return;
	}

	GitNames.Add(Hash, Name);
}

LString VcFolder::GetGitNames(LString Hash)
{
	return GitNames.Find(Hash);
}

bool VcFolder::ParseBranches(int Result, LString s, ParseParams *Params)
{
	if (GetType() == VcGit && GitRefsRefreshPending)
	{
		// A Git operation finished while this snapshot was being read.
		IsBranches = StatusNone;
		RefreshGitRefs();
		return false;
	}

	if (Result && GetType() == VcGit)
	{
		IsBranches = StatusError;
		OnCmdError(s, "Failed to read branches.");
		return false;
	}

	Branches.DeleteObjects();

	switch (GetType())
	{
		case VcGit:
		{
			GitNames.Empty();
			auto a = s.SplitDelimit("\r\n");
			for (auto &l: a)
			{
				LString::Array c;
				auto s = l.Get();
				while (*s && IsWhite(*s))
					s++;
				bool IsCur = *s == '*';
				if (IsCur)
					s++;
				while (*s && IsWhite(*s))
					s++;
				if (*s == '(')
				{
					s++;
					auto e = strchr(s, ')');
					if (e)
					{
						c.New().Set(s, e - s);
						e++;
						c += LString(e).SplitDelimit(" \t");
					}
				}
				else
				{
					c = LString(s).SplitDelimit(" \t");
				}
				
				if (c.Length() < 1)
				{
					d->Log->Print("%s:%i - Too few parts in line '%s'\n", _FL, l.Get());
					continue;
				}

				// Symbolic refs have no commit hash, e.g. 'origin/HEAD -> origin/master'
				if (c.Length() < 2 || c[1].Equals("->"))
					continue;

				// With 'branch -a' remote refs are listed as 'remotes/<remote>/<branch>'
				bool isRemote = c[0].Find("remotes/") == 0;
				if (isRemote)
					c[0] = c[0](8, -1);

				if (IsCur)
					SetCurrentBranch(c[0]);

				AddGitName(c[1], c[0]);
				auto branch = new VcBranch(c[0], c[1]);
				branch->Remote = isRemote;
				Branches.Add(c[0], branch);
			}
			break;
		}
		case VcHg:
		{
			auto a = s.SplitDelimit("\r\n");
			for (auto b: a)
			{
				if (b.Find("inactive") > 0)
					continue;
			
				auto name = b(0, 28).Strip();
				auto refs = b(28, -1).SplitDelimit()[0].SplitDelimit(":");
				if (refs.Length())
				{
					auto branch = Branches.Find(name);
					if (branch)
						branch->Hash = refs.Last();
					else
						Branches.Add(name, new VcBranch(name, refs.Last()));
				}
			}

			if (Params && Params->Str.Equals("CountToTip"))
				CountToTip();
			break;
		}
		default:
		{
			break;
		}
	}

	IsBranches = Result ? StatusError : StatusLoaded;
	OnBranchesChange();
	return false;
}

void VcFolder::RefreshGitRefs()
{
	if (IsBranches == StatusActive)
	{
		GitRefsRefreshPending = true;
		return;
	}

	GitRefsRefreshPending = false;
	GetBranches(true, true);
	if (IsBranches != StatusActive)
		OnCmdError(LString(), "Failed to start Git branch refresh.");
}

void VcFolder::GetRemoteUrl(ParseParams::TCallback Callback)
{
	LAutoPtr<ParseParams> p(new ParseParams(std::move(Callback)));

	switch (GetType())
	{
		case VcGit:
		{
			StartCmd("config --get remote.origin.url", NULL, p.Release());
			break;
		}
		case VcSvn:
		{
			StartCmd("info --show-item=url", NULL, p.Release());
			break;
		}
		case VcHg:
		{
			StartCmd("paths default", NULL, p.Release());
			break;
		}
		default:
			NoImplementation(_FL);
			break;
	}
}

void VcFolder::SetRemoteUrl(LString newUrl, ParseParams::TCallback Callback)
{
	LAutoPtr<ParseParams> p;
	if (Callback)
		p.Reset(new ParseParams(std::move(Callback)));

	switch (GetType())
	{
		case VcGit:
		{
			// git remote set-url origin <NEW_GIT_URL_HERE>
			auto args = LString::Fmt("remote set-url origin %s", newUrl.Get());
			StartCmd(args, NULL, p.Release());
			break;
		}
		case VcHg:
		{
			GetConfigFile(true, false, [this, newUrl](auto configPath)
				{
					LIniFile config(nullptr, configPath);
					if (config.Set("paths", "default", newUrl))
						config.Write();
					else
						LPopupNotification::Message(GetTree()->GetWindow(), "Failed to set path.");
				});

			break;
		}
		/*
		case VcSvn:
		{
			StartCmd("info --show-item=url", NULL, p.Release());
			break;
		}
		*/
		default:
			NoImplementation(_FL);
			break;
	}
}

LString VcFolder::DiffContextOption()
{
	LString opt = "";
	
	LVariant diffPad;
	if (d->Opts.GetValue(OPT_DiffPad, diffPad) &&
		!diffPad.IsNull())
	{
		opt.Printf(" -U%i", diffPad.CastInt32());
	}
	
	return opt;
}

void VcFolder::SelectCommit(LWindow *Parent, LString Commit, LString Path)
{
	bool requireFullMatch = true;
	if (GetType() == VcGit)
		requireFullMatch = false;

	// This function find the given commit and selects it such that the diffs are displayed in the file list
	VcCommit *ExistingMatch = NULL;
	for (auto c: Log)
	{
		char *rev = c->GetRev();
		bool match = requireFullMatch ? Commit.Equals(rev) : Strstr(rev, Commit.Get()) != NULL;
		if (match)
		{
			ExistingMatch = c;
			break;
		}
	}
	
	FileToSelect = Path;
	if (ExistingMatch)
	{
		ExistingMatch->Select(true);
	}
	else
	{
		// If the commit isn't there, it's likely that the log item limit was reached before the commit was
		// found. In which case we should go get just that commit and add it:
		d->Files->Empty();

		// Diff just that ref:
		LString a;
		switch (GetType())
		{
			case VcGit:
			{
				a.Printf("diff%s %s~ %s", DiffContextOption().Get(), Commit.Get(), Commit.Get());
				StartCmd(a, &VcFolder::ParseSelectCommit);
				break;
			}
			case VcHg:
			{
				a.Printf("log%s -p -r %s", DiffContextOption().Get(), Commit.Get());
				StartCmd(a, &VcFolder::ParseSelectCommit);
				break;
			}
			default:
			{
				NoImplementation(_FL);
				break;
			}
		}
		
		// if (Parent) LgiMsg(Parent, "The commit '%s' wasn't found", AppName, MB_OK, Commit.Get());
	}
}

bool VcFolder::ParseSelectCommit(int Result, LString s, ParseParams *Params)
{
	switch (GetType())
	{
		case VcGit:
		case VcHg:
		case VcSvn:
		case VcCvs:
		{
			ParseDiff(Result, s, Params);
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}
	
	return false;
}

void VcFolder::OnBranchesChange()
{
	auto *w = d->Tree->GetWindow();
	if (!w || !LTreeItem::Select())
		return;

	if (Branches.Length())
	{
		// Set the colours up, keeping the default branch on the first palette colour
		int Idx = 1;
		for (auto b: Branches)
		{
			if (!b.value->Colour.IsValid())
			{
				if (b.value->Default)
					b.value->Colour = GetPaletteColour(0);
				else
					b.value->Colour = GetPaletteColour(Idx++);
			}
		}
	}

	// Ref names may arrive after the graph was linked, or all refs may disappear.
	if (Log.Length())
	{
		AssignColours();
		if (d->Commits && d->CurFolder == this)
			d->Commits->UpdateAllItems();
	}

	UpdateBranchUi();
}

void VcFolder::DefaultFields()
{
	if (Fields.Length() == 0)
	{
		switch (GetType())
		{
			case VcHg:
			{
				Fields.Add(LGraph);
				Fields.Add(LIndex);
				Fields.Add(LRevision);
				Fields.Add(LBranch);
				Fields.Add(LAuthor);
				Fields.Add(LTime);
				Fields.Add(LMessageTxt);
				break;
			}
			case VcGit:
			{
				Fields.Add(LGraph);
				Fields.Add(LRevision);
				Fields.Add(LBranch);
				Fields.Add(LAuthor);
				Fields.Add(LTime);
				Fields.Add(LMessageTxt);
				break;
			}
			default:
			{
				Fields.Add(LGraph);
				Fields.Add(LRevision);
				Fields.Add(LAuthor);
				Fields.Add(LTime);
				Fields.Add(LMessageTxt);
				break;
			}
		}
	}
}

int VcFolder::IndexOfCommitField(CommitField fld)
{
	return (int)Fields.IndexOf(fld);
}

int DefaultFieldWidth(CommitField fld)
{
	switch (fld)
	{
		case LGraph:      return 60;
		case LIndex:      return 60;
		case LBranch:     return 100;
		case LRevision:   return 100;
		case LAuthor:     return 240;
		case LTime:       return 130;
		case LMessageTxt: return 700;
		default:
			LAssert(!"Unknown field");
			return 100;
	}
}

int VcFolder::GraphColumnWidth(int graphLanes, LList *lst)
{
	int w = GraphGeometry::ColumnWidth(graphLanes);
	int maxWidth = LCss::Len(LCss::LenEm, 15).ToPx(lst->X(), lst->GetFont());
	return MIN(w, maxWidth);
}

void VcFolder::UpdateColumns(LList *lst)
{
	if (!lst)
		lst = d->Commits;
	
	lst->EmptyColumns();

	for (auto c: Fields)
	{
		switch (c)
		{
			case LGraph:      lst->AddColumn("---",      GraphColumnWidth(GraphLanes, lst)); break;
			case LIndex:      lst->AddColumn("Index",    DefaultFieldWidth(c)); break;
			case LBranch:     lst->AddColumn("Branch",   DefaultFieldWidth(c)); break;
			case LRevision:   lst->AddColumn("Revision", DefaultFieldWidth(c)); break;
			case LAuthor:     lst->AddColumn("Author",   DefaultFieldWidth(c)); break;
			case LTime:       lst->AddColumn("Date",     DefaultFieldWidth(c)); break;
			case LMessageTxt: lst->AddColumn("Message",  DefaultFieldWidth(c)); break;
			default:
				LAssert(0); break;
		}
	}
}

void VcFolder::FilterCurrentFiles()
{
	LArray<LListItem*> All;
	d->Files->GetAll(All);

	// Update the display property
	for (auto i: All)
	{
		auto fn = i->GetText(COL_FILENAME);
		bool vis = !d->FileFilter || Stristr(fn, d->FileFilter.Get());
		i->GetCss(true)->Display(vis ? LCss::DispBlock : LCss::DispNone);

		// LgiTrace("Filter '%s' by '%s' = %i\n", fn, d->FileFilter.Get(), vis);
	}

	d->Files->Sort(COL_FILENAME);
	d->Files->UpdateAllItems();
	d->Files->ResizeColumnsToContent();
}

void VcFolder::ShowAuthor()
{
	if (!AuthorLocal)
		GetAuthor(true, [this](auto author)
		{
			UpdateAuthorUi();
		});
	if (!AuthorGlobal)
		GetAuthor(false, [this](auto author)
		{
			UpdateAuthorUi();
		});
	UpdateAuthorUi();
}

void VcFolder::UpdateAuthorUi()
{
	// Show the author of the selected commit, otherwise the author that would
	// be used for the next commit.
	LString author;
	if (d->Commits)
		if (auto c = dynamic_cast<VcCommit*>(d->Commits->GetSelected()))
			author = c->GetAuthor();

	if (!author)
		author = AuthorLocal ? AuthorLocal.Get() : (AuthorGlobal ? AuthorGlobal.Get() : LString());

	if (author)
		d->Wnd()->SetCtrlName(IDC_AUTHOR, author.Get());
}

void VcFolder::GetConfigFile(bool local, bool createIfMissing, std::function<void(LString)> callback, bool debug)
{
	switch (GetType())
	{
		case VcHg:
		{
			if (Uri.IsFile())
			{
				LFile::Path p;
				if (local)
				{
					p = LFile::Path(LocalPath()) / ".hg" / "hgrc";
				}
				else
				{
					p = LFile::Path(LSP_HOME) / ".hgrc";
					if (!p.Exists())
						p = LFile::Path(LSP_HOME) / "mercurial.ini";
				}

				d->Log->Print("%s: %i\n", p.GetFull().Get(), p.Exists());
				
				if (!p.Exists())
				{
					if (createIfMissing)
					{
						LFile f(p.c_str(), O_WRITE);
						f.SetSize(0);
						d->Log->Print("%s:%i - created config file '%s'\n", _FL, p.GetFull().Get());
					}
					else return;
				}
				
				if (callback)
					callback(p.GetFull());
			}
			else
			{
				#if HAS_LIBSSH
					auto conn = d->GetConnection(Uri.ToString(), RemotePrompt);
					if (debug) d->Log->Print("%s:%i - conn=%p\n", _FL, conn);
					if (!conn)
						return;
	
					conn->WithConsole([this, local, conn, callback, createIfMissing](LSsh::SshConsole &console)
						{
							LString rcFile;
							if (local)
							{
								auto p = Uri.sPath.Strip("/") + "/.hg/hgrc";
								auto resp = conn->RunCmd(console, LString::Fmt("stat %s", p.Get()));
								if (resp.code)
								{
									if (createIfMissing)
										LAssert(!"impl me");
								}
								else
								{
									rcFile = p;
								}
							}
							else
							{
								LString p = "~/.hgrc";
								auto resp = conn->RunCmd(console, LString::Fmt("stat %s", p.Get()));
								if (resp.code)
								{
									p = "~/mercurial.ini";
									resp = conn->RunCmd(console, LString::Fmt("stat %s", p.Get()));
									if (resp.code)
									{
										if (createIfMissing)
											LAssert(!"impl me");
									}
									else
									{
										rcFile = p;
									}
								}
								else
								{
									rcFile = p;
								}
							}

							if (rcFile)
							{
								// Check it's absolute:
								if (rcFile(0) == '~')
								{
									auto home = conn->RunCmd(console, "echo $HOME").out;
									rcFile = rcFile.Replace("~", home);
								}

								callback(rcFile);
							}
						});
				#else
					d->Log->Print("FIXME: impl VcFolder::GetConfigFile for remote repos.\n", _FL);
				#endif
			}
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}
}

void VcFolder::GetAuthors(std::function<void(TAuthor &local, TAuthor &global)> callback, bool debug)
{
	if (!callback)
		return;
		
	if (debug) d->Log->Print("%s:%i - getAuthors(true)...\n", _FL);
	
	GetAuthor(true, [this, callback, debug](auto local)
		{
			if (debug) d->Log->Print("%s:%i - getAuthors(true) cb=%s\n", _FL, local.Get().Get());
			
			GetAuthor(false, [this, callback, local, debug](auto global) mutable
				{
					if (debug) d->Log->Print("%s:%i - getAuthors(false) cb=%s\n", _FL, global.Get().Get());

					GetTree()->RunCallback([callback=std::move(callback), local, global]() mutable
						{
							callback(local, global);
						},
						_FL);
				},
				debug);
		},
		debug);
}

bool VcFolder::GetAuthor(bool local, std::function<void(TAuthor &author)> callback, bool debug)
{
	auto scope = local ? "--local" : "--global";
	auto target = local ? &AuthorLocal : &AuthorGlobal;

	switch (GetType())
	{
		case VcGit:
		{
			if (target->InProgress)
				return true;
			if (target->Loaded)
			{
				if (callback)
					callback(*target);
				return true;
			}

			auto params = new ParseParams;
			params->Callback = [this, callback, target](auto code, auto s)
			{
				for (auto ln: s.Strip().SplitDelimit("\r\n"))
				{
					auto parts = ln.SplitDelimit("=", 1);
					if (parts.Length() == 2)
					{
						if (parts[0].Equals("user.email"))
							target->email = parts[1];
						else if (parts[0].Equals("user.name"))
							target->name = parts[1];
					}
				}

				target->Loaded = true;
				target->InProgress = false;
				if (callback)
					callback(*target);
			};

			auto args = LString::Fmt("config -l %s", scope);
			target->InProgress = StartCmd(args, NULL, params);
			break;
		}
		case VcHg:
		{
			GetConfigFile(local, false,
				[this, callback, target, debug](auto config)
				{
					if (!config)
					{
						if (debug) d->Log->Print("%s:%i - error, no config.\n", _FL);
						return;
					}

					SshConnection *conn = nullptr;
					if (!Uri.IsFile())
						conn = d->GetConnection(Uri.ToString(), RemotePrompt);

					if (debug) d->Log->Print("%s:%i - file='%s' conn=%p.\n", _FL, config.Get(), conn);

					LIniFile data(conn, config);
					auto author = data.Get("ui", "username");

					auto start = author.Find("<");
					auto end = author.Find(">", start);
					if (start >= 0 &&
						end >= start)
					{
						target->name = author(0, start).Strip();
						target->email = author(start + 1, end).Strip();
					}

					IsGettingAuthor = false;
					callback(*target);
				});
			break;
		}
		default:
		{
			NoImplementation(_FL);
			return false;
		}
	}

	return true;
}

bool VcFolder::SetAuthor(bool local, TAuthor author)
{
	// NULL author name / email means delete the author details...
	
	auto scope = local ? "--local" : "--global";
	auto target = local ? &AuthorLocal : &AuthorGlobal;

	*target = author;

	switch (GetType())
	{
		case VcGit:
		{
			target->Loaded = true;
			LString args;
			
			if (author.name)
				args = LString::Fmt("config %s user.name \"%s\"", scope, author.name.Get());
			else
				args = LString::Fmt("config %s --unset user.name", scope);
			StartCmd(args);

			if (author.email)
				args = LString::Fmt("config %s user.email \"%s\"", scope, author.email.Get());
			else
				args = LString::Fmt("config %s --unset user.email", scope);
			
			StartCmd(args);
			break;
		}
		case VcHg:
		{
			GetConfigFile(local, true, [this, target, author](auto config)
				{
					if (!config)
						return;

					SshConnection *conn = nullptr;
					if (!Uri.IsFile())
						conn = d->GetConnection(Uri.ToString(), RemotePrompt);

					LIniFile data(conn, config);

					if (author)
					{
						LString s;
						s.Printf("%s <%s>", author.name.Get(), author.email.Get());
						data.Set("ui", "username", s);
					}
					else
					{
						data.Delete("ui", "username");
					}

					data.Write();
				});
			break;
		}
		default:
		{
			NoImplementation(_FL);
			return false;
		}
	}

	return true;
}

void VcFolder::OnSelectWithType()
{
	DefaultFields();
	ShowAuthor();
	auto curType = GetType();
	if (curType != d->PrevType)
	{
		d->PrevType = curType;
		UpdateColumns();
	}
}

void VcFolder::OnSelectUpdateItems()
{
	auto commitLen = d->Commits->Length();
	if (commitLen > MAX_AUTO_RESIZE_ITEMS)
	{
		int i = 0;
		for (auto c: Fields)
		{
			if (auto col = d->Commits->ColumnAt(i++))
				col->Width(c == LGraph ? GraphColumnWidth(GraphLanes, d->Commits) : DefaultFieldWidth(c));
			else
				break;
		}
	}
	else
	{
		d->Commits->ResizeColumnsToContent();
	}

	// The graph is drawn, not measured, so content resize cannot size it correctly
	ApplyGraphColumnWidth();

	d->Commits->UpdateAllItems();
}

void VcFolder::ApplyGraphColumnWidth()
{
	if (!d->Commits)
		return;

	int idx = IndexOfCommitField(LGraph);
	if (idx < 0)
		return;

	if (auto col = d->Commits->ColumnAt(idx))
		col->Width(GraphColumnWidth(GraphLanes, d->Commits));
}

void VcFolder::Select(bool b)
{
	if (b && d->Files)
		TraceFiles("Select", Uri.sPath.Get(), "rows=%zu", (size_t)d->Files->Length());

	#if PROFILE_FN
	LProfile Prof("Select");
	#endif
	if (!b)
	{
		if (auto w = d->Tree->GetWindow())
			w->SetCtrlName(IDC_BRANCH, NULL);
	}

	PROF("Parent.Select");
	LTreeItem::Select(b);
	
	if (b)
	{
		if (Uri.IsFile() && !LDirExists(LocalPath()))
			return;

		if (GetType() == VcPending)
			OnVcsTypeEvents.Add([this]()
				{
					OnSelectWithType();
					OnSelectUpdateItems();
				});
		else
			OnSelectWithType();

		PROF("GetBranches");
		if (GetBranches(false, true))
			OnBranchesChange();
		GetCurrentRevision();

		PROF("UpdateCommitList");
		if (GetType() == VcGit &&
			(GitLogLocalBranchesOnly != d->GitLocalBranchesOnly() ||
			 GitLogFirstParentOnly != d->GitFirstParentOnly()))
			CommitListDirty = true;
		if ((LogStatus != LogState::Loaded || CommitListDirty) &&
			LogStatus != LogState::Logging)
		{
			switch (GetType())
			{
				case VcGit:
				{
					LVariant Limit;
					d->Opts.GetValue(OPT_GitLimit, Limit);

					GitLogLocalBranchesOnly = d->GitLocalBranchesOnly();
					GitLogFirstParentOnly = d->GitFirstParentOnly();
					LString cmd = GitLogLocalBranchesOnly
						? "rev-list --branches --header --timestamp --author-date-order"
						: "rev-list --all --header --timestamp --author-date-order";
					if (GitLogFirstParentOnly)
						cmd += " --first-parent";
					LString s;
					if (Limit.CastInt32() > 0)
					{
						s.Printf(" -n %i", Limit.CastInt32());
						cmd += s;
					}
					
					LogStatus = StartCmd(cmd, &VcFolder::ParseRevList) ? LogState::Logging : LogState::Error;
					break;
				}
				case VcSvn:
				{
					LVariant Limit;
					d->Opts.GetValue(OPT_SvnLimit, Limit);

					if (CommitListDirty)
					{
						LogStatus = StartCmd("up", &VcFolder::ParsePull, new ParseParams("log")) ? LogState::Logging : LogState::Error;
						break;
					}
					
					LString s;
					if (Limit.CastInt32() > 0)
						s.Printf("log --limit %i", Limit.CastInt32());
					else
						s = "log";
					LogStatus = StartCmd(s, &VcFolder::ParseLog) ? LogState::Logging : LogState::Error;
					break;
				}
				case VcHg:
				{
					LogStatus = StartCmd("log", &VcFolder::ParseLog) ? LogState::Logging : LogState::Error;
					break;
				}
				case VcPending:
				{
					break;
				}
				default:
				{
					LogStatus = StartCmd("log", &VcFolder::ParseLog) ? LogState::Logging : LogState::Error;
					break;
				}
			}

			CommitListDirty = false;
		}

		if (d->CurFolder != this)
		{
			PROF("RemoveAll");
			d->CurFolder = this;
			d->Commits->RemoveAll();
		}

		PROF("Uncommit");
		if (!Uncommit)
			Uncommit.Reset(new UncommitedItem(d));
		d->Commits->Insert(Uncommit, 0);

		PROF("Log Loop");
		int64 CurRev = Atoi(CurrentCommit.Get());
		List<LListItem> Ls;
		for (auto l: Log)
		{
			if (CurrentCommit &&
				l->GetRev())
			{
				switch (GetType())
				{
					case VcSvn:
					{
						int64 LogRev = Atoi(l->GetRev());
						if (CurRev >= 0 && CurRev >= LogRev)
						{
							CurRev = -1;
							l->SetCurrent(true);
						}
						else
						{
							l->SetCurrent(false);
						}
						break;
					}
					default:
						l->SetCurrent(CurrentCommit.Equals(l->GetRev()));
						break;
				}
			}

			LList *CurOwner = l->GetList();
			if (!CurOwner)
				Ls.Insert(l);
		}

		PROF("Ls Ins");
		d->Commits->Insert(Ls);
		if (d->Resort >= 0)
		{
			PROF("Resort");
			d->SortCommits(d->Resort);
			d->Resort = -1;
		}

		if (GetType() != VcPending)
			OnSelectUpdateItems();

	}
}


int CommitRevCmp(VcCommit **a, VcCommit **b)
{
	int64 arev = Atoi((*a)->GetRev());
	int64 brev = Atoi((*b)->GetRev());
	int64 diff = (int64)brev - arev;
	if (diff < 0) return -1;
	return (diff > 0) ? 1 : 0;
}

int CommitIndexCmp(VcCommit **a, VcCommit **b)
{
	auto ai = (*a)->GetIndex();
	auto bi = (*b)->GetIndex();
	auto diff = (int64)bi - ai;
	if (diff < 0) return -1;
	return (diff > 0) ? 1 : 0;
}

int CommitDateCmp(VcCommit **a, VcCommit **b)
{
	LTimeStamp ats, bts;
	(*a)->GetTs().Get(ats);
	(*b)->GetTs().Get(bts);
	int64 diff = (int64)bts.Get() - ats.Get();
	if (diff < 0) return -1;
	return (diff > 0) ? 1 : 0;
}

void VcFolder::GetCurrentRevision(ParseParams *Params)
{
	if (CurrentCommit || IsIdent != StatusNone)
		return;
	
	switch (GetType())
	{
		case VcGit:
			if (StartCmd("rev-parse HEAD", &VcFolder::ParseInfo, Params))
				IsIdent = StatusActive;
			break;
		case VcSvn:
			if (StartCmd("info", &VcFolder::ParseInfo, Params))
				IsIdent = StatusActive;
			break;
		case VcHg:
			if (StartCmd("id -i -n", &VcFolder::ParseInfo, Params))
				IsIdent = StatusActive;
			break;
		case VcCvs:
			break;
		default:
			break;
	}
}

bool VcFolder::GetBranches(bool refresh, bool includeRemote, ParseParams *Params)
{
	if (IsBranches == StatusActive)
		return false;
	if (!refresh && (Branches.Length() > 0 || IsBranches != StatusNone))
		return true;

	switch (GetType())
	{
		case VcGit:
		{
			LString args = "branch -v";
			if (includeRemote)
				args += " -a";
			if (StartCmd(args, &VcFolder::ParseBranches, Params))
				IsBranches = StatusActive;
			break;
		}
		case VcSvn:
		{
			Branches.Add("trunk", new VcBranch("trunk"));
			IsBranches = StatusLoaded;
			OnBranchesChange();
			break;
		}
		case VcHg:
		{
			if (StartCmd("branches", &VcFolder::ParseBranches, Params))
				IsBranches = StatusActive;
			
			auto p = new ParseParams([this](auto code, auto str)
				{
					SetCurrentBranch(str.Strip());
				});
			StartCmd("branch", NULL, p);
			break;
		}
		case VcCvs:
			break;
		default:
			break;
	}

	return false;
}

bool VcFolder::ParseRevList(int Result, LString s, ParseParams *Params)
{
	if (GitLogLocalBranchesOnly != d->GitLocalBranchesOnly() ||
		GitLogFirstParentOnly != d->GitFirstParentOnly())
	{
		LogStatus = LogState::None;
		return true;
	}

	TraceGraph("ParseRevList.begin", Uri.sPath.Get(), "bytes=%zu exit=%d", (size_t)s.Length(), Result);
	auto started = GraphProfileTime();
	Log.DeleteObjects();
	auto cleared = GraphProfileTime();
	uint64_t splitUs = 0, parseUs = 0, linkUs = 0;

	int Errors = 0;
	switch (GetType())
	{
		case VcGit:
		{
			LString::Array Commits;
			Commits.SetFixedLength(false);
			
			// Split on the NULL chars...
			auto c = s.Get();
			auto e = c ? c + s.Length() : c;
			while (c && c < e)
			{
				auto nul = c;
				while (nul < e && *nul) nul++;
				if (nul <= c)
					break;
				Commits.New().Set(c, nul-c);
				if (nul >= e)
					break;
				c = nul + 1;
			}

			auto splitDone = GraphProfileTime();
			splitUs = splitDone - cleared;
			for (auto Commit: Commits)
			{
				LAutoPtr<VcCommit> Rev(new VcCommit(d, this));
				if (Rev->GitParse(Commit, true))
				{
					Log.Add(Rev.Release());
				}
				else
				{
					// LAssert(!"Parse failed.");
					LgiTrace("%s:%i - Failed:\n%s\n\n", _FL, Commit.Get());
					Errors++;
				}
			}

			auto parseDone = GraphProfileTime();
			parseUs = parseDone - splitDone;
			LinkParents();
			linkUs = GraphProfileTime() - parseDone;
			break;
		}
		default:
			LAssert(!"Impl me.");
			break;
	}

	LogStatus = Result == 0 && Errors == 0 ? LogState::Loaded : LogState::Error;
	TraceGraph("ParseRevList", Uri.sPath.Get(),
		"total_ms=%.3f clear_ms=%.3f split_ms=%.3f parse_ms=%.3f link_ms=%.3f bytes=%zu commits=%zu errors=%d exit=%d",
		(GraphProfileTime() - started) / 1000.0, (cleared - started) / 1000.0,
		splitUs / 1000.0, parseUs / 1000.0, linkUs / 1000.0,
		(size_t)s.Length(), (size_t)Log.Length(), Errors, Result);
	return LogStatus == LogState::Loaded;
}

LString VcFolder::GetFilePart(const char *uri)
{
	LUri u(uri);
	LString File =	u.IsFile() ?
					u.DecodeStr(u.LocalPath()) :
					u.sPath(Uri.sPath.Length(), -1).LStrip("/");
	return File;
}


void VcFolder::ClearLog()
{
	Uncommit.Reset();
	Log.DeleteObjects();
	LogStatus = LogState::None;
}

void VcFolder::LogFilter(const char *Filter)
{
	if (!Filter)
	{
		LAssert(!"No filter.");
		return;
	}

	switch (GetType())
	{
		case VcGit:
		{
			// See if 'Filter' is a commit id?
			LString args;
			args.Printf("show %s", Filter);
			ParseParams *params = new ParseParams;
			params->Callback = [this, Filter=LString(Filter)](auto code, auto str)
			{
				ClearLog();

				if (code == 0 && str.Find(Filter) >= 0)
				{
					// Found the commit...
					d->Commits->Empty();
					CurrentCommit.Empty();

					ParseLog(code, str, NULL);
					d->Commits->Insert(Log);
				}
				else
				{
					// Not a commit ref...?
					LVariant Limit;
					if (!d->Opts.GetValue(OPT_GitLimit, Limit) || Limit.CastInt32() <= 0)
						Limit = 1000;

					LString args;
					if (Filter.Find("@") == 0)
						args.Printf("log -n %i --author \"%s\"", Limit.CastInt32(), LString(Filter).LStrip("@").Get());
					else
						args.Printf("log -n %i --grep \"%s\"", Limit.CastInt32(), Filter.Get());
					LogStatus = StartCmd(args, &VcFolder::ParseLog) ? LogState::Logging : LogState::Error;
					printf("%s:%i - LogStatus=%i\n", _FL, (int)LogStatus);
				}
			};
			StartCmd(args, NULL, params);
			break;
		}
		case VcHg:
		{
			auto args = LString::Fmt("log -k \"%s\"", Filter);
			ClearLog();
			StartCmd(args, &VcFolder::ParseLog);
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}
}

void VcFolder::LogFile(const char *uri, BrowseUi *existingUi)
{
	LString Args;
	
	if (LogStatus == LogState::Logging)
	{
		d->Log->Print("%s:%i - already logging.\n", _FL);
		return;
	}

	switch (GetType())
	{
		case VcGit:
		case VcSvn:
		case VcHg:
		{
			FileToSelect = GetFilePart(uri);
			if (IsLocal() && !LFileExists(FileToSelect))
			{
				LFile::Path Abs(LocalPath());
				Abs += FileToSelect;
				if (Abs.Exists())
					FileToSelect = Abs;
			}

			if (auto params = new ParseParams(uri))
			{
				params->browseUi = existingUi;
				Args.Printf("log \"%s\"", FileToSelect.Get());
				LogStatus = StartCmd(Args, &VcFolder::ParseLog, params, LogNormal) ? LogState::Logging : LogState::Error;
				printf("%s:%i - LogStatus=%i\n", _FL, (int)LogStatus);
			}
			break;
		}
		default:
			NoImplementation(_FL);
			break;
	}
}

VcLeaf *VcFolder::FindLeaf(LString Path, bool OpenTree)
{
	LString rel = LMakeRelativePath(Uri.sPath, Path);
	auto parts = rel.SplitDelimit("/\\");
	for (size_t i=0; i<parts.Length(); i++)
	{
		if (parts[i].Equals("."))
			parts.DeleteAt(i--, true);
		else
			printf("p='%s'\n", parts[i].Get());
	}
	
	if (Tmp && OpenTree)
		DoExpand();
	
	LTreeItem *i = this;
	int idx = 0;
	for (auto p: parts)
	{
		// Find the current child item matching the current path segment
		VcLeaf *leaf = nullptr;
		for (auto c = i->GetChild(); c; c = c->GetNext())
		{
			auto name = c->GetText();
			auto match = !Stricmp(name, p.Get());
			printf("%i: p='%s' name='%s' = %i\n", idx, p.Get(), name, match);
			if (match)
			{
				if ((leaf = dynamic_cast<VcLeaf*>(c)))
				{
					if (OpenTree)
						leaf->DoExpand();
				}
				else
				{
					printf("%s: c not a leaf?\n", __func__);
					return nullptr;
				}				
				break;
			}
		}
		if (leaf)
		{
			i = leaf;
		}
		else
		{
			leaf = dynamic_cast<VcLeaf*>(i);
			printf("%s: can't find path seg '%s' at '%s'\n", __func__, p.Get(), leaf ? leaf->Full().Get() : nullptr);
		}
		idx++;
	}
	
	auto result = dynamic_cast<VcLeaf*>(i);
	printf("%s: result=%p\n", __func__, result);
	return result;
}

bool VcFolder::ParseLog(int Result, LString s, ParseParams *Params)
{
	int Skipped = 0, Errors = 0;
	bool LoggingFile = Params ? Params->Str != NULL : false;
	GetTree()->SetShowUpdates(false);
	auto File = LoggingFile ? FindLeaf(Params->Str, true) : NULL; // This may be NULL even if we are logging a file...
	GetTree()->SetShowUpdates(true);
	
	LArray<VcCommit*> *Out, BrowseLog;
	if (File)
		Out = &File->Log;
	else if (LoggingFile)
		Out = &BrowseLog;
	else
		Out = &Log;

	LHashTbl<StrKey<char>, VcCommit*> Map;
	for (auto pc: *Out)
		Map.Add(pc->GetRev(), pc);

	if (File)
	{
		for (auto Leaf = File; Leaf; Leaf = dynamic_cast<VcLeaf*>(Leaf->GetParent()))
			Leaf->OnExpand(true);
		File->Select(true);
		File->ScrollTo();
	}	

	switch (GetType())
	{
		case VcGit:
		{
			LString::Array c;
			c.SetFixedLength(false);
			char *prev = s.Get();
			
			#if 0
			LFile::Path outPath("~/code/dump.txt");
			LFile out(outPath.Absolute(), O_WRITE);
			out.Write(s);
			#endif
			
			if (!s)
			{
				OnCmdError(s, "No output from command.");
				LogStatus = LogState::Error;
				return false;
			}

			char *i = s.Get();
			while (*i)
			{				
				if (!strnicmp(i, "commit ", 7))
				{
					if (i > prev)
						c.New().Set(prev, i - prev);
					prev = i;
				}

				while (*i)
				{
					if (*i++ == '\n')
						break;
				}
			}
			if (prev && i > prev)
			{
				// Last one...
				c.New().Set(prev, i - prev);
			}

			for (auto txt: c)
			{
				LAutoPtr<VcCommit> Rev(new VcCommit(d, this));
				if (Rev->GitParse(txt, false))
				{
					if (!Map.Find(Rev->GetRev()))
						Out->Add(Rev.Release());
					else
						Skipped++;
				}
				else
				{
					LgiTrace("%s:%i - Failed:\n%s\n\n", _FL, txt.Get());
					Errors++;
				}
			}
			
			Out->Sort(CommitDateCmp);
			break;
		}
		case VcSvn:
		{
			LString::Array c = s.Split("------------------------------------------------------------------------");
			for (unsigned i=0; i<c.Length(); i++)
			{
				LAutoPtr<VcCommit> Rev(new VcCommit(d, this));
				LString Raw = c[i].Strip();
				if (Rev->SvnParse(Raw))
				{
					if (File || !Map.Find(Rev->GetRev()))
						Out->Add(Rev.Release());
					else
						Skipped++;
				}
				else if (Raw)
				{
					OnCmdError(Raw, "ParseLog Failed");
					Errors++;
				}
			}
			
			Out->Sort(CommitRevCmp);
			break;
		}
		case VcHg:
		{
			LString::Array c = s.Split("\n\n");
			LHashTbl<IntKey<int64_t>, VcCommit*> Idx;
			for (auto &Commit: c)
			{
				LAutoPtr<VcCommit> Rev(new VcCommit(d, this));
				if (Rev->HgParse(Commit))
				{
					auto Existing = File ? NULL : Map.Find(Rev->GetRev());
					if (!Existing)
						Out->Add(Existing = Rev.Release());
					if (Existing->GetIndex() >= 0)
						Idx.Add(Existing->GetIndex(), Existing);
				}
			}

			if (!File)
			{
				// Patch all the trivial parents...
				for (auto c: Log)
				{
					if (c->GetParents()->Length() > 0)
						continue;

					auto CIdx = c->GetIndex();
					if (CIdx <= 0)
						continue;

					auto Par = Idx.Find(CIdx - 1);
					if (Par)
						c->GetParents()->Add(Par->GetRev());
				}
			}

			Out->Sort(CommitIndexCmp);
			
			if (!File)
				LinkParents();

			d->Resort = 1;
			break;
		}
		case VcCvs:
		{
			if (Result)
			{
				OnCmdError(s, "Cvs command failed.");
				break;
			}

			LHashTbl<IntKey<uint64>, VcCommit*> Map;
			LString::Array c = s.Split("=============================================================================");
			for (auto &Commit: c)
			{
				if (Commit.Strip().Length())
				{
					LString Head, File;
					LString::Array Versions = Commit.Split("----------------------------");
					LString::Array Lines = Versions[0].SplitDelimit("\r\n");
					for (auto &Line: Lines)
					{
						LString::Array p = Line.Split(":", 1);
						if (p.Length() == 2)
						{
							// LgiTrace("Line: %s\n", Line->Get());

							LString Var = p[0].Strip().Lower();
							LString Val = p[1].Strip();
							if (Var.Equals("branch"))
							{
								if (Val.Length())
									Branches.Add(Val, new VcBranch(Val));
							}
							else if (Var.Equals("head"))
							{
								Head = Val;
							}
							else if (Var.Equals("rcs file"))
							{
								LString::Array f = Val.SplitDelimit(",");
								File = f.First();
							}
						}
					}

					// LgiTrace("%s\n", Commit->Get());

					for (unsigned i=1; i<Versions.Length(); i++)
					{
						LString::Array Lines = Versions[i].SplitDelimit("\r\n");
						if (Lines.Length() >= 3)
						{
							LString Ver = Lines[0].Split(" ").Last();
							LString::Array a = Lines[1].SplitDelimit(";");
							LString Date = a[0].Split(":", 1).Last().Strip();
							LString Author = a[1].Split(":", 1).Last().Strip();
							LString Id = a[2].Split(":", 1).Last().Strip();
							LString Msg = Lines[2];
							LDateTime Dt;
							
							if (Dt.Parse(Date))
							{
								LTimeStamp Ts;
								if (Dt.Get(Ts))
								{
									VcCommit *Cc = Map.Find(Ts.Get());
									if (!Cc)
									{
										Map.Add(Ts.Get(), Cc = new VcCommit(d, this));
										Out->Add(Cc);
										Cc->CvsParse(Dt, Author, Msg);
									}
									Cc->Files.Add(File.Get());
								}
								else LAssert(!"NO ts for date.");
							}
							else LAssert(!"Date parsing failed.");
						}
					}
				}
			}
			break;
		}
		default:
			LAssert(!"Impl me.");
			break;
	}

	if (File)
	{
		if (Params && Params->browseUi)
			Params->browseUi->OnLeafLog(File);
		else
			File->ShowLog();
	}
	else if (LoggingFile)
	{
		auto browseUi = Params->browseUi ? Params->browseUi : new BrowseUi(BrowseUi::TLog, d, this, Params->Str);
		if (browseUi)
			browseUi->ParseLog(BrowseLog, s);
	}

	LogStatus = Result == 0 && Errors == 0 ? LogState::Loaded : LogState::Error;
	return !Result;
}

void VcFolder::LinkParents()
{
	TraceGraph("LinkParents.begin", Uri.sPath.Get(), "commits=%zu", (size_t)Log.Length());
	auto started = GraphProfileTime();
	const bool tracing = GraphProfileEnabled();
	size_t edgeCount = 0, missingParents = 0, positions = 0;
	size_t activeVisits = 0, comparisons = 0, moves = 0, collapses = 0;
	uint64_t findUs = 0, startUs = 0, assignUs = 0, terminateUs = 0, collapseUs = 0;
	#if PROFILE_FN
	LProfile Prof("LinkParents");
	#endif	

	// Mercurial refreshes reuse their commit objects, so remove any previous
	// graph before rebuilding it.
	for (auto c: Log)
	{
		while (c->Edges.Length())
			delete c->Edges[0];
		c->Pos.Empty();
		c->NodeIdx = -1;
	}

	LHashTbl<StrKey<char>,VcCommit*> Map;
	
	// Index all the commits
	int i = 0;
	for (auto c:Log)
	{
		c->Idx = i++;
		c->NodeIdx = -1;
		Map.Add(c->GetRev(), c);
	}

	// Create all the edges...
	auto indexed = GraphProfileTime();
	PROF("Create edges.");
	for (auto c:Log)
	{
		auto *Par = c->GetParents();
		for (size_t parentIdx = 0; parentIdx < Par->Length(); parentIdx++)
		{
			auto *p = Map.Find((*Par)[parentIdx]);
			if (p)
			{
				new VcEdge(p, c);
				if (tracing) edgeCount++;
			}
			else if (tracing)
				missingParents++;
			#if 0
			else
				return;
			#endif
		}
	}

	// Map the edges to positions
	auto edgesCreated = GraphProfileTime();
	PROF("Map edges.");
	typedef LArray<VcEdge*> EdgeArr;
	LArray<EdgeArr> Active;
	int MaxLanes = 1;
	for (auto c:Log)
	{
		auto rowStart = tracing ? LMicroTime() : 0;
		for (unsigned i=0; c->NodeIdx<0 && i<Active.Length(); i++)
		{
			for (auto e:Active[i])
			{
				if (e->Bottom() == c)
				{
					c->NodeIdx = i;
					break;
				}
			}
		}

		// Add starting edges to active set
		auto found = tracing ? LMicroTime() : 0;
		findUs += found - rowStart;
		bool firstChildEdge = true;
		for (auto e:c->Edges)
		{
			if (e->Top() == c)
			{
				int lane = firstChildEdge ? c->NodeIdx : (int)Active.Length();
				if (lane < 0)
					lane = (int)Active.Length();

				if (c->NodeIdx < 0)
					c->NodeIdx = lane;

				firstChildEdge = false;
				e->Idx = lane;
				c->Pos.Add(e, lane);
				Active[lane].Add(e);
			}
		}

		// Now for all active edges... assign positions
		auto added = tracing ? LMicroTime() : 0;
		startUs += added - found;
		for (unsigned i=0; i<Active.Length(); i++)
		{
			EdgeArr *Edges = &Active[i];
			for (unsigned n=0; n<Edges->Length(); n++)
			{
				LAssert(Active.PtrCheck(Edges));
				VcEdge *e = (*Edges)[n];
				if (tracing) activeVisits++;

				if (c == e->Child || c == e->Parent)
				{
					LAssert(c->NodeIdx >= 0);
					LAssert(e->Idx == (int)i);
					c->Pos.Add(e, (int)i);
				}
				else
				{
					// May need to untangle edges with different parents here
					bool Diff = false;
					for (auto edge: *Edges)
					{
						if (tracing) comparisons++;
						if (edge != e &&
							edge->Top() != c &&
							edge->Bottom() != e->Bottom())
						{
							Diff = true;
							break;
						}
					}
					if (Diff)
					{
						int NewIndex = -1;
						
						// Look through existing indexes for a parent match
						for (unsigned ii=0; ii<Active.Length(); ii++)
						{
							if (ii == i) continue;
							// Match e->Parent?
							bool Match = true;
							for (auto ee: Active[ii])
							{
								if (tracing) comparisons++;
								if (ee->Bottom() != e->Bottom())
								{
									Match = false;
									break;
								}
							}
							if (Match)
								NewIndex = ii;
						}

						if (NewIndex < 0)
							// Create new index for this parent
							NewIndex = (int)Active.Length();

						Edges->Delete(e);
						if (tracing) moves++;
						
						auto &NewEdges = Active[NewIndex];
						NewEdges.Add(e);
						Edges = &Active[i]; // The 'Add' above can invalidate the object 'Edges' refers to

						e->Idx = NewIndex;
						c->Pos.Add(e, NewIndex);
						n--;
					}
					else
					{
						LAssert(e->Idx == i);
						c->Pos.Add(e, i);
					}
				}
			}
		}
		
		// Process terminating edges
		auto assigned = tracing ? LMicroTime() : 0;
		assignUs += assigned - added;
		for (auto e: c->Edges)
		{
			if (e->Bottom() == c)
			{
				if (e->Idx < 0)
				{
					// This happens with out of order commits..?
					continue;
				}

				int i = e->Idx;
				if (c->NodeIdx < 0)
					c->NodeIdx = i;

				if (Active[i].HasItem(e))
					Active[i].Delete(e);
				else
					LgiTrace("%s:%i - Warning: Active doesn't have 'e'.\n", _FL);
			}
		}

		// Collapse any empty active columns
		auto terminated = tracing ? LMicroTime() : 0;
		terminateUs += terminated - assigned;
		for (unsigned i=0; i<Active.Length(); i++)
		{
			if (Active[i].Length() == 0)
			{
				// No more edges using this index, bump any higher ones down
				Active.DeleteAt(i, true);
				if (tracing) collapses++;
				for (int n=i; n<Active.Length(); n++)
				{
					for (auto edge:Active[n])
					{
						LAssert(edge->Idx > 0);
						edge->Idx--;
						c->Pos.Add(edge, edge->Idx);
					}
				}
				i--;
			}
		}

		if ((int)Active.Length() > MaxLanes)
			MaxLanes = (int)Active.Length();
		collapseUs += (tracing ? LMicroTime() : 0) - terminated;
		if (tracing) positions += c->Pos.Length();
	}

	GraphLanes = MaxLanes;

	auto laidOut = GraphProfileTime();
	AssignColours();
	auto done = GraphProfileTime();
	TraceGraph("LinkParents", Uri.sPath.Get(),
		"total_ms=%.3f index_ms=%.3f create_edges_ms=%.3f layout_ms=%.3f colours_ms=%.3f "
		"find_lane_ms=%.3f start_edges_ms=%.3f assign_positions_ms=%.3f terminate_ms=%.3f collapse_ms=%.3f "
		"commits=%zu edges=%zu missing_parents=%zu lanes=%d positions=%zu active_visits=%zu comparisons=%zu moves=%zu collapses=%zu",
		(done - started) / 1000.0, (indexed - started) / 1000.0,
		(edgesCreated - indexed) / 1000.0, (laidOut - edgesCreated) / 1000.0, (done - laidOut) / 1000.0,
		findUs / 1000.0, startUs / 1000.0, assignUs / 1000.0, terminateUs / 1000.0, collapseUs / 1000.0,
		(size_t)Log.Length(), edgeCount, missingParents, GraphLanes, positions, activeVisits, comparisons, moves, collapses);
}

void VcFolder::AssignColours()
{
	auto started = GraphProfileTime();
	// Each lane gets its own colour. A lane takes the colour of the branch named on
	// it when there is one, so graph colours match the branch list, otherwise it uses
	// its lane index so different lanes are still different colours.
	LArray<LColour> Lanes;
	for (int i = 0; i < GraphLanes; i++)
		Lanes.Add(LColour());

	for (auto c: Log)
	{
		int l = c->NodeIdx;
		if (l < 0 || l >= (int)Lanes.Length() || Lanes[l].IsValid())
			continue;

		LString name = c->CommitBranch();
		if (name)
			Lanes[l] = BranchColour(name.Get());
		else if (CurrentCommit && CurrentCommit.Equals(c->GetRev()))
			// The branch we are on keeps the default colour even without a ref here
			Lanes[l] = GetPaletteColour(0);
	}

	auto lanesDone = GraphProfileTime();
	for (auto c: Log)
	{
		LString name = c->CommitBranch();
		LColour col = name ? BranchColour(name.Get()) : LColour();

		if (!col.IsValid() &&
			c->NodeIdx >= 0 &&
			c->NodeIdx < (int)Lanes.Length())
			col = Lanes[c->NodeIdx];

		if (!col.IsValid() && c->NodeIdx >= 0)
			col = GetPaletteColour(c->NodeIdx);

		c->NodeColour = col;

		for (auto e: c->Edges)
			e->Colour = GetGraphLineColour();
	}
	auto done = GraphProfileTime();
	TraceGraph("AssignColours", Uri.sPath.Get(),
		"total_ms=%.3f lane_colours_ms=%.3f commit_colours_ms=%.3f commits=%zu lanes=%d",
		(done - started) / 1000.0, (lanesDone - started) / 1000.0, (done - lanesDone) / 1000.0,
		(size_t)Log.Length(), GraphLanes);
}

void VcFolder::UpdateBranchUi()
{
	auto w = d->Wnd();
	DropDownBtn *dd;
	if (w->GetViewById(IDC_BRANCH_DROPDOWN, dd))
	{
		LString::Array a;
		for (auto b: Branches)
			if (!b.value->Remote)
				a.Add(b.key);

		dd->SetList(IDC_BRANCH, a);
	}

	LViewI *b;
	if (Branches.Length() > 0 &&
		w->GetViewById(IDC_BRANCH, b))
	{
		if (CurrentBranch)
		{
			b->Name(CurrentBranch);
		}
		else
		{
			for (auto br: Branches)
			{
				if (!br.value->Remote)
				{
					b->Name(br.key);
					break;
				}
			}
		}

		LString branch = b->Name();
		LString key = "branches/DMS-";
		if (!Strnicmp(branch.Get(), key.Get(), key.Length()))
		{
			auto msg = w->GetCtrlName(IDC_MSG);
			if (!msg)
			{
				auto ref = branch.SplitDelimit("/", 1)[-1];
				auto parts = ref.SplitDelimit("-");
				if (parts.Length() > 1)
					w->SetCtrlName(IDC_MSG, LString::Fmt("%s-%s: ", parts[0].Get(), parts[1].Get()));
			}
		}
		// else LgiTrace("%s:%i - not DMS branch\n", _FL);
	}
	else LgiTrace("%s:%i - no branches\n", _FL);

	LCombo *Cbo;
	if (w->GetViewById(ID_BRANCHES, Cbo))
	{
		Cbo->Empty();

		int64 select = -1;
		for (auto b: Branches)
		{
			if (b.value->Remote)
				continue;
			if (CurrentBranch && CurrentBranch == b.key)
				select = Cbo->Length();
			Cbo->Insert(b.key);
		}
		if (select >= 0)
			Cbo->Value(select);

		Cbo->SendNotify(LNotifyTableLayoutRefresh);
		// LgiTrace("%s:%i - Branches len=%i->%i\n", _FL, (int)Branches.Length(), (int)Cbo->Length());
	}
}

VcFile *AppPriv::FindFile(const char *Path)
{
	if (!Path)
		return nullptr;

	LArray<VcFile*> files;
	if (Files->GetAll(files))
	{
		LString p = Path;
		p = p.Replace(DIR_STR, "/");
		for (auto f : files)
		{
			auto Fn = f->GetFileName();
			if (p.Equals(Fn))
				return f;
		}
	}

	return nullptr;
}

VcFile *VcFolder::FindFile(const char *Path)
{
	return d->FindFile(Path);
}

void VcFolder::NoImplementation(const char* file, int line)
{
	LString s;
	s.Printf("%s, uri=%s, type=%s (%s:%i)",
		LLoadString(IDS_ERR_NO_IMPL_FOR_TYPE),
		Uri.Sanitize().ToString().Get(),
		toString(GetType()),
		file, line);
	OnCmdError(LString(), s);
}

void VcFolder::OnCmdError(LString Output, const char *Msg)
{
	if (!CmdErrors)
	{
		if (Output)
			d->Log->Write(Output);

		auto vc_name = GetVcName();
		if (vc_name)
		{
			LString::Array a = GetProgramsInPath(GetVcName());
			d->Log->Print("'%s' executables in the path:\n", GetVcName());
			for (auto Bin : a)
				d->Log->Print("    %s\n", Bin.Get());
		}
		
		if (Msg)
		{
			d->Log->Print("%s\n", Msg);
		}
	}
				
	CmdErrors++;
	d->Tabs->Value(1);
	SetColourType(TColError);
	Update();
}

void VcFolder::ClearError()
{
	SetColourType(TColNone);
}

bool VcFolder::ParseInfo(int Result, LString s, ParseParams *Params)
{
	if (GetType() == VcGit && GitHeadRefreshPending)
	{
		GitHeadRefreshPending = false;
		IsIdent = StatusNone;
		GetCurrentRevision();
		if (IsIdent != StatusActive)
			OnCmdError(LString(), "Failed to start Git HEAD refresh.");
		return false;
	}

	switch (GetType())
	{
		case VcGit:
		case VcHg:
		{
			auto p = s.Strip().SplitDelimit();
			CurrentCommit = p[0].Strip(" \t\r\n+");
			if (p.Length() > 1)
				CurrentCommitIdx = p[1].Int();
			else
				CurrentCommitIdx = -1;

			if (Params && Params->Str.Equals("CountToTip"))
				CountToTip();
			break;
		}
		case VcSvn:
		{
			if (s.Find("client is too old") >= 0)
			{
				OnCmdError(s, "Client too old");
				break;
			}
			
			LString::Array c = s.Split("\n");
			for (unsigned i=0; i<c.Length(); i++)
			{
				LString::Array a = c[i].SplitDelimit(":", 1);
				if (a.First().Strip().Equals("Revision"))
					CurrentCommit = a[1].Strip();
				else if (a.First().Strip().Equals("URL"))
					RepoUrl = a[1].Strip();
			}
			break;
		}			
		default:
			LAssert(!"Impl me.");
			break;
	}

	IsIdent = Result ? StatusError : StatusNone;

	return true;
}

bool VcFolder::ParseCheckout(int Result, LString s, ParseParams *Params)
{
	if (Result == 0)
	{
		if (Params && Params->Str.Equals("Branch"))
			SetCurrentBranch(NewRev);
		else
			CurrentCommit = NewRev;
	}	

	NewRev.Empty();		
	IsUpdate = false;
	return true;
}

bool VcFolder::ParseWorking(int Result, LString s, ParseParams *Params)
{
	IsListingWorking = false;
	TraceFiles("ParseWorking", Uri.sPath.Get(), "exit=%d selected=%d rows=%zu",
		Result, (int)LTreeItem::Select(), (size_t)d->Files->Length());

	switch (GetType())
	{
		case VcGit:
			if (IsLocal())
			{
				ParseParams status;
				status.IsWorking = true;
				return ParseStatus(Result, s, &status);
			}
			ParseDiffs(s, LString(), true);
			break;
		case VcSvn:
		case VcHg:
		{
			ParseParams Local;
			if (!Params)
				Params = &Local;
			Params->IsWorking = true;
			ParseStatus(Result, s, Params);
			
			#if 1
			if (GetType() == VcHg)
				ConflistCheck();
			#endif
			break;
		}
		case VcCvs:
		{
			bool Untracked = d->Wnd()->GetCtrlValue(ID_UNTRACKED) != 0;
			if (Untracked)
			{
				auto Lines = s.SplitDelimit("\n");
				for (auto Ln: Lines)
				{
					auto p = Ln.SplitDelimit(" \t", 1);
					if (p.Length() > 1)
					{
						auto f = new VcFile(d, this, LString(), true);
						f->SetText(p[0], COL_STATE);
						f->SetText(p[1], COL_FILENAME);
						f->GetStatus();
						d->Files->Insert(f);
					}
				}
			}
			// else fall thru
		}
		default:
		{
			ParseDiffs(s, LString(), true);
			break;
		}
	}
	
	d->Log->Print("FilterCurrentFiles: %s\n", __FUNCTION__);
	FilterCurrentFiles();
	d->Files->ResizeColumnsToContent();

	if (GetType() == VcSvn)
	{
		Unpushed = d->Files->Length() > 0 ? 1 : 0;
		Update();
	}

	return false;
}

void VcFolder::DiffRange(const char *FromRev, const char *ToRev)
{
	if (!FromRev || !ToRev)
		return;

	switch (GetType())
	{
		case VcSvn:
		{
			ParseParams *p = new ParseParams;
			p->IsWorking = false;
			p->Str = LString(FromRev) + ":" + ToRev;

			LString a;
			a.Printf("diff -r%s:%s", FromRev, ToRev);
			StartCmd(a, &VcFolder::ParseDiff, p);
			break;
		}
		case VcGit:
		{
			ParseParams *p = new ParseParams;
			p->IsWorking = false;
			p->Str = LString(FromRev) + ":" + ToRev;

			LString a;
			a.Printf("diff%s %s..%s", DiffContextOption().Get(), FromRev, ToRev);
			StartCmd(a, &VcFolder::ParseDiff, p);
			break;
		}
		case VcCvs:
		case VcHg:
		default:
		{
			auto sType = toString(GetType());
			d->Log->Print("%s:%i - 'DiffRange' for %s not implemented.\n", _FL, sType);
			break;
		}
	}
}

bool VcFolder::ParseDiff(int Result, LString s, ParseParams *Params)
{
	if (Params)
		ParseDiffs(s, Params->Str, Params->IsWorking);
	else
		ParseDiffs(s, LString(), true);
	return false;
}

const char *VcFolder::NoPipeOpt()
{
	switch (GetType())
	{
		case VcGit:
			return "-P ";
		case VcHg:
			return "--pager none ";
		default:
			return "";
	}
}

void VcFolder::Diff(VcFile *file)
{
	auto Fn = file->GetFileName();
	if (!Fn ||
		!Stricmp(Fn, ".") ||
		!Stricmp(Fn, ".."))
		return;

	switch (GetType())
	{
		case VcGit:
		{
			LString a;
			if (auto rev = file->GetRevision())
				a.Printf("diff%s %s --", DiffContextOption().Get(), rev);
			else if (file->GetGitIndexOnly())
				a.Printf("diff --cached%s --", DiffContextOption().Get());
			else
				a.Printf("diff%s --", DiffContextOption().Get());

			d->Diff->Name(nullptr);
			if (file->GetStatus() == VcFile::SUntracked)
				break;

			auto addPath = [&](const char *path)
			{
				char quote = '"';
				#ifdef POSIX
				if (IsLocal() && strchr(path, '"'))
				{
					if (strchr(path, '\''))
						return false; // The local argument tokenizer cannot escape either quote.
					quote = '\'';
				}
				#endif
				a += LString::Fmt(" %c:(literal)%s%c", quote, path, quote);
				return true;
			};
			auto original = file->GetGitOriginalPath();
			if (!addPath(Fn) || (file->GetGitIndexOnly() && original && !addPath(original)))
			{
				d->Log->Print("Could not load Git diff: filename contains both quote characters.\n");
				break;
			}
			TraceFiles("Diff command", Uri.sPath.Get(), "index=%d path='%s'", file->GetGitIndexOnly(), Fn);

			// A refresh can remove the row before Git returns.
			auto p = new ParseParams([this, target = file->GetDiffTarget()](auto result, auto output)
			{
				auto ref = target.lock();
				if (!ref || (*ref)->GetList() != d->Files || !LTreeItem::Select())
					return;
				if (result)
				{
					OnCmdError(output, "Could not load file diff.");
					return;
				}
				ParseDiffs(output, LString(), true, *ref);
			});
			if (!StartCmd(a, nullptr, p))
				delete p;
			break;
		}
		case VcHg:
		{
			LString a;

			auto rev = file->GetRevision();
			if (rev)
				a.Printf("diff%s %s \"%s\"", DiffContextOption().Get(), rev, Fn);
			else
				a.Printf("diff%s \"%s\"", DiffContextOption().Get(), Fn);
			
			StartCmd(a, &VcFolder::ParseDiff);
			break;
		}
		case VcSvn:
		{
			LString a;
			if (file->GetRevision())
				a.Printf("diff -r %s \"%s\"", file->GetRevision(), Fn);
			else
				a.Printf("diff \"%s\"", Fn);
			StartCmd(a, &VcFolder::ParseDiff);
			break;
		}
		case VcCvs:
			break;
		default:
			LAssert(!"Impl me.");
			break;
	}
}

void VcFolder::InsertFiles(List<LListItem> &files)
{
	auto before = d->Files->Length();
	auto incoming = files.Length();
	d->Files->Insert(files);
	TraceFiles("InsertFiles", Uri.sPath.Get(), "before=%zu incoming=%zu after=%zu",
		(size_t)before, (size_t)incoming, (size_t)d->Files->Length());
	if (FileToSelect)
	{
		LListItem *scroll = NULL;
		for (auto f: files)
		{
			// Convert to an absolute path:
			bool match = false;
			auto relPath = f->GetText(COL_FILENAME);
			if (IsLocal())
			{
				LFile::Path p(LocalPath());
				p += relPath;
				match = p.GetFull().Equals(FileToSelect);
			}
			else
			{
				match = !Stricmp(FileToSelect.Get(), relPath);
			}
			f->Select(match);
			if (match)
				scroll = f;
		}
		if (scroll)
			scroll->ScrollTo();
	}
}

bool VcFolder::ParseDiffs(LString s, LString Rev, bool IsWorking, VcFile *Target)
{
	LAssert(IsWorking || Rev.Get() != NULL);

	switch (GetType())
	{
		case VcGit:
		{
			enum TState
			{
				TNone,
				TAdded,
				TNotStaged,
				TUntracked,
				TDiffs,
				TUnmerged,
			}	state = TNone;
		
			struct PathStatus
			{
				LString op, path;
				
				void set(LString::Array &a)
				{
					if (a.Length() != 2)
					{
						LgiTrace("%s:%i - error: wrong part count.\n", _FL);
					}
					else
					{
						op = a[0].Strip();
						path = a[1].Strip();
					}
				}
				
				LString toString() const
				{
					return LString::Fmt("op=%s, path='%s'", op.Get(), path.Get());
				}
			};
			
			// printf("s='%s'\n", s.Get());

			using PathStatusArr = LArray<PathStatus>;
			PathStatusArr added, notStaged, untracked, conflicted;
		
			List<LListItem> Files;
			LStringPipe Diffs(16 << 10);
			VcFile *f = nullptr;

			auto findPath = [&](LString path) -> PathStatus*
				{
					PathStatusArr *a[] = { &added, &notStaged, &untracked, &conflicted };

					for (int i=0; i<CountOf(a); i++)
						for (auto &i: *a[i])
							if (path == i.path)
								return &i;

					return nullptr;
				};
				
			auto findFile = [&](LString path) -> VcFile*
				{
					path = path.Replace(DIR_STR, "/");
					
					for (auto f: Files)
					{
						if (auto item = dynamic_cast<VcFile*>(f))
						{
							if (path.Equals(item->GetFileName()))
								return item;
						}
					}
					
					return nullptr;
				};
			
			auto lines = s.Split("\n");
			for (auto &line: lines)
			{
				const char *txt = line.Get();
				if (line.Find("* Unmerged path ") == 0)
					TraceFiles("ParseDiffs marker", Uri.sPath.Get(), "path='%s'", txt + sizeof("* Unmerged path ") - 1);
				
				if (!Stricmp(txt, "Changes to be committed:"))
					state = TAdded;
				else if (!Stricmp(txt, "Changes not staged for commit:"))
					state = TNotStaged;
				else if (!Stricmp(txt, "Untracked files:"))
					state = TUntracked;
				else if (!Stricmp(txt, "Unmerged paths:"))
					state = TUnmerged;
				else if (!Strnicmp(txt, "diff", 4))
				{
					state = TDiffs;
					if (f)
						f->SetDiff(Diffs.NewLStr());
					Diffs.Empty();

					auto header = line.SplitDelimit(nullptr, 2);
					
					#if 0
					for (int i=0; i<header.Length(); i++)
						d->Log->Print("hdr[%i]='%s'\n", i, header[i].Get());
					#endif
					
					auto paths = header.Last().SplitDelimit();
					
					LString Fn, State = "M";
					if (header[1].Equals("--cc"))
						State = "C";

					auto half = paths.Length() / 2;
					auto lastPath = LString(" ").Join(paths.Slice(half, -1));
					if (IsAlpha(lastPath(0)) && lastPath(1) == '/')
						Fn = lastPath(2, -1);
					else
						Fn = lastPath;
					
					f = Target ? Target : findFile(Fn);
					TraceFiles("ParseDiffs header", Uri.sPath.Get(), "mode='%s' path='%s' reused=%d preview=%d",
						header[1].Get() ? header[1].Get() : "", Fn.Get() ? Fn.Get() : "", f != nullptr, Target != nullptr);
					if (!f)
					{
						f = new VcFile(d, this, Rev, IsWorking);

						f->SetText(State, COL_STATE);
						f->SetText(Fn.Replace("\\","/"), COL_FILENAME);
						f->GetStatus();
						Files.Insert(f);
					}
				}
				else switch (state)
				{
					default:
						break;
					case TAdded:
					{
						if (*txt == '\t')
						{
							auto parts = line.Strip().SplitDelimit(":", 1);
							if (parts.Length() == 2)
								added.New().set(parts);
						}
						break;
					}
					case TUnmerged:
					{
						if (*txt == '\t')
						{
							auto parts = line.Strip().SplitDelimit(":", 1);
							if (parts.Length() == 2)
								conflicted.New().set(parts);
						}
						break;
					}
					case TNotStaged:
					{
						if (*txt == '\t')
						{
							auto parts = line.Strip().SplitDelimit(":", 1);
							if (parts.Length() == 2)
								notStaged.New().set(parts);
						}
						break;
					}
					case TUntracked:
					{
						if (*txt == '\t')
						{
							auto &file = untracked.New();
							file.path = line.Strip();
						}
						break;
					}
					case TDiffs:
					{
						if (!_strnicmp(txt, "new file", 8))
						{
							if (f && !Target)
								f->SetText("A", COL_STATE);
						}
						else if (!_strnicmp(txt, "deleted file", 12))
						{
							if (f && !Target)
								f->SetText("D", COL_STATE);
						}
						else if (!_strnicmp(txt, "index", 5) ||
								 !_strnicmp(txt, "commit", 6)   ||
								 !_strnicmp(txt, "Author:", 7)   ||
								 !_strnicmp(txt, "Date:", 5)   ||
								 !_strnicmp(txt, "+++", 3)   ||
								 !_strnicmp(txt, "---", 3))
						{
							// Ignore
						}
						else
						{
							Diffs.Print("%s\n", line.Get());
						}
						break;
					}
				}
			}

			if (f && Diffs.GetSize() > 0)
			{
				f->SetDiff(Diffs.NewLStr());
				Diffs.Empty();
			}

			if (Target)
			{
				TraceFiles("ParseDiffs preview", Uri.sPath.Get(), "rows=%zu", (size_t)d->Files->Length());
				break;
			}
			
			for (auto &ns: conflicted)
			{
				// Files not yet inserted into the tree are only in the local list
				auto f = findFile(ns.path);
				TraceFiles("ParseDiffs unmerged", Uri.sPath.Get(), "path='%s' reused=%d",
					ns.path.Get() ? ns.path.Get() : "", f != nullptr);
				if (!f)
				{
					f = new VcFile(d, this, Rev, IsWorking);

					f->SetText("C", COL_STATE);
					f->SetText(ns.path.Replace("\\","/"), COL_FILENAME);
					f->GetStatus();
					Files.Insert(f);
				}
			}

			InsertFiles(Files);
			break;
		}
		case VcHg:
		{
			LString Sep("\n");
			LString::Array a = s.Split(Sep);
			LString::Array Diffs;
			VcFile *f = NULL;
			List<LListItem> Files;
			LProgressDlg Prog(GetTree(), 1000);

			Prog.SetDescription("Reading diff lines...");
			Prog.SetRange(a.Length());
			// Prog.SetYieldTime(300);

			for (unsigned i=0; i<a.Length(); i++)
			{
				const char *Ln = a[i];
				if (!_strnicmp(Ln, "diff", 4))
				{
					if (f)
						f->SetDiff(Sep.Join(Diffs));
					Diffs.Empty();

					auto MainParts = a[i].Split(" -r ");
					auto FileParts = MainParts.Last().Split(" ",1);
					LString Fn = FileParts.Last();

					f = FindFile(Fn);
					if (!f)
						f = new VcFile(d, this, Rev, IsWorking);

					f->SetText(Fn.Replace("\\","/"), COL_FILENAME);
					// f->SetText(Status, COL_STATE);
					Files.Insert(f);
				}
				else if (!_strnicmp(Ln, "index", 5) ||
						 !_strnicmp(Ln, "commit", 6)   ||
						 !_strnicmp(Ln, "Author:", 7)   ||
						 !_strnicmp(Ln, "Date:", 5)   ||
						 !_strnicmp(Ln, "+++", 3)   ||
						 !_strnicmp(Ln, "---", 3))
				{
					// Ignore
				}
				else
				{
					Diffs.Add(a[i]);
				}

				Prog.Value(i);
				if (Prog.IsCancelled())
					break;
			}
			if (f && Diffs.Length())
			{
				f->SetDiff(Sep.Join(Diffs));
				Diffs.Empty();
			}
			InsertFiles(Files);
			break;
		}
		case VcSvn:
		{
			List<LListItem> Files;
			LString::Array a = s.Replace("\r").Split("\n");
			LString Diff;
			VcFile *f = NULL;
			bool InPreamble = false;
			bool InDiff = false;
			for (unsigned i=0; i<a.Length(); i++)
			{
				const char *Ln = a[i];
				if (!_strnicmp(Ln, "Index:", 6))
				{
					if (f)
					{
						f->SetDiff(Diff);
						f->Select(false);
					}
					Diff.Empty();
					InDiff = false;
					InPreamble = false;

					LString Fn = a[i].Split(":", 1).Last().Strip();

					f = FindFile(Fn);
					if (!f)
						f = new VcFile(d, this, Rev, IsWorking);

					f->SetText(Fn.Replace("\\","/"), COL_FILENAME);
					f->SetText("M", COL_STATE);
					f->GetStatus();
					Files.Insert(f);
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
					if (!strncmp(Ln, "--- ", 4) ||
						!strncmp(Ln, "+++ ", 4))
					{
					}
					else
					{
						if (Diff) Diff += "\n";
						Diff += a[i];
					}
				}
			}
			InsertFiles(Files);
			if (f && Diff)
			{
				f->SetDiff(Diff);
				Diff.Empty();
			}
			break;
		}
		case VcCvs:
		{
			break;
		}
		default:
		{
			LAssert(!"Impl me.");
			break;
		}
	}

	// I don't feel this is necessary? There is no change to sort order,
	// visibility or anything, just displaying the diff?
	// d->Log->Print("FilterCurrentFiles: %s\n", __FUNCTION__);
	// FilterCurrentFiles();
	return true;
}

bool VcFolder::ParseFiles(int Result, LString s, ParseParams *Params)
{
	d->ClearFiles();
	ParseDiffs(s, Params->Str, false);
	IsFilesCmd = false;
	d->Log->Print("FilterCurrentFiles: %s\n", __FUNCTION__);
	FilterCurrentFiles();

	return false;
}

#if HAS_LIBSSH
void VcFolder::OnSshCmd(SshParams *p)
{
	if (!p || !p->f)
	{
		LAssert(!"Param error.");
		return;
	}

	LString s = p->Output;
	int Result = p->ExitCode;
	if (Result == ErrSubProcessFailed)
	{
		CmdErrors++;
	}
	else if (p->Parser)
	{
		bool Reselect = CALL_MEMBER_FN(*this, p->Parser)(Result, s, p->Params);
		if (Reselect)
		{
			if (LTreeItem::Select())
				Select(true);
		}
	}
	
	if (p->Params &&
		p->Params->Callback)
	{
		p->Params->Callback(Result, s);
	}
}
#endif

void VcFolder::OnPulse()
{
	bool Reselect = false, CmdsChanged = false;
	static bool Processing = false;
	
	if (!Processing)
	{	
		Processing = true;	// Lock out processing, if it puts up a dialog or something...
							// bad things happen if we try and re-process something.	

		for (unsigned i=0; i<Cmds.Length(); i++)
		{
			auto c = Cmds[i];
			if (!c)
			{
				Cmds.DeleteAt(i--, true);
				continue;
			}

			if (c->Rd->GetState() == LThread::THREAD_INIT)
			{
				if (CmdActiveThreads < CmdMaxThreads)
				{
					// Start ready thread...
					c->Rd->Run();
					CmdActiveThreads++;
				}
			}
			else if (c->Rd->IsExited())
			{
				// Thread is finished...
				CmdActiveThreads--;

				auto s = c->GetBuf();
				auto Result = c->Rd->ExitCode();

				if (Result == ErrSubProcessFailed)
				{
					if (!CmdErrors)
						d->Log->Print("Error: Can't run '%s'\n", GetVcName());
					CmdErrors++;
				}
				else if (c->PostOp)
				{
					if (!Strncmp(s.Get(), "LSUBPROCESS_ERROR\n", 18))
					{
						OnCmdError(s, "Sub process failed.");
					}
					else
					{
						Reselect |= CALL_MEMBER_FN(*this, c->PostOp)(Result, s, c->Params);
					}
				}
				
				if (c->Params &&
					c->Params->Callback)
				{
					c->Params->Callback(Result, s);
				}
					
				Cmds.DeleteAt(i--, true);
				delete c;
				CmdsChanged = true;
			}
		}

		Processing = false;
	}

	if (Reselect)
	{
		if (LTreeItem::Select())
			Select(true);
	}
	
	if (CmdsChanged)
	{
		Update();
	}

	if (CmdErrors)
	{
		d->Tabs->Value(1);
		CmdErrors = false;
	}
}

void VcFolder::OnRemove()
{
	LXmlTag *t = d->Opts.LockTag(OPT_Folders, _FL);
	if (t)
	{
		Uncommit.Reset();
		if (LTreeItem::Select())
		{
			d->Files->Empty();
			d->Commits->RemoveAll();
		}

		bool Found = false;
		auto u = Uri.ToString();
		for (auto c: t->Children)
		{
			if (!c->IsTag(OPT_Folder))
				printf("%s:%i - Wrong tag: %s, %s\n", _FL, c->GetTag(), OPT_Folder);
			else if (!c->GetContent())
				printf("%s:%i - No content.\n", _FL);
			else
			{
				auto Content = c->GetContent();
				if (!_stricmp(Content, u))
				{
					c->RemoveTag();
					delete c;
					Found = true;
					break;
				}
			}
		}
		LAssert(Found);

		d->Opts.Unlock();
	}
}

void VcFolder::Empty()
{
	Type = VcNone;
	
	IsCommit = false;
	IsUpdate = false;
	IsFilesCmd = false;
	CommitListDirty = false;
	LogStatus = LogState::None;
	IsUpdatingCounts = false;
	IsBranches = StatusNone;
	GitRefsRefreshPending = false;
	GitHeadRefreshPending = false;
	IsIdent = StatusNone;

	Unpushed = Unpulled = -1;
	CmdErrors = 0;
	CurrentCommitIdx = -1;

	CurrentCommit.Empty();
	RepoUrl.Empty();
	VcCmd.Empty();
	AuthorLocal = TAuthor();
	AuthorGlobal = TAuthor();
	Uncommit.Reset();
	Log.DeleteObjects();

	d->Commits->Empty();
	d->Files->Empty();

	if (!Uri.IsFile())	
		SetColourType(TColRemote);
}

class LRewriteAuthor : public LDialog, public RewriteInfo
{
public:
	LRewriteAuthor(LView *parent)
	{
		SetParent(parent);
		LoadFromResource(ID_REWRITE_AUTHOR);
		MoveSameScreen(parent);
	}

	int OnNotify(LViewI *Ctrl, const LNotification &n) override
	{
		switch (Ctrl->GetId())
		{
			case IDOK:
				oldAuthor.name = GetCtrlName(ID_OLD_NAME);
				oldAuthor.email = GetCtrlName(ID_OLD_EMAIL);
				newAuthor.name = GetCtrlName(ID_NEW_NAME);
				newAuthor.email = GetCtrlName(ID_NEW_EMAIL);
			case IDCANCEL:
				EndModal(Ctrl->GetId() == IDOK);
				break;
		}

		return 0;
	}
};

void VcFolder::OnMouseClick(LMouse &m)
{
	if (m.IsContextMenu())
	{
		LSubMenu s;
		s.AppendItem("Browse To", IDM_BROWSE_FOLDER, Uri.IsFile());
		s.AppendItem(
			#ifdef WINDOWS
			"Command Prompt At",
			#else
			"Terminal At",
			#endif
			IDM_TERMINAL, Uri.IsFile());
		s.AppendItem("Clean", IDM_CLEAN);
		s.AppendSeparator();
		s.AppendItem("Pull", IDM_PULL);
		s.AppendItem("Status", IDM_STATUS);
		s.AppendItem("Push", IDM_PUSH);
		s.AppendItem("Update Subs", IDM_UPDATE_SUBS, GetType() == VcGit);
		s.AppendItem("Goto Item", ID_GOTO_ITEM);
		s.AppendSeparator();
		s.AppendItem("Remove", IDM_REMOVE);
		s.AppendItem("Remote URL", ID_REMOTE_URL);
		if (!Uri.IsFile())
		{
			s.AppendSeparator();
			s.AppendItem("Edit Location", IDM_EDIT);
		}
		if (GetType() == VcGit)
		{
			s.AppendItem("Rewrite Author", ID_REWRITE_AUTHOR);
		}
		
		m -= GetTree()->ScrollPxPos();
		auto Cmd = s.Float(GetTree(), m);
		switch (Cmd)
		{
			case IDM_BROWSE_FOLDER:
			{
				LBrowseToFile(LocalPath());
				break;
			}
			case IDM_TERMINAL:
			{
				auto p = LocalPath();
				TerminalAt(p);
				break;
			}
			case IDM_CLEAN:
			{
				Clean();
				break;
			}
			case IDM_PULL:
			{
				Pull();
				break;
			}
			case IDM_STATUS:
			{
				FolderStatus();
				break;
			}
			case IDM_PUSH:
			{
				Push();
				break;
			}
			case IDM_UPDATE_SUBS:
			{
				UpdateSubs();
				break;
			}
			case IDM_REMOVE:
			{
				OnRemove();
				delete this;
				break;
			}
			case IDM_EDIT:
			{
				auto Dlg = new LInput(GetTree(), Uri.ToString(), "URI:", "Remote Folder Location");
				Dlg->DoModal([this, Dlg](auto dlg, auto ctrlId)
				{
					if (ctrlId)
					{
						Uri.Set(Dlg->GetStr());
						Empty();
						Select(true);
					}
				});
				break;
			}
			case ID_REMOTE_URL:
			{
				GetRemoteUrl([this](auto code, auto str)
				{
					LString Url = str.Strip();
					if (Url)
					{
						auto remoteDlg = new LRemoteUrl(GetTree(), Url);
						remoteDlg->DoModal([this, remoteDlg](auto dlg, auto code)
						{
							if (code)
							{
								// user wants to change the URL
								SetRemoteUrl(remoteDlg->url);
							}
						});
					}
				});
				break;
			}
			case ID_GOTO_ITEM:
			{
				LClipBoard clip(GetTree());
				auto txt = clip.Text();

				if (auto inp = new LInput(GetTree(), txt, "Item path:", "Goto Item"))
					inp->DoModal([this, inp](auto dlg, auto status)
					{
						if (!status)
							return;

						if (auto path = inp->GetStr())
						{
							GotoItem(path);
						}
					});
				break;
			}
			case ID_REWRITE_AUTHOR:
			{
				if (auto dlg = new LRewriteAuthor(GetTree()))
					dlg->DoModal([this, dlg](auto dialog, auto code)
						{
							if (code)
								RewriteAuthor(*dlg);
						});

				break;
			}
			default:
				break;
		}
	}
}

void VcFolder::GotoItem(LString path)
{
	pathParts = path.SplitDelimit("\\/");
	PathSeek();
}

void VcFolder::PathSeek()
{
	LTreeItem *item = this;
	for (size_t i=0; i<pathParts.Length(); i++)
	{
		auto p = pathParts[i];
		if (!item->Expanded())
			item->Expanded(true);

		LTreeItem *match = nullptr;
		for (auto c = item->GetChild(); c; c = c->GetNext())
		{
			auto txt = c->GetText();
			if (p.Equals(txt))
			{
				match = c;
				break;
			}
		}

		if (match)
			item = match;
		else
			break;
	}

	if (item && item != (LTreeItem*)this)
	{
		if (!item->Select())
			item->Select(true);
		item->ScrollTo();
	}
}

void VcFolder::GetCommit(LString hash, std::function<void(TCommitInfo&)> callback)
{
	switch (GetType())
	{
		default:
		{
			NoImplementation(_FL);
			break;
		}
		case VcGit:
		{
			auto args = LString::Fmt("show --no-patch %s", hash.Get());
			ParseParams *p = new ParseParams;
			p->Callback = [this, callback=std::move(callback)](auto code, auto str)
				{
					// process the show command
					auto doubleNl = str.Find("\n\n");
					if (doubleNl >= 0)
					{
						TCommitInfo inf;
						auto hdrs = str(0, doubleNl);
						inf.message = str(doubleNl + 2, -1).Strip();
						for (auto ln: hdrs.SplitDelimit("\n"))
						{
							auto var = ln.SplitDelimit(" \t:", 1);
							if (var.Length() == 2)
							{
								if (var[0].Equals("commit"))
									inf.hash = var[1].Strip();
								else if (var[0].Equals("Merge"))
									inf.mergeParents = var[1].Strip().SplitDelimit();
								else if (var[0].Equals("Author"))
									inf.author.Set(var[1].Strip());
								else if (var[0].Equals("Date"))
									inf.dateStr = var[1].Strip();
							}
						}
						
						if (inf.hash)
						{
							callback(inf);
						}
					}
					else LAssert(!"unexpected fmt");
				};
			StartCmd(args, nullptr, p);
			break;
		}
	}
}

void VcFolder::CherryPick(	LString hash,
							/// This is an optional NEW commit message:
							LString newMessage,
							/// THe parent index to use: 1=main branch, 2=feature branch
							int parentIdx,
							/// Optional callback for status
							std::function<void(bool)> callback)
{
	switch (GetType())
	{
		default:
		{
			NoImplementation(_FL);
			break;
		}
		case VcGit:
		{
			LString args;
			LString mergeOpt = parentIdx >= 0 ? LString::Fmt(" -m %u", parentIdx) : LString();

			if (newMessage)
			{
				// Apply the changes without committing, then commit with the supplied message.
				args = LString::Fmt("cherry-pick --no-commit%s %s", mergeOpt.Get(), hash.Get());

				auto msg = newMessage.Replace("\"", "\\\"");

				auto p = new ParseParams;
				p->Callback = [this, msg, callback](auto code, auto str)
					{
						if (code)
						{
							if (callback)
								callback(false);
							return;
						}

						auto commitArgs = LString::Fmt("commit -m \"%s\"", msg.Get());

						ParseParams *cp = nullptr;
						if (callback)
						{
							if ((cp = new ParseParams))
							{
								cp->Callback = [this, callback](auto code, auto str)
									{
										callback(code == 0);
									};
							}
						}
						StartCmd(commitArgs, nullptr, cp);
					};
				StartCmd(args, nullptr, p);
			}
			else
			{
				args = LString::Fmt("cherry-pick%s %s", mergeOpt.Get(), hash.Get());

				ParseParams *p = nullptr;
				if (callback)
				{
					if ((p = new ParseParams))
					{
						p->Callback = [this, callback](auto code, auto str)
							{
								callback(code == 0);					
							};
					}
				}
				StartCmd(args, nullptr, p);
			}
			break;
		}
	}
}

LString &VcFolder::GetCurrentBranch()
{
	return CurrentBranch;
}

void VcFolder::SetCurrentBranch(LString name)
{
	if (CurrentBranch != name)
	{
		CurrentBranch = name;
		if (IsBranches != StatusActive)
			UpdateBranchUi();
	}
}

void VcFolder::Checkout(const char *Rev, bool isBranch)
{
	if (!Rev || IsUpdate)
		return;
	
	LString Args;

	LAutoPtr<ParseParams> params(new ParseParams(isBranch ? "Branch" : "Rev"));

	NewRev = Rev;
	switch (GetType())
	{
		case VcGit:
			Args.Printf("checkout %s", Rev);
			IsUpdate = StartCmd(Args, &VcFolder::ParseCheckout, params.Release(), LogNormal);
			break;
		case VcSvn:
			Args.Printf("up -r %s", Rev);
			IsUpdate = StartCmd(Args, &VcFolder::ParseCheckout, params.Release(), LogNormal);
			break;
		case VcHg:
			Args.Printf("update -r %s", Rev);
			IsUpdate = StartCmd(Args, &VcFolder::ParseCheckout, params.Release(), LogNormal);
			break;
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}
}

void VcFolder::Delete(const char *Path, bool KeepLocal)
{
	switch (GetType())
	{
		case VcHg:
		{
			LString args;
			if (KeepLocal)
				args.Printf("forget \"%s\"", Path);
			else
				args.Printf("remove \"%s\"", Path);

			StartCmd(args, &VcFolder::ParseDelete);
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}
}

struct GitRewriteThread :
	public LThread,
	public LCancel
{
	using TCallback = std::function<void(bool)>;
	RewriteInfo info;
	LString path;
	TCallback callback;
	LStream *log;
	constexpr static const char *tool = "https://raw.githubusercontent.com/newren/git-filter-repo/main/git-filter-repo";

	GitRewriteThread(RewriteInfo inf, LString localPath, LStream *logger, TCallback cb) :
		LThread("GitRewriteThread"),
		info(inf),
		path(localPath),
		log(logger),
		callback(cb)
	{		
		Run();
	}

	~GitRewriteThread()
	{
		Cancel();
		WaitForExit();
	}

	int Error(const char *msg)
	{
		log->Print("GitRewriteThread error: %s\n", msg);
		return -1;
	}

	int Main()
	{
		const char *toolLeaf = "git-filter-repo.py";
		auto toolPath = LFile::Path(path) / toolLeaf;

		// Is the tool installed?
		if (LFileExists(toolPath.c_str()))
		{
			// Not installed so...
			LStringPipe out;
			LError outErr;
			if (!LGetUri(this, &out, &outErr, tool))
				return Error(LString::Fmt("failed to download tool: %s", outErr.ToString().Get()));

			LFile outFile(toolPath.c_str(), O_WRITE);
			if (outFile)
			{
				outFile.SetSize(0);
				outFile.Write(out.NewLStr());
				outFile.Close();
			}
		}
		
		// Now construct cmd line and run the tool:
		LString args = LString::Fmt("%s --force --commit-callback '\n"
			"old_email = b\\\"%s\\\"\n"
			"correct_name = b\\\"%s\\\"\n"
			"correct_email = b\\\"%s\\\"\n"
			"\n"
			"if commit.committer_email == old_email:\n"
			"	commit.committer_name = correct_name\n"
			"	commit.committer_email = correct_email\n"
			"\n"
			"if commit.author_email == old_email:\n"
			"	commit.author_name = correct_name\n"
			"	commit.author_email = correct_email\n"
			"'",
			toolLeaf,
			info.oldAuthor.email.Get(),
			info.newAuthor.name.Get(),
			info.newAuthor.email.Get());
		LSubProcess sub("python", args);
		sub.SetInitFolder(path);
		if (sub.Start())
		{
			sub.Communicate(log);
		}

		log->Print("GitRewriteThread finished: %i\n", sub.GetExitValue());
		return 0;
	}
};

void VcFolder::RewriteAuthor(RewriteInfo info)
{
	switch (GetType())
	{
		case VcGit:
		{
			rewriteThread.Reset(new GitRewriteThread(info, LocalPath(), d->Log,
				[this](auto status)
				{
					if (status)
						Refresh();
				}));
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}
}

bool VcFolder::ParseDelete(int Result, LString s, ParseParams *Params)
{
	switch (GetType())
	{
		case VcHg:
		{			
			break;
		}
		default:
			break;
	}

	return true;
}

void VcFolder::DeleteBranch(const char *Name, ParseParams::TCallback cb)
{
	if (!Name)
		return OnCmdError(LString(), "No name specified.");

	switch (GetType())
	{
		case VcGit:
		{
			LString args;
			args.Printf("branch -D \"%s\"", Name);

			ParseParams *params = nullptr;
			if (cb)
				params = new ParseParams(std::move(cb));
			StartCmd(args, nullptr, params);
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}
}

void VcFolder::MergeBranch(const char *Name, ParseParams::TCallback cb)
{
	if (!Name)
		return OnCmdError(LString(), "No name specified.");

	switch (GetType())
	{
		case VcGit:
		{
			LString args;
			args.Printf("merge \"%s\"", Name);

			ParseParams *params = nullptr;
			if (cb)
				params = new ParseParams(std::move(cb));
			StartCmd(args, nullptr, params);
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}
}

void VcFolder::CreateBranch(const char *Name, ParseParams::TCallback cb)
{
	if (!Name)
		return OnCmdError(LString(), "No name specified.");

	switch (GetType())
	{
		case VcGit:
		{
			LString args;
			args.Printf("checkout -b \"%s\"", Name);

			ParseParams *params = nullptr;
			if (cb)
				params = new ParseParams(std::move(cb));
			StartCmd(args, nullptr, params);
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////
struct SshFindEntry
{
	LString Flags, Name, User, Group;
	uint64_t Size;
	LDateTime Modified, Access;

	SshFindEntry &operator =(const LString &s)
	{
		auto p = s.SplitDelimit("/");
		if (p.Length() == 7)
		{
			Flags = p[0];
			Group = p[1];
			User = p[2];
			Access.Set((uint64_t) p[3].Int());
			Modified.Set((uint64_t) p[4].Int());
			Size = p[5].Int();
			Name = p[6];
		}

		return *this;
	}

	bool IsDir() { return Flags(0) == 'd'; }
	bool IsHidden() { return Name(0) == '.'; }
	const char *GetName() { return Name; }
	static int Compare(SshFindEntry *a, SshFindEntry *b) { return Stricmp(a->Name.Get(), b->Name.Get()); }
};

bool VcFolder::ParseRemoteFind(int Result, LString s, ParseParams *Params)
{
	if (!Params || !s)
		return false;

	auto Lines = s.SplitDelimit("\r\n");
	if (Result)
	{
		d->Log->Print("%s:%i - error: %s\n", _FL, s.Get());
		LPopupNotification::Message(GetTree()->GetWindow(), LString::Fmt("Error: %s", Lines.Last().Get()));
		return false;
	}

	auto Parent = Params->Leaf ? static_cast<LTreeItem*>(Params->Leaf) : static_cast<LTreeItem*>(this);
	LUri u(Params->Str);

	// Parse the output
	LArray<SshFindEntry> Entries;
	for (size_t i=1; i<Lines.Length(); i++)
	{
		auto &e = Entries.New();
		e = Lines[i];
		if (!e.Name)
			Entries.PopLast();
	}
	Entries.Sort(SshFindEntry::Compare);

	// Get a map of existing entries:
	LHashTbl<ConstStrKey<char,false>, LTreeItem*> existing;
	for (auto i = Parent->GetChild(); i; i = i->GetNext())
	{
		auto txt = i->GetText();
		existing.Add(txt, i);
	}

	for (auto &Dir: Entries)
	{
		auto name = Dir.GetName();
		if (existing.Find(name))
			continue;

		if (Dir.IsDir())
		{
			if (Dir.GetName()[0] != '.')
			{
				new VcLeaf(this, Parent, Params->Str, Dir.GetName(), true);
			}
		}
		else if (!Dir.IsHidden())
		{
			auto Ext = LGetExtension(Dir.GetName());
			if (!Ext) continue;
			if (!stricmp(Ext, "c") ||
				!stricmp(Ext, "cpp") ||
				!stricmp(Ext, "h"))
			{
				LUri Path = u;
				Path += Dir.GetName();
				new VcLeaf(this, Parent, Params->Str, Dir.GetName(), false);
			}
		}
	}

	PathSeek();
	return false;
}

void VcFolder::ReadDir(LTreeItem *Parent, const char *ReadUri)
{
	LUri u(ReadUri);

	if (u.IsFile())
	{
		// Read child items
		LDirectory Dir;
		LString parentUri = ReadUri;
		if (parentUri(-1) != '/')
			parentUri += "/";

		auto localPath = u.LocalPath();
		/*
		auto debug = "C:\\code\\lgi\\trunk\\.hg\\store\\data\\templates\\mac\\basic__gui\\"; //%name%.xcodeproj
		if (!Stricmp(localPath.Get(), debug))
		{
			int asd=0;
		}
		LgiTrace("localPath: %s\n", localPath.Get());
		*/

		for (int b = Dir.First(localPath); b; b = Dir.Next())
		{
			auto name = Dir.GetName();
			if (Dir.IsHidden())
				continue;
				
			new VcLeaf(this, Parent, parentUri, name, Dir.IsDir());
		}

		PathSeek();
	}
	#if HAS_LIBSSH
	else
	{
		auto c = d->GetConnection(ReadUri, RemotePrompt);
		if (!c)
			return;
		
		LString uri = ReadUri;
		if (uri(-1) != '/')
			uri += "/";

		LString Path = u.sPath(Uri.sPath.Length(), -1).LStrip("/");
		LString Args;
		Args.Printf("\"%s\" -maxdepth 1 -printf \"%%M/%%g/%%u/%%A@/%%T@/%%s/%%P\n\"", Path ? Path.Get() : ".");

		auto *Params = new ParseParams(uri);
		Params->Leaf = dynamic_cast<VcLeaf*>(Parent);

		c->Command(this, "find", Args, &VcFolder::ParseRemoteFind, Params, SshConnection::LogNone);
		return;
	}
	#endif

	Parent->Sort([](auto a, auto b)
		{
			VcLeaf *A = dynamic_cast<VcLeaf*>(a);
			VcLeaf *B = dynamic_cast<VcLeaf*>(b);
			if (!A || !B)
				return 0;
			return A->Compare(B);
		});
}

void VcFolder::OnVcsType(LString errorMsg)
{
	if (!d)
	{
		LAssert(!"No priv instance");
		return;
	}

	#if HAS_LIBSSH
	auto c = d->GetConnection(Uri.ToString(), RemotePrompt, false);
	if (c)
	{
		auto NewType = c->Types.Find(Uri.sPath);
		if (NewType && NewType != Type)
		{
			if (NewType == VcError)
			{
				OnCmdError(LString(), errorMsg);
			}
			else
			{
				Type = NewType;
				ClearError();
				Update();

				if (LTreeItem::Select())
					Select(true);

				for (auto &e: OnVcsTypeEvents)
					e();
				OnVcsTypeEvents.Empty();
			}
		}
	}
	#endif
}

void VcFolder::DoExpand()
{
	if (Tmp)
	{
		Tmp->Remove();
		DeleteObj(Tmp);
		ReadDir(this, Uri.ToString());
	}
}

void VcFolder::OnExpand(bool b)
{
	if (b)
		DoExpand();
}

void VcFolder::ListCommit(VcCommit *c)
{
	if (!IsFilesCmd)
	{
		LString Args;
		switch (GetType())
		{
			case VcGit:
				Args.Printf("show%s  --ignore-cr-at-eol %s^..%s", DiffContextOption().Get(), c->GetRev(), c->GetRev());
				IsFilesCmd = StartCmd(Args, &VcFolder::ParseFiles, new ParseParams(c->GetRev()));
				break;
			case VcSvn:
				Args.Printf("log --verbose --diff -r %s", c->GetRev());
				IsFilesCmd = StartCmd(Args, &VcFolder::ParseFiles, new ParseParams(c->GetRev()));
				break;
			case VcCvs:
			{
				d->ClearFiles();
				for (unsigned i=0; i<c->Files.Length(); i++)
				{				
					VcFile *f = new VcFile(d, this, c->GetRev(), false);
					if (f)
					{
						f->SetText(c->Files[i], COL_FILENAME);
						d->Files->Insert(f);
					}
				}
				d->Log->Print("FilterCurrentFiles: %s\n", __FUNCTION__);
				FilterCurrentFiles();
				break;
			}
			case VcHg:
			{
				Args.Printf("diff%s --change %s", DiffContextOption().Get(), c->GetRev());
				IsFilesCmd = StartCmd(Args, &VcFolder::ParseFiles, new ParseParams(c->GetRev()));
				break;
			}
			default:
				LAssert(!"Impl me.");
				break;
		}

		if (IsFilesCmd)
			d->ClearFiles();
	}
}

LString ConvertUPlus(LString s)
{
	LArray<uint32_t> c;
	LUtf8Ptr p(s);
	int32 ch;
	while ((ch = p))
	{
		if (ch == '{')
		{
			auto n = p.GetPtr();
			if (n[1] == 'U' &&
				n[2] == '+')
			{
				// Convert unicode code point
				p += 3;
				ch = (int32)htoi(p.GetPtr());
				c.Add(ch);
				while ((ch = p) != '}')
					p++;
			}
			else c.Add(ch);
		}
		else c.Add(ch);
		p++;
	}
	
	c.Add(0);
	return LString((LString::Char32*)c.AddressOf());
}

void VcFolder::SetColourType(TColourType t)
{
	switch (t)
	{
		case TColNone:
			GetCss(true)->Color(LCss::ColorInherit);
			break;
		case TColChanged:
			GetCss(true)->Color(LColour(255, 128, 0));
			break;
		case TColError:
			GetCss(true)->Color(LColour::Red);
			break;
		case TColRemote:
			GetCss(true)->Color(LColour::Blue);
			break;
		case TColSuccess:
			GetCss(true)->Color(LColour::Green);
			break;
	}
}

bool VcFolder::ParseStatus(int Result, LString s, ParseParams *Params)
{
	TraceFiles("ParseStatus", Uri.sPath.Get(), "exit=%d selected=%d rows=%zu",
		Result, (int)LTreeItem::Select(), (size_t)d->Files->Length());
	bool ShowUntracked = d->Wnd()->GetCtrlValue(ID_UNTRACKED) != 0;
	bool IsWorking = Params ? Params->IsWorking : false;
	List<LListItem> Ins;

	if (!Strncmp(s.Get(), LSubProcess::sErrorStr, Strlen(LSubProcess::sErrorStr)))
	{
		auto msg = s.SplitDelimit("\n", 1)[-1];
		OnCmdError(s, msg);
		return false;
	}

	switch (GetType())
	{
		case VcCvs:
		{
			LHashTbl<ConstStrKey<char>,VcFile*> Map;
			for (auto i: *d->Files)
			{
				if (auto f = dynamic_cast<VcFile*>(i))
					Map.Add(f->GetText(COL_FILENAME), f);
			}

			#if 0
			LFile Tmp("C:\\tmp\\output.txt", O_WRITE);
			Tmp.Write(s);
			Tmp.Close();
			#endif

			auto a = s.Split("===================================================================");
			for (auto i : a)
			{
				auto Lines = i.SplitDelimit("\r\n");
				if (Lines.Length() == 0)
					continue;
				auto f = Lines[0].Strip();
				if (f.Find("File:") == 0)
				{
					auto Parts = f.SplitDelimit("\t");
					auto File = Parts[0].Split(": ").Last().Strip();
					auto Status = Parts[1].Split(": ").Last();
					LString WorkingRev;

					for (auto l : Lines)
					{
						auto p = l.Strip().Split(":", 1);
						if (p.Length() > 1 &&
							p[0].Strip().Equals("Working revision"))
						{
							WorkingRev = p[1].Strip();
						}
					}

					auto f = Map.Find(File);
					if (!f)
					{
						if ((f = new VcFile(d, this, WorkingRev, IsWorking)))
							Ins.Insert(f);
					}
					if (f)
					{
						f->SetText(Status, COL_STATE);
						f->SetText(File, COL_FILENAME);
						f->Update();
					}
				}
				else if (f(0) == '?' &&
						ShowUntracked)
				{
					LString File = f(2, -1);

					auto f = Map.Find(File);
					if (!f)
					{
						if ((f = new VcFile(d, this, LString(), IsWorking)))
							Ins.Insert(f);
					}
					if (f)
					{
						f->SetText("?", COL_STATE);
						f->SetText(File, COL_FILENAME);
						f->Update();
					}
				}
			}

			for (auto i: *d->Files)
			{
				if (auto f = dynamic_cast<VcFile*>(i))
				{
					if (f->GetStatus() == VcFile::SUnknown)
						f->SetStatus(VcFile::SUntracked);
				}
			}
			break;
		}
		case VcGit:
		{
			if (IsLocal())
			{
				if (Result)
				{
					OnCmdError(s, "Could not read Git status.");
					return false;
				}

				size_t offset = 0;
				auto nextRecord = [&]() -> const char *
				{
					auto start = s.Get() + offset;
					auto end = static_cast<const char *>(std::memchr(start, '\0', s.Length() - offset));
					if (!end)
						return nullptr;
					offset = end - s.Get() + 1;
					return start;
				};
				while (offset < s.Length())
				{
					auto record = nextRecord();
					if (!record || strlen(record) < 4 || record[2] != ' ')
					{
						Ins.DeleteObjects();
						OnCmdError(s, "Invalid Git status record.");
						return false;
					}

					const char x = record[0], y = record[1];
					const char *path = record + 3;
					const char *original = nullptr;
					if (x == 'R' || x == 'C' || y == 'R' || y == 'C')
					{
						// In porcelain -z, the destination comes first, then the source.
						original = offset < s.Length() ? nextRecord() : nullptr;
						if (!original || !*original)
						{
							Ins.DeleteObjects();
							OnCmdError(s, "Missing source path in Git status.");
							return false;
						}
					}

					if ((x == '?' && !ShowUntracked) || x == '!')
						continue;

					const bool conflict = x == 'U' || y == 'U' ||
						(x == y && (x == 'A' || x == 'D'));
					const bool staged = !conflict && x != ' ' && x != '?';
					char state[] = { x == ' ' ? y : x, x == ' ' || y == ' ' || x == '?' ? '\0' : y, '\0' };
					auto f = new VcFile(d, this, LString(), IsWorking);
					f->SetText(conflict ? "C" : state, COL_STATE);
					f->SetText(path, COL_FILENAME);
					f->SetStaged(staged);
					f->SetGitIndexOnly(staged && y == ' ', original);
					if (!conflict && (x == 'C' || y == 'C' || x == 'T' || y == 'T'))
						f->SetStatus(x == 'C' ? VcFile::SAdded : VcFile::SModified);
					TraceFiles("ParseStatus row", Uri.sPath.Get(), "xy='%c%c' path='%s'",
						x, y, path);
					Ins.Insert(f);
				}
				break;
			}

			auto Lines = s.SplitDelimit("\r\n");
			int Fmt = ToolVersion[VcGit] >= Ver2Int("2.8.0") ? 2 : 1;
			for (auto Ln : Lines)
			{
				VcFile *f = nullptr;
				auto Type = Ln(0);

				d->Log->Print("%i: type=%c ln='%s'\n", Fmt, Type, Ln.Get());
				if (Ln.Lower().Find("error:") >= 0)
				{
					OnCmdError(s, Ln);
					break;
				}
				else if (Ln.Find("usage: git") >= 0)
				{
					// It's probably complaining about the --porcelain=2 parameter
					OnCmdError(s, "Args error");
					break;
				}
				else if (Type != '?')
				{
					if (Fmt == 2)
					{
						// Unmerged entries ('u') have 11 fields, the rest of the entry types have 9
						LString::Array p = Ln.SplitDelimit(" ", Type == 'u' ? 10 : 8);
						if (p.Length() < 7)
							d->Log->Print("%s:%i - Error: not enough tokens: '%s'\n", _FL, Ln.Get());
						else
						{
							auto path = p[6];
							if ((f = new VcFile(d, this, path, IsWorking)))
							{
								auto state = p[1].Strip(".");
								auto pos = p[1].Find(state);
								
								// d->Log->Print("%s state='%s' pos=%i\n", path.Get(), state.Get(), (int)pos);
								
								f->SetText(state, COL_STATE);
								f->SetText(p.Last(), COL_FILENAME);
								f->SetStaged(pos == 0);
							}
						}
					}
					else if (Fmt == 1)
					{
						LString::Array p = Ln.SplitDelimit(" ");
						if ((f = new VcFile(d, this, LString(), IsWorking)))
						{
							f->SetText(p[0], COL_STATE);
							f->SetText(p.Last(), COL_FILENAME);
						}
					}
				}
				else if (ShowUntracked)
				{
					if ((f = new VcFile(d, this, LString(), IsWorking)))
					{
						f->SetText("?", COL_STATE);
						f->SetText(Ln(2,-1), COL_FILENAME);
					}
				}

				if (f)
				{
					auto path = f->GetFileName();
					auto state = f->GetText(COL_STATE);
					TraceFiles("ParseStatus row", Uri.sPath.Get(), "type=%c state='%s' path='%s'",
						Type, state ? state : "", path ? path : "");
					Ins.Insert(f);
				}
			}
			break;
		}
		case VcHg:
		case VcSvn:
		{
			if (s.Find("failed to import") >= 0)
			{
				OnCmdError(s, "Tool error.");
				return false;
			}
			
			auto Lines = s.SplitDelimit("\r\n");
			for (auto Ln : Lines)
			{
				char Type = Ln(0);
				if (Ln.Lower().Find("error:") >= 0)
				{
				}
				else if (Ln.Find("client is too old") >= 0)
				{
					OnCmdError(s, "Client too old.");
					return false;
				}
				else if (Strchr(" \t", Type) ||
						Ln.Find("Summary of conflicts") >= 0)
				{
					// Ignore
				}
				else if (Type != '?')
				{
					auto p = Ln.SplitDelimit(" ", 1);
					if (p.Length() != 2)
					{
						LAssert(!"What happen?");
						break;
					}

					LString File;
					if (GetType() == VcSvn)
						File = ConvertUPlus(p.Last());
					else
						File = p.Last();

					if (GetType() == VcSvn &&
						File.Find("+    ") == 0)
					{
						File = File(5, -1);
					}

					if (auto f = new VcFile(d, this, LString(), IsWorking))
					{
						f->SetText(p[0], COL_STATE);
						f->SetText(File.Replace("\\","/"), COL_FILENAME);
						f->GetStatus();
						Ins.Insert(f);
					}
				}
				else if (ShowUntracked)
				{
					if (auto f = new VcFile(d, this, LString(), IsWorking))
					{
						f->SetText("?", COL_STATE);
						f->SetText(Ln(2,-1), COL_FILENAME);
						Ins.Insert(f);
					}
				}
			}
			break;
		}
		default:
		{
			LAssert(!"Impl me.");
			break;
		}
	}

	if (CmdErrors > 0)
		;
	else if ((Unpushed = Ins.Length() > 0))
		SetColourType(TColChanged);
	else
		SetColourType(TColNone);

	Update();
	if (LTreeItem::Select())
	{
		if (GetType() == VcGit && IsLocal())
			InsertFiles(Ins);
		else
			d->Files->Insert(Ins);
		d->Log->Print("FilterCurrentFiles: %s\n", __FUNCTION__);
		FilterCurrentFiles();
	}
	else
	{
		Ins.DeleteObjects();
	}

	return false; // Don't refresh list
}

// Clone/checkout any sub-repositries.
bool VcFolder::UpdateSubs()
{
	LString Arg;
	switch (GetType())
	{
		default:
		case VcSvn:
		case VcHg:
		case VcCvs:
			return false;
		case VcGit:
			Arg = "submodule update --init --recursive";
			break;
	}

	return StartCmd(Arg, &VcFolder::ParseUpdateSubs, NULL, LogNormal);
}

bool VcFolder::ParseUpdateSubs(int Result, LString s, ParseParams *Params)
{
	if (auto sel = d->Commits->GetSelected())
	{
		if (auto uncommit = dynamic_cast<VcFolder::UncommitedItem*>(sel))
			// update working folder after updating the subs...
			ListWorkingFolder();
	}

	return false;
}

void VcFolder::FolderStatus(const char *uri, VcLeaf *Notify)
{
	LUri Uri(uri);
	if (Uri.IsFile() && Uri.sPath)
	{
		LFile::Path p(Uri.sPath(1,-1));
		if (!p.IsFolder())
		{
			LAssert(!"Needs to be a folder.");
			return;
		}
	}

	TraceFiles("FolderStatus", Uri.sPath.Get(), "selected=%d rows=%zu",
		(int)LTreeItem::Select(), (size_t)d->Files->Length());
	if (LTreeItem::Select())
		d->ClearFiles();

	LString Arg;
	switch (GetType())
	{
		case VcSvn:
			Arg = "status";
			break;
		case VcHg:
			Arg = d->Wnd()->GetCtrlValue(ID_UNTRACKED) ? "status -u" : "status";
			break;
		case VcCvs:
			Arg = "status -l";
			break;
		case VcGit:
			if (IsLocal())
			{
				Arg = LocalGitStatusCommand(d->Wnd()->GetCtrlValue(ID_UNTRACKED) != 0);
				break;
			}
			if (!ToolVersion[VcGit])
				LAssert(!"Where is the version?");
			
			// What version did =2 become available? It's definitely not in v2.5.4
			// Not in v2.7.4 either...
			if (ToolVersion[VcGit] >= Ver2Int("2.8.0"))
				Arg = "status --porcelain=2";
			else
				Arg = "status --porcelain";
			break;
		default:
			return;
	}

	auto p = new ParseParams;
	if (uri && Notify)
	{
		p->AltInitPath = uri;
		p->Leaf = Notify;
	}
	else
	{
		p->IsWorking = true;
	}
	auto started = StartCmd(Arg, &VcFolder::ParseStatus, p);
	TraceFiles("FolderStatus command", Uri.sPath.Get(), "args='%s' started=%d", Arg.Get(), started);

	switch (GetType())
	{
		case VcHg:
			CountToTip();
			break;
		default:
			break;
	}
}

void VcFolder::CountToTip()
{
	// if (Path.Equals("C:\\Users\\matthew\\Code\\Lgi\\trunk"))
	{
		// LgiTrace("%s: CountToTip, br=%s, idx=%i\n", Path.Get(), CurrentBranch.Get(), (int)CurrentCommitIdx);

		if (!CurrentBranch)
			GetBranches(new ParseParams("CountToTip"));
		else if (CurrentCommitIdx < 0)
			GetCurrentRevision(new ParseParams("CountToTip"));
		else
		{
			LString Arg;
			Arg.Printf("id -n -r %s", CurrentBranch.Get());
			StartCmd(Arg, &VcFolder::ParseCountToTip);
		}
	}
}

bool VcFolder::ParseCountToTip(int Result, LString s, ParseParams *Params)
{
	switch (GetType())
	{
		case VcHg:
			if (CurrentCommitIdx >= 0)
			{
				auto p = s.Strip();
				auto idx = p.Int();
				if (idx >= CurrentCommitIdx)
				{
					Unpulled = (int) (idx - CurrentCommitIdx);
					Update();
				}
			}
			break;
		default:
			break;
	}

	return false;
}

void VcFolder::ListWorkingFolder()
{
	TraceFiles("ListWorkingFolder", Uri.sPath.Get(), "inflight=%d rows=%zu",
		IsListingWorking, (size_t)d->Files->Length());
	if (IsListingWorking)
		return;

	d->ClearFiles();
		
	bool Untracked = d->Wnd()->GetCtrlValue(ID_UNTRACKED) != 0;

	LString Arg;
	switch (GetType())
	{
		case VcPending:
			OnVcsTypeEvents.Add([this]()
			{
				ListWorkingFolder();
			});
			break;
		case VcCvs:
			if (Untracked)
				Arg = "-qn update";
			else
				Arg = "-q diff --brief";
			break;
		case VcSvn:
			Arg = "status";
			break;
		case VcGit:
			if (IsLocal())
				Arg = LocalGitStatusCommand(Untracked);
			else
			{
				Arg = "status -vv";
				if (Untracked)
					Arg += " -u";
			}
			break;
		case VcHg:
			Arg.Printf("status -mard%s", Untracked ? "u" : "");
			break;
		default:
			return;
	}

	IsListingWorking = StartCmd(Arg, &VcFolder::ParseWorking);
	TraceFiles("ListWorkingFolder command", Uri.sPath.Get(), "args='%s' started=%d",
		Arg.Get(), IsListingWorking);
}

bool VcFolder::ParseConflicts(int Result, LString s, ParseParams *Params)
{
	switch (GetType())
	{
		case VcHg:
		{
			if (Result)
				break;
			auto lines = s.SplitDelimit("\n");
			for (auto line: lines)
			{
				auto parts = line.SplitDelimit(" \t", 1);
				if (parts[0].Equals("U"))
				{
					auto f = FindFile(parts.Last());
					if (!f)
					{
						f = new VcFile(d, this, LString(), true);
						f->SetText(parts[0], COL_STATE);
						f->SetText(parts[1], COL_FILENAME);
						f->GetStatus();
						d->Files->Insert(f);
					}
					else
					{
						f->SetText(parts[0], COL_STATE);
						f->SetStatus(VcFile::SConflicted);
						f->Update();
					}
				}
			}
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}
	
	return false;
}

void VcFolder::ConflistCheck()
{
	switch (GetType())
	{
		case VcHg:
		{
			StartCmd("resolve -l", &VcFolder::ParseConflicts);
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}
}

void VcFolder::GitAdd()
{
	if (!PostAdd)
		return;

	LString Args;
	if (PostAdd->Files.Length() == 0)
	{
		LString m(PostAdd->Msg);
		m = m.Replace("\"", "\\\"");
		Args.Printf("commit -m \"%s\"", m.Get());
		IsCommit = StartCmd(Args, &VcFolder::ParseCommit, PostAdd->Param, LogNormal);
		PostAdd.Reset();
	}
	else
	{
		char NativeSep[] = {GetPathSep(), 0};
		LString Last = PostAdd->Files.Last();
		Args.Printf("add \"%s\"", Last.Replace("\"", "\\\"").Replace("/", NativeSep).Get());
		PostAdd->Files.PopLast();	
		StartCmd(Args, &VcFolder::ParseGitAdd, NULL, LogNormal);
	}
}

bool VcFolder::ParseGitAdd(int Result, LString s, ParseParams *Params)
{
	if (Result)
	{
		OnCmdError(s, "add failed.");
	}
	else
	{
		GitAdd();
	}

	return false;
}

bool VcFolder::ParseCommit(int Result, LString s, ParseParams *Params)
{
	if (LTreeItem::Select())
		Select(true);

	CommitListDirty = Result == 0;
	CurrentCommit.Empty();
	IsCommit = false;

	if (Result)
	{
		switch (GetType())
		{
			case VcGit:
			{
				if (s.Find("Please tell me who you are") >= 0)
				{
					auto i = new LInput(GetTree(), "", "Git user name:", AppName);
					i->DoModal([this, i](auto dlg, auto ctrlId)
					{
						if (ctrlId)
						{
							LString Args;
							Args.Printf("config --global user.name \"%s\"", i->GetStr().Get());
							StartCmd(Args);

							auto inp = new LInput(GetTree(), "", "Git user email:", AppName);
							i->DoModal([this, inp](auto dlg, auto ctrlId)
							{
								if (ctrlId)
								{
									LString Args;
									Args.Printf("config --global user.email \"%s\"", inp->GetStr().Get());
									StartCmd(Args);
								}
							});
						}
					});
				}
				break;
			}
			default:
				break;
		}
		
		return false;
	}

	if (Result == 0 && LTreeItem::Select())
	{
		d->ClearFiles();

		auto *w = d->Diff ? d->Diff->GetWindow() : NULL;
		if (w)
			w->SetCtrlName(IDC_MSG, NULL);
	}

	switch (GetType())
	{
		case VcGit:
		{
			Unpushed++;
			CommitListDirty = true;
			Update();

			if (Params && Params->Str.Find("Push") >= 0)
				Push();
			break;
		}
		case VcSvn:
		{
			CurrentCommit.Empty();
			CommitListDirty = true;

			GetTree()->SendNotify((LNotifyType)LvcCommandEnd);
			if (!Result)
			{
				Unpushed = 0;
				Update();
				SetColourType(TColSuccess);
			}
			break;
		}
		case VcHg:
		{
			CurrentCommit.Empty();
			CommitListDirty = true;
			GetTree()->SendNotify((LNotifyType)LvcCommandEnd);
			if (!Result)
			{
				Unpushed = 0;
				Update();

				if (Params && Params->Str.Find("Push") >= 0)
					Push();
				else
					SetColourType(TColSuccess);
			}
			break;
		}
		case VcCvs:
		{
			CurrentCommit.Empty();
			CommitListDirty = true;
			GetTree()->SendNotify((LNotifyType)LvcCommandEnd);
			if (!Result)
			{
				Unpushed = 0;
				Update();
				SetColourType(TColSuccess);
			}
			break;
		}
		default:
		{
			LAssert(!"Impl me.");
			break;
		}
	}

	return true;
}

bool isPersonalUrl(LString s)
{
	const char *personalUrl[] = {
		"phab.mallen.id.au",
		"github.com/memecode"
	};
	for (int i=0; i<CountOf(personalUrl); i++)
		if (s.Lower().Find(personalUrl[i]) >= 0)
			return true;
	return false;
}

void VcFolder::Commit(const char *Msg, const char *Branch, bool AndPush)
{
	if (preCommitCheck)
	{
		preCommitCheck = false;
		GetRemoteUrl
		(
			[
				this,
				msg = LString(Msg),
				branch = LString(Branch),
				AndPush
			]
			(auto code, auto url)
			{
				if (isPersonalUrl(url))
				{
					// Check if the author is set correctly...
					GetAuthors
					(
						[this, msg, branch, AndPush](auto local, auto global)
						{
							bool localOk =	local &&
											local.name == "Matthew Allen" &&
											local.email == "fret@memecode.com";
							bool globalOk =	!local &&
											global.name == "Matthew Allen" &&
											global.email == "fret@memecode.com";
							if (localOk || globalOk)
								Commit(msg, branch, AndPush);
							else
								LgiMsg(GetTree(), "Author name/email not setup for personal repo.", AppName, MB_OK);
						}
					);
				}
				else
				{
					Commit(msg, branch, AndPush);
				}
			}
		);
		return;
	}

	#if 1

	LArray<VcFile*> Add;
	bool Partial = false;
	for (auto fp: *d->Files)
	{
		if (auto f = dynamic_cast<VcFile*>(fp))
		{
			int c = f->Checked();
			if (c > 0)
				Add.Add(f);
			else
				Partial = true;
		}
	}

	if (CurrentBranch && Branch &&
		!CurrentBranch.Equals(Branch))
	{
		auto Msg = LString::Fmt("%s\ncur=%s new=%s",
			LLoadString(IDS_NEW_BRANCH_Q),
			CurrentBranch.Get(),
			Branch);
		auto Response = LgiMsg(GetTree(), Msg, AppName, MB_YESNO);
		if (Response != IDYES)
			return;

		LJson j;
		j.Set("Command", "commit");
		j.Set("Msg", Msg);
		j.Set("AndPush", (int64_t)AndPush);
		StartBranch(Branch, j.GetJson());
		return;
	}

	if (!IsCommit)
	{
		LString Args;
		ParseParams *Param = AndPush ? new ParseParams("Push") : NULL;

		switch (GetType())
		{
			case VcGit:
			{
				if (Add.Length() == 0)
				{
					break;
				}
				else if (Partial)
				{
					if (PostAdd.Reset(new GitCommit))
					{
						PostAdd->Files.SetFixedLength(false);
						for (auto f : Add)
							PostAdd->Files.Add(f->GetFileName());
						PostAdd->Msg = Msg;
						PostAdd->Branch = Branch;
						PostAdd->Param = Param;
						GitAdd();
					}
				}
				else
				{
					LString m(Msg);
					m = m.Replace("\"", "\\\"");
					Args.Printf("commit -am \"%s\"", m.Get());
					IsCommit = StartCmd(Args, &VcFolder::ParseCommit, Param, LogNormal);
				}
				break;
			}
			case VcSvn:
			{
				LString::Array a;
				a.New().Printf("commit -m \"%s\"", Msg);
				for (auto pf: Add)
				{
					LString s = pf->GetFileName();
					if (s.Find(" ") >= 0)
						a.New().Printf("\"%s\"", s.Get());
					else
						a.New() = s;
				}

				Args = LString(" ").Join(a);
				IsCommit = StartCmd(Args, &VcFolder::ParseCommit, Param, LogNormal);

				if (d->Tabs && IsCommit)
				{
					d->Tabs->Value(1);
					GetTree()->SendNotify((LNotifyType)LvcCommandStart);
				}
				break;
			}
			case VcHg:
			{
				LString::Array a;
				LString CommitMsg = Msg;
				TmpFile Tmp;
				if (CommitMsg.Find("\n") >= 0)
				{
					Tmp.Create().Write(Msg);
					a.New().Printf("commit -l \"%s\"", Tmp.GetName());
				}
				else
				{				
					a.New().Printf("commit -m \"%s\"", Msg);
				}
				if (Partial)
				{
					for (auto pf: Add)
					{
						LString s = pf->GetFileName();
						if (s.Find(" ") >= 0)
							a.New().Printf("\"%s\"", s.Get());
						else
							a.New() = s;
					}
				}

				Args = LString(" ").Join(a);
				IsCommit = StartCmd(Args, &VcFolder::ParseCommit, Param, LogNormal);

				if (d->Tabs && IsCommit)
				{
					d->Tabs->Value(1);
					GetTree()->SendNotify((LNotifyType)LvcCommandStart);
				}
				break;
			}
			case VcCvs:
			{
				LString a;
				a.Printf("commit -m \"%s\"", Msg);
				IsCommit = StartCmd(a, &VcFolder::ParseCommit, NULL, LogNormal);
				break;
			}
			default:
			{
				OnCmdError(LString(), "No commit impl for type.");
				break;
			}
		}
	}
	
	#endif
}

bool VcFolder::ParseStartBranch(int Result, LString s, ParseParams *Params)
{
	switch (GetType())
	{
		case VcHg:
		{
			if (Result == 0 && Params && Params->Str)
			{
				LJson j(Params->Str);
				auto cmd = j.Get("Command");
				if (cmd.Equals("commit"))
				{
					auto Msg = j.Get("Msg");
					auto AndPush = j.Get("AndPush").Int();
					if (Msg)
					{
						Commit(Msg, NULL, AndPush > 0);
					}
				}
			}
			break;
		}
		default:
		{
			OnCmdError(LString(), "No commit impl for type.");
			break;
		}
	}
	
	return true;
}

void VcFolder::StartBranch(const char *BranchName, const char *OnCreated)
{
	if (!BranchName)
		return;
	
	switch (GetType())
	{
		case VcHg:
		{
			LString a;
			a.Printf("branch \"%s\"", BranchName);

			StartCmd(a, &VcFolder::ParseStartBranch, OnCreated ? new ParseParams(OnCreated) : NULL);
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}	
}

void VcFolder::Push(bool NewBranchOk)
{
	LString Args;
	bool Working = false;
	switch (GetType())
	{
		case VcHg:
		{
			auto args = NewBranchOk ? "push --new-branch" : "push";
			Working = StartCmd(args, &VcFolder::ParsePush, NULL, LogNormal);
			break;
		}
		case VcGit:
		{
			LString args;
			if (NewBranchOk)
			{
				if (CurrentBranch)
				{
					args.Printf("push --set-upstream origin %s", CurrentBranch.Get());
				}
				else
				{
					OnCmdError(LString(), "Don't have the current branch?");
					return;
				}
			}
			else
			{
				args = "push";
			}

			Working = StartCmd(args, &VcFolder::ParsePush, NULL, LogNormal);
			break;
		}
		case VcSvn:
		{
			// Nothing to do here.. the commit pushed the data already
			break;
		}
		default:
		{
			OnCmdError(LString(), "No push impl for type.");
			break;
		}
	}

	if (d->Tabs && Working)
	{
		d->Tabs->Value(1);
		GetTree()->SendNotify((LNotifyType)LvcCommandStart);
	}
}

bool VcFolder::ParsePush(int Result, LString s, ParseParams *Params)
{
	bool Status = false;
	if (GetType() == VcGit)
		RefreshGitRefs();
	
	if (Result)
	{
		bool needsNewBranchPerm = false;

		switch (GetType())
		{
			case VcHg:
			{
				needsNewBranchPerm = s.Find("push creates new remote branches") >= 0;
				break;
			}
			case VcGit:
			{
				needsNewBranchPerm = s.Find("The current branch") >= 0 &&
									 s.Find("has no upstream branch") >= 0;
				break;
			}
			default:
				break;
		}

		if (needsNewBranchPerm &&
			LgiMsg(GetTree(), LLoadString(IDS_CREATE_NEW_BRANCH), AppName, MB_YESNO) == IDYES)
		{
			Push(true);
			return false;
		}
		
		OnCmdError(s, "Push failed.");
	}
	else
	{
		switch (GetType())
		{
			case VcGit:
				break;
			case VcSvn:
				break;
			default:
				break;
		}

		Unpushed = 0;
		SetColourType(TColSuccess);
		Update();
		Status = true;
	}

	GetTree()->SendNotify((LNotifyType)LvcCommandEnd);
	return Status; // no reselect
}

void VcFolder::Pull(int AndUpdate, LoggingType Logging)
{
	bool Status = false;

	if (AndUpdate < 0)
		AndUpdate = GetTree()->GetWindow()->GetCtrlValue(ID_UPDATE) != 0;

	switch (GetType())
	{
		case VcNone:
			return;
		case VcHg:
			Status = StartCmd(AndUpdate ? "pull -u" : "pull", &VcFolder::ParsePull, NULL, Logging);
			break;
		case VcGit:
			Status = StartCmd(	AndUpdate ? "pull" : "fetch",
								&VcFolder::ParsePull,
								new ParseParams(AndUpdate ? "update" : ""),
								Logging);
			break;
		case VcSvn:
			Status = StartCmd("up", &VcFolder::ParsePull, NULL, Logging);
			break;
		case VcPending:
			OnVcsTypeEvents.New() = [this, AndUpdate, Logging]()
			{
				Pull(AndUpdate, Logging);
			};
			break;
		default:
			NoImplementation(_FL);
			break;
	}

	if (d->Tabs && Status)
	{
		d->Tabs->Value(1);
		GetTree()->SendNotify((LNotifyType)LvcCommandStart);
	}
}

bool VcFolder::ParsePull(int Result, LString s, ParseParams *Params)
{
	GetTree()->SendNotify((LNotifyType)LvcCommandEnd);
	bool GitHistoryChanged = false;
	if (GetType() == VcGit)
	{
		// Even a failed pull may have fetched refs or left merge conflicts.
		bool update = Params && Params->Str.Equals("update");
		RefreshGitRefs();
		if (update)
		{
			CurrentCommit.Empty();
			if (IsIdent == StatusActive)
				GitHeadRefreshPending = true;
			else
				IsIdent = StatusNone;
		}
		GitHistoryChanged = update || !d->GitLocalBranchesOnly();
		if (GitHistoryChanged)
			CommitListDirty = true;
		if (update && d->CurFolder == this && Uncommit && Uncommit->LListItem::Select())
			ListWorkingFolder();
	}

	if (Result)
	{
		if (Params && Params->Str.Equals("log"))
			LogStatus = LogState::Error;

		if (GetType() == VcGit && s.Find("would be overwritten by merge") >= 0)
		{
			// Pick out the indented file names between the error header and the "Please move..." hint.
			LString::Array Files;
			bool Collect = false;
			for (auto Ln: s.SplitDelimit("\n"))
			{
				if (Ln.Find("would be overwritten by merge") >= 0)
				{
					Collect = true;
					continue;
				}

				if (!Collect)
					continue;

				auto p = Ln.Strip();
				if (!p || p.Find("Please move or remove") >= 0 || p.Find("Aborting") >= 0)
					break;

				Files.Add(p);
			}

			if (Files.Length() > 0)
			{
				LString Msg;
				const int MAX_FILES = 5;

				auto fileStr = LString("\n").Join(Files.Length() > MAX_FILES ? Files.Slice(0, MAX_FILES) : Files);
				if (Files.Length() > MAX_FILES)
					fileStr += "\n...etc...";

				Msg.Printf("Pull failed because these untracked files would be overwritten by the merge:\n\n%s\n\nDelete them (move to trash) and retry the pull?",
							fileStr.Get());
				if (LgiMsg(GetTree(), Msg, AppName, MB_YESNO) == IDYES)
				{
					LFile::Path Base(LocalPath());
					for (auto &f: Files)
					{
						LFile::Path p(Base);
						p += f;
						LError err;
						if (!FileDev->Delete(p.GetFull(), &err))
						{
							LgiTrace("%s:%i - delete(%s) failed with: %s\n", _FL, p.GetFull().Get(), err.ToString().Get());
						}
					}

					bool AndUpdate = Params && Params->Str.Equals("update");
					Pull(AndUpdate, LogNormal);
					return false;
				}
			}
		}

		OnCmdError(s, "Pull failed.");
		return GitHistoryChanged;
	}
	else ClearError();

	switch (GetType())
	{
		case VcGit:
		{
			bool HasUpdates = false;
			auto Lines = s.SplitDelimit("\n");
			for (auto Ln : Lines)
			{
				auto p = Ln.Strip();
				if (!p)
					continue;

				if (p.Find("Already up to date") >= 0 ||
					p.Find("Already up-to-date") >= 0)
				{
					continue;
				}

				// fetch output: skip pure no-op tracking lines.
				if (p.Find("->") >= 0)
				{
					if (p.Find("[up to date]") >= 0)
						continue;

					HasUpdates = true;
					break;
				}

				// pull output: merge or fast-forward applied.
				if (p.Find("Updating ") == 0 ||
					p.Find("Fast-forward") >= 0 ||
					p.Find("files changed") >= 0)
				{
					HasUpdates = true;
					break;
				}
			}

			if (HasUpdates)
				SetColourType(TColSuccess);
			else
				SetColourType(TColNone);
			break;
		}
		case VcHg:
		{
			CurrentCommit.Empty();
			
			auto Lines = s.SplitDelimit("\n");
			bool HasUpdates = false;
			for (auto Ln: Lines)
			{
				if (Ln.Find("files updated") < 0)
					continue;

				auto Parts = Ln.Split(",");
				for (auto p: Parts)
				{
					auto n = p.Strip().Split(" ", 1);
					if (n.Length() == 2)
					{
						if (n[0].Int() > 0)
							HasUpdates = true;
					}
				}
			}
			if (HasUpdates)
				SetColourType(TColSuccess);
			else
				SetColourType(TColNone);
			break;
		}
		case VcSvn:
		{
			// Svn also does a merge by default and can update our current position...
			CurrentCommit.Empty();

			auto a = s.SplitDelimit("\r\n");
			for (auto &Ln: a)
			{
				if (Ln.Find("At revision") >= 0)
				{
					auto p = Ln.SplitDelimit(" .");
					CurrentCommit = p.Last();
					break;
				}
				else if (Ln.Find("svn cleanup") >= 0)
				{
					OnCmdError(s, "Needs cleanup");
					break;
				}
			}

			if (Params && Params->Str.Equals("log"))
			{
				LVariant Limit;
				d->Opts.GetValue(OPT_SvnLimit, Limit);
				
				LString Args;
				if (Limit.CastInt32() > 0)
					Args.Printf("log --limit %i", Limit.CastInt32());
				else
					Args = "log";
				
				LogStatus = StartCmd(Args, &VcFolder::ParseLog) ? LogState::Logging : LogState::Error;
				printf("%s:%i - LogStatus=%i\n", _FL, (int)LogStatus);
				return false;
			}
			break;
		}
		default:
			break;
	}

	if (GetType() == VcGit)
		return GitHistoryChanged;

	CommitListDirty = true;
	return true; // Yes - reselect and update
}

void VcFolder::MergeToLocal(LString Rev)
{
	switch (GetType())
	{
		case VcGit:
		{
			LString Args;
			Args.Printf("merge -m \"Merge with %s\" %s", Rev.Get(), Rev.Get());
			StartCmd(Args, &VcFolder::ParseMerge, NULL, LogNormal);
			break;
		}
		case VcHg:
		{
			LString Args;
			Args.Printf("merge -r %s", Rev.Get());
			StartCmd(Args, &VcFolder::ParseMerge, NULL, LogNormal);
			break;
		}
		default:
			LgiMsg(GetTree(), LLoadString(IDS_ERR_NO_IMPL_FOR_TYPE), AppName);
			break;
	}
}

void VcFolder::RevertCommit(const char *Rev)
{
	if (!Rev || !*Rev)
		return;

	switch (GetType())
	{
		case VcGit:
		{
			size_t parentCount = 0;
			for (auto c : Log)
			{
				if (c && c->IsRev(Rev))
				{
					parentCount = c->GetParents()->Length();
					break;
				}
			}

			LString args;
			if (parentCount > 1)
			{
				auto q = LString::Fmt(
					"Commit %s is a merge commit.\nRevert using first parent (-m 1)?",
					Rev);
				if (LgiMsg(GetTree(), q, AppName, MB_YESNO) != IDYES)
					return;

				args.Printf("revert --no-edit -m 1 %s", Rev);
			}
			else
			{
				args.Printf("revert --no-edit %s", Rev);
			}

			auto p = new ParseParams;
			if (p)
			{
				p->Callback = [this](auto code, auto out)
					{
						d->Log->Print("%s:%i - revert handler: %i, %s\n", _FL, code, out.Get());
						if (code == 0)
						{
							CommitListDirty = true;
							ListWorkingFolder();
							SetColourType(TColNone);
						}
						else
						{
							OnCmdError(out, "Failed to revert commit.");
						}
					};
			}

			StartCmd(args, NULL, p, LogNormal);
			break;
		}
		case VcHg:
		{
			LString args;
			args.Printf("backout -r %s -m \"Backout %s\"", Rev, Rev);

			auto p = new ParseParams;
			if (p)
			{
				p->Callback = [this](auto code, auto out)
					{
						if (code == 0)
						{
							CommitListDirty = true;
							ListWorkingFolder();
							SetColourType(TColNone);
						}
						else
						{
							OnCmdError(out, "Failed to revert commit.");
						}
					};
			}

			StartCmd(args, NULL, p, LogNormal);
			break;
		}
		case VcSvn:
		{
			LString args;
			args.Printf("merge -c -%s .", Rev);

			auto p = new ParseParams;
			if (p)
			{
				p->Callback = [this](auto code, auto out)
					{
						if (code == 0)
						{
							ListWorkingFolder();
							SetColourType(TColNone);
						}
						else
						{
							OnCmdError(out, "Failed to revert commit.");
						}
					};
			}

			StartCmd(args, NULL, p, LogNormal);
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}
}

bool VcFolder::ParseMerge(int Result, LString s, ParseParams *Params)
{
	switch (GetType())
	{
		case VcGit:
		case VcHg:
			if (Result == 0)
				CommitListDirty = true;
			else
				OnCmdError(s, LLoadString(IDS_ERR_MERGE_FAILED));
			break;
		default:
			LAssert(!"Impl me.");
			break;
	}

	return true;
}

void VcFolder::Refresh()
{
	CommitListDirty = true;
	
	CurrentCommit.Empty();
	GitNames.Empty();
	Branches.DeleteObjects();
	if (IsBranches != StatusActive)
		IsBranches = StatusNone;
	else if (GetType() == VcGit)
		GitRefsRefreshPending = true;
	if (Uncommit && Uncommit->LListItem::Select())
		Uncommit->Select(true);
	
	Select(true);
}

void VcFolder::Clean()
{
	switch (GetType())
	{
		case VcSvn:
			StartCmd("cleanup", &VcFolder::ParseClean, NULL, LogNormal);
			break;
		default:
			LgiMsg(GetTree(), LLoadString(IDS_ERR_NO_IMPL_FOR_TYPE), AppName);
			break;
	}
}

bool VcFolder::ParseClean(int Result, LString s, ParseParams *Params)
{
	switch (GetType())
	{
		case VcSvn:
			if (Result == 0)
				SetColourType(TColNone);
			break;
		default:
			LAssert(!"Impl me.");
			break;
	}

	return false;
}

LColour VcFolder::BranchColour(const char *Name)
{
	if (!Name)
		return GetPaletteColour(0);

	auto b = Branches.Find(Name);
	if (!b) // Must be a new one?
	{
		int i = 1;
		for (auto b: Branches)
		{
			auto &v = b.value;
			if (!v->Colour.IsValid())
			{
				if (v->Default)
					v->Colour = GetPaletteColour(0);
				else
					v->Colour = GetPaletteColour(i++);
			}
		}
		
		Branches.Add(Name, b = new VcBranch(Name));
		b->Colour = b->Default ? GetPaletteColour(0) : GetPaletteColour((int)Branches.Length());
	}

	return b ? b->Colour : GetPaletteColour(0);
}

void VcFolder::CurrentRev(std::function<void(LString)> Callback)
{
	LString Cmd;
	Cmd.Printf("id -i");
	RunCmd(Cmd, LogNormal, [Callback](auto r)
	{
		if (r.Code == 0)
			Callback(r.Out.Strip());
	});
}

bool VcFolder::RenameBranch(LString NewName, LArray<VcCommit*> &Revs)
{
	switch (GetType())
	{
		case VcHg:
		{
			// Update to the ancestor of the commits
			LHashTbl<StrKey<char>,int> Refs(0, -1);
			for (auto c: Revs)
			{
				for (auto p:*c->GetParents())
					if (Refs.Find(p) < 0)
						Refs.Add(p, 0);
				if (Refs.Find(c->GetRev()) >= 0)
					Refs.Add(c->GetRev(), 1);
			}
			LString::Array Ans;
			for (auto i:Refs)
			{
				if (i.value == 0)
					Ans.Add(i.key);
			}

			LArray<VcCommit*> Ancestors = d->GetRevs(Ans);
			if (Ans.Length() != 1)
			{
				// We should only have one ancestor
				LString s, m;
				s.Printf("Wrong number of ancestors: " LPrintfInt64 ".\n", Ans.Length());
				for (auto i: Ancestors)
				{
					m.Printf("\t%s\n", i->GetRev());
					s += m;
				}
				LgiMsg(GetTree(), s, AppName, MB_OK);
				break;
			}

			LArray<VcCommit*> Top;
			for (auto c:Revs)
			{
				for (auto p:*c->GetParents())
					if (Refs.Find(p) == 0)
						Top.Add(c);
			}
			if (Top.Length() != 1)
			{
				d->Log->Print("Error: Can't find top most commit. (%s:%i)\n", _FL);
				return false;
			}

			// Create the new branch...
			auto First = Ancestors.First();
			LString Cmd;
			Cmd.Printf("update -r " LPrintfInt64, First->GetIndex());
			RunCmd(Cmd, LogNormal, [this, &Cmd, NewName, &Top](auto r)
			{
				if (r.Code)
				{
					d->Log->Print("Error: Cmd '%s' failed. (%s:%i)\n", Cmd.Get(), _FL);
					return;
				}

				Cmd.Printf("branch \"%s\"", NewName.Get());
				RunCmd(Cmd, LogNormal, [this, &Cmd, NewName, &Top](auto r)
				{
					if (r.Code)
					{
						d->Log->Print("Error: Cmd '%s' failed. (%s:%i)\n", Cmd.Get(), _FL);
						return;
					}

					// Commit it to get a revision point to rebase to
					Cmd.Printf("commit -m \"Branch: %s\"", NewName.Get());
					RunCmd(Cmd, LogNormal, [this, &Cmd, NewName, &Top](auto r)
					{
						if (r.Code)
						{
							d->Log->Print("Error: Cmd '%s' failed. (%s:%i)\n", Cmd.Get(), _FL);
							return;
						}

						CurrentRev([this, &Cmd, NewName, &Top](auto BranchNode)
						{
							// Rebase the old tree to this point
							Cmd.Printf("rebase -s %s -d %s", Top.First()->GetRev(), BranchNode.Get());
							RunCmd(Cmd, LogNormal, [this, &Cmd, NewName, Top](auto r)
							{
								if (r.Code)
								{
									d->Log->Print("Error: Cmd '%s' failed. (%s:%i)\n", Cmd.Get(), _FL);
									return;
								}

								CommitListDirty = true;
								d->Log->Print("Finished rename.\n", _FL);
							});
						});
					});
				});
			});
			break;
		}
		default:
		{
			LgiMsg(GetTree(), LLoadString(IDS_ERR_NO_IMPL_FOR_TYPE), AppName);
			break;
		}
	}

	return true;
}

bool VcFolder::ParseAddFile(int Result, LString s, ParseParams *Params)
{
	switch (GetType())
	{
		case VcCvs:
		{
			if (Result)
			{
				d->Tabs->Value(1);
				OnCmdError(s, LLoadString(IDS_ERR_ADD_FAILED));
			}
			else ClearError();

			break;
		}
		case VcGit:
		{
			if (Result)
			{
				d->Tabs->Value(1);
				OnCmdError(s, LLoadString(IDS_ERR_ADD_FAILED));
			}
			else ClearError();

			ListWorkingFolder();
			break;
		}
		case VcHg:
		case VcSvn:
		{
			if (Result)
			{
				d->Tabs->Value(1);
				OnCmdError(s, LLoadString(IDS_ERR_ADD_FAILED));
			}
			else ClearError();

			ListWorkingFolder();
			break;
		}
		default:
			break;
	}

	return false;
}

bool VcFolder::AddFile(const char *Path, bool AsBinary)
{
	if (!Path)
		return false;

	switch (GetType())
	{
		case VcCvs:
		{
			auto p = LString(Path).RSplit(DIR_STR, 1);
			ParseParams *params = NULL;
			if (p.Length() >= 2)
			{
				if ((params = new ParseParams))
					params->AltInitPath = p[0];
			}

			LString a;
			a.Printf("add%s \"%s\"", AsBinary ? " -kb" : "", p.Length() > 1 ? p.Last().Get() : Path);
			return StartCmd(a, &VcFolder::ParseAddFile, params);
			break;
		}
		case VcGit:
		{
			LString a;
			a.Printf("add \"%s\"", GetFilePart(Path).Get());
			return StartCmd(a, &VcFolder::ParseAddFile);
		}
		case VcHg:
		{
			LString a;
			a.Printf("add%s \"%s\"", AsBinary ? " --binary" : "", GetFilePart(Path).Get());
			return StartCmd(a, &VcFolder::ParseAddFile);
		}
		case VcSvn:
		{
			LString a;
			a.Printf("add --force \"%s\"", GetFilePart(Path).Get());
			return StartCmd(a, &VcFolder::ParseAddFile);
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}

	return false;
}

bool VcFolder::ParseRevert(int Result, LString s, ParseParams *Params)
{
	if (GetType() == VcSvn)
	{
		if (s.Find("Skipped ") >= 0)
			Result = 1; // Stupid svn... *sigh*
	}

	if (Result)
	{
		OnCmdError(s, LLoadString(IDS_ERR_REVERT_FAILED));
	}

	ListWorkingFolder();
	return false;
}

bool VcFolder::Revert(LString::Array &Uris, const char *Revision, bool RevertToBefore)
{
	if (Uris.Length() == 0)
		return false;

	switch (GetType())
	{
		case VcGit:
		{
			LStringPipe cmd, paths;
			LAutoPtr<ParseParams> params;
			if (Revision)
			{
				cmd.Print("checkout %s%s", Revision, RevertToBefore ? "^" : "");
			}
			else
			{
				// Unstage the file...
				cmd.Print("reset");
			}
			
			for (auto u: Uris)
			{
				auto Path = GetFilePart(u);
				paths.Print(" \"%s\"", Path.Get());
			}
			auto p = paths.NewLStr();
			cmd.Write(p);
			
			if (!Revision)
			{
				if (params.Reset(new ParseParams))
				{
					params->Callback = [this, p, RevertToBefore](auto code, auto str)
					{
						LString c;
						c.Printf("checkout %s%s", p.Get(), RevertToBefore ? "^" : "");
						StartCmd(c, &VcFolder::ParseRevert);
					};
				}
			}
			
			return StartCmd(cmd.NewLStr(), &VcFolder::ParseRevert, params.Release());
			break;
		}
		case VcHg:
		case VcSvn:
		{
			LAssert(!RevertToBefore); // Impl me!!

			LStringPipe p;
			if (Revision)
				p.Print("revert -r %s", Revision);
			else
				p.Print("revert");
			for (auto u: Uris)
			{
				auto Path = GetFilePart(u);
				p.Print(" \"%s\"", Path.Get());
			}

			auto a = p.NewLStr();			
			return StartCmd(a, &VcFolder::ParseRevert);
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}

	return false;
}

bool VcFolder::ParseResolveList(int Result, LString s, ParseParams *Params)
{
	switch (GetType())
	{
		case VcHg:
		{
			auto lines = s.Replace("\r").Split("\n");
			for (auto &ln: lines)
			{
				auto p = ln.Split(" ", 1);
				if (p.Length() == 2)
				{
					if (p[0].Equals("U"))
					{
						auto f = FindFile(p[1]);
						if (!f)
							f = new VcFile(d, this, LString(), true);
						f->SetText(p[0], COL_STATE);
						f->SetText(p[1], COL_FILENAME);
						f->GetStatus();
						if (f->GetList() != d->Files)
							d->Files->Insert(f);
					}
				}
			}
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}

	return true;
}

bool VcFolder::ParseResolve(int Result, LString s, ParseParams *Params)
{
	switch (GetType())
	{
		case VcGit:
		{
			break;
		}
		case VcHg:
		{
			d->Log->Print("Resolve: %s\n", s.Get());
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}

	return true;
}

bool VcFolder::GetConflict(const char *Path, VcFolder::TConflictCb callback)
{
	if (!Path || !callback)
		return false;
		
	switch (GetType())
	{
		case VcGit:
		{
			enum THashType {
				TBase = 1,
				TOurs = 2,
				TTheirs = 3,
			};
			
			LString args;
			auto local = GetFilePart(Path);
			LAutoPtr<ParseParams> params(new ParseParams(
				[this, callback, uri=LString(Path)](auto code, auto str)
				{
					TConflictInfo info;
					
					if (!code)
					{
						info.uri = uri;
						
						auto lines = str.SplitDelimit("\n");
						for (auto &ln: lines)
						{
							auto p = ln.SplitDelimit(" \t", 3);
							
							if (p.Length() == 4)
							{
								switch (p[2].Int())
								{
									case TBase:
										info.base = p[1];
										break;
									case TOurs:
										info.ours = p[1];
										break;
									case TTheirs:
										info.theirs = p[1];
										break;
								}
							}
						}
					}
					
					callback(info);
				}));

			args.Printf("ls-files -u \"%s\"", local.Get());

			return StartCmd(args, nullptr, params.Release());
		}
		case VcHg:
		case VcSvn:
		case VcCvs:
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}

	return false;
}

bool VcFolder::ConflictDiff(VcFolder::TConflictInfo &info, LString rev, ParseParams::TCallback callback)
{
	if (!rev || !callback)
		return false;

	switch (GetType())
	{
		case VcGit:
		{
			LString args;
			args.Printf("diff%s --ignore-cr-at-eol %s %s", DiffContextOption().Get(), info.base.Get(), rev.Get());

			return StartCmd(args, nullptr, new ParseParams(std::move(callback)));
		}
		case VcHg:
		case VcSvn:
		case VcCvs:
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}

	return false;
}

bool VcFolder::Resolve(const char *Path, LvcResolve Type)
{
	if (!Path)
		return false;

	switch (GetType())
	{
		case VcGit:
		{
			LString a;
			auto local = GetFilePart(Path);
			LAutoPtr<ParseParams> params(new ParseParams(Path));

			switch (Type)
			{
				case ResolveIncoming:
					a.Printf("checkout --theirs \"%s\"", local.Get());
					break;
				case ResolveLocal:
					a.Printf("checkout --ours \"%s\"", local.Get());
					break;
				case ResolveMark:
					a.Printf("add \"%s\"", local.Get());
					break;
				default:
					OnCmdError(Path, "No resolve type implemented.");
					return false;
			}

			if (Type == ResolveIncoming ||
				Type == ResolveLocal)
			{
				// Add the file after the resolution:
				params->Callback = [this, local](auto code, auto str)
				{
					LString a;
					a.Printf("add \"%s\"", local.Get());
					StartCmd(a, &VcFolder::ParseAddFile);
					Refresh();
				};
			}

			return StartCmd(a, &VcFolder::ParseResolve, params.Release());
		}
		case VcHg:
		{
			LString a;
			auto local = GetFilePart(Path);
			switch (Type)
			{
				case ResolveMark:
					a.Printf("resolve -m \"%s\"", local.Get());
					break;
				case ResolveUnmark:
					a.Printf("resolve -u \"%s\"", local.Get());
					break;
				case ResolveLocal:
					a.Printf("resolve -t internal:local \"%s\"", local.Get());
					break;
				case ResolveIncoming:
					a.Printf("resolve -t internal:other \"%s\"", local.Get());
					break;
				case ResolveTool:
				{
					#if defined(MAC)
						a.Printf("resolve -t vscode \"%s\"", local.Get());
					#elif defined(WINDOWS)
						a.Printf("resolve -t winmerge \"%s\"", local.Get());
					#else
						a.Printf("resolve -t kdiff3 \"%s\"", local.Get());
					#endif
					break;
				}
				default:
					LAssert(!"Impl me");
					break;
			}
			if (a)
				return StartCmd(a, &VcFolder::ParseResolve, new ParseParams(Path));
			break;
		}
		case VcSvn:
		case VcCvs:
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}

	return false;
}

bool BlameLine::Parse(VersionCtrl type, LArray<BlameLine> &out, LString in)
{
	auto lines = in.SplitDelimit("\n", -1, false);

	switch (type)
	{
		case VcGit:
		{
			for (auto &ln: lines)
			{
				// auto s = ln.Get();
				auto open = ln.Find("(");
				auto close = ln.Find(")", open);
				if (open > 0 && close > open)
				{
					auto eRef = ln(0, open-1);
					auto fields = ln(open + 1, close);
					auto parts = fields.SplitDelimit();
					
					auto &o = out.New();
					o.ref = eRef;
					o.line = parts.PopLast();

					LString::Array name;
					LDateTime dt;
					for (auto p: parts)
					{
						auto first = p(0);
						if (IsDigit(first))
						{
							if (p.Find("-") > 0)
								dt.SetDate(p);
							else if (p.Find(":") > 0)
								dt.SetTime(p);
						}
						else if (first == '+')
							dt.SetTimeZone((int)p.Int(), false);
						else
							name.Add(p);
					}
					o.user = LString(" ").Join(name);
					o.date = dt.Get();
					o.src = ln(close + 1, -1);
				}
			}
			break;
		}
		case VcHg:
		{
			for (auto &ln: lines)
			{
				auto s = ln.Get();
				while (IsWhite(*s))
					s++;
				auto eUser = strchr(s, ' ');
				if (!eUser)
					continue;
				auto eRef = strchr(eUser, ':');
				if (!eRef)
					continue;
				auto &o = out.New();
				o.user.Set(s, eUser++ - s);
				o.ref.Set(eUser, eRef - eUser);
				o.src = eRef + 1;
			}
			break;
		}
		/*
		case VcSvn:
		{
			break;
		}
		*/
		default:
		{
			LAssert(0);
			return false;
		}
	}

	return true;
}

bool VcFolder::ParseBlame(int Result, LString s, ParseParams *Params)
{
	if (!Params)
	{
		LAssert(!"Need the path in the params.");
		return false;
	}

	LArray<BlameLine> lines;
	if (BlameLine::Parse(GetType(), lines, s))
	{
		if (auto ui = new BrowseUi(BrowseUi::TBlame, d, this, Params->Str))
			ui->ParseBlame(lines, s);
	}
	else NoImplementation(_FL);

	return false;
}

bool VcFolder::Blame(const char *Path)
{
	return BlameInternal(Path, &VcFolder::ParseBlame);
}

/// This is called by both 'Blame' and 'ListAuthors' to get a line by line listing of the
/// authorship of the file.
bool VcFolder::BlameInternal(const char *Path, ParseFn Parser)
{
	if (!Path)
		return false;

	auto file = GetFilePart(Path);
	LAutoPtr<ParseParams> Params(new ParseParams(file));

	LUri u(Path);
	switch (GetType())
	{
		case VcGit:
		{
			LString a;
			a.Printf("blame \"%s\"", file.Get());
			return StartCmd(a, Parser, Params.Release());
			break;
		}
		case VcHg:
		{
			LString a;
			a.Printf("annotate -un \"%s\"", file.Get());
			return StartCmd(a, Parser, Params.Release());
			break;
		}
		case VcSvn:
		{
			LString a;
			a.Printf("blame \"%s\"", file.Get());
			return StartCmd(a, Parser, Params.Release());
			break;
		}
		default:
		{
			NoImplementation(_FL);
			break;
		}
	}

	return true;
}

struct ListAuthorUi : public LWindow
{
	LTableLayout *tbl = nullptr;
	LList *lst = nullptr;
	
	enum Columns {
		cAuthor,
		cLines,
		cPercent,
	};
	
	ListAuthorUi(VcFolder *f, LString path, LArray<BlameLine> &lines)
	{
		AddView(tbl = new LTableLayout(ID_TABLE));
		tbl->SetPourLargest(true);
		auto c = tbl->GetCell(0, 0);
		c->Add(new LTextLabel(ID_STATIC, 0, 0, -1, -1, "Path:"));
		c = tbl->GetCell(1, 0);
		c->Add(new LEdit(ID_PATH, path));
		c = tbl->GetCell(0, 1, true, 2);
		c->Add(lst = new LList(ID_AUTHORS));
		lst->AddColumn("Author");
		lst->AddColumn("Lines");
		lst->AddColumn("Percent");
	
		LRect r(0, 0, 1000, 500);
		SetPos(r);
		if (f)
			if (auto t = f->GetTree())
				if (auto w = t->GetWindow())
					MoveSameScreen(w);
		
		LHashTbl<ConstStrKey<char, false>, int> count;
		for (auto &ln: lines)
		{
			auto cur = count.Find(ln.user);
			count.Add(ln.user, cur+1);
		}
		for (auto p: count)
		{
			auto item = new LListItem;
			item->SetText(p.key, cAuthor);
			item->SetText(LString::Fmt("%i", p.value), cLines);
			item->SetText(LString::Fmt("%.2f", (double)p.value * 100.0 / lines.Length()), cPercent);
			lst->Insert(item);
		}
		lst->ResizeColumnsToContent();
		lst->Sort([](auto a, auto b) -> int64_t
			{
				auto av = a->GetText(cLines);
				auto bv = b->GetText(cLines);
				auto diff = Atoi(bv) - Atoi(av);
				if (!diff)
					return b - a;
				return diff;
			});
		
		if (Attach(nullptr))
		{
			Visible(true);
		}
	}
};

bool VcFolder::ParseListAuthors(int Result, LString s, ParseParams *Params)
{
	if (!Params)
	{
		LAssert(!"Need the path in the params.");
		return false;
	}

	LArray<BlameLine> lines;
	if (!BlameLine::Parse(GetType(), lines, s))
	{
		NoImplementation(_FL);
		return false;
	}
	
	new ListAuthorUi(this, Params->Str, lines);
	return false;
}

bool VcFolder::ListAuthors(const char *Path)
{
	return BlameInternal(Path, &VcFolder::ParseListAuthors);
}

bool VcFolder::SaveFileAs(const char *Path, const char *Revision)
{
	if (!Path || !Revision)
		return false;

	return true;
}

bool VcFolder::ParseSaveAs(int Result, LString s, ParseParams *Params)
{
	return false;
}

bool VcFolder::ParseCounts(int Result, LString s, ParseParams *Params)
{
	switch (GetType())
	{
		case VcGit:
		{
			Unpushed = (int) s.Strip().Split("\n").Length();
			break;
		}
		case VcSvn:
		{
			int64 ServerRev = 0;
			bool HasUpdate = false;

			LString::Array c = s.Split("\n");
			for (unsigned i=0; i<c.Length(); i++)
			{
				LString::Array a = c[i].SplitDelimit();
				if (a.Length() > 1 && a[0].Equals("Status"))
					ServerRev = a.Last().Int();
				else if (a[0].Equals("*"))
					HasUpdate = true;
			}

			if (ServerRev > 0 && HasUpdate)
			{
				int64 CurRev = CurrentCommit.Int();
				Unpulled = (int) (ServerRev - CurRev);
			}
			else Unpulled = 0;
			Update();
			break;
		}
		default:
		{
			LAssert(!"Impl me.");
			break;
		}
	}

	IsUpdatingCounts = false;
	Update();
	return false; // No re-select
}

void VcFolder::SetEol(const char *Path, int Type)
{
	if (!Path) return;

	switch (Type)
	{
		case IDM_EOL_LF:
		{
			ConvertEol(Path, false);
			break;
		}
		case IDM_EOL_CRLF:
		{
			ConvertEol(Path, true);
			break;
		}
		case IDM_EOL_AUTO:
		{
			#ifdef WINDOWS
			ConvertEol(Path, true);
			#else
			ConvertEol(Path, false);
			#endif
			break;
		}
	}
}

void VcFolder::UncommitedItem::Select(bool b)
{
	LListItem::Select(b);
	if (b)
	{
		auto i = d->Tree->Selection();
		if (auto f = dynamic_cast<VcFolder*>(i))
			f->ListWorkingFolder();

		if (d->Msg)
		{
			d->Msg->Name(nullptr);

			if (auto w = d->Msg->GetWindow())
			{
				w->SetCtrlEnabled(IDC_COMMIT, true);
				w->SetCtrlEnabled(IDC_COMMIT_AND_PUSH, true);
			}
		}
	}
}

void VcFolder::UncommitedItem::OnPaint(LItem::ItemPaintCtx &Ctx)
{
	LFont *f = GetList()->GetFont();
	f->Transparent(false);
	f->Colour(Ctx.Fore, Ctx.Back);
	
	LDisplayString ds(f, "(working folder)");
	ds.Draw(Ctx.pDC, Ctx.x1 + ((Ctx.X() - ds.X()) / 2), Ctx.y1 + ((Ctx.Y() - ds.Y()) / 2), &Ctx);
}

//////////////////////////////////////////////////////////////////////////////////////////
VcLeaf::VcLeaf(VcFolder *parent, LTreeItem *Item, LString folderUri, LString leaf, bool folder)
{
	Parent = parent;
	d = Parent->GetPriv();
	LAssert(folderUri.Find("://") >= 0); // Is URI
	LAssert(folderUri(-1)  == '/'); // has trailing folder sep
	Uri.Set(folderUri);
	LAssert(Uri);
	Leaf = leaf;
	Folder = folder;
	Item->Insert(this);

	if (Folder)
	{
		Insert(Tmp = new LTreeItem);
		Tmp->SetText("Loading...");
	}
}

VcLeaf::~VcLeaf()
{
	for (auto l: Log)
	{
		if (!l->GetList())
			delete l;
	}
}

LString VcLeaf::Full()
{
	LUri u = Uri;
	u += Leaf;
	return u.ToString();
}

void VcLeaf::OnBrowse()
{
	auto sFull = Full();
	LUri full(sFull);

	LList *Files = d->Files;
	Files->Empty();

	if (full.IsFile())
	{
		LDirectory Dir;
		for (int b = Dir.First(full.LocalPath()); b; b = Dir.Next())
		{
			if (Dir.IsDir())
				continue;

			if (auto f = new VcFile(d, Parent, LString(), true))
			{
				f->SetUri(full.ToString());
				f->SetText(Dir.GetName(), COL_FILENAME);
				Files->Insert(f);
			}
		}
		Files->ResizeColumnsToContent();
		if (Folder)
			Parent->FolderStatus(full.ToString(), this);
	}
	else
	{
		// FIXME: add ssh support:
		Parent->ReadDir(this, sFull);
	}
}

VcLeaf *VcLeaf::FindLeaf(LString Path, bool OpenTree, int depth)
{
	if (depth > 32)
	{
		LAssert(!"hit recursion limit.");
		return nullptr;
	}

	auto full = Full();
	if (Path.Equals(full))
		return this;
	
	/*
	if (OpenTree)
		DoExpand();
	*/

	for (auto n = GetChild(); n; n = n->GetNext())
	{
		if (auto l = dynamic_cast<VcLeaf*>(n))
		{
			if (auto r = l->FindLeaf(Path, OpenTree, depth + 1))
				return r;
		}
	}
	
	return nullptr;
}

void VcLeaf::DoExpand()
{
	if (Tmp)
	{
		Tmp->Remove();
		DeleteObj(Tmp);
		Parent->ReadDir(this, Full());
	}
}

void VcLeaf::OnExpand(bool b)
{
	if (b)
		DoExpand();
}

const char *VcLeaf::GetText(int Col)
{
	if (Col == 0)
		return Leaf;

	return NULL;
}

int VcLeaf::GetImage(int Flags)
{
	return Folder ? IcoFolder : IcoFile;
}

int VcLeaf::Compare(LTreeItem *item, ssize_t column)
{
	// Sort folders to the top...
	if (auto b = dynamic_cast<VcLeaf*>(item))
	{
		if (Folder ^ b->Folder)
			return (int)b->Folder - (int)Folder;
	
		// Then alphabetical
		return Stricmp(Leaf.Get(), b->Leaf.Get());
	}
	else LAssert(0);

	return 0;
}

bool VcLeaf::Select()
{
	return LTreeItem::Select();
}

void VcLeaf::Select(bool b)
{
	LTreeItem::Select(b);
	if (b)
	{
		d->Commits->RemoveAll();
		OnBrowse();
		ShowLog();
	}
}

void VcLeaf::ShowLog()
{
	if (!Log.Length())
		return;

	d->Commits->RemoveAll();

	Parent->DefaultFields();
	Parent->UpdateColumns();

	for (auto i: Log)
		// We make a copy of the commit here so that the LList owns the copied object,
		// and this object still owns 'i'.
		d->Commits->Insert(new VcCommit(*i), -1, false);
	d->Commits->UpdateAllItems();
	d->Commits->ResizeColumnsToContent();
	Parent->ApplyGraphColumnWidth();
}

void VcLeaf::OnMouseClick(LMouse &m)
{
	if (m.IsContextMenu())
	{
		LSubMenu s;
		s.AppendItem(LLoadString(IDS_LOG), IDM_LOG);
		s.AppendItem(LLoadString(IDS_BLAME), IDM_BLAME, !Folder);
		s.AppendSeparator();
		s.AppendItem(LLoadString(IDS_BROWSE_TO), IDM_BROWSE_FOLDER);
		s.AppendItem(LLoadString(IDS_TERMINAL_AT), IDM_TERMINAL);
		
		auto full = Full();
		auto cmd = s.Float(GetTree(), m - _ScrollPos());
		switch (cmd)
		{
			case IDM_LOG:
			{
				Parent->LogFile(full, nullptr);
				break;
			}
			case IDM_BLAME:
			{
				Parent->Blame(full);
				break;
			}
			case IDM_BROWSE_FOLDER:
			{
				LBrowseToFile(full);
				break;
			}
			case IDM_TERMINAL:
			{
				TerminalAt(full);
				break;
			}
		}
	}
}

/////////////////////////////////////////////////////////////////////////////////////////
ProcessCallback::ProcessCallback(LString exe,
								LString args,
								LString localPath,
								LTextLog *log,
								LView *view,
								std::function<void(Result)> callback) :
	Log(log),
	View(view),
	Callback(callback),
	LThread("ProcessCallback.Thread"),
	LSubProcess(exe, args)
{
	SetInitFolder(localPath);

	if (Log)
		Log->Print("%s %s\n", exe.Get(), args.Get());

	Run();
}

int ProcessCallback::Main()
{
	if (!Start())
	{
		Ret.Out.Printf("Process failed with %i", GetErrorCode());
		Callback(Ret);
	}
	else
	{

		while (IsRunning())
		{
			auto Rd = Read();
			if (Rd.Length())
			{
				Ret.Out += Rd;
				if (Log)
					Log->Write(Rd.Get(), Rd.Length());
			}
		}

		auto Rd = Read();
		if (Rd.Length())
		{
			Ret.Out += Rd;
			if (Log)
				Log->Write(Rd.Get(), Rd.Length());
		}

		Ret.Code = GetExitValue();
	}

	View->PostEvent(M_HANDLE_CALLBACK, (LMessage::Param)this);
	return 0;
}

void ProcessCallback::OnComplete() // Called in the GUI thread...
{
	Callback(Ret);
}
