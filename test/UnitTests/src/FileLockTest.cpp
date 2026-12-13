#include "lgi/common/Lgi.h"
#include "lgi/common/File.h"
#include "UnitTests.h"

bool LFileLockTest::Run()
{
	wchar_t tempDir[MAX_PATH];
	wchar_t tempFile[MAX_PATH];
	auto len = GetTempPathW(MAX_PATH, tempDir);
	if (!len || len >= MAX_PATH || !GetTempFileNameW(tempDir, L"lgi", 0, tempFile))
		return FAIL(_FL, "Could not create temporary file.");

	auto test = [&]() -> bool
	{
		LAutoString path(WideToUtf8(tempFile));
		if (!path)
			return FAIL(_FL, "Could not convert temporary file path.");

		LFile a(path, O_READWRITE | O_SHARE);
		LFile b(path, O_READWRITE | O_SHARE);
		if (!a.IsOpen() || !b.IsOpen())
			return FAIL(_FL, "Could not open shared file handles.");

		if (!a.Lock())
			return FAIL(_FL, "Could not lock empty file.");
		if (b.Lock() || b.GetError() != ERROR_LOCK_VIOLATION)
			return FAIL(_FL, "Competing lock on empty file was not rejected.");
		if (!a.Unlock() || !b.Lock() || !b.Unlock())
			return FAIL(_FL, "Could not acquire and release lock after unlock.");

		if (a.Write("hello", 5) != 5)
			return FAIL(_FL, "Could not write test file.");
		if (!a.Lock())
			return FAIL(_FL, "Could not lock nonempty file.");
		if (b.Lock() || b.GetError() != ERROR_LOCK_VIOLATION)
			return FAIL(_FL, "Competing lock on nonempty file was not rejected.");
		a.Close();
		if (!b.Lock() || !b.Unlock())
			return FAIL(_FL, "Could not acquire lock after owner closed the file.");

		return true;
	};

	bool passed = test();
	if (!DeleteFileW(tempFile))
		return FAIL(_FL, "Could not delete temporary file.");
	return passed;
}
