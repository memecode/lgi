/// \file
/// \author Matthew Allen
#include <stdio.h>
#include <math.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <new>

#include "lgi/common/Lgi.h"

namespace
{
class QuartzVectorContext : public LSurfaceVector
{
	CGContextRef Context = nullptr;
	CGPathRef SavedPath = nullptr;

	static CGPathRef CopyPath(CGContextRef context)
	{
		CGPathRef path = CGContextCopyPath(context);
		return path ? path : CGPathCreateMutable();
	}

	void SetColour(LColour colour)
	{
		CGContextSetRGBFillColor(Context, colour.r() / 255.0, colour.g() / 255.0,
			colour.b() / 255.0, colour.a() / 255.0);
		CGContextSetRGBStrokeColor(Context, colour.r() / 255.0, colour.g() / 255.0,
			colour.b() / 255.0, colour.a() / 255.0);
	}

	void DrawPreservingPath(CGPathDrawingMode mode)
	{
		CGPathRef path = CopyPath(Context);
		if (!path)
			return;
		CGContextDrawPath(Context, mode);
		CGContextBeginPath(Context);
		CGContextAddPath(Context, path);
		CGPathRelease(path);
	}

public:
	explicit QuartzVectorContext(CGContextRef context)
	{
		if (!context)
			return;
		SavedPath = CopyPath(context);
		if (!SavedPath)
			return;

		Context = CGContextRetain(context);
		CGContextSaveGState(Context);
		CGContextBeginPath(Context);
		CGContextSetBlendMode(Context, kCGBlendModeNormal);
		CGContextSetLineCap(Context, kCGLineCapButt);
		CGContextSetLineJoin(Context, kCGLineJoinMiter);
		CGContextSetMiterLimit(Context, 10.0);
		CGContextSetShouldAntialias(Context, true);
	}

	~QuartzVectorContext() override
	{
		if (Context)
		{
			CGContextRestoreGState(Context);
			CGContextBeginPath(Context);
			CGContextAddPath(Context, SavedPath);
			CGContextRelease(Context);
		}
		if (SavedPath)
			CGPathRelease(SavedPath);
	}

	bool IsValid() const override { return Context != nullptr; }
	void MoveTo(float x, float y) override { CGContextMoveToPoint(Context, x, y); }
	void LineTo(float x, float y) override { CGContextAddLineToPoint(Context, x, y); }
	void CubicTo(float x1, float y1, float x2, float y2, float x, float y) override
	{
		CGContextAddCurveToPoint(Context, x1, y1, x2, y2, x, y);
	}
	void ArcTo(float rx, float ry, float rotation, bool largeArc, bool sweep, float x, float y) override
	{
		CGFloat startX = 0, startY = 0;
		if (CGContextIsPathEmpty(Context))
			CGContextMoveToPoint(Context, startX, startY);
		else
		{
			CGPathRef path = CopyPath(Context);
			CGPoint point = CGPathGetCurrentPoint(path);
			startX = point.x;
			startY = point.y;
			CGPathRelease(path);
		}
		if (startX == x && startY == y)
			return;

		double radiusX = std::fabs((double)rx), radiusY = std::fabs((double)ry);
		if (radiusX == 0 || radiusY == 0)
		{
			CGContextAddLineToPoint(Context, x, y);
			return;
		}

		double angle = std::fmod((double)rotation, 360.0) * LGI_PI / 180.0;
		double cosine = std::cos(angle), sine = std::sin(angle);
		double halfX = (startX - x) / 2, halfY = (startY - y) / 2;
		double localX = cosine * halfX + sine * halfY;
		double localY = -sine * halfX + cosine * halfY;
		double scale = std::hypot(localX / radiusX, localY / radiusY);
		if (scale > 1)
		{
			radiusX *= scale;
			radiusY *= scale;
		}
		double normalX = localX / radiusX, normalY = localY / radiusY;
		double distance = normalX * normalX + normalY * normalY;
		double factor = std::sqrt(std::max(0.0, (1 - distance) / distance));
		if (largeArc == sweep)
			factor = -factor;
		double centerX = factor * radiusX * normalY;
		double centerY = -factor * radiusY * normalX;
		double center = cosine * centerX - sine * centerY + (startX + x) / 2;
		double centerYWorld = sine * centerX + cosine * centerY + (startY + y) / 2;
		double startAngle = std::atan2((localY - centerY) / radiusY, (localX - centerX) / radiusX);
		double endAngle = std::atan2((-localY - centerY) / radiusY, (-localX - centerX) / radiusX);
		double delta = endAngle - startAngle;
		if (sweep)
		{
			while (delta < 0)
				delta += 2 * LGI_PI;
		}
		else
		{
			while (delta > 0)
				delta -= 2 * LGI_PI;
		}

		auto Point = [&](double theta, double &px, double &py)
		{
			px = center + cosine * radiusX * std::cos(theta) - sine * radiusY * std::sin(theta);
			py = centerYWorld + sine * radiusX * std::cos(theta) + cosine * radiusY * std::sin(theta);
		};
		int segments = (int)std::ceil(std::fabs(delta) / (LGI_PI / 2));
		double step = delta / segments;
		for (int i = 0; i < segments; i++)
		{
			double theta1 = startAngle + i * step, theta2 = theta1 + step;
			double alpha = 4.0 / 3.0 * std::tan(step / 4.0);
			double p0x, p0y, p3x, p3y;
			Point(theta1, p0x, p0y);
			Point(theta2, p3x, p3y);
			double d0x = -cosine * radiusX * std::sin(theta1) - sine * radiusY * std::cos(theta1);
			double d0y = -sine * radiusX * std::sin(theta1) + cosine * radiusY * std::cos(theta1);
			double d1x = -cosine * radiusX * std::sin(theta2) - sine * radiusY * std::cos(theta2);
			double d1y = -sine * radiusX * std::sin(theta2) + cosine * radiusY * std::cos(theta2);
			CGContextAddCurveToPoint(Context,
				p0x + alpha * d0x, p0y + alpha * d0y,
				p3x - alpha * d1x, p3y - alpha * d1y,
				i + 1 == segments ? x : p3x, i + 1 == segments ? y : p3y);
		}
	}
	void Rect(float x, float y, float width, float height) override
	{
		CGContextAddRect(Context, CGRectMake(x, y, width, height));
	}
	void ClosePath() override { CGContextClosePath(Context); }
	void ClearPath() override { CGContextBeginPath(Context); }

