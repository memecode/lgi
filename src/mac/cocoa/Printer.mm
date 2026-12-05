#include "lgi/common/Lgi.h"
#include "lgi/common/List.h"
#include "lgi/common/Button.h"
#include "lgi/common/Printer.h"
#include "lgi/common/Json.h"
#include "PrintPrivate.h"

#include <algorithm>
#include <cmath>

#import <Cocoa/Cocoa.h>

////////////////////////////////////////////////////////////////////
class LPrinterPrivate
{
public:
	LString Printer;
	LString JobName;
	LString Err;
	NSPrintInfo *PrintInfo = nil;
	
	LPrinterPrivate()
	{
		PrintInfo = [[NSPrintInfo sharedPrintInfo] copy];
	}
	
	~LPrinterPrivate()
	{
		if (PrintInfo)
			[PrintInfo release];
	}
};

@implementation LgiPrintView
- (id)initWithJob:(LMacPrintJob *)printJob size:(NSSize)size
{
	self = [super initWithFrame:NSMakeRect(0, 0, size.width, size.height)];
	if (self)
		job = printJob;
	return self;
}

- (BOOL)knowsPageRange:(NSRangePointer)range
{
	*range = NSMakeRange(1, job->Pages.size());
	return YES;
}

- (NSRect)rectForPage:(NSInteger)page
{
	// Each page is rendered into the same view bounds using currentPage.
	return [self bounds];
}

- (void)drawRect:(NSRect)dirtyRect
{
	NSInteger page = [[NSPrintOperation currentOperation] currentPage];
	CGContextRef context = [[NSGraphicsContext currentContext] CGContext];
	if (!context || page < 1 || (size_t)page > job->Pages.size())
	{
		job->Failed = true;
		[[[NSPrintOperation currentOperation] printInfo] setJobDisposition:NSPrintCancelJob];
		return;
	}

	CGContextSaveGState(context);
	CGContextTranslateCTM(context, 0, [self bounds].size.height);
	CGContextScaleCTM(context, 1, -1);
	job->DC->SetPrintContext(context);
	if (!job->Events->OnPrintPage(job->DC.get(), job->Pages[page - 1]))
	{
		job->Failed = true;
		[[[NSPrintOperation currentOperation] printInfo] setJobDisposition:NSPrintCancelJob];
	}
	job->DC->SetPrintContext(job->LayoutContext);
	CGContextRestoreGState(context);
}
@end

////////////////////////////////////////////////////////////////////
LPrinter::LPrinter()
{
	d = new LPrinterPrivate;
}

LPrinter::~LPrinter()
{
	DeleteObj(d);
}

bool LPrinter::Browse(LView *Parent, PageOrientation Po)
{
	d->Err.Empty();
	if (![NSThread isMainThread])
	{
		d->Err = "The print panel must be opened on the main thread.";
		LgiTrace("%s\n", d->Err.Get());
		return false;
	}
	NSPrintInfo *info = [d->PrintInfo copy];
	if (Po == PoLandscape)
		[info setOrientation:NSPaperOrientationLandscape];
	else if (Po == PoPortrait)
		[info setOrientation:NSPaperOrientationPortrait];
	
	NSPrintPanel *panel = [NSPrintPanel printPanel];
	NSInteger result = [panel runModalWithPrintInfo:info];
	if (result == NSModalResponseOK)
	{
		[d->PrintInfo release];
		d->PrintInfo = info;
		if (auto p = [info printer])
			d->Printer = [[p name] UTF8String];
		return true;
	}
	
	[info release];
	return false;
}

