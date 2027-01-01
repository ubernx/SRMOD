#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdRender.h"
#include "../Level.h"
#include "../MainMenu.h"
#include "../HUDManager.h"
#include "../UI.h"
#include "../../TASReplayer.h"
#include <algorithm>
#include <vector>
#include <stdio.h>

// The label above every tas_marker_point marker of the level, drawn with the editor's own 2D toolkit so it
// looks like the editor's world pills. A pill has two lines: "prev X m", the 3D distance from the previous
// point of the chain ("start" for the first), and "total X m", the chain's length from the first point to
// this one (the last point shows the whole chain). The pills are drawn farthest first so that near ones
// cover far ones. Outside an editor session they are drawn from the tail of CLevel::OnRender; in one the
// editor's renderer draws them (MarkerPillsDraw) after its 3D passes and before its 2D lists, clipped to
// its world view, so that the editor's panels cover them. Nothing is drawn without a level, in the main
// menu, in the UI demo or while an in-game window has the input. A point that is not finite has no pill.

namespace
{
	const float kAnchorLift		= 0.75f;	// metres above the marker point (the post ends at 0.65)
	const float kGapPx			= 6;		// reference pixels between the pill's bottom and the anchor
	const float kVertPadPx		= 5;		// reference pixels above and below the two lines

	std::vector<Fvector>	s_points;
	tased::ui::CDrawList	s_list;

	struct SEntry { float dist2; Fvector p; char l1[64]; char l2[64]; };
	std::vector<SEntry>		s_entries;

	bool farther(const SEntry& a, const SEntry& b) { return a.dist2 > b.dist2; }
}

bool tased::MarkerPillsAllowed()
{
	if (!g_pGameLevel || (MainMenu() && MainMenu()->IsActive()) || tased::DemoActive()) return false;
	// An in-game window (PDA, inventory, talk, the TAS project browser) has the input: no pills over it.
	if (HUD().GetUI() && HUD().GetUI()->MainInputReceiver()) return false;
	return true;
}

void TasMarkerPillsRenderLevelTail()
{
	if (!tased::MarkerPillsAllowed() || tased::RenderHasEditorLists()) return;
	tased::MarkerPillsDraw(NULL);
}

void tased::MarkerPillsDraw(const ui::SRect* clip)
{
	const u32 count			= TASMarkerPointPositions(NULL, 0);
	if (!count) return;
	s_points.resize			(count);
	const u32 got			= (std::min)(TASMarkerPointPositions(&s_points[0], count), count);
	if (!got) return;
	const tased::ui::SAtlas* atlas = tased::RenderAtlas();
	if (!atlas) return;

	const float sw			= float(Device.dwWidth), sh = float(Device.dwHeight);
	const float scale		= atlas->scale;
	s_list.SetAtlas			(atlas);
	s_list.Clear			();
	const float line_h		= s_list.LineHeight(tased::ui::eFontSmall);
	const float h			= tased::ui::Snap(2 * line_h + 2 * kVertPadPx * scale);

	s_entries.clear			();
	double total			= 0;
	bool have_prev			= false;
	Fvector prev			= { 0, 0, 0 };
	for (u32 i = 0; i < got; ++i) {
		if (!_valid(s_points[i])) continue;		// no pill, not in the total
		SEntry e;
		e.p					= s_points[i];
		if (!have_prev) {
			_snprintf_s		(e.l1, sizeof(e.l1), _TRUNCATE, "start");
		} else {
			const double seg = prev.distance_to(e.p);
			total			+= seg;
			_snprintf_s		(e.l1, sizeof(e.l1), _TRUNCATE, "prev %.3f m", seg);
		}
		_snprintf_s			(e.l2, sizeof(e.l2), _TRUNCATE, "total %.3f m", total);
		e.dist2				= e.p.distance_to_sqr(Device.vCameraPosition);
		s_entries.push_back	(e);
		prev				= e.p;
		have_prev			= true;
	}
	std::sort				(s_entries.begin(), s_entries.end(), farther);

	// The same projection as the editor's world pass (the device's view times projection, row vectors).
	const float* m			= &Device.mFullTransform._11;
	const float pad			= tased::ui::kWorldPillPadX * scale;
	const float gap			= kGapPx * scale;

	if (clip)				s_list.PushClip(*clip);
	for (size_t k = 0; k < s_entries.size(); ++k) {
		const SEntry& e		= s_entries[k];
		const float py		= e.p.y + kAnchorLift;
		const float cw		= e.p.x * m[3] + py * m[7] + e.p.z * m[11] + m[15];
		if (cw < 0.01f) continue;			// behind the camera
		const float x		= (0.5f + 0.5f * (e.p.x * m[0] + py * m[4] + e.p.z * m[8] + m[12]) / cw) * sw;
		const float y		= (0.5f - 0.5f * (e.p.x * m[1] + py * m[5] + e.p.z * m[9] + m[13]) / cw) * sh;
		float w				= (std::max)(s_list.TextWidth(tased::ui::eFontSmall, e.l1), s_list.TextWidth(tased::ui::eFontSmall, e.l2)) + 2 * pad;
		w					= tased::ui::Snap((std::max)(w, h));
		const tased::ui::SRect r = tased::ui::MakeRect(tased::ui::Snap(x - w * 0.5f), tased::ui::Snap(y - gap - h), w, h);
		if (r.x1 < 0 || r.x0 > sw || r.y1 < 0 || r.y0 > sh) continue;
		if (clip && (r.x1 < clip->x0 || r.x0 > clip->x1 || r.y1 < clip->y0 || r.y0 > clip->y1)) continue;
		s_list.RoundRect	(r, h * 0.5f, tased::ui::WithAlpha(tased::ui::kPanelFill, tased::ui::kWorldPillAlpha));
		const float mid		= (r.y0 + r.y1) * 0.5f;
		s_list.TextIn		(tased::ui::eFontSmall, tased::ui::MakeRect(r.x0, r.y0, w, mid - r.y0), 0, 0, tased::ui::kText, e.l1);
		s_list.TextIn		(tased::ui::eFontSmall, tased::ui::MakeRect(r.x0, mid, w, r.y1 - mid), 0, 0, tased::ui::kTextDim, e.l2);
	}
	if (clip)				s_list.PopClip();
	tased::Render2D			(s_list);
}
