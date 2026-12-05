#pragma once

namespace GraphGeometry
{
	constexpr int Pitch = 14;
	constexpr float Inset = Pitch * 0.45f;
	constexpr float NodeRadius = Pitch * 0.30f;
	constexpr float StrokeWidth = Pitch * 0.07f < 1.0f ? 1.0f : Pitch * 0.07f;

	constexpr float LaneCenter(int lane)
	{
		return Inset + lane * Pitch + Pitch * 0.5f;
	}

	constexpr int ColumnWidth(int lanes)
	{
		return Pitch * (lanes > 0 ? lanes : 1) + static_cast<int>(Inset) * 2;
	}
}
