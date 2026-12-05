#include "../src/GraphGeometry.h"

using namespace GraphGeometry;

static_assert(Pitch == 14);
static_assert(NodeRadius > 4.75f && NodeRadius < 4.77f);
static_assert(StrokeWidth == 1.0f);
static_assert(ColumnWidth(0) == 26);
static_assert(ColumnWidth(1) == 26);
static_assert(ColumnWidth(5) == 82);
static_assert(LaneCenter(1) - LaneCenter(0) == Pitch);
static_assert(LaneCenter(0) - NodeRadius - StrokeWidth > 0);
static_assert(LaneCenter(4) + NodeRadius + StrokeWidth < ColumnWidth(5));

int main()
{
	return 0;
}
