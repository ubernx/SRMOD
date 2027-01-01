#pragma once

// The true RTA of a lockstep take (design rulings R5 and R10). The
// timer counts RTA on the wall clock, so a take whose PC slowed down holds the slowdown in its RTA; demo time is paced
// (SrmPaceMap.h) and leaves it out. The RTA that ends at file time e and lasted v is shown as W(e) - W(e - v): the same
// stretch measured in paced time. Loads, menus and pauses keep their real length in W, so they stay in the true RTA.
//
// The timer panel writes the value as its own text (SpeedrunTimer.cpp, format_time_value): "M:SS" or "M:SS.f" with 1 to
// 4 decimals, the minutes without leading zeros, truncated. The player replaces that text by the true value in the same
// form. Integers only: the game runs the x87 unit at 24 bits.
//
// Pure: standard library only, nothing throws, nothing allocates.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace srmd {

const uint32_t kPanelMaxDecimals = 4;

// A time as the panel writes it, and only so (one text, one value). False: anything else.
inline bool PanelTimeParse(const char* s, uint64_t& us, uint32_t& decimals)
{
	if (!s || s[0] < '0' || s[0] > '9' || (s[0] == '0' && s[1] != ':'))
		return false;
	uint64_t minutes = 0;
	uint32_t digits = 0;
	for (; *s >= '0' && *s <= '9'; ++s)
	{
		if (++digits > 9)						// below 2^63 microseconds with room to spare
			return false;
		minutes = minutes * 10 + uint64_t(*s - '0');
	}
	if (*s++ != ':' || s[0] < '0' || s[0] > '5' || s[1] < '0' || s[1] > '9')
		return false;
	const uint64_t seconds = uint64_t(s[0] - '0') * 10 + uint64_t(s[1] - '0');
	s += 2;
	uint64_t fraction = 0;
	uint32_t n = 0;
	if (*s == '.')
	{
		for (++s; *s >= '0' && *s <= '9'; ++s)
		{
			if (++n > kPanelMaxDecimals)
				return false;
			fraction = fraction * 10 + uint64_t(*s - '0');
		}
		if (!n)
			return false;
	}
	if (*s)
		return false;
	uint64_t scale = 1000000;
	for (uint32_t i = 0; i < n; ++i)
		scale /= 10;
	us = (minutes * 60 + seconds) * 1000000 + fraction * scale;
	decimals = n;
	return true;
}

// us as the panel writes it with that many decimals (0 to 4), truncated. Returns the length; 0 when cap is too small
// (out then holds an empty text if cap > 0).
inline size_t PanelTimeFormat(uint64_t us, uint32_t decimals, char* out, size_t cap)
{
	if (!cap)
		return 0;
	out[0] = 0;
	if (decimals > kPanelMaxDecimals)
		decimals = kPanelMaxDecimals;
	char tmp[40];
	size_t n = 0;
	uint64_t unit = 1000000;
	for (uint32_t i = 0; i < decimals; ++i)
		unit /= 10;
	uint64_t fraction = us % 1000000 / unit;
	for (uint32_t i = 0; i < decimals; ++i, fraction /= 10)
		tmp[n++] = char('0' + fraction % 10);
	if (decimals)
		tmp[n++] = '.';
	const uint64_t seconds = us / 1000000;
	tmp[n++] = char('0' + seconds % 60 % 10);
	tmp[n++] = char('0' + seconds % 60 / 10);
	tmp[n++] = ':';
	uint64_t minutes = seconds / 60;
	do
		tmp[n++] = char('0' + minutes % 10);
	while (minutes /= 10);
	if (n + 1 > cap)
		return 0;
	for (size_t i = 0; i < n; ++i)
		out[i] = tmp[n - 1 - i];
	out[n] = 0;
	return n;
}

// The marks that bound a run (format/SrmIndex.h): kinds MARK_RUN_START 1, MARK_FINISH 3, MARK_TIMER_RESET 4. Others are
// ignored. Demo time. taken_us: where the RTA that the run stands at after the mark was taken, at or before t_us. The
// timer takes RTA when it draws the panel and writes the FINISH record later in the frame, after a frame that can be
// long (in the user's take 113 ms, of which W leaves 15 ms): so for FINISH and TIMER_RESET it is the time of the last 2D
// list at or before the mark that shows the label "RTA" (RtaTakenUs), in which the RTA is the one the run ends with.
// Else t_us.
struct SRunMark { uint64_t t_us; uint32_t kind; uint64_t taken_us; };
enum { kRunMarkStart = 1, kRunMarkFinish = 3, kRunMarkReset = 4 };

// Where the RTA that the panel shows at demo time t ends: the first FINISH or TIMER_RESET of the run that holds t (the
// one after the latest RUN_START at or before t; without one, the run that began before the take) when it lies at or
// before t, its taken_us then, else t. A take without any mark of a run (it began and ended inside one run) gets t:
// the panel and the browser both measure a run that is still running.
inline uint64_t RunEnd(const SRunMark* marks, size_t n, uint64_t t_us)
{
	bool started = false;
	uint64_t start = 0;
	for (size_t i = 0; i < n; ++i)
	{
		if (marks[i].kind == kRunMarkStart && marks[i].t_us <= t_us && (!started || marks[i].t_us >= start))
		{
			start = marks[i].t_us;
			started = true;
		}
	}
	bool ended = false;
	uint64_t at = t_us, end_us = t_us;
	for (size_t i = 0; i < n; ++i)
	{
		const uint32_t k = marks[i].kind;
		if ((k == kRunMarkFinish || k == kRunMarkReset) && marks[i].t_us >= start && marks[i].t_us <= t_us && (!ended || marks[i].t_us < at))
		{
			ended = true;
			at = marks[i].t_us;
			end_us = marks[i].taken_us < at ? marks[i].taken_us : at;
		}
	}
	return end_us;
}

