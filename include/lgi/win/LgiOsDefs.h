//
//      FILE:           LgiOsDefs.h (Win32)
//      AUTHOR:         Matthew Allen
//      DATE:           24/9/99
//      DESCRIPTION:    Lgi Win32 OS defines
//
//      Copyright (C) 1999, Matthew Allen
//              fret@memecode.com
//

#pragma once

#pragma warning(disable : 4251 4275)

#define WIN32GTK					0
#define WINNATIVE					1
#define LGI_VIEW_HANDLE				1
#define LGI_VIEW_HASH				0
#ifndef WINDOWS
	#error "Define WINDOWS in your project"
#endif
#ifdef _WIN64
	#define LGI_64BIT				1
	#ifndef WIN64
		#define WIN64				1
	#endif
#else
	#define LGI_32BIT				1
	#ifndef WIN32
		#define WIN32				1
	#endif
#endif

#include <string.h>
#include <stdio.h>
#include "lgi/common/LgiInc.h"
#include "lgi/common/LgiDefs.h"

#define _MSC_VER_VS2022	1930 // MSVC++ 17.0
#define _MSC_VER_VS2019	1920 // MSVC++ 16.0
#define _MSC_VER_VS2017	1910 // MSVC++ 15.0
#define _MSC_VER_VS2015	1900 // MSVC++ 14.0
#define _MSC_VER_VS2013	1800 // MSVC++ 12.0
#define _MSC_VER_VS2012	1700 // MSVC++ 11.0
#define _MSC_VER_VS2010	1600 // MSVC++ 10.0
#define _MSC_VER_VS2008	1500 // MSVC++ 9.0
#define _MSC_VER_VS2005	1400 // MSVC++ 8.0
#define _MSC_VER_VS2003	1310 // MSVC++ 7.1
#define _MSC_VER_VC7	1300 // MSVC++ 7.0
#define _MSC_VER_VC6	1200 // MSVC++ 6.0
#define _MSC_VER_VC5	1100 // MSVC++ 5.0

#if _MSC_VER >= _MSC_VER_VS2019
#define _MSC_VER_STR	"16"
#define _MSC_YEAR_STR	"19"
#elif _MSC_VER >= _MSC_VER_VS2017
#define _MSC_VER_STR	"15"
#define _MSC_YEAR_STR	"17"
#elif _MSC_VER >= _MSC_VER_VS2015
#define _MSC_VER_STR	"14"
#define _MSC_YEAR_STR	"15"
#elif _MSC_VER >= _MSC_VER_VS2013
#define _MSC_VER_STR	"12"
#define _MSC_YEAR_STR	"13"
#elif _MSC_VER >= _MSC_VER_VS2012
#define _MSC_VER_STR	"11"
#define _MSC_YEAR_STR	"12"
#elif _MSC_VER >= _MSC_VER_VS2010
#define _MSC_VER_STR	"10"
#define _MSC_YEAR_STR	"10"
#else
#define _MSC_VER_STR	"9"
#endif

//////////////////////////////////////////////////////////////////
// Includes
#define WIN32_LEAN_AND_MEAN
#include "winsock2.h"

#include "windows.h"
#include "SHELLAPI.H"
#include "COMMDLG.H"
#include <crtdefs.h>

//////////////////////////////////////////////////////////////////
// Typedefs
typedef HWND				OsWindow;
typedef HWND				OsView;
typedef HANDLE				OsThread;
typedef HANDLE				OsProcess;
typedef char16				OsChar;
typedef HBITMAP				OsBitmap;
typedef HDC					OsPainter;
typedef HFONT				OsFont;
#if _MSC_VER <= _MSC_VER_VC6
typedef unsigned long		ULONG_PTR, *PULONG_PTR;
#define sprintf_s			_snprintf
#endif

typedef BOOL (__stdcall *pSHGetSpecialFolderPathA)(HWND hwndOwner, LPSTR lpszPath, int nFolder, BOOL fCreate);
typedef BOOL (__stdcall *pSHGetSpecialFolderPathW)(HWND hwndOwner, LPWSTR lpszPath, int nFolder, BOOL fCreate);
typedef int (__stdcall *pSHFileOperationA)(LPSHFILEOPSTRUCTA lpFileOp);
typedef int (__stdcall *pSHFileOperationW)(LPSHFILEOPSTRUCTW lpFileOp);
typedef int (__stdcall *p_vscprintf)(const char *format, va_list argptr);

#include "lgi/common/Message.h"

class LgiClass OsAppArguments
{
	struct AppArgPriv *d;
	void Empty();

public:
	HINSTANCE hInstance = nullptr;
	DWORD Pid = 0;
	int nCmdShow = SW_RESTORE;
	int Args = 0;
	const char **Arg = nullptr;

