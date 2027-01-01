// Definitions of the statistics drawer and the comparison of ui/TasEdPanels.h (spec 13, X14, X15).
// Compiled once per program, after TasEdLayout.inl and core/TasEdStats.inl.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits>
#include "TasEdPanels.h"
#include "../core/TasEdStats.h"

namespace tased {

namespace stats_panel_detail {

const char kDash[] = "\x97";                    // Windows-1251 em dash: a number that is not known

// What the drawer computes from the model, kept while nothing it depends on changes: the current
// path (a copy, also for the lead curve), its summary, jumps, node statistics, the [editor] splits
// and reference points, the split times; and, for the comparison's generation, the other path's.
struct SCache {
	const IEditorModel* model; unsigned generation;
	bool path_valid; unsigned path_revision; size_t count, live_count; float tick_seconds; double refreshed_at;
	// refresh_frame: the frame time of the last refresh; refreshed_at becomes the next frame's time
	// (about when the refresh's work ended) while stamp_pending. path_rebuilds counts the copies of
	// the path that were not appends (the lead starts again); refreshes counts every refresh.
	double refresh_frame; bool stamp_pending; unsigned path_rebuilds, refreshes;
	CPath path, live; SSummary summary, live_summary; std::vector<SJumpStats> jumps;
	// finish: the model's FinishTick the copy was refreshed with; run: the summary up to it (all the
	// samples when the run did not finish), what the Summary tab's tiles show next to "Time to end".
	int finish; SSummary run;
	// The first change-level verdict of the predicted path (a point notice): its tick (-1 none), its bits and the
	// actor position of the sample after it (where a rejected one warped to). Found once per refresh.
	int verdict_tick; unsigned verdict_bits; float verdict_warp[3];
	bool doc_valid; unsigned doc_revision, doc_path_revision; size_t doc_count;
	std::vector<tasg::SZone> splits; std::vector<int> split_numbers; std::vector<SSplitTime> split_a; std::vector<SVec> reference;
	float reference_length, actual_length; bool actual_ok;
	bool cmp_valid; unsigned cmp_generation, cmp_doc_revision, cmp_path_revision; size_t cmp_count;
	SSummary summary_b, run_b; std::vector<SSplitTime> split_b; std::vector<SCompareRow> rows; bool both_finish; int cmp_finish;
};

inline SCache& Cache() { static SCache cache; return cache; }

// The lead of the comparison (SPanelState::cmp_lead) as a job over the drawer's copy of the path (a)
// and SPanelState::cmp_path (b), with what it was started for: the model, the panel state's
// generation, the copy's rebuilds, the comparison's generation and the tick; count is a's size it
// last saw.
struct SLeadState {
	bool active; const IEditorModel* model; unsigned tl_generation, rebuilds, cmp_generation; float tick_seconds; size_t count;
	SLeadJob job;
};
inline SLeadState& Lead() { static SLeadState lead; return lead; }

inline float TickSeconds(const IEditorModel& m)
{
	SInfoView info;
	m.Info(info);
	return info.tick_seconds > 0.f ? info.tick_seconds : ui::kTimelineFallbackTickSeconds;
}

inline double Now(const SFrameContext& f) { return f.c ? f.c->Input().time : -1.0; }

// Every field of the sample the copy holds (fix round 3: velocity and view angles too); float fields
// by their bits, so that a NaN equals itself and a path rewritten with other values is copied anew.
inline bool SameSample(const SSample& a, const SSample& b)
{
	return a.tick == b.tick && a.steps == b.steps && a.time_ms == b.time_ms
		&& memcmp(a.pos, b.pos, sizeof(a.pos)) == 0 && memcmp(a.vel, b.vel, sizeof(a.vel)) == 0
		&& memcmp(&a.yaw, &b.yaw, sizeof(a.yaw)) == 0 && memcmp(&a.pitch, &b.pitch, sizeof(a.pitch)) == 0
		&& a.mstate == b.mstate && a.mstate_wishful == b.mstate_wishful && a.airborne == b.airborne
		&& memcmp(a.body, b.body, sizeof(a.body)) == 0 && memcmp(&a.health, &b.health, sizeof(a.health)) == 0 && memcmp(&a.power, &b.power, sizeof(a.power)) == 0
		&& a.contact == b.contact && a.notices == b.notices && a.flags == b.flags
		&& a.cell_begin == b.cell_begin && a.cell_end == b.cell_end && a.wait_kind == b.wait_kind
		&& a.item == b.item;
}

// Brings copy up to the model's count samples: appends only the new ones when the copy's samples
// are a prefix of the model's (its last sample is unchanged), else copies all. FALSE when it copied all.
template <class TRead> inline bool SyncCopy(CPath& copy, size_t count, TRead read)
{
	const size_t had = copy.Size();
	const bool grew = had > 0 && count >= had && SameSample(copy.At(had - 1), read(had - 1));
	if (!grew) copy.Clear();
	for (size_t i = copy.Size(); i < count; ++i) copy.Push(read(i));
	return grew;
}

// The path, summary and jumps of the model's current path (and the summary of its live path).
// While the path changes (a simulation, a drag, a live run) they are refreshed at most every
// kStatsRefreshSeconds after the end of the last refresh, keeping the last values in between (the
// end is the time of the first look in a later frame, as the frame time is the frame's start); the
// first look after a pause that long refreshes at once, so a path that settled is shown in full
// within that time. now below 0 (no context, or a forced refresh) refreshes on every change.
// ResetPanelState (tl_generation) drops the cache.
inline SCache& PathPart(const IEditorModel& m, double now)
{
	SCache& k = Cache();
	const unsigned generation = PanelState().tl_generation;
	if (k.model != &m || k.generation != generation) { k.model = &m; k.generation = generation; k.path_valid = false; k.doc_valid = false; k.cmp_valid = false; k.path.Clear(); k.live.Clear(); k.stamp_pending = false; ++k.path_rebuilds; }
	if (k.stamp_pending && now >= 0 && now > k.refresh_frame)
	{
		// A first look long after the refresh (nothing looked in between) is a pause, not the end of its work.
		if (now - k.refresh_frame < 4 * ui::kStatsRefreshSeconds) k.refreshed_at = now;
		k.stamp_pending = false;
	}
	const bool changed = !k.path_valid || k.path_revision != m.PathRevision() || k.count != m.SampleCount() || k.live_count != m.LiveSampleCount() || k.finish != m.FinishTick();
	if (!changed) return k;
	if (k.path_valid && now >= 0 && now >= k.refreshed_at && now - k.refreshed_at < ui::kStatsRefreshSeconds) return k;
	k.path_valid = true; k.refreshed_at = now; k.refresh_frame = now; k.stamp_pending = now >= 0; ++k.refreshes;
	k.path_revision = m.PathRevision(); k.count = m.SampleCount(); k.live_count = m.LiveSampleCount();
	k.tick_seconds = TickSeconds(m);
	struct SPred { const IEditorModel* m; const SSample& operator()(size_t i) const { return m->Sample(i); } };
	struct SLive { const IEditorModel* m; const SSample& operator()(size_t i) const { return m->LiveSample(i); } };
	const SPred pred = { &m };
	const SLive live = { &m };
	if (!SyncCopy(k.path, k.count, pred)) ++k.path_rebuilds;
	SyncCopy(k.live, k.live_count, live);
	ComputeSummary(k.path, k.tick_seconds, k.summary);
	k.finish = m.FinishTick();
	ComputeSummaryTo(k.path, k.finish >= 0 ? (size_t)k.finish + 1 : k.path.Size(), k.tick_seconds, k.run);
	ComputeJumps(k.path, k.tick_seconds, k.jumps);
	k.verdict_tick = -1; k.verdict_bits = 0;
	for (size_t i = 0; i < k.path.Size() && k.verdict_tick < 0; ++i)
	{
		const unsigned bits = k.path.At(i).notices & (kNoticeLevelChangeApproved | kNoticeLevelChangeRejected | kNoticeLevelChangeExact | kNoticeLevelChangeStays);
		if (!(bits & (kNoticeLevelChangeApproved | kNoticeLevelChangeRejected))) continue;
		k.verdict_tick = (int)i; k.verdict_bits = bits;
		memcpy(k.verdict_warp, k.path.At(i).pos, sizeof(k.verdict_warp));
	}
	ComputeSummary(k.live, k.tick_seconds, k.live_summary);
	k.doc_valid = false; k.cmp_valid = false;
	return k;
}

// The splits and reference points of [editor], the current path's split times and reference length.
inline SCache& DocPart(const IEditorModel& m, double now)
{
	SCache& k = PathPart(m, now);
	if (k.doc_valid && k.doc_revision == m.DocumentRevision() && k.doc_path_revision == k.path_revision && k.doc_count == k.count) return k;
	k.doc_valid = true; k.doc_revision = m.DocumentRevision(); k.doc_path_revision = k.path_revision; k.doc_count = k.count;
	k.splits.clear(); k.split_numbers.clear(); k.reference.clear();
	const SDocument& doc = m.Document();
	for (size_t i = 0; i < doc.editor.size(); ++i)
	{
		const std::string& key = doc.editor[i].first;
		if (key.compare(0, 6, "split_") == 0)
		{
			tasg::SZone z;
			if (!tasg::ParseZoneText(doc.editor[i].second, z)) continue;
			k.splits.push_back(z);
			k.split_numbers.push_back(atoi(key.c_str() + 6));
		}
		else if (key == "reference_path")
		{
			std::vector<std::string> parts;
			tasg::SplitPipeTokens(doc.editor[i].second, parts);
			for (size_t p = 0; p < parts.size(); ++p) { tasg::SVec3 v; if (tasg::ParseVector3(parts[p], v)) { SVec w = { v.x, v.y, v.z }; k.reference.push_back(w); } }
		}
	}
	ComputeSplitTimes(k.path, k.splits, k.tick_seconds, k.split_a);
	k.reference_length = ReferenceLength(k.reference);
	k.actual_length = 0;
	k.actual_ok = k.reference.size() >= 2 && PathLengthBetween(k.path, k.reference[0], k.reference[k.reference.size() - 1], k.actual_length);
	k.cmp_valid = false;
	return k;
}

// The comparison's rows: one per split both paths cross, and the end: the level changer when both
// touch one, else each path's finish (NaN for a path whose program did not finish: "no end").
inline SCache& ComparePart(const IEditorModel& m, double now)
{
	SCache& k = DocPart(m, now);
	const SPanelState& st = PanelState();
	if (k.cmp_valid && k.cmp_generation == st.cmp_generation && k.cmp_doc_revision == k.doc_revision && k.cmp_path_revision == k.path_revision && k.cmp_count == k.count && k.cmp_finish == st.cmp_finish) return k;
	k.cmp_valid = true; k.cmp_generation = st.cmp_generation; k.cmp_doc_revision = k.doc_revision; k.cmp_path_revision = k.path_revision; k.cmp_count = k.count; k.cmp_finish = st.cmp_finish;
	ComputeSummary(st.cmp_path, k.tick_seconds, k.summary_b);
	ComputeSummaryTo(st.cmp_path, st.cmp_finish >= 0 ? (size_t)st.cmp_finish + 1 : st.cmp_path.Size(), k.tick_seconds, k.run_b);
	ComputeSplitTimes(st.cmp_path, k.splits, k.tick_seconds, k.split_b);
	k.both_finish = k.summary.finish_tick >= 0 && k.summary_b.finish_tick >= 0;
	const float none = std::numeric_limits<float>::quiet_NaN();
	const float end_a = k.finish >= 0 ? (float)((double)k.finish * k.tick_seconds) : none;
	const float end_b = st.cmp_finish >= 0 ? (float)((double)st.cmp_finish * k.tick_seconds) : none;
	Compare(k.split_a, k.split_b, k.both_finish ? k.summary.finish_seconds : end_a, k.both_finish ? k.summary_b.finish_seconds : end_b, k.rows);
	return k;
}

inline std::string Fmt(const char* format, double value)
{
	char text[64];
	snprintf(text, sizeof(text), format, value);
	return text;
}

// A tile of the summary: a caption, a big number, and a small note at the right of the number when
// there is room for it.
inline void Tile(ui::CContext& c, const ui::SRect& r, const char* caption, const std::string& value, ui::Color value_color, const std::string& note)
{
	using namespace ui;
	CDrawList& d = c.Draw();
	d.RoundRect(r, c.Px(kRadiusField), kStatsTile);
	const SRect in = { r.x0 + c.Px(kStatsTilePadX), r.y0 + c.Px(kStatsTilePadY), r.x1 - c.Px(kStatsTilePadX), r.y1 - c.Px(kStatsTilePadY) };
	const float small_h = d.LineHeight(eFontSmall), big_h = d.LineHeight(eFontBig);
	Label(c, MakeRect(in.x0, in.y0, Width(in), small_h), eFontSmall, kTextDim, caption);
	const SRect line = MakeRect(in.x0, in.y1 - big_h, Width(in), big_h);
	const float value_w = d.TextWidth(eFontBig, value.c_str());
	Label(c, line, eFontBig, value_color, value.c_str());
	if (!note.empty())
	{
		const float note_w = d.TextWidth(eFontSmall, note.c_str());
		if (value_w + c.Px(kStatsColGap) + note_w <= Width(line))
		{
			// On the number's base line.
			const float base = line.y0 + d.Ascent(eFontBig);
			d.Text(eFontSmall, Snap(line.x1 - note_w), Snap(base - d.Ascent(eFontSmall)), kTextDim, note.c_str());
		}
		else if (d.TextWidth(eFontSmall, caption) + c.Px(kStatsColGap) + note_w <= Width(in))
		{
			// The value fills the tile: the note stands at the right end of the caption's row (the reason of
			// "to the horizon", play test 2 Q19), so that it is never left out.
			d.Text(eFontSmall, Snap(in.x1 - note_w), Snap(in.y0), kTextDim, note.c_str());
		}
	}
}

// The tiles in two columns, scrolling when they do not fit.
struct STileText { const char* caption; std::string value; ui::Color color; std::string note; };
inline void Tiles(ui::CContext& c, const ui::SRect& area, const char* id, const std::vector<STileText>& tiles)
{
	using namespace ui;
	CDrawList& d = c.Draw();
	const float gap = c.Px(kStatsTileGap);
	float tile_h = c.Px(kStatsTileH);
	const float need = Snap(d.LineHeight(eFontSmall) + d.LineHeight(eFontBig) + c.Px(kStatsTilePadY) * 2 + c.Px(kStatsTextPadY));
	if (need > tile_h) tile_h = need;
	const int rows = (int)(tiles.size() + 1) / 2;
	const float content = rows > 0 ? rows * tile_h + (rows - 1) * gap : 0.f;
	float scroll = 0;
	if (BeginScroll(c, area, id, content, scroll))
	{
		const float right = content > Height(area) ? area.x1 - c.Px(kScrollBarW) - c.Px(kScrollTrackRight) - c.Px(kOutlineThumbGap) : area.x1;
		const float col_w = floorf((right - area.x0 - gap) * 0.5f);
		for (size_t i = 0; i < tiles.size(); ++i)
		{
			const int row = (int)i / 2, col = (int)i % 2;
			const SRect t = MakeRect(area.x0 + col * (col_w + gap), area.y0 - scroll + row * (tile_h + gap), col_w, tile_h);
			if (t.y1 <= area.y0 || t.y0 >= area.y1) continue;
			Tile(c, t, tiles[i].caption, tiles[i].value, tiles[i].color, tiles[i].note);
		}
	}
	EndScroll(c);
}

// A table: a header and rows of cells; the first column is left-aligned text and takes what the
// others leave, the others are right-aligned numbers as wide as their widest text. Columns are left
// out in the order of their drop rank (0 never) until the first column keeps the width of its widest
// cell or header (at most kStatsFirstColShare of the table, at least kStatsColGap times five), so the
// names are whole before the numbers. Rows record their rectangles in SPanelState::st_row_rects (also those outside the
// view) and their nodes in st_row_nodes; a click selects the row and seeks to its tick.
struct SColumn { const char* header; std::vector<std::string> cells; int drop; std::vector<ui::Color> colors; };
inline void Table(SFrameContext& f, const ui::SRect& area, const char* id, std::vector<SColumn>& cols, const std::vector<int>& nodes, const std::vector<int>& ticks)
{
	using namespace ui;
	CContext& c = *f.c;
	CDrawList& d = c.Draw();
	SPanelState& st = PanelState();
	const size_t count = nodes.size();
	const float col_gap = c.Px(kStatsColGap), cell_pad = c.Px(kStatsCellPadX);
	const float header_h = c.Px(kStatsHeaderH) > d.LineHeight(eFontSmall) ? c.Px(kStatsHeaderH) : Snap(d.LineHeight(eFontSmall));
	float row_h = c.Px(kStatsRowH);
	if (d.LineHeight(eFontBody) + c.Px(kStatsTextPadY) > row_h) row_h = Snap(d.LineHeight(eFontBody) + c.Px(kStatsTextPadY));
	SRect body = area;
	const SRect header = CutTop(body, header_h);
	const float content = row_h * (float)count;
	const float right = content > Height(body) ? area.x1 - c.Px(kScrollBarW) - c.Px(kScrollTrackRight) - c.Px(kOutlineThumbGap) : area.x1;

	// The columns' widths, and which are shown.
	std::vector<float> widths(cols.size(), 0.f);
	std::vector<bool> shown(cols.size(), true);
	for (size_t k = 1; k < cols.size(); ++k)
	{
		float w = d.TextWidth(eFontSmall, cols[k].header);
		for (size_t i = 0; i < cols[k].cells.size(); ++i) { const float t = d.TextWidth(eFontSmall, cols[k].cells[i].c_str()); if (t > w) w = t; }
		widths[k] = ceilf(w);
	}
	float first_need = cols.empty() ? 0.f : d.TextWidth(eFontSmall, cols[0].header);
	if (!cols.empty()) for (size_t i = 0; i < cols[0].cells.size(); ++i) { const float t = d.TextWidth(eFontBody, cols[0].cells[i].c_str()); if (t > first_need) first_need = t; }
	first_need = ceilf(first_need);
	if (first_need > kStatsFirstColShare * (right - area.x0)) first_need = Snap(kStatsFirstColShare * (right - area.x0));
	if (first_need < col_gap * 5) first_need = col_gap * 5;
	for (;;)
	{
		float used = cell_pad * 2;
		for (size_t k = 1; k < cols.size(); ++k) if (shown[k]) used += widths[k] + col_gap;
		if (right - area.x0 - used >= first_need) break;
		int worst = -1;
		for (size_t k = 1; k < cols.size(); ++k) if (shown[k] && cols[k].drop > 0 && (worst < 0 || cols[k].drop > cols[worst].drop)) worst = (int)k;
		if (worst < 0) break;
		shown[worst] = false;
	}
	// Right edges of the columns, from the right.
	std::vector<float> x1(cols.size(), 0.f);
	float x = right - cell_pad;
	for (size_t k = cols.size(); k-- > 1;) if (shown[k]) { x1[k] = x; x -= widths[k] + col_gap; }
	const float first_x1 = x;
	const SRect first = { area.x0 + cell_pad, 0, first_x1, 0 };

	for (size_t k = 0; k < cols.size(); ++k)
	{
		if (!shown[k]) continue;
		const SRect hr = k == 0 ? MakeRect(first.x0, header.y0, first.x1 - first.x0, header_h) : MakeRect(x1[k] - widths[k], header.y0, widths[k], header_h);
		Label(c, hr, eFontSmall, kTextDim, cols[k].header, k == 0 ? -1 : 1);
	}
	st.st_row_rects.clear(); st.st_row_nodes.clear();
	float scroll = 0;
	if (BeginScroll(c, body, id, content, scroll))
	{
		for (size_t i = 0; i < count; ++i)
		{
			const SRect row = { area.x0, body.y0 - scroll + row_h * i, right, body.y0 - scroll + row_h * (i + 1) };
			st.st_row_rects.push_back(row); st.st_row_nodes.push_back(nodes[i]);
			if (row.y1 <= body.y0 || row.y0 >= body.y1) continue;
			if (i % 2 == 1) d.RoundRect(row, c.Px(kRadiusField), kStatsRowAlt);
			bool selected = false;
			for (size_t s = 0; s < f.view->selected_nodes.size(); ++s) if (f.view->selected_nodes[s] == nodes[i]) selected = true;
			bool double_click = false;
			if (ListRow(c, row, c.MakeId(id, nodes[i]), selected, double_click))
			{
				f.view->selected_nodes.assign(1, nodes[i]);
				if (ticks[i] >= 0) f.model->Seek((unsigned)ticks[i]);
			}
			for (size_t k = 0; k < cols.size(); ++k)
			{
				if (!shown[k] || i >= cols[k].cells.size()) continue;
				const Color color = i < cols[k].colors.size() ? cols[k].colors[i] : kText;
				if (k == 0) Label(c, MakeRect(first.x0, row.y0, first.x1 - first.x0, row_h), eFontBody, color, cols[k].cells[i].c_str());
				else Label(c, MakeRect(x1[k] - widths[k], row.y0, widths[k], row_h), eFontSmall, color, cols[k].cells[i].c_str(), 1);
			}
		}
	}
	EndScroll(c);
}

// A line of text that wraps at spaces into as many lines as it needs; returns the height used.
inline float Wrapped(ui::CContext& c, const ui::SRect& r, ui::EFont font, ui::Color color, const char* text)
{
	using namespace ui;
	CDrawList& d = c.Draw();
	const float line_h = d.LineHeight(font);
	float y = r.y0;
	std::string rest = text, line;
	while (!rest.empty())
	{
		size_t cut = rest.size();
		while (d.TextWidth(font, rest.c_str(), rest.c_str() + cut) > Width(r))
		{
			const size_t space = rest.rfind(' ', cut - 1);
			if (space == std::string::npos || space == 0) break;
			cut = space;
		}
		line = rest.substr(0, cut);
		Label(c, MakeRect(r.x0, y, Width(r), line_h), font, color, line.c_str());
		y += line_h;
		rest = cut < rest.size() ? rest.substr(cut + 1) : std::string();
	}
	return y - r.y0;
}

inline void Summary(SFrameContext& f, const ui::SRect& area)
{
	using namespace ui;
	const IEditorModel& m = *f.model;
	const SCache& k = PathPart(m, Now(f));
	const SSummary& s = k.summary;
	std::vector<STileText> tiles;
	STileText t;
	// The end is the model's finish, the same value a verification stores for the project browser.
	// A path that stops at a horizon has no end time: the tile says so and gives the reason, short
	// enough for the tile (the prediction chip of the top bar has it in full). While the prediction
	// still runs the end may yet come ("simulating"); with no prediction, or a stale one, the end is
	// not known (a dash).
	const int finish = m.FinishTick();
	t.caption = "Time to end"; t.color = kText;
	if (finish >= 0) { t.value = Fmt("%.2f s", (double)finish * k.tick_seconds); t.note = Fmt("%.0f ticks", (double)finish); }
	else
	{
		SStatusView status; m.Status(status);
		const char* reason = status.horizon == eHorizonStall ? "stall"
			: status.horizon == eHorizonItem ? "item"
			: status.horizon == eHorizonDeath ? "death"
			: status.horizon == eHorizonLimit ? "limit"
			: 0;
		t.color = kTextDim; t.note.clear();
		if (status.status == eStatusSimulating) t.value = "simulating";
		else if (status.status == eStatusPredictedTo && reason) { t.value = "to the horizon"; t.note = reason; }
		else t.value = kDash;
	}
	tiles.push_back(t);
	// X14: the predicted contact is "about" until a live run of the script being edited has reached
	// the changer: the live finish counts only while the verification refers to the current script.
	// "Level changer" is the contact with a changer, not the program's finish ("Time to end"): the
	// two are different values with different names. A contact on the first tick the frozen world
	// tests (tick 1; sample 0 is the start state) is a contact at the start. A live one means that
	// the start lies inside the changer (the game's changer sees such an actor on its first update
	// after the load); a predicted one only that the frozen sphere, larger than the game's, touches
	// it there (TasEdWorld.cpp), so its note says "touching", a live one "inside" (short, so that
	// the note fits beside the value).
	// The rule is ChangerContact's, which the world's label above the changer shares (Task 20 of plan 2);
	// the live contact is the tick on which the live run met the changer and ended (fix round 1).
	t.caption = "Level changer"; t.color = kText;
	SStatusView status; m.Status(status);
	const SChangerContact cc = ChangerContact(s.finish_tick, status.live_changer_tick, status.verify);
	const bool live_contact = cc.live;
	const int contact = cc.tick;
	const char* source = live_contact ? " \x95 live run" : " \x95 predicted";
	if (cc.at_start) { t.value = "at the start"; t.note = live_contact ? "inside" : "touching"; }
	else if (live_contact) { t.value = Fmt("%.2f s", (double)contact * k.tick_seconds); t.note = Fmt("tick %.0f", (double)contact) + source; }
	else if (contact >= 0) { t.value = Fmt("about %.2f s", s.finish_seconds); t.note = Fmt("tick %.0f", (double)contact) + source; }
	else { t.value = "not reached"; t.color = kTextDim; t.note.clear(); }
	tiles.push_back(t);
	// The change-level box's verdict: the live run's (a live Yes is the changer contact that ended it, exact; a
	// live No has its own tick, since live samples carry no notices), else the first one on the predicted path
	// (a point notice, not the changer's contact above). Only a run that has one gets the tile.
	{
		std::string words, value;
		if (cc.live) { words = LevelChangeVerdictText(kNoticeLevelChangeApproved | kNoticeLevelChangeExact, (unsigned)cc.tick, 0); value = "approved"; }
		else if (status.live_reject_tick >= 0)
		{
			words = LevelChangeVerdictText(kNoticeLevelChangeRejected | (status.live_reject_stays ? kNoticeLevelChangeStays : 0), (unsigned)status.live_reject_tick, 0);
			value = "rejected";
		}
		else if (k.verdict_tick >= 0)
		{
			words = LevelChangeVerdictText(k.verdict_bits, (unsigned)k.verdict_tick, k.verdict_warp);
			value = (k.verdict_bits & kNoticeLevelChangeRejected) ? "rejected" : "approved";
		}
		if (!words.empty()) { t.caption = "Level change"; t.color = kText; t.value = value; t.note = words; tiles.push_back(t); }
	}
	// The run's numbers end where "Time to end" ends: at the finish for a run that finished (not over
	// the tail after it), over every sample otherwise; the path length's note says which.
	const SSummary& run = k.run;
	t.color = kText; t.note.clear();
	SStatusView run_status; m.Status(run_status);
	t.caption = "Path length"; t.value = Fmt("%.3f m", run.path_length);
	t.note = k.finish >= 0 ? "to the end" : run_status.status == eStatusSimulating ? "so far"
		: run_status.status == eStatusPredictedTo && run_status.horizon != eHorizonNone ? "to the horizon" : "";
	tiles.push_back(t);
	t.note.clear();
	t.caption = "Jumps"; t.value = Fmt("%.0f", (double)run.jumps); tiles.push_back(t);
	t.caption = "Average speed"; t.value = Fmt("%.3f m/s", run.average_speed); tiles.push_back(t);
	t.caption = "Top speed"; t.value = Fmt("%.3f m/s", run.top_speed); tiles.push_back(t);
	t.caption = "Air time"; t.value = Fmt("%.2f s", run.air_seconds); t.note = run.seconds > 0 ? Fmt("%.0f %%", run.air_seconds / run.seconds * 100.0) : std::string(); tiles.push_back(t);
	t.caption = "Nodes"; t.value = Fmt("%.0f", (double)(f.nodes ? f.nodes->size() : 0)); t.note.clear(); tiles.push_back(t);
	Tiles(*f.c, area, "summary", tiles);
}

inline void Nodes(SFrameContext& f, const ui::SRect& area)
{
	using namespace ui;
	const SCache& k = PathPart(*f.model, Now(f));
	const std::vector<SNodeView> none;
	const std::vector<SNodeView>& rows = f.nodes ? *f.nodes : none;
	std::vector<int> ticks, nodes;
	for (size_t i = 0; i < rows.size(); ++i) { ticks.push_back(rows[i].reached ? rows[i].tick : -1); nodes.push_back(rows[i].node); }
	std::vector<SNodeStats> stats;
	ComputeNodeStats(k.path, ticks, k.tick_seconds, stats);
	std::vector<SColumn> cols(5);
	cols[0].header = "Node"; cols[0].drop = 0;
	cols[1].header = "Tick"; cols[1].drop = 0;
	cols[2].header = "+ s"; cols[2].drop = 2;
	cols[3].header = "m/s"; cols[3].drop = 1;
	cols[4].header = "Position"; cols[4].drop = 3;
	std::string title;
	for (size_t i = 0; i < rows.size(); ++i)
	{
		Utf8ToCp1251(rows[i].title, title);
		cols[0].cells.push_back(title);
		cols[0].colors.push_back(kText);
		const bool known = i < stats.size() && stats[i].tick >= 0;
		cols[1].cells.push_back(known ? Fmt("%.0f", (double)stats[i].tick) : std::string("missed"));
		cols[1].colors.push_back(known ? kTextDim : kError);
		cols[2].cells.push_back(known ? Fmt("%.2f", stats[i].seconds_since_previous) : std::string(kDash));
		cols[3].cells.push_back(known ? Fmt("%.3f", stats[i].speed) : std::string(kDash));
		char position[64];
		if (known) snprintf(position, sizeof(position), "%.3f  %.3f  %.3f", stats[i].position[0], stats[i].position[1], stats[i].position[2]);
		cols[4].cells.push_back(known ? std::string(position) : std::string(kDash));
	}
	Table(f, area, "nodes", cols, nodes, ticks);
}

inline void Jumps(SFrameContext& f, const ui::SRect& area)
{
	using namespace ui;
	const SCache& k = PathPart(*f.model, Now(f));
	const std::vector<SNodeView> none;
	const std::vector<SNodeView>& rows = f.nodes ? *f.nodes : none;
	std::vector<int> ticks, nodes;
	// The unit is in the header; Tick is the take-off tick of the matched airborne phase (the row's
	// own tick when none matched); a click seeks to the row's tick.
	std::vector<SColumn> cols(9);
	cols[0].header = "Jump"; cols[0].drop = 0;
	cols[1].header = "Tick"; cols[1].drop = 0;
	cols[2].header = "Off m/s"; cols[2].drop = 4;
	// Given up Land first, then Height, Off, Air, Peak, and Length last: the peak speed is the
	// number a jump is read for (its pill in the world, the inspector).
	cols[3].header = "Peak m/s"; cols[3].drop = 2;
	cols[4].header = "Land m/s"; cols[4].drop = 6;
	cols[5].header = "Length m"; cols[5].drop = 1;
	cols[6].header = "Air s"; cols[6].drop = 3;
	cols[7].header = "Height m"; cols[7].drop = 5;
	// The strafebot's own summary of a strafed jump (spec 13): its kicks, its mismatches and its largest
	// velocity error, as "kicks / mismatches / error". Kept before the speed at take-off and the air time when the bot
	// has summaries, given up first when it has none.
	cols[8].header = "Bot k/m/err"; cols[8].drop = f.model->BotJumpCount() ? 3 : 9;
	std::vector<SBotJumpView> bot(f.model->BotJumpCount());
	for (size_t b = 0; b < bot.size(); ++b) if (!f.model->BotJump(b, bot[b])) bot[b].tick_start = bot[b].tick_end = UINT_MAX;
	std::vector<bool> used(k.jumps.size(), false);
	std::string title;
	for (size_t i = 0; i < rows.size(); ++i)
	{
		const SNodeView& v = rows[i];
		if (!v.is_jump) continue;
		ticks.push_back(v.reached ? v.tick : -1); nodes.push_back(v.node);
		// The airborne phase that takes off at or after the row's tick and before its landing.
		int match = -1;
		if (v.reached && v.tick >= 0)
			for (size_t j = 0; j < k.jumps.size() && match < 0; ++j)
			{
				if (used[j] || (int)k.jumps[j].takeoff_tick < v.tick) continue;
				if (v.tick_landing >= 0 && (int)k.jumps[j].takeoff_tick > v.tick_landing) continue;
				match = (int)j;
			}
		if (match >= 0) used[match] = true;
		Utf8ToCp1251(v.title, title);
		cols[0].cells.push_back(title);
		cols[0].colors.push_back(v.strafed ? kCatMacro : kText);
		const SJumpStats* j = match >= 0 ? &k.jumps[match] : 0;
		cols[1].cells.push_back(v.reached && v.tick >= 0 ? Fmt("%.0f", j ? (double)j->takeoff_tick : (double)v.tick) : std::string("missed"));
		cols[1].colors.push_back(v.reached && v.tick >= 0 ? kTextDim : kError);
		cols[2].cells.push_back(j ? Fmt("%.3f", j->takeoff_speed) : std::string(kDash));
		cols[3].cells.push_back(j ? Fmt("%.3f", j->peak_speed) : std::string(kDash));
		cols[4].cells.push_back(j ? Fmt("%.3f", j->landing_speed) : std::string(kDash));
		cols[5].cells.push_back(j ? Fmt("%.3f", j->length) : std::string(kDash));
		cols[6].cells.push_back(j ? Fmt("%.2f", j->air_seconds) : std::string(kDash));
		cols[7].cells.push_back(j ? Fmt("%.3f", j->peak_height) : std::string(kDash));
		// The bot's summary whose steered ticks meet the jump's air.
		const SBotJumpView* bj = 0;
		if (v.strafed && v.reached && v.tick >= 0)
		{
			const unsigned from = j ? j->takeoff_tick : (unsigned)v.tick, to = j ? j->landing_tick : (v.tick_landing >= 0 ? (unsigned)v.tick_landing : (unsigned)v.tick);
			for (size_t b = 0; b < bot.size() && !bj; ++b) if (bot[b].tick_start != UINT_MAX && bot[b].tick_start <= to && bot[b].tick_end >= from) bj = &bot[b];
		}
		char bot_text[64];
		if (bj) snprintf(bot_text, sizeof(bot_text), "%u / %u / %.3f", bj->kicks, bj->mismatches, (double)bj->max_velocity_error);
		cols[8].cells.push_back(bj ? std::string(bot_text) : std::string(kDash));
	}
	if (nodes.empty())
	{
		PanelState().st_row_rects.clear(); PanelState().st_row_nodes.clear();
		Wrapped(*f.c, area, eFontBody, kTextDim, "No jumps yet: add one from the Macros tab of the palette");
		return;
	}
	Table(f, area, "jumps", cols, nodes, ticks);
}

inline void Reference(SFrameContext& f, const ui::SRect& area)
{
	using namespace ui;
	CContext& c = *f.c;
	const SCache& k = DocPart(*f.model, Now(f));
	std::vector<STileText> tiles;
	STileText t;
	t.color = kText;
	const bool has = k.reference.size() >= 2;
	t.caption = "Reference length"; t.value = has ? Fmt("%.3f m", k.reference_length) : std::string(kDash); t.note = Fmt("%.0f points", (double)k.reference.size()); tiles.push_back(t);
	t.caption = "Actual length"; t.value = k.actual_ok ? Fmt("%.3f m", k.actual_length) : std::string(kDash); t.note = "between its ends"; tiles.push_back(t);
	t.caption = "Ratio"; t.value = k.actual_ok && k.reference_length > 0 ? Fmt("%.3f", k.actual_length / k.reference_length) : std::string(kDash); t.note = "actual / reference"; tiles.push_back(t);
	t.caption = "Splits"; t.value = Fmt("%.0f", (double)k.splits.size()); t.note = Fmt("%.0f crossed", (double)k.split_a.size()); tiles.push_back(t);
	const SViewState& v = *f.view;
	if (v.ruler_points >= 2)
	{
		const float dx = v.ruler_b[0] - v.ruler_a[0], dy = v.ruler_b[1] - v.ruler_a[1], dz = v.ruler_b[2] - v.ruler_a[2];
		t.caption = "Ruler"; t.value = Fmt("%.3f m", sqrtf(dx * dx + dy * dy + dz * dz)); t.note = Fmt("%.3f m level", sqrtf(dx * dx + dz * dz));
	}
	else { t.caption = "Ruler"; t.value = kDash; t.color = kTextDim; t.note = "arm its tile"; }
	tiles.push_back(t);
	SRect rest = area;
	if (!has)
	{
		const float h = Wrapped(c, rest, eFontSmall, kTextDim, "Place reference points with the Measure tab of the palette to compare the path with them.");
		CutTop(rest, h + c.Px(kStatsGap));
	}
	Tiles(c, rest, "reference", tiles);
}

inline void CompareTab(SFrameContext& f, const ui::SRect& area)
{
	using namespace ui;
	CContext& c = *f.c;
	CDrawList& d = c.Draw();
	IEditorModel& m = *f.model;
	SPanelState& st = PanelState();
	SRect rest = area;
	const float small_h = d.LineHeight(eFontSmall);
	Label(c, CutTop(rest, small_h), eFontSmall, kTextDim, "Compare with");
	CutTop(rest, c.Px(kStatsButtonGap));

	// The picker: chips of the level's other projects and of this session's snapshots, flowing in
	// rows; the chip of what is compared is selected (a click on it ends the comparison).
	SInfoView info;
	m.Info(info);
	// labels are the model's keys (UTF-8, for CompareLoad and CompareName) and the snapshots' names;
	// shown is what the chips draw, in Windows-1251.
	std::vector<std::string> labels, shown; std::vector<int> kinds; std::vector<size_t> indices;     // kind 0 project, 1 snapshot, 2 take a snapshot
	std::string text;
	for (size_t i = 0; i < m.ProjectCount(); ++i)
	{
		const char* key = m.ProjectKey(i);
		if (!key || info.script_key == key) continue;
		Utf8ToCp1251(key, text);
		labels.push_back(key); shown.push_back(text); kinds.push_back(0); indices.push_back(i);
	}
	for (size_t i = 0; i < st.st_snapshots.size(); ++i) { labels.push_back(st.st_snapshot_names[i]); shown.push_back(st.st_snapshot_names[i]); kinds.push_back(1); indices.push_back(i); }
	labels.push_back("+ Snapshot current path"); shown.push_back(labels.back()); kinds.push_back(2); indices.push_back(0);
	const float chip_h = c.Px(kChipH), gap = c.Px(kStatsButtonGap), pad = c.Px(kChipPadX);
	float x = rest.x0, y = rest.y0;
	int clicked = -1;
	for (size_t i = 0; i < labels.size(); ++i)
	{
		float w = Snap(d.TextWidth(eFontSmall, shown[i].c_str()) + pad * 2);
		if (w > Width(rest)) w = Width(rest);
		if (x > rest.x0 && x + w > rest.x1) { x = rest.x0; y += chip_h + gap; }
		const bool selected = (kinds[i] == 0 && st.cmp_source == 0 && st.cmp_name == labels[i]) || (kinds[i] == 1 && st.cmp_source == 1 && st.cmp_snapshot == (int)indices[i]);
		c.PushId("pick", (int)i);
		if (Chip(c, MakeRect(x, y, w, chip_h), shown[i].c_str(), kinds[i] == 2 ? kAccent : kStatsCompare, selected)) clicked = (int)i;
		c.PopId();
		x += w + gap;
	}
	CutTop(rest, y + chip_h - rest.y0 + c.Px(kStatsGap));
	if (clicked >= 0)
	{
		const int kind = kinds[clicked];
		const bool selected = (kind == 0 && st.cmp_source == 0 && st.cmp_name == labels[clicked]) || (kind == 1 && st.cmp_source == 1 && st.cmp_snapshot == (int)indices[clicked]);
		if (selected) { m.CompareClear(); st.cmp_source = -1; st.cmp_path.Clear(); st.cmp_name.clear(); st.cmp_finish = -1; ++st.cmp_generation; }
		else if (kind == 0)
		{
			std::string error;
			if (!m.CompareLoad(labels[clicked].c_str(), &error)) PanelToast(f, error.empty() ? std::string("Cannot compare with ") + labels[clicked] + ": it has no saved path" : error, 3);
		}
		else if (kind == 1)
		{
			m.CompareClear();
			st.cmp_source = 1; st.cmp_snapshot = (int)indices[clicked]; st.cmp_path = st.st_snapshots[indices[clicked]];
			st.cmp_name = st.st_snapshot_names[indices[clicked]]; st.cmp_hash = st.st_snapshot_hashes[indices[clicked]]; ++st.cmp_generation;
			st.cmp_finish = indices[clicked] < st.st_snapshot_finishes.size() ? st.st_snapshot_finishes[indices[clicked]] : -1;
		}
		else
		{
			const SCache& k = PathPart(m, -1.0);         // forced: the path as it is now, never the copy of a moment ago
			st.st_snapshots.push_back(k.path);
			// Named by its finish ("no end" for a run that did not finish), as the End row reads it; a
			// snapshot taken while the path is still being simulated holds what was there: "partial".
			SStatusView status;
			m.Status(status);
			const int finish = k.finish >= 0 && (size_t)k.finish < k.path.Size() ? k.finish : -1;
			st.st_snapshot_names.push_back(Fmt("Snapshot %.0f", (double)st.st_snapshots.size()) + " \x95 " + (finish >= 0 ? Fmt("%.2f s", (double)finish * k.tick_seconds) : std::string("no end")) + (status.status == eStatusSimulating ? " partial" : ""));
			st.st_snapshot_hashes.push_back(m.StartHash());
			st.st_snapshot_finishes.push_back(finish);
		}
		UpdateComparison(f);
	}
	if (st.cmp_source < 0 || st.cmp_path.Size() == 0)
	{
		Wrapped(c, rest, eFontSmall, kTextDim, "Pick a project of this level or a snapshot: its split times, the lead in the timeline and its trail are shown.");
		return;
	}
	if (!st.cmp_comparable)
	{
		const bool unknown = m.StartHash() == kStartHashUnknown || st.cmp_hash == kStartHashUnknown;
		Wrapped(c, rest, eFontBody, kWarning, unknown ? "Cannot be compared: start unknown" : "These two paths start from different states");
		return;
	}

	// The split table, in the manner of the mod's timer: this path's time, the other's, and the
	// difference on a tint of green (ahead) or red (behind); numbers right-aligned with two decimals.
	const SCache& k = ComparePart(m, Now(f));
	const float header_h = c.Px(kStatsHeaderH) > small_h ? c.Px(kStatsHeaderH) : Snap(small_h);
	float row_h = c.Px(kStatsRowH);
	if (d.LineHeight(eFontBody) + c.Px(kStatsTextPadY) > row_h) row_h = Snap(d.LineHeight(eFontBody) + c.Px(kStatsTextPadY));
	std::vector<std::string> names, a, b, delta;
	std::vector<Color> colors;
	for (size_t i = 0; i < k.rows.size(); ++i)
	{
		const SCompareRow& row = k.rows[i];
		if (row.split >= 0) names.push_back(Fmt("Split %.0f", (double)(row.split < (int)k.split_numbers.size() ? k.split_numbers[row.split] : row.split + 1)));
		else names.push_back(k.both_finish ? "Level changer" : "End");
		// X14: a predicted finish is "about" (both are predictions, or a snapshot of one). A path whose
		// program did not finish has no end: "no end", and the row's Diff is a dash without a colour.
		const char* number = row.split < 0 && k.both_finish ? "about %.2f" : "%.2f";
		a.push_back(row.seconds_a == row.seconds_a ? Fmt(number, row.seconds_a) : std::string("no end"));
		b.push_back(row.seconds_b == row.seconds_b ? Fmt(number, row.seconds_b) : std::string("no end"));
		// Every row's Diff comes from the two times (the end row's from the end times), never from the
		// lead: it is shown at once, also while the lead is worked out.
		if (row.delta != row.delta) { delta.push_back(kDash); colors.push_back(kTextDim); }
		else if (fabsf(row.delta) < 0.005f) { delta.push_back("\xB1" "0.00"); colors.push_back(kTextDim); }
		else { delta.push_back(Fmt("%+.2f", row.delta)); colors.push_back(row.delta < 0 ? kStatsAhead : kStatsBehind); }
	}
	const float cell_pad = c.Px(kStatsCellPadX), col_gap = c.Px(kStatsColGap), tint_pad = c.Px(kStatsDeltaPadX);
	float wa = d.TextWidth(eFontSmall, "This"), wb = d.TextWidth(eFontSmall, "Other"), wd = d.TextWidth(eFontSmall, "Diff");
	for (size_t i = 0; i < names.size(); ++i)
	{
		if (d.TextWidth(eFontBody, a[i].c_str()) > wa) wa = d.TextWidth(eFontBody, a[i].c_str());
		if (d.TextWidth(eFontBody, b[i].c_str()) > wb) wb = d.TextWidth(eFontBody, b[i].c_str());
		if (d.TextWidth(eFontBody, delta[i].c_str()) + tint_pad * 2 > wd) wd = d.TextWidth(eFontBody, delta[i].c_str()) + tint_pad * 2;
	}
	wa = ceilf(wa); wb = ceilf(wb); wd = ceilf(wd);
	float tile_h = c.Px(kStatsTileH);
	const float tile_need = Snap(small_h + d.LineHeight(eFontBig) + c.Px(kStatsTilePadY) * 2 + c.Px(kStatsTextPadY));
	if (tile_need > tile_h) tile_h = tile_need;
	const float content = header_h + row_h * names.size() + c.Px(kStatsGap) + tile_h;
	float scroll = 0;
	const float right = content > Height(rest) ? rest.x1 - c.Px(kScrollBarW) - c.Px(kScrollTrackRight) - c.Px(kOutlineThumbGap) : rest.x1;
	const float xd1 = right - cell_pad, xb1 = xd1 - wd - col_gap, xa1 = xb1 - wb - col_gap, name_x1 = xa1 - wa - col_gap;
	if (BeginScroll(c, rest, "compare", content, scroll))
	{
		const float top = rest.y0 - scroll;
		Label(c, MakeRect(rest.x0 + cell_pad, top, name_x1 - rest.x0 - cell_pad, header_h), eFontSmall, kTextDim, "Split");
		Label(c, MakeRect(xa1 - wa, top, wa, header_h), eFontSmall, kTextDim, "This", 1);
		Label(c, MakeRect(xb1 - wb, top, wb, header_h), eFontSmall, kTextDim, "Other", 1);
		Label(c, MakeRect(xd1 - wd, top, wd - tint_pad, header_h), eFontSmall, kTextDim, "Diff", 1);
		for (size_t i = 0; i < names.size(); ++i)
		{
			const bool end = i + 1 == names.size();
			const SRect row = { rest.x0, top + header_h + row_h * i, right, top + header_h + row_h * (i + 1) };
			if (row.y1 <= rest.y0 || row.y0 >= rest.y1) continue;
			if (end) d.Rect(MakeRect(row.x0, row.y0, Width(row), 1.f), kPanelLine);
			else if (i % 2 == 1) d.RoundRect(row, c.Px(kRadiusField), kStatsRowAlt);
			Label(c, MakeRect(rest.x0 + cell_pad, row.y0, name_x1 - rest.x0 - cell_pad, row_h), eFontBody, end ? kText : kTextDim, names[i].c_str());
			Label(c, MakeRect(xa1 - wa, row.y0, wa, row_h), eFontBody, kText, a[i].c_str(), 1);
			Label(c, MakeRect(xb1 - wb, row.y0, wb, row_h), eFontBody, kTextDim, b[i].c_str(), 1);
			const float tw = d.TextWidth(eFontBody, delta[i].c_str());
			const float pill_h = Snap(d.LineHeight(eFontBody) + c.Px(kStatsTextPadY));
			const SRect pill = MakeRect(Snap(xd1 - wd), Snap((row.y0 + row.y1 - pill_h) * 0.5f), Snap(wd), pill_h);      // every pill as wide as the widest: their left edges line up
			if (colors[i] != kTextDim) d.RoundRect(pill, Height(pill) * 0.5f, WithAlpha(colors[i], kStatsDeltaTint));
			Label(c, MakeRect(xd1 - tint_pad - ceilf(tw), row.y0, ceilf(tw), row_h), eFontBody, colors[i], delta[i].c_str(), 1);
		}
		// Under the table: the lead at the playhead (as the table's differences: minus is ahead) and the other path.
		const float tiles_top = top + header_h + row_h * names.size() + c.Px(kStatsGap);
		std::vector<STileText> tiles;
		STileText t;
		const unsigned playhead = m.Playhead();
		const float lead = playhead < st.cmp_lead.size() ? st.cmp_lead[playhead] : 0.f;
		t.caption = "At the playhead";
		if (playhead >= st.cmp_lead.size() && !st.cmp_lead_valid) { t.value = kDash; t.color = kTextDim; t.note = "updating"; }
		else if (lead != lead) { t.value = kDash; t.color = kTextDim; t.note.clear(); }
		else if (fabsf(lead) >= 0.005f) { t.value = Fmt("%+.2f s", -lead); t.color = lead > 0 ? kStatsAhead : kStatsBehind; t.note = lead > 0 ? "ahead" : "behind"; }
		else { t.value = "\xB1" "0.00 s"; t.color = kTextDim; t.note = "even"; }
		tiles.push_back(t);
		// The other path's end (its finish) and its length up to it, as this path's Summary reads them.
		t.caption = "Other path"; t.value = st.cmp_finish >= 0 ? Fmt("%.2f s", (double)st.cmp_finish * k.tick_seconds) : std::string("no end");
		t.color = st.cmp_finish >= 0 ? kText : kTextDim; t.note = Fmt("%.3f m", k.run_b.path_length); tiles.push_back(t);
		const float col_w = floorf((right - rest.x0 - c.Px(kStatsTileGap)) * 0.5f);
		for (size_t i = 0; i < tiles.size(); ++i)
		{
			const SRect tr = MakeRect(rest.x0 + i * (col_w + c.Px(kStatsTileGap)), tiles_top, col_w, tile_h);
			if (tr.y1 > rest.y0 && tr.y0 < rest.y1) Tile(c, tr, tiles[i].caption, tiles[i].value, tiles[i].color, tiles[i].note);
		}
	}
	EndScroll(c);
}

}   // namespace stats_panel_detail

void UpdateComparison(SFrameContext& f)
{
	using namespace stats_panel_detail;
	if (!f.model) return;
	IEditorModel& m = *f.model;
	SPanelState& st = PanelState();
	const size_t mc = m.CompareSampleCount();
	const std::string model_name = m.CompareName() ? m.CompareName() : "";
	if (st.cmp_source == 0 && mc == 0) { st.cmp_source = -1; st.cmp_path.Clear(); st.cmp_name.clear(); st.cmp_finish = -1; ++st.cmp_generation; }
	if (mc > 0 && (st.cmp_source != 0 || st.cmp_name != model_name || st.cmp_path.Size() != mc || st.cmp_hash != m.CompareStartHash() || st.cmp_finish != m.CompareFinishTick()))
	{
		st.cmp_source = 0; st.cmp_snapshot = -1; st.cmp_name = model_name; st.cmp_hash = m.CompareStartHash(); st.cmp_finish = m.CompareFinishTick();
		st.cmp_path.Clear();
		for (size_t i = 0; i < mc; ++i) st.cmp_path.Push(m.CompareSample(i));
		++st.cmp_generation;
	}
	std::string why;
	st.cmp_comparable = st.cmp_source >= 0 && Comparable(m.StartHash(), st.cmp_hash, why);
	SLeadState& lead = Lead();
	if (!ComparisonShown()) { st.cmp_lead.clear(); st.cmp_lead_valid = false; lead.active = false; return; }
	// The lead follows the drawer's copy of the path (refreshed by PathPart). A copy that only grew
	// continues the job; any other change starts it again. One Step of kLeadStepBudget a frame;
	// cmp_lead holds the values that are done, cmp_lead_valid says the job is complete.
	const SCache& k = PathPart(m, Now(f));
	const bool restart = !lead.active || lead.model != &m || lead.tl_generation != st.tl_generation || lead.rebuilds != k.path_rebuilds || lead.cmp_generation != st.cmp_generation || lead.tick_seconds != k.tick_seconds;
	if (restart)
	{
		lead.active = true; lead.model = &m; lead.tl_generation = st.tl_generation; lead.rebuilds = k.path_rebuilds; lead.cmp_generation = st.cmp_generation; lead.tick_seconds = k.tick_seconds;
		lead.job.Start(k.path, st.cmp_path, k.tick_seconds);
		lead.count = k.path.Size();
		st.cmp_lead.clear();
	}
	else if (lead.count != k.path.Size()) { lead.job.Append(k.path); lead.count = k.path.Size(); }
	const size_t visited = lead.job.Visited();
	st.cmp_lead_valid = lead.job.Step(kLeadStepBudget);
	if (restart || lead.job.Visited() != visited) st.cmp_lead = lead.job.Values();
}

void StatsPanel(SFrameContext& f, const ui::SRect& r)
{
	using namespace ui;
	using namespace stats_panel_detail;
	if (Width(r) <= 0 || Height(r) <= 0 || !f.c || !f.model || !f.view) return;
	CContext& c = *f.c;
	SPanelState& st = PanelState();
	Panel(c, r);
	c.PushId("stats");
	const float pad = c.Px(kStatsPad);
	SRect inner = { r.x0 + pad, r.y0 + pad, r.x1 - pad, r.y1 - pad };
	if (Width(inner) <= 0 || Height(inner) <= 0) { c.PopId(); return; }
	static const char* const kTabs[eStatsTabCount] = { "Summary", "Nodes", "Jumps", "Reference", "Compare" };
	float tabs_h = c.Px(kStatsTabsH);
	if (c.Draw().LineHeight(eFontSmall) + c.Px(kStatsTabsTextPadY) > tabs_h) tabs_h = Snap(c.Draw().LineHeight(eFontSmall) + c.Px(kStatsTabsTextPadY));
	if (st.st_tab < 0 || st.st_tab >= eStatsTabCount) st.st_tab = eStatsSummary;
	Segmented(c, CutTop(inner, tabs_h), kTabs, eStatsTabCount, st.st_tab, kAccent);
	CutTop(inner, c.Px(kStatsGap));
	if (st.st_tab != eStatsNodes && st.st_tab != eStatsJumps) { st.st_row_rects.clear(); st.st_row_nodes.clear(); }
	if (Height(inner) > 0)
	{
		c.Draw().PushClip(inner);
		switch (st.st_tab)
		{
		case eStatsSummary: Summary(f, inner); break;
		case eStatsNodes: Nodes(f, inner); break;
		case eStatsJumps: Jumps(f, inner); break;
		case eStatsReference: Reference(f, inner); break;
		default: CompareTab(f, inner); break;
		}
		c.Draw().PopClip();
	}
	c.PopId();
}

}
