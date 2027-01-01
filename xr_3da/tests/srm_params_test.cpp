// Standalone unit test of srm_demo/rec/SrmParams (not part of any vcxproj). From Git Bash at the root of the repository, plain
// and with the arithmetic of the game:
//
//   F="../srm_demo/rec/SrmParams.cpp ../srm_demo/format/SrmSealedItems.cpp ../srm_demo/format/SrmCodec.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_params_test /O2 $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//
// Every value of a frame is in exactly one beat, also while both threads run as fast as they can.
#include "srm_demo/rec/SrmParams.h"
#include "srm_demo/format/SrmCodec.h"

#include <float.h>
#include <atomic>
#include <chrono>
#include <memory>
#include <stdio.h>
#include <string.h>
#include <string>
#include <thread>
#include <vector>

using namespace srmd;

static int g_fail = 0, g_checks = 0;
static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_fail < 60) printf("FAIL: %s\n", what.c_str());
	return ok;
}
static void game_arithmetic()
{
#ifdef SRM_TEST_X87_24
	unsigned int old;
	_controlfp_s(&old, _PC_24, _MCW_PC);
#endif
}

enum { FREQ = 10000000 };		// ticks per second, so 10 are a microsecond
static uint32_t f(float v) { return FloatBits(v); }

struct SItemOut
{
	uint8_t body[24576];
	SSealedParam v[256];
	SSealedGear gear[2];
	size_t count, n;
	void read(size_t size) { n = size; check(DecodeParams(body, n, v, 256, count, gear), "the item reads"); }
	void beat(CParams& p, uint64_t take) { read(p.Beat(take, FREQ, body, sizeof(body))); }
	std::string text(int i) const { return std::string(gear[i].text.s ? gear[i].text.s : "", gear[i].text.n); }
	bool is(size_t i, float last, float smallest, float largest, uint32_t changes, uint64_t first_us) const
	{
		return i < count && v[i].last == f(last) && v[i].smallest == f(smallest) && v[i].largest == f(largest) && v[i].changes == changes && v[i].first_us == first_us;
	}
};

static const char* const kNames[] = { "step", "actor", "actor.speed", "actor.power" };
static void frame(CParams& p, uint64_t take, uint64_t us, float step, float actor, float speed, float power, const char* outfit = "", const char* belt = "")
{
	const uint32_t v[4] = { f(step), f(actor), f(speed), f(power) };
	p.Names(kNames, 4);
	p.Frame(take, take + us * 10, v, outfit, belt);
}

static void test_beats()
{
	std::unique_ptr<CParams> own(new CParams);
	CParams& p = *own;
	std::unique_ptr<SItemOut> o(new SItemOut);
	const uint64_t take = 5000;
	o->beat(p, take);
	check(o->count == 0 && o->text(0).empty(), "nothing before the first frame");
	frame(p, take, 100, .01f, 0, 0, 0);
	frame(p, take, 200, .01f, 1, 17, -1, "jacket", "af_a af_b");
	frame(p, take, 300, .01f, 1, 34, -1, "jacket", "af_a af_b");
	frame(p, take, 400, .01f, 1, 17, -2, "jacket", "af_a af_b");
	o->beat(p, take);
	check(o->count == 4 && std::string(o->v[2].name.s, o->v[2].name.n) == "actor.speed", "names and count");
	check(o->is(0, .01f, .01f, .01f, 0, 0), "a value that stays");
	check(o->is(1, 1, 0, 1, 1, 200), "the actor has come");
	check(o->is(2, 17, 17, 34, 2, 300), "a value that went and came back; that there was none before is no change");
	check(o->is(3, -2, -2, -1, 1, 400), "the smaller one of two negative values");
	check(o->text(0) == "jacket" && o->gear[0].t_us == 200 && o->text(1) == "af_a af_b" && o->gear[1].t_us == 200, "outfit and belt with their time");

	o->beat(p, take);
	check(o->is(2, 17, 17, 17, 0, 0) && o->is(3, -2, -2, -2, 0, 0) && o->text(0) == "jacket" && o->gear[0].t_us == 200, "a beat without a frame has the last values");

	frame(p, take, 900, .01f, 1, 20, -2, "", "af_a af_b");
	o->beat(p, take);
	check(o->is(2, 20, 17, 20, 1, 900), "a change between two beats has the value before it as well");
	check(o->text(0).empty() && o->gear[0].t_us == 900 && o->gear[1].t_us == 200, "an outfit that was taken off");

	frame(p, take, 1000, .01f, 0, 0, 0);
	o->beat(p, take);
	check(o->is(1, 0, 0, 1, 1, 1000) && o->is(2, 0, 0, 0, 0, 0), "the actor has gone: nothing is said of his values");
	frame(p, take, 1100, .01f, 1, 21, -2);
	frame(p, take, 1200, .01f, 0, 0, 0);
	o->beat(p, take);
	check(o->is(1, 0, 0, 1, 2, 1100) && o->is(2, 0, 20, 21, 1, 1100), "what he had while he was there, against what he had before");

	const uint32_t odd[4] = { 0x7FC00000u, f(1), 0xFF800000u, 0x7F800000u };
	p.Frame(take, take + 13000, odd, "", "");
	o->beat(p, take);
	check(o->v[0].last == 0x7FC00000u && o->v[0].largest == 0x7FC00000u && o->v[0].smallest == f(.01f) && o->v[2].smallest == 0xFF800000u && o->v[3].largest == 0x7F800000u,
		"values that are no numbers");
}

