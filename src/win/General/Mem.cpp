/*hdr
**      FILE:           Memory.cpp
**      AUTHOR:         Matthew Allen
**      DATE:           10/4/98
**      DESCRIPTION:    Memory subsystem
**
**      Copyright (C) 1998, Matthew Allen
**              fret@memecode.com
*/

#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <stdlib.h>

#include "lgi/common/Mem.h"
#include "lgi/common/LgiUiBase.h"
#include <malloc.h>

#ifdef LGI_MEM_DEBUG

#include "lgi/common/LgiDefs.h"
#include "ImageHlp.h"
#include <direct.h>
#include "LSymLookup.h"

#undef malloc
#undef realloc
#undef free

#define MEM_TRACKING				1
#define MEM_STACK_SIZE				8
#define MEM_FILL					0xcccccccc

#ifndef _WIN64
#define mem_assert(c)				if (!(c)) _asm int 3
#else
#define mem_assert					LAssert
#endif

struct stack_addr
{
	UNativeInt Ip;
};

struct block
{
	block *Next, *Prev;
	uint32 Size;
	stack_addr Stack[MEM_STACK_SIZE];
	uint32 PreBytes;
};

static bool DoLeakCheck = true;
static bool MemInit = false;
static uint BlockCount = 0;
static block *First = 0;
static block *Last = 0;
static CRITICAL_SECTION Lock;

void LSetLeakDetect(bool On)
{
	DoLeakCheck = On;
}

#pragma warning(disable:4074) // warning C4074: initializers put in compiler reserved initialization area
#pragma init_seg(compiler)
struct LLeakCheck
{
	LLeakCheck()
	{
		InitializeCriticalSection(&Lock);
		MemInit = true;
	}

	~LLeakCheck()
	{
		char DefName[] = "leaks.mem";
		if (First && DoLeakCheck)
		{
			LDumpMemoryStats(DefName);
		}
		else
		{
			unlink(DefName);
		}

		DeleteCriticalSection(&Lock);
		MemInit = false;
	}

} _LeakCheck;

typedef struct _CALL_FRAME
{
   struct _CALL_FRAME* Next;
   void*               ReturnAddress;
} CALL_FRAME, * PCALL_FRAME;

