#pragma once

// The editor's marks in the world (both lists) over the picture of the level, cut to the world between the panels as the
// game cuts them (SrmEdRender.cpp): the level shows through the panels' glass, the marks do not. factor: samples per
// pixel of the picture and direction.
#include "../srm_ui_soft.h"
#include "xrGame/srm_demo/ed/SrmEdShell.h"

inline void SoftEdMarks(srm_preview::SSoftWorld& pic, const srmd::ed::SEdFrameOut& out, const srmui::ui::SRect& world, const srmui::SMat4& view_proj, int factor)
{
	srm_preview::SSoftWorld marks = pic;
	srm_preview::SoftWorldPass(marks, *out.world_depth, false, view_proj, false);
	srm_preview::SoftWorldPass(marks, *out.world_top, true, view_proj, false);
	const int x0 = (int)world.x0 * factor, y0 = (int)world.y0 * factor, x1 = (int)world.x1 * factor, y1 = (int)world.y1 * factor;
	for (int y = y0 > 0 ? y0 : 0; y < y1 && y < pic.height; ++y)
		for (int x = x0 > 0 ? x0 : 0; x < x1 && x < pic.width; ++x) pic.pixels[(size_t)y * pic.width + x] = marks.pixels[(size_t)y * pic.width + x];
}