static void test_takes()
{
	std::unique_ptr<CParams> own(new CParams);
	CParams& p = *own;
	std::unique_ptr<SItemOut> o(new SItemOut);
	frame(p, 5000, 100, .01f, 1, 17, 0, "a");
	frame(p, 5000, 200, .01f, 1, 99, 0, "a");
	const size_t n = p.End(5000, FREQ, o->body, sizeof(o->body));
	o->read(n);
	check(o->is(2, 99, 17, 99, 1, 200) && o->text(0) == "a", "the end of a take has what came since the last beat");
	check(!p.End(5000, FREQ, o->body, sizeof(o->body)), "and only once");
	frame(p, 90000, 50, .01f, 1, 18, 0, "a");
	o->beat(p, 5000);
	check(o->count == 0, "the old take gets nothing of the new one");
	frame(p, 90000, 60, .01f, 1, 18, 0, "a");
	o->beat(p, 90000);
	check(o->is(2, 18, 18, 18, 0, 0) && o->gear[0].t_us == 60 - 10, "a new take begins anew");
	check(!p.Beat(90000, FREQ, o->body, 20), "no room");
}

// The writer is behind: it still makes a beat of the old take when the main thread is at the next one.
static void test_late_beat()
{
	std::unique_ptr<CParams> own(new CParams);
	CParams& p = *own;
	std::unique_ptr<SItemOut> o(new SItemOut);
	frame(p, 5000, 100, .01f, 1, 17, 0, "a");
	o->read(p.End(5000, FREQ, o->body, sizeof(o->body)));
	frame(p, 90000, 10, .01f, 1, 17, 0, "b");
	frame(p, 90000, 20, .01f, 1, 99, 0, "b");
	frame(p, 90000, 30, .01f, 1, 17, 0, "b");
	o->beat(p, 5000);
	check(o->count == 0 || o->is(2, 17, 17, 17, 0, 0), "nothing of the new take in the old one");
	frame(p, 90000, 40, .01f, 1, 12, 0, "c");
	o->beat(p, 5000);
	frame(p, 90000, 50, .01f, 1, 17, 0, "c");
	o->beat(p, 90000);
	check(o->is(2, 17, 12, 99, 4, 20) && o->text(0) == "c" && o->gear[0].t_us == 40, "what came during late beats is in the first one of the new take");
	o->beat(p, 90000);
	check(o->is(2, 17, 17, 17, 0, 0) && o->text(0) == "c", "and only there");
	frame(p, 90000, 60, .01f, 1, 17, 0, "c");
	o->beat(p, 5000);
	o->beat(p, 90000);
	check(o->is(2, 17, 17, 17, 0, 0), "the same without a frame behind it");
}

// The same, and the new take ends before its first beat.
static void test_late_beat_and_end(bool snapshot)
{
	std::unique_ptr<CParams> own(new CParams);
	CParams& p = *own;
	std::unique_ptr<SItemOut> o(new SItemOut);
	frame(p, 5000, 100, .01f, 1, 17, 0, "a");
	frame(p, 90000, 10, .01f, 1, 17, 0, "b");
	frame(p, 90000, 20, .01f, 1, 99, 0, "b");
	frame(p, 90000, 30, .01f, 1, 17, 0, "b");
	o->beat(p, 5000);
	check(!p.Aside(5000, FREQ, o->body, sizeof(o->body)), "nothing was put aside for the old take");
	frame(p, 90000, 40, .01f, 1, 18, 0, "b");
	o->read(p.End(90000, FREQ, o->body, sizeof(o->body)));
	check(o->is(2, 18, 17, 18, 1, 40), "the end has what came behind the late beat");
	check(!p.Aside(90000, FREQ, o->body, 20), "no room, and it is still there");
	o->read(p.Aside(90000, FREQ, o->body, sizeof(o->body)));
	check(o->is(2, 17, 17, 99, 2, 20), "and the rest comes with it");
	check(!p.Aside(90000, FREQ, o->body, sizeof(o->body)), "only once");
	if (!snapshot) return;
	o->beat(p, 90000);
	check(o->is(2, 18, 18, 18, 0, 0) && o->text(0) == "b", "the beat behind a snapshot has the last values");
}

