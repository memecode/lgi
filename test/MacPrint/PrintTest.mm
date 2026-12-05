#include "lgi/common/Lgi.h"
#include "lgi/common/DisplayString.h"
#include "lgi/common/Json.h"
#include "../../src/mac/cocoa/PrintPrivate.h"

#include <cstdio>
#import <objc/runtime.h>

static NSString *TestOutputPath;
static bool CancelPanel;

@interface NSPrintPanel (LgiPrintTest)
- (NSInteger)lgiTestRunModalWithPrintInfo:(NSPrintInfo *)info;
@end

@implementation NSPrintPanel (LgiPrintTest)
- (NSInteger)lgiTestRunModalWithPrintInfo:(NSPrintInfo *)info
{
	if (CancelPanel)
		return NSModalResponseCancel;
	[info setPaperSize:NSMakeSize(400, 500)];
	[info setLeftMargin:0];
	[info setRightMargin:0];
	[info setTopMargin:0];
	[info setBottomMargin:0];
	[[info dictionary] setObject:NSPrintSaveJob forKey:NSPrintJobDisposition];
	[[info dictionary] setObject:[NSURL fileURLWithPath:TestOutputPath] forKey:NSPrintJobSavingURL];
	return NSModalResponseOK;
}
@end

class PrintTestContext : public LPrinter::Context
{
public:
	std::vector<int> Drawn;
	bool Fail = false;

	bool OnPrintPage(LPrintDC *dc, int page) override
	{
		Drawn.push_back(page);
		dc->Colour(page == 1 ? LColour(255, 0, 0) : LColour(0, 0, 255));
		dc->Rectangle(10, 10, 59, 59);
		LSysFont->Transparent(true);
		LDisplayString text(LSysFont, "Print test");
		text.Draw(dc, 80, 10);
		return !Fail;
	}
};

class AsyncPrintTestContext : public PrintTestContext
{
public:
	std::function<void(int)> Complete;
	LPrintPageRanges Ranges{"2,4"};
	bool ValidGeometry = false;

	void OnBeginPrint(LPrintDC *dc, std::function<void(int)> callback) override
	{
		LRect rect;
		ValidGeometry = dc->Handle() && dc->GetPrintableRect(rect) &&
			rect.X() > 0 && rect.Y() > 0 && dc->GetDpi() == LPoint(72, 72);
		Complete = callback;
	}

	LPrintPageRanges *GetPageRanges() override { return &Ranges; }
};