LONG
StackwalkExceptionHandler(PEXCEPTION_POINTERS ExceptionPointers)
{
   if (ExceptionPointers->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
      return EXCEPTION_EXECUTE_HANDLER;

   return EXCEPTION_CONTINUE_SEARCH;
}

void *lgi_malloc(size_t size)
{
	#if MEM_TRACKING
	LAssert(MemInit);

	if (size > 0)
	{
		void *Ret = 0;
		EnterCriticalSection(&Lock);

		int total = sizeof(block) + sizeof(int32) + size;
		block *b = (block*) malloc(total);
		if (b)
		{
			// Init the structure
			b->Size = size;
			b->PreBytes = MEM_FILL;
			memset(b->Stack, 0, sizeof(b->Stack));

			// Save the stack trace

			void *_ebp = 0;
			#ifndef _WIN64
				_asm {
					mov eax, ebp
					mov _ebp, eax
				}

				#if 1
				PCALL_FRAME frame = (PCALL_FRAME)_ebp;
				__try
				{
					for (int i=0; i<=MEM_STACK_SIZE; i++)
					{
						if (!frame || (NativeInt)frame < 0x1000 || (*((unsigned*)frame) & 0x3))
							break;

						if (i)
							b->Stack[i-1].Ip = (UNativeInt) *((uint8_t**)frame + 1);
						frame = frame->Next;
					}
				}
				__except(StackwalkExceptionHandler(GetExceptionInformation()))
				{
				}
				#else
				for (int i=-1; i<MEM_STACK_SIZE; i++)
				{
					if ((RegEbp & 3) != 0 ||
						IsBadReadPtr( (void*)RegEbp, 8 ))
						break;

					if (i >= 0)
						b->Stack[i].Ip = (uint) *((uint8_t**)RegEbp + 1);
					RegEbp = *(uint*)RegEbp;
				}
				#endif
			#else
			USHORT r = CaptureStackBackTrace(2, MEM_STACK_SIZE, (PVOID*)b->Stack, NULL);
			#endif

			// Add to linked list
			if (Last)
			{
				Last->Next = b;
				b->Prev = Last;
				Last = b;
			}
			else
			{
				First = Last = b;
				b->Prev = 0;
			}
			b->Next = 0;
			BlockCount++;

			// Return the data area
			Ret = (b + 1);
		}

		LeaveCriticalSection(&Lock);
		return Ret;
	}
	#else
	if (size > 0)
		return malloc(size);
	#endif

	return 0;
}

void *lgi_realloc(void *ptr, size_t size)
{
	#if MEM_TRACKING

	if (ptr)
	{
		void *ret = 0;
		EnterCriticalSection(&Lock);

		block *b = ((block*)ptr) - 1;
		if (b)
		{
			block *prev = b->Prev;
			block *next = b->Next;

			int total = sizeof(block) + sizeof(int32) + size;
			block *n = (block*)realloc(b, total);
			if (n)
			{
				n->Size = size;

				if (prev)
					prev->Next = n;
				else
					First = n;
				LAssert(n->Prev == prev);

				if (next)
					next->Prev = n;
				else
					Last = n;
				LAssert(n->Next == next);

				ret = n + 1;
			}
		}

		LeaveCriticalSection(&Lock);
		return ret;
	}

	#endif

	return 0;
}

void lgi_free(void *ptr)
{
	#if MEM_TRACKING
	if (ptr)
	{
		EnterCriticalSection(&Lock);

		block *b = ((block*)ptr) - 1;
		if (b)
		{
			// Check struct
			if (b->PreBytes != MEM_FILL)
			{
				mem_assert(!"Pre-fill bytes wrong");
			}

			// Remove from list
			if (b == First)
			{
				mem_assert(b->Prev == 0);
				if (b->Next)
				{
					b->Next->Prev = 0;
				}
				First = b->Next;
			}
			else if (b == Last)
			{
				mem_assert(b->Next == 0);
				if (b->Prev)
				{
					b->Prev->Next = 0;
				}
				Last = b->Prev;
			}
			else
			{
				mem_assert(b->Next != 0);
				if (b->Next)
				{
					b->Next->Prev = b->Prev;
				}
				mem_assert(b->Prev != 0);
				if (b->Prev)
				{
					b->Prev->Next = b->Next;
				}
			}
			BlockCount--;

			// Free the memory
			free(b);
		}

		LeaveCriticalSection(&Lock);
	}
	#else
	if (ptr)
		free(ptr);
	#endif
}

typedef BOOL (__stdcall *SYMINITIALIZEPROC)( HANDLE, LPSTR, BOOL );
typedef BOOL (__stdcall *SYMCLEANUPPROC)( HANDLE );

typedef BOOL (__stdcall * STACKWALKPROC)
            ( DWORD, HANDLE, HANDLE, LPSTACKFRAME, LPVOID,
             PREAD_PROCESS_MEMORY_ROUTINE,PFUNCTION_TABLE_ACCESS_ROUTINE,
             PGET_MODULE_BASE_ROUTINE, PTRANSLATE_ADDRESS_ROUTINE );

typedef LPVOID (__stdcall *SYMFUNCTIONTABLEACCESSPROC)( HANDLE, DWORD );

typedef DWORD (__stdcall *SYMGETMODULEBASEPROC)( HANDLE, DWORD );

typedef BOOL (__stdcall *SYMGETSYMFROMADDRPROC)
                             ( HANDLE, DWORD, PDWORD, PIMAGEHLP_SYMBOL );

typedef BOOL (__stdcall *proc_SymGetLineFromAddr)(	HANDLE hProcess,
													DWORD dwAddr,
													PDWORD pdwDisplacement,
													PIMAGEHLP_LINE Line);

typedef DWORD (__stdcall *proc_SymGetOptions)(VOID);
typedef DWORD (__stdcall *proc_SymSetOptions)(DWORD SymOptions);

bool LDumpMemoryStats(char *filename)
{
	bool Status = true;

	HMODULE DbgHelp = LoadLibraryA("dbghelp.dll");
	if (DbgHelp)
	{
		HANDLE hProcess = GetCurrentProcess();

		SYMINITIALIZEPROC			SymInitialize;
		SYMCLEANUPPROC				SymCleanup;
		STACKWALKPROC				StackWalk;
		SYMFUNCTIONTABLEACCESSPROC	SymFunctionTableAccess;
		SYMGETMODULEBASEPROC		SymGetModuleBase;
		#ifdef _WIN64
		pSymFromAddr				SymFromAddr;
		pSymGetLineFromAddr64		SymGetLineFromAddr64;
		#else
		SYMGETSYMFROMADDRPROC		SymGetSymFromAddr;
		proc_SymGetLineFromAddr		SymGetLineFromAddr;
		#endif
		proc_SymGetOptions			SymGetOptions;
		proc_SymSetOptions			SymSetOptions;

		SymInitialize = (SYMINITIALIZEPROC) GetProcAddress(DbgHelp, "SymInitialize");
		SymCleanup = (SYMCLEANUPPROC) GetProcAddress(DbgHelp, "SymCleanup");
		StackWalk = (STACKWALKPROC) GetProcAddress(DbgHelp, "StackWalk");
		SymFunctionTableAccess = (SYMFUNCTIONTABLEACCESSPROC) GetProcAddress(DbgHelp, "SymFunctionTableAccess");
		SymGetModuleBase = (SYMGETMODULEBASEPROC) GetProcAddress(DbgHelp, "SymGetModuleBase");
		#ifdef _WIN64
		SymFromAddr = (pSymFromAddr) GetProcAddress(DbgHelp, "SymFromAddr");
		SymGetLineFromAddr64 = (pSymGetLineFromAddr64) GetProcAddress(DbgHelp, "SymGetLineFromAddr64");
		#else
		SymGetSymFromAddr = (SYMGETSYMFROMADDRPROC) GetProcAddress(DbgHelp, "SymGetSymFromAddr");
		SymGetLineFromAddr = (proc_SymGetLineFromAddr) GetProcAddress(DbgHelp, "SymGetLineFromAddr");
		#endif
		SymGetOptions = (proc_SymGetOptions) GetProcAddress(DbgHelp, "SymGetOptions");
		SymSetOptions = (proc_SymSetOptions) GetProcAddress(DbgHelp, "SymSetOptions");

		DWORD dwOpts = SymGetOptions();
		DWORD Set = SymSetOptions(dwOpts | SYMOPT_LOAD_LINES | SYMOPT_OMAP_FIND_NEAREST);

		char s[512] = "";
		GetModuleFileNameA(NULL, s, sizeof(s));
		char *end = strrchr(s, '\\');
		if (end)
		{
			*end = 0;
		}

		char *path = getenv("path");
		int pathlen = strlen(path);
		
		char *all = (char*)malloc(pathlen + strlen(s) + 256);
		if (all)
		{
			strcpy(all, path);
			if (all[strlen(all)-1] != ';')
				strcat(all, ";");
			strcat(all, s);

			if (SymInitialize(hProcess, all, true))
			{
			    char FullPath[MAX_PATH_LEN];
			    _getcwd(FullPath, sizeof(FullPath));
			    strcat(FullPath, "\\");
			    strcat(FullPath, filename ? filename : "stats.mem");
			    
				FILE *f = fopen(FullPath, "w");
				if (f)
				{
					block *b;

					uint TotalBytes = 0;
					for (b = First; b; b = b->Next)
					{
						TotalBytes += b->Size;
					}

					sprintf_s(s, sizeof(s), "%i bytes (%.1f MB) in %i blocks:\n%s\n",
						TotalBytes, (double)TotalBytes / 1024 / 1024, BlockCount,
						FullPath);
					fwrite(s, 1, strlen(s), f);
					OutputDebugStringA(s);

					int64 Start = GetTickCount();
					int64 Last = Start;
					uint Current = 0;
					for (b = First; b; b = b->Next, Current++)
					{
						int64 Now = GetTickCount();
						if (Now > Last + 1000)
						{
							Last = Now;
							double Sec = (double)(Now-Start)/1000;
							sprintf_s(	s, sizeof(s),
										"Dumping %.1f%%, %i of %i (%i/sec)\n",
										(double)Current * 100 / BlockCount,
										Current,
										BlockCount,
										(int)(Current/Sec));
							OutputDebugStringA(s);
						}

						uint8_t *Data = (uint8_t*)(b + 1);
						int ch = sprintf_s(s, sizeof(s), "Block %p, %i bytes = {", b + 1, b->Size);
						for (int n=0; n<b->Size && n<16; n++)
						{
							if (Data[n] >= ' ' && Data[n] < 127)
							{
								ch += sprintf_s(s+ch, sizeof(s)-ch, "'%c', ", Data[n]);
							}
							else
							{
								ch += sprintf_s(s+ch, sizeof(s)-ch, "0x%02.2x, ", (int)Data[n]);
							}
						}
						if (b->Size > 16)
						{
							ch += sprintf_s(s+ch, sizeof(s)-ch, "...}\n");
						}
						else
						{
							ch += sprintf_s(s+ch, sizeof(s)-ch, "}\n");
						}
						fwrite(s, 1, ch, f);

						for (int i=0; b->Stack[i].Ip && i<MEM_STACK_SIZE; i++)
						{
							MEMORY_BASIC_INFORMATION mbi;
							VirtualQuery((void*)b->Stack[i].Ip, &mbi, sizeof(mbi));
							HINSTANCE Pid = (HINSTANCE)mbi.AllocationBase;

							char module[256] = "";
							if (GetModuleFileNameA(Pid, module, sizeof(module)))
							{
								DWORD Offset = b->Stack[i].Ip - (UNativeInt)Pid;
								#ifdef _WIN64
								BYTE symbolBuffer[ sizeof(SYMBOL_INFO) + 512 ];
								PSYMBOL_INFO pSymbol = (PSYMBOL_INFO)symbolBuffer;
								IMAGEHLP_LINE64 Line;

								ZeroObj(symbolBuffer);
								pSymbol->SizeOfStruct = sizeof(SYMBOL_INFO);
								pSymbol->MaxNameLen = 512;
								#else
								BYTE symbolBuffer[ sizeof(IMAGEHLP_SYMBOL) + 512 ];
								PIMAGEHLP_SYMBOL pSymbol = (PIMAGEHLP_SYMBOL)symbolBuffer;
								IMAGEHLP_LINE Line;

								pSymbol->SizeOfStruct = sizeof(symbolBuffer);
								pSymbol->MaxNameLength = 512;
								#endif

								memset(&Line, 0, sizeof(Line));
								Line.SizeOfStruct = sizeof(Line);

								char *mod = strrchr(module, '\\');
								if (mod) mod++;
								else mod = module;

								#ifdef _WIN64
								DWORD64 symDisplacement = 0;
								if (SymFromAddr(hProcess, b->Stack[i].Ip, &symDisplacement, pSymbol))
								{
									DWORD Displacement = symDisplacement;
									if (SymGetLineFromAddr64(hProcess, b->Stack[i].Ip, &Displacement, &Line))
										sprintf_s(s, sizeof(s), "\t%s %s:%i\n", mod, Line.FileName, Line.LineNumber);
									else
									{
										if (pSymbol->Name[0] == '$')
											break;

										sprintf_s(s, sizeof(s), "\t%s %s+0x" LPrintfHex64 "\n", mod, pSymbol->Name, symDisplacement);
										// dumpBuffer.Printf("%p: %s Offset: 0x%X (%hs)\n", caller, module, symDisplacement, pSymbol->Name);
									}
								}
								else
									sprintf_s(s, sizeof(s), "\t%s 0x" LPrintfHex64 "\n", mod, b->Stack[i].Ip);
								#else
								DWORD symDisplacement = 0;
								if (SymGetSymFromAddr(hProcess, b->Stack[i].Ip, &symDisplacement, pSymbol))
								{
									if (SymGetLineFromAddr(hProcess, b->Stack[i].Ip, &symDisplacement, &Line))
										sprintf_s(s, sizeof(s), "\t%s %s:%i\n", mod, Line.FileName, Line.LineNumber);
									else
									{
										if (pSymbol->Name[0] == '$')
											break;

										sprintf_s(s, sizeof(s), "\t%s %s+0x%x\n", mod, pSymbol->Name, symDisplacement);
										// dumpBuffer.Printf("%p: %s Offset: 0x%X (%hs)\n", caller, module, symDisplacement, pSymbol->Name);
									}
								}
								else
									sprintf_s(s, sizeof(s), "\t%s 0x%x\n", mod, b->Stack[i].Ip);
								#endif

								fwrite(s, 1, strlen(s), f);
							}
						}

						fwrite("\n", 1, 1, f);
					}

					fclose(f);
				}
				else Status = false;

				SymCleanup(hProcess);
			}
			else Status = false;
		}

		FreeLibrary(DbgHelp);
	}
	else Status = false;

	return Status;
}

void *operator new(size_t size)
{
	return lgi_malloc(size);
}

void *operator new[](size_t size)
{
	return lgi_malloc(size);
}

void operator delete(void *p)
{
	lgi_free(p);
}

void operator delete[](void *p)
{
	lgi_free(p);
}

#else

#include <crtdbg.h>

#define nNoMansLandSize 4

typedef struct _CrtMemBlockHeader
{
        struct _CrtMemBlockHeader * pBlockHeaderNext;
        struct _CrtMemBlockHeader * pBlockHeaderPrev;
        char *                      szFileName;
        int                         nLine;
#ifdef _WIN64
        /* These items are reversed on Win64 to eliminate gaps in the struct
         * and ensure that sizeof(struct)%16 == 0, so 16-byte alignment is
         * maintained in the debug heap.
         */
        int                         nBlockUse;
        size_t                      nDataSize;
#else  /* _WIN64 */
        size_t                      nDataSize;
        int                         nBlockUse;
#endif  /* _WIN64 */
        long                        lRequest;
        unsigned char               gap[nNoMansLandSize];
        /* followed by:
         *  unsigned char           data[nDataSize];
         *  unsigned char           anotherGap[nNoMansLandSize];
         */
} _CrtMemBlockHeader;

bool LDumpMemoryStats(char *filename)
{
	#ifdef _DEBUG
	_CrtMemState state = {0};
	_CrtMemCheckpoint(&state);
	_CrtMemDumpStatistics(&state);

	FILE *f;
		#ifdef _MSC_VER
		auto ret = fopen_s(&f,
		#else
		f = fopen(
		#endif
		filename ? filename : "memdump.txt", "w");
	if (!f)
		return false;

	char buf[512];

	int i = 0;
	for (auto blk = state.pBlockHeader; blk; blk = blk->pBlockHeaderNext)
	{
		int ch = sprintf_s(	buf, sizeof(buf),
							"%i,%s:%i,%i," LPrintfSizeT ",%li\n",
							i++,
							blk->szFileName,
							blk->nLine,
							blk->nBlockUse,
							blk->nDataSize,
							blk->lRequest);
		fwrite(buf, 1, ch, f);
		if (i % 10000 == 0)
			LgiTrace("Dumping %i..\n", i);
	}

	fclose(f);
	return true;
	#else
	return false;
	#endif
}

void LSetLeakDetect(bool On)
{
}

#endif // LGI_MEM_DEBUG


/*
#ifdef MEMORY_DEBUG

#if 0

#define _malloc(s)		VirtualAlloc(0, s, MEM_COMMIT, PAGE_READWRITE)
#define _free(p)		VirtualFree(p, 0, MEM_RELEASE);

#else

#include <malloc.h>
#define abs(a)			((a)>0 ? (a) : -(a))
#define _malloc(s)		malloc(s)
#define _free(p)		free(p);

#endif

char *_vmem_file = 0;
int _vmem_line = 0;

#include <crtdbg.h>

#define _VMEM_MAGIC		0x12345678
#define _VMEM_BUFFER	16
#define _VMEM_FILL		0xcdcdcdcd

#ifdef _METRICS
class _vmem_metrics
{
	class _metric
	{
	public:
		char *File;
		int Line;
		int Count;

		_metric()
		{
			File = 0;
			Line = 0;
			Count = 0;
		}
	};

	int Length;
	_metric *m;
	LMutex Lock;

public:
	_vmem_metrics()
	{
		Length = 16 << 10;
		
		int Bytes = sizeof(_metric) * Length;
		m = (_metric*) malloc(Bytes);
		if (m)
		{
			memset(m, 0, Bytes);
		}
	}

	~_vmem_metrics()
	{
		for (int i=0; i<10; i++)
		{
			_metric *Max = m;
			for (int n=0; n<Length && m[n].File; n++)
			{
				if (m[n].Count > Max->Count)
				{
					Max = m + n;
				}
			}

			if (Max->Count)
			{
				char s[256];
				sprintf_s(s, sizeof(s), "Metrics: %s,%i Count: %i\n", Max->File, Max->Line, Max->Count);
				OutputDebugString(s);
				Max->Count = 0;
			}
		}

		free(m);
	}

	void OnAlloc(char *file, int line)
	{
		if (Lock.Lock())
		{
			int i;
			for (i=0; i<Length && m[i].File; i++)
			{
				if (stricmp(m[i].File, file) == 0 &&
				// if (m[i].File == file &&
					m[i].Line == line)
				{
					m[i].Count++;
					return;
				}
			}

			if (i<Length)
			{
				m[i].File = file;
				m[i].Line = line;
				m[i].Count = 1;
			}

			Lock.Unlock();
		}
	}

} VmemMetrics;
#endif

struct _vmem_info
{
	int Magic;
	char *File;
	int Line;
	int Size;
	_vmem_info *Prev, *Next;

	bool CheckFill()
	{
		uint32 *Pre = (uint32*)(this+1);
		uint32 *Post = (uint32*) (((uchar*)Pre) + Size + _VMEM_BUFFER);
		uint32 *e;

		for (e = Pre+(_VMEM_BUFFER/sizeof(uint32)); Pre < e; Pre++)
		{
			if (*Pre != _VMEM_FILL) return false;
		}

		for (e = Post+(_VMEM_BUFFER/sizeof(uint32)); Post < e; Post++)
		{
			if (*Post != _VMEM_FILL) return false;
		}

		return true;
	}

	void Dump()
	{
		char s[256];
		sprintf_s(s, sizeof(s), "Leak: %s,%i (%i bytes, '", File, Line, Size);

		char *Data = ((char*)(this+1)) + _VMEM_BUFFER;
		char *e = s + strlen(s);
		for (int i=0; i<min(Size, 32) && Data[i]; i++)
		{
			if (Data[i] >= ' ')
				*e++ = Data[i];
			else
				*e++ = '.';
		}
		strcpy(e, "')\n");

		OutputDebugString(s);
	}
};

int _used = 0;
int _max_used = 0;
_vmem_info *_First, *_Last;

class _VMemCleanup
{
public:
	_VMemCleanup()
	{
		_CrtSetReportMode(_CRT_WARN, _CRTDBG_MODE_WNDW);
		_CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_WNDW);
		_CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_WNDW);
	}

	~_VMemCleanup()
	{
		LAssert(LCheckHeap());

		char s[256];
		if (_First)
		{
			sprintf_s(s, sizeof(s), "Memory Leaks: %i (Max blocks %i)\n", _used, _max_used);
			OutputDebugString(s);

			int k=0;
			for (_vmem_info *i=_First; i; k++)
			{
				i->Dump();
				void *p = i;
				i = i->Next;
				_free(p);
			}
		}
		else
		{
			sprintf_s(s, sizeof(s), "No Memory Leaks. (Max blocks %i)\n", _max_used);
			OutputDebugString(s);
		}
	}

} VMemCleanup;

int _Allocated = 0;

void *_vmem_alloc(size_t Size, char *file, int line)
{
	int TotalSize = Size + (_VMEM_BUFFER * 2);
	_vmem_info *p = (_vmem_info*)_malloc(sizeof(_vmem_info) + TotalSize);
	if (p)
	{
		#ifdef _METRICS
		VmemMetrics.OnAlloc(file, line);
		#endif

		// set the members
		p->Magic = _VMEM_MAGIC;
		p->File = file;
		p->Line = line;
		p->Size = Size;
		_used++;
		_max_used = max(_used, _max_used);

		// insert into the list
		if (!_First)
		{
			_First = _Last = p;
			p->Prev = p->Next = 0;
		}
		else
		{
			p->Prev = 0;
			p->Next = _First;
			_First->Prev = p;
			_First = p;
		}

		return ((uchar*)(p+1)) + _VMEM_BUFFER;
	}
	else
	{
		// out of memory
		_asm int 3
	}

	return 0;
}

void _vmem_free(void *ptr)
{
	if (ptr)
	{
		_vmem_info *p = ((_vmem_info*) ( ((uchar*)ptr) - _VMEM_BUFFER) ) - 1;

		if (p->Magic == _VMEM_MAGIC)
		{
			// Check fill
			if (!p->CheckFill())
			{
				_asm int 3
			}

			// Remove from the list
			if (p == _First && p == _Last)
			{
				_First = _Last = 0;
			}
			else if (p == _First)
			{
				if (p->Prev) _asm int 3

				_First = p->Next;
				if (_First) _First->Prev = 0;
			}
			else if (p == _Last)
			{
				if (p->Next) _asm int 3

				_Last = p->Prev;
				if (p->Prev) p->Prev->Next = 0;
			}
			else
			{
				if (!p->Next || !p->Prev) _asm int 3

				p->Next->Prev = p->Prev;
				p->Prev->Next = p->Next;
			}
			p->Prev = p->Next = 0;

			_used--;

			_free(p);
		}
		else
		{
			// this pointer wasn't allocated by us
			_asm int 3
		}
	}
	else
	{
		// no pointer
		_asm int 3
	}
}
#endif
*/

bool LCheckHeap()
{
	#ifdef MEMORY_DEBUG

	_vmem_info *i = 0;
	int n = 0;
	int MinD = 0x7fffffff;
	try
	{
		for (i=_First; i; i=i->Next, n++)
		{
			char c = i->File[0];

			if (i->Magic != _VMEM_MAGIC ||
				!i->CheckFill())
			{
				_asm int 3
			}
		}
	}
	catch (...)
	{
		_asm int 3
		return false;
	}

	#endif

	#if 0 // defined _MSC_VER && defined _CRT_USE_WINAPI_FAMILY_DESKTOP_APP
	if (_heapchk() != _HEAPOK)
	{
		assert(!"Heap not ok.");
		return false;
	}
	#endif

	return true;
}

bool LCanReadMemory(const void *p, size_t Len)
{
	/*
	try
	{
		int i = 0;
		for (const char *Ptr = (const char*)p; Len > 0; Len--)
		{
			i += *Ptr++;
		}
	}
	catch (...)
	{
		// I guess not... then..
		return false;
	}
	*/

	return true;
}
