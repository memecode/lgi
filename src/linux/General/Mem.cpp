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
#include <stdlib.h>
// #include <errno.h>
#include <unistd.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "lgi/common/LgiDefs.h"
#include "LgiOsDefs.h"
#include "lgi/common/Mem.h"

#undef malloc
#undef free

#if LGI_MEM_DEBUG

#undef new

void *operator new(std::size_t size) throw (std::bad_alloc)
{
	auto scope = new_context::scope();
    return malloc(size);
}

void *operator delete(void *ptr)
{
	free(ptr);
}

void *lgi_malloc(size_t size)
{
	// if (size > (1<<10))
	{
		printf("malloc(%llu)\n", size);
		fflush(stdout);
	}
	
	return malloc(size);
}

void lgi_free(void *ptr)
{
	return free(ptr);
}

#endif

bool LCheckHeap()
{
	return 1;
}

void MemorySizeToStr(char *Str, uint64 Size)
{
	#define K				1024.0
	#define M				(K*K)
	#define G				(M*K)

	if (Size >= G)
	{
		sprintf(Str, "%.2f G", Size / G);
	}
	else if (Size >= M)
	{
		sprintf(Str, "%.2f M", Size / M);
	}
	else if (Size >= (10 * K))
	{
		sprintf(Str, "%.2f K", Size / K);
	}
	else
	{
		sprintf(Str, LPrintfInt64 " bytes", Size);
	}

	#undef K
	#undef M
	#undef G
}

static int GetSelfMemFd()
{
    static std::atomic<int> cached_fd{-1};
    int fd = cached_fd.load(std::memory_order_acquire);
    if (fd >= 0)
        return fd;

    int new_fd = open("/proc/self/mem", O_RDONLY | O_CLOEXEC);
    if (new_fd < 0)
        return -1;

    int expected = -1;
    if (!cached_fd.compare_exchange_strong(expected, new_fd, std::memory_order_release))
    {
        // Another thread opened it first; close our duplicate
        close(new_fd);
        return expected;
    }
    return new_fd;
}

static bool MincoreReadable(uintptr_t Address, size_t Len)
{
    // Guard against address wrap-around
    if (UINTPTR_MAX - Address < Len)
        return false;

    long PageSize = sysconf(_SC_PAGESIZE);
    if (PageSize <= 0)
        PageSize = 4096;

    uintptr_t page_mask = static_cast<uintptr_t>(PageSize) - 1;
    uintptr_t Base = Address & ~page_mask;
    size_t TotalSpan = (Address - Base) + Len;
    size_t Pages = (TotalSpan + page_mask) / static_cast<size_t>(PageSize);

    // Avoid heap allocation for small checks (up to 64 pages = 256KB)
    unsigned char stack_vec[64];
    unsigned char* vec = (Pages <= sizeof(stack_vec)) 
                         ? stack_vec 
                         : static_cast<unsigned char*>(std::malloc(Pages));
    if (!vec)
        return false;

    bool ok = (mincore(reinterpret_cast<void*>(Base), Pages * static_cast<size_t>(PageSize), vec) == 0);

    if (vec != stack_vec)
        std::free(vec);

    return ok;
}

bool LCanReadMemory(const void *p, size_t Len)
{
    if (!p || Len == 0)
        return false;

    uintptr_t addr = reinterpret_cast<uintptr_t>(p);
    if (UINTPTR_MAX - addr < Len)
        return false;

    int fd = GetSelfMemFd();
    if (fd < 0)
        return MincoreReadable(addr, Len);

    char buf[4096];
    size_t left = Len;

    while (left > 0)
    {
        size_t chunk = (left < sizeof(buf)) ? left : sizeof(buf);
        ssize_t got = pread(fd, buf, chunk, static_cast<off_t>(addr));
        if (got <= 0)
            return false;

        addr += static_cast<size_t>(got);
        left -= static_cast<size_t>(got);
    }

    return true;
}

bool LDumpMemoryStats(char *filename)
{
	return false;
}

