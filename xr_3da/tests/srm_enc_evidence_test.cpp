// Standalone unit test of srm_demo/rec/SrmEncEvidence (not part of any vcxproj): the evidence encoder fed with ring
// facts gives the records of E.6a, bases start again in every block, the state is complete in key groups, values that
// are not finite are replaced and counted, and the small helpers of the hooks do what their header says.
// From Git Bash at the root of the repository, plain and with the arithmetic of the game:
//
//   D=../srm_demo; F="$D/rec/SrmEncEvidence.cpp $D/rec/SrmRing.cpp $D/rec/SrmWriter.cpp $D/rec/SrmSanitise.cpp"
//   F="$F $D/rec/SrmTakeFiles.cpp $D/rec/SrmTakeMachine.cpp $D/format/SrmContainer.cpp $D/format/SrmCodec.cpp"
//   F="$F $D/format/SrmRecords.cpp $D/format/SrmRecordsWorld.cpp $D/format/SrmIndex.cpp $D/format/SrmDeflate.cpp"
//   F="$F $D/crypto/SrmSha256.cpp $D/crypto/SrmCryptoCng.cpp $D/crypto/SrmSeal.cpp ../../libraries/Release/srm_zlib.lib"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_enc_evidence_test /O2 /MD $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
#include "srm_demo/rec/SrmEncEvidence.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <limits>
#include <random>
#include <string>
#include <vector>

using namespace srmd;

static int g_fail = 0, g_checks = 0;

static void check(bool ok, const std::string& what)
{
	++g_checks;
	if (ok) return;
	if (++g_fail < 60) printf("FAIL: %s\n", what.c_str());
}

static void eq(uint64_t got, uint64_t want, const std::string& what)
{
	check(got == want, what + ": " + std::to_string(got) + ", expected " + std::to_string(want));
}

// ---------------------------------------------------------------------------------------------
// Feeding and reading one group
// ---------------------------------------------------------------------------------------------

struct SRec
{
	uint8_t block;
	bool cont, first_in_block;
	uint64_t t;
	uint8_t type;
	std::vector<uint8_t> body;
};

static std::vector<SRec> collect(CGroupOut& out)
{
	std::vector<SRec> recs;
	SGroupBlock b;
	while (out.Block(b)) {
		CRecordReader r;
		r.Begin(b.payload, b.size, b.t_us);
		uint64_t t;
		uint8_t type;
		const uint8_t* body;
		size_t n;
		bool first = true;
		while (r.Next(t, type, body, n)) {
			SRec x;
			x.block = b.type;
			x.cont = b.cont;
			x.first_in_block = first;
			x.t = t;
			x.type = type;
			x.body.assign(body, body + n);
			recs.push_back(x);
			first = false;
		}
		check(!r.Bad(), "a block that reads");
	}
	return recs;
}

static std::vector<SRec> only(const std::vector<SRec>& all, uint8_t block, int type = -1)
{
	std::vector<SRec> r;
	for (const SRec& x : all)
		if (x.block == block && (type < 0 || x.type == type)) r.push_back(x);
	return r;
}

static std::string text(const CGroupOut& out, uint32_t id)
{
	const char* s;
	uint32_t n;
	return out.Text(id, s, n) ? std::string(s, n) : std::string("<none>");
}

// Group k covers the times k x 10^9 to (k + 1) x 10^9 us; the times of the facts are given from its start.
struct SEnv
{
	CGroupOut out;
	CEvidenceEncoder enc;
	uint32_t epoch = 0;
	uint64_t base = 0;
	SEnv()
	{
		SPrivacyNames names = SPrivacyNames();
		strcpy_s(names.user, "marek");
		check(out.TakeStart(names, 0, 10000000), "TakeStart");
		enc.TakeStart(out);
		out.Open(0);
		out.Now(kSpan);
		enc.Key(0, out);
	}
	void group(bool key = false)
	{
		base += kSpan;
		out.Open(epoch);
		out.Now(base + kSpan);
		if (key) enc.Key(base, out);
	}
	template <class T> void fact(uint16_t type, uint64_t t, const T& v) { enc.Fact(type, base + t, &v, sizeof(v), out); }
	void fact_bytes(uint16_t type, uint64_t t, const std::vector<uint8_t>& v) { enc.Fact(type, base + t, v.data(), (uint32_t)v.size(), out); }
	static const uint64_t kSpan = 1000000000ull;
};

template <class T> static std::vector<uint8_t> with_strings(T fixed, std::initializer_list<std::string> strings)
{
	int i = 0;
	for (const std::string& s : strings) fixed.len[i++] = (uint16_t)s.size();
	std::vector<uint8_t> v((const uint8_t*)&fixed, (const uint8_t*)&fixed + sizeof(fixed));
	for (const std::string& s : strings) v.insert(v.end(), s.begin(), s.end());
	return v;
}

static SFactFrame frame(uint64_t qpc, uint32_t flags, uint32_t frame_no)
{
	SFactFrame f = SFactFrame();
	f.qpc = qpc;
	f.flags = flags;
	f.time_global = (uint32_t)(qpc / 10000);
	f.ftime_delta = FloatBits(0.007f);
	f.measured = FloatBits(0.0069f);
	f.time_delta = 7;
	f.frame = frame_no;
	f.steps = frame_no / 2;
	return f;
}

// ---------------------------------------------------------------------------------------------
// FRAME
// ---------------------------------------------------------------------------------------------