	void Fill(LColour colour) override
	{
		SetColour(colour);
		DrawPreservingPath(kCGPathFill);
	}
	void Fill(const LPointF &start, const LPointF &end, const LArray<LColourStop> &stops) override
	{
		std::unique_ptr<CGFloat[]> locations(new (std::nothrow) CGFloat[stops.Length()]);
		std::unique_ptr<CGFloat[]> components(new (std::nothrow) CGFloat[stops.Length() * 4]);
		if (!locations || !components)
		{
			LgiTrace("LSurface::Vector::Fill: could not allocate gradient stops.\n");
			return;
		}
		for (size_t i = 0; i < stops.Length(); i++)
		{
			const auto &stop = stops.ItemAt(i);
			auto colour = stop.Colour;
			locations[i] = stop.Pos;
			components[i * 4] = colour.r() / 255.0;
			components[i * 4 + 1] = colour.g() / 255.0;
			components[i * 4 + 2] = colour.b() / 255.0;
			components[i * 4 + 3] = colour.a() / 255.0;
		}
		auto space = CGColorSpaceCreateDeviceRGB();
		auto gradient = space ? CGGradientCreateWithColorComponents(
			space, components.get(), locations.get(), stops.Length()) : nullptr;
		if (space)
			CGColorSpaceRelease(space);
		CGPathRef path = gradient ? CopyPath(Context) : nullptr;
		if (!gradient || !path)
		{
			if (gradient)
				CGGradientRelease(gradient);
			LgiTrace("LSurface::Vector::Fill: could not create Quartz linear gradient or copy path.\n");
			return;
		}
		CGContextSaveGState(Context);
		CGContextClip(Context);
		CGContextDrawLinearGradient(Context, gradient, CGPointMake(start.x, start.y),
			CGPointMake(end.x, end.y),
			kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
		CGContextRestoreGState(Context);
		CGContextBeginPath(Context);
		CGContextAddPath(Context, path);
		CGPathRelease(path);
		CGGradientRelease(gradient);
	}
	void Stroke(LColour colour, float width) override
	{
		if (!std::isfinite(width) || width <= 0)
		{
			LgiTrace("LSurface::Vector::Stroke: width must be finite and positive.\n");
			return;
		}
		SetColour(colour);
		CGContextSetLineWidth(Context, width);
		DrawPreservingPath(kCGPathStroke);
	}
	bool ClipRect(LRect rect) override
	{
		CGPathRef path = CopyPath(Context);
		if (!path)
			return false;
		CGContextBeginPath(Context);
		CGContextAddRect(Context, CGRectMake(rect.x1, rect.y1,
			rect.Valid() ? rect.X() : 0, rect.Valid() ? rect.Y() : 0));
		CGContextClip(Context);
		CGContextBeginPath(Context);
		CGContextAddPath(Context, path);
		CGPathRelease(path);
		return IsValid();
	}
};
}

class LScreenPrivate
{
public:
	CGContextRef Ctx;
	LWindow *Wnd;
	LView *View;
	LRect Rc;
	LArray<LRect> Stack;
	LColour c;
	int Bits;
	int Op;
	NativeInt ConstAlpha;
	int Clipped;
	
