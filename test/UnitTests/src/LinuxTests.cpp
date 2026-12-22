#include "lgi/common/Lgi.h"
#include "UnitTests.h"

#include <unistd.h>

bool LPrepareDesktopExec(const char *command, const char *file, bool isUrl,
	LString::Array &arguments, LError *error);
bool LLaunchDesktopApp(const char *command, const char *file, bool isUrl,
	const char *dir, LError *error);

static bool TestVirtualViewClip()
{
	struct PaintView : LView
	{
		LColour colour;
		PaintView(LColour c, LRect pos) : colour(c) { SetPos(pos); }
		void OnPaint(LSurface *dc) override
		{
			dc->Colour(colour);
			dc->Rectangle();
		}
		void Paint(LSurface *dc) { _Paint(dc); }
	};

	auto surface = Gtk::cairo_image_surface_create(Gtk::CAIRO_FORMAT_ARGB32, 120, 100);
	auto context = Gtk::cairo_create(surface);
	bool ok = false;
	{
		LScreenDC dc(context, 120, 100);
		PaintView root(LColour(0, 0, 255), LRect(0, 0, 119, 99));
		auto parent = new PaintView(LColour(0, 255, 0), LRect(10, 10, 49, 49));
		auto child = new PaintView(LColour(255, 0, 0), LRect(5, 5, 84, 84));
		auto sibling = new PaintView(LColour(255, 255, 0), LRect(70, 10, 89, 29));
		if (parent->Attach(&root) && child->Attach(parent) && sibling->Attach(&root))
		{
			root.Paint(&dc);
			Gtk::cairo_surface_flush(surface);
			auto pixels = Gtk::cairo_image_surface_get_data(surface);
			auto stride = Gtk::cairo_image_surface_get_stride(surface);
			auto pixel = [pixels, stride](int x, int y)
			{
				return *(uint32_t *)(pixels + y * stride + x * 4);
			};
			ok = pixel(20, 20) == 0xffff0000 &&
				 pixel(55, 20) == 0xff0000ff &&
				 pixel(20, 55) == 0xff0000ff &&
				 pixel(75, 15) == 0xffffff00;
		}
	}
	Gtk::cairo_destroy(context);
	Gtk::cairo_surface_destroy(surface);
	return ok;
}

static bool TestNonClientClip()
{
	struct PaintView : LView
	{
		LColour colour;
		bool Trim = false;
		PaintView(LColour c, LRect pos) : colour(c) { SetPos(pos); }
		void OnNcPaint(LSurface *dc, LRect &r) override
		{
			LView::OnNcPaint(dc, r);
			if (Trim)
				r.x2 -= 15; // Reserve a scroll bar strip, like LLayout
		}
		void OnPaint(LSurface *dc) override
		{
			dc->Colour(colour);
			dc->Rectangle();
		}
		void Paint(LSurface *dc) { _Paint(dc); }
	};

	auto surface = Gtk::cairo_image_surface_create(Gtk::CAIRO_FORMAT_ARGB32, 120, 100);
	auto context = Gtk::cairo_create(surface);
	bool ok = false;
	{
		// A top level view reserving a scroll bar strip in its
		// non-client area must still paint the strip.
		LScreenDC dc(context, 100, 50);
		PaintView root(LColour(0, 0, 255), LRect(0, 0, 99, 49));
		root.Trim = true;
		auto bar = new PaintView(LColour(255, 0, 0), LRect(85, 0, 99, 49));
		if (bar->Attach(&root))
		{
			root.Paint(&dc);
			Gtk::cairo_surface_flush(surface);
			auto pixels = Gtk::cairo_image_surface_get_data(surface);
			auto stride = Gtk::cairo_image_surface_get_stride(surface);
			auto pixel = [pixels, stride](int x, int y)
			{
				return *(uint32_t *)(pixels + y * stride + x * 4);
			};
			ok = pixel(50, 20) == 0xff0000ff && // Blue client area
				 pixel(90, 20) == 0xffff0000;  // Red scroll bar strip
		}
	}
	{
		// Same, with the view painted as a child in window coordinates.
		LScreenDC dc(context, 120, 100);
		PaintView root(LColour(0, 0, 255), LRect(0, 0, 119, 99));
		auto parent = new PaintView(LColour(0, 255, 0), LRect(10, 10, 59, 59));
		parent->Trim = true;
		auto bar = new PaintView(LColour(255, 0, 0), LRect(35, 0, 49, 49));
		if (parent->Attach(&root) && bar->Attach(parent))
		{
			root.Paint(&dc);
			Gtk::cairo_surface_flush(surface);
			auto pixels = Gtk::cairo_image_surface_get_data(surface);
			auto stride = Gtk::cairo_image_surface_get_stride(surface);
			auto pixel = [pixels, stride](int x, int y)
			{
				return *(uint32_t *)(pixels + y * stride + x * 4);
			};
			ok &= pixel(20, 20) == 0xff00ff00 && // Green client area
				  pixel(50, 20) == 0xffff0000;   // Red scroll bar strip
		}
	}
	Gtk::cairo_destroy(context);
	Gtk::cairo_surface_destroy(surface);
	return ok;
}

bool LinuxTests::Run()
{
	if (!TestVirtualViewClip())
		return FAIL(_FL, "Child views must be clipped to their parent.");

	if (!TestNonClientClip())
		return FAIL(_FL, "Children in the non-client area (e.g. scroll bars) must not be clipped away.");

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