static void test_frame()
{
	SEnv e;
	SFactFrame base = frame(1000, 0, 10);
	e.fact(EF_FRAME_BASE, 0, base);
	// A level: every frame an F.
	for (uint32_t i = 1; i <= 50; ++i)
		e.fact(EF_FRAME, i * 1000, frame(1000 + i * 70000, FRF_LEVEL_READY | FRF_ACTIVE, 10 + i));
	std::vector<SRec> r = collect(e.out);
	std::vector<SRec> fr = only(r, BT_FRAME);
	eq(fr.size(), 51, "an ANCHOR and 50 F");
	// The writer knows the dwTimeGlobal of the last F written: the world encoder's key age (review w1-laned-r1 A5).
	uint32_t tg = 0;
	check(e.out.TimeGlobal(tg) && tg == (1000 + 50 * 70000) / 10000, "TimeGlobal of the last F: " + std::to_string(tg));
	check(fr[0].type == FRAME_ANCHOR && fr[0].first_in_block, "the block starts with ANCHOR");
	SFrameAnchor a = SFrameAnchor();
	check(Decode(fr[0].body.data(), fr[0].body.size(), a) && a.qpc == 1000 && a.frame == 10 && a.steps == 5, "the anchor is the base of the take");
	SFrameAnchor b = a;
	for (size_t i = 1; i < fr.size(); ++i) {
		SFrameRec f = SFrameRec();
		check(fr[i].type == FRAME_F && Decode(fr[i].body.data(), fr[i].body.size(), b, f), "F decodes");
		eq(f.frame, 10 + i, "dwFrame");
		eq(f.qpc, 1000 + i * 70000, "qpc");
		check(f.measured == FloatBits(0.0069f) && f.ftime_delta == FloatBits(0.007f), "float bits as given");
		Advance(b, f);
	}
	// The next block starts with the running base.
	e.group();
	e.fact(EF_FRAME, 60000, frame(1000 + 51 * 70000, FRF_LEVEL_READY, 61));
	fr = only(collect(e.out), BT_FRAME);
	check(fr.size() == 2 && Decode(fr[0].body.data(), fr[0].body.size(), a) && a.frame == 60 && a.qpc == 1000 + 50 * 70000, "the base runs on into the next block");
	SFrameRec f = SFrameRec();
	check(Decode(fr[1].body.data(), fr[1].body.size(), a, f) && f.frame == 61, "and the F decodes against it");

	// The menu at 1000 frames per second: at most 60 F, each standing for the frames since the one before.
	e.group();
	uint32_t no = 61;
	uint64_t qpc = 1000 + 51 * 70000;
	for (int i = 0; i < 1000; ++i) {
		++no;
		qpc += 10000;
		e.fact(EF_FRAME, 100000 + i * 1000, frame(qpc, FRF_MENU | FRF_ACTIVE, no));
	}
	// Then the level is ready: the frames that were held get their F first.
	++no;
	qpc += 10000;
	e.fact(EF_FRAME, 100000 + 1000 * 1000, frame(qpc, FRF_LEVEL_READY, no));
	fr = only(collect(e.out), BT_FRAME);
	check(fr.size() >= 58 && fr.size() <= 64, "about 60 F in a second of menu: " + std::to_string(fr.size()));
	Decode(fr[0].body.data(), fr[0].body.size(), a);
	uint64_t frames = 0, ticks = 0, last_t = 0;
	bool gaps_ok = true;
	for (size_t i = 1; i < fr.size(); ++i) {
		SFrameRec x;
		check(Decode(fr[i].body.data(), fr[i].body.size(), a, x), "menu F decodes");
		frames += x.frame - a.frame;
		ticks += x.qpc - a.qpc;
		// The last two: the held frames get their F right before the ready one.
		if (i + 2 < fr.size() && i > 1 && fr[i].t - last_t < CEvidenceEncoder::kFrameGapUs) gaps_ok = false;
		if (i + 1 == fr.size()) check((x.flags & FRF_LEVEL_READY) && x.frame - a.frame == 1, "the ready frame stands for itself");
		last_t = fr[i].t;
		Advance(a, x);
	}
	check(gaps_ok, "no two menu F closer than 1/60 s");
	eq(frames, 1001, "every frame is counted");
	eq(ticks, 1001 * 10000, "and every tick");

	// A take that ends in the menu: the held frames are written at its end.
	e.group();
	for (int i = 0; i < 5; ++i) {
		++no;
		qpc += 10000;
		e.fact(EF_FRAME, 2000000 + i * 1000, frame(qpc, FRF_MENU, no));
	}
	e.enc.TakeEnd(e.out);
	fr = only(collect(e.out), BT_FRAME);
	check(fr.size() == 3, "ANCHOR, the first menu F and one for the rest: " + std::to_string(fr.size()));
	if (fr.size() == 3) {
		Decode(fr[0].body.data(), fr[0].body.size(), a);
		SFrameRec x;
		Decode(fr[1].body.data(), fr[1].body.size(), a, x);
		Advance(a, x);
		Decode(fr[2].body.data(), fr[2].body.size(), a, x);
		eq(x.frame, no, "the last frame of the take");
	}

	// LOADSTEP opens its block with an ANCHOR too.
	SEnv l;
	l.fact(EF_FRAME_BASE, 0, base);
	SFactU32 stage = { 7 };
	l.fact(EF_LOADSTEP, 5, stage);
	fr = only(collect(l.out), BT_FRAME);
	SFrameLoadStep ls;
	check(fr.size() == 2 && fr[0].type == FRAME_ANCHOR && fr[1].type == FRAME_LOADSTEP && Decode(fr[1].body.data(), fr[1].body.size(), ls) && ls.stage == 7, "LOADSTEP");
	check(l.enc.StateFlags() & STF_LOADING, "a load step means loading");

	// A menu F that is held when the load starts goes out before the load, not behind its LOADSTEP (review m0-w3-r1, 6).
	for (int kernel = 0; kernel < 2; ++kernel) {
		SEnv h;
		h.fact(EF_FRAME_BASE, 0, base);
		h.fact(EF_FRAME, 1, frame(2000, FRF_MENU, 11));
		h.fact(EF_FRAME, 2, frame(3000, FRF_MENU, 12));		// held: closer than 1/60 s to the F before
		if (kernel) {
			SFactKernel k = { KERNEL_START, { 0, 0 } };
			h.fact_bytes(EF_KERNEL, 500000, with_strings(k, { "l01_escape", "localhost" }));
		} else {
			h.fact(EF_LOADSTEP, 500000, stage);
		}
		fr = only(collect(h.out), BT_FRAME);
		const size_t want = kernel ? 3 : 4;
		check(fr.size() == want && fr[2].type == FRAME_F && fr[2].t == 2, std::string(kernel ? "KERNEL start" : "LOADSTEP")
			+ ": the held F first, at its own time: " + std::to_string(fr.size()));
	}

	// Without the base fact the first frame becomes the base.
	SEnv n;
	n.fact(EF_FRAME, 1, frame(500, FRF_LEVEL_READY, 3));
	fr = only(collect(n.out), BT_FRAME);
	check(fr.size() == 2 && Decode(fr[0].body.data(), fr[0].body.size(), a) && a.frame == 3 && Decode(fr[1].body.data(), fr[1].body.size(), a, f) && f.frame == 3, "base from the first frame");
}

// ---------------------------------------------------------------------------------------------
// ACTOR
// ---------------------------------------------------------------------------------------------

static SFactActor actor(float x)
{
	SFactActor a = SFactActor();
	a.word[0] = FloatBits(x);
	a.word[1] = FloatBits(2.f);
	a.word[2] = FloatBits(-3.f);
	a.word[6] = FloatBits(0.5f);
	a.word[8] = 17;
	a.word[10] = ACF_PRESENT | ACF_ALIVE | ACF_FIRST_PERSON;
	return a;
}

static std::vector<uint8_t> slow(float health, const std::string& section)
{
	SFactActorSlow s = SFactActorSlow();
	s.health = health;
	s.power = 1.f;
	s.slot = 2;
	s.ammo_magazine = 30;
	s.ammo_total = 70000;		// above u16: clamped
	s.money = 5000;
	s.weight = 12.5f;
	return with_strings(s, { section });
}

