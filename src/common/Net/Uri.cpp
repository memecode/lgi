#include "lgi/common/Lgi.h"
#include "lgi/common/Net.h"
#include "lgi/common/RegKey.h"
#include "lgi/common/Uri.h"

/////////////////////////////////////////////////////////////////////////////////
static const char *Ws = " \t\r\n";
#define SkipWs(s) while (*s && strchr(Ws, *s)) s++;

LUri::LUri(const char *uri)
{
	if (uri)
		Set(uri);
}

LUri::LUri
(
	const char *proto,
	const char *user,
	const char *pass,
	const char *host,
	int port,
	const char *path,
	const char *anchor
)
{
	sProtocol = proto;
	sUser = user;
	sPass = pass;
	sHost = host;
	Port = port;
	sPath = path;
	sAnchor = anchor;
}

LUri::~LUri()
{
	Empty();
}

LUri &LUri::operator +=(const char *s)
{
	// Add segment to path
	if (!s)
		return *this;

	if (*s == '/')
		sPath.Empty(); // reset

	ssize_t lastSep;
	for (lastSep=sPath.Length()-1; lastSep>=0; lastSep--)
	{
		auto c = sPath(lastSep);
		if (c == '/' || c == '\\')
			break;
	}
	auto path = lastSep >= 0 ? sPath(0, lastSep) : sPath;
	auto parts = path.SplitDelimit("/\\");
	parts.SetFixedLength(false);

	for (auto p: LString(s).SplitDelimit("/\\"))
	{
		if (p.Equals(".."))
			parts.PopLast();
		else if (p.Equals("."))
			;
		else
			parts.Add(EncodeStr(p, "%"));
	}

	sPath = LString("/").Join(parts);
	return *this;
}

LUri &LUri::operator =(const LUri &u)
{
	Empty();
	sProtocol = u.sProtocol;
	sUser = u.sUser;
	sPass = u.sPass;
	sHost = u.sHost;
	sPath = u.sPath;
	sAnchor = u.sAnchor;
	Port = u.Port;
	return *this;
}

void LUri::Empty()
{
	Port = 0;
	sProtocol.Empty();
	sUser.Empty();
	sPass.Empty();
	sHost.Empty();
	sPath.Empty();
	sAnchor.Empty();
}

LUri::operator bool()
{
	return IsFile() ? !sPath.IsEmpty() : !sHost.IsEmpty();
}

LUri LUri::Sanitize() const
{
	LUri u = *this;
	if (u.sPass)
		u.sPass = "******";
	return u;
}

LString LUri::LocalPath()
{
	if (!IsFile())
		return LString();

	LString p;

	#ifdef WINDOWS
	if (sPath.Length() > 0 &&
		sPath(0) == '/')
		p = DecodeStr(sPath(1, -1));
	else
	#endif
		p = DecodeStr(sPath);

	p = p.Replace("/", DIR_STR);

	// Protect against path traversal - reject paths containing '..'
	if (p.Find(".." DIR_STR) >= 0 || p.Find(DIR_STR "..") >= 0 || p.Equals(".."))
		return LString();

	return p;
}

LString LUri::ToString()
{
	LStringPipe p;
	if (sProtocol)
		p.Print("%s://", sProtocol.Get());

	if (sUser || sPass)
	{
		auto UserEnc = EncodeStr(sUser, "@:");
		auto PassEnc = EncodeStr(sPass, "@:");
		p.Print("%s:%s@", UserEnc?UserEnc.Get():"", PassEnc?PassEnc.Get():"");
	}
	if (sHost)
		p.Write(sHost);
	if (Port)
		p.Print(":%i", Port);
	if (sPath)
	{
		auto e = EncodeStr(sPath, "#");
		char *s = e ? e : sPath;
		p.Print("%s%s", *s == '/' ? "" : "/", s);
	}
	if (sAnchor)
	{
		auto fragment = EncodeStr(sAnchor, "#");
		p.Print("#%s", fragment.Get());
	}
		
	return p.NewLStr();
}

