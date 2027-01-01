// Standalone test of srm_demo/rec/SrmLabel.h and srm_demo/format/SrmNotice.h (not part of any vcxproj): the text of the label
// that names what is on, its font, and the places of the label and of the notice of the main menu. From Git Bash at
// the root of the repository:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_label_test"
//   SRM_TEST_OUT=srm_label_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_label_test /arch:SSE /fp:fast /DSRM_TEST_X87_24"
//   intermediate/srm_tests_bin/srm_label_test/srm_label_test.exe
#include <float.h>
#include <stdio.h>
#include <string.h>
#include <array>
#include <string>
#include <vector>
#include "srm_demo/rec/SrmLabel.h"
#include "srm_demo/format/SrmNotice.h"

using namespace srmd;

static int g_failed = 0, g_checks = 0;

static void check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_failed <= 40)
		printf("FAIL: %s\n", what.c_str());
}

static std::string label(bool pure, const std::vector<const char*>& names, uint32_t total, uint32_t until_load = 0)
{
	char out[kLabelText];
	memset(out, 'x', sizeof(out));
	LabelText(pure, names.data(), total, until_load, out);
	return out;
}

static STextShape s_shape;

// The cells of a shape as rows of a picture, one character per cell of u pixels, without the padding of the box.
static std::vector<std::string> cells(const STextShape& s, long u)
{
	const long w = (s.box.x2 - s.box.x1) / u, h = (s.box.y2 - s.box.y1) / u;
	std::vector<std::string> rows(h, std::string(w, '.'));
	for (uint32_t i = 0; i < s.text_count; ++i)
		for (long y = (s.text[i].y1 - s.box.y1) / u; y < (s.text[i].y2 - s.box.y1) / u; ++y)
			for (long x = (s.text[i].x1 - s.box.x1) / u; x < (s.text[i].x2 - s.box.x1) / u; ++x) {
				check(rows[y][x] == '.', "a cell is filled once");
				rows[y][x] = '#';
			}
	return rows;
}

static bool inside(const SPixelRect& a, const SPixelRect& b)
{
	return a.x1 >= b.x1 && a.y1 >= b.y1 && a.x2 <= b.x2 && a.y2 <= b.y2 && a.x1 < a.x2 && a.y1 < a.y2;
}

static bool apart(const SPixelRect& a, const SPixelRect& b)
{
	return a.x2 <= b.x1 || b.x2 <= a.x1 || a.y2 <= b.y1 || b.y2 <= a.y1;
}

// Where the game itself writes, in units of 1024 x 768: maingame.xml and ui_custom_msgs.xml as the archives of the game have them
// (the copy of ui_custom_msgs.xml in this repository is another one, and the game does not load it). A text is 'lines' lines
// high, in pixels, from y2 on. main_task has two: "Task complete:" and the title.
enum EStockFont { kNoFont, kGraffiti22, kGraffiti32 };
static const struct { const char* name; long x1, y1, x2, y2, lines; EStockFont font; } s_stock[] = {
	{ "the map", 0, 0, 230, 230, 0, kNoFont },
	{ "the icons", 955, 100, 1024, 555, 0, kNoFont },
	{ "main_task", 200, 120, 800, 120, 2, kGraffiti32 },
	{ "gun_jammed", 200, 70, 800, 70, 1, kGraffiti32 },
	{ "info_list", 249, 70, 774, 130, 0, kNoFont },
	{ "not_enough_money", 100, 100, 900, 100, 1, kGraffiti32 },
	{ "cs_psy_danger", 200, 10, 800, 10, 2, kGraffiti22 },
	{ "cs_radiation_danger", 200, 60, 800, 60, 2, kGraffiti22 },
	{ "hud_timer", 852, 15, 1009, 82, 0, kNoFont },
	{ "hud_timer, its text", 852, 38, 1009, 38, 1, kGraffiti32 },
	{ "hud_timer_text", 852, 80, 1009, 80, 1, kGraffiti22 },
	{ "the crosshair", 492, 364, 532, 404, 0, kNoFont },
};