static void test_actor()
{
	SEnv e;
	e.fact_bytes(EF_ACTOR_SLOW, 1, slow(1.f, "wpn_ak74"));
	check(only(collect(e.out), BT_ACTOR).empty(), "SLOW waits for the first A");
	e.group();
	e.fact(EF_ACTOR, 10, actor(1.f));
	e.fact(EF_ACTOR, 20, actor(1.5f));
	e.fact_bytes(EF_ACTOR_SLOW, 25, slow(1.f, "wpn_ak74"));
	e.fact_bytes(EF_ACTOR_SLOW, 26, slow(0.5f, "wpn_ak74"));
	std::vector<SRec> r = only(collect(e.out), BT_ACTOR);
	check(r.size() == 4 && r[0].type == ACTOR_A && r[1].type == ACTOR_SLOW && r[2].type == ACTOR_A && r[3].type == ACTOR_SLOW, "A, the waiting SLOW, A, the changed SLOW (the same one is not repeated)");
	SActorRec base = SActorRec(), v = SActorRec();
	check(Decode(r[0].body.data(), r[0].body.size(), base, v) && v.word[0] == FloatBits(1.f) && v.word[8] == 17, "the first A is complete");
	check(Decode(r[2].body.data(), r[2].body.size(), v, v) && v.word[0] == FloatBits(1.5f) && v.word[1] == FloatBits(2.f), "the second against the first");
	SActorSlow s;
	check(Decode(r[1].body.data(), r[1].body.size(), s) && s.health == 1.f && s.ammo_total == 65535 && text(e.out, s.active_item) == "wpn_ak74", "SLOW");
	check(Decode(r[3].body.data(), r[3].body.size(), s) && s.health == 0.5f, "the change");

	// A new block: its first A is complete again. A key group: SLOW after its first A.
	e.group(true);
	e.fact_bytes(EF_ACTOR_SLOW, 30, slow(0.5f, "wpn_ak74"));
	e.fact(EF_ACTOR, 40, actor(1.5f));
	r = only(collect(e.out), BT_ACTOR);
	check(r.size() == 2 && r[0].type == ACTOR_A && r[1].type == ACTOR_SLOW, "key group: A then SLOW");
	base = SActorRec();
	check(Decode(r[0].body.data(), r[0].body.size(), base, v) && v.word[0] == FloatBits(1.5f), "base zero at the block start");

	// A changed SLOW (no base) that opens the block: the A after it still decodes from a zero base (review m0-w3-r1, 1).
	e.group();
	e.fact_bytes(EF_ACTOR_SLOW, 30, slow(0.5f, "wpn_knife"));
	SFactActor a101 = actor(101.f);
	a101.word[10] = 3;
	e.fact(EF_ACTOR, 40, a101);
	r = only(collect(e.out), BT_ACTOR);
	base = SActorRec();
	check(r.size() == 2 && r[0].type == ACTOR_SLOW && r[1].type == ACTOR_A && Decode(r[1].body.data(), r[1].body.size(), base, v)
		&& v.word[0] == FloatBits(101.f) && v.word[1] == FloatBits(2.f) && v.word[10] == 3, "A after a SLOW that opened the block");

	// A block split at 256 KiB: the first A of the CONT block is complete again, and every A decodes.
	e.group();
	for (int i = 0; i < 40000; ++i) {
		SFactActor a = actor((float)i);
		a.word[3] = (uint32_t)i * 2654435761u & 0x3FFFFFFF;		// velocity bits that change a lot
		e.fact(EF_ACTOR, 100 + i, a);
	}
	{
		SGroupBlock b;
		int blocks = 0, conts = 0, i = 0;
		bool all = true;
		while (e.out.Block(b)) {
			if (b.type != BT_ACTOR) continue;
			++blocks;
			if (b.cont) ++conts;
			CRecordReader rd;
			rd.Begin(b.payload, b.size, b.t_us);
			uint64_t t;
			uint8_t type;
			const uint8_t* body;
			size_t n;
			SActorRec bb = SActorRec(), x = SActorRec();
			while (rd.Next(t, type, body, n)) {
				if (type != ACTOR_A) continue;
				if (!Decode(body, n, bb, x) || x.word[0] != FloatBits((float)i)) all = false;
				bb = x;
				++i;
			}
		}
		check(blocks >= 2 && conts == blocks - 1 && i == 40000 && all, "A over a split: " + std::to_string(blocks) + " blocks, " + std::to_string(i) + " records");
	}

	// Values that are not finite or too far away are replaced by the last valid one and counted.
	e.group();
	SFactActor bad = actor(1.75f);
	bad.word[1] = FloatBits(1e6f);		// beyond 100 km
	bad.word[6] = 0x7FC00000u;			// NaN yaw
	e.fact(EF_ACTOR, 50, bad);
	e.fact_bytes(EF_ACTOR_SLOW, 51, slow(std::numeric_limits<float>::infinity(), ""));
	e.enc.Idle(60, e.out);
	std::vector<SRec> all = collect(e.out);
	r = only(all, BT_ACTOR);
	base = SActorRec();
	check(r.size() == 2 && Decode(r[0].body.data(), r[0].body.size(), base, v) && v.word[0] == FloatBits(1.75f) && v.word[1] == FloatBits(2.f) && v.word[6] == FloatBits(0.5f), "replaced by the last valid values");
	check(Decode(r[1].body.data(), r[1].body.size(), s) && s.health == 0.5f && s.active_item == 0, "SLOW: health replaced, no section");
	std::vector<SRec> notes = only(all, BT_EVT, EVT_NOTE);
	SEvtNote note;
	check(notes.size() == 1 && Decode(notes[0].body.data(), notes[0].body.size(), note) && note.kind == NOTE_NOT_FINITE && note.count == 3, "NOTE 1 counts three values");
}

// ---------------------------------------------------------------------------------------------
// CAM
// ---------------------------------------------------------------------------------------------

static void rotation(const float q[4], float m[9])
{
	const float x = q[0], y = q[1], z = q[2], w = q[3];
	// Fmatrix::rotation(Fquaternion) of xrCore/vector.h: rows i, j, k.
	m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y - w * z); m[2] = 2 * (x * z + w * y);
	m[3] = 2 * (x * y + w * z); m[4] = 1 - 2 * (x * x + z * z); m[5] = 2 * (y * z - w * x);
	m[6] = 2 * (x * z - w * y); m[7] = 2 * (y * z + w * x); m[8] = 1 - 2 * (x * x + y * y);
}

static SFactCam cam(const float q[4], float x, float fov, float n, float f)
{
	SFactCam c = SFactCam();
	float m[9];
	rotation(q, m);
	for (int i = 0; i < 3; ++i) {
		c.right[i] = m[i];
		c.top[i] = m[3 + i];
		c.direction[i] = m[6 + i];
	}
	c.position[0] = x;
	c.position[1] = 1.7f;
	c.position[2] = -40.f;
	c.fov = fov;
	c.aspect = 1.7777778f;
	c.proj[0] = 1.f;
	c.proj[5] = 1.f;
	c.proj[10] = f / (f - n);
	c.proj[11] = 1.f;
	c.proj[14] = -n * f / (f - n);
	return c;
}