bool LUri::Set(const char *uri)
{
	if (!uri)
		return false;

	Empty();

	const char *s = uri;
	SkipWs(s);

	LString withoutFragment;
	if (auto hash = strchr(s, '#'))
	{
		sAnchor = DecodeStr(hash + 1);
		if (hash == s)
			return true;
		withoutFragment.Set(s, hash - s);
		s = withoutFragment;
	}

	// Scan ahead and check for protocol...
	const char *hasProto = NULL;
	// const char *hasAuth = NULL;
	const char *hasAt = NULL;
	const char *hasPath = NULL;
	const char *hasColon = NULL;

	for (auto c = s; *c; c++)
	{
		if (*c == ':')
		{
			if (!hasProto &&
				!hasAt &&
				c[1] == '/' &&
				c[2] == '/')
			{
				hasProto = c;
				c += 2;
			}
			else
			{
				if (c - s == 1 &&
					IsAlpha(s[0]) &&
					strchr("/\\", c[1]))
				{
					// This looks like a windows path?
					hasPath = s;
					break;
				}
				else
				{
					hasColon = c; // port number or user/pass separator?
				}
			}
		}
		else if (c[0] == '@' && !hasAt)
		{
			hasAt = c; // keep the first '@'
		}
		else if ((c[0] == '/' || c[0] == '\\') && !hasPath)
		{
			hasPath = c;
			break; // anything after this is path...
		}
	}

	if (hasProto)
	{
		sProtocol.Set(s, hasProto - s);
		s = hasProto + 3;
	}
	
	if (hasAt)
	{
		if (hasAt >= s)
		{
			LString p(s, hasAt - s);
			char *colon = strchr(p, ':');
			if (colon)
			{
				*colon++ = 0;
				sUser = DecodeStr(p);
				sPass = DecodeStr(colon);
			}
			else
			{
				sUser = DecodeStr(p);
			}

			s = hasAt + 1;
		}
		else
		{
			LAssert(!"hasAt should be > s");
			return false;
		}
	}

	bool hasHost = hasProto || hasAt || hasColon || !hasPath;
	if (hasHost)
	{
		auto p = LString(s, hasPath ? hasPath - s : -1).SplitDelimit(":", 1);
		if (p.Length() == 2)
		{
			sHost = p[0];
			Port = (int)p[1].Int();
		}
		else if (p.Length() == 1)
		{
			sHost = p[0];
		}
	}
	else
	{
		hasPath = s;
	}

	if (hasPath)
	{
		sPath = LUri::DecodeStr(hasPath).Replace("\\", "/");
		
		// Remove '.' and '..' components without changing absolute paths to relative paths.
		if (sPath.Find("..") >= 0 || sPath.Find("./") >= 0 || sPath.Find("/.") >= 0)
		{
			bool IsAbsolute = sPath(0) == '/';
			LArray<LString> parts = sPath.SplitDelimit("/");
			LArray<LString> normalized;
			for (auto &part: parts)
			{
				if (part.Equals(".."))
				{
					if (normalized.Length() > 0)
						normalized.PopLast();
				}
				else if (!part.IsEmpty() && !part.Equals("."))
				{
					normalized.Add(part);
				}
			}
			sPath = LString("/").Join(normalized);
			if (IsAbsolute)
				sPath = LString("/") + sPath;
		}
		
		if (IsFile() &&
			LDirExists(LocalPath()))
		{
			// Folders should have a trailing slash
			if (sPath(-1) != '/')
				sPath += "/";
		}
	}

	return sHost || sPath;
}

LString LUri::EncodeStr(const char *s, const char *ExtraCharsToEncode)
{
	LStringPipe p(256);
	if (s)
	{
		while (*s)
		{
			// Percent-encode UTF-8 bytes and control chars so non-ASCII paths are valid URIs.
			auto c = (uchar)*s;
			if (c < 0x20 || c >= 0x7F || c == '%' || c == ' ' || (ExtraCharsToEncode && strchr(ExtraCharsToEncode, *s)))
			{
				char h[4];
				sprintf_s(h, sizeof(h), "%%%2.2X", (uint32_t)c);
				s++;
				p.Write(h, 3);
			}
			else
			{
				p.Write(s++, 1);
			}
		}
	}
	
	return p.NewLStr();
}

LUri::StrMap LUri::Params()
{
	StrMap m;

	if (sPath)
	{
		const char *q = strchr(sPath, '?');
		if (q++)
		{
			auto Parts = LString(q).SplitDelimit("&");
			for (auto p : Parts)
			{
				auto Var = p.Split("=", 1);
				if (Var.Length() == 2)
					m.Add(Var[0], Var[1]);
			}
		}
	}

	return m;
}

LString LUri::DecodeStr(const char *s)
{
	LStringPipe p(256);
	if (s)
	{
		while (*s)
		{
			if (s[0] == '%' && s[1] && s[2])
			{
				char h[3] = { s[1], s[2], 0 };
				char c = htoi(h);
				p.Write(&c, 1);
				s += 3;
			}
			else
			{
				p.Write(s++, 1);
			}
		}
	}

	return p.NewLStr();
}

