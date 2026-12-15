#include "lgi/common/Lgi.h"
#include "UnitTests.h"

#include <unistd.h>

bool LPrepareDesktopExec(const char *command, const char *file, bool isUrl,
	LString::Array &arguments, LError *error);
bool LLaunchDesktopApp(const char *command, const char *file, bool isUrl,
	const char *dir, LError *error);

bool LinuxTests::Run()
{
	const char *path = "/tmp/a b%#'\";\xc3\xa9.pdf";
	LString::Array args;
	LError error;
	if (!LPrepareDesktopExec("viewer --title 'two words' %u", path, false, args, &error) ||
		args.Length() != 4 ||
		!args[1].Equals("--title") || !args[2].Equals("two words") ||
		!args[3].Equals("file:///tmp/a%20b%25%23'%22%3B%C3%A9.pdf"))
		return FAIL(_FL, "Desktop URL argument must encode the original file path.");

	args.Length(0);
	if (!LPrepareDesktopExec("viewer \"\" %f %F %% %u", path, false, args, &error) ||
		args.Length() != 6 || !args[1].Get() || *args[1].Get() ||
		!args[2].Equals(path) || !args[3].Equals(path) || !args[4].Equals("%") ||
		!args[5].Equals("file:///tmp/a%20b%25%23'%22%3B%C3%A9.pdf"))
		return FAIL(_FL, "Desktop arguments must preserve paths and quoted empty arguments.");

	args.Length(0);
	const char *url = "https://example.test/a%20b?q=one&x=two#part";
	LString expected = LString("--open=") + url;
	if (!LPrepareDesktopExec("viewer --open=%U", url, true, args, &error) ||
		args.Length() != 2 || !args[1].Equals(expected))
		return FAIL(_FL, "Desktop URL arguments must be passed unchanged.");

	args.Length(0);
	if (!LPrepareDesktopExec("viewer --option", path, false, args, &error) ||
		args.Length() != 3 || !args[2].Equals(path))
		return FAIL(_FL, "Desktop commands without a field code must receive the file.");

	args.Length(0);
	if (LPrepareDesktopExec("viewer 'unterminated", path, false, args, &error) || !error)
		return FAIL(_FL, "Invalid desktop commands must report an error.");

	char tempDir[] = "/tmp/lgi-launch-test-XXXXXX";
	if (!mkdtemp(tempDir))
		return FAIL(_FL, "Could not create launch test directory.");
	LString target = LString(tempDir) + "/a b%#'\";$()\xc3\xa9";
	bool launched = LLaunchDesktopApp("touch %f", target, false, tempDir, &error);
	for (int i = 0; launched && i < 200 && !LFileExists(target); i++)
		LSleep(10);
	bool created = LFileExists(target);
	if (created)
		unlink(target);

	LString output = LString(tempDir) + "/uri";
	LString command = LString("/bin/sh -c 'printf \"%%s\" \"$1\" > \"$2\"' helper %u ") + output;
	bool uriLaunched = LLaunchDesktopApp(command, path, false, tempDir, &error);
	LString received;
	for (int i = 0; uriLaunched && i < 200; i++)
	{
		if (LFileExists(output))
		{
			received = LReadFile(output);
			if (received)
				break;
		}
		LSleep(10);
	}
	bool uriCorrect = received.Equals("file:///tmp/a%20b%25%23'%22%3B%C3%A9.pdf");
	if (LFileExists(output))
		unlink(output);
	rmdir(tempDir);
	if (!launched || !created || !uriLaunched || !uriCorrect)
		return FAIL(_FL, "Desktop launch must pass the correct path or URI to the process.");

	error.Empty();
	if (LLaunchDesktopApp("/nonexistent/lgi-launch-test %f", path, false, nullptr, &error) || !error)
		return FAIL(_FL, "Desktop launch failures must be reported.");

	return true;
}