static void test_cam()
{
	std::mt19937 rng(7);
	std::uniform_real_distribution<float> u(-1.f, 1.f);
	// The orientation: the engine's rotation of the decoded quaternion gives the basis back (Q62, 0.0003 degree).
	double worst = 0;
	for (int i = 0; i < 20000; ++i) {
		float q[4] = { u(rng), u(rng), u(rng), u(rng) };
		if (i < 8) { for (int k = 0; k < 4; ++k) q[k] = 0; q[i % 4] = i < 4 ? 1.f : -1.f; }
		const float len = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
		if (len < 0.1f) continue;
		for (float& c : q) c /= len;
		float m[9];
		rotation(q, m);
		float back[4];
		CameraQuat(m, m + 3, m + 6, back);
		float unpacked[4];
		QuatUnpack(QuatPack(back, 20), 20, unpacked);
		// The angle from the distance of the two (or of one and the negated other): acos near 1 loses the digits.
		double d1 = 0, d2 = 0;
		for (int k = 0; k < 4; ++k) {
			d1 += ((double)q[k] - unpacked[k]) * ((double)q[k] - unpacked[k]);
			d2 += ((double)q[k] + unpacked[k]) * ((double)q[k] + unpacked[k]);
		}
		const double d = sqrt(d1 < d2 ? d1 : d2);
		const double angle = 4 * asin(d / 2 > 1 ? 1 : d / 2) * 57.29577951;
		if (angle > worst) worst = angle;
	}
	check(worst < 0.0006, "orientation round trip within 0.0006 degree: " + std::to_string(worst));
	float none[4];
	const float z[3] = { 0, 0, 0 };
	CameraQuat(z, z, z, none);
	check(none[0] == 0 && none[1] == 0 && none[2] == 0 && none[3] == 1, "a zero basis gives no rotation");

	float n, f;
	const SFactCam c0 = cam(none, 0, 67.5f, 0.2f, 300.f);
	ProjectionNearFar(c0.proj, n, f);
	check(fabsf(n - 0.2f) < 1e-4f && fabsf(f - 300.f) < 0.5f, "near and far: " + std::to_string(n) + " " + std::to_string(f));

	SEnv e;
	float q[4] = { 0.1f, 0.7f, 0.1f, 0.7f };
	SFactCam c = cam(q, 10.f, 67.5f, 0.2f, 300.f);
	c.flags = CAF_PRECACHE;
	e.fact(EF_CAM, 10, c);
	c.flags = 0;
	c.position[0] = 10.5f;
	e.fact(EF_CAM, 20, c);
	SFactFloat3 tp = { { 1.f, 2.f, 3.f } };
	e.fact(EF_TELEPORT, 25, tp);
	c.fov = std::numeric_limits<float>::quiet_NaN();
	e.fact(EF_CAM, 30, c);
	c.fov = 67.5f;
	c.aspect = 0.f;			// outside the limits: replaced, counted
	e.fact(EF_CAM, 35, c);
	c.aspect = 1.7777778f;
	e.enc.Idle(40, e.out);
	std::vector<SRec> all = collect(e.out);
	std::vector<SRec> r = only(all, BT_CAM, CAM_C);
	SCamRec base = SCamRec(), v = SCamRec();
	check(r.size() == 4 && Decode(r[0].body.data(), r[0].body.size(), base, v), "four C");
	check(v.flags == (CAF_PRECACHE | CAF_CUT), "the first C of a take is a cut, and precache is kept");
	check(BitsFloat(v.word[CW_POSITION]) == 10.f && BitsFloat(v.word[CW_FOV]) == 67.5f && fabsf(BitsFloat(v.word[CW_NEAR]) - 0.2f) < 1e-4f, "words");
	base = v;
	check(Decode(r[1].body.data(), r[1].body.size(), base, v) && v.flags == 0 && BitsFloat(v.word[0]) == 10.5f, "the second against the first, no cut");
	base = v;
	check(Decode(r[2].body.data(), r[2].body.size(), base, v) && v.flags == CAF_CUT && BitsFloat(v.word[CW_FOV]) == 67.5f, "a teleport cuts; a NaN fov is replaced");
	base = v;
	check(Decode(r[3].body.data(), r[3].body.size(), base, v) && fabsf(BitsFloat(v.word[CW_ASPECT]) - 1.7777778f) < 1e-6f, "an aspect of 0 is replaced");
	std::vector<SRec> notes = only(all, BT_EVT, EVT_NOTE);
	SEvtNote note;
	check(notes.size() == 1 && Decode(notes[0].body.data(), notes[0].body.size(), note) && note.count == 2, "and both are counted");

	// PP: on change, and again in a key group. A new block starts with a zero base.
	e.group();
	SFactPp pp = SFactPp();
	pp.value[0] = 0.5f;
	e.fact(EF_PP, 50, pp);
	e.fact(EF_PP, 51, pp);
	pp.value[1] = 0.25f;
	e.fact(EF_PP, 52, pp);
	c.fov = 70.f;
	e.fact(EF_CAM, 53, c);
	r = only(collect(e.out), BT_CAM);
	check(r.size() == 3 && r[0].type == CAM_PP && r[1].type == CAM_PP && r[2].type == CAM_C, "PP twice: the repeat is not written");
	base = SCamRec();
	check(r.size() == 3 && Decode(r[2].body.data(), r[2].body.size(), base, v) && BitsFloat(v.word[0]) == 10.5f, "C complete in a new block");
	e.group(true);
	const std::vector<SRec> kg = collect(e.out);
	r = only(kg, BT_CAM, CAM_PP);
	SCamPp ppv;
	check(r.size() == 1 && Decode(r[0].body.data(), r[0].body.size(), ppv) && ppv.value[1] == 0.25f, "PP in the key group");
	// A key group may hold no rendered frame: the last C is written again, flagged carried (E.6a CAM).
	r = only(kg, BT_CAM, CAM_C);
	base = SCamRec();
	check(r.size() == 1 && Decode(r[0].body.data(), r[0].body.size(), base, v) && v.flags == CAF_CARRIED &&
		BitsFloat(v.word[0]) == 10.5f && BitsFloat(v.word[CW_FOV]) == 70.f, "the last C again in the key group, carried");
	{
		// Before any valid value the camera has neutral values, so that the record is written at all.
		SEnv fresh;
		SFactCam bad = cam(q, 1.f, std::numeric_limits<float>::quiet_NaN(), 0.2f, 300.f);
		bad.aspect = 0.f;
		fresh.fact(EF_CAM, 10, bad);
		r = only(collect(fresh.out), BT_CAM, CAM_C);
		base = SCamRec();
		check(r.size() == 1 && Decode(r[0].body.data(), r[0].body.size(), base, v) && BitsFloat(v.word[CW_FOV]) == 67.5f &&
			BitsFloat(v.word[CW_ASPECT]) == 1.f, "C: no valid fov or aspect yet: neutral values");
	}
	// An epoch cuts the camera.
	e.enc.Epoch(1, e.out);
	e.group();
	e.fact(EF_CAM, 60, c);
	r = only(collect(e.out), BT_CAM, CAM_C);
	base = SCamRec();
	check(r.size() == 1 && Decode(r[0].body.data(), r[0].body.size(), base, v) && v.flags == CAF_CUT, "the first C of an epoch is a cut");
}

// CAM TURN (E.6a): behind the C of its frame and at its time, only when something is turned, again behind the carried C of a
// key group; an angle that is not finite or beyond the limit is no turn and is counted, a shift is held to 0.1 mm.
static void test_cam_turn()
{
	SEnv e;
	float q[4] = { 0.f, 0.f, 0.f, 1.f };
	SFactCam c = cam(q, 10.f, 67.5f, 0.2f, 300.f);
	e.fact(EF_CAM, 10, c);
	c.turn_drawn = 0.25f;
	c.turn_view = -0.5f;
	c.turn_hud[0] = 0.00123f;
	c.turn_hud[1] = -0.004f;
	c.turn_hud[2] = 5.f;
	e.fact(EF_CAM, 20, c);
	c.turn_drawn = 0.f;
	c.turn_view = 0.1f;
	c.turn_hud[0] = c.turn_hud[1] = c.turn_hud[2] = 0.f;
	e.fact(EF_CAM, 30, c);
	c.turn_drawn = 3.2f;
	c.turn_view = std::numeric_limits<float>::quiet_NaN();
	e.fact(EF_CAM, 40, c);
	e.enc.Idle(45, e.out);
	std::vector<SRec> all = collect(e.out);
	std::vector<SRec> r = only(all, BT_CAM);
	eq(r.size(), 6, "four C and two TURN");
	SCamTurn v;
	if (r.size() == 6) {
		check(r[0].type == CAM_C && r[1].type == CAM_C && r[2].type == CAM_TURN && r[3].type == CAM_C && r[4].type == CAM_TURN &&
			r[5].type == CAM_C, "a TURN follows its C, none without a turn");
		check(r[2].t == r[1].t && r[4].t == r[3].t, "a TURN has the time of its C");
		check(Decode(r[2].body.data(), r[2].body.size(), v) && v.drawn == 0.25f && v.view == -0.5f && v.hud[0] == 12 && v.hud[1] == -40 &&
			v.hud[2] == 32767, "TURN: angles, the shift in 0.1 mm and held to its limit");
		check(Decode(r[4].body.data(), r[4].body.size(), v) && v.drawn == 0.f && v.view == 0.1f && !v.hud[0] && !v.hud[1] && !v.hud[2],
			"TURN: a view that is not drawn");
	}
	std::vector<SRec> notes = only(all, BT_EVT, EVT_NOTE);
	SEvtNote note;
	check(notes.size() == 1 && Decode(notes[0].body.data(), notes[0].body.size(), note) && note.count == 2, "an angle beyond the limit and one that is not finite are counted");

	// The carried C of a key group takes its TURN along; a C without one does not.
	e.group();
	c.turn_drawn = 0.f;
	c.turn_view = 0.3f;
	e.fact(EF_CAM, 50, c);
	collect(e.out);
	e.group(true);
	r = only(collect(e.out), BT_CAM);
	check(r.size() == 2 && r[0].type == CAM_C && r[1].type == CAM_TURN && r[1].t == r[0].t && Decode(r[1].body.data(), r[1].body.size(), v) &&
		v.view == 0.3f, "the key group: the carried C and its TURN");
	c.turn_view = 0.f;
	e.fact(EF_CAM, 60, c);
	collect(e.out);
	e.group(true);
	r = only(collect(e.out), BT_CAM);
	check(r.size() == 1 && r[0].type == CAM_C, "the key group: a carried C without a turn has no TURN");
}

// ---------------------------------------------------------------------------------------------
// INPUT
// ---------------------------------------------------------------------------------------------

static std::vector<uint8_t> device(uint32_t dev, int32_t hr, uint32_t count, bool masked, uint32_t first_seq)
{
	SFactDevice d = SFactDevice();
	d.device = dev;
	d.hresult = hr;
	d.count = count;
	d.masked = masked ? 1 : 0;
	std::vector<uint8_t> v((uint8_t*)&d, (uint8_t*)&d + sizeof(d));
	for (uint32_t i = 0; i < count; ++i) {
		SFactInputItem it = { 0x11 + i % 3, i % 2 ? 0x80u : 0u, 1000 + i * 3, first_seq + i };
		v.insert(v.end(), (uint8_t*)&it, (uint8_t*)&it + sizeof(it));
	}
	return v;
}

