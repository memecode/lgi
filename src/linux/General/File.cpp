/*hdr
**	FILE:			File.cpp
**	AUTHOR:			Matthew Allen
**	DATE:			8/10/2000
**	DESCRIPTION:	The new file subsystem
**
**	Copyright (C) 2000, Matthew Allen
**		fret@memecode.com
*/

/****************************** Includes **********************************/

#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>

#include <ctype.h>
#include <stdarg.h>
#include <dirent.h>
#ifndef _MSC_VER
#include <unistd.h>
#endif

#include "lgi/common/LgiDefs.h"
#include "lgi/common/File.h"
#include "lgi/common/Containers.h"
#include "lgi/common/Token.h"
#include "lgi/common/Gdc2.h"
#include "lgi/common/LgiCommon.h"
#include "lgi/common/LgiString.h"
#include "lgi/common/DateTime.h"
#if defined(WIN32)
#include "errno.h"
#endif

/****************************** Defines ***********************************/

// #define FILEDEBUG

#define FLOPPY_360K 0x0001
#define FLOPPY_720K 0x0002
#define FLOPPY_1_2M 0x0004
#define FLOPPY_1_4M 0x0008
#define FLOPPY_5_25 (FLOPPY_360K | FLOPPY_1_2M)
#define FLOPPY_3_5 (FLOPPY_720K | FLOPPY_1_4M)

/****************************** Globals ***********************************/

LString LFile::Path::Sep(DIR_STR);

