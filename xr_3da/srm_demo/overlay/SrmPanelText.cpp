// Reads the overlays back out of a recorded 2D list; see SrmPanelText.h. The layout read here is the one of
// SrmOverlayLayout.h: title and category centred at the panel's size, the RTA, IGT and Map rows at 1.1 times that height
// (the scale of every text is that of the flush, the same for all), then the split rows (name, time, delta) and Total
// at the panel's size.

#define _CRT_SECURE_NO_WARNINGS	// _controlfp of SpeedrunTimerMath.h
#include "SrmPanelText.h"

#include <math.h>
#include <string.h>

#include "../../SpeedrunTimerMath.h"
#include "../dev/SrmTrueRta.h"
#include "SrmOverlayLayout.h"

namespace srmd {

namespace {

const uint8_t kGroupTimer = 11, kGroupSpeed = 12, kGroupPosition = 13, kPrimText = 3;

void Copy(char (&to)[kOverlayText], const char* from)
{
	uint32_t i = 0;
	for (; i + 1 < kOverlayText && from[i]; ++i)
		to[i] = from[i];
	to[i] = 0;
}

// A text command of a group with its pen position, or false. 'text' is ended inside the command.
struct SText { const S2DCmd* cmd; float x, y; char text[kOverlayText]; };

bool TextAt(const S2DList& list, uint32_t i, uint8_t group, SText& out)
{
	const S2DCmd& c = list.cmd[i];
	if (c.prim != kPrimText || c.group != group || !c.vertex_count ||
		uint64_t(c.first_vertex) + c.vertex_count > list.vertex_total)
		return false;
	out.cmd = &c;
	out.x = list.vtx[c.first_vertex].x;
	out.y = list.vtx[c.first_vertex].y;
	size_t n = 0;
	for (; n + 1 < sizeof(c.text) && n + 1 < sizeof(out.text) && c.text[n]; ++n)
		out.text[n] = c.text[n];
	out.text[n] = 0;
	return n != 0;
}

bool Usable(const S2DList& list) { return list.cmd && list.vtx; }

// The command of the last title line of group 11; list.count without one.
uint32_t LastTitle(const S2DList& list)
{
	uint32_t found = list.count;
	SText t;
	for (uint32_t i = 0; i < list.count; ++i)
		if (TextAt(list, i, kGroupTimer, t) && !strcmp(t.text, kOverlayTitle))
			found = i;
	return found;
}

void SetTime(SPanelTime& to, const char* text)
{
	Copy(to.text, text);
	to.has = PanelTimeParse(text, to.us, to.decimals);
}

// Walks the texts of 'group' that are no part of a timer panel: a panel runs from its title to the value of its Total
// row. A loading list holds several copies of all overlays; what comes later wins.
template <class Fn> void ForForeign(const S2DList& list, uint8_t group, Fn fn)
{
	bool panel = false, total = false;
	float total_y = 0;
	SText t;
	for (uint32_t i = 0; i < list.count; ++i) {
		if (!TextAt(list, i, group, t))
			continue;
		if (group == kGroupTimer) {
			if (!strcmp(t.text, kOverlayTitle)) {
				panel = true;
				total = false;
				continue;
			}
			if (panel) {
				if (total && t.y != total_y) {
					panel = false;			// the first text behind the Total row
				} else {
					if (!strcmp(t.text, "Total")) {
						total = true;
						total_y = t.y;
					}
					continue;
				}
			}
		}
		fn(t);
	}
}

bool HasText(const S2DList& list, uint8_t group)
{
	SText t;
	for (uint32_t i = 0; i < list.count; ++i)
		if (TextAt(list, i, group, t))
			return true;
	return false;
}

}	// namespace

bool IsNumberLine(const char* s)
{
	if (*s == '-')
		++s;
	uint32_t n = 0;
	for (; *s >= '0' && *s <= '9'; ++s)
		++n;
	if (!n || n > 12 || *s++ != '.')		// no speed of the game has more digits
		return false;
	for (n = 0; *s >= '0' && *s <= '9'; ++s)
		++n;
	return n == 3 && !*s;
}

const char* SpeedLineNumber(const char* line, uint32_t which)
{
	const size_t n = strlen(kSpeedLabels[which]);
	if (strncmp(line, kSpeedLabels[which], n) || line[n] != ' ' || !IsNumberLine(line + n + 1))
		return NULL;
	return line + n + 1;
}

namespace {

// The part of the picture that the box of a command covers.
float BoxArea(const S2DList& list, const S2DCmd& c)
{
	if (!list.vtx || !c.vertex_count || uint64_t(c.first_vertex) + c.vertex_count > list.vertex_total)
		return 0.f;
	const float w = float(list.width), h = float(list.height);
	float x0 = w, y0 = h, x1 = 0.f, y1 = 0.f;
	for (uint32_t i = 0; i < c.vertex_count; ++i) {
		const S2DVertex& v = list.vtx[c.first_vertex + i];
		x0 = v.x < x0 ? v.x : x0;
		y0 = v.y < y0 ? v.y : y0;
		x1 = v.x > x1 ? v.x : x1;
		y1 = v.y > y1 ? v.y : y1;
	}
	x0 = x0 > 0.f ? x0 : 0.f;
	y0 = y0 > 0.f ? y0 : 0.f;
	x1 = x1 < w ? x1 : w;
	y1 = y1 < h ? y1 : h;
	return x1 > x0 && y1 > y0 ? (x1 - x0) * (y1 - y0) : 0.f;
}

}	// namespace

bool CrossMayBeMade(const S2DList& list)
{
	bool hud = false;
	float covered = 0.f;
	for (uint32_t i = 0; i < list.count; ++i) {
		const S2DCmd& c = list.cmd[i];
		if (c.group == 14)					// a loading picture lies over everything
			return false;
		hud |= c.group == 1;				// the game hides the crosshair in its scenes together with the HUD
		if (c.group == 9 && c.prim != kPrimText)
			covered += BoxArea(list, c);
	}
	// A film or a picture of a sequence covers most of the screen; the hints of a tutorial are texts, and under them the
	// game keeps its crosshair.
	return hud && !(covered > 0.f && covered * 2.f >= float(list.width) * float(list.height));
}

void CrossTextPlace(uint32_t width, uint32_t height, float& x, float& y)
{
	// Every step rounded to single precision: 1.05 * 720 / 2 is 377 in the game, not 378.
	volatile float wide = float(width);
	volatile float tall = 0.05f + 1.f;
	tall = tall * float(height);
	x = floorf(wide * 0.5f);
	y = floorf(tall * 0.5f);
}

bool CrosshairClass(const char* cls)
{
	if (!cls || (strncmp(cls, "W_", 2) && strncmp(cls, "WP_", 3)))
		return false;
	return strcmp(cls, "W_BINOC") && strcmp(cls, "WP_BINOC");
}

uint32_t CopyWithoutStatistics(const S2DList& list, S2DCmd* out)
{
	const auto stat = [](const S2DCmd& c) { return c.group == 16 && c.prim == kPrimText; };
	bool there = false;
	uint32_t font = 0;
	for (uint32_t i = 0; !there && i < list.count; ++i)
		if (stat(list.cmd[i]) && !strncmp(list.cmd[i].text, "FPS/RFPS", 8)) {
			there = true;
			font = list.cmd[i].font;
		}
	uint32_t kept = 0;
	for (uint32_t i = 0; i < list.count; ++i) {
		if (there && stat(list.cmd[i]) && list.cmd[i].font == font)
			continue;
		if (out)
			out[kept] = list.cmd[i];
		++kept;
	}
	return kept;
}

bool ReadPanel(const S2DList& list, SPanelText& out)
{
	memset(&out, 0, sizeof(out));
	if (!Usable(list))
		return false;
	const uint32_t title = LastTitle(list);
	if (title >= list.count)
		return false;
	const float title_height = list.cmd[title].text_height;

	enum { kNone, kRta, kIgt, kMap } wanted = kNone;
	float label_y = 0;
	// The lines behind the three time rows: up to a window of split rows, then Total. A split may be named "Total" too, so
	// which line is the Total row is told only at the end: the last one of that name.
	struct SLine { char text[3][kOverlayText]; uint32_t colour, parts; };
	SLine line[kOverlaySplitWindow + 1];
	uint32_t lines = 0;
	float line_y = 0;

	SText t;
	for (uint32_t i = title + 1; i < list.count; ++i) {
		if (!TextAt(list, i, kGroupTimer, t))
			continue;
		if (t.cmd->align == 2) {			// only the two heading lines are centred
			if (!out.category[0])
				Copy(out.category, t.text);
			continue;
		}
		if (t.cmd->text_height > title_height * 1.05f) {		// RTA, IGT, Map
			if (wanted != kNone && t.y == label_y) {
				SetTime(wanted == kRta ? out.rta : wanted == kIgt ? out.igt : out.map, t.text);
				wanted = kNone;
			} else {
				wanted = !strcmp(t.text, "RTA") ? kRta : !strcmp(t.text, "IGT") ? kIgt : !strcmp(t.text, "Map") ? kMap : kNone;
				label_y = t.y;
			}
			continue;
		}
		if (!lines || t.y != line_y) {
			if (lines == kOverlaySplitWindow + 1)
				break;
			memset(&line[lines++], 0, sizeof(line[0]));
			line_y = t.y;
		}
		SLine& l = line[lines - 1];
		if (l.parts < 3) {
			Copy(l.text[l.parts++], t.text);
			l.colour = t.cmd->colour;
		}
	}

	uint32_t total = lines;
	for (uint32_t i = 0; i < lines; ++i)
		if (!strcmp(line[i].text[0], "Total"))
			total = i;
	if (total < lines && line[total].parts > 1)
		SetTime(out.total, line[total].text[1]);
	for (uint32_t i = 0; i < total && out.row_count < kOverlaySplitWindow; ++i) {
		SPanelRow& r = out.row[out.row_count++];
		Copy(r.name, line[i].text[0]);
		Copy(r.time, line[i].text[1]);
		if (line[i].parts > 2) {
			Copy(r.delta, line[i].text[2]);
			r.delta_colour = line[i].colour;		// of the last text of the line: the delta
		}
	}
	return true;
}

bool ReadSpeed(const S2DList& list, SSpeedText& out)
{
	memset(&out, 0, sizeof(out));
	if (!Usable(list))
		return false;
	bool labelled = false;
	float x = 0, y = 0;
	ForForeign(list, HasText(list, kGroupSpeed) ? kGroupSpeed : kGroupTimer, [&](const SText& t) {
		for (uint32_t i = 0; i < SL_COUNT; ++i) {
			const size_t n = strlen(kSpeedLabels[i]) - 1;		// without the tab
			if (!strncmp(t.text, kSpeedLabels[i], n)) {
				out.has[i] = true;
				Copy(out.text[i], t.text);
				labelled = true;
				return;
			}
		}
		if (!IsNumberLine(t.text))
			return;
		// One column, going down; anything else begins a new copy.
		if (out.unlabelled_count && (t.x != x || !(t.y > y)))
			out.unlabelled_count = 0;
		if (out.unlabelled_count < SL_COUNT) {
			Copy(out.unlabelled[out.unlabelled_count++], t.text);
			x = t.x;
			y = t.y;
		}
	});
	if (labelled)
		out.unlabelled_count = 0;
	return labelled || out.unlabelled_count;
}

bool ReadPosition(const S2DList& list, SPositionText& out)
{
	memset(&out, 0, sizeof(out));
	if (!Usable(list))
		return false;
	bool any = false;
	ForForeign(list, HasText(list, kGroupPosition) ? kGroupPosition : kGroupTimer, [&](const SText& t) {
		static const char* const starts[4] = { "pos:", "yaw:", "pitch:", "level:" };
		for (uint32_t i = 0; i < 4; ++i)
			if (!strncmp(t.text, starts[i], strlen(starts[i]))) {
				out.has[i] = any = true;
				Copy(out.text[i], t.text);
			}
	});
	return any;
}

uint64_t HoldInside(uint64_t us, const char* shown)
{
	uint64_t v = 0;
	uint32_t decimals = 0;
	if (!PanelTimeParse(shown, v, decimals))
		return us;
	uint64_t unit = 1000000;
	for (uint32_t i = 0; i < decimals; ++i)
		unit /= 10;
	return us < v ? v : us - v >= unit ? v + unit - 1 : us;
}

namespace {

// The delta column, "(+1.5)" or "(-1:02.000)": its sign and magnitude.
bool ReadDelta(const char* s, bool& negative, uint64_t& us)
{
	const size_t n = strlen(s);
	if (n < 4 || s[0] != '(' || s[n - 1] != ')' || (s[1] != '+' && s[1] != '-'))
		return false;
	negative = s[1] == '-';
	char body[kOverlayText];
	Copy(body, s + 2);
	body[n - 3] = 0;
	uint32_t decimals = 0;
	if (strchr(body, ':'))
		return PanelTimeParse(body, us, decimals);
	// Under a minute: plain seconds, trailing zeros stripped.
	uint64_t whole = 0, fraction = 0, scale = 1000000;
	const char* p = body;
	if (*p < '0' || *p > '9')
		return false;
	for (uint32_t digits = 0; *p >= '0' && *p <= '9'; ++p) {
		if (++digits > 9)
			return false;
		whole = whole * 10 + uint64_t(*p - '0');
	}
	if (*p == '.')
		for (++p; *p >= '0' && *p <= '9' && scale > 1; ++p) {
			scale /= 10;
			fraction += uint64_t(*p - '0') * scale;
		}
	if (*p)
		return false;
	us = whole * 1000000 + fraction;
	return true;
}

double Seconds(int64_t us)
{
	SSrmPrecise precise;
	volatile double v = double(us);
	volatile double s = v / 1e6;
	return s;
}

int64_t Microseconds(double seconds)
{
	SSrmPrecise precise;
	volatile double s = seconds;
	volatile double v = s * 1e6 + (s < 0 ? -0.5 : 0.5);
	return int64_t(v);
}

}	// namespace

void MergePanel(const SPanelText& panel, uint32_t done, bool absolute, const SOverlaySplit* splits, uint64_t frequency,
                STimerTable& table, uint8_t* seen)
{
	if (panel.category[0])
		Copy(table.category, panel.category);
	if (done > kOverlayMaxSplits)
		done = kOverlayMaxSplits;
	const uint32_t start = done >= kOverlaySplitWindow ? done - kOverlaySplitWindow + 1 : 0;
	for (uint32_t k = 0; k < panel.row_count && k < kOverlaySplitWindow; ++k) {
		const uint32_t i = start + k;
		if (i >= kOverlayMaxSplits)
			break;
		const SPanelRow& row = panel.row[k];
		STimerSplitDef& d = table.split[i];
		if (table.count < i + 1)
			table.count = i + 1;
		Copy(d.id, row.name);
		uint64_t us = 0;
		uint32_t decimals = 0;
		if (i >= done) {
			Copy(d.text, row.time);
			d.has_ref = PanelTimeParse(row.time, us, decimals);
			d.ref_s = d.has_ref ? Seconds(int64_t(us)) : 0.0;
			seen[i] = 2;
			continue;
		}
		if (seen[i] == 2)
			continue;
		seen[i] = 1;

		// The reference from a done row: what the row's time and its truncated delta leave for it.
		bool negative = false;
		uint64_t delta = 0;
		if (!splits || !frequency || !splits[i].known || (!absolute && i && !splits[i - 1].known) ||
			!PanelTimeParse(row.time, us, decimals) || !ReadDelta(row.delta, negative, delta))
			continue;
		const uint64_t ticks = splits[i].run_ticks - (!absolute && i ? splits[i - 1].run_ticks : 0);
		if (int64_t(ticks) < 0)
			continue;
		const int64_t shown = int64_t(ticks / frequency * 1000000 + ticks % frequency * 1000000 / frequency);
		uint64_t unit = 1000000;
		for (uint32_t n = 0; n < decimals; ++n)
			unit /= 10;
		// shown - reference lies in [delta, delta + unit), or in (-delta - unit, -delta]: take the middle.
		int64_t ref = shown + (negative ? int64_t(delta + unit / 2) : -int64_t(delta + unit / 2));
		if (absolute) {
			// The references of an absolute row are sums: all rows before have to be known. A row that was seen pending
			// without a reference has none; one seen only done without a computed one may have any.
			uint32_t j = 0;
			for (; j < i && (table.split[j].has_ref || seen[j] == 2); ++j)
				if (table.split[j].has_ref)
					ref -= Microseconds(table.split[j].ref_s);
			if (j < i)
				continue;
		}
		d.has_ref = true;
		d.ref_s = Seconds(ref);
	}
}

void FillUnseen(STimerTable& table, uint32_t split_count, const STimerTable& game, const uint8_t* seen)
{
	if (split_count > kOverlayMaxSplits)
		split_count = kOverlayMaxSplits;
	bool agree = game.count == split_count;
	for (uint32_t i = 0; agree && i < split_count; ++i)
		if (seen[i] && strncmp(table.split[i].id, game.split[i].id, kOverlayText))
			agree = false;
	for (uint32_t i = 0; i < split_count; ++i) {
		if (seen[i])
			continue;
		if (agree) {
			table.split[i] = game.split[i];
		} else {
			memset(&table.split[i], 0, sizeof(table.split[i]));
			Copy(table.split[i].id, "?");
			Copy(table.split[i].text, "?");
		}
	}
	table.count = split_count;
	if (!table.category[0])
		Copy(table.category, game.category);
}

}	// namespace srmd