// The main menu without a level: the device has no camera, its projection has no depth (m33 = 1, m43 = 0). That is no
// bad value: the last near and far stay and nothing is counted (E.9).
static void test_cam_without_depth()
{
	SEnv e;
	float q[4] = { 0.f, 0.f, 0.f, 1.f };
	SFactCam flat = cam(q, 10.f, 67.5f, 0.2f, 300.f);
	flat.proj[10] = 1.f;
	flat.proj[14] = 0.f;
	e.fact(EF_CAM, 10, flat);								// before any camera: the defaults
	e.fact(EF_CAM, 20, cam(q, 10.f, 67.5f, 0.5f, 200.f));
	flat.proj[14] = -0.f;
	e.fact(EF_CAM, 30, flat);
	e.enc.Idle(40, e.out);
	std::vector<SRec> all = collect(e.out);
	std::vector<SRec> r = only(all, BT_CAM, CAM_C);
	check(r.size() == 3, "three C");
	SCamRec base = SCamRec(), v = SCamRec();
	float near_want[3] = { 0.2f, 0.5f, 0.5f }, far_want[3] = { 300.f, 200.f, 200.f };
	for (size_t i = 0; i < r.size() && i < 3; ++i) {
		const std::string what = "C " + std::to_string(i) + " around a projection without depth";
		check(Decode(r[i].body.data(), r[i].body.size(), base, v), what);
		check(fabsf(BitsFloat(v.word[CW_NEAR]) - near_want[i]) < 1e-3f && fabsf(BitsFloat(v.word[CW_FAR]) - far_want[i]) < 0.5f, what + ": near and far");
		base = v;
	}
	check(only(all, BT_EVT, EVT_NOTE).empty(), "no depth: no NOTE");

	// Other broken projections still count, near and far each once.
	e.group();
	flat.proj[10] = std::numeric_limits<float>::quiet_NaN();
	flat.proj[14] = 0.f;
	e.fact(EF_CAM, 50, flat);
	flat.proj[10] = 1.f;
	flat.proj[14] = std::numeric_limits<float>::quiet_NaN();
	e.fact(EF_CAM, 60, flat);
	e.enc.Idle(70, e.out);
	std::vector<SRec> notes = only(collect(e.out), BT_EVT, EVT_NOTE);
	SEvtNote note;
	check(notes.size() == 1 && Decode(notes[0].body.data(), notes[0].body.size(), note) && note.kind == NOTE_NOT_FINITE && note.count == 4, "a projection that is not finite is counted");
}

// STATE bit 0 says what Device.Paused() says: the timer stands. Opening the main menu stops only the sound first.
static void test_pause_state()
{
	SEnv e;
	const struct { uint32_t on, timer, sound; bool paused; const char* what; } list[] = {
		{ 1, 0, 1, false, "sound only, on" }, { 1, 1, 0, true, "timer on" }, { 0, 0, 1, true, "sound only, off" },
		{ 1, 0, 1, true, "sound only, on again" }, { 0, 1, 0, false, "timer off" }, { 0, 0, 1, false, "sound only, off again" },
	};
	uint64_t t = 10;
	for (const auto& c : list) {
		const SFactPause f = { c.on, c.timer, c.sound, { 0 } };
		e.fact_bytes(EF_PAUSE, t++, with_strings(f, { "mm" }));
		check(((e.enc.StateFlags() & STF_PAUSED) != 0) == c.paused, std::string("the paused bit after: ") + c.what);
	}
	check(only(collect(e.out), BT_EVT, EVT_PAUSE).size() == 6, "every PAUSE is recorded");
}

static void test_input()
{
	eq(DeviceResult(0), 0, "ok");
	eq(DeviceResult(1), 1, "overflow");
	eq(DeviceResult((int32_t)0x8007001E), 2, "lost");
	eq(DeviceResult((int32_t)0x8007000C), 2, "not acquired");
	eq(DeviceResult((int32_t)0x80070005), 3, "other");

	SEnv e;
	e.fact_bytes(EF_DEVICE, 10, device(1, 0, 150, true, 100));
	e.fact_bytes(EF_DEVICE, 11, device(0, 1, 3, true, 7));
	e.fact_bytes(EF_DEVICE, 12, device(0, (int32_t)0x80070005, 0, false, 0));
	SFactDelivered dl = { 0, 1, 0x1E, 0, 0 };
	e.fact(EF_DELIVERED, 13, dl);
	dl.kind = 6;
	dl.dx = -5;
	dl.dy = 3;
	e.fact(EF_DELIVERED, 14, dl);
	SFactLevelInput li = { 0, 0x11, 4, 0, 0 };
	e.fact(EF_LEVEL_INPUT, 15, li);
	SFactLook look = { 3, -2, 0.1f, 0.1f, 1.f, 0.2f, 1.1f, std::numeric_limits<float>::infinity() };
	e.fact(EF_LOOK, 16, look);
	std::vector<SRec> r = only(collect(e.out), BT_INPUT);
	eq(r.size(), 9, "3 + 1 + 1 DEVICE, 2 DELIVERED, LEVEL, LOOK");
	SInputBase base = SInputBase();
	uint32_t items = 0, seq_ok = 1;
	for (int i = 0; i < 3; ++i) {
		SInputDeviceView d;
		check(Decode(r[i].body.data(), r[i].body.size(), base, d) && d.device == 1 && d.result == 0, "mouse record");
		for (uint32_t k = 0; k < d.count; ++k) {
			SInputItem it;
			if (!Item(d, k, it) || it.sequence != 100 + items || it.offset == (uint32_t)kMaskedKey) seq_ok = 0;
			++items;
		}
		check(d.count == (i < 2 ? 64u : 22u), "split at 64");
		Advance(base, d);
	}
	check(seq_ok && items == 150, "all mouse items, sequence through the split, mouse never masked");
	SInputDeviceView d;
	check(Decode(r[3].body.data(), r[3].body.size(), base, d) && d.device == 0 && d.result == 1 && d.count == 3, "keyboard, overflow");
	SInputItem it;
	check(Item(d, 1, it) && it.offset == (uint32_t)kMaskedKey && it.data == 0x80 && it.time_ms == 1003 && it.sequence == 8, "a masked key keeps its timing and state");
	Advance(base, d);
	check(Decode(r[4].body.data(), r[4].body.size(), base, d) && d.result == 3 && d.count == 0, "an error without items");
	SInputDelivered dv;
	check(Decode(r[5].body.data(), r[5].body.size(), dv) && dv.key == (uint32_t)kMaskedKey, "a delivered key is masked");
	check(Decode(r[6].body.data(), r[6].body.size(), dv) && dv.kind == 6 && dv.dx == -5 && dv.dy == 3, "mouse move");
	SInputLevel lv;
	check(r[7].type == INPUT_LEVEL && Decode(r[7].body.data(), r[7].body.size(), lv) && lv.dik == 0x11 && lv.action == 4, "LEVEL");
	// LOOK with an infinite angle: replaced by 0 (no valid value before), the record is kept.
	collect(e.out);
	SEnv l;
	l.fact(EF_LOOK, 1, look);
	r = only(collect(l.out), BT_INPUT, INPUT_LOOK);
	SInputLook lk;
	check(r.size() == 1 && Decode(r[0].body.data(), r[0].body.size(), lk) && lk.pitch1 == 0.f && lk.yaw1 == 1.1f, "LOOK");

	// A new block: the base of DEVICE starts again.
	e.group();
	e.fact_bytes(EF_DEVICE, 20, device(1, 0, 2, false, 5000));
	r = only(collect(e.out), BT_INPUT);
	base = SInputBase();
	check(r.size() == 1 && Decode(r[0].body.data(), r[0].body.size(), base, d) && Item(d, 0, it) && it.sequence == 5000, "zero base in a new block");

	// A DELIVERED hold (no base) that opens the block: the DEVICE after it still decodes from a zero base (review
	// m0-w3-r1, 1).
	e.group();
	SFactDelivered hold = { 0, 1, 0x11, 0, 0 };
	e.fact(EF_DELIVERED, 20, hold);
	e.fact_bytes(EF_DEVICE, 21, device(1, 0, 2, false, 5004));
	r = only(collect(e.out), BT_INPUT);
	base = SInputBase();
	check(r.size() == 2 && r[0].type == INPUT_DELIVERED && Decode(r[1].body.data(), r[1].body.size(), base, d) && Item(d, 0, it)
		&& it.sequence == 5004 && it.time_ms == 1000, "DEVICE after a DELIVERED that opened the block");

	// A DEVICE that the group refuses (full at 32 MiB) does not become the base: the next one that fits still decodes
	// (review m0-w3-r1, 5).
	e.group();
	const uint32_t big_count = 64, bigs = 200000;
	for (uint32_t i = 0; i < bigs; ++i)
		e.fact_bytes(EF_DEVICE, 100 + i, device(1, 0, big_count, false, 1000000 + i * 1000));
	for (uint32_t i = 0; i < 8; ++i)
		e.fact_bytes(EF_DEVICE, 300000 + i, device(1, 0, 1, false, 900000000 + i));
	{
		SGroupBlock b;
		uint32_t got_big = 0, got_small = 0, small_ok = 0;
		bool big_ok = true;
		while (e.out.Block(b)) {
			if (b.type != BT_INPUT) continue;
			CRecordReader rd;
			rd.Begin(b.payload, b.size, b.t_us);
			uint64_t t;
			uint8_t type;
			const uint8_t* body;
			size_t n;
			SInputBase bb = SInputBase();
			while (rd.Next(t, type, body, n)) {
				SInputDeviceView x;
				SInputItem first;
				if (type != INPUT_DEVICE || !Decode(body, n, bb, x) || !Item(x, 0, first)) { big_ok = false; continue; }
				if (x.count == big_count) {
					if (first.sequence != 1000000 + got_big * 1000) big_ok = false;
					++got_big;
				} else {
					if (first.sequence == 900000000 + got_small) ++small_ok;
					++got_small;
				}
				Advance(bb, x);
			}
		}
		check(got_big < bigs && got_small > 0, "the group is full before the small records: " + std::to_string(got_big) + " "
			+ std::to_string(got_small));
		check(big_ok && small_ok == got_small, "a refused DEVICE is not the base of the next: " + std::to_string(small_ok) + " of "
			+ std::to_string(got_small));
	}
}