struct ErrorCodeType
{
	const char *Name;
	int Code;
	const char *Desc;
} ErrorCodes[] =
	{
#if defined(WIN32)

		{"EPERM", 1, "Not owner"},
		{"ENOENT", 2, "No such file"},
		{"ESRCH", 3, "No such process"},
		{"EINTR", 4, "Interrupted system"},
		{"EIO", 5, "I/O error"},
		{"ENXIO", 6, "No such device"},
		{"E2BIG", 7, "Argument list too long"},
		{"ENOEXEC", 8, "Exec format error"},
		{"EBADF", 9, "Bad file number"},
		{"ECHILD", 10, "No children"},
		{"EAGAIN", 11, "No more processes"},
		{"ENOMEM", 12, "Not enough core"},
		{"EACCES", 13, "Permission denied"},
		{"EFAULT", 14, "Bad address"},
		{"ENOTBLK", 15, "Block device required"},
		{"EBUSY", 16, "Mount device busy"},
		{"EEXIST", 17, "File exists"},
		{"EXDEV", 18, "Cross-device link"},
		{"ENODEV", 19, "No such device"},
		{"ENOTDIR", 20, "Not a directory"},
		{"EISDIR", 21, "Is a directory"},
		{"EINVAL", 22, "Invalid argument"},
		{"ENFILE", 23, "File table overflow"},
		{"EMFILE", 24, "Too many open file"},
		{"ENOTTY", 25, "Not a typewriter"},
		{"ETXTBSY", 26, "Text file busy"},
		{"EFBIG", 27, "File too large"},
		{"ENOSPC", 28, "No space left on"},
		{"ESPIPE", 29, "Illegal seek"},
		{"EROFS", 30, "Read-only file system"},
		{"EMLINK", 31, "Too many links"},
		{"EPIPE", 32, "Broken pipe"},
		{"EWOULDBLOCK", 35, "Operation would block"},
		{"EINPROGRESS", 36, "Operation now in progress"},
		{"EALREADY", 37, "Operation already in progress"},
		{"ENOTSOCK", 38, "Socket operation on"},
		{"EDESTADDRREQ", 39, "Destination address required"},
		{"EMSGSIZE", 40, "Message too long"},
		{"EPROTOTYPE", 41, "Protocol wrong type"},
		{"ENOPROTOOPT", 42, "Protocol not available"},
		{"EPROTONOSUPPORT", 43, "Protocol not supported"},
		{"ESOCKTNOSUPPORT", 44, "Socket type not supported"},
		{"EOPNOTSUPP", 45, "Operation not supported"},
		{"EPFNOSUPPORT", 46, "Protocol family not supported"},
		{"EAFNOSUPPORT", 47, "Address family not supported"},
		{"EADDRINUSE", 48, "Address already in use"},
		{"EADDRNOTAVAIL", 49, "Can't assign requested address"},
		{"ENETDOWN", 50, "Network is down"},
		{"ENETUNREACH", 51, "Network is unreachable"},
		{"ENETRESET", 52, "Network dropped connection"},
		{"ECONNABORTED", 53, "Software caused connection"},
		{"ECONNRESET", 54, "Connection reset by peer"},
		{"ENOBUFS", 55, "No buffer space available"},
		{"EISCONN", 56, "Socket is already connected"},
		{"ENOTCONN", 57, "Socket is not connected"},
		{"ESHUTDOWN", 58, "Can't send after shutdown"},
		{"ETOOMANYREFS", 59, "Too many references"},
		{"ETIMEDOUT", 60, "Connection timed out"},
		{"ECONNREFUSED", 61, "Connection refused"},
		{"ELOOP", 62, "Too many levels of nesting"},
		{"ENAMETOOLONG", 63, "File name too long"},
		{"EHOSTDOWN", 64, "Host is down"},
		{"EHOSTUNREACH", 65, "No route to host"},
		{"ENOTEMPTY", 66, "Directory not empty"},
		{"EPROCLIM", 67, "Too many processes"},
		{"EUSERS", 68, "Too many users"},
		{"EDQUOT", 69, "Disc quota exceeded"},
		{"ESTALE", 70, "Stale NFS file handle"},
		{"EREMOTE", 71, "Too many levels of remote in the path"},
		{"ENOSTR", 72, "Device is not a stream"},
		{"ETIME", 73, "Timer expired"},
		{"ENOSR", 74, "Out of streams resources"},
		{"ENOMSG", 75, "No message"},
		{"EBADMSG", 76, "Trying to read unreadable message"},
		{"EIDRM", 77, "Identifier removed"},
		{"EDEADLK", 78, "Deadlock condition"},
		{"ENOLCK", 79, "No record locks available"},
		{"ENONET", 80, "Machine is not on network"},
		{"ERREMOTE", 81, "Object is remote"},
		{"ENOLINK", 82, "The link has been severed"},
		{"EADV", 83, "ADVERTISE error"},
		{"ESRMNT", 84, "SRMOUNT error"},
		{"ECOMM", 85, "Communication error"},
		{"EPROTO", 86, "Protocol error"},
		{"EMULTIHOP", 87, "Multihop attempted"},
		{"EDOTDOT", 88, "Cross mount point"},
		{"EREMCHG", 89, "Remote address change"},

#elif defined(LINUX) || defined(__GTK_H__)

		{"EPERM", EPERM, "Operation not permitted"},
		{"ENOENT", ENOENT, "No such file or directory"},
		{"ESRCH", ESRCH, "No such process"},
		{"EINTR", EINTR, "Interrupted system call"},
		{"EIO", EIO, "I/O error"},
		{"ENXIO", ENXIO, "No such device or address"},
		{"E2BIG", E2BIG, "Argument list too long"},
		{"ENOEXEC", ENOEXEC, "Exec format error"},
		{"EBADF", EBADF, "Bad file number"},
		{"ECHILD", ECHILD, "No child processes"},
		{"EAGAIN", EAGAIN, "Try again"},
		{"ENOMEM", ENOMEM, "Out of memory"},
		{"EACCES", EACCES, "Permission denied"},
		{"EFAULT", EFAULT, "Bad address"},
		{"ENOTBLK", ENOTBLK, "Block device required"},
		{"EBUSY", EBUSY, "Device or resource busy"},
		{"EEXIST", EEXIST, "File exists"},
		{"EXDEV", EXDEV, "Cross-device link"},
		{"ENODEV", ENODEV, "No such device"},
		{"ENOTDIR", ENOTDIR, "Not a directory"},
		{"EISDIR", EISDIR, "Is a directory"},
		{"EINVAL", EINVAL, "Invalid argument"},
		{"ENFILE", ENFILE, "File table overflow"},
		{"EMFILE", EMFILE, "Too many open files"},
		{"ENOTTY", ENOTTY, "Not a typewriter"},
		{"ETXTBSY", ETXTBSY, "Text file busy"},
		{"EFBIG", EFBIG, "File too large"},
		{"ENOSPC", ENOSPC, "No space left on device"},
		{"ESPIPE", ESPIPE, "Illegal seek"},
		{"EROFS", EROFS, "Read-only file system"},
		{"EMLINK", EMLINK, "Too many links"},
		{"EPIPE", EPIPE, "Broken pipe"},
		{"EDOM", EDOM, "Math argument out of domain of func"},
		{"ERANGE", ERANGE, "Math result not representable"},
		{"EDEADLK", EDEADLK, "Resource deadlock would occur"},
		{"ENAMETOOLONG", ENAMETOOLONG, "File name too long"},
		{"ENOLCK", ENOLCK, "No record locks available"},
		{"ENOSYS", ENOSYS, "Function not implemented"},
		{"ENOTEMPTY", ENOTEMPTY, "Directory not empty"},
		{"ELOOP", ELOOP, "Too many symbolic links encountered"},
		{"EWOULDBLOCK", EWOULDBLOCK, "Operation would block"},
		{"ENOMSG", ENOMSG, "No message of desired type"},
		{"EIDRM", EIDRM, "Identifier removed"},
		{"EREMOTE", EREMOTE, "Object is remote"},
		{"ENOLINK", ENOLINK, "Link has been severed"},
		{"ENOSTR", ENOSTR, "Device not a stream"},
		{"ENODATA", ENODATA, "No data available"},
		{"ETIME", ETIME, "Timer expired"},
		{"ENOSR", ENOSR, "Out of streams resources"},
		{"EPROTO", EPROTO, "Protocol error"},
		{"EMULTIHOP", EMULTIHOP, "Multihop attempted"},
		{"EBADMSG", EBADMSG, "Not a data message"},
		{"EOVERFLOW", EOVERFLOW, "Value too large for defined data type"},
		{"EILSEQ", EILSEQ, "Illegal byte sequence"},
		{"EUSERS", EUSERS, "Too many users"},
		{"ENOTSOCK", ENOTSOCK, "Socket operation on non-socket"},
		{"EDESTADDRREQ", EDESTADDRREQ, "Destination address required"},
		{"EMSGSIZE", EMSGSIZE, "Message too long"},
		{"EPROTOTYPE", EPROTOTYPE, "Protocol wrong type for socket"},
		{"ENOPROTOOPT", ENOPROTOOPT, "Protocol not available"},
		{"EPROTONOSUPPORT", EPROTONOSUPPORT, "Protocol not supported"},
		{"ESOCKTNOSUPPORT", ESOCKTNOSUPPORT, "Socket type not supported"},
		{"EOPNOTSUPP", EOPNOTSUPP, "Operation not supported on transport endpoint"},
		{"EPFNOSUPPORT", EPFNOSUPPORT, "Protocol family not supported"},
		{"EAFNOSUPPORT", EAFNOSUPPORT, "Address family not supported by protocol"},
		{"EADDRINUSE", EADDRINUSE, "Address already in use"},
		{"EADDRNOTAVAIL", EADDRNOTAVAIL, "Cannot assign requested address"},
		{"ENETDOWN", ENETDOWN, "Network is down"},
		{"ENETUNREACH", ENETUNREACH, "Network is unreachable"},
		{"ENETRESET", ENETRESET, "Network dropped connection because of reset"},
		{"ECONNABORTED", ECONNABORTED, "Software caused connection abort"},
		{"ECONNRESET", ECONNRESET, "Connection reset by peer"},
		{"ENOBUFS", ENOBUFS, "No buffer space available"},
		{"EISCONN", EISCONN, "Transport endpoint is already connected"},
		{"ENOTCONN", ENOTCONN, "Transport endpoint is not connected"},
		{"ESHUTDOWN", ESHUTDOWN, "Cannot send after transport endpoint shutdown"},
		{"ETOOMANYREFS", ETOOMANYREFS, "Too many references: cannot splice"},
		{"ETIMEDOUT", ETIMEDOUT, "Connection timed out"},
		{"ECONNREFUSED", ECONNREFUSED, "Connection refused"},
		{"EHOSTDOWN", EHOSTDOWN, "Host is down"},
		{"EHOSTUNREACH", EHOSTUNREACH, "No route to host"},
		{"EALREADY", EALREADY, "Operation already in progress"},
		{"EINPROGRESS", EINPROGRESS, "Operation now in progress"},
		{"ESTALE", ESTALE, "Stale NFS file handle"},

#ifndef __GTK_H__
		{"EDQUOT", EDQUOT, "Quota exceeded"},
		{"ENOMEDIUM", ENOMEDIUM, "No medium found"},
		{"EMEDIUMTYPE", EMEDIUMTYPE, "Wrong medium type"},
		{"EUCLEAN", EUCLEAN, "Structure needs cleaning"},
		{"ENOTNAM", ENOTNAM, "Not a XENIX named type file"},
		{"ENAVAIL", ENAVAIL, "No XENIX semaphores available"},
		{"EISNAM", EISNAM, "Is a named type file"},
		{"EREMOTEIO", EREMOTEIO, "Remote I/O error"},
		{"ERESTART", ERESTART, "Interrupted system call should be restarted"},
		{"ESTRPIPE", ESTRPIPE, "Streams pipe error"},
		{"ECOMM", ECOMM, "Communication error on send"},
		{"EDOTDOT", EDOTDOT, "RFS specific error"},
		{"ENOTUNIQ", ENOTUNIQ, "Name not unique on network"},
		{"EBADFD", EBADFD, "File descriptor in bad state"},
		{"EREMCHG", EREMCHG, "Remote address changed"},
		{"ELIBACC", ELIBACC, "Can not access a needed shared library"},
		{"ELIBBAD", ELIBBAD, "Accessing a corrupted shared library"},
		{"ELIBSCN", ELIBSCN, ".lib section in a.out corrupted"},
		{"ELIBMAX", ELIBMAX, "Attempting to link in too many shared libraries"},
		{"ELIBEXEC", ELIBEXEC, "Cannot exec a shared library directly"},
		{"ECHRNG", ECHRNG, "Channel number out of range"},
		{"EL2NSYNC", EL2NSYNC, "Level 2 not synchronized"},
		{"EL3HLT", EL3HLT, "Level 3 halted"},
		{"EL3RST", EL3RST, "Level 3 reset"},
		{"ELNRNG", ELNRNG, "Link number out of range"},
		{"EUNATCH", EUNATCH, "Protocol driver not attached"},
		{"ENOCSI", ENOCSI, "No CSI structure available"},
		{"EL2HLT", EL2HLT, "Level 2 halted"},
		{"EBADE", EBADE, "Invalid exchange"},
		{"EBADR", EBADR, "Invalid request descriptor"},
		{"EXFULL", EXFULL, "Exchange full"},
		{"ENOANO", ENOANO, "No anode"},
		{"EBADRQC", EBADRQC, "Invalid request code"},
		{"EBADSLT", EBADSLT, "Invalid slot"},
		{"EBFONT", EBFONT, "Bad font file format"},
		{"EADV", EADV, "Advertise error"},
		{"ESRMNT", ESRMNT, "Srmount error"},
		{"ENONET", ENONET, "Machine is not on the network"},
		{"ENOPKG", ENOPKG, "Package not installed"},
#endif

#endif

		{"NONE", 0, "No error"},
};