bool LPrinter::Serialize(LString &Str, bool Write)
{
	if (Write)
	{
		LJson j;
		j.Set("printer", d->Printer);
		if (d->PrintInfo)
		{
			if (!d->JobName.IsEmpty())
				j.Set("jobName", d->JobName);

			NSPaperOrientation orient = [d->PrintInfo orientation];
			const char *orientName = "default";
			if (orient == NSPaperOrientationLandscape)
				orientName = "landscape";
			else if (orient == NSPaperOrientationPortrait)
				orientName = "portrait";
			j.Set("orientation", orientName);

			NSSize paper = [d->PrintInfo paperSize];
			j.Set("paperWidth", (int64_t)paper.width);
			j.Set("paperHeight", (int64_t)paper.height);
			j.Set("scalingFactor", [d->PrintInfo scalingFactor]);
			NSNumber *copies = [[d->PrintInfo dictionary] objectForKey:NSPrintCopies];
			if (copies)
				j.Set("copies", (int64_t)[copies integerValue]);
		}
		Str = j.GetJson();
		return true;
	}
	else
	{
		LJson j(Str);
		d->Printer = j.Get("printer");
		LString orient = j.Get("orientation");
		if (orient == "landscape")
			[d->PrintInfo setOrientation:NSPaperOrientationLandscape];
		else if (orient == "portrait")
			[d->PrintInfo setOrientation:NSPaperOrientationPortrait];

		LString jobName = j.Get("jobName");
		if (!jobName.IsEmpty())
			d->JobName = jobName;

		LString w = j.Get("paperWidth");
		if (!w.IsEmpty())
			[d->PrintInfo setPaperSize:NSMakeSize(w.Float(), j.Get("paperHeight").Float())];

		LString copies = j.Get("copies");
		if (!copies.IsEmpty())
			[[d->PrintInfo dictionary] setObject:[NSNumber numberWithInteger:(NSInteger)copies.Int()] forKey:NSPrintCopies];

		LString scale = j.Get("scalingFactor");
		if (!scale.IsEmpty())
			[d->PrintInfo setScalingFactor:scale.Float()];

		if (!d->Printer.IsEmpty())
		{
			NSPrinter *printer = [NSPrinter printerWithName:[NSString stringWithUTF8String:d->Printer.Get()]];
			if (!printer)
			{
				d->Err.Printf("Printer '%s' is not available.", d->Printer.Get());
				LgiTrace("%s\n", d->Err.Get());
				return false;
			}
			[d->PrintInfo setPrinter:printer];
		}
		return true;
	}
}

LString LPrinter::GetErrorMsg()
{
	return d->Err;
}

