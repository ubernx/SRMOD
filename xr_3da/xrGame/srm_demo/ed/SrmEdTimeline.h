#pragma once

// The time line and the transport bar of the demo editor (spec H.2, H.3, H.10). Pure. EdTimelineBuild and
// EdTimelinePanel are declared in SrmEdTypes.h; here is what else the shell and the tests need.
//
// Line time. A gap (the PC slept) is folded: on the line it has no length, only a mark that says how long it was. So the
// line runs in "line time", demo time without the gaps. SEdState::map_origin_us is the line time at the left edge of the
// view; the tick of SEdState::map is a millisecond after it and map.first_tick stays 0. Everything outside this file uses
// the functions below and never sees line time.
//
// A frame: the shell builds the lanes, calls the two panels, runs their commands, ends the drag when the left button is up
// (or on Esc), moves the clock. Commands of the panels run while a drag is open too: they are the drag.

#include "SrmEdState.h"

namespace srmd { namespace ed {

// SEdLaneItem::kind is by lane: EEdSegment; EEdMark or eItemHardReload; srmui::ECamShot or eItemCamKey; eItemSpeedKey; eItemRange.
// index is the segment, mark, shot, speed key or range; of a camera key it is EdCamKeyItem(shot, key); of a hard reload the
// mark of the quick load.
enum EEdItem { eItemHardReload = 100, eItemCamKey, eItemSpeedKey, eItemRange };
inline int EdCamKeyItem(int shot, int key) { return shot * srmui::kCamMaxKeys + key; }

const int64_t kEdHardReloadUs = 5000000;                   // a save and a quick load at most this far apart are a hard reload

// Demo time to line time and back; made from the model for each use, it is small.
class CEdTimeAxis
{
public:
	explicit CEdTimeAxis(const IEdModel& m);
	int64_t Length    () const { return m_length; }        // of the take
	int64_t LineLength() const { return ToLine(m_length); }
	int64_t ToLine    (int64_t t_us) const;                // a time inside a gap is where the gap is
	int64_t ToDemo    (int64_t line_us) const;             // exactly at a gap: its end, where the picture goes on
	const int64_t* GapAt(int64_t t_us) const;              // start and end of the gap that holds t_us, or NULL
private:
	struct SGap { int64_t t[2], line; };
	std::vector<SGap> m_gap;
	int64_t m_length;
};

// The view. The panel sets x0 and x1 of the map each frame; before its first frame the two functions have no meaning.
float   EdTimelineX   (const SEdState& s, const CEdTimeAxis& axis, int64_t t_us);   // pixels, also outside the view
int64_t EdTimelineTime(const SEdState& s, const CEdTimeAxis& axis, float x);        // held to the take
void    EdTimelineZoom(SEdState& s, const CEdTimeAxis& axis, float x, float factor);     // the time under x stays there; above 1: closer
void    EdTimelineShow(SEdState& s, const CEdTimeAxis& axis, int64_t t0_us, int64_t t1_us);   // the view from t0 to t1, as far as the limits allow

// "00:12:31.416"; with short_form hours only from one hour on. decimals 0 to 6, the rest is cut off, not rounded.
void    EdTimeText    (int64_t t_us, int decimals, bool short_form, char* out, size_t cap);
// What hovering an event shows: kind, text, time and the real time since the run's start, if a run is on.
void    EdEventText   (const IEdModel& m, const SEdLaneItem& item, char* out, size_t cap);

// The bar above the time line: play, steps, speeds, loop, range edges, render dialog, check. The names of the last two keys
// are written on their buttons, because the keys can be rebound; NULL or "": none.
void    EdTransportBar(srmui::ui::CContext& ui, const srmui::ui::SRect& r, const SEdState& s, std::vector<SEdCmd>& out,
                       const char* render_key = "F5", const char* check_key = "F6");

const int kEdPlaySpeeds = 7;
extern const float kEdPlaySpeed[kEdPlaySpeeds];            // 0.1 to 8 (H.5); CMD_SPEED_STEP moves in this list
int     EdPlaySpeedIndex(float speed);                     // the nearest

}}