// ---------------------------------------------------------------------------------------------
// EVT
// ---------------------------------------------------------------------------------------------

static SFactTimer timer(uint32_t state, uint64_t rta, const char* split)
{
	SFactTimer t = SFactTimer();
	t.state = state;
	t.start_reason = 3;
	t.rta_ticks = rta;
	t.igt_ticks = rta / 2;
	t.zero_qpc = 777;
	t.split_index = split[0] ? 2 : -1;
	t.split_count = 9;
	t.stutter_ms = 50;
	strcpy_s(t.split_name, split);
	return t;
}

static std::vector<uint8_t> cvarsnap(uint32_t reason, const std::vector<std::pair<std::string, std::string>>& items)
{
	SFactCvarSnap s = { reason, (uint32_t)items.size() };
	std::vector<uint8_t> v((uint8_t*)&s, (uint8_t*)&s + sizeof(s));
	for (const auto& i : items) {
		const uint16_t len[2] = { (uint16_t)i.first.size(), (uint16_t)i.second.size() };
		v.insert(v.end(), (const uint8_t*)len, (const uint8_t*)len + sizeof(len));
		v.insert(v.end(), i.first.begin(), i.first.end());
		v.insert(v.end(), i.second.begin(), i.second.end());
	}
	return v;
}

static void test_evt()
{
	SEnv e;
	check(only(collect(e.out), BT_EVT).empty() && !e.enc.StateValid(), "the Key of a new take writes nothing");
	e.group();
	SFactState st = SFactState();
	st.flags = STF_ACTIVE | STF_LEVEL_READY;
	st.load_stage = 3;
	st.time_factor = 10.f;
	st.features = 5;
	st.tf = timer(TFS_RUNNING, 123456, "bar");
	e.fact_bytes(EF_STATE, 1, with_strings(st, { "l01_escape", "quick save", "" }));
	e.fact_bytes(EF_CVARSNAP, 2, cvarsnap(0, { { "ph_frequency", "100" }, { "cdkey", "ABCD-1234" }, { "bad name!", "1" }, { "fov", "67.5" }, { "mm_net_srv_name", "OLDPC7" }, { "mm_net_player_name", "John Doe" } }));
	std::vector<SRec> r = only(collect(e.out), BT_EVT);
	check(r.size() == 2 && r[0].type == EVT_STATE && r[0].first_in_block && r[1].type == EVT_CVARSNAP, "STATE first, then the snapshot");
	SEvtState s;
	check(Decode(r[0].body.data(), r[0].body.size(), s) && s.flags == (STF_ACTIVE | STF_LEVEL_READY) && s.features == 5 && s.tf.rta_ticks == 123456 && s.time_factor == 10.f, "STATE");
	check(text(e.out, s.level) == "l01_escape" && text(e.out, s.save) == "quick save" && s.load_title == 0 && text(e.out, s.tf.split_name) == "bar", "STATE strings");
	SEvtCvarSnapView cv;
	check(Decode(r[1].body.data(), r[1].body.size(), cv) && cv.count == 5 && cv.reason == 0, "a bad name is left out");
	SCvarItem item;
	check(Item(cv, 1, item) && text(e.out, item.name) == "cdkey" && text(e.out, item.status) == "***", "a secret status");
	check(Item(cv, 2, item) && text(e.out, item.status) == "67.5", "a plain status");
	for (uint32_t i = 3; i < 5; ++i) check(Item(cv, i, item) && text(e.out, item.status) == "***", "a name that may be that of another PC: " + text(e.out, item.name));

	// Events change the mirror, and the next key group repeats it as STATE, first in its EVT block.
	e.group();
	SFactU32 on = { 1 };
	e.fact(EF_MENU, 10, on);
	SFactPause pause = { 1, 1, 0, { 0 } };
	e.fact_bytes(EF_PAUSE, 11, with_strings(pause, { "menu" }));
	SFactFeature feat = { 3, 1, { 0 } };
	e.fact_bytes(EF_FEATURE, 12, with_strings(feat, { "editor" }));
	SFactCmd cmd = { 1, 0, 1, { 0, 0 } };
	e.fact_bytes(EF_CMD, 13, with_strings(cmd, { "cdkey", "SECRET" }));
	e.fact_bytes(EF_CMD, 14, with_strings(cmd, { "ph_frequency", "50" }));
	e.fact_bytes(EF_CMD, 15, with_strings(cmd, { "g_god", "" }));
	SFactStrings2 cvar = { { 0, 0 } };
	e.fact_bytes(EF_CVAR, 16, with_strings(cvar, { "user_password", "hunter2" }));
	SFactTimerEvent te = SFactTimerEvent();
	te.kind = TIMER_RESET;
	te.tf = timer(TFS_RUNNING | TFS_ARMED, 999999, "garbage");
	e.fact(EF_TIMER, 17, te);
	e.fact(EF_TIMER_MIRROR, 18, timer(TFS_ARMED, 0, ""));
	SFactFloat tfac = { 1.f };
	e.fact(EF_TIMEFACTOR, 19, tfac);
	e.enc.Fact(EF_DEATH, 20, nullptr, 0, e.out);
	SFactItem item_take = { 0, { 0 } };
	e.fact_bytes(EF_ITEM, 21, with_strings(item_take, { "medkit" }));
	e.fact_bytes(EF_ITEM, 22, with_strings(item_take, { "" }));		// no section: lost
	SFactHit hit = { 0.25f, 7, 0x1234 };
	e.fact(EF_HIT, 23, hit);
	SFactU32 rnd = { 0xDEADBEEF };
	e.fact(EF_RANDOM, 24, rnd);
	SFactVidMode vm = { 1920, 1080, 1, 2, 1.f, 1.f, 1.f };
	e.fact(EF_VIDMODE, 25, vm);
	SFactSequence seq = { 1, { 0 } };
	e.fact_bytes(EF_SEQUENCE, 26, with_strings(seq, { "intro" }));
	e.fact_bytes(EF_CMD, 26, with_strings(cmd, { "start", "server(x/single) client(10.1.2.3/PSW = abc/cdkey=def)" }));
	std::vector<SRec> all = collect(e.out);
	r = only(all, BT_EVT);
	{
		SEvtCmd c = SEvtCmd();
		check(r.back().type == EVT_CMD && Decode(r.back().body.data(), r.back().body.size(), c) && text(e.out, c.args) == "server(x/single) client(%address%/PSW =***/cdkey=***)",
			"the secrets in the arguments of a command: " + text(e.out, c.args));
		r.pop_back();
	}
	std::vector<uint8_t> types;
	for (const SRec& x : r) types.push_back(x.type);
	const std::vector<uint8_t> want = { EVT_MENU, EVT_PAUSE, EVT_FEATURE, EVT_CMD, EVT_CMD, EVT_CMD, EVT_CVAR, EVT_TIMER, EVT_TIMEFACTOR, EVT_DEATH, EVT_ITEM,
		EVT_HIT, EVT_RANDOM, EVT_VIDMODE, EVT_SEQUENCE };
	check(types == want, "the events in order, the item without a section is lost");
	SEvtCmd c;
	check(Decode(r[3].body.data(), r[3].body.size(), c) && text(e.out, c.args) == "***" && c.origin == 1 && c.enabled, "secret arguments");
	check(Decode(r[4].body.data(), r[4].body.size(), c) && text(e.out, c.args) == "50", "plain arguments");
	check(Decode(r[5].body.data(), r[5].body.size(), c) && c.args == 0, "no arguments");
	SEvtCvar cv1;
	check(Decode(r[6].body.data(), r[6].body.size(), cv1) && text(e.out, cv1.status) == "***", "a password variable");
	SEvtTimer t;
	check(Decode(r[7].body.data(), r[7].body.size(), t) && t.kind == TIMER_RESET && t.tf.rta_ticks == 999999 && text(e.out, t.tf.split_name) == "garbage", "the reset record holds the facts from before the reset");
	check(r[9].body.empty(), "DEATH is empty");
	SEvtVidMode v;
	check(Decode(r[13].body.data(), r[13].body.size(), v) && v.width == 1920 && v.renderer == 2, "VIDMODE");

	e.group(true);
	r = only(collect(e.out), BT_EVT);
	check(r.size() == 1 && r[0].type == EVT_STATE && r[0].first_in_block, "a key group starts its EVT block with STATE");
	check(Decode(r[0].body.data(), r[0].body.size(), s), "STATE decodes");
	check(s.flags == (STF_ACTIVE | STF_LEVEL_READY | STF_MENU | STF_PAUSED | STF_SEQUENCE), "flags from the events");
	check(s.features == (5 | 8) && s.time_factor == 1.f && s.tf.state == TFS_ARMED && s.tf.rta_ticks == 0 && s.tf.split_name == 0, "features, time factor and the timer of the mirror");

	// A full load: KERNEL start puts the mirror into loading before the Key of the new epoch.
	e.group();
	SFactKernel k = { KERNEL_START, { 0, 0 } };
	e.fact_bytes(EF_KERNEL, 30, with_strings(k, { "l02_garbage/single/alife/new", "10.1.2.3/psw=abc" }));
	SFactStrings1 title = { { 0 } };
	e.fact_bytes(EF_LOADTITLE, 31, with_strings(title, { "Loading" }));
	all = collect(e.out);
	SEvtKernel kv;
	check(only(all, BT_EVT, EVT_KERNEL).size() == 1 && Decode(only(all, BT_EVT, EVT_KERNEL)[0].body.data(), only(all, BT_EVT, EVT_KERNEL)[0].body.size(), kv) && text(e.out, kv.b) == "%address%/psw=***", "KERNEL: no address, as in the CMD record of the same start");
	e.enc.Epoch(1, e.out);
	e.group(true);
	r = only(collect(e.out), BT_EVT);
	check(r.size() == 1 && Decode(r[0].body.data(), r[0].body.size(), s) && (s.flags & STF_LOADING) && !(s.flags & STF_LEVEL_READY) && s.level == 0 && text(e.out, s.load_title) == "Loading", "STATE of the new epoch: loading");
	e.group();
	SFactStrings1 lvl = { { 0 } };
	e.out.TakeLost();
	e.fact_bytes(EF_LEVEL, 40, with_strings(lvl, { "l02_garbage" }));
	e.fact_bytes(EF_LEVEL, 41, with_strings(lvl, { "BAD..NAME" }));
	const uint32_t lost = e.out.TakeLost();
	r = only(collect(e.out), BT_EVT);
	SEvtLevel level;
	check(r.size() == 2 && r[1].type == EVT_LEVEL && Decode(r[1].body.data(), r[1].body.size(), level) && text(e.out, level.level) == "BAD._NAME" && !lost,
		"LEVEL; one that is no name gets another, and no record is lost");
	check((e.enc.StateFlags() & STF_LEVEL_READY) && !(e.enc.StateFlags() & STF_LOADING), "ready");
	SEvtNote unused;
	(void)unused;
}

