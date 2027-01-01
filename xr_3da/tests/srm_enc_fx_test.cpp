// Standalone unit test of srm_demo/rec/SrmEncFx and of the capture table CFxCapture (srm_demo/SRMDemoFxFacts.h; not part
// of any vcxproj): the facts of the effect capture give the FX and ENV BOLT records of E.6a through CFxEncoder: ids
// that rise per take, CREATE, PLAY, STOP, PARENT, DESTROY, LIVE in key groups equal to the stream, LIVE of the capture
// for new and known effects, wallmarks, bullets and lightning with their limits; and the rules of the hook in the
// capture table: one parent per world tick (the last one wins), no stop of an effect that does not play, no static
// effect of the level, publication in the next frame, resync of every effect when a take starts, the copy of the
// bullet list. From Git Bash at the root of the repository, plain and with the arithmetic of the game:
//
//   D=../srm_demo; F="$D/rec/SrmEncFx.cpp $D/rec/SrmEncEvidence.cpp $D/rec/SrmRing.cpp $D/rec/SrmWriter.cpp"
//   F="$F $D/rec/SrmSanitise.cpp $D/rec/SrmTakeFiles.cpp $D/rec/SrmTakeMachine.cpp $D/format/SrmContainer.cpp"
//   F="$F $D/format/SrmCodec.cpp $D/format/SrmRecords.cpp $D/format/SrmRecordsWorld.cpp $D/format/SrmIndex.cpp"
//   F="$F $D/format/SrmDeflate.cpp $D/crypto/SrmSha256.cpp $D/crypto/SrmCryptoCng.cpp $D/crypto/SrmSeal.cpp ../../libraries/Release/srm_zlib.lib"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_enc_fx_test /O2 /MD $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
#include "srm_demo/rec/SrmEncFx.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <limits>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace srmd;

static int g_fail = 0, g_checks = 0;

static void check(bool ok, const std::string& what)
{
	++g_checks;
	if (ok) return;
	if (++g_fail < 80) printf("FAIL: %s\n", what.c_str());
}

static void eq(int64_t got, int64_t want, const std::string& what)
{
	check(got == want, what + ": " + std::to_string(got) + ", expected " + std::to_string(want));
}

static float Nan() { return std::numeric_limits<float>::quiet_NaN(); }

// ---------------------------------------------------------------------------------------------
// Records of a group
// ---------------------------------------------------------------------------------------------