const char *GetErrorName(int e)
{
	for (ErrorCodeType *c = ErrorCodes; c->Code; c++)
	{
		if (e == c->Code)
		{
			return c->Name;
		}
	}

	static char s[32];
	sprintf(s, "Unknown(%i)", e);
	return s;
}

const char *GetErrorDesc(int e)
{
	for (ErrorCodeType *c = ErrorCodes; c->Code; c++)
	{
		if (e == c->Code)
			return c->Desc;
	}

	return 0;
}

/****************************** Helper Functions **************************/
int64 LFileSize(const char *FileName)
{
	struct stat64 s;
	if (FileName &&
		stat64(FileName, &s) == 0)
	{
		return s.st_size;
	}

	return 0;
}

bool LDirExists(const char *FileName, char *CorrectCase)
{
	bool Status = false;

	if (FileName)
	{
		struct stat s;

		// Check for exact match...
		int r = lstat(FileName, &s);
		if (r == 0)
		{
			Status = S_ISDIR(s.st_mode) ||
					 S_ISLNK(s.st_mode);
			// printf("DirStatus(%s) lstat = %i, %i\n", FileName, Status, s.st_mode);
		}
		else
		{
			r = stat(FileName, &s);
			if (r == 0)
			{
				Status = S_ISDIR(s.st_mode) ||
						 S_ISLNK(s.st_mode);
				// printf("DirStatus(%s) stat ok = %i, %i\n", FileName, Status, s.st_mode);
			}
			else
			{
				// printf("DirStatus(%s) lstat and stat failed, r=%i, errno=%i\n", FileName, r, errno);
			}
		}
	}

	return Status;
}

bool LFileExists(const char *FileName, char *CorrectCase)
{
	bool Status = false;

	if (FileName)
	{
		struct stat s;

		// Check for exact match...
		if (stat(FileName, &s) == 0)
		{
			Status = !S_ISDIR(s.st_mode);
		}
		else if (CorrectCase)
		{
			// Look for altenate case by enumerating the directory
			char d[256];
			strcpy(d, FileName);
			char *e = strrchr(d, DIR_CHAR);
			if (e)
			{
				*e++ = 0;

				DIR *Dir = opendir(d);
				if (Dir)
				{
					dirent *De;
					while ((De = readdir(Dir)))
					{
						if (De->d_type != DT_DIR &&
							stricmp(De->d_name, e) == 0)
						{
							try
							{
								// Tell the calling program the actual case of the file...
								e = (char *)strrchr(FileName, DIR_CHAR);

								// If this crashes because the argument is read only then we get caught by the try catch
								strcpy(e + 1, De->d_name);

								// It worked!
								Status = true;
							}
							catch (...)
							{
// It didn't work :(
#ifdef _DEBUG
								printf("%s,%i - LFileExists(%s) found an alternate case version but couldn't return it to the caller.\n",
									   __FILE__, __LINE__, FileName);
#endif
							}

							break;
						}
					}

					closedir(Dir);
				}
			}
		}
	}

	return Status;
}

bool LResolveShortcut(const char *LinkFile, char *Path, ssize_t Len)
{
	if (!LinkFile || !Path || Len <= 0)
		return false;

	ssize_t r = readlink(LinkFile, Path, Len);
	return r > 0;
}

void WriteStr(LFile &f, const char *s)
{
	uint32_t Len = (s) ? strlen(s) : 0;
	f << Len;
	if (Len > 0)
	{
		f.Write(s, Len);
	}
}

char *ReadStr(LFile &f DeclDebugArgs)
{
	char *s = 0;

	// read the strings length...
	uint32_t Len;
	f >> Len;

	if (Len > 0)
	{
		// 16mb sanity check.... anything over this
		// is _probably_ an error
		if (Len >= (16 << 20))
		{
			// LAssert(0);
			return 0;
		}

// allocate the memory buffer
#if defined(_DEBUG) && defined MEMORY_DEBUG
		s = new (_file, _line) char[Len + 1];
#else
		s = new char[Len + 1];
#endif
		if (s)
		{
			// read the bytes from disk
			f.Read(s, Len);
			s[Len] = 0;
		}
		else
		{
			// memory allocation error, skip the data
			// on disk so the caller is where they think
			// they are in the file.
			f.Seek(Len, SEEK_CUR);
		}
	}

	return s;
}

ssize_t SizeofStr(const char *s)
{
	return sizeof(ulong) + ((s) ? strlen(s) : 0);
}

bool LGetDriveInfo(
	char *Path,
	uint64 *Free,
	uint64 *Size,
	uint64 *Available)
{
	bool Status = false;

	if (Path)
	{
		struct stat s;
		if (lstat(Path, &s) == 0)
		{
			// printf("LGetDriveInfo dev=%i\n", s.st_dev);
		}
	}

	return Status;
}

/////////////////////////////////////////////////////////////////////////
#include <sys/types.h>
#include <sys/statvfs.h>
#include <pwd.h>
#include <set>
#include <string>
#include <mntent.h>

#define DEBUG_VOLUMES       0
#if DEBUG_VOLUMES
    #define VLOG(...)       printf(__VA_ARGS__)
#else
    #define VLOG(...)
#endif

struct LVolumePriv
{
	LVolume *Owner = NULL;
	int64 Size = 0, Free = 0;
	LVolumeTypes Type = VT_NONE;
	int Flags = 0;
	LSystemPath SysPath = LSP_ROOT;
	LString Name, Path, Device;
	bool Mounted = true;
	std::set<std::string> MountedDevs; // every mounted block device, listed or not
	bool SizeKnown = true;
	LVolume *NextVol = NULL, *ChildVol = NULL;

	LVolumePriv(LVolume *owner, const char *path) : Owner(owner)
	{
		Path = path;
		Name = LGetLeaf(path);
		Type = VT_FOLDER;
	}

	LVolumePriv(LVolume *owner, LSystemPath sys, const char *name) : Owner(owner)
	{
		SysPath = sys;

		Name = name;
		if (SysPath == LSP_ROOT)
			Path = "/";
		else
			Path = LGetSystemPath(SysPath);

		if (Path)
			Type = sys == LSP_DESKTOP ? VT_DESKTOP : VT_FOLDER;

		if (sys == LSP_ROOT)
		{
			struct statvfs s = {0};
			int r = statvfs(Path, &s);
			if (r)
				VLOG("%s:%i - statvfs failed with %i\n", _FL, r);
			else
			{
				Size = (uint64_t)s.f_blocks * s.f_frsize;
				Free = (uint64_t)s.f_bfree * s.f_frsize;
			}
		}
	}

	~LVolumePriv()
	{
		DeleteObj(NextVol);
		DeleteObj(ChildVol);
	}

	void Insert(LVolume *vol, LVolume *newVol)
	{
		if (!vol || !newVol)
			return;

		if (vol->d->ChildVol)
		{
			for (auto v = vol->d->ChildVol; v; v = v->d->NextVol)
			{
				if (!v->d->NextVol)
				{
					LAssert(newVol != v->d->Owner);
					v->d->NextVol = newVol;
					VLOG("Insert %p:%s into %p:%s\n", newVol, newVol->Name(), vol, vol->Name());
					break;
				}
			}
		}
		else
		{
			LAssert(newVol != vol->d->Owner);
			vol->d->ChildVol = newVol;
			VLOG("Insert %p:%s into %p:%s\n", newVol, newVol->Name(), vol, vol->Name());
		}
	}