	OsAppArguments();
	OsAppArguments(const char16 *lpCmdLine);
	OsAppArguments(int args, const char **arg);

	OsAppArguments &operator =(const OsAppArguments &p);

	bool Get(const char *option, const char **value = NULL);
	void Set(char *Utf);
	void Set(int Args, const char **Arg);
	const char16 *GetFull();
};

//////////////////////////////////////////////////////////////////
// Defines
#define IsWin9x							(LApp::Win9x)
#define DefaultOsView(t)				NULL

#define GWL_LGI_MAGIC					8
#define GWL_EXTRA_BYTES					12

// Key redefs
#define L_ALL_KEYS() \
	_(LK_TAB, VK_TAB) \
	_(LK_RETURN, VK_RETURN) \
	_(LK_SPACE, VK_SPACE) \
	_(LK_DELETE, VK_DELETE) \
	_(LK_ESCAPE, VK_ESCAPE) \
	_(LK_PAGEUP, VK_PRIOR) \
	_(LK_PAGEDOWN, VK_NEXT) \
	_(LK_BACKSPACE, VK_BACK) \
	\
	_(LK_F1, VK_F1) \
	_(LK_F2, VK_F2) \
	_(LK_F3, VK_F3) \
	_(LK_F4, VK_F4) \
	_(LK_F5, VK_F5) \
	_(LK_F6, VK_F6) \
	_(LK_F7, VK_F7) \
	_(LK_F8, VK_F8) \
	_(LK_F9, VK_F9) \
	_(LK_F10, VK_F10) \
	_(LK_F11, VK_F11) \
	_(LK_F12, VK_F12) \
	\
	_(LK_LEFT, VK_LEFT) \
	_(LK_RIGHT, VK_RIGHT) \
	_(LK_UP, VK_UP) \
	_(LK_DOWN, VK_DOWN) \
	\
	_(LK_HOME, VK_HOME) \
	_(LK_END, VK_END) \
	_(LK_INSERT, VK_INSERT) \
	_(LK_SHIFT, VK_SHIFT) \
	_(LK_ALT, VK_MENU) \
	_(LK_CTRL, VK_CONTROL) \
	_(LK_DECIMAL, VK_DECIMAL) \
	_(LK_HELP, VK_HELP) \
	_(LK_PRINT, VK_PRINT) \
	_(LK_SELECT, VK_SELECT) \
	\
	_(LK_0, 0x30) \
	_(LK_1, 0x31) \
	_(LK_2, 0x32) \
	_(LK_3, 0x33) \
	_(LK_4, 0x34) \
	_(LK_5, 0x35) \
	_(LK_6, 0x36) \
	_(LK_7, 0x37) \
	_(LK_8, 0x38) \
	_(LK_9, 0x39) \
	\
	_(LK_a, 0x41) \
	_(LK_b, 0x42) \
	_(LK_c, 0x43) \
	_(LK_d, 0x44) \
	_(LK_e, 0x45) \
	_(LK_f, 0x46) \
	_(LK_g, 0x47) \
	_(LK_h, 0x48) \
	_(LK_i, 0x49) \
	_(LK_j, 0x4A) \
	_(LK_k, 0x4B) \
	_(LK_l, 0x4C) \
	_(LK_m, 0x4D) \
	_(LK_n, 0x4E) \
	_(LK_o, 0x4F) \
	_(LK_p, 0x50) \
	_(LK_q, 0x51) \
	_(LK_r, 0x52) \
	_(LK_s, 0x53) \
	_(LK_t, 0x54) \
	_(LK_u, 0x55) \
	_(LK_v, 0x56) \
	_(LK_w, 0x57) \
	_(LK_x, 0x58) \
	_(LK_y, 0x59) \
	_(LK_z, 0x5A) \
	\
	_(LK_COMMA, VK_OEM_COMMA)		/* , . */ \
	_(LK_MINUS, VK_OEM_MINUS)		/* - _ */ \
	_(LK_EQUALS, VK_OEM_PLUS)		/* = + */ \
	_(LK_SEMI_COLON, VK_OEM_1)		/* ; : */ \
	_(LK_SLASH, VK_OEM_2)			/* / ? */ \
	_(LK_TILDE, VK_OEM_3)			/* ~ */ \
	_(LK_OPEN_BRACKET, VK_OEM_4)	/* [ { */ \
	_(LK_BACK_SLASH, VK_OEM_5)		/* \ | */ \
	_(LK_CLOSE_BRACKET, VK_OEM_6)	/* ] } */ \
	_(LK_SINGLE_QUOTE, VK_OEM_7)	/* ' " */

typedef enum {
	#define _(name, val) name = val,
	L_ALL_KEYS()
	#undef _
	LK_LAST
}	LgiKey;

// Sleep the current thread
LgiFunc void LSleep(DWORD i);