// A snapshot takes the values of the beat away, and no frame comes before the next one.
static void test_after_end()
{
	std::unique_ptr<CParams> own(new CParams);
	CParams& p = *own;
	std::unique_ptr<SItemOut> o(new SItemOut);
	frame(p, 5000, 100, .01f, 1, 17, 0, "a");
	o->beat(p, 5000);
	frame(p, 5000, 200, .01f, 1, 34, 0, "b");
	o->read(p.End(5000, FREQ, o->body, sizeof(o->body)));
	check(o->is(2, 34, 17, 34, 1, 200), "the snapshot has the change");
	o->beat(p, 5000);
	check(o->is(2, 34, 34, 34, 0, 0) && o->text(0) == "b", "the beat behind it has the last values, without the change");
	frame(p, 5000, 300, .01f, 1, 34, 0, "b");
	o->read(p.End(5000, FREQ, o->body, sizeof(o->body)));
	frame(p, 5000, 400, .01f, 1, 40, 0, "b");
	o->beat(p, 5000);
	check(o->is(2, 40, 34, 40, 1, 400), "a frame behind a snapshot: against the value before it");
	o->read(p.End(5000, FREQ, o->body, sizeof(o->body)) ? 0 : p.Beat(5000, FREQ, o->body, sizeof(o->body)));
	frame(p, 5000, 500, .01f, 1, 41, 0, "b");
	o->read(p.End(5000, FREQ, o->body, sizeof(o->body)));
	frame(p, 5000, 600, .01f, 0, 0, 0, "b");
	o->read(p.End(5000, FREQ, o->body, sizeof(o->body)));
	o->beat(p, 5000);
	check(o->is(1, 0, 0, 0, 0, 0) && o->is(2, 0, 0, 0, 0, 0), "the actor has gone");
}

// The value counts up by one with every frame, so every beat has to go on where the last one ended.
static void test_threads()
{
	std::unique_ptr<CParams> own(new CParams);
	CParams& p = *own;
	const uint64_t take = 77;
	std::atomic<bool> end(false);
	const uint32_t frames = 3000000;
	std::thread writer([&] {
		game_arithmetic();
		for (uint32_t i = 1; i <= frames; ++i) frame(p, take, i, .01f, 1, float(i), 5);
		end = true;
	});
	std::unique_ptr<SItemOut> o(new SItemOut);
	uint32_t before = 0, beats = 0, good = 1, waits = 0;
	uint64_t changes = 0;
	for (bool last = false; !last;)
	{
		last = end;
		const auto begin = std::chrono::steady_clock::now();
		o->beat(p, take);
		waits += std::chrono::steady_clock::now() - begin > std::chrono::milliseconds(15);
		if (!o->count) continue;
		const uint32_t now = uint32_t(BitsFloat(o->v[2].last));
		changes += o->v[2].changes;
		good &= o->v[2].largest == o->v[2].last && now >= before;
		// The first frame that is new has the value before it as its smallest one.
		good &= now == before || uint32_t(BitsFloat(o->v[2].smallest)) == (before ? before : 1);
		good &= o->v[2].changes == now - (before ? before : 1);
		good &= now == before || !before || o->v[2].first_us == before + 1;
		before = now;
		++beats;
	}
	writer.join();
	check(good && before == frames && changes == frames - 1, "no frame is lost or told twice between two threads");
	printf("%u beats beside %u frames, %u of them waited for more than 15 ms\n", beats, frames, waits);
}

static void test_cost()
{
	std::unique_ptr<CParams> own(new CParams);
	std::vector<std::string> text;
	std::vector<const char*> names;
	for (int i = 0; i < 60; ++i) text.push_back(i ? "actor.value_with_a_name_" + std::to_string(i) : "actor");
	for (const std::string& s : text) names.push_back(s.c_str());
	std::vector<uint32_t> v(60, f(1));
	own->Names(names.data(), 60);
	const auto begin = std::chrono::steady_clock::now();
	for (int i = 0; i < 100000; ++i) own->Frame(1, uint64_t(i), v.data(), "novice_outfit", "af_medusa af_medusa");
	const auto took = std::chrono::steady_clock::now() - begin;
	printf("%lld ns for a frame with 60 values\n", (long long)std::chrono::duration_cast<std::chrono::nanoseconds>(took).count() / 100000);
}

int main()
{
	game_arithmetic();
	test_beats();
	test_takes();
	test_late_beat();
	test_late_beat_and_end(false);
	test_late_beat_and_end(true);
	test_after_end();
	test_threads();
	test_cost();
	printf("%d checks, %d failed\n", g_checks, g_fail);
	return g_fail ? 1 : 0;
}