	static bool IsNetworkFs(const char *fs)
	{
		static const char *net[] = {"nfs", "nfs4", "cifs", "smb3", "smbfs", "afs", "ceph", "9p", "davfs", NULL};
		for (auto n = net; *n; n++)
			if (!strcmp(fs, *n))
				return true;
		return !strncmp(fs, "fuse.", 5) && strcmp(fs, "fuse.fusermount");
	}

	// statvfs can block for a long time on dead network mounts, so it's done lazily.
	void UpdateSize()
	{
		if (SizeKnown || !Mounted || !Path)
			return;
		SizeKnown = true;
		struct statvfs s = {0};
		auto startTs = LCurrentTime();
		int r = statvfs(Path, &s);
		auto endTs = LCurrentTime();
		if (endTs - startTs > 20)
			LgiTrace("%s:%i - statvfs(%s) took " LPrintfInt64 "ms.\n", _FL, Path.Get(), endTs-startTs);
		if (r)
			LgiTrace("%s:%i - statvfs(%s) failed.\n", _FL, Path.Get());
		else
		{
			Size = (uint64_t)s.f_blocks * s.f_frsize;
			Free = (uint64_t)s.f_bfree * s.f_frsize;
		}
	}

	static LString ReadSysFile(const char *p)
	{
		LString r;
		FILE *f = fopen(p, "r");
		if (f)
		{
			char buf[256];
			if (fgets(buf, sizeof(buf), f))
				r = LString(buf).Strip();
			fclose(f);
		}
		return r;
	}

	static LVolumeTypes TypeFromDevice(const char *Dev, bool Removable)
	{
		if (stristr(Dev, "cdrom") || stristr(Dev, "/sr"))
			return VT_CDROM;
		if (stristr(Dev, "/fd"))
			return VT_FLOPPY;
		if (Removable)
			return VT_USB_FLASH;
		return VT_HARDDISK;
	}

	bool IsRemovable(const char *Dev)
	{
		// Partitions inherit "removable" from the parent disk
		auto Leaf = strrchr(Dev, '/');
		if (!Leaf)
			return false;
		char p[300];
		LString Base = Leaf + 1;
		for (int pass = 0; pass < 2; pass++)
		{
			snprintf(p, sizeof(p), "/sys/class/block/%s/removable", Base.Get());
			auto v = ReadSysFile(p);
			if (v)
				return v == "1";
			// Strip partition suffix: sdb1 -> sdb, nvme0n1p2 -> nvme0n1
			char *b = Base.Get();
			ssize_t e = (ssize_t)strlen(b);
			while (e > 0 && isdigit((uchar)b[e-1])) e--;
			if (e > 0 && b[e-1] == 'p' && e > 1 && isdigit((uchar)b[e-2])) e--;
			Base = Base(0, e);
		}
		return false;
	}

	// EFI system partitions aren't useful to the user
	static bool IsEfi(const char *Dev)
	{
		char *Real = realpath(Dev, NULL);
		if (!Real)
		{
			VLOG("Volumes: IsEfi(%s) realpath failed\n", Dev);
			return false;
		}
		LString Target = Real;
		free(Real);

		char *Esp = realpath("/dev/disk/by-parttypeuuid/c12a7328-f81f-11d2-ba4b-00a0c93ec93b", NULL);
		if (Esp)
		{
			bool Match = Target.Equals(Esp);
			VLOG("Volumes: IsEfi(%s) by-parttypeuuid=%s match=%i\n", Target.Get(), Esp, Match);
			free(Esp);
			if (Match)
				return true;
		}
		else
			VLOG("Volumes: IsEfi(%s) no by-parttypeuuid link\n", Target.Get());

		auto Leaf = strrchr(Target.Get(), '/');
		if (!Leaf)
			return false;
		Leaf++;

		// The udev database holds the GPT type GUID: /run/udev/data/b<major>:<minor>
		char p[300];
		snprintf(p, sizeof(p), "/sys/class/block/%s/dev", Leaf);
		auto MajMin = ReadSysFile(p);
		if (MajMin)
		{
			snprintf(p, sizeof(p), "/run/udev/data/b%s", MajMin.Get());
			FILE *f = fopen(p, "r");
			if (f)
			{
				char ln[512];
				bool Found = false;
				while (fgets(ln, sizeof(ln), f))
					if (stristr(ln, "ID_PART_ENTRY_TYPE=c12a7328-f81f-11d2-ba4b-00a0c93ec93b"))
						Found = true;
				fclose(f);
				VLOG("Volumes: IsEfi(%s) udev db %s found=%i\n", Target.Get(), p, Found);
				if (Found)
					return true;
			}
			else
				VLOG("Volumes: IsEfi(%s) can't open %s\n", Target.Get(), p);
		}

		// Partition label, e.g. "EFI system partition"
		auto Dir = opendir("/dev/disk/by-partlabel");
		if (Dir)
		{
			struct dirent *de;
			while ((de = readdir(Dir)))
			{
				if (de->d_name[0] == '.' || !stristr(de->d_name, "EFI"))
					continue;
				snprintf(p, sizeof(p), "/dev/disk/by-partlabel/%s", de->d_name);
				char *r = realpath(p, NULL);
				if (r)
				{
					bool Match = Target.Equals(r);
					free(r);
					if (Match)
					{
						VLOG("Volumes: IsEfi(%s) matched partlabel '%s'\n", Target.Get(), de->d_name);
						closedir(Dir);
						return true;
					}
				}
			}
			closedir(Dir);
		}

		VLOG("Volumes: IsEfi(%s) -> not EFI\n", Target.Get());
		return false;
	}

	// Mounted volumes come from the kernel's live table, no disk access needed.
	void EnumMounts()
	{
		auto fp = setmntent("/proc/self/mounts", "r");
		if (!fp)
		{
			LgiTrace("%s:%i - failed to read /proc/self/mounts\n", _FL);
			return;
		}

		std::set<std::string> Seen;
		struct mntent *m;
		while ((m = getmntent(fp)))
		{
			LString Dev = m->mnt_fsname, Mnt = m->mnt_dir, Fs = m->mnt_type;
			bool Net = IsNetworkFs(Fs);
			bool Block = Dev.Find("/dev/") == 0 && Dev.Find("/dev/loop") != 0;
			if (Block)
			{
				char *rp = realpath(Dev, NULL);
				MountedDevs.insert(rp ? rp : Dev.Get());
				free(rp);
			}
			VLOG("Volumes: mount dev=%s mnt=%s fs=%s block=%i net=%i\n", Dev.Get(), Mnt.Get(), Fs.Get(), Block, Net);

			if (!(Block || Net) ||
				Mnt.Length() <= 1 ||
				Fs.Equals("swap") ||
				Fs.Equals("squashfs") ||
				Mnt.Find("/snap/") == 0 ||
				Mnt.Find("/boot") == 0 ||
				Mnt.Equals("/efi") ||
				(Block && IsEfi(Dev)) ||
				Mnt.Find("/var/lib/") == 0 ||
				!Seen.insert(Mnt.Get()).second)
				continue;

			VLOG("Volumes:   -> listing mount %s\n", Mnt.Get());
			auto v = new LVolume(0);
			if (!v)
				continue;
			auto MountName = strrchr(Mnt, '/');
			v->d->Name = (MountName && MountName[1]) ? MountName + 1 : Mnt.Get();
			v->d->Path = Mnt;
			v->d->Device = Dev;
			v->d->SizeKnown = false;
			v->d->Type = Net ? VT_NETWORK_SHARE : TypeFromDevice(Dev, IsRemovable(Dev));
			if (Net)
				v->d->SizeKnown = true; // never stat network mounts just to list them
			Insert(NextVol, v);
		}
		endmntent(fp);
	}