	void Init()
	{
		Op = GDC_ALPHA;
		Ctx = nil;
		Wnd = NULL;
		View = NULL;
		Bits = GdcD->GetBits();
		View = 0;
		Rc.ZOff(-1, -1);
		Clipped = 0;
		ConstAlpha = 255;
	}

	#if LGI_COCOA
	void SetContext(LView *v)
	{
		Rc = v->GetClient();
		Ctx = [NSGraphicsContext currentContext].CGContext;
		if (Ctx)
		{
			CGAffineTransform flipVertical = CGAffineTransformMake(1, 0, 0, -1, 0, Rc.Y());
			CGContextConcatCTM(Ctx, flipVertical);
		}
	}
	#endif
	
	LScreenPrivate()
	{
		Init();
	}
	
	LScreenPrivate(LWindow *w, void *param = NULL)
	{
		Init();
		Wnd = w;
		#if LGI_COCOA
		SetContext(w);
		#else
		Ctx = (CGContextRef)param;
		if (Ctx && Wnd)
		{
			Rect r;
			if (GetWindowBounds(Wnd->WindowHandle(), kWindowContentRgn, &r))
			{
				printf("%s:%i - GetWindowBounds failed\n", _FL);
			}
			else
			{
				Rc = r;
				Rc.Offset(-Rc.x1, -Rc.y1);
			}
			
			// CGContextTranslateCTM (d->Ctx, 0, d->Rc.Y()-1); 
			// CGContextScaleCTM (d->Ctx, 1.0, -1.0); 
			CGContextSetLineWidth(Ctx, 1.0);
		}
		else printf("%s:%i - No context.\n", __FILE__, __LINE__);
		#endif
	}

	LScreenPrivate(LView *v, void *param = NULL)
	{
		Init();
		View = v;
		#if LGI_COCOA
		SetContext(v);
		#else
		Ctx = (CGContextRef)param;
		if (Ctx)
		{
			HIRect r;
			if (View && !HIViewGetBounds(View->Handle(), &r))
			{
				Rc.ZOff((int)r.size.width, (int)r.size.height);
			}
			else
			{
				// dock icon
				Rc.ZOff(127, 127);
			}
			
			CGContextSetLineWidth(Ctx, 1.0);
		}
		else printf("%s:%i - No context.\n", _FL);
		#endif
	}
	