static bool CheckPage(CGPDFPageRef page, bool red)
{
	CGRect box = CGPDFPageGetBoxRect(page, kCGPDFMediaBox);
	size_t width = (size_t)box.size.width, height = (size_t)box.size.height;
	if (width != 400 || height != 500)
		return false;
	std::vector<unsigned char> pixels(width * height * 4, 255);
	CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
	CGContextRef context = CGBitmapContextCreate(pixels.data(), width, height, 8,
		width * 4, space, kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
	CGColorSpaceRelease(space);
	if (!context)
		return false;
	CGContextDrawPDFPage(context, page);
	CGContextRelease(context);

	size_t count = 0, sumY = 0, textPixels = 0;
	for (size_t y = 0; y < height; ++y)
		for (size_t x = 0; x < width; ++x)
		{
			auto p = &pixels[(y * width + x) * 4];
			if (x >= 80 && x < 200 && y < 80 && p[0] < 100 && p[1] < 100 && p[2] < 100)
				++textPixels;
			if ((red ? p[0] : p[2]) > 200 && p[1] < 40 && (red ? p[2] : p[0]) < 40)
			{
				++count;
				sumY += y;
			}
		}
	if (count < 1000 || sumY / count >= height / 2 || textPixels < 10)
	{
		std::fprintf(stderr, "Unexpected page pixels: count=%zu meanY=%zu text=%zu\n",
			count, count ? sumY / count : 0, textPixels);
		return false;
	}
	return true;
}

int main(int argc, const char **argv)
{
	@autoreleasepool
	{
		OsAppArguments args(argc, argv);
		LApp app(args, "Lgi Mac Print Test");
		if (!app)
			return 1;

		LMacPrintJob job;
		job.Info = [[NSPrintInfo sharedPrintInfo] copy];
		[job.Info setPaperSize:NSMakeSize(400, 500)];
		[job.Info setLeftMargin:0];
		[job.Info setRightMargin:0];
		[job.Info setTopMargin:0];
		[job.Info setBottomMargin:0];
		NSString *path = [NSTemporaryDirectory() stringByAppendingPathComponent:
			[[NSUUID UUID].UUIDString stringByAppendingPathExtension:@"pdf"]];
		[[job.Info dictionary] setObject:NSPrintSaveJob forKey:NSPrintJobDisposition];
		[[job.Info dictionary] setObject:[NSURL fileURLWithPath:path] forKey:NSPrintJobSavingURL];
		[[job.Info dictionary] setObject:@YES forKey:NSPrintAllPages];

		CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
		job.LayoutContext = CGBitmapContextCreate(nullptr, 1, 1, 8, 0, space, kCGImageAlphaPremultipliedLast);
		CGColorSpaceRelease(space);
		if (!job.LayoutContext)
			return 2;
		LPrintDcParams params;
		params.Ctx = job.LayoutContext;
		params.Width = 400;
		params.Height = 500;
		job.DC.reset(new LPrintDC(&params, "Test"));
		PrintTestContext context;
		job.Events = &context;
		job.Pages = {1, 3};
		LRect bounds;
		if (!job.DC->GetPrintableRect(bounds) || bounds.X() != 400 ||
			bounds.Y() != 500 || job.DC->GetDpi() != LPoint(72, 72))
			return 3;

		LgiPrintView *view = [[LgiPrintView alloc] initWithJob:&job size:NSMakeSize(400, 500)];
		NSPrintOperation *operation = [NSPrintOperation printOperationWithView:view printInfo:job.Info];
		[operation setShowsPrintPanel:NO];
		[operation setShowsProgressPanel:NO];
		BOOL success = [operation runOperation];
		[view release];

		CGPDFDocumentRef pdf = CGPDFDocumentCreateWithURL((CFURLRef)[NSURL fileURLWithPath:path]);
		bool valid = success && !job.Failed && context.Drawn == job.Pages &&
			pdf && CGPDFDocumentGetNumberOfPages(pdf) == 2 &&
			CheckPage(CGPDFDocumentGetPage(pdf, 1), true) &&
			CheckPage(CGPDFDocumentGetPage(pdf, 2), false);
		if (pdf)
			CGPDFDocumentRelease(pdf);
		[[NSFileManager defaultManager] removeItemAtPath:path error:nil];
		if (!valid)
		{
			std::fprintf(stderr, "Print operation failed: success=%d failed=%d pages=%zu pdf=%d\n",
				success, job.Failed, context.Drawn.size(), pdf != nullptr);
			return 4;
		}

		Method panel = class_getInstanceMethod([NSPrintPanel class], @selector(runModalWithPrintInfo:));
		Method testPanel = class_getInstanceMethod([NSPrintPanel class], @selector(lgiTestRunModalWithPrintInfo:));
		method_exchangeImplementations(panel, testPanel);
		TestOutputPath = [NSTemporaryDirectory() stringByAppendingPathComponent:
			[[NSUUID UUID].UUIDString stringByAppendingPathExtension:@"pdf"]];
		LPrinter printer;
		AsyncPrintTestContext async;
		int status = -99;
		printer.Print(&async, [&](int result) { status = result; }, "Async test", 3);
		if (!async.Complete || !async.ValidGeometry || status != -99)
			return 5;
		async.Complete(4);
		pdf = CGPDFDocumentCreateWithURL((CFURLRef)[NSURL fileURLWithPath:TestOutputPath]);
		valid = status == 3 && async.Drawn == std::vector<int>{1} && pdf &&
			CGPDFDocumentGetNumberOfPages(pdf) == 1 &&
			CheckPage(CGPDFDocumentGetPage(pdf, 1), true);
		if (pdf)
			CGPDFDocumentRelease(pdf);
		[[NSFileManager defaultManager] removeItemAtPath:TestOutputPath error:nil];
		if (!valid)
			return 6;

		LString settings, restoredSettings;
		LPrinter restored;
		if (!printer.Serialize(settings, true) || !restored.Serialize(settings, false) ||
			!restored.Serialize(restoredSettings, true))
			return 11;
		LJson before(settings), after(restoredSettings);
		if (before.Get("printer") != after.Get("printer") ||
			before.Get("orientation") != after.Get("orientation") ||
			before.Get("paperWidth") != after.Get("paperWidth") ||
			before.Get("paperHeight") != after.Get("paperHeight"))
			return 12;

		async.Fail = true;
		async.Drawn.clear();
		status = -99;
		printer.Print(&async, [&](int result) { status = result; }, "Failure test");
		async.Complete(2);
		if (status != LPrinter::Context::OnBeginPrintError || printer.GetErrorMsg().IsEmpty() ||
			async.Drawn != std::vector<int>{1})
			return 7;
		if ([[NSFileManager defaultManager] fileExistsAtPath:TestOutputPath])
		{
			std::fprintf(stderr, "Failed page was still saved.\n");
			[[NSFileManager defaultManager] removeItemAtPath:TestOutputPath error:nil];
			return 10;
		}
		[[NSFileManager defaultManager] removeItemAtPath:TestOutputPath error:nil];

		CancelPanel = true;
		status = -99;
		printer.Print(&async, [&](int result) { status = result; });
		method_exchangeImplementations(panel, testPanel);
		if (status != LPrinter::Context::OnBeginPrintCancel)
			return 8;
		status = -99;
		printer.Print(nullptr, [&](int result) { status = result; });
		if (status != LPrinter::Context::OnBeginPrintError || printer.GetErrorMsg().IsEmpty())
			return 9;
		std::puts("macOS print PDF test passed");
	}
	return 0;
}