	// Partitions with a filesystem that aren't currently mounted
	void EnumUnmounted()
	{
		auto Dir = opendir("/dev/disk/by-uuid");
		if (!Dir)
			return;

		struct dirent *de;
		while ((de = readdir(Dir)))
		{
			if (de->d_name[0] == '.')
				continue;

			char link[512];
			snprintf(link, sizeof(link), "/dev/disk/by-uuid/%s", de->d_name);
			char *Dev = realpath(link, NULL);
			if (!Dev)
				continue;
			LString DevStr = Dev;
			free(Dev);

			VLOG("Volumes: unmounted candidate %s (%s)\n", DevStr.Get(), de->d_name);
			if (MountedDevs.find(DevStr.Get()) != MountedDevs.end() ||
				DevStr.Find("/dev/loop") == 0 ||
				DevStr.Find("/dev/dm-") == 0 ||
				DevStr.Find("/dev/ram") == 0 ||
				DevStr.Find("/dev/zram") == 0 ||
				IsEfi(DevStr))
				continue;

			auto Leaf = strrchr(DevStr.Get(), '/') + 1;
			char p[300];

			// Prefer the filesystem label for the display name
			LString Label;
			auto LabelDir = opendir("/dev/disk/by-label");
			if (LabelDir)
			{
				struct dirent *ld;
				while ((ld = readdir(LabelDir)))
				{
					if (ld->d_name[0] == '.')
						continue;
					snprintf(p, sizeof(p), "/dev/disk/by-label/%s", ld->d_name);
					char *r = realpath(p, NULL);
					if (r)
					{
						bool Match = DevStr.Equals(r);
						free(r);
						if (Match)
						{
							Label = ld->d_name;
							break;
						}
					}
				}
				closedir(LabelDir);
			}

			snprintf(p, sizeof(p), "/sys/class/block/%s/size", Leaf);
			auto Sectors = ReadSysFile(p);

			auto v = new LVolume(0);
			if (!v)
				continue;
			v->d->Name = Label ? Label : LString(Leaf);
			v->d->Device = DevStr;
			v->d->Mounted = false;
			v->d->Type = TypeFromDevice(DevStr, IsRemovable(DevStr));
			if (Sectors)
				v->d->Size = Sectors.Int() * 512;
			Insert(NextVol, v);
		}
		closedir(Dir);
	}

	LVolume *First()
	{
		if (SysPath == LSP_DESKTOP && !ChildVol)
		{
			// Get various shortcuts to points of interest
			Insert(Owner, new LVolume(LSP_ROOT, "Root"));

			struct passwd *pw = getpwuid(getuid());
			if (pw)
				Insert(Owner, new LVolume(LSP_HOME, "Home"));

			LSystemPath p[] = {LSP_USER_DOCUMENTS,
							   LSP_USER_MUSIC,
							   LSP_USER_VIDEO,
							   LSP_USER_DOWNLOADS,
							   LSP_USER_PICTURES};
			for (int i = 0; i < CountOf(p); i++)
			{
				LString Path = LGetSystemPath(p[i]);
				auto v = new LVolume(0);
				if (Path && v)
				{
					auto Parts = Path.Split("/");
					v->d->Path = Path;
					v->d->Name = *Parts.rbegin();
					v->d->Type = VT_FOLDER;
					Insert(Owner, v);
				}
			}
		}

		return ChildVol;
	}

	LVolume *Next()
	{
		if (SysPath == LSP_DESKTOP && !NextVol)
		{
			NextVol = new LVolume(LSP_SYS_MOUNT_POINT, "Mounts");

			EnumMounts();
			EnumUnmounted();
		}

		return NextVol;
	}
};

LVolume::LVolume(const char *Path)
{
	d = new LVolumePriv(this, Path);
}

LVolume::LVolume(LSystemPath SysPath, const char *Name)
{
	d = new LVolumePriv(this, SysPath, Name);
}

LVolume::~LVolume()
{
	DeleteObj(d);
}

const char *LVolume::Name() const
{
	return d->Name;
}

const char *LVolume::Path() const
{
	return d->Path;
}

LVolumeTypes LVolume::Type() const
{
	return d->Type;
}

int LVolume::Flags() const
{
	return d->Flags;
}

uint64 LVolume::Size() const
{
	d->UpdateSize();
	return d->Size;
}

uint64 LVolume::Free() const
{
	d->UpdateSize();
	return d->Free;
}

LSurface *LVolume::Icon() const
{
	return NULL;
}

bool LVolume::IsMounted() const
{
	return d->Mounted;
}

bool LVolume::SetMounted(bool Mount)
{
	if (Mount == d->Mounted)
		return true;
	if (!d->Device)
		return false;

	// udisks mounts without root and picks the standard /run/media/$USER location
	LString Cmd;
	Cmd.Printf("udisksctl %s -b '%s' 2>&1", Mount ? "mount" : "unmount", d->Device.Get());
	FILE *p = popen(Cmd, "r");
	if (!p)
		return false;
	LString Out;
	char buf[512];
	while (fgets(buf, sizeof(buf), p))
		Out += buf;
	if (pclose(p) != 0)
	{
		LgiTrace("%s:%i - '%s' failed: %s\n", _FL, Cmd.Get(), Out.Get());
		return false;
	}

	if (Mount)
	{
		// Output: "Mounted /dev/sdb1 at /run/media/user/LABEL."
		auto At = Out.Find(" at ");
		if (At < 0)
			return false;
		LString Mnt = Out(At + 4, -1).Strip();
		if (Mnt.Length() && Mnt(-1) == '.')
			Mnt = Mnt(0, -1);
		d->Path = Mnt;
		d->SizeKnown = false;
	}
	else
	{
		d->Path.Empty();
		d->SizeKnown = true;
	}
	d->Mounted = Mount;
	return true;
}

LVolume *LVolume::First()
{
	return d->First();
}

LVolume *LVolume::Next()
{
	return d->Next();
}

void LVolume::Insert(LAutoPtr<LVolume> v)
{
	d->Insert(this, v.Release());
}

LDirectory *LVolume::GetContents()
{
	LDirectory *Dir = 0;
	if (d->Path)
	{
		Dir = new LDirectory;
		if (Dir && !Dir->First(d->Path))
			DeleteObj(Dir);
	}
	return Dir;
}

///////////////////////////////////////////////////////////////////////////////
LFileSystem::LFileSystem()
{
	Instance = this;
	Root = 0;
}

LFileSystem::~LFileSystem()
{
	DeleteObj(Root);
}

bool LFileSystem::Copy(const char *From, const char *To, LError *Status, std::function<bool(uint64_t pos, uint64_t total)> callback)
{
	LArray<char> Buf;

	if (Status)
		*Status = 0;

	if (Buf.Length(2 << 20))
	{
		LFile In, Out;
		if (!In.Open(From, O_READ))
		{
			if (Status)
				*Status = In.GetError();
			return false;
		}

		if (!Out.Open(To, O_WRITE))
		{
			if (Status)
				*Status = Out.GetError();
			return false;
		}

		int64 Size = In.GetSize(), Done = 0;
		for (int64 i = 0; i < Size; i++)
		{
			int Copy = MIN(Size - i, Buf.Length());
			int r = In.Read(&Buf[0], Copy);
			if (r <= 0)
				break;

			while (r > 0)
			{
				int w = Out.Write(&Buf[0], r);
				if (w <= 0)
					break;

				r -= w;
				Done += w;
				if (callback)
					callback(Done, Size);
			}

			if (r > 0)
				break;
		}

		return Done == Size;
	}

	return false;
}