void LPrinter::Print(
		/// The event callback for pagination and printing of pages
		Context *Events,
		/// The status callback
		std::function<void(int)> callback,
		/// [Optional] The name of the print job
		const char *PrintJobName,
		/// [Optional] The maximum number of pages to print
		int Pages,
		/// [Optional] The parent window for the printer selection dialog
		LView *Parent
		)
{
	d->Err.Empty();
	if (![NSThread isMainThread])
	{
		d->Err = "Printing must start on the main thread.";
		LgiTrace("%s\n", d->Err.Get());
		if (callback)
			callback(Context::OnBeginPrintError);
		return;
	}
	if (!Events)
	{
		d->Err = "Missing print context.";
		LgiTrace("%s\n", d->Err.Get());
		if (callback)
			callback(Context::OnBeginPrintError);
		return;
	}

	auto job = std::make_shared<LMacPrintJob>();
	job->Info = [d->PrintInfo copy];
	job->Events = Events;
	NSPrintInfo *info = job->Info;
	if (PrintJobName && *PrintJobName)
		d->JobName = PrintJobName;
	
	switch (Events->GetOrientation())
	{
		case PoPortrait:
			[info setOrientation:NSPaperOrientationPortrait];
			break;
		case PoLandscape:
			[info setOrientation:NSPaperOrientationLandscape];
			break;
		default:
			break;
	}

	NSPrintPanel *panel = [NSPrintPanel printPanel];
	[panel setOptions:([panel options] | NSPrintPanelShowsPaperSize |
		NSPrintPanelShowsOrientation | NSPrintPanelShowsScaling) & ~NSPrintPanelShowsPageRange];
	if ([panel runModalWithPrintInfo:info] != NSModalResponseOK)
	{
		if (callback)
			callback(Context::OnBeginPrintCancel);
		return;
	}

	NSSize paper = [info paperSize];
	NSRect imageable = [info imageablePageBounds];
	if (std::isfinite(imageable.origin.x) && std::isfinite(imageable.origin.y) &&
		std::isfinite(imageable.size.width) && std::isfinite(imageable.size.height) &&
		imageable.size.width > 0 && imageable.size.height > 0)
	{
		[info setLeftMargin:std::max((double)[info leftMargin], (double)imageable.origin.x)];
		[info setRightMargin:std::max((double)[info rightMargin], (double)(paper.width - NSMaxX(imageable)))];
		[info setTopMargin:std::max((double)[info topMargin], (double)(paper.height - NSMaxY(imageable)))];
		[info setBottomMargin:std::max((double)[info bottomMargin], (double)imageable.origin.y)];
	}
	double width = std::floor(paper.width - [info leftMargin] - [info rightMargin]);
	double height = std::floor(paper.height - [info topMargin] - [info bottomMargin]);
	if (!std::isfinite(width) || !std::isfinite(height) ||
		width < 1 || height < 1 || width > INT_MAX || height > INT_MAX)
	{
		d->Err = "Invalid printable page dimensions.";
		LgiTrace("%s\n", d->Err.Get());
		if (callback)
			callback(Context::OnBeginPrintError);
		return;
	}

	CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
	if (space)
	{
		job->LayoutContext = CGBitmapContextCreate(nullptr, 1, 1, 8, 0, space, kCGImageAlphaPremultipliedLast);
		CGColorSpaceRelease(space);
	}
	if (!job->LayoutContext)
	{
		d->Err = "Unable to create the print layout context.";
		LgiTrace("%s\n", d->Err.Get());
		if (callback)
			callback(Context::OnBeginPrintError);
		return;
	}
	[d->PrintInfo release];
	d->PrintInfo = [info copy];
	if (auto printer = [info printer])
		d->Printer = [[printer name] UTF8String];
	LPrintDcParams params;
	params.Ctx = job->LayoutContext;
	params.Width = (int)width;
	params.Height = (int)height;
	job->DC.reset(new LPrintDC(&params, d->JobName, d->Printer));
	job->DC->SetPrintContext(job->LayoutContext);

	Events->OnBeginPrint(job->DC.get(),
		[this, job, callback, Pages](int JobPages)
		{
			if (![NSThread isMainThread])
			{
				d->Err = "Print pagination must finish on the main thread.";
				LgiTrace("%s\n", d->Err.Get());
				if (callback)
					callback(Context::OnBeginPrintError);
				return;
			}
			if (JobPages <= LPrinter::Context::OnBeginPrintCancel)
			{
				if (JobPages < Context::OnBeginPrintCancel)
				{
					d->Err = "Print pagination failed.";
					LgiTrace("%s\n", d->Err.Get());
				}
				if (callback)
					callback(JobPages);
				return;
			}
		
			int PageCount = (Pages > 0) ? std::min(JobPages, Pages) : JobPages;
			auto *Ranges = job->Events->GetPageRanges();
			for (int i = 0; i < PageCount; ++i)
			{
				if (Ranges && !Ranges->InRanges(i + 1))
					continue;
				job->Pages.push_back(i);
			}
			if (job->Pages.empty())
			{
				d->Err = "No pages selected for printing.";
				LgiTrace("%s\n", d->Err.Get());
				if (callback)
					callback(Context::OnBeginPrintError);
				return;
			}

			[[job->Info dictionary] setObject:@YES forKey:NSPrintAllPages];
			NSSize size = NSMakeSize(job->DC->X(), job->DC->Y());
			LgiPrintView *view = [[LgiPrintView alloc] initWithJob:job.get() size:size];
			NSPrintOperation *operation = [NSPrintOperation printOperationWithView:view printInfo:job->Info];
			[operation setShowsPrintPanel:NO];
			[operation setJobTitle:[NSString stringWithUTF8String:
				d->JobName.IsEmpty() ? "Lgi Print Job" : d->JobName.Get()]];
			BOOL success = [operation runOperation];
			[view release];
			if (!success || job->Failed)
			{
				d->Err = job->Failed ? "Failed to render a print page." : "The print operation failed or was cancelled.";
				LgiTrace("%s\n", d->Err.Get());
				JobPages = Context::OnBeginPrintError;
			}
			else
				JobPages = PageCount;

			if (callback)
				callback(JobPages);
		});
}
