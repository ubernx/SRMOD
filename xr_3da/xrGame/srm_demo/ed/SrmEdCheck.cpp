// Definitions of SrmEdCheck.h. No precompiled header.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "SrmEdCheck.h"

namespace srmd { namespace ed {

using namespace srmui;
using namespace srmui::ui;

namespace check_detail {

inline bool Starts(const char* line, size_t n, const char* word) { const size_t k = strlen(word); return n >= k && !strncmp(line, word, k); }
inline float Max(float a, float b) { return a > b ? a : b; }

// The last time of a line, as the verifier writes it ("at 00:02:11.2"): a word of digits, ':' and '.' with a ':' in it.
bool LineTime(const std::string& line, int64_t& out)
{
	bool found = false;
	size_t i = 0;
	while (i < line.size())
	{
		size_t end = i;
		bool colon = false;
		while (end < line.size() && ((line[end] >= '0' && line[end] <= '9') || line[end] == ':' || line[end] == '.')) { colon |= line[end] == ':'; ++end; }
		if (end > i)
		{
			std::string word = line.substr(i, end - i);
			while (!word.empty() && (word.back() == '.' || word.back() == ':')) word.erase(word.size() - 1);
			int64_t t;
			if (colon && EdTimeParse(word.c_str(), t)) { out = t; found = true; }
			i = end;
		}
		else ++i;
	}
	return found;
}

}   // namespace check_detail

Color EdCheckLineColour(const char* line, size_t n)
{
	using check_detail::Starts;
	if (Starts(line, n, "Findings")) return kWarning;
	if (Starts(line, n, "Listed")) return kCatLook;
	if (Starts(line, n, "Unknown")) return kTextDim;
	if (Starts(line, n, "This report")) return kTextDim;
	return kText;
}

void EdCheckPanel(SEdPanelIn& f, const SRect& screen)
{
	using check_detail::Max;
	using check_detail::LineTime;
	if (f.s.dialog != eDialogCheck) return;
	CContext& c = f.ui;
	CDrawList& d = c.Draw();
	c.PushId("check");
	SEdInfo info = {};
	f.m.Info(info);
	char title[160];
	snprintf(title, sizeof(title), "Check of %s", info.name);
	SRect body = EdDialogFrame(c, screen, 820, 400, title);
	const float button_h = Max(c.Px(kButtonH), d.LineHeight(eFontSmall) + c.Px(10));
	const SRect buttons = CutBottom(body, button_h);
	CutBottom(body, c.Px(10));
	d.RoundRect(body, c.Px(kRadiusField), kFieldFill);
	const SRect text = Inset(body, c.Px(14));
	const std::string& report = f.ctx.check_text;
	if (f.ctx.checking)
	{
		// A turning arc while the worker reads the file: chain, seals, index.
		const float cx = text.x0 + c.Px(14), cy = text.y0 + c.Px(14), t = (float)c.Input().time;
		d.Ring(cx, cy, c.Px(9), c.Px(2.5f), kWidget);
		d.Arc(cx, cy, c.Px(9), t * 5, t * 5 + 1.6f, c.Px(2.5f), kAccent);
		Label(c, MakeRect(cx + c.Px(20), text.y0, Width(text) - c.Px(40), c.Px(28)), eFontBody, kText, "Checking the file: chain, seals, index and the findings of the verifier");
		Label(c, MakeRect(cx + c.Px(20), text.y0 + c.Px(28), Width(text) - c.Px(40), c.Px(22)), eFontSmall, kTextDim, "About 3 s per recorded hour. The editor stays usable.");
	}
	else if (report.empty())
		Label(c, MakeRect(text.x0, text.y0, Width(text), c.Px(28)), eFontBody, kTextDim, "Not checked yet. The chips in the top bar come from the header and the index of the file.");
	else
	{
		// One line per row; the first word of a line is its heading, its column aligned. The rows scroll; a row that
		// names a time is a button: it seeks there and closes the panel.
		const float line_h = Max(d.LineHeight(eFontBody) + c.Px(6), c.Px(26)), head_w = c.Px(120);
		std::vector<std::string> lines;
		for (size_t at = 0; at < report.size(); )
		{
			size_t end = report.find('\n', at);
			if (end == std::string::npos) end = report.size();
			if (end > at) lines.push_back(report.substr(at, end - at));
			at = end + 1;
		}
		float scroll = 0;
		const bool open = BeginScroll(c, text, "report", line_h * lines.size(), scroll);
		const float right = line_h * lines.size() > Height(text) ? text.x1 - c.Px(kScrollBarW) - c.Px(6) : text.x1;
		for (size_t n = 0; open && n < lines.size(); ++n)
		{
			const std::string& line = lines[n];
			const float y = text.y0 + line_h * n - scroll;
			if (y + line_h < text.y0 || y > text.y1) continue;
			const int row = (int)n;
			const SRect text_row = MakeRect(text.x0, y, right - text.x0, line_h);
			int64_t t = 0;
			if (LineTime(line, t))
			{
				bool twice = false;
				if (ListRow(c, text_row, c.MakeId("line", row), false, twice)) { f.out.push_back(EdCmd(CMD_SEEK, 0, t)); f.out.push_back(EdCmd(CMD_ESCAPE)); }
				if (c.PointerIn(text_row)) c.RequestTooltip("Go there");
			}
			const Color colour = EdCheckLineColour(line.c_str(), line.size());
			const size_t space = line.find(' ');
			const bool tail = !strncmp(line.c_str(), "This report", 11);
			if (row % 2 == 0 && !tail) d.RoundRect(text_row, c.Px(4), 0x07FFFFFF);
			if (tail || space == std::string::npos)
				Label(c, text_row, eFontSmall, colour, line.c_str());
			else
			{
				size_t rest = space;
				while (rest < line.size() && line[rest] == ' ') ++rest;
				const std::string head = line.substr(0, space);
				d.Circle(text.x0 + c.Px(4), Snap(y + line_h * 0.5f), c.Px(3), colour == kText ? kAccent : colour);
				Label(c, MakeRect(text.x0 + c.Px(14), y, head_w - c.Px(14), line_h), eFontSmall, kTextDim, head.c_str());
				Label(c, MakeRect(text.x0 + head_w, y, right - text.x0 - head_w, line_h), eFontBody, colour, line.c_str() + rest);
			}
		}
		EndScroll(c);
	}
	if (Button(c, MakeRect(buttons.x1 - c.Px(110), buttons.y0, c.Px(110), button_h), "Close")) f.out.push_back(EdCmd(CMD_ESCAPE));
	if (Button(c, MakeRect(buttons.x1 - c.Px(250), buttons.y0, c.Px(130), button_h), "Check again", kAccent, kOnAccent, !f.ctx.checking)) f.out.push_back(EdCmd(CMD_CHECK));
	Label(c, MakeRect(buttons.x0, buttons.y0, Width(buttons) - c.Px(260), button_h), eFontSmall, kTextDim, "The full report: srm_demo_verify.exe on the file");
	c.PopId();
}

}}