// ---------------------------------------------------------------------------------------------
// Hostile facts: short payloads and lengths that leave them change nothing and do not crash
// ---------------------------------------------------------------------------------------------

// HIT names the puppet of the attacker: the fact has the address of the object, the world encoder's map knows it.
static void test_hit_attacker()
{
	struct SMap : ISrmPuppetMap
	{
		uint32_t KeyOf(uint32_t object) const { return object == 0x1234 ? 5 : object == 0x2222 ? 6 : 0; }
		uint32_t PuppetOf(uint32_t key) const { return key == 5 ? 77 : 0; }
		int cuts = 0;
		void Cut() { ++cuts; }
	} map;
	SEnv e;
	const uint32_t who[4] = { 0x1234, 0x2222, 0x3333, 0 };
	for (int with_map = 0; with_map < 2; ++with_map) {
		if (with_map) e.enc.Puppets(&map);
		for (int i = 0; i < 4; ++i) {
			SFactHit hit = { 0.25f, 0, who[i] };
			e.fact(EF_HIT, 10 + i, hit);
		}
		std::vector<SRec> r = only(collect(e.out), BT_EVT);
		eq(r.size(), 4, "four hits");
		for (size_t i = 0; i < r.size(); ++i) {
			SEvtHit h = SEvtHit();
			check(Decode(r[i].body.data(), r[i].body.size(), h), "HIT decodes");
			eq(h.attacker, with_map && i == 0 ? 77 : 0, "attacker " + std::to_string(i));
		}
		e.group();
	}
	// A TELEPORT cuts the actor's puppet too (E.6a WORLD X).
	SFactFloat3 to = { { 1.f, 2.f, 3.f } };
	eq(map.cuts, 0, "a hit is no cut");
	e.fact(EF_TELEPORT, 20, to);
	eq(map.cuts, 1, "a teleport is one");
}

static void test_short()
{
	SEnv e;
	std::mt19937 rng(11);
	std::vector<uint8_t> junk(4096);
	for (int i = 0; i < 20000; ++i) {
		for (auto& b : junk) b = (uint8_t)rng();
		const uint16_t type = (uint16_t)(EF_FRAME_BASE + rng() % 40);
		const uint32_t n = rng() % 600;
		e.enc.Fact(type, i, junk.data(), n, e.out);
		if (i % 500 == 0) { collect(e.out); e.group(i % 1000 == 0); }
	}
	collect(e.out);
	check(true, "random facts did not crash");
	SFactDevice d = { 0, 0, 1000000, 0 };
	e.enc.Fact(EF_DEVICE, 1, &d, sizeof(d), e.out);
	std::vector<SRec> r = collect(e.out);
	check(only(r, BT_INPUT).empty(), "a count beyond the payload is refused");
}