bool LFileSystem::Delete(LArray<const char *> &Files, LArray<LError> *Status, bool ToTrash)
{
	bool Error = false;

	if (ToTrash)
	{
		char p[MAX_PATH_LEN];
		if (LGetSystemPath(LSP_TRASH, p, sizeof(p)))
		{
			for (int i = 0; i < Files.Length(); i++)
			{
				const char *f = strrchr(Files[i], DIR_CHAR);
				LMakePath(p, sizeof(p), p, f ? f + 1 : Files[i]);
				if (!Move(Files[i], p))
				{
					if (Status)
					{
						(*Status)[i] = errno;
					}

					LgiTrace("%s:%i - MoveFile(%s,%s) failed.\n", _FL, Files[i], p);
					Error = true;
				}
			}
		}
		else
		{
			LgiTrace("%s:%i - LgiGetSystemPath(LSP_TRASH) failed.\n", _FL);
		}
	}
	else
	{
		for (int i = 0; i < Files.Length(); i++)
		{
			if (unlink(Files[i]))
			{
				if (Status)
				{
					(*Status)[i] = errno;
				}

				Error = true;
			}
		}
	}

	return !Error;
}

bool LFileSystem::CreateFolder(const char *PathName, bool CreateParentTree, LError *ErrorCode)
{
	int r = mkdir(PathName, S_IRWXU | S_IXGRP | S_IXOTH);
	if (r)
	{
		if (ErrorCode)
			*ErrorCode = errno;

		if (CreateParentTree)
		{
			LFile::Path p(PathName);
			LString dir = DIR_STR;
			for (size_t i = 1; i <= p.Length(); i++)
			{
				LFile::Path Par(dir + dir.Join(p.Slice(0, i)));
				if (!Par.Exists())
				{
					const char *ParDir = Par.c_str();
					r = mkdir(ParDir, S_IRWXU | S_IXGRP | S_IXOTH);
					if (r)
					{
						if (ErrorCode)
							*ErrorCode = errno;
						break;
					}
					LgiTrace("%s:%i - Created '%s'\n", _FL, Par.GetFull().Get());
				}
			}
			if (p.Exists())
				return true;
		}

		LgiTrace("%s:%i - mkdir('%s') failed with %i, errno=%i\n", _FL, PathName, r, errno);
	}

	return r == 0;
}

bool LFileSystem::RemoveFolder(const char *PathName, bool Recurse, LError *err)
{
	if (Recurse)
	{
		LDirectory Dir;
		if (Dir.First(PathName))
		{
			do
			{
				char Str[512];
				Dir.Path(Str, sizeof(Str));

				if (Dir.IsDir())
					RemoveFolder(Str, Recurse, err);
				else
					Delete(Str, err, false);

			} while (Dir.Next());
		}
	}

	auto result = rmdir(PathName);
	if (err)
		err->Set(errno);
	return result == 0;
}

bool LFileSystem::Move(const char *OldName, const char *NewName, LError *Err)
{
	if (rename(OldName, NewName))
	{
		printf("%s:%i - rename(%s,%s) error: %s(%i)\n",
			   _FL,
			   OldName, NewName,
			   GetErrorName(errno), errno);
		return false;
	}

	return true;
}