// The height of a line in pixels. The game takes the texture of a font by the width of the picture (GetFontTexName); the
// heights are those of the .ini files beside the textures, the largest of the languages.
static long line_height(EStockFont font, long width)
{
	const int i = width <= 800 ? 0 : width <= 1280 ? 1 : 2;
	static const long graffiti22[] = { 21, 22, 32 }, graffiti32[] = { 28, 32, 45 };
	return font == kGraffiti22 ? graffiti22[i] : font == kGraffiti32 ? graffiti32[i] : 0;
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	// The text
	check(label(false, {}, 0) == "", "no name gives no text");
	check(label(true, {}, 0) == "", "no name gives no text at 1");
	check(label(false, { "a" }, 1) == "NOT PURE: SET SRM_PURE 1 OR SWITCH OFF: a", "one name");
	check(label(false, { "a", "b", "c", "d" }, 4) == "NOT PURE: SET SRM_PURE 1 OR SWITCH OFF: a, b, c, d", "four names");
	check(label(false, { "a", "b", "c", "d" }, 5) == "NOT PURE: SET SRM_PURE 1 OR SWITCH OFF: a, b, c, d +1", "a fifth name is counted");
	check(label(false, { "a", "b", "c", "d" }, 24) == "NOT PURE: SET SRM_PURE 1 OR SWITCH OFF: a, b, c, d +20", "twenty more");
	check(label(true, { "-tas_test", "game time x1000" }, 2) == "NOT PURE: -tas_test, game time x1000", "at 1 the switch is not asked for");
	// The names that only a load ends (TasPureRows.cpp, SrmPureStock.cpp).
	const char* const luck = "AI luck of a replay (load a save)";
	const char* const weather = "weather set by hand (load a save)";
	check(label(false, { luck }, 1, 1) == std::string("NOT PURE: ") + luck, "srm_pure 1 is not offered when it changes nothing");
	check(label(false, { weather, luck }, 2, 2) == std::string("NOT PURE: ") + weather + ", " + luck, "nor for two such names");
	check(label(false, { "a", luck }, 2, 1) == std::string("NOT PURE: SET SRM_PURE 1 OR SWITCH OFF: a, ") + luck, "it is offered for another name beside it");
	check(label(false, { "a", "b", "c", "d" }, 6, 2) == "NOT PURE: SET SRM_PURE 1 OR SWITCH OFF: a, b, c, d +2", "also when the name of the load is only counted");
	check(label(true, { luck }, 1, 1) == std::string("NOT PURE: ") + luck, "at 1");
	const std::string huge(500, 'n');
	check(label(false, { huge.c_str(), huge.c_str(), "c", "d" }, 9).size() == kLabelText - 1, "a text that is too long is cut");

	// The font: every sign that a label or the notice can hold has a picture of its own, and none is wider than its cell.
	const std::string signs = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:,.-+_()/";
	std::vector<std::string> pictures;
	for (char c : signs) {
		const uint8_t* g = LabelGlyph(c);
		check(g != nullptr, std::string("a picture for ") + c);
		if (!g) continue;
		std::string p;
		for (int r = 0; r < 7; ++r) { p += char(g[r]); check(g[r] < 32, std::string("five cells wide: ") + c); }
		for (const std::string& other : pictures) check(p != other, std::string("no other sign looks like ") + c);
		pictures.push_back(p);
	}
	check(LabelGlyph('a') == LabelGlyph('A'), "small letters are drawn as capitals");
	check(LabelGlyph('#') == LabelGlyph('?') && LabelGlyph('?'), "an unknown sign is a question mark");
	check(LabelGlyph('\xE4') == LabelGlyph('?'), "so is one outside ASCII");
	for (uint32_t i = 0; i < 2 * kNoticeLines; ++i)
		for (const char* p = NoticeLine(i % kNoticeLines, i >= kNoticeLines); *p; ++p)
			check(*p == ' ' || signs.find(*p) != std::string::npos, std::string("the font has the signs of the notice: ") + *p);

	// One sign, cell for cell.
	TextShape("T", 1, 10, s_shape);
	const std::vector<std::string> t = cells(s_shape, 1);
	const std::vector<std::string> want = { ".........", ".........", "..#####..", "....#....", "....#....", "....#....", "....#....", "....#....", "....#....", ".........", "........." };
	check(t == want, "the picture of a T with its box");

	// The break of the lines
	SWrapped lines[kTextLines];
	const auto wrapped = [&](const std::string& text, uint32_t columns) {
		std::string out;
		const uint32_t n = WrapText(text.c_str(), columns, lines);
		for (uint32_t i = 0; i < n; ++i) out += (i ? "|" : "") + text.substr(lines[i].start, lines[i].length);
		return out;
	};
	check(wrapped("one two three", 7) == "one two|three", "a line breaks at a blank");
	check(wrapped("one two three", 6) == "one|two|three", "a word that does not fit goes down");
	check(wrapped("abcdefgh ij", 3) == "abc|def|gh|ij", "a word longer than a line is cut");
	check(wrapped("abc", 3) == "abc" && wrapped("abc def", 3) == "abc|def", "a line is full to the last column");
	check(wrapped("", 5) == "", "no text, no line");

	// Both names that only a load ends, on the smallest pictures: on the screen, and no word of them is cut.
	for (const auto& s : { std::array<uint32_t, 2>{ 640, 480 }, std::array<uint32_t, 2>{ 800, 600 }, std::array<uint32_t, 2>{ 1920, 1080 } }) {
		const std::string both = label(false, { "tas_strafebot", weather, luck }, 3, 2), at = " at " + std::to_string(s[0]) + "x" + std::to_string(s[1]);
		LabelShape(both.c_str(), s[0], s[1], s_shape);
		check(s_shape.box.x1 >= 0 && s_shape.box.y1 >= 0 && s_shape.box.x2 <= (long)s[0] && s_shape.box.y2 * 2 <= (long)s[1] * 11 / 10, "the names that only a load ends are on the screen" + at);
		SIndicatorShape dot;
		IndicatorShape(s[0], s[1], 0, dot);
		const long u = dot.box.y1 / 4;
		const std::string text = wrapped(both, (uint32_t)((s_shape.box.x2 - s_shape.box.x1 - 3 * u) / (6 * u)));
		std::string joined = text;
		for (char& c : joined) if (c == '|') c = ' ';
		check(joined == both, "no word of them is cut" + at + ": " + text);
		printf("%s:%s\n", at.c_str() + 4, text.c_str());
	}

	// The places
	const char* const longest[] = { "tas_highlight_elevator_zone", "srm_timer_stutter_threshold_ms", "dropped item without collision", "tas_stamina_art_regen_true" };
	char text[kLabelText];
	LabelText(false, longest, 29, 0, text);
	std::string notices[2];		// that of a build for players, and that of a build with the development key
	for (int test = 0; test < 2; ++test)
		for (uint32_t i = 0; i < kNoticeLines; ++i) notices[test] += (i ? " " : "") + std::string(NoticeLine(i, test != 0));
	const auto says = [&](int which, const char* what) { return notices[which].find(what) != std::string::npos; };
	check(says(0, "ONLY THE MODERATORS CAN READ IT") && !says(0, "TEST BUILD"), "the notice of a build for players");
	check(!says(1, "MODERATORS") && says(1, "TEST BUILD") && says(1, "ITS KEY IS NOT SECRET"), "the notice of a test build");
	check(!says(1, "THIS TEST BUILD"), "the notice of a test build is also true in the info text of another build");
	check(!*NoticeLine(kNoticeLines, false) && !*NoticeLine(kNoticeLines, true), "no line behind the last one");
	static const uint32_t sizes[][2] = { { 800, 600 }, { 1024, 768 }, { 1152, 864 }, { 1280, 720 }, { 1280, 768 }, { 1280, 800 }, { 1280, 960 }, { 1280, 1024 }, { 1360, 768 },
		{ 1366, 768 }, { 1440, 900 }, { 1600, 900 }, { 1600, 1200 }, { 1680, 1050 }, { 1920, 1080 }, { 1920, 1200 }, { 2048, 1152 }, { 2560, 1080 }, { 2560, 1440 } };
	uint32_t most_label = 0, most_notice = 0;
	for (const auto& s : sizes) {
		const std::string at = " at " + std::to_string(s[0]) + "x" + std::to_string(s[1]);
		const long w = (long)s[0], h = (long)s[1];
		const SPixelRect screen = { 0, 0, w, h };
		SIndicatorShape dot;
		IndicatorShape(s[0], s[1], 999 * 3600, dot);
		LabelShape(text, s[0], s[1], s_shape);
		check(inside(s_shape.box, screen), "the label is on the screen" + at);
		check(s_shape.box.y1 > dot.box.y2, "the label is below the indicator" + at);
		for (const auto& k : s_stock) {
			const SPixelRect r = { k.x1 * w / 1024, k.y1 * h / 768, (k.x2 * w + 1023) / 1024, (k.y2 * h + 767) / 768 + k.lines * line_height(k.font, w) };
			check(apart(s_shape.box, r), std::string("the label leaves free ") + k.name + at);
		}
		// The speedrun timer in its default place: 405 pixels wide, at every size of the picture.
		check(s_shape.box.x1 >= 412, "the label is right of the timer" + at);
		// With the four longest names it has nine lines at 800x600 and ends 19 pixels below the middle, but beside the crosshair.
		check(s_shape.box.y2 * 2 < h || (w <= 800 && s_shape.box.y2 * 100 < h * 55), "the label is in the upper half" + at);
		check(s_shape.text_count > 100 && s_shape.text_count < kTextRects, "the label has a text that fits" + at);
		for (uint32_t i = 0; i < s_shape.text_count; ++i) check(inside(s_shape.text[i], s_shape.box), "the text is in its box" + at);
		most_label = s_shape.text_count > most_label ? s_shape.text_count : most_label;

		// Its widest lines, with a text that fills every column.
		LabelShape(std::string(300, 'W').c_str(), s[0], s[1], s_shape);
		check(s_shape.box.x1 >= 412 && s_shape.box.x1 > (532 * w + 1023) / 1024, "a full line is right of the timer and of the crosshair" + at);

		for (const std::string& notice : notices) {
			NoticeShape(notice.c_str(), s[0], s[1], s_shape);
			check(inside(s_shape.box, screen), "the notice is on the screen" + at);
			check(s_shape.box.y1 * 2 > h, "the notice is in the lower half, the console in the upper one" + at);
			// The last button of the menu ends at 0.81 of the height. On a small picture the notice stands left of them (x 590 of 1024).
			check(s_shape.box.y1 * 100 > 81 * h || s_shape.box.x2 * 1024 < 590 * w, "the notice leaves the buttons of the menu free" + at);
			check(s_shape.text_count < kTextRects, "the notice fits" + at);
			for (uint32_t i = 0; i < s_shape.text_count; ++i) check(inside(s_shape.text[i], s_shape.box), "the notice is in its box" + at);
			most_notice = s_shape.text_count > most_notice ? s_shape.text_count : most_notice;
		}
	}
	printf("rectangles: label at most %u, notice at most %u, room %u\n", most_label, most_notice, (unsigned)kTextRects);
	// A text without end neither leaves the buffers nor the count of the lines.
	const std::string endless(20000, 'W');
	TextShape(endless.c_str(), 1, 40, s_shape);
	check(s_shape.text_count <= kTextRects, "an endless text stops at the room there is");

	// The consent
	check(!ConsentGiven(0) && !ConsentGiven(1) && ConsentGiven(2) && ConsentGiven(3), "the version that was accepted");

	printf("%d checks, %s\n", g_checks, g_failed ? "FAILED" : "ALL PASSED");
	return g_failed ? 1 : 0;
}
