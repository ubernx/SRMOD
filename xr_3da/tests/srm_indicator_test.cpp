// Standalone test of srm_demo/rec/SrmIndicator.h (not part of any vcxproj): the chain code and the shape of the
// recording indicator. From Git Bash at the root of the repository:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_indicator_test"
//   SRM_TEST_OUT=srm_indicator_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_indicator_test /arch:SSE /fp:fast /DSRM_TEST_X87_24"
//   intermediate/srm_tests_bin/srm_indicator_test/srm_indicator_test.exe
#include <float.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include "srm_demo/rec/SrmIndicator.h"

using namespace srmd;

static int g_failed = 0, g_checks = 0;

static void check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_failed <= 40)
		printf("FAIL: %s\n", what.c_str());
}

static std::string code(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
	SSha256 h;
	memset(&h, 0xFF, sizeof(h));
	h.b[0] = a; h.b[1] = b; h.b[2] = c; h.b[3] = d;
	char out[kChainCodeLength + 1];
	ChainCode(h, out);
	return out;
}

static std::string length(uint64_t s)
{
	uint8_t cells[9];
	const uint32_t n = TakeLengthCells(s, cells);
	std::string text;
	for (uint32_t i = 0; i < n; ++i)
		text += cells[i] == 10 ? ':' : char('0' + cells[i]);
	return text;
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	check(code(0, 0, 0, 0) == "AAAAAA", "code of zero bits");
	check(code(0xFF, 0xFF, 0xFF, 0xFF) == "777777", "code of one bits");
	check(code(0, 0, 0, 3) == "AAAAAA", "the last two of 32 bits do not count");
	check(code(0, 0, 0, 4) == "AAAAAB", "bit 30 is the last one");
	// "foob" in RFC 4648 is MZXW6YQ: its first 30 bits are the first six signs.
	check(code('f', 'o', 'o', 'b') == "MZXW6Y", "RFC 4648 vector");

	check(length(0) == "0:00", "0 s");
	check(length(61) == "1:01", "61 s");
	check(length(754) == "12:34", "754 s");
	check(length(3600) == "1:00:00", "1 h");
	check(length(36000 + 120 + 9) == "10:02:09", "10 h");
	check(length(123 * 3600 + 45 * 60 + 6) == "123:45:06", "123 h");
	check(length(~0ull) == "999:59:59", "the longest");

	static const uint32_t size[][2] = { { 640, 480 }, { 1024, 768 }, { 1280, 720 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 }, { 7680, 4320 }, { 800, 100 } };
	static const uint64_t times[] = { 0, 8, 754, 3723, 888ull * 3600 + 58 * 60 + 58, ~0ull };
	for (const auto& z : size)
		for (uint64_t t : times) {
			static SIndicatorShape s;
			memset(&s, 0x55, sizeof(s));
			IndicatorShape(z[0], z[1], t, s);
			const std::string at = std::to_string(z[0]) + "x" + std::to_string(z[1]) + " " + length(t);
			check(s.dot_count <= SIndicatorShape::kDot && s.text_count <= SIndicatorShape::kText, at + ": counts");
			check(s.box.x1 >= 0 && s.box.y1 >= 0 && s.box.x2 <= (long)z[0] && s.box.x1 > (long)z[0] / 2, at + ": box at the top right");
			const long d = (long)s.dot_count;
			long area = 0;
			bool inside = true, apart = true;
			for (uint32_t i = 0; i < s.dot_count; ++i) {
				const SPixelRect &r = s.dot[i], &m = s.dot[s.dot_count - 1 - i];
				inside = inside && r.x1 < r.x2 && r.x1 > s.box.x1 && r.x2 < s.box.x2 && r.y1 > s.box.y1 && r.y2 < s.box.y2;
				apart = apart && r.x1 == m.x1 && r.x2 == m.x2;
				area += r.x2 - r.x1;
			}
			check(inside, at + ": dot inside the box");
			check(apart, at + ": dot symmetric");
			check(area * 100 >= d * d * 70 && area * 100 <= d * d * 92, at + ": dot is round");
			inside = apart = true;
			for (uint32_t i = 0; i < s.text_count; ++i) {
				const SPixelRect& r = s.text[i];
				inside = inside && r.x1 < r.x2 && r.y1 < r.y2 && r.x1 >= s.dot[d / 2].x2 && r.x2 < s.box.x2 && r.y1 > s.box.y1 && r.y2 < s.box.y2;
				for (uint32_t k = 0; k < i; ++k) {
					const SPixelRect& q = s.text[k];
					apart = apart && (r.x1 >= q.x2 || q.x1 >= r.x2 || r.y1 >= q.y2 || q.y1 >= r.y2);
				}
			}
			check(inside, at + ": text inside the box, right of the dot");
			check(apart, at + ": no two parts of the text overlap");
		}

	printf(g_failed ? "%d of %d checks failed\n" : "all ok, %d checks\n", g_failed ? g_failed : g_checks, g_checks);
	return g_failed ? 1 : 0;
}