struct SRec
{
	uint8_t block;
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
		while (r.Next(t, type, body, n)) {
			SRec x;
			x.block = b.type;
			x.t = t;
			x.type = type;
			x.body.assign(body, body + n);
			recs.push_back(x);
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

template <class T> static T dec(const SRec& r)
{
	T v = T();
	check(Decode(r.body.data(), r.body.size(), v), "a record that decodes, type " + std::to_string(r.type));
	return v;
}

static uint64_t notes(const std::vector<SRec>& r, uint8_t kind)
{
	uint64_t n = 0;
	for (const SRec& x : only(r, BT_EVT, EVT_NOTE)) {
		SEvtNote v = dec<SEvtNote>(x);
		if (v.kind == kind) n += v.count;
	}
	return n;
}

// ---------------------------------------------------------------------------------------------
// A reader of FX records: what the player will hold
// ---------------------------------------------------------------------------------------------

struct SFx
{
	uint32_t effect = 0;
	uint8_t flags = 0;
	bool have_parent = false;
	float m[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
	float v[3] = { 0, 0, 0 };
	int64_t play_t = 0;
};

struct SReader
{
	std::map<uint32_t, SFx> fx;
	std::map<uint32_t, SFxBullet> bullets;
	std::vector<SFxWallmark> marks;
	std::vector<SEnvBolt> bolts;
	uint32_t last_fx = 0, last_bullet = 0;
	int errors = 0;

	void fail(const std::string& what) { ++errors; check(false, "reader: " + what); }
	void apply(const SRec& r)
	{
		if (r.block == BT_ENV && r.type == ENV_BOLT) { bolts.push_back(dec<SEnvBolt>(r)); return; }
		if (r.block != BT_FX) return;
		switch (r.type) {
		case FX_CREATE: {
			SFxCreate v = dec<SFxCreate>(r);
			if (v.fx <= last_fx) fail("CREATE id does not rise");
			last_fx = v.fx;
			SFx f;
			f.effect = v.effect;
			f.flags = v.flags;
			fx[v.fx] = f;
			break;
		}
		case FX_PLAY: {
			SFxPlay v = dec<SFxPlay>(r);
			if (!fx.count(v.fx)) { fail("PLAY of an unknown effect"); break; }
			fx[v.fx].flags = (uint8_t)((fx[v.fx].flags | EFF_PLAYING) & ~EFF_STOPPING);
			fx[v.fx].play_t = (int64_t)r.t;
			break;
		}
		case FX_STOP: {
			SFxStop v = dec<SFxStop>(r);
			if (!fx.count(v.fx)) { fail("STOP of an unknown effect"); break; }
			SFx& f = fx[v.fx];
			if (!(f.flags & EFF_PLAYING) || ((f.flags & EFF_STOPPING) && v.deferred)) fail("STOP of an effect that does not play");
			f.flags = (uint8_t)(v.deferred ? f.flags | EFF_STOPPING : f.flags & ~(EFF_PLAYING | EFF_STOPPING));
			break;
		}
		case FX_PARENT: {
			SFxParent v = dec<SFxParent>(r);
			if (!fx.count(v.fx)) { fail("PARENT of an unknown effect"); break; }
			memcpy(fx[v.fx].m, v.matrix, 48);
			memcpy(fx[v.fx].v, v.velocity, 12);
			fx[v.fx].have_parent = true;
			fx[v.fx].flags = (uint8_t)((fx[v.fx].flags & ~EFF_PARENT_XFORM) | (v.flags & EPF_XFORM ? EFF_PARENT_XFORM : 0));
			break;
		}
		case FX_DESTROY: {
			SFxDestroy v = dec<SFxDestroy>(r);
			if (!fx.erase(v.fx)) fail("DESTROY of an unknown effect");
			break;
		}
		case FX_LIVE: {
			SFxLive v = dec<SFxLive>(r);
			if (!fx.count(v.fx)) {
				if (v.fx <= last_fx) fail("LIVE of a new effect with an old id");
				last_fx = v.fx;
			}
			SFx f;
			f.effect = v.effect;
			f.flags = v.flags;
			f.have_parent = true;
			memcpy(f.m, v.matrix, 48);
			memcpy(f.v, v.velocity, 12);
			f.play_t = (int64_t)r.t - (int64_t)v.since_play_us;
			fx[v.fx] = f;
			break;
		}
		case FX_WALLMARK: marks.push_back(dec<SFxWallmark>(r)); break;
		case FX_BULLET: {
			SFxBullet v = dec<SFxBullet>(r);
			if (v.bullet <= last_bullet) fail("BULLET id does not rise");
			last_bullet = v.bullet;
			bullets[v.bullet] = v;
			break;
		}
		case FX_BULLETEND: {
			SFxBulletEnd v = dec<SFxBulletEnd>(r);
			if (!bullets.erase(v.bullet)) fail("BULLETEND of an unknown bullet");
			break;
		}
		default: fail("unknown FX record"); break;
		}
	}
	void apply_all(const std::vector<SRec>& rs) { for (const SRec& r : rs) apply(r); }
	void epoch() { fx.clear(); bullets.clear(); }
};

// ---------------------------------------------------------------------------------------------
// The environment
// ---------------------------------------------------------------------------------------------

static const uint64_t kFreq = 10000000;			// QPC frequency: t_us = qpc / 10

struct SEnv
{
	CGroupOut out;
	CFxEncoder enc;
	uint64_t base = 0;
	uint32_t epoch = 0;
	SReader rd;

	SEnv() { take(); }
	void take()
	{
		SPrivacyNames names = SPrivacyNames();
		check(out.TakeStart(names, 0, kFreq), "TakeStart");
		base = 0;
		enc.TakeStart(out);
		out.Open(epoch);
		out.Now(kSpan);
		enc.Key(0, out);
		rd = SReader();
	}
	void group(bool key = false)
	{
		base += kSpan;
		out.Open(epoch);
		out.Now(base + kSpan);
		if (key) enc.Key(base, out);
	}
	void new_epoch()
	{
		++epoch;
		enc.Epoch(epoch, out);
		group(true);
		rd.epoch();
	}
	void fact(uint16_t type, const void* p, uint32_t n, uint64_t at = 1000) { enc.Fact(type, base + at, p, n, out); }
	void fact2(uint16_t type, const void* a, uint32_t na, const std::string& s, uint64_t at = 1000)
	{
		std::vector<uint8_t> b((const uint8_t*)a, (const uint8_t*)a + na);
		b.insert(b.end(), s.begin(), s.end());
		while (b.size() % 8) b.push_back(0);
		enc.Fact(type, base + at, b.data(), (uint32_t)b.size(), out);
	}
	// The records of the open group, read by the reader; the next group follows (no record may be older than the
	// start of its group: CGroupOut raises it, and the tests compare times).
	std::vector<SRec> collect()
	{
		std::vector<SRec> r = ::collect(out);
		rd.apply_all(r);
		group();
		return r;
	}
	// Facts in the order of the ring, each at its own time.
	void create(uint32_t key, const std::string& name, uint8_t flags = 0, uint64_t at = 1000)
	{
		SFxfCreate f = { key, flags, 0, (uint16_t)name.size() };
		fact2(FXF_CREATE, &f, sizeof(f), name, at);
	}
	void op(uint16_t type, uint32_t key, uint32_t arg = 0, uint64_t at = 1000) { SFxfKey f = { key, arg }; fact(type, &f, sizeof(f), at); }
	void parent(uint32_t key, float x, float y, float z, uint64_t at = 1000, float vx = 0, bool xform = false)
	{
		SFxfParent f;
		const float m[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, x, y, z };
		f.key = key;
		f.xform = xform ? 1 : 0;
		memcpy(f.matrix, m, 48);
		f.velocity[0] = vx; f.velocity[1] = 0; f.velocity[2] = 0;
		fact(FXF_PARENT, &f, sizeof(f), at);
	}
	static const uint64_t kSpan = 1000000000ull;
};

static std::string dict_text(CGroupOut& out, uint32_t id)
{
	const char* s;
	uint32_t n;
	return out.Text(id, s, n) ? std::string(s, n) : std::string("<none>");
}

// The live effects of the key group just written equal what the reader holds from the stream.
static void check_key_equals_stream(SEnv& e, const std::string& what)
{
	std::map<uint32_t, SFx> stream = e.rd.fx;
	e.group(true);
	std::vector<SRec> r = e.collect();
	std::vector<SRec> live = only(r, BT_FX, FX_LIVE);
	eq((int64_t)live.size(), (int64_t)stream.size(), what + ": one LIVE per live effect");
	uint32_t last = 0;
	for (const SRec& x : live) {
		SFxLive v = dec<SFxLive>(x);
		check(v.fx > last, what + ": LIVE in rising id order");
		last = v.fx;
		auto it = stream.find(v.fx);
		if (it == stream.end()) { check(false, what + ": LIVE of an effect the stream does not hold"); continue; }
		const SFx& s = it->second;
		eq(v.effect, s.effect, what + ": LIVE effect");
		eq(v.flags, s.flags, what + ": LIVE flags");
		if (s.have_parent) check(!memcmp(v.matrix, s.m, 48) && !memcmp(v.velocity, s.v, 12), what + ": LIVE parent");
		if (s.flags & EFF_PLAYING) eq((int64_t)x.t - (int64_t)v.since_play_us, s.play_t, what + ": LIVE play time");
		else eq((int64_t)v.since_play_us, 0, what + ": LIVE of an effect that does not play");
	}
}

// ---------------------------------------------------------------------------------------------
// Encoder tests
// ---------------------------------------------------------------------------------------------

static void test_effect_life()
{
	SEnv e;
	e.create(11, "anomaly2\\electra_idle", FXFF_AUTO_REMOVE, 100);
	e.parent(11, 1, 2, 3, 200, 0.5f);
	e.op(FXF_PLAY, 11, 0, 300);
	e.op(FXF_STOP, 11, 1, 400);
	e.op(FXF_STOP, 11, 1, 450);			// stopping already: nothing
	e.create(12, "explosions\\explosion_01", 0, 500);
	e.op(FXF_PLAY, 99, 0, 600);			// no id: nothing
	e.op(FXF_DESTROY, 11, 0, 700);
	e.op(FXF_PLAY, 11, 0, 800);			// gone: nothing
	std::vector<SRec> r = e.collect();
	std::vector<SRec> fx = only(r, BT_FX);
	eq((int64_t)fx.size(), 6, "records: CREATE PARENT PLAY STOP CREATE DESTROY");
	if (fx.size() != 6) return;
	SFxCreate c = dec<SFxCreate>(fx[0]);
	eq(fx[0].type, FX_CREATE, "first CREATE");
	eq(c.fx, 1, "first id is 1");
	check(dict_text(e.out, c.effect) == "anomaly2\\electra_idle", "effect name in the dictionary: " + dict_text(e.out, c.effect));
	eq(c.flags, EFF_AUTO_REMOVE, "auto-remove flag");
	eq((int64_t)fx[0].t, 100, "CREATE time");
	SFxParent p = dec<SFxParent>(fx[1]);
	check(p.matrix[9] == 1 && p.matrix[10] == 2 && p.matrix[11] == 3 && p.velocity[0] == 0.5f, "PARENT matrix and velocity");
	eq(fx[2].type, FX_PLAY, "PLAY");
	SFxStop s = dec<SFxStop>(fx[3]);
	check(fx[3].type == FX_STOP && s.deferred, "deferred STOP");
	SFxCreate c2 = dec<SFxCreate>(fx[4]);
	eq(c2.fx, 2, "second id is 2");
	eq(c2.flags, 0, "no auto-remove");
	SFxDestroy d = dec<SFxDestroy>(fx[5]);
	eq(d.fx, 1, "DESTROY of the first");
	eq(e.enc.Effects(), 1, "one live effect left");
	eq(e.rd.errors, 0, "reader errors");

	// The same parent again: nothing. A parent that is not finite: the last stands, NOTE 1.
	e.parent(12, 5, 5, 5);
	e.parent(12, 5, 5, 5);
	e.parent(12, Nan(), 5, 5);
	e.parent(12, 200000.f, 5, 5);		// outside 100 km
	e.enc.Idle(e.base + 5000, e.out);
	r = e.collect();
	eq((int64_t)only(r, BT_FX, FX_PARENT).size(), 1, "one PARENT for three equal or bad ones");
	eq((int64_t)notes(r, NOTE_NOT_FINITE), 2, "NOTE 1 for the bad parents");
	// An immediate stop of an effect that plays, then a stop that is dropped.
	e.op(FXF_PLAY, 12);
	e.op(FXF_STOP, 12, 0);
	e.op(FXF_STOP, 12, 0);
	r = e.collect();
	eq((int64_t)only(r, BT_FX, FX_STOP).size(), 1, "one STOP");
	check(!dec<SFxStop>(only(r, BT_FX, FX_STOP)[0]).deferred, "immediate STOP");
	eq(e.rd.errors, 0, "reader errors");
}

static void test_key_group()
{
	SEnv e;
	e.create(1, "a\\one", FXFF_AUTO_REMOVE, 10);
	e.create(2, "a\\two", 0, 20);
	e.create(3, "a\\three", 0, 30);
	e.parent(1, 1, 1, 1, 40);
	e.op(FXF_PLAY, 1, 0, 50);
	e.op(FXF_PLAY, 2, 0, 60);
	e.op(FXF_STOP, 2, 1, 70);			// stopping
	e.parent(3, 3, 3, 3, 80, 2.f);		// never played
	e.op(FXF_DESTROY, 2, 0, 90);
	e.create(4, "a\\four", 0, 95);
	e.op(FXF_PLAY, 4, 0, 99);
	e.op(FXF_STOP, 4, 1, 100);
	e.collect();
	check_key_equals_stream(e, "key group 1");
	// A reader that starts at the key group holds the same.
	SReader keep = e.rd;
	e.group(true);
	std::vector<SRec> r = ::collect(e.out);
	e.out.Open(e.epoch);
	SReader fresh;
	fresh.apply_all(r);
	eq((int64_t)fresh.fx.size(), 3, "a reader from the key group: three effects");
	for (auto& kv : fresh.fx) {
		check(keep.fx.count(kv.first) == 1, "same ids");
		if (!keep.fx.count(kv.first)) continue;
		eq(kv.second.flags, keep.fx[kv.first].flags, "same flags");
		if (keep.fx[kv.first].flags & EFF_PLAYING) eq(kv.second.play_t, keep.fx[kv.first].play_t, "same play time");
	}
	// Bullets and wallmarks are in no key group.
	SFxfBullet b = { 77, { 1, 2, 3 }, { 0, 0, 1 }, 400, 1, 2, 0 };
	e.fact(FXF_BULLET, &b, sizeof(b));
	e.collect();
	e.group(true);
	r = e.collect();
	eq((int64_t)only(r, BT_FX, FX_BULLET).size(), 0, "no BULLET in a key group");
	eq((int64_t)only(r, BT_FX, FX_LIVE).size(), 3, "three LIVE");
}

static void test_epochs_and_takes()
{
	SEnv e;
	e.create(1, "a\\one");
	e.create(2, "a\\two");
	e.collect();
	e.new_epoch();
	std::vector<SRec> r = e.collect();
	eq((int64_t)only(r, BT_FX).size(), 0, "nothing after an epoch: the tables are empty");
	eq(e.enc.Effects(), 0, "no live effect after an epoch");
	e.op(FXF_PLAY, 1);					// old key: no id in this epoch
	e.create(3, "a\\three");
	r = e.collect();
	std::vector<SRec> fx = only(r, BT_FX);
	eq((int64_t)fx.size(), 1, "only the new CREATE");
	if (fx.size() == 1) eq(dec<SFxCreate>(fx[0]).fx, 3, "ids go on rising over epochs");
	e.take();
	e.create(4, "a\\four");
	r = e.collect();
	fx = only(r, BT_FX);
	if (fx.size() == 1) eq(dec<SFxCreate>(fx[0]).fx, 1, "a new take starts at id 1");
	else check(false, "one CREATE in the new take");
	// A key that came twice: the second CREATE is not the capture's.
	e.create(4, "a\\other");
	r = e.collect();
	eq((int64_t)only(r, BT_FX).size(), 0, "a second CREATE of a key is ignored");
}

static void test_live_fact()
{
	SEnv e;
	SFxfLive f;
	memset(&f, 0, sizeof(f));
	f.key = 40;
	f.flags = FXFF_PLAYING | FXFF_AUTO_REMOVE;
	f.have_parent = 1;
	const float m[12] = { 0, 0, 1, 0, 1, 0, -1, 0, 0, 7, 8, 9 };
	memcpy(f.matrix, m, 48);
	f.velocity[2] = 3;
	f.since_play_us = 2500000;
	std::string name = "weapons\\generic_shoot";
	f.name_len = (uint16_t)name.size();
	e.fact2(FXF_LIVE, &f, sizeof(f), name, 5000000);
	std::vector<SRec> r = e.collect();
	std::vector<SRec> fx = only(r, BT_FX);
	eq((int64_t)fx.size(), 1, "LIVE of a new effect gives one record");
	if (fx.size() == 1) {
		eq(fx[0].type, FX_LIVE, "it is LIVE");
		SFxLive v = dec<SFxLive>(fx[0]);
		eq(v.fx, 1, "a new id");
		eq((int64_t)v.since_play_us, 2500000, "the time since its PLAY");
		check(!memcmp(v.matrix, m, 48) && v.velocity[2] == 3, "matrix and velocity");
		eq(v.flags, EFF_PLAYING | EFF_AUTO_REMOVE, "flags");
		check(dict_text(e.out, v.effect) == name, "effect name");
	}
	// The same LIVE again: nothing changed, nothing written.
	e.fact2(FXF_LIVE, &f, sizeof(f), name, 6000000);
	r = e.collect();
	eq((int64_t)only(r, BT_FX).size(), 0, "LIVE of a known, unchanged effect: nothing");
	// Moved and stopping: PARENT and a deferred STOP.
	f.matrix[9] = 70;
	f.flags = FXFF_PLAYING | FXFF_STOPPING | FXFF_AUTO_REMOVE;
	e.fact2(FXF_LIVE, &f, sizeof(f), name, 7000000);
	r = e.collect();
	fx = only(r, BT_FX);
	eq((int64_t)fx.size(), 2, "PARENT and STOP");
	if (fx.size() == 2) {
		eq(fx[0].type, FX_PARENT, "PARENT first");
		check(fx[1].type == FX_STOP && dec<SFxStop>(fx[1]).deferred, "a deferred STOP");
	}
	// Stopped for good, then playing again.
	f.flags = FXFF_AUTO_REMOVE;
	e.fact2(FXF_LIVE, &f, sizeof(f), name, 8000000);
	f.flags = FXFF_PLAYING | FXFF_AUTO_REMOVE;
	f.since_play_us = 1000;
	e.fact2(FXF_LIVE, &f, sizeof(f), name, 9000000);
	r = e.collect();
	fx = only(r, BT_FX);
	eq((int64_t)fx.size(), 2, "STOP and PLAY");
	eq(e.rd.errors, 0, "reader errors");
	check_key_equals_stream(e, "after LIVE facts");
	// Not playing: no time. A bad parent: NOTE 1 and the identity.
	SFxfLive g = f;
	g.key = 41;
	g.flags = 0;
	g.since_play_us = 123;
	g.matrix[0] = Nan();
	e.fact2(FXF_LIVE, &g, sizeof(g), name);
	e.enc.Idle(e.base + 9999, e.out);
	r = e.collect();
	fx = only(r, BT_FX, FX_LIVE);
	if (fx.size() == 1) {
		SFxLive v = dec<SFxLive>(fx[0]);
		eq((int64_t)v.since_play_us, 0, "no time for an effect that does not play");
		check(v.matrix[0] == 1 && v.matrix[9] == 0, "the identity for a bad parent");
	} else check(false, "LIVE of the second effect");
	eq((int64_t)notes(r, NOTE_NOT_FINITE), 1, "NOTE 1 for the bad parent");
}

static void test_wallmarks()
{
	SEnv e;
	SFxfWallmark w;
	memset(&w, 0, sizeof(w));
	w.point[0] = 10; w.point[1] = -2; w.point[2] = 33.5f;
	w.size = 0.08f;
	w.triangle = 123456;
	std::string tex = "wm\\wm_bullet_metal";
	w.name_len = (uint16_t)tex.size();
	e.fact2(FXF_WALLMARK, &w, sizeof(w), tex);
	w.size = 20;
	e.fact2(FXF_WALLMARK, &w, sizeof(w), tex);
	w.size = Nan();
	e.fact2(FXF_WALLMARK, &w, sizeof(w), tex);
	w.size = 0.1f;
	w.point[1] = Nan();
	e.fact2(FXF_WALLMARK, &w, sizeof(w), tex);
	w.point[1] = 0;
	w.name_len = 0;
	e.fact2(FXF_WALLMARK, &w, sizeof(w), "");
	e.enc.Idle(e.base + 2000, e.out);
	std::vector<SRec> r = e.collect();
	std::vector<SRec> m = only(r, BT_FX, FX_WALLMARK);
	eq((int64_t)m.size(), 3, "three wallmarks: no point and no texture are left out");
	if (m.size() == 3) {
		SFxWallmark a = dec<SFxWallmark>(m[0]);
		check(dict_text(e.out, a.texture) == tex, "texture name");
		check(a.point[2] == 33.5f && a.size == 0.08f && a.triangle == 123456, "point, size, triangle");
		eq((int64_t)(dec<SFxWallmark>(m[1]).size * 100), 1600, "a size above 16 m is 16 m");
		eq((int64_t)(dec<SFxWallmark>(m[2]).size * 100), 0, "a size that is not finite is 0");
	}
	eq((int64_t)notes(r, NOTE_NOT_FINITE), 3, "NOTE 1 for size, size and point");
	e.group(true);
	r = e.collect();
	eq((int64_t)only(r, BT_FX).size(), 0, "wallmarks are in no key group");
}

static void test_bullets()
{
	SEnv e;
	SFxfBullet b = { 5, { 1, 2, 3 }, { 0, 0, 1 }, 715.f, 1, 3, 0 };
	e.fact(FXF_BULLET, &b, sizeof(b), 10);
	b.key = 6; b.flags = 0; b.colour = 0;
	e.fact(FXF_BULLET, &b, sizeof(b), 20);
	SFxfBulletEnd end = { 5, { 1, 2, 50 } };
	e.fact(FXF_BULLETEND, &end, sizeof(end), 30);
	e.fact(FXF_BULLETEND, &end, sizeof(end), 31);		// gone: nothing
	end.key = 6;
	end.position[0] = Nan();
	e.fact(FXF_BULLETEND, &end, sizeof(end), 40);		// at its start, NOTE 1
	b.key = 7;
	b.direction[1] = Nan();
	e.fact(FXF_BULLET, &b, sizeof(b), 50);				// left out, NOTE 1
	end.key = 7;
	end.position[0] = 0;
	e.fact(FXF_BULLETEND, &end, sizeof(end), 60);		// no id
	e.enc.Idle(e.base + 100, e.out);
	std::vector<SRec> r = e.collect();
	std::vector<SRec> fx = only(r, BT_FX);
	eq((int64_t)fx.size(), 4, "BULLET BULLET BULLETEND BULLETEND");
	if (fx.size() == 4) {
		SFxBullet a = dec<SFxBullet>(fx[0]);
		eq(a.bullet, 1, "first bullet id 1");
		check(a.position[2] == 3 && a.direction[2] == 1 && a.speed == 715.f && a.flags == 1 && a.colour == 3, "bullet fields");
		eq(dec<SFxBullet>(fx[1]).bullet, 2, "second bullet id 2");
		SFxBulletEnd z = dec<SFxBulletEnd>(fx[2]);
		check(z.bullet == 1 && z.position[2] == 50, "end of the first");
		SFxBulletEnd y = dec<SFxBulletEnd>(fx[3]);
		check(y.bullet == 2 && y.position[0] == 1 && y.position[2] == 3, "a bad end is the start");
	}
	eq((int64_t)notes(r, NOTE_NOT_FINITE), 2, "NOTE 1 for the bad end and the bad bullet");
	eq(e.rd.errors, 0, "reader errors");
	eq(e.enc.Bullets(), 0, "no bullet in flight");
	// 1024 in flight, the next one is over the limit.
	for (uint32_t i = 0; i < 1025; ++i) {
		SFxfBullet c = { 1000 + i, { 1, 2, 3 }, { 0, 0, 1 }, 400.f, 0, 0, 0 };
		e.fact(FXF_BULLET, &c, sizeof(c), 200 + i);
	}
	e.enc.Idle(e.base + 5000, e.out);
	r = e.collect();
	eq((int64_t)only(r, BT_FX, FX_BULLET).size(), 1024, "1024 bullets in flight");
	eq((int64_t)notes(r, NOTE_PUPPET_LIMIT), 1, "NOTE 3 for the 1025th");
	e.new_epoch();
	eq(e.enc.Bullets(), 0, "an epoch ends the bullets");
}

static void test_bolt()
{
	SEnv e;
	SFxfBolt b;
	b.model = 2;
	const float m[12] = { 500, 0, 0, 0, 500, 0, 0, 0, 500, 100, 200, 300 };
	memcpy(b.matrix, m, 48);
	b.life = 0.35f;
	e.fact(FXF_BOLT, &b, sizeof(b));
	b.model = 300;
	e.fact(FXF_BOLT, &b, sizeof(b));
	b.model = 1;
	b.life = -1;
	e.fact(FXF_BOLT, &b, sizeof(b));
	b.life = 1;
	b.matrix[4] = Nan();
	e.fact(FXF_BOLT, &b, sizeof(b));
	e.enc.Idle(e.base + 2000, e.out);
	std::vector<SRec> r = e.collect();
	std::vector<SRec> env = only(r, BT_ENV, ENV_BOLT);
	eq((int64_t)env.size(), 1, "one BOLT");
	if (env.size() == 1) {
		SEnvBolt v = dec<SEnvBolt>(env[0]);
		check(v.model == 2 && !memcmp(v.matrix, m, 48) && v.life == 0.35f, "BOLT fields");
	}
	eq((int64_t)notes(r, NOTE_NOT_FINITE), 3, "NOTE 1 for model, life and matrix");
	eq((int64_t)only(r, BT_FX).size(), 0, "a bolt is no FX record");
}

static void test_limits()
{
	SEnv e;
	for (uint32_t i = 1; i <= 1025; ++i)
		e.create(i, "a\\e" + std::to_string(i));
	e.op(FXF_PLAY, 1025);			// over the limit: no id
	SFxfKey over = { 0, 4 };
	e.fact(FXF_OVER, &over, sizeof(over));
	e.enc.Idle(e.base + 9000, e.out);
	std::vector<SRec> r = e.collect();
	eq((int64_t)only(r, BT_FX, FX_CREATE).size(), 1024, "1024 live effects");
	eq((int64_t)only(r, BT_FX, FX_PLAY).size(), 0, "no PLAY without an id");
	eq((int64_t)notes(r, NOTE_PUPPET_LIMIT), 5, "NOTE 3: one effect over the limit and four of the capture");
	// A name that the dictionary refuses: no id, and nothing of that key later.
	SEnv f;
	f.create(1, "c:\\users\\x\\secret");
	f.op(FXF_PLAY, 1);
	f.create(2, "");
	r = f.collect();
	eq((int64_t)only(r, BT_FX).size(), 0, "no records for a refused name");
	eq(f.enc.Effects(), 0, "no id for a refused name");
	// Short facts and long names are ignored.
	SFxfCreate c = { 9, 0, 0, 200 };
	f.fact2(FXF_CREATE, &c, sizeof(c), std::string(200, 'a'));
	c.name_len = 50;
	f.fact(FXF_CREATE, &c, sizeof(c));
	f.fact(FXF_PARENT, &c, 4);
	f.fact(RT_FX + 200, &c, sizeof(c));		// unknown fact: counted as lost
	r = f.collect();
	eq((int64_t)only(r, BT_FX).size(), 0, "no records for bad facts");
}

static void test_hostile()
{
	std::mt19937 rnd(20261215);
	SEnv e;
	for (int round = 0; round < 20000; ++round) {
		std::vector<uint8_t> b(rnd() % 300);
		for (uint8_t& x : b) x = (uint8_t)rnd();
		if (b.size() >= 4 && rnd() % 2) { uint32_t k = rnd() % 8 + 1; memcpy(b.data(), &k, 4); }
		const uint16_t type = (uint16_t)(RT_FX + 1 + rnd() % 12);
		e.enc.Fact(type, e.base + 100 + round, b.data(), (uint32_t)b.size(), e.out);
		if (round % 500 == 499) {
			if (rnd() % 3 == 0) e.enc.Key(e.base + 100 + round, e.out);
			e.enc.Idle(e.base + 100 + round, e.out);
			std::vector<SRec> r = ::collect(e.out);
			for (const SRec& x : r) {
				if (x.block == BT_FX) {
					bool ok = false;
					switch (x.type) {
					case FX_CREATE: { SFxCreate v; ok = Decode(x.body.data(), x.body.size(), v); break; }
					case FX_PLAY: { SFxPlay v; ok = Decode(x.body.data(), x.body.size(), v); break; }
					case FX_STOP: { SFxStop v; ok = Decode(x.body.data(), x.body.size(), v); break; }
					case FX_PARENT: { SFxParent v; ok = Decode(x.body.data(), x.body.size(), v); break; }
					case FX_DESTROY: { SFxDestroy v; ok = Decode(x.body.data(), x.body.size(), v); break; }
					case FX_WALLMARK: { SFxWallmark v; ok = Decode(x.body.data(), x.body.size(), v); break; }
					case FX_BULLET: { SFxBullet v; ok = Decode(x.body.data(), x.body.size(), v); break; }
					case FX_BULLETEND: { SFxBulletEnd v; ok = Decode(x.body.data(), x.body.size(), v); break; }
					case FX_LIVE: { SFxLive v; ok = Decode(x.body.data(), x.body.size(), v); break; }
					default: break;
					}
					check(ok, "hostile: every FX record decodes, type " + std::to_string(x.type));
				} else if (x.block == BT_ENV) {
					SEnvBolt v;
					check(Decode(x.body.data(), x.body.size(), v), "hostile: BOLT decodes");
				}
			}
			e.out.Open(e.epoch);
			if (rnd() % 4 == 0) e.new_epoch();
		}
	}
	check(e.enc.Effects() <= kMaxLiveEffects && e.enc.Bullets() <= kMaxLiveBullets, "hostile: limits hold");
}

// ---------------------------------------------------------------------------------------------
// The capture table
// ---------------------------------------------------------------------------------------------

struct SPushed { uint16_t type; uint64_t qpc; std::vector<uint8_t> bytes; };

struct SHost : IFxCaptureHost
{
	bool open = true;			// a take records
	std::vector<SPushed> pushed;
	std::set<const void*> statics;
	virtual bool Push(uint16_t type, uint64_t qpc, const void* a, uint32_t na, const void* b, uint32_t nb)
	{
		if (!open) return false;
		SPushed p;
		p.type = type;
		p.qpc = qpc;
		p.bytes.assign((const uint8_t*)a, (const uint8_t*)a + na);
		if (nb) p.bytes.insert(p.bytes.end(), (const uint8_t*)b, (const uint8_t*)b + nb);
		while (p.bytes.size() % 8) p.bytes.push_back(0);
		pushed.push_back(p);
		return true;
	}
	virtual bool IsStatic(const void* effect) { return statics.count(effect) != 0; }
	std::vector<SPushed> take() { std::vector<SPushed> r; r.swap(pushed); return r; }
};

// The game: frames of 10 ms, world ticks of 33 ms.
struct SGame
{
	CFxCapture* cap;
	SHost host;
	uint64_t qpc = 1000000;
	uint32_t frame = 1, time_ms = 0;
	bool record = true;
	SGame() : cap(new CFxCapture()) {}
	~SGame() { delete cap; }
	SFxNow now() const { SFxNow n = { qpc, kFreq, frame, time_ms * 30 / 1000, record }; return n; }
	void begin() { qpc += 10; cap->Begin(now(), host); }
	// The world tick (SampleWorld): first: the first tick of a take or an epoch.
	void tick(bool first) { qpc += 10; cap->WorldTick(now(), host, first); }
	void next_frame(uint32_t ms = 10) { ++frame; time_ms += ms; qpc += (uint64_t)ms * 10000; }
	// Feeds the pushes of the capture to the encoder, as the writer does.
	void feed(SEnv& e, const std::vector<SPushed>& p)
	{
		for (const SPushed& x : p) e.enc.Fact(x.type, x.qpc / 10, x.bytes.data(), (uint32_t)x.bytes.size(), e.out);
	}
};

static int g_fx[2048];					// stand-ins for effect objects
static int g_vis[2048];					// and their visuals
static const float kM0[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };

static std::vector<uint16_t> types(const std::vector<SPushed>& p)
{
	std::vector<uint16_t> t;
	for (const SPushed& x : p) t.push_back(x.type);
	return t;
}

static float parent_x(const SPushed& p) { SFxfParent f; memcpy(&f, p.bytes.data(), sizeof(f)); return f.matrix[9]; }

// Strategist stop 2, fix 5a: a matrix of SetXFORM is another thing than one of UpdateParent (the effect is simulated in
// its space), also when the numbers are the same.
static void test_parent_flag()
{
	SEnv e;
	e.create(1, "weapons\\generic_shoot");
	e.parent(1, 1, 2, 3, 1000);
	e.parent(1, 1, 2, 3, 1010);				// the same: nothing
	e.parent(1, 1, 2, 3, 1020, 0, true);
	e.parent(1, 1, 2, 3, 1030, 0, true);	// the same: nothing
	std::vector<SRec> p = only(e.collect(), BT_FX, FX_PARENT);
	eq((int64_t)p.size(), 2, "two PARENT");
	if (p.size() == 2) {
		eq(dec<SFxParent>(p[0]).flags, 0, "UpdateParent");
		eq(dec<SFxParent>(p[1]).flags, EPF_XFORM, "SetXFORM");
	}
	eq(e.rd.fx[1].flags, EFF_PARENT_XFORM, "the reader's flag");
	check_key_equals_stream(e, "after SetXFORM");
	e.parent(1, 1, 2, 3, 1040);
	e.collect();
	check_key_equals_stream(e, "after UpdateParent");
	// LIVE of the capture: a new effect, then the same one with the other kind of matrix.
	SFxfLive f;
	memset(&f, 0, sizeof(f));
	f.key = 2;
	f.flags = FXFF_PLAYING | FXFF_XFORM;
	f.have_parent = 1;
	f.matrix[0] = f.matrix[4] = f.matrix[8] = 1;
	f.name_len = 5;
	e.fact2(FXF_LIVE, &f, sizeof(f), "a\\two");
	std::vector<SRec> l = only(e.collect(), BT_FX, FX_LIVE);
	check(l.size() == 1 && dec<SFxLive>(l[0]).flags == (EFF_PLAYING | EFF_PARENT_XFORM), "LIVE with the flag");
	check_key_equals_stream(e, "after LIVE");
	f.flags = FXFF_PLAYING;
	e.fact2(FXF_LIVE, &f, sizeof(f), "a\\two");
	p = only(e.collect(), BT_FX);
	check(p.size() == 1 && p[0].type == FX_PARENT && dec<SFxParent>(p[0]).flags == 0, "only a PARENT when the kind changed");
	check_key_equals_stream(e, "after the second LIVE");
	eq(e.rd.errors, 0, "reader errors");

	// The capture: the hook says which call it was, the last one of a tick wins, LIVE repeats it.
	SGame g;
	SEnv w;
	g.begin();
	g.cap->Create(&g_fx[0], &g_vis[0], "a\\one", 5, false);
	g.cap->Parent(&g_fx[0], &g_vis[0], kM0, nullptr, true);
	g.next_frame();
	g.begin();
	g.feed(w, g.host.take());
	w.collect();
	eq(w.rd.fx[1].flags, EFF_PARENT_XFORM, "published with the flag");
	g.cap->Parent(&g_fx[0], &g_vis[0], kM0, nullptr, true);
	g.cap->Parent(&g_fx[0], &g_vis[0], kM0, nullptr, false);
	g.next_frame(40);
	g.tick(false);
	g.feed(w, g.host.take());
	w.collect();
	eq(w.rd.fx[1].flags, 0, "the last call of the tick");
	g.cap->Adopt(&g_fx[3], &g_vis[3], "a\\two", 5, false, true, kM0, true);
	g.next_frame();
	g.begin();
	g.feed(w, g.host.take());
	w.collect();
	eq(w.rd.fx[2].flags, EFF_PLAYING | EFF_PARENT_XFORM, "adopted with the flag");
	w.take();
	g.tick(true);
	g.feed(w, g.host.take());
	w.collect();
	eq(w.rd.fx[2].flags, EFF_PLAYING | EFF_PARENT_XFORM, "LIVE at the start of a take has it");
	eq(w.rd.errors, 0, "reader errors");
}

static void test_capture_publish_and_parent()
{
	SGame g;
	g.begin();
	g.cap->Create(&g_fx[0], &g_vis[0], "explosions\\grenade", 18, true);
	float m[12];
	memcpy(m, kM0, 48);
	m[9] = 5;
	g.begin();
	g.cap->Parent(&g_fx[0], &g_vis[0], m, nullptr);
	g.begin();
	g.cap->Play(&g_fx[0], &g_vis[0]);
	eq((int64_t)g.host.pushed.size(), 0, "a new effect waits for the next frame");
	g.next_frame();
	g.begin();
	std::vector<SPushed> p = g.host.take();
	std::vector<uint16_t> t = types(p);
	check(t == std::vector<uint16_t>({ FXF_CREATE, FXF_PARENT, FXF_PLAY }), "published as CREATE, PARENT, PLAY");
	if (p.size() == 3) {
		check(p[0].qpc < p[1].qpc && p[1].qpc < p[2].qpc, "each with the time of its call");
		eq((int64_t)parent_x(p[1]), 5, "the parent of the play");
	}
	// Many parent updates in one world tick: one PARENT with the last, at the first call of the next tick.
	for (int i = 0; i < 3; ++i) {
		g.next_frame(10);
		g.begin();
		m[9] = 10.f + i;
		g.cap->Parent(&g_fx[0], &g_vis[0], m, nullptr);
	}
	p = g.host.take();
	int parents = 0;
	for (const SPushed& x : p) parents += x.type == FXF_PARENT;
	check(parents <= 1, "at most one PARENT while the tick runs");
	g.next_frame(40);
	g.begin();
	p = g.host.take();
	check(p.size() == 1 && p[0].type == FXF_PARENT && parent_x(p[0]) == 12.f, "the last parent of the tick wins");
	// A PLAY sends a kept parent first.
	m[9] = 20;
	g.cap->Parent(&g_fx[0], &g_vis[0], m, nullptr);
	g.begin();
	g.cap->Play(&g_fx[0], &g_vis[0]);
	p = g.host.take();
	check(types(p) == std::vector<uint16_t>({ FXF_PARENT, FXF_PLAY }), "PARENT before PLAY");
	g.next_frame(40);
	g.begin();
	eq((int64_t)g.host.take().size(), 0, "no second PARENT of the same update");
	g.begin();
	g.cap->Destroy(&g_fx[0]);
	p = g.host.take();
	check(types(p) == std::vector<uint16_t>({ FXF_DESTROY }), "DESTROY");
	eq(g.cap->Effects(), 0, "the table is empty");
	// Made and destroyed in one frame: nothing at all.
	g.begin();
	g.cap->Create(&g_fx[1], &g_vis[1], "a\\b", 3, true);
	g.begin();
	g.cap->Play(&g_fx[1], &g_vis[1]);
	g.begin();
	g.cap->Destroy(&g_fx[1]);
	g.next_frame();
	g.begin();
	eq((int64_t)g.host.take().size(), 0, "an effect of one frame is never recorded");
}

static void test_capture_stop_rule()
{
	SGame g;
	g.begin();
	g.cap->Create(&g_fx[0], &g_vis[0], "weather\\rain", 12, false);
	g.next_frame();
	g.begin();
	g.host.take();
	// The weather effect is stopped every frame while indoors: only the first stop of a play counts.
	for (int i = 0; i < 5; ++i) {
		g.begin();
		g.cap->Stop(&g_fx[0], &g_vis[0], true);
	}
	eq((int64_t)g.host.take().size(), 0, "stops of an effect that never played are dropped");
	g.begin();
	g.cap->Play(&g_fx[0], &g_vis[0]);
	for (int i = 0; i < 5; ++i) {
		g.begin();
		g.cap->Stop(&g_fx[0], &g_vis[0], true);
		g.next_frame();
	}
	std::vector<SPushed> p = g.host.take();
	check(types(p) == std::vector<uint16_t>({ FXF_PLAY, FXF_STOP }), "one deferred STOP after one PLAY");
	// An immediate stop ends the deferred one; after it nothing plays.
	g.begin();
	g.cap->Stop(&g_fx[0], &g_vis[0], false);
	g.cap->Stop(&g_fx[0], &g_vis[0], false);
	g.cap->Stop(&g_fx[0], &g_vis[0], true);
	p = g.host.take();
	check(types(p) == std::vector<uint16_t>({ FXF_STOP }), "one immediate STOP after the deferred one");
	// Stop while pending: published after the PLAY.
	g.begin();
	g.cap->Create(&g_fx[2], &g_vis[2], "a\\c", 3, false);
	g.cap->Stop(&g_fx[2], &g_vis[2], true);
	g.cap->Play(&g_fx[2], &g_vis[2]);
	g.cap->Stop(&g_fx[2], &g_vis[2], false);
	g.cap->Stop(&g_fx[2], &g_vis[2], false);
	g.next_frame();
	g.begin();
	p = g.host.take();
	check(types(p) == std::vector<uint16_t>({ FXF_CREATE, FXF_PLAY, FXF_STOP }), "pending: CREATE, PLAY, one STOP");
	if (p.size() == 3) { SFxfKey k; memcpy(&k, p[2].bytes.data(), 8); eq(k.arg, 0, "an immediate STOP"); }
}

static void test_capture_static_and_adopt()
{
	SGame g;
	g.begin();
	// The level makes its static effects like any other and lists them in the same frame.
	g.cap->Create(&g_fx[3], &g_vis[3], "static\\fire", 11, false);
	g.cap->Parent(&g_fx[3], &g_vis[3], kM0, nullptr);
	g.cap->Play(&g_fx[3], &g_vis[3]);
	g.host.statics.insert(&g_fx[3]);
	g.next_frame();
	g.begin();
	g.cap->Parent(&g_fx[3], &g_vis[3], kM0, nullptr);
	g.cap->Stop(&g_fx[3], &g_vis[3], false);
	g.cap->Destroy(&g_fx[3]);
	g.next_frame(50);
	g.begin();
	eq((int64_t)g.host.take().size(), 0, "a static effect is never recorded");
	// An effect the table does not know (made while the hooks were off) is adopted with what the engine tells.
	check(!g.cap->Known(&g_fx[4], &g_vis[4]), "unknown effect");
	g.cap->Adopt(&g_fx[4], &g_vis[4], "a\\old", 5, false, true);
	g.next_frame();
	g.begin();
	std::vector<SPushed> p = g.host.take();
	check(types(p) == std::vector<uint16_t>({ FXF_CREATE, FXF_PLAY }), "adopted: CREATE and PLAY");
	// Another effect at the same address (its visual differs): the old one is destroyed.
	check(!g.cap->Known(&g_fx[4], &g_vis[5]), "another visual: not known");
	g.begin();
	g.cap->Adopt(&g_fx[4], &g_vis[5], "a\\new", 5, false, false);
	p = g.host.take();
	check(types(p) == std::vector<uint16_t>({ FXF_DESTROY }), "the old effect at the address is destroyed");
	g.next_frame();
	g.begin();
	p = g.host.take();
	check(types(p) == std::vector<uint16_t>({ FXF_CREATE }), "the new one is created");
}

static void test_capture_resync()
{
	SGame g;
	g.host.open = false;				// no take yet
	g.begin();
	g.cap->Create(&g_fx[5], &g_vis[5], "a\\one", 5, false);
	g.cap->Create(&g_fx[6], &g_vis[6], "a\\two", 5, true);
	float m[12];
	memcpy(m, kM0, 48);
	m[10] = 4;
	g.cap->Parent(&g_fx[5], &g_vis[5], m, nullptr);
	g.cap->Play(&g_fx[5], &g_vis[5]);
	g.next_frame();
	g.begin();
	check(!g.cap->Synced(), "not synced without a take");
	// A take starts 2 s later.
	g.next_frame(2000);
	g.host.open = true;
	g.begin();
	std::vector<SPushed> p = g.host.take();
	eq((int64_t)p.size(), 2, "LIVE for both effects");
	SEnv e;
	g.feed(e, p);
	std::vector<SRec> r = e.collect();
	std::vector<SRec> live = only(r, BT_FX, FX_LIVE);
	eq((int64_t)live.size(), 2, "two LIVE records");
	if (live.size() == 2) {
		SFxLive a = dec<SFxLive>(live[0]);
		eq(a.flags, EFF_PLAYING, "the first plays");
		check(a.since_play_us >= 2010000 && a.since_play_us < 2010010, "and has played for 2.01 s: " + std::to_string(a.since_play_us));
		eq((int64_t)a.matrix[10], 4, "with its parent");
		SFxLive b = dec<SFxLive>(live[1]);
		eq(b.flags, EFF_AUTO_REMOVE, "the second does not play");
		check(dict_text(e.out, b.effect) == "a\\two", "names");
	}
	check(g.cap->Synced(), "synced");
	// Recording of the world off: nothing; on again: LIVE again.
	g.record = false;
	g.begin();
	g.cap->Play(&g_fx[6], &g_vis[6]);
	eq((int64_t)g.host.take().size(), 0, "nothing while the world is not recorded");
	g.record = true;
	g.begin();
	p = g.host.take();
	eq((int64_t)p.size(), 2, "LIVE again when it is on");
	g.feed(e, p);
	r = e.collect();
	std::vector<SRec> fx = only(r, BT_FX);
	check(fx.size() == 1 && fx[0].type == FX_PLAY, "the encoder makes a PLAY of the changed LIVE");
	eq(e.rd.errors, 0, "reader errors");
	// A refused push (no room) is followed by LIVE of all at the next call.
	g.host.open = false;
	g.begin();
	g.cap->Stop(&g_fx[6], &g_vis[6], false);
	g.host.open = true;
	g.begin();
	p = g.host.take();
	eq((int64_t)p.size(), 2, "LIVE after a refused push");
	g.feed(e, p);
	r = e.collect();
	fx = only(r, BT_FX);
	check(fx.size() == 1 && fx[0].type == FX_STOP, "the lost STOP comes back from LIVE");
}

// Review w1-laned-r1 B1, B2: the encoder forgets every effect at a take start and at an epoch. The world tick tells the
// table (its first tick of a take or an epoch), which sends LIVE of every live effect; and it sends a kept parent
// without any other hook call. Table and encoder together.
static void test_capture_epoch_and_take()
{
	SGame g;
	SEnv e;
	g.begin();
	g.cap->Create(&g_fx[7], &g_vis[7], "anomaly\\idle", 12, false);
	float m[12];
	memcpy(m, kM0, 48);
	m[9] = 7;
	g.cap->Parent(&g_fx[7], &g_vis[7], m, nullptr);
	g.cap->Play(&g_fx[7], &g_vis[7]);
	g.next_frame();
	g.tick(true);
	g.feed(e, g.host.take());
	e.collect();
	eq((int64_t)e.rd.fx.size(), 1, "the reader knows the effect");
	// A quick load inside the take: an epoch; the effect lives on.
	e.new_epoch();
	e.collect();
	g.next_frame();
	g.tick(true);
	g.feed(e, g.host.take());
	std::vector<SRec> r = e.collect();
	eq((int64_t)only(r, BT_FX, FX_LIVE).size(), 1, "LIVE at the first world tick of an epoch");
	eq((int64_t)e.rd.fx.size(), 1, "the reader knows the effect after the epoch");
	if (e.rd.fx.size() == 1) {
		const SFx& f = e.rd.fx.begin()->second;
		eq((int64_t)f.m[9], 7, "with its place");
		eq(f.flags & EFF_PLAYING, EFF_PLAYING, "playing");
	}
	g.next_frame();
	g.begin();
	g.cap->Stop(&g_fx[7], &g_vis[7], false);
	g.feed(e, g.host.take());
	r = e.collect();
	eq((int64_t)only(r, BT_FX, FX_STOP).size(), 1, "its STOP is written after the epoch");
	// A take that starts in the frame in which the one before ended.
	e.take();
	g.tick(true);
	g.feed(e, g.host.take());
	r = e.collect();
	eq((int64_t)only(r, BT_FX, FX_LIVE).size(), 1, "LIVE at the first world tick of the next take");
	eq((int64_t)e.rd.fx.size(), 1, "the new take knows the effect");
	// B2: a parent kept in one tick goes out at the next world tick, with no other hook call.
	g.next_frame();
	g.begin();
	m[9] = 9;
	g.cap->Parent(&g_fx[7], &g_vis[7], m, nullptr);
	g.host.take();
	g.next_frame(40);
	g.tick(false);
	std::vector<SPushed> p = g.host.take();
	check(p.size() == 1 && p[0].type == FXF_PARENT && parent_x(p[0]) == 9.f, "the world tick sends the kept parent");
	g.feed(e, p);
	e.collect();
	if (e.rd.fx.size() == 1)
		eq((int64_t)e.rd.fx.begin()->second.m[9], 9, "the reader has the last place");
	// An effect adopted with its parent (the walk over the engine's effects when the hooks came on).
	g.begin();
	m[9] = 3;
	g.cap->Adopt(&g_fx[8], &g_vis[8], "anomaly\\other", 14, false, true, m);
	g.next_frame();
	g.begin();
	p = g.host.take();
	check(types(p) == std::vector<uint16_t>({ FXF_CREATE, FXF_PARENT, FXF_PLAY }), "adopted with its parent: CREATE, PARENT, PLAY");
	g.feed(e, p);
	e.collect();
	// A name longer than a fact takes: sent without it, the dictionary refuses it and counts.
	e.out.TakeRefused();
	const std::string longname(200, 'a');
	g.begin();
	g.cap->Create(&g_fx[9], &g_vis[9], longname.c_str(), longname.size(), false);
	g.next_frame();
	g.begin();
	p = g.host.take();
	check(p.size() == 1 && p[0].type == FXF_CREATE, "CREATE of the long name");
	if (p.size() == 1) {
		SFxfCreate c;
		memcpy(&c, p[0].bytes.data(), sizeof(c));
		eq(c.name_len, 0, "no part of a long name");
	}
	g.feed(e, p);
	r = e.collect();
	eq((int64_t)only(r, BT_FX, FX_CREATE).size(), 0, "no effect without a name");
	eq((int64_t)e.out.TakeRefused(), 1, "the dictionary counts the refused name");
	eq(e.rd.errors, 0, "reader errors");
}

static void test_capture_bullets()
{
	SGame g;
	SEnv e;
	const float p0[3] = { 1, 2, 3 }, d[3] = { 0, 0, 1 };
	g.begin();
	// The engine's list: add at the back, remove by moving the last one into the hole.
	std::vector<int> engine;			// our names of the bullets, in the engine's order
	std::map<int, uint32_t> id_of;
	g.cap->BulletAdd(0, 1, p0, d, 400, true, 1); engine.push_back(100);
	g.cap->BulletAdd(1, 2, p0, d, 400, false, 2); engine.push_back(101);
	g.cap->BulletAdd(2, 3, p0, d, 400, true, 3); engine.push_back(102);
	g.feed(e, g.host.take());
	std::vector<SRec> r = e.collect();
	std::vector<SRec> fx = only(r, BT_FX, FX_BULLET);
	eq((int64_t)fx.size(), 3, "three BULLET");
	for (size_t i = 0; i < fx.size(); ++i) id_of[engine[i]] = dec<SFxBullet>(fx[i]).bullet;
	// Remove the first: the last moves to place 0.
	float end[3] = { 9, 9, 9 };
	g.cap->BulletRemove(0, 3, end);
	engine[0] = engine.back(); engine.pop_back();
	end[0] = 8;
	g.cap->BulletRemove(0, 2, end);		// that is bullet 102 now
	engine[0] = engine.back(); engine.pop_back();
	g.feed(e, g.host.take());
	r = e.collect();
	fx = only(r, BT_FX, FX_BULLETEND);
	eq((int64_t)fx.size(), 2, "two BULLETEND");
	if (fx.size() == 2) {
		eq(dec<SFxBulletEnd>(fx[0]).bullet, id_of[100], "the first end is bullet 100");
		eq(dec<SFxBulletEnd>(fx[1]).bullet, id_of[102], "the second end is bullet 102, moved into the hole");
	}
	// The lists disagree (the engine cleared its list): the copy starts again; the bullet before has no end.
	g.cap->BulletAdd(0, 1, p0, d, 400, true, 1);
	g.cap->BulletRemove(0, 1, end);
	g.cap->BulletRemove(0, 5, end);		// a count that does not fit: ignored, copy invalid
	g.cap->BulletAdd(3, 4, p0, d, 400, true, 1);	// starts again, the three before are not followed
	g.cap->BulletRemove(0, 4, end);		// not followed: nothing
	g.feed(e, g.host.take());
	r = e.collect();
	eq((int64_t)only(r, BT_FX, FX_BULLET).size(), 2, "two more BULLET");
	eq((int64_t)only(r, BT_FX, FX_BULLETEND).size(), 1, "one more BULLETEND");
	eq(e.rd.errors, 0, "reader errors");
}

static void test_capture_over()
{
	SGame g;
	g.begin();
	static int many[1030];
	for (int i = 0; i < 1030; ++i) g.cap->Create(&many[i], &g_vis[0], "a\\b", 3, false);
	eq(g.cap->Effects(), 1024, "1024 effects followed");
	g.next_frame();
	g.begin();
	std::vector<SPushed> p = g.host.take();
	SEnv e;
	g.feed(e, p);
	e.enc.Idle(e.base + 9999999, e.out);
	std::vector<SRec> r = e.collect();
	eq((int64_t)only(r, BT_FX, FX_CREATE).size(), 1024, "1024 CREATE");
	eq((int64_t)notes(r, NOTE_PUPPET_LIMIT), 6, "NOTE 3 for the six the capture could not follow");
	for (int i = 0; i < 1030; ++i) g.cap->Destroy(&many[i]);
	eq(g.cap->Effects(), 0, "all gone");
}

// Random hook calls against a model of the engine; the encoder's key groups equal the stream at every second.
static void test_capture_random()
{
	std::mt19937 rnd(7);
	SGame g;
	SEnv e;
	struct SObj { bool live = false; int vis = 0; bool playing = false; };
	std::vector<SObj> obj(200);
	int next_vis = 0;
	uint64_t last_group = 0;
	for (int step = 0; step < 30000; ++step) {
		if (rnd() % 8 == 0) g.next_frame(1 + rnd() % 30);
		g.begin();
		const int i = (int)(rnd() % obj.size());
		SObj& o = obj[i];
		const void* fx = &g_fx[i];
		const unsigned k = rnd() % 10;
		if (!o.live) {
			if (k < 3) {
				o.live = true;
				o.vis = next_vis++ % 2048;
				o.playing = false;
				const std::string name = "fx\\n" + std::to_string(rnd() % 30);
				g.cap->Create(fx, &g_vis[o.vis], name.data(), name.size(), rnd() % 2 != 0);
				if (rnd() % 50 == 0) g.host.statics.insert(fx);
				else g.host.statics.erase(fx);
			}
		} else if (k < 4) {
			float m[12];
			memcpy(m, kM0, 48);
			m[9] = (float)(rnd() % 1000);
			g.cap->Parent(fx, &g_vis[o.vis], m, nullptr);
		} else if (k < 6) {
			g.cap->Play(fx, &g_vis[o.vis]);
		} else if (k < 8) {
			g.cap->Stop(fx, &g_vis[o.vis], rnd() % 2 != 0);
		} else if (k == 8) {
			g.cap->Destroy(fx);
			o.live = false;
		}
		if (rnd() % 300 == 0) g.host.open = !g.host.open;
		g.feed(e, g.host.take());
		if (g.qpc / 10 > last_group + 1000000) {
			last_group = g.qpc / 10;
			e.collect();
			// The key group of this moment equals the stream.
			std::map<uint32_t, SFx> stream = e.rd.fx;
			e.out.Open(e.epoch);
			e.out.Now(g.qpc / 10 + 1);
			e.enc.Key(g.qpc / 10 + 1, e.out);
			std::vector<SRec> r = ::collect(e.out);
			e.out.Open(e.epoch);
			std::vector<SRec> live = only(r, BT_FX, FX_LIVE);
			check(live.size() == stream.size(), "random: one LIVE per effect the stream holds");
			for (const SRec& x : live) {
				SFxLive v = dec<SFxLive>(x);
				auto it = stream.find(v.fx);
				if (it == stream.end()) { check(false, "random: LIVE of an unknown id"); continue; }
				check(v.flags == it->second.flags, "random: flags of the key equal the stream");
				if (it->second.have_parent) check(!memcmp(v.matrix, it->second.m, 48), "random: parent of the key equals the stream");
			}
		}
	}
	eq(e.rd.errors, 0, "random: reader errors");
}

int main()
{
	setvbuf(stdout, nullptr, _IONBF, 0);
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
	printf("x87 at 24 bits\n");
#endif
	test_effect_life();
	test_key_group();
	test_epochs_and_takes();
	test_live_fact();
	test_parent_flag();
	test_wallmarks();
	test_bullets();
	test_bolt();
	test_limits();
	test_hostile();
	test_capture_publish_and_parent();
	test_capture_stop_rule();
	test_capture_static_and_adopt();
	test_capture_resync();
	test_capture_epoch_and_take();
	test_capture_bullets();
	test_capture_over();
	test_capture_random();
	if (g_fail) {
		printf("%d of %d checks failed\n", g_fail, g_checks);
		return 1;
	}
	printf("all ok, %d checks\n", g_checks);
	return 0;
}