// Process
typedef DWORD							OsProcessId;
LgiExtern HINSTANCE						_lgi_app_instance;
#define LProcessInst()					_lgi_app_instance
extern p_vscprintf						lgi_vscprintf;
#define LGetCurrentProcess()			GetCurrentProcessId()

// Threads
typedef DWORD							OsThreadId;
typedef CRITICAL_SECTION				OsSemaphore;
#define LCurrentThreadHnd()				GetCurrentThread()
#define LCurrentThreadId()				GetCurrentThreadId()

// Socket/Network
#define ValidSocket(s)					((s) != INVALID_SOCKET)
typedef SOCKET							OsSocket;

#define LGI_GViewMagic					0x14412662
#define LGI_FileDropFormat				"CF_HDROP"
#define LGI_StreamDropFormat			CFSTR_FILEDESCRIPTORW
#define LGI_WideCharset					"ucs-2"
#define LPrintfInt64					"%I64i"
#define LPrintfUInt64					"%I64u"
#define LPrintfHex64					"%I64x"
#define LPrintfThreadId					"%u"
#define LPrintfSock						"%Iu"

#if LGI_64BIT
	#define LPrintfSizeT				"%I64u"
	#define LPrintfSSizeT				"%I64d"
#else
	#define LPrintfSizeT				"%u"
	#define LPrintfSSizeT				"%d"
#endif
#define LGI_IllegalFileNameChars		"\t\r\n/\\:*?\"<>|"

#define MK_LEFT							MK_LBUTTON
#define MK_RIGHT						MK_RBUTTON
#define MK_MIDDLE						MK_MBUTTON
#define MK_CTRL							MK_CONTROL
	
// Stupid mouse wheel defines don't work. hmmm
#define WM_MOUSEWHEEL					0x020A
#define WHEEL_DELTA						120
#ifndef SPI_GETWHEELSCROLLLINES
#define SPI_GETWHEELSCROLLLINES			104
#endif

// Window flags
#define GWF_VISIBLE						WS_VISIBLE
#define GWF_DISABLED					WS_DISABLED
#define GWF_BORDER						WS_BORDER
#define GWF_TABSTOP						WS_TABSTOP
#define GWF_FOCUS						0x00000001
#define GWF_OVER						0x00000002
#define GWF_DROP_TARGET					0x00000004
#define GWF_SUNKEN						0x00000008
#define GWF_FLAT						0x00000010
#define GWF_RAISED						0x00000020
#define GWF_DIALOG						0x00000040
#define GWF_DESTRUCTOR					0x00000080
#define GWF_QUIT_WND					0x00000100
#define GWF_SYS_BORDER					0x00000200 // ask the system to draw the border

// Widgets
#define DialogToPixelX(i)				(((i)*Bx)/4)
#define DialogToPixelY(i)				(((i)*By)/8)
#define PixelToDialogX(i)				(((i)*4)/Bx)
#define PixelToDialogY(i)				(((i)*8)/By)

#define DIALOG_X						1.56
#define DIALOG_Y						1.85
#define CTRL_X							1.50
#define CTRL_Y							1.64

// Directories
#define DIR_CHAR						'\\'
#define DIR_STR							"\\"
#define EOL_SEQUENCE					"\r\n"

#define LGI_PATH_SEPARATOR				";"
#define LGI_ALL_FILES					"*.*"
#define LGI_LIBRARY_EXT					"dll"
#define LGI_EXECUTABLE_EXT				".exe"

/////////////////////////////////////////////////////////////////////////////////////
// Typedefs
typedef HWND OsView;

/////////////////////////////////////////////////////////////////////////////////////
// Externs
LgiFunc class LViewI *LWindowFromHandle(OsView hWnd);
LgiFunc int GetMouseWheelLines();
LgiFunc int WinPointToHeight(int Pt, HDC hDC = NULL);
LgiFunc int WinHeightToPoint(int Ht, HDC hDC = NULL);
LgiExtern class LString WinGetSpecialFolderPath(int Id);

/// Convert a string d'n'd format to an OS dependant integer.
LgiFunc int FormatToInt(LString s);
/// Convert a Os dependant integer d'n'd format to a string.
LgiFunc char *FormatToStr(int f);
extern bool LgiToWindowsCursor(OsView Hnd, LCursor Cursor);

#ifdef _MSC_VER
#define vsnwprintf					_vsnwprintf
#define stricmp						_stricmp
#define strlwr						_strlwr
#define strnicmp					_strnicmp
#endif
#define atoi64						_atoi64

#ifdef __GNUC__
// #define stricmp					strcasecmp
// #define strnicmp					strncasecmp
#define vsnprintf_s vsnprintf
#define swprintf_s snwprintf
#define vsprintf_s vsnprintf
#if !defined(_TRUNCATE)
#define _TRUNCATE ((size_t)-1)
#endif
#endif