// ---------------------------------------------------------------------------------------------
// Helpers of the hooks
// ---------------------------------------------------------------------------------------------

static void test_helpers()
{
	// Rate gate: random frame times, never more than one per period on the average, and close to the rate.
	std::mt19937 rng(3);
	const uint64_t freq = 10000000, period = freq / 144;
	for (int fps : { 60, 143, 144, 200, 1000, 3000 }) {
		CRateGate g;
		uint64_t now = 12345, passes = 0;
		const uint64_t step = freq / fps;
		for (uint64_t i = 0; now < 12345 + 10 * freq; ++i) {
			now += step / 2 + rng() % step;
			if (g.Pass(now, period)) ++passes;
		}
		const uint64_t limit = fps < 144 ? fps * 10 + 20 : 1440 + 2;
		check(passes <= limit, "gate at " + std::to_string(fps) + " fps: " + std::to_string(passes));
		if (fps >= 200) check(passes >= 1440 * 9 / 10, "gate keeps the rate at " + std::to_string(fps) + " fps: " + std::to_string(passes));
	}
	CRateGate g;
	check(g.Pass(5, 0) && g.Pass(5, 0), "period 0 lets everything through");

	CStatusTable t;
	check(t.Init(64), "Init");
	check(t.Changed(1, StatusHash("1", 1)) && !t.Changed(1, StatusHash("1", 1)) && t.Changed(1, StatusHash("2", 1)), "new, same, changed");
	int full = 0;
	for (uint64_t k = 2; k < 200; ++k) t.Changed(k * 4096, 5);
	for (uint64_t k = 2; k < 200; ++k) if (t.Changed(k * 4096, 5)) ++full;
	check(full > 100 && full < 160, "a full table answers changed: " + std::to_string(full));
	t.Clear();
	check(t.Changed(1, 0), "cleared");
	eq(StatusHash("", 0), 2166136261u, "FNV basis");

	char buf[600];
	size_t used = 0;
	check(HeadLine(buf, sizeof(buf), used, "params", "-a -b\r\n-c") && std::string(buf, used) == "params=-a -b  -c\n", "line ends become blanks");
	const std::string longv(400, 'x');
	used = 0;
	check(HeadLine(buf, sizeof(buf), used, "k", longv.c_str()) && used == 1 + 1 + 255 + 1, "cut at 255");
	check(!HeadLine(buf, 10, used, "k", "v"), "no room");
	CHeadWriter w;
	uint8_t head[1024];
	w.Begin(head, sizeof(head));
	used = 0;
	HeadLine(buf, sizeof(buf), used, "params", (std::string(300, 'y') + "\nz").c_str());
	w.Text(HT_START, buf, used);
	check(w.Ok(), "CHeadWriter takes what HeadLine made");
}

// ---------------------------------------------------------------------------------------------
// A group that is almost full (review m0-w3-r2, 2): the writer refuses a record above 32 MiB of memory, so a small
// record can still go in after a larger one was refused.
// ---------------------------------------------------------------------------------------------

// Fills the group with records of an EVT block that no test reads until exactly `remain` bytes of memory are left.
static bool fill_to(SEnv& e, size_t remain)
{
	const size_t hard = 32u << 20;
	static uint8_t junk[64 << 10];
	size_t before = e.out.Bytes();
	if (!e.out.Put(BT_EVT, e.base, 0xEE, junk, 0))
		return false;
	const size_t hdr = e.out.Bytes() - before;
	const size_t most = hdr + sizeof(junk);
	for (;;) {
		const size_t used = e.out.Bytes();
		if (used > hard || hard - used < remain || (hard - used - remain) % 8)
			return false;
		const size_t d = hard - used - remain;
		if (!d)
			return true;
		size_t c = d >= 2 * most ? most : d <= most ? d : (d / 2) & ~(size_t)7;
		if (c < hdr)
			return false;
		if (!e.out.Put(BT_EVT, e.base, 0xEE, junk, c - hdr))
			return false;
	}
}

static void test_full_group()
{
	// What each record costs, measured where everything fits.
	size_t cost_anchor, cost_step, cost_same, cost_big;
	SFactU32 stage = { 3 };
	{
		SEnv d;
		d.fact(EF_FRAME_BASE, 0, frame(1000, 0, 10));
		d.fact(EF_FRAME, 10, frame(71000, FRF_LEVEL_READY, 11));
		d.group();
		size_t b = d.out.Bytes();
		d.fact(EF_LOADSTEP, 20, stage);
		const size_t both = d.out.Bytes() - b;
		b = d.out.Bytes();
		d.fact(EF_LOADSTEP, 21, stage);
		cost_step = d.out.Bytes() - b;
		cost_anchor = both - cost_step;
	}
	float q[4] = { 0.1f, 0.7f, 0.1f, 0.7f };
	const SFactCam c1 = cam(q, 10.f, 67.5f, 0.2f, 300.f);
	float q2[4] = { 0.7f, -0.1f, 0.7f, 0.1f };
	const SFactCam big = cam(q2, -3000.f, 90.f, 0.05f, 2000.f);
	SFactFloat3 tp = { { 1.f, 2.f, 3.f } };
	{
		SEnv d;
		d.group();
		d.fact(EF_CAM, 10, c1);
		size_t b = d.out.Bytes();
		d.fact(EF_CAM, 20, c1);
		cost_same = d.out.Bytes() - b;
		b = d.out.Bytes();
		d.fact(EF_CAM, 30, big);
		cost_big = d.out.Bytes() - b;
	}

	// (a) An ANCHOR that is refused: its LOADSTEP must not open the FRAME block without it.
	check(cost_anchor > cost_step, "an ANCHOR costs more than a LOADSTEP: " + std::to_string(cost_anchor) + " " + std::to_string(cost_step));
	{
		SEnv e;
		e.fact(EF_FRAME_BASE, 0, frame(1000, 0, 10));
		e.fact(EF_FRAME, 10, frame(71000, FRF_LEVEL_READY, 11));
		e.group();
		check(fill_to(e, cost_step), "filled for the LOADSTEP");
		e.out.TakeLost();
		e.fact(EF_LOADSTEP, 20, stage);
		eq(e.out.TakeLost(), 2, "ANCHOR and LOADSTEP both lost");
		std::vector<SRec> fr = only(collect(e.out), BT_FRAME);
		check(fr.empty() || fr[0].type == FRAME_ANCHOR, "the FRAME block opens with its ANCHOR");
	}

	// (b) A C that carried the cut and was refused: the next C carries it.
	check(cost_big > cost_same + 8, "the C after a teleport costs more: " + std::to_string(cost_big) + " " + std::to_string(cost_same));
	{
		SEnv e;
		e.group();
		e.fact(EF_CAM, 10, c1);
		e.fact(EF_TELEPORT, 15, tp);
		check(fill_to(e, cost_same + 8), "filled for the small C");
		e.out.TakeLost();
		e.fact(EF_CAM, 20, big);
		e.fact(EF_CAM, 30, c1);
		eq(e.out.TakeLost(), 1, "the big C is refused");
		std::vector<SRec> r = only(collect(e.out), BT_CAM, CAM_C);
		SCamRec base = SCamRec(), v = SCamRec();
		check(r.size() == 2 && Decode(r[0].body.data(), r[0].body.size(), base, v), "two C");
		base = v;
		check(r.size() == 2 && Decode(r[1].body.data(), r[1].body.size(), base, v) && (v.flags & CAF_CUT),
			"the C after a refused cut is a cut");
	}
}

int main(int argc, char** argv)
{
	(void)argc;
	(void)argv;
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
	printf("x87 at 24 bits\n");
#endif
	test_helpers();
	test_frame();
	test_actor();
	test_cam();
	test_cam_turn();
	test_cam_without_depth();
	test_input();
	test_evt();
	test_hit_attacker();
	test_pause_state();
	test_short();
	test_full_group();
	if (g_fail) {
		printf("%d of %d checks failed\n", g_fail, g_checks);
		return 1;
	}
	printf("all ok, %d checks\n", g_checks);
	return 0;
}
