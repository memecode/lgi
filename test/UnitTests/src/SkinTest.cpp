#include "lgi/common/Lgi.h"
#include "lgi/common/DisplayString.h"
#include "lgi/common/List.h"
#include "lgi/common/SkinEngine.h"
#include "UnitTests.h"

namespace
{
void PaintColumnText(void *userData, LSurface *dc, LRect &r, bool)
{
	auto text = static_cast<LDisplayString*>(userData);
	text->Draw(dc, r.x1 + 3, r.y1, &r);
}
}

bool LSkinTest::Run()
{
	auto skin = LApp::SkinEngine;
	if (!skin || !(skin->GetFeatures() & GSKIN_LISTCOL))
		return FAIL(_FL, "A list-column skin is required.");

	LList list(1);
	LFont font(*LSysFont);
	font.Transparent(true);
	font.Quality(NONANTIALIASED_QUALITY);
	if (!font.Create())
		return FAIL(_FL, "Could not create the test font.");
	LDisplayString text(&font, "Column text");
	int width = text.X() + 20, height = text.Y() + 12;
	LMemDC copy(_FL, width, height, System32BitColourSpace);
	LMemDC alpha(_FL, width, height, System32BitColourSpace);
	if (!copy[0] || !alpha[0])
		return FAIL(_FL, "Could not create column buffers.");

	LSkinState state;
	state.Rect.Set(3, 4, width - 4, height - 3);
	state.View = &list;
	LColour colours[] = {LColour::Black, LColour::Red, LColour::White};
	for (auto colour: colours)
		for (int down = 0; down < 2; down++)
			for (int enabled = 0; enabled < 2; enabled++)
			{
				font.Colour(colour, LColour::White);
				state.Value = down;
				state.Enabled = enabled != 0;
				copy.Op(GDC_SET);
				copy.Colour(LColour(60, 70, 80));
				copy.Rectangle();
				alpha.Op(GDC_SET);
				alpha.Colour(LColour(100, 110, 120));
				alpha.Rectangle();
				alpha.Op(GDC_ALPHA);

				state.pScreen = &copy;
				skin->OnPaint_ListColumn(PaintColumnText, &text, &state);
				state.pScreen = &alpha;
				skin->OnPaint_ListColumn(PaintColumnText, &text, &state);
				GdiFlush();

				int textPixels = 0;
				for (int y = state.Rect.y1; y <= state.Rect.y2; y++)
					for (int x = state.Rect.x1; x <= state.Rect.x2; x++)
					{
						auto a = reinterpret_cast<const System32BitPixel*>(alpha[y]) + x;
						auto c = reinterpret_cast<const System32BitPixel*>(copy[y]) + x;
						if (a->a != 255 || c->a != 255 ||
							a->r != c->r || a->g != c->g || a->b != c->b)
							return FAIL(_FL, "Column text must survive alpha compositing unchanged.");
						if (a->r == colour.r() && a->g == colour.g() && a->b == colour.b())
							textPixels++;
					}
				if (!textPixels)
					return FAIL(_FL, "The requested text colour must appear in the column.");
			}
	return true;
}