struct UriUnitCase
{
	const char *str;
	LUri uri;
};

bool LUri::UnitTests()
{
	UriUnitCase Parse[] = {
		{"http://user:pass@host:1234/somePath/seg/file.png", LUri("http", "user", "pass", "host", 1234, "somePath/seg/file.png")},
		{"user:pass@host:1234/somePath/seg/file.png",        LUri(NULL, "user", "pass", "host", 1234, "somePath/seg/file.png")  },
		{"user@host:1234/somePath/seg/file.png",             LUri(NULL, "user", NULL, "host", 1234, "somePath/seg/file.png")    },
		{"user@host/somePath/seg/file.png",                  LUri(NULL, "user", NULL, "host", 0, "somePath/seg/file.png")       },
		{"user@host",                                        LUri(NULL, "user", NULL, "host", 0, NULL)                          },
		{"ssh://:pass@host",                                 LUri("ssh", NULL, "pass", "host", 0, NULL)                         },
		{"host",                                             LUri(NULL, NULL, NULL, "host", 0, NULL)                            },
		{"host:1234",                                        LUri(NULL, NULL, NULL, "host", 1234, NULL)                         },
		{"somePath/seg/file.png",                            LUri(NULL, NULL, NULL, NULL, 0, "somePath/seg/file.png")           },
		{"mailto:user@host.com",                             LUri("mailto", "user", NULL, "host.com", 0, NULL)                  },
		{"C:\\windows\\",		                             LUri(NULL, NULL, NULL, NULL, 0, "C:\\windows\\")                   },
		{"/mnt/unix/path",		                             LUri(NULL, NULL, NULL, NULL, 0, "/mnt/unix/path")                  },
	};

	for (auto &test: Parse)
	{
		LUri u(test.str);
		if (u != test.uri)
		{
			LAssert(!"test failed");
			return false;
		}
	}

	return true;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////
#if defined LGI_CARBON
int CFNumberRefToInt(CFNumberRef r, int Default = 0)
{
	int i = Default;
	if (r && 
		CFGetTypeID(r) == CFNumberGetTypeID())
	{
		CFNumberGetValue(r, kCFNumberIntType, &r);
	}
	return i;
}
#endif

LProxyUri::LProxyUri()
{
	#if defined(WIN32)

		LRegKey k(false, "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings");
		if (k.IsOk())
		{
		    uint32_t Enabled = 0;
		    if (k.GetInt("ProxyEnable", Enabled) && Enabled)
		    {
			    char *p = k.GetStr("ProxyServer");
			    if (p)
			    {
				    Set(p);
			    }
			}
		}

	#elif defined LINUX
	
		char *HttpProxy = getenv("http_proxy");
		if (HttpProxy)
		{
			Set(HttpProxy);
		}
	
	#elif defined MAC
	
		//	CFDictionaryRef Proxies = SCDynamicStoreCopyProxies(0);
		//	if (!Proxies)
		//		LgiTrace("%s:%i - SCDynamicStoreCopyProxies failed.\n", _FL);
		//	else
		//	{
		//		int enable = CFNumberRefToInt((CFNumberRef) CFDictionaryGetValue(Proxies, kSCPropNetProxiesHTTPEnable));
		//		if (enable)
		//		{
		//			#ifdef LGI_COCOA
		//			LAssert(!"Fixme");
		//			#else
		//			Host = CFStringToUtf8((CFStringRef) CFDictionaryGetValue(Proxies, kSCPropNetProxiesHTTPProxy));
		//			#endif
		//			Port = CFNumberRefToInt((CFNumberRef) CFDictionaryGetValue(Proxies, kSCPropNetProxiesHTTPPort));
		//		}
		//		
		//		CFRelease(Proxies);
		//	}

	#elif defined(HAIKU)

		// There doesn't seem to be a system wide proxy setting, so for the time being
		// lets just put a setting in the Lgi config and use that:
		if (!LAppInst)
		{
			LgiTrace("%s:%i - No LApp instance yet?\n", _FL);
		}
		else
		{
			auto p = LAppInst->GetConfig(LApp::CfgNetworkHttpProxy);
			if (p)
			{
				Set(p);
			}
			else
			{
				static bool First = true;
				if (First)
				{
					First = false;
					LgiTrace("%s:%i No HTTP Proxy configured in '%s'.\n", _FL, LAppInst->GetConfigPath().Get());
				}
			}
		}

	#else

		#warning "Impl getting OS proxy here."

	#endif
}
