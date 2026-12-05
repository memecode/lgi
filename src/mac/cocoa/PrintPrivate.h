#pragma once

#include "lgi/common/Printer.h"
#include <memory>
#include <vector>
#import <Cocoa/Cocoa.h>

struct LMacPrintJob
{
	NSPrintInfo *Info = nil;
	CGContextRef LayoutContext = nullptr;
	std::unique_ptr<LPrintDC> DC;
	LPrinter::Context *Events = nullptr;
	std::vector<int> Pages;
	bool Failed = false;

	~LMacPrintJob()
	{
		DC.reset();
		if (LayoutContext)
			CGContextRelease(LayoutContext);
		[Info release];
	}
};

@interface LgiPrintView : NSView
{
	LMacPrintJob *job;
}
- (id)initWithJob:(LMacPrintJob *)printJob size:(NSSize)size;
@end