short DaysInMonth[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
int LeapYear(int year)
{
	if (year & 3)
		return 0;

	if ((year % 100 == 0) && !(year % 400 == 0))
		return 0;

	return 1;
}

/////////////////////////////////////////////////////////////////////////////////
struct LDirectoryPriv
{
	LString path, fullPath;

	DIR *dir = NULL;
	struct dirent *entry = NULL;
	struct stat stat;

	LString pattern;

	bool Ignore()
	{
		return entry &&
			   (strcmp(entry->d_name, ".") == 0 ||
				strcmp(entry->d_name, "..") == 0 ||
				(pattern &&
				 !MatchStr(pattern, entry->d_name)));
	}
};

LDirectory::LDirectory()
{
	d = new LDirectoryPriv;
}

LDirectory::~LDirectory()
{
	Close();
	DeleteObj(d);
}

LDirectory *LDirectory::Clone()
{
	return new LDirectory;
}

int LDirectory::First(const char *Name, const char *Pattern)
{
	Close();

	if (!Name)
	{
		printf("%s:%i - needs name arg\n", _FL);
		return false;
	}

	d->path = Name;
	d->pattern.Empty();
	if (!Pattern || stricmp(Pattern, LGI_ALL_FILES) == 0)
	{
		struct stat S;
		if (lstat(Name, &S) == 0)
		{
			if (S_ISREG(S.st_mode)) // If it's a file...
			{
				auto Dir = d->path.RFind(DIR_STR);
				if (Dir >= 0)
				{
					d->pattern = d->path(Dir + 1, -1);
					d->path = d->path(0, Dir ? Dir : 1);
				}
			}
		}
	}
	else
	{
		d->pattern = Pattern;
	}

	d->dir = opendir(d->path);
	if (!d->dir)
	{
		if (errno != ENOENT &&
		    errno != EACCES)
			LgiTrace("%s:%i - opendir(%s) failed: %i\n", _FL, Name, errno);
	}
	else
	{
		d->entry = readdir(d->dir);
		if (!d->entry)
			LgiTrace("%s:%i - readdir failed: %i\n", _FL, errno);
		else
		{
			if (d->Ignore())
			{
				if (Next())
					return true;
				return false;
			}

			auto s = FullPath();
			if (lstat(s, &d->stat))
			{
			    printf("%s:%i - lstat(%s) failed: %i\n", _FL, s, errno);
				return Next();
			}
		}
	}

	return d->dir != NULL && d->entry != NULL;
}

int LDirectory::Next()
{
	while (d->dir && d->entry)
	{
		if ((d->entry = readdir(d->dir)))
		{
			if (d->Ignore())
				continue;

			auto s = FullPath();
			if (lstat(s, &d->stat))
			{
			    if (errno != ENOENT)
				    printf("%s:%i - lstat failed %i\n", _FL, errno);
				continue;
			}

			return true;
		}
	}

	return false;
}

int LDirectory::Close()
{
	if (d->dir)
	{
		closedir(d->dir);
		d->dir = NULL;
	}
	d->entry = NULL;

	return true;
}

const char *LDirectory::FullPath()
{
	if (!d->entry)
	{
		LAssert(!"missing param.");
		return NULL;
	}

	d->fullPath = d->path;
	if (d->fullPath && !d->fullPath.EndsWith(DIR_STR))
		d->fullPath += DIR_STR;
	d->fullPath += d->entry->d_name;
	return d->fullPath;
}

LString LDirectory::FileName() const
{
	return GetName();
}

bool LDirectory::Path(char *s, int BufLen) const
{
	if (!s || BufLen <= 0 || !GetName())
		return false;
	auto path = d->path;
	if (path && !path.EndsWith(DIR_STR))
		path += DIR_STR;
	path += GetName();
	if (path.Length() >= (size_t)BufLen)
	{
		s[0] = 0;
		LgiTrace("%s:%i - Directory path buffer too small: %zu bytes needed.\n", _FL, path.Length() + 1);
		return false;
	}
	memcpy(s, path.Get(), path.Length() + 1);
	return true;
}

LVolumeTypes LDirectory::GetType() const
{
	return IsDir() ? VT_FOLDER : VT_FILE;
}

int LDirectory::GetUser(bool Group) const
{
	if (Group)
	{
		return d->stat.st_gid;
	}
	else
	{
		return d->stat.st_uid;
	}
}

bool LDirectory::IsReadOnly() const
{
	if (getuid() == d->stat.st_uid)
	{
		// Check user perms
		return !TestFlag(GetAttributes(), S_IWUSR);
	}
	else if (getgid() == d->stat.st_gid)
	{
		// Check group perms
		return !TestFlag(GetAttributes(), S_IWGRP);
	}

	// Check global perms
	return !TestFlag(GetAttributes(), S_IWOTH);
}

bool LDirectory::IsHidden() const
{
	return GetName() && GetName()[0] == '.';
}

bool LDirectory::IsDir() const
{
	int a = GetAttributes();
	return !S_ISLNK(a) && S_ISDIR(a);
}

bool LDirectory::IsSymLink() const
{
	int a = GetAttributes();
	return S_ISLNK(a);
}

long LDirectory::GetAttributes() const
{
	return d->stat.st_mode;
}

const char *LDirectory::GetName() const
{
	return d->entry ? d->entry->d_name : NULL;
}

#define UNIX_TO_LGI(unixTs) \
	(((uint64)unixTs + LDateTime::Offset1800) * LDateTime::Second64Bit)
#define LGI_TO_UNIX(lgiTs) \
	(((uint64)lgiTs / LDateTime::Second64Bit) - LDateTime::Offset1800)

uint64 LDirectory::GetCreationTime() const
{
	return UNIX_TO_LGI(d->stat.st_ctime);
}

uint64 LDirectory::GetLastAccessTime() const
{
	return UNIX_TO_LGI(d->stat.st_atime);
}

uint64 LDirectory::GetLastWriteTime() const
{
	return UNIX_TO_LGI(d->stat.st_mtime);
}

uint64 LDirectory::GetSize() const
{
	return d->stat.st_size;
}

int64 LDirectory::GetSizeOnDisk()
{
	return (int64)d->stat.st_blocks * 512;
}

int64_t LDirectory::TsToUnix(uint64_t timeStamp)
{
	return LGI_TO_UNIX(timeStamp);
}

LDateTime LDirectory::TsToDateTime(uint64_t timeStamp, bool convertToLocalTz)
{
	LDateTime dt;
	dt.SetTimeZone(0, false); // UTC
	dt.Set(timeStamp);

	LArray<LDstInfo> dst;
	if (convertToLocalTz &&
		LTimeZone::GetDaylightSavingsInfo(dst, dt))
	{
		// Convert to local using the timezone in effect at 'dt'
		LTimeZone::DstToLocal(dst, dt);
	}
	else
	{
		// Without knowing the timezone at 'dt' just leave it as UTC...
		// The caller will have to figure it out.
	}
	return dt;
}

/////////////////////////////////////////////////////////////////////////////////
//////////////////////////// File ///////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////
class LFilePrivate
{
public:
	int hFile = INVALID_HANDLE;
	char *Name = nullptr;
	bool Swap = false;
	int Status = true;
	int Attributes = 0;
	int ErrorCode = 0;
	bool warn = true;
	OsThreadId thread = 0;
	bool Locked = false;

	~LFilePrivate()
	{
		DeleteArray(Name);
	}

	void CheckThread()
	{
		if (!warn)
			return;
		auto curId = LCurrentThreadId();
		if (thread != curId)
		{
			LgiTrace("%s:%i - LFile out-of-thread access: %i -> %i\n", _FL, thread, curId);
			warn = false;
		}
	}
};

LFile::LFile(const char *Path, int Mode)
{
	d = new LFilePrivate;
	if (Path)
		Open(Path, Mode);
}

LFile::~LFile()
{
	if (d && ValidHandle(d->hFile))
	{
		Close();
	}
	DeleteObj(d);
}

OsFile LFile::Handle()
{
	return d->hFile;
}

int LFile::GetError()
{
	return d->ErrorCode;
}

bool LFile::Lock()
{
	if (!IsOpen())
	{
		d->ErrorCode = LErrorInvalidParam;
		d->Status = false;
		if (onErrorCb)
		{
			LError err(d->ErrorCode);
			onErrorCb(err);
		}
		return false;
	}

	struct flock fl = {};
	fl.l_type = F_WRLCK;
	fl.l_whence = SEEK_SET;
	fl.l_start = 0;
	fl.l_len = 0;

	if (fcntl(d->hFile, F_SETLK, &fl) != 0)
	{
		d->ErrorCode = errno;
		d->Status = false;
		if (onErrorCb)
		{
			LError err(d->ErrorCode);
			onErrorCb(err);
		}
		return false;
	}

	d->ErrorCode = 0;
	d->Status = true;
	d->Locked = true;
	return true;
}

bool LFile::Unlock()
{
	if (!IsOpen())
	{
		d->ErrorCode = LErrorInvalidParam;
		d->Status = false;
		if (onErrorCb)
		{
			LError err(d->ErrorCode);
			onErrorCb(err);
		}
		return false;
	}

	struct flock fl = {};
	fl.l_type = F_UNLCK;
	fl.l_whence = SEEK_SET;
	fl.l_start = 0;
	fl.l_len = 0;

	if (fcntl(d->hFile, F_SETLK, &fl) != 0)
	{
		d->ErrorCode = errno;
		d->Status = false;
		if (onErrorCb)
		{
			LError err(d->ErrorCode);
			onErrorCb(err);
		}
		return false;
	}

	d->ErrorCode = 0;
	d->Status = true;
	d->Locked = false;
	return true;
}

bool LFile::IsOpen()
{
	return d && ValidHandle(d->hFile);
}

#define DEBUG_OPEN_FILES 0

#if DEBUG_OPEN_FILES
LMutex Lck;
LArray<LFile *> OpenFiles;
#endif

int LFile::Open(const char *File, int Mode)
{
	int Status = false;

	if (File)
	{
		if (TestFlag(Mode, O_WRITE) ||
			TestFlag(Mode, O_READWRITE))
		{
			Mode |= O_CREAT;
		}

		Close();
		d->hFile = open(File, Mode
#ifdef O_LARGEFILE
						| O_LARGEFILE
#endif
						, S_IRUSR | S_IWUSR);
		if (ValidHandle(d->hFile))
		{
			d->Attributes = Mode;
			d->Name = new char[strlen(File) + 1];
			if (d->Name)
			{
				strcpy(d->Name, File);
			}
			Status = true;
			d->Status = true;
			d->thread = LCurrentThreadId();

#if DEBUG_OPEN_FILES
			if (Lck.Lock(_FL))
			{
				if (!OpenFiles.HasItem(this))
					OpenFiles.Add(this);
				Lck.Unlock();
			}
#endif
		}
		else
		{
			d->ErrorCode = errno;

#if DEBUG_OPEN_FILES
			if (Lck.Lock(_FL))
			{
				for (unsigned i = 0; i < OpenFiles.Length(); i++)
					printf("%i: %s\n", i, OpenFiles[i]->GetName());
				Lck.Unlock();
			}
#endif

			if (onErrorCb)
			{
				LError err(d->ErrorCode);
				onErrorCb(err);
			}
			else
			{
				printf("LFile::Open failed\n\topen(%s,%8.8x) = %i\n\terrno=%s (%s)\n",
					   File,
					   Mode,
					   d->hFile,
					   GetErrorName(d->ErrorCode),
					   GetErrorDesc(d->ErrorCode));
			}
		}
	}

	return Status;
}

int LFile::Close()
{
	if (ValidHandle(d->hFile))
	{
		close(d->hFile);
		d->hFile = INVALID_HANDLE;
		d->Locked = false;
		DeleteArray(d->Name);

#if DEBUG_OPEN_FILES
		if (Lck.Lock(_FL))
		{
			OpenFiles.Delete(this);
			Lck.Unlock();
		}
#endif
	}

	return true;
}

uint64_t LFile::GetModifiedTime()
{
	struct stat s;
	stat(d->Name, &s);
	return s.st_mtime;
}

bool LFile::SetModifiedTime(uint64_t dt)
{
	struct stat s;
	stat(d->Name, &s);

	struct timeval times[2] = {};
	times[0].tv_sec = s.st_atime;
	times[1].tv_sec = dt;

	int r = utimes(d->Name, times);

	return r == 0;
}

void LFile::SetThreadWarn(bool warn)
{
	d->warn = warn;
}

void LFile::ChangeThread()
{
	d->thread = LCurrentThreadId();
}

#define CHUNK 0xFFF0

ssize_t LFile::Read(void *Buffer, ssize_t Size, int Flags)
{
	ssize_t rd = 0;

	d->CheckThread();

	if (Buffer && Size > 0)
		rd = read(d->hFile, Buffer, Size);
	d->Status = rd == Size;

	return rd;
}

ssize_t LFile::Write(const void *Buffer, ssize_t Size, int Flags)
{
	ssize_t wr = 0;

	d->CheckThread();

	if (Buffer && Size > 0)
		wr = write(d->hFile, Buffer, Size);
	d->Status = wr == Size;

	return wr;
}

#ifdef LINUX
#define LINUX64 1
#endif

int64 LFile::Seek(int64 To, int Whence)
{
	d->CheckThread();

#if LINUX64
	return lseek64(d->hFile, To, Whence); // If this doesn't compile, switch off LINUX64
#else
	return lseek(d->hFile, To, Whence);
#endif
}

int64 LFile::SetPos(int64 Pos)
{
	d->CheckThread();

#if LINUX64
	int64 p = lseek64(d->hFile, Pos, SEEK_SET);
	if (p < 0)
	{
		int e = errno;
		printf("%s:%i - lseek64(" LPrintfHex64 ") failed (error %i: %s).\n",
			   __FILE__, __LINE__,
			   Pos, e, GetErrorName(e));
	}
	return p;
#else
	return lseek(d->hFile, Pos, SEEK_SET);
#endif
}

int64 LFile::GetPos()
{
	d->CheckThread();

#if LINUX64
	int64 p = lseek64(d->hFile, 0, SEEK_CUR);
	if (p < 0)
	{
		int e = errno;
		printf("%s:%i - lseek64 failed (error %i: %s).\n",
			   __FILE__, __LINE__,
			   e, GetErrorName(e));
	}
	return p;
#else
	return lseek(d->hFile, 0, SEEK_CUR);
#endif
}

int64 LFile::GetSize()
{
	d->CheckThread();

	int64 Here = GetPos();
#if LINUX64
	int64 Ret = lseek64(d->hFile, 0, SEEK_END);
#else
	int64 Ret = lseek(d->hFile, 0, SEEK_END);
#endif
	SetPos(Here);
	return Ret;
}

int64 LFile::SetSize(int64 Size)
{
	d->CheckThread();

	if (ValidHandle(d->hFile))
	{
		int64 Pos = GetPos();

		if (
#if LINUX64
			ftruncate64(d->hFile, Size)
#else
			ftruncate(d->hFile, Size)
#endif
		)
			LgiTrace("%s:%i - ftruncate64 failed: %i\n", _FL, d->ErrorCode = errno);
		else if (d->hFile)
			SetPos(Pos);
	}

	return GetSize();
}

bool LFile::Eof()
{
	return GetPos() >= GetSize();
}

ssize_t LFile::SwapRead(uchar *Buf, ssize_t Size)
{
	d->CheckThread();

	ssize_t i = 0;
	ssize_t r = 0;
	Buf = &Buf[Size - 1];
	while (Size--)
	{
		r = read(d->hFile, Buf--, 1);
		i += r;
	}
	return i;
}

ssize_t LFile::SwapWrite(uchar *Buf, ssize_t Size)
{
	d->CheckThread();

	ssize_t i = 0;
	ssize_t w = 0;
	Buf = &Buf[Size - 1];
	while (Size--)
	{
		w = write(d->hFile, Buf--, 1);
		i += w;
	}
	return i;
}

ssize_t LFile::ReadStr(char *Buf, ssize_t Size)
{
	d->CheckThread();

	ssize_t i = 0;
	ssize_t r = 0;
	if (Buf && Size > 0)
	{
		char c;

		Size--;

		do
		{
			r = read(d->hFile, &c, 1);
			if (Eof())
			{
				break;
			}

			*Buf++ = c;
			i++;

		} while (i < Size - 1 && c != '\n');

		*Buf = 0;
	}

	return i;
}

ssize_t LFile::WriteStr(char *Buf, ssize_t Size)
{
	d->CheckThread();

	ssize_t i = 0;
	ssize_t w;

	while (i <= Size)
	{
		w = write(d->hFile, Buf, 1);
		Buf++;
		i++;
		if (*Buf == '\n')
			break;
	}

	return i;
}

void LFile::SetStatus(bool s)
{
	d->Status = s;
}

bool LFile::GetStatus()
{
	return d->Status;
}

void LFile::SetSwap(bool s)
{
	d->Swap = s;
}

bool LFile::GetSwap()
{
	return d->Swap;
}

int LFile::GetOpenMode()
{
	return d->Attributes;
}

const char *LFile::GetName()
{
	return d->Name;
}

#define GFileOp(type)                                                                                   \
	LFile &LFile::operator>>(type &i)                                                                   \
	{                                                                                                   \
		d->Status |= ((d->Swap) ? SwapRead((uchar *)&i, sizeof(i)) : Read(&i, sizeof(i))) != sizeof(i); \
		return *this;                                                                                   \
	}
GFileOps();
#undef GFileOp

#define GFileOp(type)                                                                                     \
	LFile &LFile::operator<<(type i)                                                                      \
	{                                                                                                     \
		d->Status |= ((d->Swap) ? SwapWrite((uchar *)&i, sizeof(i)) : Write(&i, sizeof(i))) != sizeof(i); \
		return *this;                                                                                     \
	}
GFileOps();
#undef GFileOp

//////////////////////////////////////////////////////////////////////////////
bool LFile::Path::FixCase()
{
	LString Prev;
	bool Changed = false;

	// printf("FixCase '%s'\n", GetFull().Get());
	for (size_t i = 0; i < Length(); i++)
	{
		auto &Part = (*this)[i];
		auto Next = (Prev ? Prev : "") + Sep + Part;

		struct stat Info;
		auto r = lstat(Next, &Info);
		// printf("[%i] %s=%i\n", (int)i, Next.Get(), r);
		if (r)
		{
			LDirectory Dir;
			for (auto b = Dir.First(Prev); b; b = Dir.Next())
			{
				auto Name = Dir.GetName();
				if (!stricmp(Name, Part) && strcmp(Name, Part))
				{
					// Found alt case part..?
					// printf("Altcase: %s -> %s\n", part.Get(), name);
					Part = Name;
					Next = (Prev ? Prev : "") + Sep + Part;
					Changed = true;
				}
			}
		}

		Prev = Next;
	}

	return Changed;
}

