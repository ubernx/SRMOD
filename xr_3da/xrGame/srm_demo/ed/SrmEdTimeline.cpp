// Definitions of SrmEdTimeline.h: the lanes, the time line's panel and the transport bar. Pure: the standard library and
// the toolkit. The proportions, the look of marks and dots and the distances of the pointer are those of the toolkit's
// older sister panel (the kTimeline constants of SrmUiTheme.h).

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <utility>
#include "SrmEdTimeline.h"
#include "../../srm_ui/SrmUiWidgets.h"

namespace srmd { namespace ed {

const float kEdPlaySpeed[kEdPlaySpeeds] = { 0.1f, 0.25f, 0.5f, 1, 2, 4, 8 };

namespace lane_detail {

using namespace srmui;
using namespace srmui::ui;

// Reference pixels, as in SrmUiTheme.h.
const float kPadTop = 5, kPadBottom = 4, kGapLanes = 3, kRulerH = 22, kFilmH = 18, kTitleGap = 14;
const float kLaneH[eLaneCount] = { 22, 24, 32, 33, 19 };
const char* const kLaneTitle[eLaneCount] = { "segment", "events", "camera", "speed", "range" };
const float kBlockRadius = 4, kBlockPadX = 6, kLabelMinW = 24, kHatchStep = 7;
const float kDotsPart = 1.f / 3;                    // the keys of a shot lie in this part of the camera lane, at its bottom, the names above them
const float kBadgeW = 16, kBadgeH = 18, kBadgePad = 1;
const float kDotR = 4.5f, kDotRSelected = 6, kDotMerge = 8;
const float kSpeedPad = 6, kEdgeW = 3, kGapPadX = 7;
const float kTickH = 5, kTickMinPx = 6, kLabelGap = 14, kPlayheadHead = 5;
const float kSpeedChoicePadX = 10;                  // the transport's speeds
const Color kLaneFill = 0x0AFFFFFF, kAfterEnd = 0x40000000, kPlate = 0xD0141820;

const Color kColourLevel = 0xFF4D8DFF, kColourLoading = 0xFFFFB020, kColourMenu = 0xFF9AA4AF, kColourSequence = 0xFFB28DFF;
const Color kColourShot[eShotCount] = { 0xFFB28DFF, 0xFF9AA4AF, 0xFF5FD4C4, 0xFFFF6FB5, 0xFF86B2FF };      // path, first, third, follow, freeze
const Color kColourSpeed = 0xFFFFB020, kColourRange = 0xFF5CE08A;

const int64_t kMsUs = 1000, kSecondUs = 1000000;
const int64_t kSameInstantUs = 1000;               // marks this close are shown side by side, no zoom parts them
const int64_t kSameLoadUs = 60 * kSecondUs;        // a "save loaded" of the same save this near a quick load says nothing new
const float   kMinVisibleMs = kTimelineMinVisibleTicks;

inline float  Min(float a, float b) { return a < b ? a : b; }
inline float  Max(float a, float b) { return a > b ? a : b; }
inline float  AtLeast1(float v) { return v < 1 ? 1.f : v; }
inline int64_t Max64(int64_t a, int64_t b) { return a > b ? a : b; }
inline int64_t Hold(int64_t v, int64_t lo, int64_t hi) { return v < lo ? lo : v > hi ? hi : v; }
inline int64_t MsToUs(float ms) { return (int64_t)floorf(ms * 1000.f + 0.5f); }
template <size_t N> inline void Copy(char (&to)[N], const char* from) { snprintf(to, N, "%s", from); }

// ---------------------------------------------------------------------------------------------
// The kinds
// ---------------------------------------------------------------------------------------------

// The letters of H.3; what the spec gives no letter has '!' where it is something to look at, else a letter of its own in grey or blue.
struct SEventStyle { int kind; char letter; const char* name; Color colour; };
const SEventStyle kEvent[] = {
	{ eMarkRunStart,    'R', "Run start",             0xFF5CE08A },
	{ eMarkSplit,       's', "Split",                 0xFF5FD4C4 },
	{ eMarkFinish,      'F', "Finish",                0xFF39FF14 },
	{ eMarkTimerReset,  'X', "Timer reset",           0xFFFF6FB5 },
	{ eMarkLevelChange, 'L', "Level change",          0xFFB28DFF },
	{ eMarkQuickLoad,   'Q', "Quick load",            0xFFFFB020 },
	{ eMarkSaveWritten, 'S', "Save written",          0xFF86B2FF },
	{ eMarkDeath,       'D', "Death",                 0xFFFF4D5E },
	{ eMarkPause,       'P', "Pause",                 0xFF9AA4AF },
	{ eMarkDropped,     '!', "Records dropped",       0xFFFFC53D },
	{ eMarkIgtSetback,  '!', "In-game time set back", 0xFFFFC53D },
	{ eMarkSleepGap,    'Z', "The PC slept",          0xFF9AA4AF },
	{ eMarkFeature,     '!', "Feature used",          0xFFFFC53D },
	{ eMarkTeleport,    '!', "Position step",         0xFFFFC53D },
	{ eMarkVidmode,     'V', "Video mode",            0xFF9AA4AF },
	{ eMarkSaveLoaded,  'O', "Save loaded",           0xFF86B2FF },
	{ eItemHardReload,  'H', "Hard reload",           0xFFFF8A3D },
};

inline const SEventStyle& EventStyle(int kind)
{
	static const SEventStyle unknown = { 0, '?', "Event", 0xFF9AA4AF };
	for (size_t i = 0; i < sizeof(kEvent) / sizeof(kEvent[0]); ++i) if (kEvent[i].kind == kind) return kEvent[i];
	return unknown;
}

const char* const kShotKind[eShotCount] = { "path", "first person", "third person", "follow", "freeze" };
inline int ShotKind(int kind) { return kind >= 0 && kind < eShotCount ? kind : 0; }

// "45 s", "5 min", "2 h 10 min": how long a gap was, or a stretch is.
inline void LengthText(int64_t us, char* out, size_t cap)
{
	const long long s = (long long)((us + kSecondUs / 2) / kSecondUs);
	if (s < 60) snprintf(out, cap, "%lld s", s);
	else if (s < 3600 && s % 60) snprintf(out, cap, "%lld min %lld s", s / 60, s % 60);
	else if (s < 3600) snprintf(out, cap, "%lld min", s / 60);
	else snprintf(out, cap, "%lld h %lld min", s / 3600, s / 60 % 60);
}

// ---------------------------------------------------------------------------------------------
// The view
// ---------------------------------------------------------------------------------------------

// As in SrmUiTimelineMath.inl: the view ends at most a twentieth of the length behind the end.
inline int64_t ViewEnd(const CEdTimeAxis& axis) { const int64_t n = axis.LineLength(); return n + n / 20; }

// Keeps the view on the take. A view that shows nothing yet becomes the whole take.
inline void KeepOnTake(SEdState& s, const CEdTimeAxis& axis)
{
	const int64_t end = ViewEnd(axis);
	float most = (float)(end / kMsUs);
	if (most < kMinVisibleMs) most = kMinVisibleMs;
	float& visible = s.map.ticks_visible;
	if (!(visible > 0) || visible > most) visible = most;
	if (visible < kMinVisibleMs) visible = kMinVisibleMs;
	s.map.first_tick = 0;
	int64_t last = end - MsToUs(visible);
	if (last < 0) last = 0;
	s.map_origin_us = Hold(s.map_origin_us, 0, last);
}

inline int64_t LineAt(const SEdState& s, float x) { return s.map_origin_us + MsToUs(XToTick(s.map, x)); }
// The difference is formed in whole microseconds, so a view far into a long take is as exact as one at its start.
inline float   LineX(const SEdState& s, int64_t line_us) { return TickToX(s.map, (float)(line_us - s.map_origin_us) / 1000.f); }

// Brings a time into the view as KeepInSight of the toolkit does: to a tenth of the width from the edge it left by.
inline void KeepInSight(SEdState& s, const CEdTimeAxis& axis, int64_t line_us)
{
	const int64_t visible = MsToUs(s.map.ticks_visible), room = visible / 10;
	if (line_us < s.map_origin_us) s.map_origin_us = line_us - room;
	else if (line_us > s.map_origin_us + visible) s.map_origin_us = line_us + room - visible;
	KeepOnTake(s, axis);
}

// What the panel remembers between frames and SEdState has no place for: the middle button's pan and the playhead of the
// last frame (the view follows it only when it moved). Losing it costs nothing, so one for the program is enough.
struct SMemory { const CContext* ui; bool pan; float pan_x; int64_t shown_us; };
inline SMemory& Memory(const CContext& ui, int64_t t_us)
{
	static SMemory memory = { 0, false, 0, 0 };
	if (memory.ui != &ui) { const SMemory fresh = { &ui, false, 0, t_us }; memory = fresh; }
	return memory;
}

// ---------------------------------------------------------------------------------------------
// What is drawn and hit
// ---------------------------------------------------------------------------------------------

// A mark or several that stand too close to tell apart: items first to last of the lane. more is set for the latter.
struct SBadge { int first, last; bool more; SRect r; };
// A key or a run of keys too close to tell apart.
struct SDots { int first, last; float x0, x1, y; };

// What is under the pointer. first, last: items of the lane.
enum EOver { eOverEmpty = 0, eOverSegment, eOverMark, eOverMarks, eOverShot, eOverKey, eOverKeys, eOverSpeedKey, eOverSpeedKeys,
             eOverRange, eOverRangeIn, eOverRangeOut };
struct SOver { int what, first, last; };

struct SLayout
{
	SRect area;                                     // the lanes and the rulers without the titles; its sides are those of the map
	SRect lane[eLaneCount], ruler, film;            // a lane that is not there has no area
	bool  film_shown;
	float title_x;
};

struct SScene
{
	SLayout at;
	const SEdLane* lane[eLaneCount];                // NULL: not given
	std::vector<SBadge> badges;
	std::vector<SDots> keys, speed_keys;
	std::vector<std::pair<SRect, int> > gaps;       // their pills and items
	float speed_lo, speed_hi;                       // log2 of the speeds at the lane's bottom and top
};

inline float CaptionWidth(CContext& ui, const char* text)
{
	float w = 0;
	for (const char* p = text; *p; ++p) { const char ch = *p >= 'a' && *p <= 'z' ? (char)(*p - 32) : *p; w += ui.Draw().TextWidth(eFontSmall, &ch, &ch + 1) + ui.Px(kLetterSpacing); }
	return w;
}

inline void MakeLayout(CContext& ui, const SRect& r, const std::vector<SEdLane>& lanes, bool film, SLayout& out)
{
	const float text_h = Snap(ui.Draw().LineHeight(eFontSmall));
	float title_w = CaptionWidth(ui, film ? "film" : "time");
	float wanted = 0;
	for (size_t i = 0; i < lanes.size(); ++i) { title_w = Max(title_w, CaptionWidth(ui, lanes[i].title)); wanted += lanes[i].height; }
	const float pad = ui.Px(kTimelinePadX);
	out.title_x = r.x0 + pad;
	out.film_shown = film;
	SRect in = { Snap(r.x0 + pad + title_w + ui.Px(kTitleGap)), r.y0 + ui.Px(kPadTop), r.x1 - pad, r.y1 - ui.Px(kPadBottom) };
	if (in.x1 < in.x0 + 1) in.x1 = in.x0 + 1;
	out.area = in;
	out.film = out.ruler = MakeRect(in.x0, in.y1, Width(in), 0);
	if (film) out.film = CutBottom(in, Max(ui.Px(kFilmH), text_h));
	out.ruler = CutBottom(in, Max(ui.Px(kRulerH), text_h));
	for (int i = 0; i < eLaneCount; ++i) out.lane[i] = MakeRect(in.x0, in.y0, 0, 0);
	// The lanes share what is left by their heights.
	const float gap = AtLeast1(ui.Px(kGapLanes)), room = Height(in) - gap * (float)lanes.size();
	float y = in.y0, sum = 0;
	for (size_t i = 0; i < lanes.size() && wanted > 0 && room > 0; ++i)
	{
		sum += lanes[i].height;
		const float y1 = Snap(in.y0 + room * sum / wanted + gap * (float)i);
		if (lanes[i].id >= 0 && lanes[i].id < eLaneCount) { const SRect lane = { in.x0, y, in.x1, y1 }; out.lane[lanes[i].id] = lane; }
		y = y1 + gap;
	}
}

inline float SpeedY(const SScene& scene, float pad, float v)
{
	// 1x lies on the middle of a whole pixel, so that the curve covers the line that marks it.
	const SRect& r = scene.at.lane[eLaneSpeed];
	const float octave = (Height(r) - pad * 2) / (scene.speed_hi - scene.speed_lo), one = floorf(r.y1 - pad + scene.speed_lo * octave) + 0.5f;
	return one - log2f(v) * octave;
}

// Runs of items whose middles are closer than merge, at most widest wide (so that runs never chain across the panel).
inline void AddDot(std::vector<SDots>& out, bool join, int item, float x, float y, float merge, float widest)
{
	if (join && !out.empty() && x - out.back().x1 < merge && x - out.back().x0 <= widest) { out.back().last = item; out.back().x1 = x; return; }
	const SDots dot = { item, item, x, x, y };
	out.push_back(dot);
}

// The marks: side by side when they are of one instant, one pill with their number when they are only near each other.
inline void MakeBadges(CContext& ui, const SEdState& s, const CEdTimeAxis& axis, const SEdLane& lane, const SRect& r, std::vector<SBadge>& out)
{
	const float text_h = Snap(ui.Draw().LineHeight(eFontSmall));
	const float w = Max(ui.Px(kBadgeW), Snap(ui.Draw().TextWidth(eFontSmall, "Q")) + ui.Px(kBadgePad) * 4), h = Min(Max(ui.Px(kBadgeH), text_h), Height(r));
	const float step = w + AtLeast1(ui.Px(kBadgePad)), top = Snap((r.y0 + r.y1 - h) * 0.5f), widest = ui.Px(kTimelineClusterMaxPx);
	struct SNear { int first, last; float x, x_end; int instants; };
	std::vector<SNear> near_list;
	const int n = (int)lane.items.size();
	for (int i = 0; i < n; )
	{
		int j = i;
		const int64_t line = axis.ToLine(lane.items[i].t0_us);   // what lies inside a gap is of one instant with its end
		while (j + 1 < n && axis.ToLine(lane.items[j + 1].t0_us) - line < kSameInstantUs) ++j;
		const float x = EdTimelineX(s, axis, lane.items[i].t0_us);
		if (x > r.x1 + w) break;
		if (x > r.x0 - step * (float)(j - i + 2))
		{
			SNear here = { i, j, x, x - w * 0.5f + step * (float)(j - i + 1), 1 };
			if (!near_list.empty() && here.x - w * 0.5f < near_list.back().x_end && here.x - near_list.back().x <= widest)
			{
				near_list.back().last = j; near_list.back().x_end = here.x + w * 0.5f; near_list.back().instants++;
			}
			else near_list.push_back(here);
		}
		i = j + 1;
	}
	float free_x = -1e30f;
	for (size_t k = 0; k < near_list.size(); ++k)
	{
		const SNear& here = near_list[k];
		if (here.instants == 1)
		{
			float x = Max(Snap(here.x - w * 0.5f), free_x);
			for (int i = here.first; i <= here.last; ++i, x += step) { const SBadge badge = { i, i, false, MakeRect(x, top, w, h) }; out.push_back(badge); }
			free_x = x;
			continue;
		}
		char number[16];
		snprintf(number, sizeof(number), "%d", here.last - here.first + 1);
		const float wide = Snap(Max(here.x_end - here.x + w * 0.5f, ui.Draw().TextWidth(eFontSmall, number) + ui.Px(kTimelineClusterPadX) * 2));
		const float x = Max(Snap((here.x - w * 0.5f + here.x_end - wide) * 0.5f), free_x);
		const SBadge badge = { here.first, here.last, true, MakeRect(x, top, wide, h) };
		out.push_back(badge);
		free_x = x + wide + AtLeast1(ui.Px(kBadgePad));
	}
}

inline void MakeScene(CContext& ui, const SEdState& s, const CEdTimeAxis& axis, const SEdProject& p, const std::vector<SEdLane>& lanes, const SLayout& at, SScene& out)
{
	out.at = at;
	for (int i = 0; i < eLaneCount; ++i) out.lane[i] = 0;
	for (size_t i = 0; i < lanes.size(); ++i) if (lanes[i].id >= 0 && lanes[i].id < eLaneCount && Height(at.lane[lanes[i].id]) >= 1) out.lane[lanes[i].id] = &lanes[i];
	const float merge = ui.Px(kDotMerge), widest = ui.Px(kTimelineClusterMaxPx), side = ui.Px(kDotRSelected);
	// The gaps of the segment lane.
	if (const SEdLane* lane = out.lane[eLaneSegment])
	{
		const SRect& r = at.lane[eLaneSegment];
		for (size_t i = 0; i < lane->items.size(); ++i)
		{
			if (lane->items[i].kind != eSegGap) continue;
			const float x = EdTimelineX(s, axis, lane->items[i].t0_us), w = Snap(ui.Draw().TextWidth(eFontSmall, lane->items[i].label) + ui.Px(kGapPadX) * 2);
			if (x < r.x0 - w || x > r.x1 + w) continue;
			out.gaps.push_back(std::make_pair(MakeRect(Snap(x - w * 0.5f), r.y0, w, Height(r)), (int)i));
		}
	}
	if (out.lane[eLaneEvents]) MakeBadges(ui, s, axis, *out.lane[eLaneEvents], at.lane[eLaneEvents], out.badges);
	if (const SEdLane* lane = out.lane[eLaneCamera])
	{
		const SRect& r = at.lane[eLaneCamera];
		int shot = -1;
		for (size_t i = 0; i < lane->items.size(); ++i)
		{
			const SEdLaneItem& item = lane->items[i];
			if (item.kind != eItemCamKey) { shot = -1; continue; }
			const float x = EdTimelineX(s, axis, item.t0_us);
			if (x < r.x0 - side || x > r.x1 + side) continue;
			AddDot(out.keys, shot == item.index / kCamMaxKeys, (int)i, x, r.y1 - Height(r) * kDotsPart * 0.5f, merge, widest);
			shot = item.index / kCamMaxKeys;
		}
	}
	// One octave to each side of 1x is always there; the keys widen it.
	out.speed_lo = -1; out.speed_hi = 1;
	for (size_t i = 0; i < p.speed.size(); ++i)
	{
		const float v = log2f(Max(kSpeedMin, Min(kSpeedMax, p.speed[i].v)));
		if (v < out.speed_lo) out.speed_lo = v;
		if (v > out.speed_hi) out.speed_hi = v;
	}
	if (const SEdLane* lane = out.lane[eLaneSpeed])
	{
		const SRect& r = at.lane[eLaneSpeed];
		for (size_t i = 0; i < lane->items.size(); ++i)
		{
			const int key = lane->items[i].index;
			if (key < 0 || key >= (int)p.speed.size()) continue;
			const float x = EdTimelineX(s, axis, lane->items[i].t0_us);
			if (x < r.x0 - side || x > r.x1 + side) continue;
			AddDot(out.speed_keys, true, (int)i, x, SpeedY(out, ui.Px(kSpeedPad), Max(kSpeedMin, Min(kSpeedMax, p.speed[key].v))), merge, widest);
		}
	}
}

// Where a block of the lane is on the screen; false: not in the view.
inline bool BlockRect(const SEdState& s, const CEdTimeAxis& axis, const SRect& lane, const SEdLaneItem& item, SRect& out)
{
	float x0 = EdTimelineX(s, axis, item.t0_us), x1 = EdTimelineX(s, axis, item.t1_us);
	if (x1 < lane.x0 || x0 > lane.x1) return false;
	x0 = floorf(Max(x0, lane.x0 - 16)); x1 = floorf(Min(x1, lane.x1 + 16));
	if (x1 < x0 + 2) x1 = x0 + 2;
	const SRect r = { x0, lane.y0, x1, lane.y1 };
	out = r;
	return true;
}

inline const SDots* NearestDot(const std::vector<SDots>& dots, float x, float y, float reach, bool flat)
{
	const SDots* best = 0;
	float nearest = reach;
	for (size_t i = 0; i < dots.size(); ++i)
	{
		const float dx = x < dots[i].x0 ? dots[i].x0 - x : x > dots[i].x1 ? x - dots[i].x1 : 0, dy = flat ? 0 : fabsf(y - dots[i].y);
		const float d = Max(dx, dy);
		if (d <= nearest) { nearest = d; best = &dots[i]; }
	}
	return best;
}

inline SOver OverAt(CContext& ui, const SEdState& s, const CEdTimeAxis& axis, const SScene& scene, float x, float y)
{
	SOver over = { eOverEmpty, -1, -1 };
	if (x < scene.at.area.x0 - ui.Px(kDotRSelected) || x > scene.at.area.x1 + ui.Px(kDotRSelected)) return over;
	int id = -1;
	for (int i = 0; i < eLaneCount; ++i) if (scene.lane[i] && y >= scene.at.lane[i].y0 && y < scene.at.lane[i].y1) id = i;
	if (id < 0) return over;
	const std::vector<SEdLaneItem>& items = scene.lane[id]->items;
	const SRect& r = scene.at.lane[id];
	const float reach = ui.Px(kDotR) + ui.Px(kTimelinePipHitPad);
	if (id == eLaneSegment)
		for (size_t i = 0; i < scene.gaps.size(); ++i)
			if (Contains(scene.gaps[i].first, x, y)) { const SOver found = { eOverSegment, scene.gaps[i].second, scene.gaps[i].second }; return found; }
	if (id == eLaneEvents)
	{
		// The badges stand close: the one under the pointer, else the nearest within the pad.
		float nearest = ui.Px(kTimelinePipHitPad);
		for (size_t i = 0; i < scene.badges.size(); ++i)
		{
			const SBadge& b = scene.badges[i];
			const float d = x < b.r.x0 ? b.r.x0 - x : x >= b.r.x1 ? x - b.r.x1 : 0;
			if (d < nearest || d == 0) { nearest = d; over.what = b.more ? eOverMarks : eOverMark; over.first = b.first; over.last = b.last; }
		}
		return over;
	}
	if (id == eLaneCamera)
		if (const SDots* dot = NearestDot(scene.keys, x, y, reach, true)) { const SOver found = { dot->first == dot->last ? eOverKey : eOverKeys, dot->first, dot->last }; return found; }
	if (id == eLaneSpeed)
	{
		if (const SDots* dot = NearestDot(scene.speed_keys, x, y, reach, false)) { over.what = dot->first == dot->last ? eOverSpeedKey : eOverSpeedKeys; over.first = dot->first; over.last = dot->last; }
		return over;
	}
	if (id == eLaneRange)
	{
		// An edge within reach goes before any bar; of two at one place the one whose bar is under the pointer, then the selected one.
		float nearest = ui.Px(kTimelineMarkerHit) + 1;
		for (size_t i = 0; i < items.size(); ++i)
		{
			const float edge[2] = { EdTimelineX(s, axis, items[i].t0_us), EdTimelineX(s, axis, items[i].t1_us) };
			for (int k = 0; k < 2; ++k)
			{
				const bool inside = k == 0 ? x >= edge[0] : x <= edge[1];
				const float d = fabsf(x - edge[k]) + (inside ? 0 : 0.5f) + (items[i].selected ? 0 : 0.25f);
				if (d < nearest) { nearest = d; over.what = k == 0 ? eOverRangeIn : eOverRangeOut; over.first = over.last = (int)i; }
			}
		}
		if (over.what != eOverEmpty) return over;
	}
	// Blocks: the last one drawn lies on top.
	for (size_t i = items.size(); i-- > 0; )
	{
		SRect block;
		if (items[i].kind == eItemCamKey || (id == eLaneSegment && items[i].kind == eSegGap) || !BlockRect(s, axis, r, items[i], block) || x < block.x0 || x >= block.x1) continue;
		over.what = id == eLaneSegment ? eOverSegment : id == eLaneCamera ? eOverShot : eOverRange;
		over.first = over.last = (int)i;
		return over;
	}
	return over;
}

// ---------------------------------------------------------------------------------------------
// The pointer
// ---------------------------------------------------------------------------------------------

inline void Emit(std::vector<SEdCmd>& out, EEdCmd id, int i, int64_t t_us, float f0 = 0)
{
	SEdCmd cmd = {};
	cmd.id = id; cmd.i = i; cmd.t = t_us; cmd.f[0] = f0;
	out.push_back(cmd);
}

// The time of what a drag holds, as the project has it now; false: it is gone.
inline bool DraggedTime(const SEdDrag& drag, const SEdProject& p, int64_t& t_us)
{
	const int i = drag.index;
	if (drag.kind == eDragKeys)
	{
		if (drag.axis < 0 || drag.axis >= (int)p.shots.size() || i < 0 || i >= (int)p.shots[drag.axis].path.key.size()) return false;
		t_us = p.shots[drag.axis].t_first + p.shots[drag.axis].path.key[i].t_us;
		return true;
	}
	if (drag.kind == eDragSpeedKey) { if (i < 0 || i >= (int)p.speed.size()) return false; t_us = p.speed[i].t_us; return true; }
	if (drag.kind == eDragRangeIn || drag.kind == eDragRangeOut)
	{
		if (i < 0 || i >= (int)p.ranges.size()) return false;
		t_us = drag.kind == eDragRangeIn ? p.ranges[i].t_in : p.ranges[i].t_out;
		return true;
	}
	return false;
}

inline bool KeySelected(const SEdState& s, int shot, int key)
{
	if (s.sel.kind != eSelKeys || s.sel.shot != shot) return false;
	for (size_t i = 0; i < s.sel.keys.size(); ++i) if (s.sel.keys[i] == key) return true;
	return false;
}

// SEdDrag::start of a drag of this panel: the pointer of the last frame, where the object was taken (pointer less object, in
// pixels), the pointer that the object follows (Left Ctrl slows it down), and 1 once the press has become a drag.
enum { eLastX = 0, eGrab, eFollowX, eMoved };

inline void OpenDrag(SEdState& s, const SEdProject& p, int kind, int index, int axis, float x, float object_x, int64_t t_us)
{
	s.drag = SEdDrag();
	s.drag.kind = kind; s.drag.index = index; s.drag.axis = axis;
	s.drag.start[eLastX] = x; s.drag.start[eGrab] = x - object_x; s.drag.start[eFollowX] = x; s.drag.start[eMoved] = 0;
	s.drag.start_t = t_us;
	s.drag.changed = false;
	if (kind != eDragPlayhead) s.drag.before = p;
}

// The press: selects what it hits and opens the drag.
inline void PressOn(const SOver& over, float x, const SScene& scene, const CEdTimeAxis& axis, const SEdProject& p, const SInput& in, SEdState& s, std::vector<SEdCmd>& out)
{
	if (over.what == eOverKey)
	{
		const SEdLaneItem& item = scene.lane[eLaneCamera]->items[over.first];
		const int shot = item.index / kCamMaxKeys, key = item.index % kCamMaxKeys;
		// A press on one key of several selected keeps them: the drag moves them all. A click on it ends in EndDrag.
		if (in.shift || !KeySelected(s, shot, key))
		{
			const bool same_shot = (s.sel.kind == eSelShot || s.sel.kind == eSelKeys) && s.sel.shot == shot;
			if (!same_shot) Emit(out, CMD_SHOT_SELECT, shot, 0);
			Emit(out, CMD_KEY_SELECT, key, 0, in.shift && same_shot ? 1.f : 0.f);
		}
		OpenDrag(s, p, eDragKeys, key, shot, x, EdTimelineX(s, axis, item.t0_us), item.t0_us);
	}
	else if (over.what == eOverSpeedKey)
	{
		const SEdLaneItem& item = scene.lane[eLaneSpeed]->items[over.first];
		Emit(out, CMD_SELECT, item.index, 0, (float)eSelSpeed);
		OpenDrag(s, p, eDragSpeedKey, item.index, 0, x, EdTimelineX(s, axis, item.t0_us), item.t0_us);
	}
	else if (over.what == eOverRangeIn || over.what == eOverRangeOut)
	{
		const SEdLaneItem& item = scene.lane[eLaneRange]->items[over.first];
		const int64_t t_us = over.what == eOverRangeIn ? item.t0_us : item.t1_us;
		Emit(out, CMD_SELECT, item.index, 0, (float)eSelRange);
		OpenDrag(s, p, over.what == eOverRangeIn ? eDragRangeIn : eDragRangeOut, item.index, 0, x, EdTimelineX(s, axis, t_us), t_us);
	}
	else OpenDrag(s, p, eDragPlayhead, 0, 0, x, x, EdTimelineTime(s, axis, x));
}

inline bool OwnDrag(const SEdState& s)
{
	return s.drag.kind == eDragPlayhead || s.drag.kind == eDragKeys || s.drag.kind == eDragSpeedKey || s.drag.kind == eDragRangeIn || s.drag.kind == eDragRangeOut;
}

// One frame of an open drag: the commands that bring the object to the pointer. For the playhead only start_t moves.
inline void MoveDrag(CContext& ui, const CEdTimeAxis& axis, const SEdProject& p, bool just_pressed, SEdState& s, std::vector<SEdCmd>& out)
{
	SEdDrag& drag = s.drag;
	const SInput& in = ui.Input();
	if (in.mouse_valid)
	{
		drag.start[eFollowX] += (in.mouse_x - drag.start[eLastX]) * (in.ctrl ? kDragFine : 1.f);
		drag.start[eLastX] = in.mouse_x;
		if (fabsf(in.mouse_x - ui.PressX()) >= ui.Px(kTimelineDragStart)) drag.start[eMoved] = 1;
	}
	if (just_pressed && !in.down[0]) drag.start[eMoved] = 0;         // down and up within one frame: the pointer of now is not that of the click
	if (drag.start[eMoved] == 0) return;
	int64_t wanted = EdTimelineTime(s, axis, Max(s.map.x0, Min(s.map.x1, drag.start[eFollowX] - drag.start[eGrab])));
	if (drag.kind == eDragPlayhead) { drag.start_t = wanted; return; }
	int64_t now = 0;
	if (!DraggedTime(drag, p, now)) return;
	if (drag.kind == eDragRangeIn || drag.kind == eDragRangeOut)
	{
		const bool in_edge = drag.kind == eDragRangeIn;
		const SEdRange& range = p.ranges[drag.index];
		if (in_edge) wanted = Hold(wanted, 0, Max64(range.t_out - kCamKeyGap, 0));
		else wanted = Hold(wanted, range.t_in + kCamKeyGap, Max64(axis.Length(), range.t_in + kCamKeyGap));
		if (wanted != now) Emit(out, in_edge ? CMD_RANGE_IN : CMD_RANGE_OUT, drag.index, wanted);
		return;
	}
	// The difference to where it is now, not to the last frame: a key that its neighbour held up catches up later. It must be
	// selected, or the command would move others; in the frame of the press the selection is still on its way.
	const bool selected = drag.kind == eDragKeys ? KeySelected(s, drag.axis, drag.index) : s.sel.kind == eSelSpeed && s.sel.index == drag.index;
	if (wanted != now && (selected || (just_pressed && !in.shift))) Emit(out, CMD_KEY_NUDGE, 0, wanted - now);
}

// The button is up. A press that never moved is a click on what it hit.
inline void EndDrag(const SOver& over, const SScene& scene, const CEdTimeAxis& axis, const SInput& in, SEdState& s, std::vector<SEdCmd>& out)
{
	const SEdDrag& drag = s.drag;
	if (drag.kind == eDragKeys)
	{
		if (drag.start[eMoved] == 0 && !in.shift && KeySelected(s, drag.axis, drag.index) && s.sel.keys.size() > 1) Emit(out, CMD_KEY_SELECT, drag.index, 0);
		return;
	}
	if (drag.kind != eDragPlayhead) return;
	if (drag.start[eMoved] != 0 || over.what == eOverEmpty || over.what == eOverSegment) { Emit(out, CMD_SEEK, 0, drag.start_t); return; }
	if (over.what == eOverShot) { Emit(out, CMD_SHOT_SELECT, scene.lane[eLaneCamera]->items[over.first].index, 0); return; }
	if (over.what == eOverRange) { Emit(out, CMD_SELECT, scene.lane[eLaneRange]->items[over.first].index, 0, (float)eSelRange); return; }
	const int id = over.what == eOverMark || over.what == eOverMarks ? eLaneEvents : over.what == eOverKeys ? eLaneCamera : eLaneSpeed;
	const SEdLaneItem& first = scene.lane[id]->items[over.first];
	if (over.what == eOverMark) { Emit(out, CMD_SEEK, 0, axis.ToDemo(axis.ToLine(first.t0_us))); return; }     // never into a gap
	// Several in one: closer, around them, at least by as much as four notches of the wheel.
	const SEdLaneItem& last = scene.lane[id]->items[over.last];
	const int64_t a = axis.ToLine(first.t0_us), b = axis.ToLine(last.t0_us), most = (int64_t)((float)MsToUs(s.map.ticks_visible) * 0.4096f);
	const int64_t half = (b - a) * 2 < most ? b - a : most / 2, middle = a + (b - a) / 2;
	EdTimelineShow(s, axis, axis.ToDemo(Hold(middle - half, 0, axis.LineLength())), axis.ToDemo(Hold(middle + half, 0, axis.LineLength())));
}

// ---------------------------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------------------------

inline void Hatch(CContext& ui, const SRect& r, Color c)
{
	CDrawList& d = ui.Draw();
	const float step = Max(ui.Px(kHatchStep), 4), h = Height(r);
	d.PushClip(r);
	for (float x = floorf((r.x0 - h) / step) * step; x < r.x1; x += step) d.Line(x, r.y1, x + h, r.y0, 1, c);
	d.PopClip();
}

// A block of a lane: tinted, brighter under the pointer, outlined when selected, hatched in the unsealed tail.
inline void Block(CContext& ui, const SRect& r, const SEdLaneItem& item, float fill, bool hot)
{
	CDrawList& d = ui.Draw();
	const float radius = Min(ui.Px(kBlockRadius), Width(r) * 0.5f);
	const SRect body = { r.x0, r.y0, Width(r) > 4 ? r.x1 - 1 : r.x1, r.y1 };           // a pixel of air between neighbours
	if (item.selected) fill += 0.16f;
	if (hot) fill += 0.12f;
	if (item.hatched) fill *= 0.45f;
	d.RoundRect(body, radius, WithAlpha(item.colour, fill));
	if (item.hatched) Hatch(ui, body, WithAlpha(item.colour, 0.45f));
	if (item.selected) d.RoundRectLine(body, radius, AtLeast1(ui.Px(1.5f)), kAccent);
	else if (hot) d.RoundRectLine(body, radius, 1, WithAlpha(item.colour, 0.7f));
}

// A block's name in the first stretch between busy that holds it whole, else shortened in the widest one; busy holds pairs
// of x, ascending. Returns the place it took, without width when there was none.
inline SRect BlockLabel(CContext& ui, SRect r, const SRect& lane, const std::vector<float>& busy, const char* text, Color ink)
{
	const float pad = ui.Px(kBlockPadX), w = ui.Draw().TextWidth(eFontSmall, text), small_gap = ui.Px(5);
	r.x0 = Max(r.x0, lane.x0); r.x1 = Min(r.x1, lane.x1);
	SRect best = MakeRect(r.x0, r.y0, 0, Height(r));
	if (!*text) return best;
	float from = r.x0 + pad;
	for (size_t i = 0; i <= busy.size(); i += 2)
	{
		const float to = i < busy.size() && busy[i] < r.x1 ? busy[i] - small_gap : r.x1 - 2;
		if (to - from > Width(best)) { best.x0 = Snap(from); best.x1 = to; }
		if (Width(best) >= w) break;
		if (i + 1 < busy.size()) from = Max(from, busy[i + 1] + small_gap);
	}
	if (Width(best) < w && Width(best) < ui.Px(kLabelMinW)) { best.x1 = best.x0; return best; }
	if (Width(best) > w + 1) best.x1 = best.x0 + w + 1;
	Label(ui, best, eFontSmall, ink, text);
	return best;
}

// A dot as the older panel draws its pips, or a capsule around several.
inline void Dots(CContext& ui, const SDots& dot, Color colour, bool selected, bool hot)
{
	CDrawList& d = ui.Draw();
	const float r = ui.Px(selected ? kDotRSelected : kDotR), ring = AtLeast1(ui.Px(kTimelinePipRing));
	const SRect box = { dot.x0 - r, dot.y - r, dot.x1 + r, dot.y + r };
	if (selected)
	{
		d.RoundRect(Inset(box, -ring * 0.5f), r + ring * 0.5f, kAccent);
		d.RoundRect(Inset(box, ring * 0.5f), r - ring * 0.5f, kOnAccent);
		d.RoundRect(Inset(box, ring), r - ring, colour);
	}
	else
	{
		d.RoundRect(Inset(box, -1), r + 1, kOnAccent);                // a dark rim: the dot stands on blocks of its own colour
		d.RoundRect(box, r, colour);
	}
	if (hot) d.RoundRectLine(Inset(box, -ui.Px(kTimelinePipHotGap)), r + ui.Px(kTimelinePipHotGap), AtLeast1(ui.Px(kTimelinePipHotRing)), kAccentHot);
}

// Text on a dark plate, at most at the sides of area; returns the plate.
inline SRect PlateAt(CContext& ui, const SRect& area, float x, float y_middle, float h, const char* text)
{
	const float w = Snap(ui.Draw().TextWidth(eFontSmall, text) + ui.Px(kTimelineBubblePadX) * 2);
	float x0 = Snap(x - w * 0.5f);
	if (x0 + w > area.x1) x0 = area.x1 - w;
	if (x0 < area.x0) x0 = area.x0;
	return MakeRect(x0, Snap(y_middle - h * 0.5f), w, h);
}

inline void Bubble(CContext& ui, const SRect& r, Color fill, Color ink, const char* text)
{
	ui.Draw().RoundRect(r, Height(r) * 0.5f, fill);
	ui.Draw().TextIn(eFontSmall, r, 0, 0, ink, text);
}

inline void DrawSegments(CContext& ui, const SEdState& s, const CEdTimeAxis& axis, const SScene& scene, const SOver& hot)
{
	const std::vector<SEdLaneItem>& items = scene.lane[eLaneSegment]->items;
	const SRect& lane = scene.at.lane[eLaneSegment];
	std::vector<float> busy;
	for (size_t i = 0; i < scene.gaps.size(); ++i) { busy.push_back(scene.gaps[i].first.x0); busy.push_back(scene.gaps[i].first.x1); }
	for (size_t i = 0; i < items.size(); ++i)
	{
		SRect r;
		if (items[i].kind == eSegGap || !BlockRect(s, axis, lane, items[i], r)) continue;
		Block(ui, r, items[i], 0.30f, hot.what == eOverSegment && hot.first == (int)i);
		BlockLabel(ui, r, lane, busy, items[i].label, Mix(items[i].colour, kWhite, 0.65f));
	}
	for (size_t i = 0; i < scene.gaps.size(); ++i)
	{
		const SRect& r = scene.gaps[i].first;
		const bool is_hot = hot.what == eOverSegment && hot.first == scene.gaps[i].second;
		const float x = Snap((r.x0 + r.x1) * 0.5f), dash = Max(ui.Px(3), 2);
		for (float y = r.y1 + dash; y < scene.at.ruler.y0; y += dash * 2) ui.Draw().Rect(MakeRect(x, y, 1, Min(dash, scene.at.ruler.y0 - y)), WithAlpha(kText, 0.30f));
		ui.Draw().RoundRect(r, ui.Px(kBlockRadius), kOnAccent);
		ui.Draw().RoundRect(r, ui.Px(kBlockRadius), is_hot ? kWidgetHot : kWidget);
		ui.Draw().RoundRectLine(r, ui.Px(kBlockRadius), 1, WithAlpha(kText, is_hot ? 0.8f : 0.45f));
		ui.Draw().TextIn(eFontSmall, r, 0, 0, kText, items[scene.gaps[i].second].label);
	}
}

inline void DrawEvents(CContext& ui, const SEdState& s, const CEdTimeAxis& axis, const SScene& scene, const SOver& hot)
{
	CDrawList& d = ui.Draw();
	const std::vector<SEdLaneItem>& items = scene.lane[eLaneEvents]->items;
	const SRect& lane = scene.at.lane[eLaneEvents];
	// The exact places first: the badges of one instant stand beside it.
	for (size_t k = 0; k < scene.badges.size(); ++k)
		if (!scene.badges[k].more) d.Rect(MakeRect(floorf(EdTimelineX(s, axis, items[scene.badges[k].first].t0_us)), lane.y0, 1, Height(lane)), WithAlpha(items[scene.badges[k].first].colour, 0.6f));
	for (size_t k = 0; k < scene.badges.size(); ++k)
	{
		const SBadge& b = scene.badges[k];
		const SEdLaneItem& first = items[b.first];
		const bool is_hot = (hot.what == eOverMark || hot.what == eOverMarks) && hot.first == b.first;
		// A run of marks keeps its colour if all have one; something to look at shows through it.
		Color colour = first.colour;
		bool hatched = first.hatched;
		for (int i = b.first + 1; i <= b.last; ++i)
		{
			if (items[i].colour != colour && colour != kWarning) colour = kTextDim;
			if (items[i].label[0] == '!') colour = kWarning;
			hatched = hatched && items[i].hatched;
		}
		const float radius = b.more ? Height(b.r) * 0.5f : ui.Px(kBlockRadius);
		if (is_hot) d.RoundRectLine(Inset(b.r, -ui.Px(2)), radius + ui.Px(2), AtLeast1(ui.Px(kTimelinePipHotRing)), kAccentHot);
		const Color fill = is_hot ? Mix(colour, kWhite, kHotLift) : colour;
		Color ink = kOnAccent;
		if (hatched)
		{
			d.RoundRect(b.r, radius, kOnAccent);
			Hatch(ui, Inset(b.r, 1), WithAlpha(fill, 0.40f));
			d.RoundRectLine(b.r, radius, 1, fill);
			ink = Mix(colour, kWhite, 0.65f);
		}
		else d.RoundRect(b.r, radius, fill);
		char number[16];
		snprintf(number, sizeof(number), "%d", b.last - b.first + 1);
		const char* text = b.more ? number : first.label;
		// By its ink, not its line box: small and capital letters both sit in the middle.
		const SRect box = d.TextInk(eFontSmall, text);
		d.PushClip(b.r);
		d.Text(eFontSmall, Snap((b.r.x0 + b.r.x1) * 0.5f - (box.x0 + box.x1) * 0.5f), Snap((b.r.y0 + b.r.y1) * 0.5f - (box.y0 + box.y1) * 0.5f), ink, text);
		d.PopClip();
	}
}

inline void DrawCamera(CContext& ui, const SEdState& s, const CEdTimeAxis& axis, const SScene& scene, const SOver& hot)
{
	const std::vector<SEdLaneItem>& items = scene.lane[eLaneCamera]->items;
	const SRect& lane = scene.at.lane[eLaneCamera];
	CDrawList& d = ui.Draw();
	const std::vector<float> nothing;
	d.PushClip(lane);                                                       // blocks end at the view, dots may reach over it
	for (size_t i = 0; i < items.size(); ++i)
	{
		SRect r;
		if (items[i].kind == eItemCamKey || !BlockRect(s, axis, lane, items[i], r)) continue;
		Block(ui, r, items[i], 0.20f, hot.what == eOverShot && hot.first == (int)i);
		const SRect above = { r.x0, r.y0, r.x1, r.y1 - Height(r) * kDotsPart };       // the same for shots without keys: the names stand in one line
		BlockLabel(ui, above, lane, nothing, items[i].label, Mix(items[i].colour, kWhite, 0.65f));
		// A thin line from key to key shows what belongs together.
		for (size_t k = 1; k < scene.keys.size(); ++k)
		{
			if (items[scene.keys[k].first].index / kCamMaxKeys != items[i].index || items[scene.keys[k - 1].first].index / kCamMaxKeys != items[i].index) continue;
			d.Rect(MakeRect(scene.keys[k - 1].x1, floorf(scene.keys[k].y), scene.keys[k].x0 - scene.keys[k - 1].x1, 1), WithAlpha(items[i].colour, 0.55f));
		}
	}
	d.PopClip();
	for (int pass = 0; pass < 2; ++pass)                                   // selected ones last, on top
		for (size_t k = 0; k < scene.keys.size(); ++k)
		{
			const SDots& dot = scene.keys[k];
			bool selected = false;
			for (int i = dot.first; i <= dot.last; ++i) selected = selected || items[i].selected;
			if (selected == (pass == 1)) Dots(ui, dot, Mix(items[dot.first].colour, kWhite, 0.45f), selected, (hot.what == eOverKey || hot.what == eOverKeys) && hot.first == dot.first);
		}
	if (items.empty()) BlockLabel(ui, lane, lane, nothing, "no shots", kTextOff);
}

inline void SpeedText(float v, char* out, size_t cap) { snprintf(out, cap, "%gx", (double)v); }

inline void DrawSpeed(CContext& ui, const SEdState& s, const CEdTimeAxis& axis, const SEdProject& p, const CSpeedMap& speed, const SScene& scene, const SOver& hot)
{
	CDrawList& d = ui.Draw();
	const std::vector<SEdLaneItem>& items = scene.lane[eLaneSpeed]->items;
	const SRect& lane = scene.at.lane[eLaneSpeed];
	const float pad = ui.Px(kSpeedPad), one_y = floorf(SpeedY(scene, pad, 1)), end_x = Min(lane.x1, EdTimelineX(s, axis, axis.Length()));
	const float small_h = d.LineHeight(eFontSmall);
	if (p.speed.empty() || end_x <= lane.x0)
	{
		const float w = d.TextWidth(eFontSmall, "1x") + ui.Px(kBlockPadX);
		const SRect label = { lane.x0 + ui.Px(kBlockPadX), one_y - small_h * 0.5f, lane.x1, one_y + small_h * 0.5f };
		d.TextIn(eFontSmall, label, -1, 0, kTextOff, "1x");
		if (end_x > label.x0 + w) d.Rect(MakeRect(label.x0 + w, one_y, end_x - label.x0 - w, 1), WithAlpha(kColourSpeed, 0.45f));
		return;
	}
	d.Rect(MakeRect(lane.x0, one_y, end_x - lane.x0, 1), kTimelineGrid);
	// The curve: straight where the speed stands, a point every few pixels where it changes.
	std::vector<float> xy;
	const float step = AtLeast1(ui.Px(3));
	xy.push_back(lane.x0); xy.push_back(SpeedY(scene, pad, speed.SpeedAt(EdTimelineTime(s, axis, lane.x0))));
	const float first_x = EdTimelineX(s, axis, p.speed[0].t_us);            // flat up to the first key
	if (first_x > lane.x0 + 0.5f && first_x < end_x) { xy.push_back(first_x); xy.push_back(SpeedY(scene, pad, p.speed[0].v)); }
	for (size_t k = 0; k + 1 < p.speed.size(); ++k)
	{
		const float a = EdTimelineX(s, axis, p.speed[k].t_us), b = EdTimelineX(s, axis, p.speed[k + 1].t_us);
		if (b < lane.x0 || a > end_x) continue;
		const bool flat = p.speed[k].v == p.speed[k + 1].v;
		for (float x = a; ; x += step)
		{
			const bool last = flat ? x > a : x >= b;
			const float px = last ? b : x;
			if (px > xy[xy.size() - 2] + 0.5f && px < end_x) { xy.push_back(px); xy.push_back(SpeedY(scene, pad, last ? p.speed[k + 1].v : speed.SpeedAt(EdTimelineTime(s, axis, px)))); }
			if (last || x > end_x) break;
			if (x < lane.x0 - step) x += floorf((lane.x0 - x) / step - 1) * step;
		}
	}
	xy.push_back(end_x); xy.push_back(SpeedY(scene, pad, speed.SpeedAt(EdTimelineTime(s, axis, end_x))));
	// What lies between the curve and 1x, in strips.
	size_t j = 0;
	for (float x = lane.x0; x < end_x; x += step)
	{
		const float w = Min(step, end_x - x), middle = x + w * 0.5f;
		while (j + 4 < xy.size() && xy[j + 2] < middle) j += 2;
		const float dx = xy[j + 2] - xy[j], y = Snap(dx > 0 ? xy[j + 1] + (xy[j + 3] - xy[j + 1]) * (middle - xy[j]) / dx : xy[j + 1]);
		if (y != one_y) d.Rect(MakeRect(x, Min(y, one_y), w, fabsf(y - one_y)), WithAlpha(kColourSpeed, kTimelineGraphFill));
	}
	d.Polyline(&xy[0], (int)(xy.size() / 2), AtLeast1(ui.Px(kTimelineGraphLine)), kColourSpeed, false);
	// The dots, and beside them the speeds where there is room.
	const float r = ui.Px(kDotRSelected);
	float free_x = lane.x0;
	for (size_t k = 0; k < scene.speed_keys.size(); ++k)
	{
		const SDots& dot = scene.speed_keys[k];
		bool selected = false;
		for (int i = dot.first; i <= dot.last; ++i) selected = selected || items[i].selected;
		Dots(ui, dot, Mix(kColourSpeed, kWhite, 0.35f), selected, (hot.what == eOverSpeedKey || hot.what == eOverSpeedKeys) && hot.first == dot.first);
		if (dot.first != dot.last) { free_x = dot.x1 + r; continue; }
		char text[16];
		SpeedText(p.speed[items[dot.first].index].v, text, sizeof(text));
		const SRect ink = d.TextInk(eFontSmall, text);
		const float w = Width(ink) + 6, h = Height(ink) + 4, next = k + 1 < scene.speed_keys.size() ? scene.speed_keys[k + 1].x0 - r : end_x;
		float y = dot.y - h * 0.5f;
		if (y < lane.y0) y = lane.y0;
		if (y + h > lane.y1) y = lane.y1 - h;
		// At its right, else at its left.
		float x = dot.x1 + r + ui.Px(2);
		if (x + w > next) x = dot.x0 - r - ui.Px(2) - w;
		if (x < free_x || x + w > lane.x1) { free_x = dot.x1 + r; continue; }
		d.RoundRect(MakeRect(Snap(x), Snap(y), w, h), ui.Px(3), kPlate);
		d.Text(eFontSmall, Snap(x + 3 - ink.x0), Snap(y + 2 - ink.y0), Mix(kColourSpeed, kWhite, 0.65f), text);
		free_x = Max(x + w, dot.x1 + r);
	}
}

inline void DrawRanges(CContext& ui, const SEdState& s, const CEdTimeAxis& axis, const SScene& scene, const SOver& hot)
{
	CDrawList& d = ui.Draw();
	const std::vector<SEdLaneItem>& items = scene.lane[eLaneRange]->items;
	const SRect& lane = scene.at.lane[eLaneRange];
	const std::vector<float> nothing;
	for (size_t i = 0; i < items.size(); ++i)
	{
		SRect r;
		if (!BlockRect(s, axis, lane, items[i], r)) continue;
		const bool mine = hot.first == (int)i;
		Block(ui, r, items[i], 0.22f, mine && hot.what == eOverRange);
		for (int k = 0; k < 2; ++k)
		{
			const bool dragged = s.drag.kind == (k == 0 ? eDragRangeIn : eDragRangeOut) && s.drag.index == items[i].index;
			const bool is_hot = dragged || (mine && hot.what == (k == 0 ? eOverRangeIn : eOverRangeOut));
			const float w = Min(Snap(ui.Px(kEdgeW) * (is_hot ? 1.7f : 1)), Max(1, Width(r) * 0.5f)), x = k == 0 ? r.x0 : r.x1 - w;
			d.RoundRect(MakeRect(x, r.y0, w, Height(r)), Min(w * 0.5f, ui.Px(2)), is_hot ? kAccentHot : items[i].selected ? kAccent : items[i].colour);
		}
		SRect label = { r.x0 + ui.Px(kEdgeW), r.y0, r.x1 - ui.Px(kEdgeW), r.y1 };
		BlockLabel(ui, label, lane, nothing, items[i].label, Mix(items[i].colour, kWhite, 0.65f));
	}
	if (items.empty()) BlockLabel(ui, lane, lane, nothing, "no ranges", kTextOff);
}

// The parts that a step of the ruler is cut into by its small ticks.
inline int StepParts(int64_t step_us)
{
	const int64_t s = step_us / kSecondUs;
	return s == 30 ? 3 : s == 1800 || s == 3600 ? 6 : 5;
}

// The step of a scale that shows visible_us over width pixels with labels of label_w.
inline int64_t ScaleStep(int64_t visible_us, float width, float label_w)
{
	// The toolkit's table wants 80 pixels a label; the width is told to it in units of which a label needs 80.
	const float step = RulerStepSeconds((float)(visible_us / kMsUs) / 1000.f, width * 80 / label_w);
	return (int64_t)floorf(step * 1000.f + 0.5f) * kMsUs;
}

inline int StepDecimals(int64_t step_us) { return step_us >= kSecondUs ? 0 : step_us >= kSecondUs / 10 ? 1 : 2; }

struct SKeepOff { SRect r[2]; int count; };
inline bool Covered(const SKeepOff& keep, float x0, float x1)
{
	for (int i = 0; i < keep.count; ++i) if (x0 < keep.r[i].x1 && keep.r[i].x0 < x1) return true;
	return false;
}

// Demo time under the lanes, with its lines through them.
inline void DrawRuler(CContext& ui, const SEdState& s, const CEdTimeAxis& axis, const SScene& scene, const SKeepOff& keep, bool lines)
{
	CDrawList& d = ui.Draw();
	const SRect& r = scene.at.ruler;
	const bool hours = axis.Length() >= 3600 * kSecondUs;
	const float label_w = d.TextWidth(eFontSmall, hours ? "00:00:00.00" : "00:00.00") + ui.Px(kLabelGap);
	const int64_t step = ScaleStep(MsToUs(s.map.ticks_visible), Width(r), label_w);
	const int parts = StepParts(step);
	const int64_t small_step = step / parts;
	const bool small_shown = (float)small_step / 1000.f * Width(r) / s.map.ticks_visible >= ui.Px(kTickMinPx);
	const int64_t last = EdTimelineTime(s, axis, r.x1);
	float free_x = r.x0;
	// The walk is by demo time, so that the labels are round everywhere; a gap is stepped over in one go.
	for (int64_t n = (EdTimelineTime(s, axis, r.x0) + small_step - 1) / small_step; n * small_step <= last; ++n)
	{
		const int64_t t = n * small_step;
		if (const int64_t* gap = axis.GapAt(t)) { n = (gap[1] + small_step - 1) / small_step - 1; continue; }
		const bool big = n % parts == 0;
		if (!big && !small_shown) { n += parts - 1 - n % parts; continue; }
		const float x = floorf(EdTimelineX(s, axis, t));
		if (lines) { if (big) d.Rect(MakeRect(x, scene.at.area.y0, 1, r.y0 - scene.at.area.y0), kTimelineGrid); continue; }
		d.Rect(MakeRect(x, r.y0, 1, big ? Height(r) * 0.45f : ui.Px(kTickH)), WithAlpha(kTextDim, big ? 0.8f : 0.45f));
		if (!big) continue;
		char text[32];
		EdTimeText(t, StepDecimals(step), !hours, text, sizeof(text));
		const float w = d.TextWidth(eFontSmall, text), x0 = x + ui.Px(kTimelineLabelDx) + 1;
		if (x0 < free_x || x0 + w > r.x1 || Covered(keep, x0 - ui.Px(4), x0 + w + ui.Px(4))) continue;
		const SRect box = { x0, r.y0, x0 + w + 1, r.y1 };
		d.TextIn(eFontSmall, box, -1, 0, kTextDim, text);
		free_x = x0 + w + ui.Px(kLabelGap) * 0.5f;
	}
}

// Film time under it: round film times where they fall, so its labels crowd where the film runs fast.
inline void DrawFilm(CContext& ui, const SEdState& s, const CEdTimeAxis& axis, const CSpeedMap& speed, const SScene& scene, const SKeepOff& keep)
{
	CDrawList& d = ui.Draw();
	const SRect& r = scene.at.film;
	d.Rect(MakeRect(r.x0, r.y0, Width(r), 1), WithAlpha(kColourSpeed, 0.25f));
	const int64_t f0 = speed.FilmOfDemo(EdTimelineTime(s, axis, r.x0)), f1 = speed.FilmOfDemo(EdTimelineTime(s, axis, r.x1));
	if (f1 <= f0) return;
	const bool hours = speed.FilmOfDemo(axis.Length()) >= 3600 * kSecondUs;
	const float label_w = d.TextWidth(eFontSmall, hours ? "00:00:00.00" : "00:00.00") + ui.Px(kLabelGap);
	const int64_t step = ScaleStep(f1 - f0, Width(r), label_w);
	float free_x = r.x0, tick_x = -1e30f;
	for (int64_t n = (f0 + step - 1) / step; n * step <= f1; ++n)
	{
		const float x = floorf(EdTimelineX(s, axis, speed.DemoOfFilm(n * step)));
		if (x < tick_x + ui.Px(kTickMinPx)) continue;
		tick_x = x;
		d.Rect(MakeRect(x, r.y0, 1, Height(r) * 0.45f), WithAlpha(kColourSpeed, 0.7f));
		char text[32];
		EdTimeText(n * step, StepDecimals(step), !hours, text, sizeof(text));
		const float w = d.TextWidth(eFontSmall, text), x0 = x + ui.Px(kTimelineLabelDx) + 1;
		if (x0 < free_x || x0 + w > r.x1 || Covered(keep, x0 - ui.Px(4), x0 + w + ui.Px(4))) continue;
		const SRect box = { x0, r.y0, x0 + w + 1, r.y1 };
		d.TextIn(eFontSmall, box, -1, 0, WithAlpha(Mix(kColourSpeed, kWhite, 0.4f), 0.8f), text);
		// A whole label's room: film times are not evenly spread, and beside a gap or in a slow part two short labels would touch.
		free_x = x0 + Max(label_w, w + ui.Px(kLabelGap) * 0.5f);
	}
}

// ---------------------------------------------------------------------------------------------
// Hover texts
// ---------------------------------------------------------------------------------------------

inline void StretchText(int64_t t0_us, int64_t t1_us, std::string& out)
{
	char a[32], b[32], n[32];
	EdTimeText(t0_us, 1, false, a, sizeof(a)); EdTimeText(t1_us, 1, false, b, sizeof(b)); LengthText(t1_us - t0_us, n, sizeof(n));
	out += " \xB7 "; out += a; out += " to "; out += b; out += " ("; out += n; out += ")";
}

inline void HoverText(const IEdModel& m, const SEdProject& p, const SScene& scene, const SOver& over, std::string& out)
{
	char text[256], number[32];
	out.clear();
	if (over.what == eOverEmpty) return;
	const int id = over.what == eOverSegment ? eLaneSegment : over.what == eOverMark || over.what == eOverMarks ? eLaneEvents :
		over.what == eOverShot || over.what == eOverKey || over.what == eOverKeys ? eLaneCamera : over.what == eOverSpeedKey || over.what == eOverSpeedKeys ? eLaneSpeed : eLaneRange;
	const std::vector<SEdLaneItem>& items = scene.lane[id]->items;
	const SEdLaneItem& item = items[over.first];
	switch (over.what)
	{
	case eOverSegment:
	{
		SEdSegment segment;
		m.Segment(item.index, segment);
		out = segment.kind == eSegMenu ? "Menu" : segment.kind == eSegLoading ? "Loading" : segment.kind == eSegSequence ? "Sequence" : segment.kind == eSegGap ? "The PC slept" : "Level";
		if (segment.level[0]) { out += " "; out += segment.level; }
		StretchText(segment.t0_us, segment.t1_us, out);
		if (segment.kind == eSegLevel && !segment.installed) out += " \xB7 not installed here";
		if (item.hatched) out += " \xB7 not sealed";
		break;
	}
	case eOverMark:
		EdEventText(m, item, text, sizeof(text));
		out = text;
		break;
	case eOverMarks:
		snprintf(text, sizeof(text), "%d events: ", over.last - over.first + 1);
		out = text;
		for (int i = over.first; i <= over.last; ++i)
		{
			if (i - over.first == 4) { snprintf(text, sizeof(text), " and %d more", over.last - i + 1); out += text; break; }
			if (i > over.first) out += ", ";
			out += EventStyle(items[i].kind).name;
		}
		out += " \xB7 click to zoom in";
		break;
	case eOverShot:
		out = std::string("Shot ") + p.shots[item.index].name + " \xB7 " + kShotKind[ShotKind(item.kind)];
		StretchText(item.t0_us, item.t1_us, out);
		break;
	case eOverKey:
		EdTimeText(item.t0_us, 3, false, number, sizeof(number));
		snprintf(text, sizeof(text), "Key %d of %d \xB7 %s", item.index % kCamMaxKeys + 1, (int)p.shots[item.index / kCamMaxKeys].path.key.size(), number);
		out = text;
		break;
	case eOverKeys: case eOverSpeedKeys:
		snprintf(text, sizeof(text), "%d keys \xB7 click to zoom in", over.last - over.first + 1);
		out = text;
		break;
	case eOverSpeedKey:
		EdTimeText(item.t0_us, 3, false, number, sizeof(number));
		snprintf(text, sizeof(text), "Speed %gx \xB7 %s", (double)p.speed[item.index].v, number);
		out = text;
		break;
	default:
		out = std::string(over.what == eOverRangeIn ? "Start of " : over.what == eOverRangeOut ? "End of " : "Range ") + p.ranges[item.index].name;
		StretchText(item.t0_us, item.t1_us, out);
	}
}

}   // namespace lane_detail

// ---------------------------------------------------------------------------------------------
// The axis and the view
// ---------------------------------------------------------------------------------------------

CEdTimeAxis::CEdTimeAxis(const IEdModel& m)
{
	SEdInfo info = {};
	m.Info(info);
	m_length = lane_detail::Hold(info.length_us, 0, srmui::kCamMaxTime);      // a damaged file may claim thousands of years
	int64_t folded = 0;
	for (int i = 0, n = m.SegmentCount(); i < n; ++i)
	{
		SEdSegment s;
		m.Segment(i, s);
		if (s.kind != eSegGap || s.t1_us <= s.t0_us || s.t0_us < 0 || s.t1_us > m_length || (!m_gap.empty() && s.t0_us < m_gap.back().t[1])) continue;
		const SGap gap = { { s.t0_us, s.t1_us }, s.t0_us - folded };
		m_gap.push_back(gap);
		folded += s.t1_us - s.t0_us;
	}
}

int64_t CEdTimeAxis::ToLine(int64_t t_us) const
{
	for (size_t i = m_gap.size(); i-- > 0; )
		if (t_us >= m_gap[i].t[0]) return t_us < m_gap[i].t[1] ? m_gap[i].line : m_gap[i].line + (t_us - m_gap[i].t[1]);
	return t_us;
}

int64_t CEdTimeAxis::ToDemo(int64_t line_us) const
{
	for (size_t i = m_gap.size(); i-- > 0; ) if (line_us >= m_gap[i].line) return m_gap[i].t[1] + (line_us - m_gap[i].line);
	return line_us;
}

const int64_t* CEdTimeAxis::GapAt(int64_t t_us) const
{
	for (size_t i = 0; i < m_gap.size(); ++i) if (t_us >= m_gap[i].t[0] && t_us < m_gap[i].t[1]) return m_gap[i].t;
	return 0;
}

float EdTimelineX(const SEdState& s, const CEdTimeAxis& axis, int64_t t_us) { return lane_detail::LineX(s, axis.ToLine(t_us)); }

int64_t EdTimelineTime(const SEdState& s, const CEdTimeAxis& axis, float x)
{
	return axis.ToDemo(lane_detail::Hold(lane_detail::LineAt(s, x), 0, axis.LineLength()));
}

void EdTimelineZoom(SEdState& s, const CEdTimeAxis& axis, float x, float factor)
{
	using namespace lane_detail;
	if (!(factor > 0) || s.map.x1 <= s.map.x0) return;
	KeepOnTake(s, axis);
	const int64_t anchor = LineAt(s, x);
	s.map.ticks_visible /= factor;
	KeepOnTake(s, axis);                                         // holds the width to its limits
	s.map_origin_us = anchor - MsToUs(XToTick(s.map, x));
	KeepOnTake(s, axis);
}

void EdTimelineShow(SEdState& s, const CEdTimeAxis& axis, int64_t t0_us, int64_t t1_us)
{
	using namespace lane_detail;
	const int64_t a = axis.ToLine(t0_us), b = axis.ToLine(t1_us);
	s.map.ticks_visible = Max((float)(b - a) / 1000.f, kMinVisibleMs);
	s.map_origin_us = a;
	if (MsToUs(s.map.ticks_visible) > b - a) s.map_origin_us -= (MsToUs(s.map.ticks_visible) - (b - a)) / 2;      // too close together: in the middle
	KeepOnTake(s, axis);
}

int EdPlaySpeedIndex(float speed)
{
	int best = 0;
	for (int i = 1; i < kEdPlaySpeeds; ++i) if (fabsf(kEdPlaySpeed[i] - speed) < fabsf(kEdPlaySpeed[best] - speed)) best = i;
	return best;
}

// ---------------------------------------------------------------------------------------------
// Texts
// ---------------------------------------------------------------------------------------------

void EdTimeText(int64_t t_us, int decimals, bool short_form, char* out, size_t cap)
{
	const bool negative = t_us < 0;
	if (negative) t_us = -t_us;
	const long long s = (long long)(t_us / 1000000);
	long long part = (long long)(t_us % 1000000);
	char head[40], tail[16] = "";
	if (short_form && s < 3600) snprintf(head, sizeof(head), "%02lld:%02lld", s / 60, s % 60);
	else snprintf(head, sizeof(head), "%02lld:%02lld:%02lld", s / 3600, s / 60 % 60, s % 60);
	if (decimals > 6) decimals = 6;
	if (decimals > 0)
	{
		for (int i = decimals; i < 6; ++i) part /= 10;
		snprintf(tail, sizeof(tail), ".%0*lld", decimals, part);
	}
	snprintf(out, cap, "%s%s%s", negative ? "-" : "", head, tail);
}

void EdEventText(const IEdModel& m, const SEdLaneItem& item, char* out, size_t cap)
{
	SEdMark mark;
	m.Mark(item.index, mark);
	const char* name = lane_detail::EventStyle(item.kind).name;
	char time[32], run[48] = "";
	EdTimeText(mark.t_us, 3, false, time, sizeof(time));
	// The run that is on at the mark: from the last start before it, if nothing ended it.
	int64_t start = -1;
	for (int i = 0, n = m.MarkCount(); i < n; ++i)
	{
		SEdMark before;
		m.Mark(i, before);
		if (before.t_us >= mark.t_us) break;
		if (before.kind == eMarkRunStart) start = before.t_us;
		else if (before.kind == eMarkFinish || before.kind == eMarkTimerReset) start = -1;
	}
	if (start >= 0) { char since[32]; EdTimeText(mark.t_us - start, 3, true, since, sizeof(since)); snprintf(run, sizeof(run), " \xB7 RTA %s", since); }
	snprintf(out, cap, "%s%s%s \xB7 %s%s%s", name, mark.text[0] ? ": " : "", mark.text, time, run, mark.unsealed ? " \xB7 not sealed" : "");
}

// ---------------------------------------------------------------------------------------------
// The lanes
// ---------------------------------------------------------------------------------------------

void EdTimelineBuild(const SEdState& s, const SEdProject& p, const IEdModel& m, std::vector<SEdLane>& out)
{
	using namespace lane_detail;
	out.clear();
	out.resize(eLaneCount);
	for (int i = 0; i < eLaneCount; ++i) { out[i].id = i; Copy(out[i].title, kLaneTitle[i]); out[i].height = kLaneH[i]; }
	SEdInfo info = {};
	m.Info(info);

	for (int i = 0, n = m.SegmentCount(); i < n; ++i)
	{
		SEdSegment segment;
		m.Segment(i, segment);
		SEdLaneItem item = {};
		item.kind = segment.kind; item.index = i; item.t0_us = segment.t0_us; item.t1_us = segment.t1_us;
		switch (segment.kind)
		{
		case eSegMenu:     item.colour = kColourMenu; Copy(item.label, "menu"); break;
		case eSegLoading:  item.colour = kColourLoading; Copy(item.label, "loading"); break;
		case eSegSequence: item.colour = kColourSequence; Copy(item.label, "sequence"); break;
		case eSegGap:      item.colour = kText; LengthText(segment.t1_us - segment.t0_us, item.label, sizeof(item.label)); break;
		default:
			item.colour = segment.installed ? kColourLevel : kError;
			snprintf(item.label, sizeof(item.label), segment.installed ? "%s" : "%.15s, not installed", segment.level);
		}
		// The unsealed tail is hatched: a segment that reaches into it is two items.
		if (segment.kind != eSegGap && segment.t1_us > info.sealed_us)
		{
			if (segment.t0_us < info.sealed_us) { item.t1_us = info.sealed_us; out[eLaneSegment].items.push_back(item); item.t0_us = info.sealed_us; item.t1_us = segment.t1_us; }
			item.hatched = true;
		}
		out[eLaneSegment].items.push_back(item);
	}

	// Marks. A save and the quick load right after it are one hard reload; a "save loaded" that only repeats a quick load is left out.
	const int marks = m.MarkCount();
	std::vector<SEdMark> mark(marks > 0 ? marks : 0);
	std::vector<int> kind(mark.size());
	for (int i = 0; i < marks; ++i) { m.Mark(i, mark[i]); kind[i] = mark[i].kind; }
	// The quick loads by name and time, so that a "save loaded" finds its quick load in a few steps: a demo may have 65 536
	// marks, and a walk over all within 60 s of each quick load would cost a frame tens of milliseconds.
	std::vector<int> load;
	for (int i = 0; i < marks; ++i)
	{
		if (mark[i].kind != eMarkQuickLoad) continue;
		load.push_back(i);
		for (int j = i; j-- > 0 && mark[i].t_us - mark[j].t_us <= kEdHardReloadUs; )
		{
			if (mark[j].kind == eMarkQuickLoad) break;
			if (mark[j].kind == eMarkSaveWritten) { kind[i] = eItemHardReload; kind[j] = 0; break; }
		}
	}
	const auto before = [&mark](int a, int b) { const int c = strcmp(mark[a].text, mark[b].text); return c < 0 || (c == 0 && mark[a].t_us < mark[b].t_us); };
	std::sort(load.begin(), load.end(), before);
	for (int j = 0; j < marks && !load.empty(); ++j)
	{
		if (mark[j].kind != eMarkSaveLoaded) continue;
		// The first quick load of that name not earlier than 60 s before; times from a file may lie at the ends of the range.
		const int64_t t = mark[j].t_us, from = t < INT64_MIN + kSameLoadUs ? INT64_MIN : t - kSameLoadUs, to = t > INT64_MAX - kSameLoadUs ? INT64_MAX : t + kSameLoadUs;
		const std::vector<int>::const_iterator i = std::lower_bound(load.begin(), load.end(), j, [&mark, from](int a, int b)
			{ const int c = strcmp(mark[a].text, mark[b].text); return c < 0 || (c == 0 && mark[a].t_us < from); });
		if (i != load.end() && !strcmp(mark[*i].text, mark[j].text) && mark[*i].t_us <= to) kind[j] = 0;
	}
	for (int i = 0; i < marks; ++i)
	{
		if (!kind[i]) continue;
		const SEventStyle& style = EventStyle(kind[i]);
		SEdLaneItem item = {};
		item.kind = kind[i]; item.index = i; item.t0_us = item.t1_us = mark[i].t_us;
		item.colour = style.colour; item.label[0] = style.letter; item.hatched = mark[i].unsealed;
		out[eLaneEvents].items.push_back(item);
	}

	const bool shot_selected = s.sel.kind == eSelShot || s.sel.kind == eSelKeys;
	for (int i = 0; i < (int)p.shots.size(); ++i)
	{
		const SCamShot& shot = p.shots[i];
		SEdLaneItem item = {};
		item.kind = shot.kind; item.index = i; item.t0_us = shot.t_in; item.t1_us = shot.t_out;
		item.colour = kColourShot[ShotKind(shot.kind)];
		snprintf(item.label, sizeof(item.label), "%.31s", shot.name[0] ? shot.name : kShotKind[ShotKind(shot.kind)]);
		item.selected = shot_selected && s.sel.shot == i;
		out[eLaneCamera].items.push_back(item);
		// The keys of a freeze shot are in film time after t_in, where the world stands: they have no place in demo time.
		if (shot.kind != eShotPath) continue;
		const size_t from = out[eLaneCamera].items.size();
		for (int k = 0; k < (int)shot.path.key.size() && k < kCamMaxKeys; ++k)
		{
			SEdLaneItem key = {};
			key.kind = eItemCamKey; key.index = EdCamKeyItem(i, k); key.t0_us = key.t1_us = shot.t_first + shot.path.key[k].t_us;
			key.colour = item.colour;
			out[eLaneCamera].items.push_back(key);
		}
		if (s.sel.kind == eSelKeys && s.sel.shot == i)
			for (size_t k = 0; k < s.sel.keys.size(); ++k)
				if (s.sel.keys[k] >= 0 && from + s.sel.keys[k] < out[eLaneCamera].items.size()) out[eLaneCamera].items[from + s.sel.keys[k]].selected = true;
	}

	for (int i = 0; i < (int)p.speed.size(); ++i)
	{
		SEdLaneItem item = {};
		item.kind = eItemSpeedKey; item.index = i; item.t0_us = item.t1_us = p.speed[i].t_us; item.colour = kColourSpeed;
		SpeedText(p.speed[i].v, item.label, sizeof(item.label));
		item.selected = s.sel.kind == eSelSpeed && s.sel.index == i;
		out[eLaneSpeed].items.push_back(item);
	}

	for (int i = 0; i < (int)p.ranges.size(); ++i)
	{
		SEdLaneItem item = {};
		item.kind = eItemRange; item.index = i; item.t0_us = p.ranges[i].t_in; item.t1_us = p.ranges[i].t_out; item.colour = kColourRange;
		Copy(item.label, p.ranges[i].name);
		item.selected = s.sel.kind == eSelRange && s.sel.index == i;
		out[eLaneRange].items.push_back(item);
	}
}

// ---------------------------------------------------------------------------------------------
// The panel
// ---------------------------------------------------------------------------------------------

void EdTimelinePanel(srmui::ui::CContext& ui, const srmui::ui::SRect& r, const std::vector<SEdLane>& lanes, const SEdProject& p,
                     const IEdModel& m, SEdState& s, std::vector<SEdCmd>& out)
{
	using namespace lane_detail;
	if (Width(r) <= 0 || Height(r) <= 0) return;
	CDrawList& d = ui.Draw();
	const SInput& in = ui.Input();
	Panel(ui, r);
	const CEdTimeAxis axis(m);
	CSpeedMap speed;
	const bool film = !p.speed.empty() && speed.Build(&p.speed[0], (int)p.speed.size());
	SLayout at;
	MakeLayout(ui, r, lanes, film, at);
	s.map.x0 = at.area.x0; s.map.x1 = at.area.x1;
	KeepOnTake(s, axis);

	// The view: the wheel zooms around the pointer, the middle button pans, the playhead is kept in sight when it moved. A drag
	// holds the view still.
	SMemory& memory = Memory(ui, s.play.t_us);
	const bool inside = ui.PointerIn(r), dragging_any = s.drag.kind != eDragNone;
	if (in.wheel != 0 && inside && !dragging_any) EdTimelineZoom(s, axis, Max(s.map.x0, Min(s.map.x1, in.mouse_x)), powf(kTimelineZoomStep, in.wheel));
	if (!in.down[2] || dragging_any) memory.pan = false;
	else if (in.mouse_valid && in.pressed[2] && inside) { memory.pan = true; memory.pan_x = in.mouse_x; }
	else if (memory.pan && in.mouse_valid)
	{
		s.map_origin_us -= MsToUs((in.mouse_x - memory.pan_x) * s.map.ticks_visible / (s.map.x1 - s.map.x0));
		memory.pan_x = in.mouse_x;
		KeepOnTake(s, axis);
	}
	if (s.play.t_us != memory.shown_us && !dragging_any && !memory.pan && !(in.down[0] && inside)) KeepInSight(s, axis, axis.ToLine(s.play.t_us));
	memory.shown_us = s.play.t_us;

	// The pointer. One widget holds the whole panel; what it hit is found from the place.
	ui.PushId("timeline");
	const Id body = ui.MakeId("body");
	bool hovered = false, held = false;
	ui.Behave(body, r, hovered, held);
	SScene scene;
	MakeScene(ui, s, axis, p, lanes, at, scene);
	const bool pressed = ui.Pressed(body);
	if (pressed && !dragging_any) PressOn(OverAt(ui, s, axis, scene, ui.PressX(), ui.PressY()), ui.PressX(), scene, axis, p, in, s, out);
	SOver pressed_on = { eOverEmpty, -1, -1 };
	if (OwnDrag(s))
	{
		pressed_on = OverAt(ui, s, axis, scene, ui.PressX(), ui.PressY());
		MoveDrag(ui, axis, p, pressed, s, out);
		if (!in.down[0])
		{
			const int64_t origin = s.map_origin_us;
			const float visible = s.map.ticks_visible;
			EndDrag(pressed_on, scene, axis, in, s, out);
			if (origin != s.map_origin_us || visible != s.map.ticks_visible) { scene = SScene(); MakeScene(ui, s, axis, p, lanes, at, scene); }
		}
	}
	const bool dragging = OwnDrag(s) && in.down[0];
	const bool ghost = dragging && s.drag.kind == eDragPlayhead && (s.drag.start[eMoved] != 0 || pressed_on.what == eOverEmpty || pressed_on.what == eOverSegment);
	SOver hot = { eOverEmpty, -1, -1 };
	if (dragging && s.drag.kind != eDragPlayhead)
	{
		// What is dragged stays lit, wherever the pointer is.
		const int id = s.drag.kind == eDragKeys ? eLaneCamera : s.drag.kind == eDragSpeedKey ? eLaneSpeed : eLaneRange;
		const int index = s.drag.kind == eDragKeys ? EdCamKeyItem(s.drag.axis, s.drag.index) : s.drag.index;
		if (const SEdLane* lane = scene.lane[id])
			for (size_t i = 0; i < lane->items.size(); ++i)
				if (lane->items[i].index == index && (id != eLaneCamera || lane->items[i].kind == eItemCamKey))
				{
					hot.what = s.drag.kind == eDragKeys ? eOverKey : s.drag.kind == eDragSpeedKey ? eOverSpeedKey : s.drag.kind == eDragRangeIn ? eOverRangeIn : eOverRangeOut;
					hot.first = hot.last = (int)i;
				}
	}
	else if (hovered && !ghost && !memory.pan) hot = OverAt(ui, s, axis, scene, in.mouse_x, in.mouse_y);

	// The bubbles in the ruler come first, because the labels keep clear of them.
	const float text_h = d.LineHeight(eFontSmall), bubble_h = Min(Max(ui.Px(kTimelineBubbleH) - 2, Snap(text_h)), Height(at.ruler)), ruler_y = (at.ruler.y0 + at.ruler.y1) * 0.5f;
	const SRect bubble_area = { at.area.x0 - ui.Px(kTitleGap) * 0.5f, at.ruler.y0, r.x1 - ui.Px(4), at.ruler.y1 };
	const float play_x = EdTimelineX(s, axis, s.play.t_us);
	const bool play_shown = play_x >= at.area.x0 - 0.5f && play_x <= at.area.x1 + 0.5f;
	char play_text[32], guide_text[64], film_text[32];
	EdTimeText(s.play.t_us, 3, false, play_text, sizeof(play_text));
	SKeepOff keep = {}, film_keep = {};
	SRect play_bubble = PlateAt(ui, bubble_area, play_x, ruler_y, bubble_h, play_text), guide_bubble = {};
	// The guide: the ghost playhead, or the time of what is dragged.
	int64_t guide_t = 0;
	const bool guide = ghost || (dragging && s.drag.kind != eDragPlayhead && s.drag.start[eMoved] != 0 && DraggedTime(s.drag, p, guide_t));
	Color guide_colour = kAccentHot;
	if (guide)
	{
		EdTimeText(ghost ? s.drag.start_t : guide_t, 3, false, guide_text, sizeof(guide_text));
		if (ghost) guide_t = s.drag.start_t;
		else
		{
			const int64_t delta = guide_t - s.drag.start_t;
			const size_t n = strlen(guide_text);
			snprintf(guide_text + n, sizeof(guide_text) - n, "  %c%lld.%03lld s", delta < 0 ? '-' : '+', (long long)((delta < 0 ? -delta : delta) / kSecondUs), (long long)((delta < 0 ? -delta : delta) / kMsUs % 1000));
			guide_colour = s.drag.kind == eDragKeys && s.drag.axis < (int)p.shots.size() ? Mix(kColourShot[ShotKind(p.shots[s.drag.axis].kind)], kWhite, 0.3f) : s.drag.kind == eDragSpeedKey ? kColourSpeed : kColourRange;
		}
		guide_bubble = PlateAt(ui, bubble_area, EdTimelineX(s, axis, guide_t), ruler_y, bubble_h, guide_text);
		keep.r[keep.count++] = guide_bubble;
	}
	const bool play_bubble_shown = play_shown && !(guide && Covered(keep, play_bubble.x0 - 2, play_bubble.x1 + 2));
	if (play_bubble_shown) keep.r[keep.count++] = play_bubble;
	SRect film_bubble = {};
	if (film && play_shown)
	{
		EdTimeText(speed.FilmOfDemo(s.play.t_us), 3, false, film_text, sizeof(film_text));
		film_bubble = PlateAt(ui, bubble_area, play_x, (at.film.y0 + at.film.y1) * 0.5f, Min(bubble_h, Height(at.film)), film_text);
		film_keep.r[film_keep.count++] = film_bubble;
	}

	d.PushClip(r);
	// Titles and the beds of the lanes, up to the end of the take.
	const float end_x = Max(at.area.x0, Min(at.area.x1, EdTimelineX(s, axis, axis.Length())));
	for (size_t i = 0; i < lanes.size(); ++i)
	{
		if (lanes[i].id < 0 || lanes[i].id >= eLaneCount || !scene.lane[lanes[i].id]) continue;
		const SRect& lane = at.lane[lanes[i].id];
		const SRect title = { at.title_x, lane.y0, at.area.x0, lane.y1 };
		Caption(ui, title, lanes[i].title);
		d.Rect(MakeRect(at.area.x0, lane.y0, end_x - at.area.x0, Height(lane)), kLaneFill);
		if (end_x < at.area.x1) d.Rect(MakeRect(end_x, lane.y0, at.area.x1 - end_x, Height(lane)), kAfterEnd);
	}
	const SRect time_title = { at.title_x, at.ruler.y0, at.area.x0, at.ruler.y1 }, film_title = { at.title_x, at.film.y0, at.area.x0, at.film.y1 };
	Caption(ui, time_title, "time");
	if (film) Caption(ui, film_title, "film");

	// Dots at the ends of the view may reach over the sides by their size.
	const float over_side = ui.Px(kDotRSelected) + ui.Px(kTimelinePipHotGap) + 1;
	const SRect body_clip = { at.area.x0 - over_side, r.y0, at.area.x1 + over_side, r.y1 }, flat_clip = { at.area.x0, r.y0, at.area.x1, r.y1 };
	d.PushClip(flat_clip);
	DrawRuler(ui, s, axis, scene, keep, true);
	if (scene.lane[eLaneSegment]) DrawSegments(ui, s, axis, scene, hot);
	if (scene.lane[eLaneRange]) DrawRanges(ui, s, axis, scene, hot);
	d.PopClip();
	d.PushClip(body_clip);
	if (scene.lane[eLaneEvents]) DrawEvents(ui, s, axis, scene, hot);
	if (scene.lane[eLaneCamera]) DrawCamera(ui, s, axis, scene, hot);
	if (scene.lane[eLaneSpeed]) DrawSpeed(ui, s, axis, p, speed, scene, hot);
	d.PopClip();
	DrawRuler(ui, s, axis, scene, keep, false);
	if (film) DrawFilm(ui, s, axis, speed, scene, film_keep);

	// The pointer's time, faintly; the playhead; the guide on top.
	const float lanes_y0 = at.area.y0, line_w = AtLeast1(ui.Px(kTimelinePlayheadW));
	if (hovered && !dragging && in.mouse_x >= at.area.x0 && in.mouse_x <= end_x) d.Rect(MakeRect(floorf(in.mouse_x), lanes_y0, 1, at.ruler.y0 - lanes_y0), WithAlpha(kText, kTimelineHoverAlpha));
	if (play_shown)
	{
		const float x = floorf(play_x - line_w * 0.5f), y1 = film ? at.film.y0 : at.ruler.y0 + Height(at.ruler) * 0.5f;
		const Color colour = ghost ? WithAlpha(kAccent, 0.55f) : kAccent;
		d.Rect(MakeRect(x, r.y0 + 1, line_w, y1 - r.y0 - 1), colour);
		const float head = ui.Px(kPlayheadHead), middle = x + line_w * 0.5f;
		d.Triangle(middle - head, r.y0 + 1, middle + head, r.y0 + 1, middle, r.y0 + 1 + head, colour);
		if (play_bubble_shown) Bubble(ui, play_bubble, ghost ? Mix(kOnAccent, kAccent, 0.55f) : kAccent, kOnAccent, play_text);
		if (film)
		{
			d.RoundRect(film_bubble, Height(film_bubble) * 0.5f, kPlate);
			Bubble(ui, film_bubble, WithAlpha(kColourSpeed, 0.22f), Mix(kColourSpeed, kWhite, 0.5f), film_text);
		}
	}
	if (guide)
	{
		const float x = floorf(EdTimelineX(s, axis, guide_t) - line_w * 0.5f);
		d.Rect(MakeRect(x, lanes_y0, ghost ? line_w : 1, ruler_y - lanes_y0), ghost ? guide_colour : WithAlpha(guide_colour, 0.7f));
		Bubble(ui, guide_bubble, guide_colour, kOnAccent, guide_text);
	}
	d.PopClip();

	if (hot.what != eOverEmpty && !dragging)
	{
		std::string text;
		HoverText(m, p, scene, hot, text);
		ui.RequestTooltip(text.c_str());
	}
	ui.PopId();
}

// ---------------------------------------------------------------------------------------------
// The transport bar
// ---------------------------------------------------------------------------------------------

namespace lane_detail {

// The round arrow of the loop, which the atlas has no icon for.
inline bool LoopButton(CContext& ui, const SRect& r, bool on)
{
	CDrawList& d = ui.Draw();
	const Id id = ui.MakeId("loop");
	bool hovered = false, held = false;
	const bool clicked = ui.Behave(id, r, hovered, held);
	const float hot = ui.Animate(ui.MakeId("loop", 1), hovered ? 1.f : 0.f, kHoverSeconds);
	const float radius = Min(Width(r), Height(r)) * 0.5f, cx = (r.x0 + r.x1) * 0.5f, cy = (r.y0 + r.y1) * 0.5f;
	if (on) d.RoundRect(r, radius, WithAlpha(kAccent, kChipFill + (kChipFillHot - kChipFill) * hot));
	else if (hot > 0) d.RoundRect(r, radius, WithAlpha(kWidgetHot, hot));
	if (held && hovered) d.RoundRect(r, radius, kPressShade);
	const Color ink = on ? kAccentText : kText;
	const float rad = ui.Px(kLoopGlyphRadius), a = kLoopArcTo;
	d.Arc(cx, cy, rad, kLoopArcFrom, kLoopArcTo, ui.Px(kLoopGlyphLine), ink);
	const float px = cx + rad * sinf(a), py = cy - rad * cosf(a), tx = cosf(a), ty = sinf(a), head = ui.Px(kLoopHead), half = ui.Px(kLoopHeadHalf);
	d.Triangle(px + tx * head, py + ty * head, px + ty * half, py - tx * half, px - ty * half, py + tx * half, ink);
	if (hovered) ui.RequestTooltip(on ? "Loop the range: on" : "Loop the range");
	return clicked;
}

// A button with a word and the name of its key beside it, in the dim colour.
inline float KeyButtonWidth(CContext& ui, const char* word, const char* key)
{
	CDrawList& d = ui.Draw();
	float w = d.TextWidth(eFontSmall, word) + ui.Px(kTopBarButtonPadX) * 2;
	if (key && *key) w += ui.Px(kTopBarGapNear) + d.TextWidth(eFontSmall, key);
	return Snap(w);
}
inline bool KeyButton(CContext& ui, const SRect& r, const char* word, const char* key, const char* tip)
{
	CDrawList& d = ui.Draw();
	const Id id = ui.MakeId(word);
	bool hovered = false, held = false;
	const bool clicked = ui.Behave(id, r, hovered, held);
	const float hot = ui.Animate(ui.MakeId(word, 1), hovered ? 1.f : 0.f, kHoverSeconds);
	d.RoundRect(r, ui.Px(kRadiusWidget), Mix(kWidget, kWidgetHot, hot));
	if (held && hovered) d.RoundRect(r, ui.Px(kRadiusWidget), kPressShade);
	SRect text = { r.x0 + ui.Px(kTopBarButtonPadX), r.y0, r.x1 - ui.Px(kTopBarButtonPadX), r.y1 };
	d.TextIn(eFontSmall, text, key && *key ? -1 : 0, 0, kText, word);
	if (key && *key) d.TextIn(eFontSmall, text, 1, 0, kTextDim, key);
	if (hovered) ui.RequestTooltip(tip);
	return clicked;
}

}   // namespace lane_detail

void EdTransportBar(srmui::ui::CContext& ui, const srmui::ui::SRect& r, const SEdState& s, std::vector<SEdCmd>& out, const char* render_key, const char* check_key)
{
	using namespace lane_detail;
	if (Width(r) <= 0 || Height(r) <= 0) return;
	Panel(ui, r);
	ui.PushId("transport");
	CDrawList& d = ui.Draw();
	const float h = Min(Max(ui.Px(kTransportSmallW), TextRowHeight(ui, eFontSmall)), Height(r)), y = Snap((r.y0 + r.y1 - h) * 0.5f), gap = ui.Px(kTopBarGap), near_gap = ui.Px(kTopBarGapNear), tight = ui.Px(kTopBarGapTight);
	// The right end first: it keeps its place, and what does not fit between is left out.
	float right = r.x1 - near_gap;
	const float check_w = KeyButtonWidth(ui, "Check", check_key), render_w = KeyButtonWidth(ui, "Render", render_key);
	if (g_ed_extras)
	{
		right -= check_w;
		if (KeyButton(ui, MakeRect(right, y, check_w, h), "Check", check_key, "Check the file: chain, seals and findings")) Emit(out, CMD_CHECK, 0, 0);
		right -= near_gap;
	}
	right -= render_w;
	if (KeyButton(ui, MakeRect(right, y, render_w, h), "Render", render_key, "Render a range to a film")) Emit(out, CMD_RENDER_DIALOG, 0, 0);
	right -= gap;

	float x = r.x0 + near_gap;
	const float play_w = ui.Px(kTransportW);
	if (IconButton(ui, MakeRect(x, y, h, h), eIconToStart, "To the start")) Emit(out, CMD_HOME, 0, 0);
	x += h + tight;
	if (IconButton(ui, MakeRect(x, y, h, h), eIconStepBack, "One frame back")) Emit(out, CMD_STEP, -1, 0);
	x += h + tight;
	const bool backwards = s.play.playing && s.play.direction < 0;
	if (IconButton(ui, MakeRect(x, y, play_w, h), s.play.playing ? eIconPause : eIconPlay, s.play.playing ? "Pause" : "Play", kOnAccent, true, kAccent)) Emit(out, CMD_PLAY, 0, 0);
	x += play_w + tight;
	if (IconButton(ui, MakeRect(x, y, h, h), eIconStepForward, "One frame forward")) Emit(out, CMD_STEP, 1, 0);
	x += h + tight;
	if (IconButton(ui, MakeRect(x, y, h, h), eIconToEnd, "To the end")) Emit(out, CMD_END, 0, 0);
	x += h + gap;

	static const char* const speeds[kEdPlaySpeeds] = { "0.1", "0.25", "0.5", "1", "2", "4", "8" };
	const float speeds_w = Snap((d.TextWidth(eFontSmall, "0.25") + ui.Px(kSpeedChoicePadX) * 2) * (float)kEdPlaySpeeds);
	if (x + speeds_w <= right)
	{
		const int now = EdPlaySpeedIndex(s.play.speed);
		int wanted = now;
		if (Segmented(ui, MakeRect(x, y, speeds_w, h), speeds, kEdPlaySpeeds, wanted, kAccent)) Emit(out, CMD_SPEED_STEP, wanted - now, 0);
		x += speeds_w + gap;
	}
	const float edge_w = Snap(d.TextWidth(eFontSmall, "Out") + ui.Px(kTopBarButtonPadX) * 2);
	if (x + h + near_gap + edge_w * 2 + tight <= right)
	{
		if (LoopButton(ui, MakeRect(x, y, h, h), s.play.loop)) Emit(out, CMD_LOOP, 0, 0);
		x += h + near_gap;
		if (KeyButton(ui, MakeRect(x, y, edge_w, h), "In", 0, "The range starts here")) Emit(out, CMD_RANGE_IN, -1, s.play.t_us);
		x += edge_w + tight;
		if (KeyButton(ui, MakeRect(x, y, edge_w, h), "Out", 0, "The range ends here")) Emit(out, CMD_RANGE_OUT, -1, s.play.t_us);
		x += edge_w + gap;
	}
	if (backwards && x + d.TextWidth(eFontSmall, "playing backwards") <= right) Label(ui, MakeRect(x, y, right - x, h), eFontSmall, kWarning, "playing backwards");
	ui.PopId();
}

}}