// The panel of the timer: group 11 of the 2D list, its label "RTA" a text of its own (PRIM_TEXT, format/SrmRecordsWorld.h).
const uint8_t kPanelGroup = 11, kPanelPrimText = 3;
const int kRtaListsBack = 64;

// Find the RTA value to draw. Keep the last valid pair at the original position and report
// earlier copies to the caller. Older loading lists can contain multiple passes of the same panel.
template <class TList, class THide> uint32_t FindRtaValue(const TList& list, THide hide)
{
	const auto has_position = [&list](uint32_t i)
	{
		const auto& cmd = list.cmd[i];
		return list.vtx && cmd.vertex_count && cmd.first_vertex < list.vertex_total;
	};
	const auto same_position = [&list](uint32_t first, uint32_t second)
	{
		const auto& a = list.vtx[list.cmd[first].first_vertex];
		const auto& b = list.vtx[list.cmd[second].first_vertex];
		return a.x == b.x && a.y == b.y;
	};
	uint32_t last_text = list.count;
	uint32_t label = list.count, value = list.count;
	for (uint32_t i = 0; i < list.count; ++i)
	{
		const auto& cmd = list.cmd[i];
		if (cmd.prim != kPanelPrimText || cmd.group != kPanelGroup)
			continue;
		const uint32_t previous_text = last_text;
		last_text = i;
		uint64_t time_us;
		uint32_t decimals;
		if (previous_text == list.count || strncmp(list.cmd[previous_text].text, "RTA", sizeof("RTA")) ||
			!has_position(previous_text) || !has_position(i) ||
			!memchr(cmd.text, 0, sizeof(cmd.text)) || !PanelTimeParse(cmd.text, time_us, decimals))
			continue;
		if (value != list.count)
		{
			if (!same_position(label, previous_text) || !same_position(value, i))
				continue;
			hide(label, value);
		}
		label = previous_text;
		value = i;
	}
	return value;
}

// Whether a 2D list (S2DList: count, cmd[] with prim, group, text) shows the panel's label "RTA".
template <class TList> bool ShowsRta(const TList& list)
{
	for (uint32_t i = 0; i < list.count; ++i)
	{
		const char* t = list.cmd[i].text;
		if (list.cmd[i].prim == kPanelPrimText && list.cmd[i].group == kPanelGroup && t[0] == 'R' && t[1] == 'T' && t[2] == 'A' && !t[3])
			return true;
	}
	return false;
}

// The taken_us of a FINISH or TIMER_RESET at demo time t: the time of the last 2D list at or before t that shows the
// label "RTA" (a loading screen drawn after the panel's last list shows none), at most kRtaListsBack lists back; t
// when there is none. r gives List2D(t, list), the list at or before t, and List2DTime(), its time (ISrmDemoReader).
template <class TReader, class TList> uint64_t RtaTakenUs(TReader& r, uint64_t t_us, TList& list)
{
	uint64_t at = t_us;
	for (int i = 0; i < kRtaListsBack; ++i)
	{
		if (!r.List2D(at, list))
			break;
		const uint64_t listed = r.List2DTime();
		if (listed > at)
			break;
		if (ShowsRta(list))
			return listed;
		if (!listed)
			break;
		at = listed - 1;
	}
	return t_us;
}

// W(e) - W(e - v): the RTA v that ends at demo time e_paced, measured in demo time. w gives PacedUs(file) and
// FileUs(paced) (ISrmDemoReader, or an adapter of CPaceMap). Before the take W has slope 1, so a run that began before the
// take keeps that part as it was.
// v is the truncated text, so e - v lies up to one unit of the shown digits after the run's zero. While that window
// moves through a slowdown W(e - v) rises faster than W(e) inside one unit, and the value can step back by one unit:
// seen at precision 0 (16 of 4111 lists of a measured take, by 1 s), never at the default 3. Accepted (review of the
// branch, finding 7); the manual says so.
template <class TW> uint64_t TrueRtaUs(const TW& w, uint64_t e_paced, uint64_t v_us)
{
	const uint64_t e = w.FileUs(e_paced);
	const uint64_t we = w.PacedUs(e);
	if (e >= v_us)
	{
		const uint64_t s = w.PacedUs(e - v_us);
		return we >= s ? we - s : 0;
	}
	const uint64_t w0 = w.PacedUs(0);
	return (we >= w0 ? we - w0 : 0) + (v_us - e);
}

// The panel's RTA text with the true value in the recorded form. False: the text is not a panel time (out untouched).
template <class TW> bool TrueRtaText(const TW& w, uint64_t e_paced, const char* recorded, char* out, size_t cap)
{
	uint64_t v = 0;
	uint32_t decimals = 0;
	char text[40];
	if (!PanelTimeParse(recorded, v, decimals) || !PanelTimeFormat(TrueRtaUs(w, e_paced, v), decimals, text, sizeof(text)))
		return false;
	size_t n = 0;
	while (text[n])
		++n;
	if (n + 1 > cap)
		return false;
	for (size_t i = 0; i <= n; ++i)
		out[i] = text[i];
	return true;
}

}	// namespace srmd