	LRect Client()
	{
		LRect r = Rc;
		r.Offset(-r.x1, -r.y1);
		return r;
	}
};

/////////////////////////////////////////////////////////////////////////////////////////////////////
LScreenDC::LScreenDC()
{
	d = new LScreenPrivate;
	ColourSpace = System32BitColourSpace;
}

LScreenDC::LScreenDC(LPrintDcParams *Params)
{
	d = new LScreenPrivate;
	ColourSpace = System32BitColourSpace;

	#if LGI_COCOA
	if (Params)
	{
		d->Ctx = Params->Ctx;
		d->Rc.ZOff(Params->Width - 1, Params->Height - 1);
		Clip = d->Rc;
	}
	#else
	d->Ctx = Params->Ctx;
	if (d->Ctx)
	{
		d->Rc.x1 = Params->Page.left * Params->Dpi.hRes;
		d->Rc.y1 = Params->Page.top * Params->Dpi.vRes;
		d->Rc.x2 = Params->Page.right * Params->Dpi.hRes;
		d->Rc.y2 = Params->Page.bottom * Params->Dpi.vRes;
		
		CGContextSetLineWidth(d->Ctx, 1.0);
	}
	#endif
}

#if LGI_COCOA
void LScreenDC::SetPrintContext(CGContextRef context)
{
	d->Ctx = context;
	d->Stack.Length(0);
	d->Clipped = 0;
	LSurface::SetOrigin(LPoint(0, 0));
	Clip = d->Rc;
	if (context)
	{
		CGContextSetLineWidth(context, 1.0);
		Colour(d->c);
	}
}
#endif

LScreenDC::LScreenDC(LWindow *w, void *param)
{
	d = new LScreenPrivate(w, param);
	ColourSpace = System32BitColourSpace;
	d->Wnd = w;
}

LScreenDC::LScreenDC(LView *v, void *param)
{
	d = new LScreenPrivate(v, param);
	ColourSpace = System32BitColourSpace;
}

LScreenDC::~LScreenDC()
{
	DeleteObj(d);
}

LSurfaceVector *LScreenDC::CreateVectorContext()
{
	return new (std::nothrow) QuartzVectorContext(d->Ctx);
}

LString LScreenDC::Dump()
{
	auto Ctx = Handle();
	CGAffineTransform t = CGContextGetCTM(Ctx);
	LRect cr = CGContextGetClipBoundingBox(Ctx);
	LString s;
	s.Printf("ScreenDC transform=%g,%g,%g,%g-%g,%g clip=%s",
			t.a, t.b, t.c, t.d, t.tx, t.ty,
			cr.GetStr());
	return s;
}

bool LScreenDC::GetVariant(const char *Name, LVariant &Value, const char *Array)
{
	switch (LStringToDomProp(Name))
	{
		case SurfaceConstAlpha:
		{
			Value = d->ConstAlpha;
			return true;
		}
		default:
			break;
	}

	return false;
}

bool LScreenDC::SetVariant(const char *Name, LVariant &Value, const char *Array)
{
	switch (LStringToDomProp(Name))
	{
		case SurfaceConstAlpha:
		{
			d->ConstAlpha = Value.CastInt32();
			return true;
		}
		default:
			break;
	}

	return false;
}

bool LScreenDC::SupportsAlphaCompositing()
{
	return true;
}

LView *LScreenDC::GetView()
{
	return d->View;
}

LPoint LScreenDC::GetDpi()
{
	return LScreenDpi();
}

void LScreenDC::PushState()
{
	if (d->Ctx)
        CGContextSaveGState(d->Ctx);
}

void LScreenDC::PopState()
{
	if (d->Ctx)
        CGContextRestoreGState(d->Ctx);
}

bool LScreenDC::GetClient(LRect *c)
{
	if (!c)
		return false;
	
	*c = d->Rc;
	return true;
}

// bool SetClientDebug = false;

void LScreenDC::SetClient(LRect *c)
{
	// 'c' is in absolute coordinates
	if (d->Ctx)
	{
		if (c)
		{
			CGContextSaveGState(d->Ctx);

			d->Stack.Add(d->Rc);
			d->Rc = *c;

			#if 0
			CGAffineTransform t1 = CGContextGetCTM(d->Ctx);
			CGRect old_bounds = CGContextGetClipBoundingBox(d->Ctx);
			#endif
			
			CGContextTranslateCTM(d->Ctx, c->x1, c->y1);
			CGRect rect = {0};
			rect.size.width = c->X();
			rect.size.height = c->Y();
			CGContextClipToRect(d->Ctx, rect);

			#if 0
			{
				CGAffineTransform t2 = CGContextGetCTM(d->Ctx);

				LRect r1, r2;
				r1 = old_bounds;
				CGRect new_bounds = CGContextGetClipBoundingBox(d->Ctx);
				r2 = new_bounds;
				printf("SetClient(%s) %s (%f, %f) -> %s (%f, %f)\n",
						c->GetStr(),
						r1.GetStr(),
						t1.tx, t1.ty,
						r2.GetStr(),
						t2.tx, t2.ty
						);
				if (r1.x2 == 12 && r1.y2 == 12)
				{
					int asd=0;
				}
			}
			#endif
		}
		else
		{
			d->Rc = d->Stack.PopLast();
			CGContextRestoreGState(d->Ctx);
		}
		
	}
	else printf("%s:%i - No context?\n", _FL);
}

int LScreenDC::GetFlags()
{
	return 0;
}

OsPainter LScreenDC::Handle()
{
	return d->Ctx;
}

LPoint LScreenDC::GetOrigin()
{
	return LSurface::GetOrigin();
}

void LScreenDC::SetOrigin(LPoint pt)
{
	int Ox = origin.x;
	int Oy = origin.y;

	LSurface::SetOrigin(pt);

	if (d->Ctx)
	{
		CGContextTranslateCTM(d->Ctx,
			Ox - pt.x,
			Oy - pt.y
			);
	}
}

LPalette *LScreenDC::Palette()
{
	return LSurface::Palette();
}

void LScreenDC::Palette(LPalette *pPal, bool bOwnIt)
{
	LSurface::Palette(pPal, bOwnIt);
}

LRect LScreenDC::ClipRgn(LRect *Rgn)
{
	LRect Prev = Clip;

	if (Rgn)
	{
		LRect c = *Rgn;
		auto Client = d->Client();
		Client.Offset(origin.x, origin.y);
		c.Bound(&Client);
		
		CGContextSaveGState(d->Ctx);
		CGRect rect = {{(float)c.x1, (float)c.y1}, {(float)c.X(), (float)c.Y()}};
		CGContextClipToRect(d->Ctx, rect);
		d->Clipped++;
	}
	else if (d->Clipped > 0)
	{
		CGContextRestoreGState(d->Ctx);			
		d->Clipped--;
	}

	return Prev;
}

LRect LScreenDC::ClipRgn()
{
	return Clip;
}

LColour LScreenDC::Colour(LColour c)
{
	LColour Prev = d->c;

	d->c = c;

	if (d->Ctx)
	{
		float r = (float)d->c.r()/255.0;
		float g = (float)d->c.g()/255.0;
		float b = (float)d->c.b()/255.0;
		float a = (float)d->c.a()/255.0;
		
		CGContextSetRGBFillColor(d->Ctx, r, g, b, a);
		CGContextSetRGBStrokeColor(d->Ctx, r, g, b, a);
	}

	return Prev;
}

COLOUR LScreenDC::Colour(COLOUR c, int Bits)
{
	LColour Prev = d->c;

	d->c.Set(c, Bits ? Bits : GetBits());
	if (d->Ctx)
	{
		float r = (float)d->c.r()/255.0;
		float g = (float)d->c.g()/255.0;
		float b = (float)d->c.b()/255.0;
		float a = (float)d->c.a()/255.0;
		
		CGContextSetRGBFillColor(d->Ctx, r, g, b, a);
		CGContextSetRGBStrokeColor(d->Ctx, r, g, b, a);
	}

	return CBit(d->Bits, Prev.c32(), 32);
}

COLOUR LScreenDC::Colour()
{
	return CBit(d->Bits, d->c.c32(), 32);
}

int LScreenDC::Op()
{
	return d->Op;
}

int LScreenDC::Op(int op, NativeInt Param)
{
	int Old = d->Op;
	d->Op = op;
	d->ConstAlpha = Param;
	return Old;
}

int LScreenDC::X()
{
	return d->Rc.X();
}

int LScreenDC::Y()
{
	return d->Rc.Y();
}

int LScreenDC::GetBits()
{
	return d->Bits;
}

void LScreenDC::Set(int x, int y)
{
	if (d->Ctx)
	{
		CGRect r = {{(float)x, (float)y}, {1.0, 1.0}};
		CGContextFillRect(d->Ctx, r);
	}
}

COLOUR LScreenDC::Get(int x, int y)
{
	return 0;
}

uint LScreenDC::LineStyle(uint32_t Bits, uint32_t Reset)
{
	return LineBits;
}

uint LScreenDC::LineStyle()
{
	return LineBits;
}

void LScreenDC::HLine(int x1, int x2, int y)
{
	if (d->Ctx)
	{
		CGRect r = {{(float)x1, (float)y}, {x2-x1+1.0f, 1.0f}};
		CGContextFillRect(d->Ctx, r);
	}
}

void LScreenDC::VLine(int x, int y1, int y2)
{
	if (d->Ctx)
	{
		CGRect r = {{(float)x, (float)y1}, {1.0f, y2-y1+1.0f}};
		CGContextFillRect(d->Ctx, r);
	}
}

void LScreenDC::Line(int x1, int y1, int x2, int y2)
{
	if (d->Ctx)
	{
		if (y1 == y2)
		{
			// Horizontal
			if (x2 < x1)
			{
				int i = x1;
				x1 = x2;
				x2 = i;
			}
			CGRect r = {{(float)x1, (float)y1}, {x2-x1+1.0f, 1.0f}};
			CGContextFillRect(d->Ctx, r);
		}
		else if (x1 == x2)
		{
			// Vertical
			if (y2 < y1)
			{
				int i = y1;
				y1 = y2;
				y2 = i;
			}
			CGRect r = {{(float)x1, (float)y1}, {1.0f, y2-y1+1.0f}};
			CGContextFillRect(d->Ctx, r);
		}
		else
		{
			CGPoint p[] = {{x1+0.5f, y1+0.5f}, {x2+0.5f, y2+0.5f}};
			CGContextBeginPath(d->Ctx);
			CGContextAddLines(d->Ctx, p, 2);
			CGContextStrokePath(d->Ctx);
		}
	}
}

void LScreenDC::Circle(float cx, float cy, float radius)
{
	if (d->Ctx)
	{
		CGRect r = {{(float)(cx-radius), (float)(cy-radius)}, {(float)radius*2.0f, (float)radius*2.0f}};
		CGContextBeginPath(d->Ctx);
		CGContextAddEllipseInRect(d->Ctx, r);
		CGContextStrokePath(d->Ctx);
	}
}

void LScreenDC::FilledCircle(float cx, float cy, float radius)
{
	if (d->Ctx)
	{
		CGRect r = {{(float)(cx-radius), (float)(cy-radius)}, {(float)radius*2.0f, (float)radius*2.0f}};
		CGContextBeginPath(d->Ctx);
		CGContextAddEllipseInRect(d->Ctx, r);
		CGContextFillPath(d->Ctx);
	}
}

void LScreenDC::Arc(float cx, float cy, float radius, float start, float end)
{
	if (d->Ctx)
	{
		CGContextBeginPath(d->Ctx);
		CGContextAddArc(d->Ctx, cx, cy, radius, LGI_DegToRad(start), LGI_DegToRad(end), true);
		CGContextStrokePath(d->Ctx);
	}
}

void LScreenDC::FilledArc(float cx, float cy, float radius, float start, float end)
{
	if (d->Ctx)
	{
		CGContextBeginPath(d->Ctx);
		CGContextAddArc(d->Ctx, cx, cy, radius, LGI_DegToRad(start), LGI_DegToRad(end), true);
		CGContextFillPath(d->Ctx);
	}
}

void LScreenDC::Ellipse(float cx, float cy, float x, float y)
{
	if (d->Ctx)
	{
		CGRect r = {{(float)(cx-x), (float)(cy-y)}, {(float)x*2.0f, (float)y*2.0f}};
		CGContextBeginPath(d->Ctx);
		CGContextAddEllipseInRect(d->Ctx, r);
		CGContextStrokePath(d->Ctx);
	}
}

void LScreenDC::FilledEllipse(float cx, float cy, float x, float y)
{
	if (d->Ctx)
	{
		CGRect r = {{(float)(cx-x), (float)(cy-y)}, {(float)(x*2.0), (float)(y*2.0)}};
		CGContextBeginPath(d->Ctx);
		CGContextAddEllipseInRect(d->Ctx, r);
		CGContextFillPath(d->Ctx);
	}
}

void LScreenDC::Box(int x1, int y1, int x2, int y2)
{
	if (d->Ctx)
	{
		CGRect r = {{(float)(x1+0.5), (float)(y1+0.5)}, {(float)(x2-x1), (float)(y2-y1)}};
		CGContextSetLineWidth(d->Ctx, 1.0);
		CGContextStrokeRect(d->Ctx, r);
	}
}

void LScreenDC::Box(LRect *a)
{
	if (d->Ctx)
	{
		LRect in;
		if (a)
			in = *a;
		else
			in.ZOff(X()-2, Y()-2);
	
		CGRect r = {{(float)(in.x1+0.5), (float)(in.y1+0.5)}, {(float)(in.x2-in.x1), (float)(in.y2-in.y1)}};
		CGContextSetLineWidth(d->Ctx, 1.0);
		CGContextStrokeRect(d->Ctx, r);
	}
}

void LScreenDC::Rectangle(int x1, int y1, int x2, int y2)
{
	if (d->Ctx)
	{
		CGRect r = {{(float)x1, (float)y1}, {(float)(x2-x1+1.0), (float)(y2-y1+1.0)}};
		CGContextFillRect(d->Ctx, r);
	}
}

void LScreenDC::Rectangle(LRect *a)
{
	if (d->Ctx)
	{
		LRect c;
		if (!a)
		{
			c = d->Client();
			a = &c;
		}

		CGRect r = {{(float)(a->x1), (float)(a->y1)}, {(float)(a->x2-a->x1+1.0), (float)(a->y2-a->y1+1.0)}};
		CGContextFillRect(d->Ctx, r);
	}
}

void LScreenDC::Blt(int x, int y, LSurface *Src, LRect *a)
{
	if (Src && d->Ctx)
	{
		LRect b;
		if (a)
		{
			b = *a;
			LRect r = Src->Bounds();
			b.Bound(&r);
		}
		else
		{
			b = Src->Bounds();
		}
		
		if (b.Valid())
		{
			if (Src->IsScreen())
			{
				// Scroll region...
			}
			else
			{
				// Blt mem->screen
				#if !LGI_COCOA
				OSStatus err = noErr;
				#endif
				LMemDC *Mem = dynamic_cast<LMemDC*>(Src);
				if (Mem)
				{
					static int count = 0;

					CGImg *i = Mem->GetImg(a ? &b : 0, count==26);
					if (i)
					{
						#if LGI_COCOA
							CGRect r;
							r.origin.x = x;
							r.origin.y = -y;
							r.size.width = b.X();
							r.size.height = b.Y();
							CGImageRef Img = *i;
						
							CGContextSaveGState(d->Ctx);
							CGContextTranslateCTM(d->Ctx, 0.0f, b.Y());
							CGContextScaleCTM(d->Ctx, 1.0f, -1.0f);

							bool HasConstAlpha = d->ConstAlpha >= 0 && d->ConstAlpha < 255;
							if (HasConstAlpha)
								CGContextSetAlpha(d->Ctx, d->ConstAlpha / 255.0);

							CGContextDrawImage(d->Ctx, r, Img);
							count++;
						
							CGContextRestoreGState(d->Ctx);
						#else
							HIRect r;
							r.origin.x = x;
							r.origin.y = y;
							r.size.width = b.X();
							r.size.height = b.Y();
							CGImageRef Img = *i;
						
							bool HasConstAlpha = d->ConstAlpha >= 0 && d->ConstAlpha < 255;
							if (HasConstAlpha)
								CGContextSetAlpha(d->Ctx, d->ConstAlpha / 255.0);
						
							err = HIViewDrawCGImage(d->Ctx, &r, Img);

							if (HasConstAlpha)
								CGContextSetAlpha(d->Ctx, 1.0);
						#endif
						
						// CGImg manages it's own deletion via callback.
						i->Release();
					}
					
					#if !LGI_COCOA
					if (err < 0)
					{
						LMemDC Tmp(b.X(), b.Y(), GdcD->GetColourSpace());
						Tmp.Blt(0, 0, Mem, &b);

						CGImg *i = Tmp.GetImg(a ? &b : 0);
						if (i)
						{
							HIRect r;
							r.origin.x = x;
							r.origin.y = y;
							r.size.width = b.X();
							r.size.height = b.Y();
							CGImageRef Img = *i;
							
							bool HasConstAlpha = d->ConstAlpha >= 0 && d->ConstAlpha < 255;
							if (HasConstAlpha)
								CGContextSetAlpha(d->Ctx, d->ConstAlpha / 255.0);
						 
							err = HIViewDrawCGImage(d->Ctx, &r, Img);

							if (HasConstAlpha)
								CGContextSetAlpha(d->Ctx, 1.0);
							
							// CGImg manages it's own deletion via callback.
							i->Release();
						}
					}
					#endif
				}
			}
		}
	}
}

void LScreenDC::StretchBlt(LRect *dst, LSurface *Src, LRect *s)
{
	if (Src)
	{
		LRect DestR;
		if (dst)
		{
			DestR = *dst;
		}
		else
		{
			DestR.ZOff(X()-1, Y()-1);
		}

		LRect SrcR;
		if (s)
		{
			SrcR = *s;
		}
		else
		{
			SrcR.ZOff(Src->X()-1, Src->Y()-1);
		}

	}
}

void LScreenDC::Polygon(int Points, LPoint *Data)
{
}

void LScreenDC::Bezier(int Threshold, LPoint *Pt)
{
}
