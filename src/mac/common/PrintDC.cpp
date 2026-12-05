#include "lgi/common/Lgi.h"

class LPrintDCPrivate
{
public:
	int x = 0, y = 0;
};

LPrintDC::LPrintDC(void *Handle, const char *PrintJobName, const char *PrinterName) :
	LScreenDC((LPrintDcParams*)Handle)
{
	d = new LPrintDCPrivate;
	#if LGI_COCOA
	if (auto params = static_cast<LPrintDcParams*>(Handle))
	{
		d->x = params->Width;
		d->y = params->Height;
	}
	#endif
}

LPrintDC::~LPrintDC()
{
	DeleteObj(d);
}

int LPrintDC::X()
{
	return d->x;
}

int LPrintDC::Y()
{
	return d->y;
}

int LPrintDC::GetBits()
{
	return 24;
}

LPoint LPrintDC::GetDpi()
{
	return LPoint(72, 72);
}

const char *LPrintDC::GetOutputFileName()
{
	return nullptr;
}
