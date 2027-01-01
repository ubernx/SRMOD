// Standalone test of srm_demo/dev/SrmReaderInterval.h (not part of any vcxproj): the key interval decoder and the
// scene state hash on a synthetic demo (spec L.1 srm_show_test, G.4). The hash at 200 random times is the same for
// forward play, reverse play and direct seeks; the decoded scene equals what the generator wrote; damaged blocks,
// a tail cut and a small memory budget keep the order independence. Both variants, from Git Bash at the root of the
// repository:
//
//   D=../srm_demo/format
//   F="../srm_demo/dev/SrmReaderInterval.cpp ../srm_demo/dev/SrmPaceMap.cpp $D/SrmCodec.cpp $D/SrmRecords.cpp $D/SrmRecordsWorld.cpp ../srm_demo/crypto/SrmSha256.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_show_test /O2 $F"
//   SRM_TEST_OUT=srm_show_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_show_test /O2 /arch:SSE /fp:fast /DSRM_TEST_X87_24 $F"
//   intermediate/srm_tests_bin/srm_show_test/srm_show_test.exe
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <chrono>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>
#include "srm_demo/dev/SrmPaceMap.h"
#include "srm_demo/dev/SrmReaderInterval.h"
#include "srm_demo/format/SrmContainer.h"
#include "srm_demo/format/SrmIndex.h"

using namespace srmd;
typedef std::vector<uint8_t> Bytes;

static int g_failed = 0, g_checks = 0;

static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok) {
		++g_failed;
		if (g_failed <= 60) printf("FAIL: %s\n", what.c_str());
	}
	return ok;
}

static std::string num(uint64_t v) { return std::to_string(v); }

const uint64_t kInf = UINT64_MAX;
const uint64_t kGroupUs = 1000000, kTickUs = 20000;
const uint32_t kGroups = 32, kEpochGroup = 17;
// Frames of about 60 per second whose dwTimeGlobal (ms) does not follow the demo time exactly; ticks of 50 per second
// are stamped inside them, as hook 4 stamps them after hook 3's F record (E.6a).
const int64_t kFirstFrameMs = 7000;

// ---------------------------------------------------------------------------------------------
// The source: groups of blocks with raw payloads
// ---------------------------------------------------------------------------------------------

struct TBlock { SIvBlock h; Bytes raw; bool unreadable, head_unknown; };
struct TGroup { SIvGroup g; std::vector<TBlock> blocks; };

struct TSource : IIntervalSource
{
	std::vector<TGroup> groups;
	std::vector<uint8_t> kinds;		// by dictionary id
	uint64_t cut;
	uint32_t head_reads, payload_reads, frame_asks;
	std::map<uint8_t, uint32_t> payload_by_type;

	TSource() : cut(kInf), head_reads(0), payload_reads(0), frame_asks(0) {}
	uint32_t Groups() override { return (uint32_t)groups.size(); }
	bool Group(uint32_t g, SIvGroup& out) override
	{
		if (g >= groups.size()) return false;
		out = groups[g].g;
		return true;
	}
	bool BlockHead(uint32_t g, uint32_t i, SIvBlock& head) override
	{
		++head_reads;
		if (g >= groups.size() || i >= groups[g].blocks.size() || groups[g].blocks[i].head_unknown) return false;
		head = groups[g].blocks[i].h;
		return true;
	}
	bool BlockPayload(uint32_t g, uint32_t i, const uint8_t*& payload, uint32_t& n) override
	{
		++payload_reads;
		if (g >= groups.size() || i >= groups[g].blocks.size()) return false;
		const TBlock& b = groups[g].blocks[i];
		++payload_by_type[b.h.type];
		if (b.unreadable) return false;
		payload = b.raw.empty() ? nullptr : b.raw.data();
		n = (uint32_t)b.raw.size();
		return true;
	}
	uint64_t CutUs() override { return cut; }
	// The F records: demo time and dwTimeGlobal in ms, both rising.
	std::vector<std::pair<uint64_t, int64_t> > frames;
	// dwTimeGlobal of the last F at or before t; with none before, the first; 0 without frames.
	int64_t FrameGlobalMs(uint64_t t_us) override
	{
		++frame_asks;
		if (frames.empty()) return 0;
		auto it = std::upper_bound(frames.begin(), frames.end(), std::make_pair(t_us, INT64_MAX));
		return it == frames.begin() ? frames[0].second : (it - 1)->second;
	}
	// g(t) of G.4: linear between F records, as the reader core forms it.
	int64_t GlobalUs(uint64_t t_us)
	{
		if (frames.empty()) return 0;
		auto it = std::upper_bound(frames.begin(), frames.end(), std::make_pair(t_us, INT64_MAX));
		if (it == frames.begin()) return frames[0].second * 1000;
		if (it == frames.end()) return frames.back().second * 1000;
		const auto& a = *(it - 1);
		const auto& b = *it;
		return a.second * 1000 + (b.second - a.second) * 1000 * (int64_t)(t_us - a.first) / (int64_t)(b.first - a.first);
	}
	uint32_t DictKind(uint32_t id) override { return id < kinds.size() ? kinds[id] : 0; }
	const CPaceMap* pace = nullptr;
	const CPaceMap* PaceMap() override { return pace; }
};

// Records of one block.
struct SStream
{
	Bytes buf;
	CRecordWriter w;
	uint64_t t0;
	uint32_t count;
	SStream() : buf(1 << 20), t0(0), count(0) { w.Begin(buf.data(), buf.size(), 0); }
	void put(uint64_t t, uint8_t type, const uint8_t* body, size_t n)
	{
		if (!count) {
			t0 = t;
			w.Begin(buf.data(), buf.size(), t);
		}
		check(w.Put(t, type, body, n), "record fits");
		++count;
	}
	Bytes bytes() const { return Bytes(buf.begin(), buf.begin() + w.Size()); }
};

template <class T> static void put(SStream& s, uint64_t t, uint8_t type, const T& v)
{
	uint8_t body[4096];
	const size_t n = Encode(v, body, sizeof body);
	if (!check(n > 0, "encode type " + num(type) + " at " + num(t))) return;
	s.put(t, type, body, n);
}

// ---------------------------------------------------------------------------------------------
// The generator: a small world, written as the recorder would (E.6, E.6a), and the truth of it
// ---------------------------------------------------------------------------------------------

enum { DICT_VISUAL0 = 1, DICT_SECTION0 = 21, DICT_TEXTURE0 = 41, DICT_PARTICLE0 = 51, DICT_SOUND0 = 61,
	DICT_NAME0 = 81, DICT_END = 91 };

struct GPup
{
	uint32_t id;
	uint8_t cls, flags;
	uint32_t visual, section;
	SAttachment att;
	int32_t pos[3];
	uint64_t rot;					// Q47
	uint64_t mask;
	uint8_t pose_flags, root;
	bool animated, physics;
	std::vector<SBlendState> bl;
	int64_t u;
	uint32_t skip;					// ticks left without a blend record
	std::vector<SSpin> spins;
	std::vector<SBonePose> bones;
};

struct GLight { SEnvLight v; };
struct GFx { uint32_t id, effect; uint8_t flags; bool played; uint64_t play_t; float m[12], vel[3]; };
struct GBullet { uint32_t id; uint64_t end_t; };
struct GVoice
{
	uint32_t id, sound, puppet;
	uint8_t flags;
	uint32_t offset_ms;
	uint64_t offset_t;
	float pos[3], volume, frequency, min_d, max_d;
	uint8_t occl;
	bool stopping;
};

static void init_kinds(TSource& src)
{
	src.kinds.assign(DICT_END, 0);
	for (uint32_t i = 1; i < DICT_END; ++i)
		src.kinds[i] = i < DICT_SECTION0 ? DK_VISUAL : i < DICT_TEXTURE0 ? DK_SECTION : i < DICT_PARTICLE0 ?
			DK_TEXTURE : i < DICT_SOUND0 ? DK_PARTICLE : i < DICT_NAME0 ? DK_SOUND : DK_NAME;
}

struct TLife { uint64_t t0, t1; };
struct SXTruth { uint32_t id; uint64_t t; int32_t pos[3]; uint64_t rot; };
struct SBlendTruth { uint32_t id; uint64_t t; int64_t u; std::vector<SBlendState> bl; };

struct SGen
{
	std::mt19937 rng;
	TSource src;

	std::map<uint32_t, GPup> pup;
	std::map<uint32_t, GLight> light;
	std::map<uint32_t, GFx> fx;
	std::vector<GBullet> bullets;
	std::map<uint32_t, GVoice> voice;
	uint32_t next_pup, next_light, next_fx, next_bullet, next_voice;

	bool have_pp, have_hudset, have_hudx, have_hudb, have_weather, have_globals;
	SCamPp pp;
	SCamHudSet hudset;
	SCamHudX hudx;
	std::vector<SBlendState> hud_bl;
	int64_t hud_u;
	SEnvWeather weather;
	SSndGlobals globals;

	// Truth
	std::map<uint32_t, TLife> pup_life, light_life, fx_life, voice_life, bullet_life;
	std::vector<SXTruth> xs;
	std::vector<SBlendTruth> blends;
	std::vector<std::pair<uint64_t, uint32_t> > wallmarks;	// time, epoch
	std::vector<SXTruth> hud_carried;						// id 0, at the key group time

	// The world blocks of the group being written: X has its base per block.
	std::map<uint32_t, SWorldX> xbase[2];

	explicit SGen(uint32_t seed = 12345) : rng(seed), next_pup(1), next_light(1), next_fx(1), next_bullet(1), next_voice(1), have_pp(false),
		have_hudset(false), have_hudx(false), have_hudb(false), have_weather(false), have_globals(false), hud_u(0)
	{
		init_kinds(src);
	}

	uint32_t below(uint32_t n) { return (uint32_t)(rng() % n); }
	bool chance(double p) { return (rng() % 1000000) < (uint32_t)(p * 1000000); }
	float between(float lo, float hi) { return lo + (hi - lo) * (float)below(10001) / 10000.f; }
	// dwTimeGlobal of the frame that holds t, in us: what the recorder forms every age against.
	int64_t G(uint64_t t) { const uint32_t a = src.frame_asks; const int64_t v = src.FrameGlobalMs(t) * 1000; src.frame_asks = a; return v; }
	void make_frames(uint64_t end)
	{
		int64_t ms = kFirstFrameMs;
		for (uint64_t t = 0; t <= end; ) {
			src.frames.push_back(std::make_pair(t, ms));
			const uint64_t dt = 14000 + below(5001);
			t += dt;
			ms += (int64_t)(dt / 1000) + below(3);
		}
	}

	uint64_t random_q(int bits)
	{
		float q[4];
		float len = 0;
		do {
			for (int i = 0; i < 4; ++i) q[i] = between(-1.f, 1.f);
			len = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
		} while (len < 0.1f);
		for (int i = 0; i < 4; ++i) q[i] /= len;
		return QuatPack(q, bits);
	}
	void random_matrix(float m[12])
	{
		for (int i = 0; i < 12; ++i) m[i] = between(-50.f, 50.f);
	}

	SBlendState random_blend(uint8_t slot)
	{
		SBlendState b = SBlendState();
		b.slot = slot;
		b.motion = rng();
		b.kind = chance(0.3) ? BLK_FX : BLK_CYCLE;
		b.bone_or_part = (uint16_t)(b.kind == BLK_FX ? below(64) : below(4));
		b.state = (uint8_t)(BLC_FIXED + below(3));
		b.flags = (uint8_t)(BLF_PLAYING | (chance(0.3) ? BLF_STOP_AT_END : 0));
		b.power = between(0.5f, 1.f);
		b.amount = between(0.f, b.power);
		b.accrue = between(1.f, 5.f);
		b.falloff = between(1.f, 5.f);
		b.time_total = between(1.f, 10.f);
		b.time_current = between(0.f, b.time_total);
		b.speed = between(0.5f, 2.f);
		return b;
	}
	void add_blend(std::vector<SBlendState>& bl)
	{
		bool used[64] = {};
		int part[4] = {}, fxn = 0;
		for (const SBlendState& b : bl) {
			used[b.slot] = true;
			if (b.kind == BLK_FX) ++fxn; else ++part[b.bone_or_part];
		}
		for (int tries = 0; tries < 20; ++tries) {
			const uint8_t slot = (uint8_t)below(64);
			if (used[slot]) continue;
			SBlendState b = random_blend(slot);
			if (b.kind == BLK_FX ? fxn >= 16 : part[b.bone_or_part] >= 16) continue;
			bl.push_back(b);
			return;
		}
	}
	// One step of the mirror, as the recorder does it.
	static void step(std::vector<SBlendState>& bl, int64_t gap, bool recorder_clock)
	{
		if (recorder_clock) {
			std::vector<SBlendState> kept;
			for (SBlendState b : bl) {
				bool ended;
				AdvanceBlend(b, gap, ended);
				if (!ended) kept.push_back(b);
			}
			bl = kept;
			return;
		}
		int n = (int)bl.size();
		if (n) AdvanceBlends(bl.data(), n, gap);
		bl.resize(n);
	}

	SBlendList list_of(const std::vector<SBlendState>& bl, int32_t age, uint8_t flags)
	{
		SBlendList l = SBlendList();
		l.age_ms = age;
		l.flags = flags;
		l.count = (uint8_t)bl.size();
		l.items = bl.empty() ? nullptr : bl.data();
		return l;
	}

	// --- puppets -----------------------------------------------------------------------

	void write_x(SStream& s, int half, uint64_t t, GPup& p, uint8_t flags)
	{
		SWorldX x = SWorldX();
		x.puppet = p.id;
		x.flags = flags;
		memcpy(x.position, p.pos, sizeof p.pos);
		x.rotation = p.rot;
		SWorldX base = SWorldX();
		std::map<uint32_t, SWorldX>::iterator it = xbase[half].find(p.id);
		if (it != xbase[half].end()) base = it->second;
		uint8_t body[256];
		const size_t n = Encode(x, base, body, sizeof body);
		check(n > 0, "encode X");
		s.put(t, WORLD_X, body, n);
		xbase[half][p.id] = x;
		SXTruth tr = { p.id, t, { p.pos[0], p.pos[1], p.pos[2] }, p.rot };
		xs.push_back(tr);
	}
	void write_blends(SStream& s, uint64_t t, GPup& p, uint8_t flags)
	{
		SWorldBlends v = { p.id, list_of(p.bl, (int32_t)((G(t) - p.u) / 1000), flags) };
		put(s, t, WORLD_BLENDS, v);
		blends.push_back(SBlendTruth{ p.id, t, p.u, p.bl });
	}
	void write_state(SStream& s, int half, uint64_t t, GPup& p)
	{
		SWorldSpawn sp = SWorldSpawn();
		sp.puppet = p.id;
		sp.cls = p.cls;
		sp.visual = p.visual;
		sp.section = p.section;
		sp.flags = p.flags;
		sp.attachment = p.att;
		put(s, t, WORLD_SPAWN, sp);
		SWorldMask m = { p.id, p.mask };
		put(s, t, WORLD_MASK, m);
		SWorldPose po = { p.id, p.pose_flags, p.root };
		put(s, t, WORLD_POSE, po);
		if (p.animated) write_blends(s, t, p, p.cls == PC_ACTOR ? BLL_RECORDER_CLOCK : 0);
		if (!p.spins.empty()) {
			SWorldSpins v = { p.id, (uint8_t)p.spins.size(), p.spins.data() };
			put(s, t, WORLD_SPINS, v);
		}
		if (p.physics) {
			SWorldBones v = { p.id, (uint8_t)p.bones.size(), p.bones.data() };
			put(s, t, WORLD_BONES, v);
		}
		if (!p.att.parent) write_x(s, half, t, p, 0);
	}
	void random_bones(GPup& p)
	{
		p.bones.clear();
		for (uint8_t b = 0; b < 3; ++b) {
			SBonePose bp = SBonePose();
			bp.bone = b;
			bp.rotation = (uint32_t)random_q(10);
			for (int i = 0; i < 3; ++i) bp.position[i] = (int16_t)(below(4001) - 2000);
			p.bones.push_back(bp);
		}
	}
	void random_spins(GPup& p)
	{
		p.spins.clear();
		const uint32_t n = below(4);
		for (uint32_t i = 0; i < n; ++i) {
			SSpin sp = { (uint8_t)below(64), (uint8_t)below(2), random_q(15) };
			p.spins.push_back(sp);
		}
	}
	void spawn(SStream& s, int half, uint64_t t)
	{
		GPup p = GPup();
		p.id = next_pup++;
		p.cls = (uint8_t)below(9);
		p.animated = p.cls == PC_ACTOR || p.cls == PC_STALKER || p.cls == PC_MONSTER;
		p.physics = p.cls == PC_PHYSICS;
		p.visual = DICT_VISUAL0 + below(20);
		p.section = DICT_SECTION0 + below(20);
		p.flags = (uint8_t)below(8);
		if (chance(0.3)) {
			std::vector<uint32_t> roots;
			for (auto& q : pup)
				if (!q.second.att.parent) roots.push_back(q.first);
			if (!roots.empty()) {
				p.att.parent = roots[below((uint32_t)roots.size())];
				p.att.mode = chance(0.5) ? ATT_BONE : ATT_HANDS;
				for (int i = 0; i < 3; ++i) p.att.bones[i] = (uint8_t)below(64);
				for (int i = 0; i < 12; ++i) p.att.offset[i] = between(-1.f, 1.f);
			}
		}
		for (int i = 0; i < 3; ++i) p.pos[i] = (int32_t)below(100001) - 50000;
		p.rot = random_q(15);
		p.mask = ((uint64_t)rng() << 32) | rng();
		p.pose_flags = (uint8_t)((p.animated ? POF_ANIMATED : 0) | (p.physics ? POF_PHYSICS : 0));
		p.root = (uint8_t)below(64);
		if (p.animated) {
			const uint32_t n = 1 + below(4);
			for (uint32_t i = 0; i < n; ++i) add_blend(p.bl);
			p.u = G(t) - 1000 * (int64_t)below(11);
		}
		if (p.physics) random_bones(p);
		if (p.cls == PC_STALKER && chance(0.5)) random_spins(p);
		pup[p.id] = p;
		pup_life[p.id] = TLife{ t, kInf };
		write_state(s, half, t, pup[p.id]);
	}
	void tick_puppet(SStream& s, int half, uint64_t t, GPup& p)
	{
		if (!p.att.parent) {
			for (int i = 0; i < 3; ++i) p.pos[i] += (int32_t)below(401) - 200;
			if (chance(0.5)) p.rot = random_q(15);
			write_x(s, half, t, p, chance(0.02) ? MVF_CUT : 0);
		}
		if (p.animated) {
			if (p.skip) --p.skip;
			else if (p.cls == PC_ACTOR || !chance(0.05)) {
				const int64_t u = G(t) - 1000 * (int64_t)below(11);
				const bool rc = p.cls == PC_ACTOR;
				step(p.bl, u - p.u, rc);
				p.u = u;
				const int32_t age = (int32_t)((G(t) - u) / 1000);
				const uint8_t flags = rc ? BLL_RECORDER_CLOCK : 0;
				if (p.bl.empty() || chance(0.1)) {
					if (!p.bl.empty() && chance(0.5)) p.bl.erase(p.bl.begin() + below((uint32_t)p.bl.size()));
					else add_blend(p.bl);
					write_blends(s, t, p, flags);
				}
				else if (chance(0.5)) {
					std::vector<SBlendClock> clocks;
					for (SBlendState& b : p.bl) {
						b.time_current += between(0.001f, 0.01f);
						b.amount = std::min(b.power, b.amount + 0.01f);
						clocks.push_back(SBlendClock{ b.time_current, b.amount });
					}
					SWorldTick v = { p.id, SBlendTick{ age, (uint8_t)(flags | BLL_CLOCKS), (uint8_t)clocks.size(), clocks.data() } };
					put(s, t, WORLD_TICK, v);
					blends.push_back(SBlendTruth{ p.id, t, p.u, p.bl });
				}
				else {
					SWorldTick v = { p.id, SBlendTick{ age, flags, 0, nullptr } };
					put(s, t, WORLD_TICK, v);
					blends.push_back(SBlendTruth{ p.id, t, p.u, p.bl });
				}
				// Actors are written every fifth tick with the recorder clock; others now and then skip four.
				p.skip = rc ? 4 : chance(0.05) ? 4 : 0;
			}
		}
		if (chance(0.01)) {
			p.mask = ((uint64_t)rng() << 32) | rng();
			SWorldMask m = { p.id, p.mask };
			put(s, t, WORLD_MASK, m);
		}
		if (chance(0.01)) {
			p.root = (uint8_t)below(64);
			SWorldPose po = { p.id, p.pose_flags, p.root };
			put(s, t, WORLD_POSE, po);
		}
		if (chance(0.005)) {
			p.visual = DICT_VISUAL0 + below(20);
			SWorldVisual v = { p.id, p.visual };
			put(s, t, WORLD_VISUAL, v);
		}
		if (p.cls == PC_STALKER && chance(0.03)) {
			random_spins(p);
			SWorldSpins v = { p.id, (uint8_t)p.spins.size(), p.spins.empty() ? nullptr : p.spins.data() };
			put(s, t, WORLD_SPINS, v);
		}
		if (p.att.parent && chance(0.01)) {
			for (int i = 0; i < 12; ++i) p.att.offset[i] = between(-1.f, 1.f);
			SWorldAttach v = { p.id, p.att };
			put(s, t, WORLD_ATTACH, v);
		}
		if (p.physics) {
			random_bones(p);
			SWorldBones v = { p.id, (uint8_t)p.bones.size(), p.bones.data() };
			put(s, t, WORLD_BONES, v);
		}
	}

	// --- one group ---------------------------------------------------------------------

	void reset_world(uint64_t t)
	{
		for (auto& m : { &pup_life, &light_life, &fx_life, &voice_life, &bullet_life })
			for (auto& e : *m)
				if (e.second.t1 == kInf) e.second.t1 = t;
		pup.clear();
		light.clear();
		fx.clear();
		bullets.clear();
		voice.clear();
		have_pp = have_hudset = have_hudx = have_hudb = have_weather = have_globals = false;
		hud_bl.clear();
	}

	void write_key(SStream& w, SStream& env, SStream& fxs, SStream& snd, SStream& cam, uint64_t T)
	{
		for (auto& e : pup) write_state(w, 0, T, e.second);
		if (have_weather) put(env, T, ENV_WEATHER, weather);
		for (auto& e : light) {
			SEnvLight v = e.second.v;
			v.flags = (uint8_t)(v.flags & ~LIF_CUT);
			put(env, T, ENV_LIGHT, v);
		}
		for (auto& e : fx) {
			const GFx& f = e.second;
			SFxLive v = SFxLive();
			v.fx = f.id;
			v.effect = f.effect;
			v.flags = f.flags;
			v.since_play_us = f.played ? T - f.play_t : 0;
			memcpy(v.matrix, f.m, sizeof v.matrix);
			memcpy(v.velocity, f.vel, sizeof v.velocity);
			put(fxs, T, FX_LIVE, v);
		}
		if (have_globals) put(snd, T, SND_GLOBALS, globals);
		for (auto& e : voice) {
			GVoice& v = e.second;
			SSndStart s = SSndStart();
			s.voice = v.id;
			s.sound = v.sound;
			s.flags = (uint8_t)(v.flags | VOF_CARRIED);
			s.offset_ms = v.offset_ms + (uint32_t)((T - v.offset_t) / 1000);
			memcpy(s.position, v.pos, sizeof s.position);
			s.volume = v.volume;
			s.frequency = v.frequency;
			s.min_distance = v.min_d;
			s.max_distance = v.max_d;
			s.occlusion = v.occl;
			s.puppet = v.puppet;
			put(snd, T, SND_START, s);
			if (v.stopping) put(snd, T, SND_STOPPING, SSndStopping{ v.id });
		}
		if (have_pp) put(cam, T, CAM_PP, pp);
		if (have_hudset) put(cam, T, CAM_HUDSET, hudset);
		if (have_hudb) put(cam, T, CAM_HUDB, list_of(hud_bl, (int32_t)((G(T) - hud_u) / 1000), 0));
		if (have_hudx) {
			SCamHudX v = hudx;
			v.flags = HXF_CARRIED;
			put(cam, T, CAM_HUDX, v);
			hud_carried.push_back(SXTruth{ 0, T, { v.position[0], v.position[1], v.position[2] }, v.rotation });
		}
	}

	void tick(SStream* w, SStream& env, SStream& fxs, SStream& snd, SStream& cam, uint64_t t, uint32_t group,
		uint32_t epoch)
	{
		SStream& ws = *w;
		const int h = (int)((t % kGroupUs) >= kGroupUs / 2);
		// Puppets: despawn leaves first (no puppet goes while it has children), then the others move.
		if (!pup.empty() && chance(0.15)) {
			std::vector<uint32_t> leaves;
			for (auto& e : pup) {
				bool parent = false;
				for (auto& q : pup) parent |= q.second.att.parent == e.first;
				if (!parent) leaves.push_back(e.first);
			}
			if (!leaves.empty()) {
				const uint32_t id = leaves[below((uint32_t)leaves.size())];
				put(ws, t, WORLD_DESPAWN, SWorldDespawn{ id });
				pup.erase(id);
				pup_life[id].t1 = t;
			}
		}
		for (auto& e : pup) tick_puppet(ws, h, t, e.second);
		if (pup.size() < 40 && chance(0.2)) spawn(ws, h, t);

		// Lights
		if (light.size() < 4 && chance(0.02)) {
			GLight l;
			l.v = SEnvLight();
			l.v.light = next_light++;
			l.v.flags = (uint8_t)(below(3) | LIF_ON);
			for (int i = 0; i < 3; ++i) l.v.position[i] = between(-100.f, 100.f), l.v.colour[i] = between(0.f, 1.f);
			l.v.rotation = random_q(15);
			l.v.range_cm = (uint16_t)below(5000);
			l.v.cone = (uint16_t)below(31416);
			l.v.texture = chance(0.5) ? 0 : DICT_TEXTURE0 + below(10);
			light[l.v.light] = l;
			light_life[l.v.light] = TLife{ t, kInf };
			put(env, t, ENV_LIGHT, l.v);
		}
		for (auto it = light.begin(); it != light.end();) {
			if (chance(0.005)) {
				put(env, t, ENV_LIGHTGONE, SEnvLightGone{ it->first });
				light_life[it->first].t1 = t;
				it = light.erase(it);
				continue;
			}
			if (chance(0.2)) {
				SEnvLight& v = it->second.v;
				for (int i = 0; i < 3; ++i) v.position[i] += between(-1.f, 1.f), v.colour[i] = between(0.f, 1.f);
				v.rotation = random_q(15);
				v.range_cm = (uint16_t)below(5000);
				v.flags = (uint8_t)((v.flags & ~(LIF_CUT | LIF_ON)) | (chance(0.9) ? LIF_ON : 0) | (chance(0.05) ? LIF_CUT : 0));
				put(env, t, ENV_LIGHT, v);
			}
			++it;
		}
		if (chance(0.01) || (!have_weather && chance(0.1))) {
			weather = SEnvWeather();
			weather.cycle = DICT_NAME0 + below(10);
			weather.effect = chance(0.5) ? 0 : DICT_NAME0 + below(10);
			weather.effect_time = between(0.f, 10.f);
			weather.game_time = between(0.f, 86400.f);
			weather.time_factor = between(0.f, 10.f);
			weather.wind = between(0.f, 5.f);
			weather.rain = between(0.f, 1.f);
			have_weather = true;
			put(env, t, ENV_WEATHER, weather);
		}
		if (chance(0.01)) {
			SEnvBolt b = SEnvBolt();
			b.model = (uint8_t)below(4);
			random_matrix(b.matrix);
			b.life = between(0.1f, 0.5f);
			put(env, t, ENV_BOLT, b);
		}

		// Effects
		if (fx.size() < 40 && chance(0.04)) {
			GFx f = GFx();
			f.id = next_fx++;
			f.effect = DICT_PARTICLE0 + below(10);
			f.flags = chance(0.5) ? EFF_AUTO_REMOVE : 0;
			random_matrix(f.m);
			fx[f.id] = f;
			fx_life[f.id] = TLife{ t, kInf };
			put(fxs, t, FX_CREATE, SFxCreate{ f.id, f.effect, f.flags });
		}
		for (auto it = fx.begin(); it != fx.end();) {
			GFx& f = it->second;
			if ((f.flags & EFF_STOPPING) && chance(0.05)) {
				put(fxs, t, FX_DESTROY, SFxDestroy{ f.id });
				fx_life[f.id].t1 = t;
				it = fx.erase(it);
				continue;
			}
			if (!(f.flags & (EFF_PLAYING | EFF_STOPPING)) && chance(0.3)) {
				f.flags |= EFF_PLAYING;
				f.played = true;
				f.play_t = t;
				put(fxs, t, FX_PLAY, SFxPlay{ f.id });
			}
			else if ((f.flags & EFF_PLAYING) && chance(0.03)) {
				f.flags = (uint8_t)((f.flags & ~EFF_PLAYING) | EFF_STOPPING);
				put(fxs, t, FX_STOP, SFxStop{ f.id, chance(0.5) });
			}
			if (chance(0.3)) {
				random_matrix(f.m);
				for (int i = 0; i < 3; ++i) f.vel[i] = between(-1.f, 1.f);
				SFxParent v = SFxParent();
				v.fx = f.id;
				memcpy(v.matrix, f.m, sizeof v.matrix);
				memcpy(v.velocity, f.vel, sizeof v.velocity);
				f.flags = (uint8_t)(chance(0.5) ? f.flags | EFF_PARENT_XFORM : f.flags & ~EFF_PARENT_XFORM);
				v.flags = f.flags & EFF_PARENT_XFORM ? EPF_XFORM : 0;
				put(fxs, t, FX_PARENT, v);
			}
			++it;
		}
		if (chance(0.25)) {
			SFxWallmark v = SFxWallmark();
			v.texture = DICT_TEXTURE0 + below(10);
			for (int i = 0; i < 3; ++i) v.point[i] = between(-100.f, 100.f);
			v.size = between(0.05f, 0.5f);
			v.triangle = rng();
			put(fxs, t, FX_WALLMARK, v);
			wallmarks.push_back(std::make_pair(t, epoch));
		}
		for (auto it = bullets.begin(); it != bullets.end();) {
			if (it->end_t <= t) {
				SFxBulletEnd v = SFxBulletEnd();
				v.bullet = it->id;
				for (int i = 0; i < 3; ++i) v.position[i] = between(-100.f, 100.f);
				put(fxs, t, FX_BULLETEND, v);
				bullet_life[it->id].t1 = t;
				it = bullets.erase(it);
			}
			else
				++it;
		}
		if (chance(0.1)) {
			SFxBullet v = SFxBullet();
			v.bullet = next_bullet++;
			for (int i = 0; i < 3; ++i) v.position[i] = between(-100.f, 100.f), v.direction[i] = between(-1.f, 1.f);
			v.speed = between(100.f, 900.f);
			v.flags = (uint8_t)below(2);
			v.colour = (uint8_t)below(4);
			put(fxs, t, FX_BULLET, v);
			bullets.push_back(GBullet{ v.bullet, t + 200000 + kTickUs * below(40) });
			bullet_life[v.bullet] = TLife{ t, kInf };
		}

		// Voices
		if (voice.size() < 30 && chance(0.05)) {
			GVoice v = GVoice();
			v.id = next_voice++;
			v.sound = DICT_SOUND0 + below(20);
			v.flags = (uint8_t)below(32);
			v.offset_ms = below(1000);
			v.offset_t = t;
			for (int i = 0; i < 3; ++i) v.pos[i] = between(-100.f, 100.f);
			v.volume = between(0.f, 2.f);
			v.frequency = between(0.5f, 2.f);
			v.min_d = 1.f;
			v.max_d = between(10.f, 100.f);
			v.occl = (uint8_t)below(256);
			if (!pup.empty() && chance(0.5)) {
				auto it = pup.begin();
				std::advance(it, below((uint32_t)pup.size()));
				v.puppet = it->first;
			}
			voice[v.id] = v;
			voice_life[v.id] = TLife{ t, kInf };
			SSndStart s = SSndStart();
			s.voice = v.id;
			s.sound = v.sound;
			s.flags = v.flags;
			s.offset_ms = v.offset_ms;
			memcpy(s.position, v.pos, sizeof s.position);
			s.volume = v.volume;
			s.frequency = v.frequency;
			s.min_distance = v.min_d;
			s.max_distance = v.max_d;
			s.occlusion = v.occl;
			s.puppet = v.puppet;
			put(snd, t, SND_START, s);
		}
		for (auto it = voice.begin(); it != voice.end();) {
			GVoice& v = it->second;
			if (chance(v.stopping ? 0.1 : 0.02)) {
				put(snd, t, SND_STOP, SSndStop{ v.id, chance(0.5) });
				voice_life[v.id].t1 = t;
				it = voice.erase(it);
				continue;
			}
			if (chance(0.2)) {
				SSndUpdate u = SSndUpdate();
				u.voice = v.id;
				u.mask = (uint8_t)(1 + below(15));
				if (u.mask & VUF_POSITION) for (int i = 0; i < 3; ++i) v.pos[i] = u.position[i] = between(-100.f, 100.f);
				if (u.mask & VUF_VOLUME) v.volume = u.volume = between(0.f, 2.f);
				if (u.mask & VUF_FREQUENCY) v.frequency = u.frequency = between(0.5f, 2.f);
				if (u.mask & VUF_OCCLUSION) v.occl = u.occlusion = (uint8_t)below(256);
				put(snd, t, SND_UPDATE, u);
			}
			if (chance(0.01)) {
				v.offset_ms = below(5000);
				v.offset_t = t;
				put(snd, t, SND_REWIND, SSndRewind{ v.id, v.offset_ms });
			}
			if (!v.stopping && chance(0.01)) {
				v.stopping = true;
				put(snd, t, SND_STOPPING, SSndStopping{ v.id });
			}
			++it;
		}
		if (chance(0.01)) {
			globals = SSndGlobals{ between(0.f, 1.f), between(0.f, 1.f), between(0.f, 1.f), between(0.f, 1.f), chance(0.2) };
			have_globals = true;
			put(snd, t, SND_GLOBALS, globals);
		}

		// Camera: HUD and post-process. Groups 8 and 9 have no rendered frame (the window was not active).
		if (chance(0.05)) {
			for (int i = 0; i < 16; ++i) pp.value[i] = between(-1.f, 1.f);
			have_pp = true;
			put(cam, t, CAM_PP, pp);
		}
		if (chance(0.01) || !have_hudset) {
			hudset = SCamHudSet();
			hudset.flags = (uint8_t)below(4);
			hudset.section = DICT_SECTION0 + below(20);
			hudset.visual = DICT_VISUAL0 + below(20);
			hudset.bone_mask = ((uint64_t)rng() << 32) | rng();
			hudset.hud_fov = between(0.3f, 1.f);
			have_hudset = true;
			put(cam, t, CAM_HUDSET, hudset);
		}
		if (group != 8 && group != 9) {
			hudx = SCamHudX();
			for (int i = 0; i < 3; ++i) hudx.position[i] = (int16_t)(below(2001) - 1000);
			hudx.rotation = random_q(20);
			have_hudx = true;
			put(cam, t, CAM_HUDX, hudx);
		}
		if (!have_hudb) {
			add_blend(hud_bl);
			hud_u = G(t);
			have_hudb = true;
			put(cam, t, CAM_HUDB, list_of(hud_bl, 0, 0));
		}
		else if (chance(0.5)) {
			const int64_t u = G(t) - 1000 * (int64_t)below(11);
			step(hud_bl, u - hud_u, false);
			hud_u = u;
			const int32_t age = (int32_t)((G(t) - u) / 1000);
			if (hud_bl.empty() || chance(0.1)) {
				add_blend(hud_bl);
				put(cam, t, CAM_HUDB, list_of(hud_bl, age, 0));
			}
			else
				put(cam, t, CAM_HUDT, SBlendTick{ age, 0, 0, nullptr });
		}
	}

	void run()
	{
		make_frames(kGroups * kGroupUs + kGroupUs);
		for (uint32_t gi = 0; gi < kGroups; ++gi) {
			const uint64_t T = gi * kGroupUs;
			const uint32_t epoch = gi >= kEpochGroup ? 1 : 0;
			const bool key = gi < kEpochGroup ? gi % 4 == 0 : (gi - kEpochGroup) % 4 == 0;
			if (gi == kEpochGroup) reset_world(T);
			SStream w[2], env, fxs, snd, cam;
			xbase[0].clear();
			xbase[1].clear();
			if (key) write_key(w[0], env, fxs, snd, cam, T);
			for (uint32_t k = 0; k < kGroupUs / kTickUs; ++k) {
				const uint64_t t = T + 10000 + k * kTickUs;
				tick(&w[(t % kGroupUs) >= kGroupUs / 2 ? 1 : 0], env, fxs, snd, cam, t, gi, epoch);
			}
			TGroup g = TGroup();
			g.g.t_us = T;
			g.g.epoch = epoch;
			g.g.flags = key ? IGF_KEY : 0;
			struct { SStream* s; uint8_t type; uint16_t bit; } list[] = {
				{ &cam, BT_CAM, IGS_CAM }, { &w[0], BT_WORLD, IGS_WORLD }, { &w[1], BT_WORLD, IGS_WORLD },
				{ &env, BT_ENV, IGS_ENV }, { &fxs, BT_FX, IGS_FX }, { &snd, BT_SND, IGS_SND } };
			for (auto& e : list) {
				if (!e.s->count) continue;
				TBlock b = TBlock();
				b.h.type = e.type;
				b.h.version = 1;
				b.h.flags = (uint8_t)(key ? (e.s == &w[1] ? BF_CONT : BF_KEY) : 0);
				b.h.t_us = e.s->t0;
				b.raw = e.s->bytes();
				g.blocks.push_back(b);
				g.g.streams |= e.bit;
			}
			g.g.blocks = (uint32_t)g.blocks.size();
			src.groups.push_back(g);
		}
		const uint64_t end = kGroups * kGroupUs;
		for (auto& m : { &pup_life, &light_life, &fx_life, &voice_life, &bullet_life })
			for (auto& e : *m)
				if (e.second.t1 == kInf) e.second.t1 = end;
	}
};

// ---------------------------------------------------------------------------------------------
// Checks
// ---------------------------------------------------------------------------------------------

static std::vector<uint64_t> random_times(std::mt19937& rng, uint32_t n, uint64_t end)
{
	std::vector<uint64_t> t;
	for (uint32_t i = 0; i < n; ++i) t.push_back(((uint64_t)rng() << 16 ^ rng()) % end);
	return t;
}

// Hash at t through a cache; 0 with the low bit set when there is no interval.
static uint64_t hash_at(CIntervalCache& cache, TSource& src, uint64_t t)
{
	const SSrmInterval* iv = nullptr;
	const uint32_t r = cache.At(src, t, &iv);
	if (r == IV_NONE || !iv) return 1;
	return SceneHash(*iv, t, src.GlobalUs(t)) & ~1ull;
}

// The hash at the times for forward play, reverse play, a random order and direct seeks (a new cache each).
static void order_independence(TSource& src, const std::vector<uint64_t>& times, uint32_t budget, const std::string& what,
	uint32_t* forward_decodes = nullptr)
{
	std::vector<uint64_t> sorted = times;
	std::sort(sorted.begin(), sorted.end());
	std::map<uint64_t, uint64_t> direct;
	for (uint64_t t : sorted) {
		CIntervalCache c(budget);
		direct[t] = hash_at(c, src, t);
	}
	CIntervalCache fwd(budget), rev(budget), rnd(budget);
	uint32_t bad_f = 0, bad_r = 0, bad_x = 0;
	for (uint64_t t : sorted) bad_f += hash_at(fwd, src, t) != direct[t];
	for (size_t i = sorted.size(); i-- > 0;) bad_r += hash_at(rev, src, sorted[i]) != direct[sorted[i]];
	for (uint64_t t : times) bad_x += hash_at(rnd, src, t) != direct[t];
	// The same cache again, played forward after the random order: nothing of the order before may stick.
	for (uint64_t t : sorted) bad_x += hash_at(rnd, src, t) != direct[t];
	check(bad_f == 0, what + ": forward differs at " + num(bad_f) + " times");
	check(bad_r == 0, what + ": reverse differs at " + num(bad_r) + " times");
	check(bad_x == 0, what + ": random order differs at " + num(bad_x) + " times");
	if (forward_decodes) *forward_decodes = fwd.Decodes();
}

static const SSrmInterval* interval_at(CIntervalCache& c, TSource& src, uint64_t t)
{
	const SSrmInterval* iv = nullptr;
	return c.At(src, t, &iv) == IV_OK ? iv : nullptr;
}

static std::set<uint32_t> truth_live(const std::map<uint32_t, TLife>& life, uint64_t t)
{
	std::set<uint32_t> s;
	for (auto& e : life)
		if (e.second.t0 <= t && t < e.second.t1) s.insert(e.first);
	return s;
}

static void test_show()
{
	SGen gen;
	gen.run();
	TSource& src = gen.src;
	const uint64_t end = kGroups * kGroupUs;
	printf("synthetic take: %u groups, %u puppets, %u x samples, %u blend records, %u wallmarks, %u bullets, %u voices\n",
		(unsigned)src.groups.size(), gen.next_pup - 1, (unsigned)gen.xs.size(), (unsigned)gen.blends.size(),
		(unsigned)gen.wallmarks.size(), gen.next_bullet - 1, gen.next_voice - 1);

	std::mt19937 rng(777);
	std::vector<uint64_t> times = random_times(rng, 200, end);
	uint32_t decodes = 0;
	order_independence(src, times, kIntervalMemory, "take", &decodes);
	// Key groups at 0, 4, 8, 12, 16, 17, 21, 25, 29 s: forward play decodes each interval once.
	std::set<uint32_t> touched;
	for (uint64_t t : times) {
		const uint32_t s = (uint32_t)(t / kGroupUs);
		touched.insert(s < kEpochGroup ? s / 4 : 5 + (s - kEpochGroup) / 4);
	}
	check(decodes == touched.size(), "forward decodes " + num(decodes) + " for " + num(touched.size()) + " intervals");

	// Measurements (printed, not checked): decoding of every interval and the hash.
	{
		const auto c0 = std::chrono::steady_clock::now();
		uint32_t n = 0;
		for (uint32_t g = 0; g < src.groups.size(); ++g)
			if (src.groups[g].g.flags & IGF_KEY) {
				CReaderInterval r;
				n += r.Decode(src, g) == IV_OK;
			}
		const auto c1 = std::chrono::steady_clock::now();
		// Forward play inside one interval: the cache decodes nothing.
		std::vector<uint64_t> play;
		for (uint64_t t = 4000000; t < 8000000; t += 20000) play.push_back(t);
		CIntervalCache warm;
		uint64_t sink = 0;
		for (uint64_t t : play) sink ^= hash_at(warm, src, t);
		const auto c2 = std::chrono::steady_clock::now();
		for (uint64_t t : play) sink ^= hash_at(warm, src, t);
		const auto c3 = std::chrono::steady_clock::now();
		const double ms_decode = std::chrono::duration<double, std::milli>(c1 - c0).count() / (n ? n : 1);
		const double us_hash = std::chrono::duration<double, std::micro>(c3 - c2).count() / play.size();
		CReaderInterval r;
		r.Decode(src, 4);
		const SSrmInterval& v = r.View();
		printf("decode %.2f ms per interval (%u); hash %.1f us per time (warm cache, sink %u); interval 4-8 s: %u puppets, "
			"%u x, %u blend states, %u blends, %u voice events, %u wallmarks\n", ms_decode, n, us_hash, (unsigned)(sink & 1),
			v.puppets, v.xs, v.blend_states, v.blend_count, v.voice_events, v.wallmarks);
	}

	// Interval bounds and contents against the generator.
	CIntervalCache cache;
	const SSrmInterval* iv = interval_at(cache, src, 5500000);
	if (check(iv != nullptr, "interval at 5.5 s")) {
		check(iv->t0_us == 4000000 && iv->t1_us == 8000000 && iv->epoch == 0, "interval 4 to 8 s");
		check(iv->refused == 0 && iv->truncated == 0, "clean interval: refused " + num(iv->refused));
		bool rising = true;
		for (uint32_t i = 1; i < iv->puppets; ++i) rising &= iv->puppet[i - 1].id < iv->puppet[i].id;
		check(rising, "puppets in rising id order");
		bool ticks = iv->ticks > 100 && iv->tick_us[0] < iv->t0_us && iv->tick_us[1] > iv->t0_us && iv->tick_us[iv->ticks - 2] < iv->t1_us && iv->tick_us[iv->ticks - 1] >= iv->t1_us;
		for (uint32_t i = 1; i < iv->ticks; ++i) ticks &= iv->tick_us[i - 1] < iv->tick_us[i];
		for (uint32_t i = 0; i < iv->xs; ++i) ticks &= std::binary_search(iv->tick_us, iv->tick_us + iv->ticks, iv->x[i].t_us);
		check(ticks, "the stamps of the world ticks, with one before and one after the interval; every X stands at one: " + num(iv->ticks));
	}
	iv = interval_at(cache, src, 16500000);
	if (check(iv != nullptr, "interval at 16.5 s")) check(iv->t0_us == 16000000 && iv->t1_us == 17000000, "short interval before the epoch");
	iv = interval_at(cache, src, 30000000);
	if (check(iv != nullptr, "interval at 30 s")) check(iv->t0_us == 29000000 && iv->t1_us == kInf && iv->epoch == 1, "last interval");

	// Live sets of every kind at the random times.
	uint32_t bad_live = 0, bad_wall = 0;
	for (uint64_t t : times) {
		iv = interval_at(cache, src, t);
		if (!iv) { ++bad_live; continue; }
		std::set<uint32_t> p, l, f, v, b;
		for (uint32_t i = 0; i < iv->puppets; ++i) if (Live(iv->puppet[i].t0_us, iv->puppet[i].t1_us, t)) p.insert(iv->puppet[i].id);
		for (uint32_t i = 0; i < iv->lights; ++i) if (Live(iv->light[i].t0_us, iv->light[i].t1_us, t)) l.insert(iv->light[i].id);
		for (uint32_t i = 0; i < iv->effects; ++i) if (Live(iv->effect[i].t0_us, iv->effect[i].t1_us, t)) f.insert(iv->effect[i].id);
		for (uint32_t i = 0; i < iv->voices; ++i) if (Live(iv->voice[i].t0_us, iv->voice[i].t1_us, t)) v.insert(iv->voice[i].id);
		float pos[3];
		for (uint32_t i = 0; i < iv->bullets; ++i) if (BulletAt(iv->bullet[i], t, pos)) b.insert(iv->bullet[i].id);
		const bool ok = p == truth_live(gen.pup_life, t) && l == truth_live(gen.light_life, t) &&
			f == truth_live(gen.fx_life, t) && v == truth_live(gen.voice_life, t) && b == truth_live(gen.bullet_life, t);
		if (!ok && bad_live < 3)
			printf("  live sets at %llu: puppets %u/%u lights %u/%u fx %u/%u voices %u/%u bullets %u/%u\n",
				(unsigned long long)t, (unsigned)p.size(), (unsigned)truth_live(gen.pup_life, t).size(), (unsigned)l.size(),
				(unsigned)truth_live(gen.light_life, t).size(), (unsigned)f.size(), (unsigned)truth_live(gen.fx_life, t).size(),
				(unsigned)v.size(), (unsigned)truth_live(gen.voice_life, t).size(), (unsigned)b.size(),
				(unsigned)truth_live(gen.bullet_life, t).size());
		bad_live += !ok;
		uint32_t idx[kWallmarksShown];
		const uint32_t n = WallmarksAt(*iv, t, idx, kWallmarksShown);
		uint32_t want = 0;
		const uint32_t ep = t >= kEpochGroup * kGroupUs ? 1 : 0;
		for (auto& w : gen.wallmarks) want += w.second == ep && w.first <= t && w.first + kWallmarkReachUs > t;
		want = std::min<uint32_t>(want, kWallmarksShown);
		bad_wall += n != want;
	}
	check(bad_live == 0, "live sets equal the generator's at all times (bad " + num(bad_live) + ")");
	check(bad_wall == 0, "wallmarks equal the generator's at all times (bad " + num(bad_wall) + ")");

	// Every X sample: the move at its time is the recorded value.
	uint32_t bad_x = 0, tested_x = 0;
	for (size_t k = 0; k < gen.xs.size(); k += 7) {
		const SXTruth& x = gen.xs[k];
		if (x.t % kGroupUs == 0) continue;		// repeated by a key group: the puppet is under way there (test_key_border)
		iv = interval_at(cache, src, x.t);
		if (!iv) { ++bad_x; continue; }
		const SSrmPuppetTrack* p = nullptr;
		for (uint32_t i = 0; i < iv->puppets; ++i) if (iv->puppet[i].id == x.id) p = &iv->puppet[i];
		float pos[3], rot[4], want_rot[4];
		QuatUnpack(x.rot, 15, want_rot);
		bool ok = p && MoveAt(iv->x + p->x_first, p->x_count, x.t, pos, rot);
		for (int i = 0; ok && i < 3; ++i) ok = pos[i] == (float)x.pos[i] * 0.001f;
		for (int i = 0; ok && i < 4; ++i) ok = rot[i] == want_rot[i];
		bad_x += !ok;
		++tested_x;
	}
	check(bad_x == 0, "X at its sample time equals the record (" + num(bad_x) + " of " + num(tested_x) + " bad)");

	// Every blend record: the blends at its engine time are the recorder's mirror.
	uint32_t bad_b = 0;
	for (const SBlendTruth& b : gen.blends) {
		iv = interval_at(cache, src, b.t);
		const SSrmPuppetTrack* p = nullptr;
		for (uint32_t i = 0; iv && i < iv->puppets; ++i) if (iv->puppet[i].id == b.id) p = &iv->puppet[i];
		SBlendState out[kMaxBlends];
		const uint32_t n = p ? BlendsAt(*iv, p->blend_first, p->blend_count, b.u, out) : 0;
		bool ok = p && n == b.bl.size();
		for (uint32_t i = 0; ok && i < n; ++i)
			ok = out[i].slot == b.bl[i].slot && out[i].time_current == b.bl[i].time_current &&
				out[i].amount == b.bl[i].amount && out[i].state == b.bl[i].state;
		if (!ok && bad_b < 3)
			printf("  blends of %u at %llu: %u of %u\n", b.id, (unsigned long long)b.t, n, (unsigned)b.bl.size());
		bad_b += !ok;
	}
	check(bad_b == 0, "blends at every record equal the mirror (" + num(bad_b) + " of " + num(gen.blends.size()) + " bad)");

	// Between two records a blend never runs ahead of the next one: at the middle of a TICK gap it lies between.
	// The HUD: a key group without a rendered frame keeps its carried HUDX; one with frames drops it.
	iv = interval_at(cache, src, 8500000);
	if (check(iv != nullptr, "interval at 8.5 s")) {
		bool found = false;
		for (uint32_t i = 0; i < iv->hud_xs; ++i) found |= iv->hud_x[i].t_us == 8000000;
		check(found, "carried HUDX of a key group without frames is the state");
		float pos[3], rot[4];
		check(MoveAt(iv->hud_x, iv->hud_xs, 8000000, pos, rot), "HUD move at 8 s");
		const SXTruth* c = nullptr;
		for (const SXTruth& h : gen.hud_carried) if (h.t == 8000000) c = &h;
		if (check(c != nullptr, "generator wrote the carried HUDX"))
			check(pos[0] == (float)c->pos[0] * 0.0001f && pos[2] == (float)c->pos[2] * 0.0001f, "HUD position of the carried record");
	}
	iv = interval_at(cache, src, 4500000);
	if (check(iv != nullptr, "interval at 4.5 s")) {
		bool found = false;
		for (uint32_t i = 0; i < iv->hud_xs; ++i) found |= iv->hud_x[i].t_us == 4000000;
		check(!found, "carried HUDX beside rendered frames is dropped");
	}

	// Across the boundary: the last X of the interval interpolates towards the first X behind the key group's section.
	iv = interval_at(cache, src, 7995000);
	if (check(iv != nullptr, "interval at 7.995 s")) {
		uint32_t after = 0;
		for (uint32_t i = 0; i < iv->puppets; ++i) {
			const SSrmPuppetTrack& p = iv->puppet[i];
			if (p.x_count && p.t1_us == kInf) after += iv->x[p.x_first + p.x_count - 1].t_us > iv->t1_us;
		}
		check(after > 0, "tracks hold the first sample of the next key group (" + num(after) + ")");
	}
	iv = interval_at(cache, src, 16900000);
	if (check(iv != nullptr, "interval at 16.9 s")) {
		uint32_t after = 0;
		for (uint32_t i = 0; i < iv->xs; ++i) after += iv->x[i].t_us >= iv->t1_us;
		check(after == 0, "no sample is taken across an epoch");
	}

	// Between two blend records of one interval: the blend clock rule of E.6a (SrmBlend.h BlendsBetween) on the
	// recorder's two states, at the middle of their engine times.
	uint32_t bad_mid = 0, tested_mid = 0;
	for (size_t k = 0; k + 1 < gen.blends.size(); ++k) {
		const SBlendTruth& a = gen.blends[k];
		const SBlendTruth* b = nullptr;
		for (size_t j = k + 1; j < gen.blends.size() && !b; ++j)
			if (gen.blends[j].id == a.id) b = &gen.blends[j];
		if (!b || b->u <= a.u) continue;
		iv = interval_at(cache, src, a.t);
		if (!iv || !Live(iv->t0_us, iv->t1_us, b->t)) continue;
		const SSrmPuppetTrack* p = nullptr;
		for (uint32_t i = 0; i < iv->puppets; ++i) if (iv->puppet[i].id == a.id) p = &iv->puppet[i];
		if (!p) { ++bad_mid; continue; }
		const int64_t e = a.u + (b->u - a.u) / 2;
		SBlendState want[kMaxBlends];
		const uint32_t wants = (uint32_t)BlendsBetween(a.bl.data(), (int)a.bl.size(), b->bl.data(), (int)b->bl.size(),
			e - a.u, b->u - a.u, want, kMaxBlends);
		SBlendState out[kMaxBlends];
		const uint32_t n = BlendsAt(*iv, p->blend_first, p->blend_count, e, out);
		bool ok = n == wants;
		for (uint32_t i = 0; ok && i < n; ++i)
			ok = out[i].slot == want[i].slot && out[i].time_current == want[i].time_current && out[i].amount == want[i].amount;
		bad_mid += !ok;
		++tested_mid;
	}
	check(tested_mid > 1000 && bad_mid == 0, "blends between records (" + num(bad_mid) + " of " + num(tested_mid) + " bad)");

	// The hash sees every part of the scene: a change of any array changes it at some time of the interval 4 to 8 s
	// (every 50 ms), where that part is shown.
	const uint64_t ts = 5500000;
	iv = interval_at(cache, src, ts);
	if (check(iv != nullptr, "interval for the hash coverage")) {
		const int64_t e = src.GlobalUs(ts);
		const uint64_t h0 = SceneHash(*iv, ts, e);
		check(SceneHash(*iv, ts, e + 30000) != h0, "hash depends on the engine time (blends)");
		int parts = 0, seen = 0;
		// Each part by hand: point the copy of the interval at changed data.
		auto differs = [&](const SSrmInterval& v, const char* what) {
			++parts;
			bool d = false;
			for (uint64_t t = 4000000; t < 8000000 && !d; t += 50000)
				d = SceneHash(v, t, src.GlobalUs(t)) != SceneHash(*iv, t, src.GlobalUs(t));
			seen += d;
			check(d, std::string("hash covers ") + what);
		};
		{ std::vector<SSrmXSample> c(iv->x, iv->x + iv->xs); for (auto& x : c) x.pos[0] += 1.f; SSrmInterval v = *iv; v.x = c.data(); differs(v, "puppet moves"); }
		for (int hud = 0; hud < 2; ++hud) {
			// The puppets' states come first, the HUD's from hud_blend_first on; each changes only its own blends.
			std::vector<SBlendState> c(iv->blends, iv->blends + iv->blend_count);
			const uint32_t s0 = hud ? iv->hud_blend_first : 0, s1 = hud ? iv->blend_states : iv->hud_blend_first;
			for (uint32_t s = s0; s < s1; ++s)
				for (uint32_t k = 0; k < iv->blend_state[s].count; ++k) c[iv->blend_state[s].first + k].motion ^= 1;
			SSrmInterval v = *iv;
			v.blends = c.data();
			differs(v, hud ? "HUD blends" : "puppet blends");
		}
		{ std::vector<SSrmBone> c(iv->bones, iv->bones + iv->bone_count); for (auto& x : c) x.pos[1] += 1.f; SSrmInterval v = *iv; v.bones = c.data(); differs(v, "physics bones"); }
		{ std::vector<uint64_t> c(iv->mask, iv->mask + iv->masks); for (auto& x : c) x ^= 2; SSrmInterval v = *iv; v.mask = c.data(); differs(v, "masks"); }
		{ std::vector<SSrmPose> c(iv->pose, iv->pose + iv->poses); for (auto& x : c) x.root_bone ^= 1; SSrmInterval v = *iv; v.pose = c.data(); differs(v, "poses"); }
		{ std::vector<SSrmSpin> c(iv->spins, iv->spins + iv->spin_count); for (auto& x : c) x.side ^= 1; SSrmInterval v = *iv; v.spins = c.data(); differs(v, "spins"); }
		{ std::vector<SAttachment> c(iv->attach, iv->attach + iv->attaches); for (auto& x : c) x.parent ^= 1; SSrmInterval v = *iv; v.attach = c.data(); differs(v, "attachments"); }
		{ std::vector<SSrmLightSample> c(iv->light_sample, iv->light_sample + iv->light_samples); for (auto& x : c) x.colour[1] += 1.f; SSrmInterval v = *iv; v.light_sample = c.data(); differs(v, "lights"); }
		{ std::vector<SSrmParent> c(iv->parent, iv->parent + iv->parents); for (auto& x : c) x.matrix[9] += 1.f; SSrmInterval v = *iv; v.parent = c.data(); differs(v, "effect parents"); }
		{ std::vector<SSrmParent> c(iv->parent, iv->parent + iv->parents); for (auto& x : c) x.flags ^= EPF_XFORM; SSrmInterval v = *iv; v.parent = c.data(); differs(v, "effect parent flags"); }
		{ std::vector<SSrmEffectEvent> c(iv->effect_event, iv->effect_event + iv->effect_events); for (auto& x : c) if (x.kind == FX_PLAY) x.kind = FX_STOP; SSrmInterval v = *iv; v.effect_event = c.data(); differs(v, "effect events"); }
		{ std::vector<SSrmBullet> c(iv->bullet, iv->bullet + iv->bullets); for (auto& x : c) x.speed += 1.f; SSrmInterval v = *iv; v.bullet = c.data(); differs(v, "bullets"); }
		{ std::vector<SSrmWallmark> c(iv->wallmark, iv->wallmark + iv->wallmarks); for (auto& x : c) x.size += 1.f; SSrmInterval v = *iv; v.wallmark = c.data(); differs(v, "wallmarks"); }
		{ std::vector<SSrmVoiceEvent> c(iv->voice_event, iv->voice_event + iv->voice_events); for (auto& x : c) x.volume += 1.f; SSrmInterval v = *iv; v.voice_event = c.data(); differs(v, "voices"); }
		{ std::vector<SSrmHudSet> c(iv->hud_set, iv->hud_set + iv->hud_sets); for (auto& x : c) x.hud_fov += 1.f; SSrmInterval v = *iv; v.hud_set = c.data(); differs(v, "HUD set"); }
		{ std::vector<SSrmXSample> c(iv->hud_x, iv->hud_x + iv->hud_xs); for (auto& x : c) x.pos[2] += 1.f; SSrmInterval v = *iv; v.hud_x = c.data(); differs(v, "HUD move"); }
		{ std::vector<SSrmPpSample> c(iv->pp, iv->pp + iv->pps); for (auto& x : c) x.value[5] += 1.f; SSrmInterval v = *iv; v.pp = c.data(); differs(v, "post-process"); }
		{ std::vector<SSrmWeather> c(iv->weather, iv->weather + iv->weathers); for (auto& x : c) x.wind += 1.f; SSrmInterval v = *iv; v.weather = c.data(); differs(v, "weather"); }
		check(parts == seen, "hash coverage " + num(seen) + " of " + num(parts));
	}
}

// Wallmarks of the last 300 s come from groups long before the key group, newest 200 (G.6). A take of 600 s with
// a key group every 50 s and wallmarks only.
// Twelve groups of 50 s with FX wallmarks, key groups every 100 s. 'bullets_in_2': bullets with their ends at the start
// of group 2, before its wallmarks (they make the interval of key group 2 large).
static TSource wallmark_source(std::vector<uint64_t>& marks, uint32_t bullets_in_2 = 0)
{
	TSource src;
	src.kinds.assign(DICT_END, 0);
	for (uint32_t i = DICT_TEXTURE0; i < DICT_PARTICLE0; ++i) src.kinds[i] = DK_TEXTURE;
	const uint64_t step = 50000000;
	for (uint32_t gi = 0; gi < 12; ++gi) {
		SStream fxs;
		if (gi == 2)
			for (uint32_t k = 0; k < bullets_in_2; ++k) {
				SFxBullet v = SFxBullet();
				v.bullet = 1 + k;
				v.direction[0] = 1.f;
				v.speed = 700.f;
				put(fxs, gi * step + 1 + 2 * k, FX_BULLET, v);
				SFxBulletEnd e = SFxBulletEnd();
				e.bullet = 1 + k;
				put(fxs, gi * step + 2 + 2 * k, FX_BULLETEND, e);
			}
		const uint32_t count = gi == 3 ? 150 : 20;		// group 3 alone passes the 200 when it is in reach
		for (uint32_t k = 0; k < count; ++k) {
			const uint64_t t = gi * step + 1000 + (gi == 2 ? 2 * bullets_in_2 : 0) + k * (step / 200);
			SFxWallmark v = SFxWallmark();
			v.texture = DICT_TEXTURE0;
			v.size = 0.1f;
			v.triangle = (uint32_t)k;
			put(fxs, t, FX_WALLMARK, v);
			marks.push_back(t);
		}
		TGroup g = TGroup();
		g.g.t_us = gi * step;
		g.g.flags = (gi % 2 == 0) ? IGF_KEY : 0;		// key groups every 100 s
		g.g.streams = IGS_FX;
		TBlock b = TBlock();
		b.h.type = BT_FX;
		b.h.version = 1;
		b.h.t_us = fxs.t0;
		b.raw = fxs.bytes();
		g.blocks.push_back(b);
		g.g.blocks = 1;
		src.groups.push_back(g);
	}
	return src;
}

// Forward play against direct seeks at every 'every' us up to 'end', with a budget: the times that differ.
static uint32_t forward_differs(TSource& src, uint64_t end, uint64_t every, uint32_t budget = kIntervalMemory)
{
	CIntervalCache fwd(budget);
	uint32_t differ = 0;
	for (uint64_t t = 0; t < end; t += every) {
		CIntervalCache one(budget);
		differ += hash_at(fwd, src, t) != hash_at(one, src, t);
	}
	return differ;
}

static void test_wallmark_reach()
{
	std::mt19937 rng(5);
	std::vector<uint64_t> marks;
	const uint64_t step = 50000000;
	TSource src = wallmark_source(marks);
	CIntervalCache c;
	uint32_t bad = 0, capped = 0;
	for (int i = 0; i < 300; ++i) {
		const uint64_t t = ((uint64_t)rng() * 1000 + rng()) % (12 * step);
		const SSrmInterval* iv = nullptr;
		if (c.At(src, t, &iv) != IV_OK || !iv) { ++bad; continue; }
		uint32_t idx[kWallmarksShown];
		const uint32_t n = WallmarksAt(*iv, t, idx, kWallmarksShown);
		std::vector<uint64_t> want;
		for (uint64_t m : marks) if (m <= t && m + kWallmarkReachUs > t) want.push_back(m);
		if (want.size() > kWallmarksShown) {
			want.erase(want.begin(), want.end() - kWallmarksShown);
			++capped;
		}
		bool ok = n == want.size();
		for (uint32_t k = 0; ok && k < n; ++k) ok = iv->wallmark[idx[k]].t_us == want[k];
		bad += !ok;
	}
	check(bad == 0, "wallmarks of the last 300 s across key groups (" + num(bad) + " bad)");
	check(capped > 10, "the newest 200 are kept (" + num(capped) + " capped times)");

	// Forward play takes the wallmarks of the interval before (C4). Here an interval is longer than the bullet reach,
	// so the interval before read some of the groups in its own range: where its FX stream was lost there, its
	// wallmarks are not those of the history, and forward play must read the history itself. Group 2 gets a first FX
	// block that cannot be read: the history skips it and reads the second; the interval 100 to 200 s loses FX there.
	TSource dmg = src;
	TBlock lost = dmg.groups[2].blocks[0];
	lost.unreadable = true;
	dmg.groups[2].blocks.insert(dmg.groups[2].blocks.begin(), lost);
	dmg.groups[2].g.blocks = 2;
	for (TSource* s : { &src, &dmg }) {
		const uint32_t differ = forward_differs(*s, 12 * step, step / 10);
		check(differ == 0, std::string("forward play equals direct seeks") + (s == &dmg ? " with a lost FX block" : "") +
			" (" + num(differ) + " differ)");
	}

	// Fix round 2 (F1). A group without IGS_FX whose FX block the interval before read in its own range: the history
	// does not read it, so forward play must not take its wallmarks either. Key group 2 (100 s) is in the range of the
	// interval 100 to 200 s and in the wallmark reach of the next one.
	{
		TSource nofx = src;
		nofx.groups[2].g.streams &= ~IGS_FX;
		const uint32_t differ = forward_differs(nofx, 12 * step, step / 10);
		check(differ == 0, "forward play equals direct seeks with an FX block in a group without IGS_FX (" + num(differ) + " differ)");
		const SSrmInterval* iv = nullptr;
		CIntervalCache one;
		uint32_t in2 = 0;
		if (one.At(nofx, 2 * step + 1, &iv) == IV_OK && iv)
			for (uint32_t i = 0; i < iv->wallmarks; ++i) in2 += iv->wallmark[i].t_us >= 2 * step && iv->wallmark[i].t_us < 3 * step;
		check(in2 == 20, "the interval of the group reads its FX block (" + num(in2) + " wallmarks of group 2)");
	}
	// An interval before that its budget ended in a group before the bullet reach of the next one: 2000 bullets at the
	// start of group 2 make the interval 100 to 200 s pass a budget that the next one (which skips those bullets in its
	// history) keeps. Forward play must read the history itself.
	{
		std::vector<uint64_t> m2;
		TSource big = wallmark_source(m2, 2000);
		uint32_t budget = 0;
		for (uint32_t b = 16 * 1024; b <= 4u << 20 && !budget; b += 8 * 1024) {
			const SSrmInterval* iv = nullptr;
			CIntervalCache c2(b), c4(b);
			if (c2.At(big, 2 * step + 1, &iv) == IV_LIMIT && c4.At(big, 4 * step + 1, &iv) == IV_OK)
				budget = b;
		}
		if (check(budget != 0, "a budget that ends the interval before and not the next")) {
			const SSrmInterval* iv = nullptr;
			CIntervalCache c2(budget);
			c2.At(big, 2 * step + 1, &iv);
			bool group2 = false;
			if (iv) for (uint32_t i = 0; i < iv->wallmarks; ++i) group2 |= iv->wallmark[i].t_us >= 2 * step && iv->wallmark[i].t_us < 3 * step;
			check(iv && !group2, "the budget ends the interval before inside group 2, before its wallmarks");
			const uint32_t differ = forward_differs(big, 12 * step, step / 10, budget);
			check(differ == 0, "forward play equals direct seeks after an interval cut by its budget (" + num(differ) + " differ)");
		}
	}
}

static void test_cut_and_budget()
{
	SGen gen;
	gen.run();
	TSource& src = gen.src;
	std::mt19937 rng(4242);
	const uint64_t end = kGroups * kGroupUs;
	std::vector<uint64_t> times = random_times(rng, 200, end);

	src.cut = 25500000;
	order_independence(src, times, kIntervalMemory, "cut");
	CIntervalCache c;
	const SSrmInterval* iv = interval_at(c, src, 27000000);
	if (check(iv != nullptr, "interval after the cut")) {
		bool late = false;
		for (uint32_t i = 0; i < iv->puppets; ++i) late |= iv->puppet[i].t0_us > src.cut;
		for (uint32_t i = 0; i < iv->xs; ++i) late |= iv->x[i].t_us > src.cut;
		for (uint32_t i = 0; i < iv->voice_events; ++i) late |= iv->voice_event[i].t_us > src.cut;
		for (uint32_t i = 0; i < iv->wallmarks; ++i) late |= iv->wallmark[i].t_us > src.cut;
		check(!late, "no record after the cut is used");
	}
	src.cut = kInf;

	// A budget that ends every decoding early: the intervals are cut short the same way in any order.
	order_independence(src, times, 96 * 1024, "budget");
	CIntervalCache small(96 * 1024);
	const SSrmInterval* out = nullptr;
	check(small.At(src, 5000000, &out) == IV_LIMIT && out && out->truncated == 1, "small budget gives IV_LIMIT");

	// Before the first key group and without any key group: nothing.
	TSource none = src;
	none.groups[0].g.flags = 0;
	CIntervalCache n;
	check(n.At(none, 500000, &out) == IV_NONE, "no key group at or before t");
	check(n.At(none, 4500000, &out) == IV_OK, "the next key group starts an interval");
	TSource empty;
	check(n.At(empty, 0, &out) == IV_NONE, "empty source");
	CReaderInterval r;
	check(r.Decode(src, 1) == IV_NONE && !r.Valid(), "decode of a group that is not a key group");
}

// Damaged blocks: flipped bytes, cut payloads, unreadable blocks, unknown versions. Nothing crashes and the scene is
// still the same in any order of times.
static void test_damage()
{
	SGen gen;
	gen.run();
	std::mt19937 rng(99);
	const uint64_t end = kGroups * kGroupUs;
	uint32_t refused = 0;
	for (int run = 0; run < 60; ++run) {
		TSource src = gen.src;
		const uint32_t hits = 1 + (uint32_t)(rng() % 12);
		for (uint32_t k = 0; k < hits; ++k) {
			TGroup& g = src.groups[rng() % src.groups.size()];
			if (g.blocks.empty()) continue;
			TBlock& b = g.blocks[rng() % g.blocks.size()];
			switch (rng() % 7) {
			case 0: b.unreadable = true; break;
			case 6: b.head_unknown = true; break;
			case 1: if (!b.raw.empty()) b.raw.resize(rng() % b.raw.size()); break;
			case 2: b.h.version = 2; break;
			default:
				for (int f = 0; f < 4 && !b.raw.empty(); ++f) b.raw[rng() % b.raw.size()] ^= (uint8_t)(1 + rng() % 255);
			}
		}
		if (run % 10 == 0) src.kinds[1 + rng() % (DICT_END - 1)] = (uint8_t)(rng() % 14);
		std::vector<uint64_t> times = random_times(rng, 40, end);
		order_independence(src, times, kIntervalMemory, "damage run " + num(run));
		CIntervalCache c;
		for (uint64_t t = 0; t < end; t += kGroupUs) {
			const SSrmInterval* iv = nullptr;
			if (c.At(src, t, &iv) != IV_NONE && iv) {
				refused += iv->refused;
				// Every index of every track lies inside its array.
				bool inside = true;
				for (uint32_t i = 0; i < iv->puppets; ++i) {
					const SSrmPuppetTrack& p = iv->puppet[i];
					inside &= p.x_first + p.x_count <= iv->xs && p.blend_first + p.blend_count <= iv->blend_states &&
						p.bone_first + p.bone_count <= iv->bone_samples && p.event_first + p.event_count <= iv->events;
				}
				for (uint32_t i = 0; i < iv->blend_states; ++i)
					inside &= iv->blend_state[i].first + iv->blend_state[i].count <= iv->blend_count;
				check(inside, "indices inside their arrays");
			}
		}
	}
	check(refused > 0, "damage is counted (" + num(refused) + ")");
}

// ---------------------------------------------------------------------------------------------
// Fix round 1: hand-made takes
// ---------------------------------------------------------------------------------------------

// A group of a hand-made take: one block per stream given, empty streams as empty blocks.
static void add_group(TSource& src, uint64_t T, bool key, std::vector<std::pair<uint8_t, SStream*> > blocks,
	uint32_t epoch = 0)
{
	TGroup g = TGroup();
	g.g.t_us = T;
	g.g.epoch = epoch;
	g.g.flags = key ? IGF_KEY : 0;
	for (auto& e : blocks) {
		TBlock b = TBlock();
		b.h.type = e.first;
		b.h.version = 1;
		b.h.t_us = e.second->count ? e.second->t0 : T;
		b.raw = e.second->bytes();
		g.blocks.push_back(b);
		switch (e.first) {
		case BT_CAM: g.g.streams |= IGS_CAM; break;
		case BT_WORLD: g.g.streams |= IGS_WORLD; break;
		case BT_ENV: g.g.streams |= IGS_ENV; break;
		case BT_FX: g.g.streams |= IGS_FX; break;
		case BT_SND: g.g.streams |= IGS_SND; break;
		}
	}
	g.g.blocks = (uint32_t)g.blocks.size();
	src.groups.push_back(g);
}

// The next key repeats the old HUD, then a different HUD is captured at that very stamp. The carried pose
// and the old blend record cannot be borrowed by the new model (nor can its records affect the old one).
static void test_hud_key_switch()
{
	TSource src;
	init_kinds(src);
	const uint64_t T = 1000000;
	src.frames = { { 0, 0 }, { T - 100000, 900 }, { T, 1000 } };
	SCamHudSet h = { HUF_EXISTS | HUF_DRAWN, DICT_SECTION0, DICT_VISUAL0, 0, 0.45f };
	const float q[4] = { 0, 0, 0, 1 };
	SCamHudX x = { { 1000, 0, 0 }, QuatPack(q, 20), 0 };
	SBlendState blend = {};
	blend.state = BLC_FIXED;
	blend.flags = BLF_PLAYING;
	blend.motion = 11;
	blend.amount = blend.power = blend.speed = 1.f;
	blend.time_total = 10.f;
	SCamHudBlends list = { 0, 0, 1, &blend };
	SStream a, b;
	put(a, 0, CAM_HUDSET, h);
	put(a, T - 100000, CAM_HUDX, x);
	put(a, T - 100000, CAM_HUDB, list);
	add_group(src, 0, true, { { BT_CAM, &a } });
	put(b, T, CAM_HUDSET, h);
	x.flags = HXF_CARRIED;
	put(b, T, CAM_HUDX, x);
	list.age_ms = 100;
	put(b, T, CAM_HUDB, list);
	++h.visual;
	put(b, T, CAM_HUDSET, h);
	x.position[0] = 2000;
	x.flags = 0;
	put(b, T, CAM_HUDX, x);
	blend.motion = 22;
	list.age_ms = 0;
	put(b, T, CAM_HUDB, list);
	add_group(src, T, true, { { BT_CAM, &b } });
	CIntervalCache cache;
	const SSrmInterval* iv = interval_at(cache, src, T - 1);
	SBlendState out[kMaxBlends]; uint32_t count;
	float pos[3], rot[4];
	check(iv && HudBlendsAt(*iv, T - 1, T, out, count) && count == 1 && out[0].motion == 11,
		"hud: next key model cannot enter old blend range");
	check(iv && HudMoveAt(*iv, T - 1, pos, rot) && fabsf(pos[0] - .1f) < 1e-5f,
		"hud: next key model cannot enter old transform range");
	iv = interval_at(cache, src, T);
	check(iv && HudBlendsAt(*iv, T, T - 100000, out, count) && count == 1 && out[0].motion == 22,
		"hud: same-stamp carried blend excluded from new model");
	check(iv && HudMoveAt(*iv, T, pos, rot) && fabsf(pos[0] - .2f) < 1e-5f,
		"hud: same-stamp carried transform excluded from new model");

	// No more changes of weapon. The set at T is outside the next key's second of history.
	// Interpolate across that key from the real transform just before it.
	SStream c, d;
	put(c, 5 * T - 5000, CAM_HUDX, x);
	add_group(src, 3 * T, false, {});
	add_group(src, 4 * T, false, { { BT_CAM, &c } });
	put(d, 5 * T, CAM_HUDSET, h);
	x.flags = HXF_CARRIED;
	put(d, 5 * T, CAM_HUDX, x);
	x.flags = 0;
	x.position[0] = 2200;
	put(d, 5 * T + 5000, CAM_HUDX, x);
	add_group(src, 5 * T, true, { { BT_CAM, &d } });
	cache.Reset();
	iv = interval_at(cache, src, 5 * T);
	check(iv && HudMoveAt(*iv, 5 * T, pos, rot) && fabsf(pos[0] - .21f) < 1e-5f,
		"hud: motion across a key with no recent change of weapon");
}

static SWorldSpawn spawn_of(uint32_t id, uint32_t parent)
{
	SWorldSpawn v = SWorldSpawn();
	v.puppet = id;
	v.cls = PC_ITEM;
	v.visual = DICT_VISUAL0;
	v.section = DICT_SECTION0;
	if (parent) {
		v.attachment.parent = parent;
		v.attachment.mode = ATT_BONE;
	}
	return v;
}

// Links from a puppet to its root at t, over the parents its ATTACH events name and that are live.
static uint32_t links_at(const SSrmInterval& iv, uint64_t t, uint32_t id)
{
	uint32_t n = 0;
	for (uint32_t guard = 0; id && guard < 100; ++guard) {
		const SSrmPuppetTrack* p = nullptr;
		for (uint32_t i = 0; i < iv.puppets; ++i) if (iv.puppet[i].id == id && Live(iv.puppet[i].t0_us, iv.puppet[i].t1_us, t)) p = &iv.puppet[i];
		if (!p) break;
		const SSrmPuppetEvent* e = EventAt(iv, *p, SPE_ATTACH, t);
		id = e ? iv.attach[e->index].parent : 0;
		if (id) {
			bool live = false;
			for (uint32_t i = 0; i < iv.puppets; ++i) live |= iv.puppet[i].id == id && Live(iv.puppet[i].t0_us, iv.puppet[i].t1_us, t);
			if (!live) break;
			++n;
		}
	}
	return n;
}

// F1 of round 2 (probe A of the review): random SPAWN, ATTACH and DESPAWN of 12 ids against a model that counts the
// depth anew at every record, without kept counters. The decoder must refuse what the model refuses and show the
// parents the model has.
static void test_depth_model()
{
	enum { PN = 12, POPS = 60, RUNS = 20000 };
	struct SModel
	{
		bool known[PN + 1], live[PN + 1];
		uint32_t parent[PN + 1];
		uint32_t Above(uint32_t x) const
		{
			uint32_t n = 0;
			for (uint32_t id = parent[x]; id && live[id] && n < 20; id = parent[id]) ++n;
			return n;
		}
		uint32_t Below(uint32_t x, uint32_t guard = 0) const
		{
			uint32_t d = 0;
			if (guard > 20) return 99;
			for (uint32_t c = 1; c <= PN; ++c)
				if (live[c] && parent[c] == x) d = std::max(d, 1 + Below(c, guard + 1));
			return d;
		}
	};
	std::mt19937 rng(20261215);
	uint32_t bad = 0, worst = 0;
	for (uint32_t run = 0; run < RUNS; ++run) {
		TSource src;
		init_kinds(src);
		SStream w;
		SModel m;
		memset(&m, 0, sizeof m);
		uint32_t want_refused = 0;
		for (uint32_t i = 0; i < POPS; ++i) {
			const uint64_t t = 1000 + i;
			const uint32_t id = 1 + rng() % PN;
			const uint32_t op = rng() % 10;
			const uint32_t par = (rng() % 4) ? rng() % id : 0;		// below the own id (the format)
			if (op < 3) {
				put(w, t, WORLD_SPAWN, spawn_of(id, par));
				const bool ok = !m.known[id] && (!par || (m.live[par] && m.Above(par) + 1 <= 2));
				if (ok) { m.known[id] = m.live[id] = true; m.parent[id] = par; }
				else ++want_refused;
			} else if (op < 9) {
				SWorldAttach a = SWorldAttach();
				a.puppet = id;
				a.attachment.parent = par;
				a.attachment.mode = par ? ATT_BONE : ATT_NONE;
				put(w, t, WORLD_ATTACH, a);
				const bool ok = m.live[id] && (!par || (m.live[par] && m.Above(par) + 1 + m.Below(id) <= 2));
				if (ok) m.parent[id] = par;
				else ++want_refused;
			} else {
				put(w, t, WORLD_DESPAWN, SWorldDespawn{ id });
				if (m.live[id]) m.live[id] = false;
				else ++want_refused;
			}
		}
		add_group(src, 0, true, { { BT_WORLD, &w } });
		CReaderInterval r;
		bool good = r.Decode(src, 0) == IV_OK;
		const SSrmInterval& iv = r.View();
		good = good && iv.refused == want_refused;
		for (uint32_t id = 1; id <= PN && good; ++id) {
			const SSrmPuppetTrack* p = nullptr;
			for (uint32_t i = 0; i < iv.puppets; ++i)
				if (iv.puppet[i].id == id && Live(iv.puppet[i].t0_us, iv.puppet[i].t1_us, 5000)) p = &iv.puppet[i];
			good = (p != nullptr) == m.live[id];
			if (!p || !good) continue;
			const SSrmPuppetEvent* e = EventAt(iv, *p, SPE_ATTACH, 5000);
			good = (e ? iv.attach[e->index].parent : 0) == m.parent[id];
			for (uint64_t t = 1000; t < 1000 + POPS; ++t) worst = std::max(worst, links_at(iv, t, id));
		}
		bad += !good;
	}
	check(bad == 0, "depth: " + num(RUNS) + " random takes against the model, " + num(bad) + " differ");
	check(worst == 2, "depth: the longest live chain has two links (" + num(worst) + ")");
}

// C2: the chain from a puppet to its root has at most two links, also when a puppet with children is attached.
static void test_parent_depth()
{
	{
		// Probe A of the review: 40 roots, then ATTACH from the highest id down, each to the id below it.
		TSource src;
		init_kinds(src);
		SStream w;
		for (uint32_t id = 1; id <= 40; ++id) put(w, 1000 + id, WORLD_SPAWN, spawn_of(id, 0));
		for (uint32_t id = 40; id >= 2; --id) {
			SWorldAttach a = SWorldAttach();
			a.puppet = id;
			a.attachment.parent = id - 1;
			a.attachment.mode = ATT_BONE;
			put(w, 2000 + (40 - id), WORLD_ATTACH, a);
		}
		add_group(src, 0, true, { { BT_WORLD, &w } });
		CReaderInterval r;
		check(r.Decode(src, 0) == IV_OK, "depth probe A decodes");
		const SSrmInterval& iv = r.View();
		uint32_t worst = 0, attached = 0;
		for (uint32_t id = 1; id <= 40; ++id) {
			const uint32_t l = links_at(iv, 3000, id);
			worst = std::max(worst, l);
			attached += l > 0;
		}
		// Every third ATTACH would make a chain of three links: 13 of 39 are refused, 26 kept.
		check(worst <= 2, "chain of ATTACH from the top: at most two links (" + num(worst) + ")");
		check(iv.refused == 13, "chain of ATTACH from the top: 13 refused (" + num(iv.refused) + ")");
		check(attached == 26, "chain of ATTACH from the top: 26 attached (" + num(attached) + ")");
	}
	{
		// A legal chain of depth 2 stays; what would pass it is refused; a gone parent, a gone child and a child moved
		// away leave room; a grandchild spawned below an attached child counts for the grandparent.
		TSource src;
		init_kinds(src);
		SStream w;
		uint64_t t = 1000;
		put(w, t++, WORLD_SPAWN, spawn_of(1, 0));
		put(w, t++, WORLD_SPAWN, spawn_of(2, 1));
		put(w, t++, WORLD_SPAWN, spawn_of(3, 2));			// 3 - 2 - 1: two links, kept
		put(w, t++, WORLD_SPAWN, spawn_of(4, 3));			// three links: refused
		put(w, t++, WORLD_SPAWN, spawn_of(5, 0));
		put(w, t++, WORLD_SPAWN, spawn_of(6, 5));
		SWorldAttach a = SWorldAttach();
		a.puppet = 5;
		a.attachment.parent = 1;
		a.attachment.mode = ATT_BONE;
		put(w, t++, WORLD_ATTACH, a);						// 6 - 5 - 1: kept
		a.puppet = 6;
		a.attachment.parent = 3;
		put(w, t++, WORLD_ATTACH, a);						// 6 - 3 - 2 - 1: refused
		put(w, t++, WORLD_DESPAWN, SWorldDespawn{ 3 });
		put(w, t++, WORLD_SPAWN, spawn_of(7, 2));			// 7 - 2 - 1: kept (legal also while 3 lived)
		const uint64_t t_check = t++;
		put(w, t++, WORLD_DESPAWN, SWorldDespawn{ 1 });		// 2 has no live parent now
		put(w, t++, WORLD_SPAWN, spawn_of(8, 7));			// 8 - 7 - 2: kept only because 1 is gone
		put(w, t++, WORLD_SPAWN, spawn_of(10, 0));
		put(w, t++, WORLD_SPAWN, spawn_of(11, 10));
		put(w, t++, WORLD_DESPAWN, SWorldDespawn{ 11 });
		a.puppet = 10;
		a.attachment.parent = 7;
		put(w, t++, WORLD_ATTACH, a);						// 10 - 7 - 2: kept only because its child 11 is gone
		put(w, t++, WORLD_SPAWN, spawn_of(12, 0));
		put(w, t++, WORLD_SPAWN, spawn_of(13, 12));
		a.puppet = 13;
		a.attachment.parent = 0;
		a.attachment.mode = ATT_NONE;
		put(w, t++, WORLD_ATTACH, a);						// 13 leaves 12
		a.puppet = 12;
		a.attachment.parent = 7;
		a.attachment.mode = ATT_BONE;
		put(w, t++, WORLD_ATTACH, a);						// 12 - 7 - 2: kept only because 13 left
		put(w, t++, WORLD_SPAWN, spawn_of(16, 0));
		put(w, t++, WORLD_SPAWN, spawn_of(17, 0));
		a.puppet = 17;
		a.attachment.parent = 16;
		put(w, t++, WORLD_ATTACH, a);						// 17 - 16
		put(w, t++, WORLD_SPAWN, spawn_of(18, 17));			// 18 - 17 - 16: 16 has two levels below now
		a.puppet = 16;
		a.attachment.parent = 2;
		put(w, t++, WORLD_ATTACH, a);						// 18 - 17 - 16 - 2: refused
		add_group(src, 0, true, { { BT_WORLD, &w } });
		CReaderInterval r;
		check(r.Decode(src, 0) == IV_OK, "legal chain decodes");
		const SSrmInterval& iv = r.View();
		check(iv.refused == 3, "legal chain: 3 refused (" + num(iv.refused) + ")");
		std::set<uint32_t> live;
		for (uint32_t i = 0; i < iv.puppets; ++i) if (Live(iv.puppet[i].t0_us, iv.puppet[i].t1_us, t_check)) live.insert(iv.puppet[i].id);
		check(live == std::set<uint32_t>({ 1, 2, 5, 6, 7 }), "legal chain: live puppets 1, 2, 5, 6, 7");
		check(links_at(iv, t_check, 7) == 2 && links_at(iv, t_check, 6) == 2 && links_at(iv, t_check, 5) == 1, "legal chain: two links kept");
		const uint64_t te = t + 1000;
		live.clear();
		for (uint32_t i = 0; i < iv.puppets; ++i) if (Live(iv.puppet[i].t0_us, iv.puppet[i].t1_us, te)) live.insert(iv.puppet[i].id);
		check(live == std::set<uint32_t>({ 2, 5, 6, 7, 8, 10, 12, 13, 16, 17, 18 }), "legal chain: live puppets at the end");
		check(links_at(iv, te, 8) == 2, "a gone grandparent leaves room (" + num(links_at(iv, te, 8)) + ")");
		check(links_at(iv, te, 10) == 2, "a gone child leaves room (" + num(links_at(iv, te, 10)) + ")");
		check(links_at(iv, te, 12) == 2 && links_at(iv, te, 13) == 0, "a child moved away leaves room");
		check(links_at(iv, te, 18) == 2 && links_at(iv, te, 16) == 0, "a grandchild counts for the grandparent (" +
			num(links_at(iv, te, 18)) + ")");
	}
	test_depth_model();
}

// C7 (a): the live limits of E.12 and the bolt life. One record more than the limit is refused, counted, and leaves
// the scene as it was.
static void test_limits()
{
	struct SCase { const char* what; uint8_t stream; uint32_t limit; };
	const SCase cases[] = { { "puppets", BT_WORLD, kLivePuppets }, { "lights", BT_ENV, kLiveLights },
		{ "effects", BT_FX, kLiveEffects }, { "voices", BT_SND, kLiveVoices }, { "bullets", BT_FX, kLiveBullets } };
	for (int c = 0; c < 5; ++c) {
		uint64_t hash[2] = {};
		uint32_t refused[2] = {}, live[2] = {};
		for (int extra = 0; extra < 2; ++extra) {
			TSource src;
			init_kinds(src);
			SStream st;
			for (uint32_t id = 1; id <= cases[c].limit + extra; ++id) {
				const uint64_t t = 1000 + id;
				switch (c) {
				case 0: put(st, t, WORLD_SPAWN, spawn_of(id, 0)); break;
				case 1: { SEnvLight v = SEnvLight(); v.light = id; v.flags = LIF_ON; v.range_cm = 100; put(st, t, ENV_LIGHT, v); break; }
				case 2: put(st, t, FX_CREATE, SFxCreate{ id, DICT_PARTICLE0, 0 }); break;
				case 3: {
					SSndStart v = SSndStart();
					v.voice = id;
					v.sound = DICT_SOUND0;
					v.volume = v.frequency = v.min_distance = 1.f;
					v.max_distance = 10.f;
					put(st, t, SND_START, v);
					break;
				}
				case 4: {
					SFxBullet v = SFxBullet();
					v.bullet = id;
					v.direction[0] = 1.f;
					v.speed = 1.f;
					put(st, t, FX_BULLET, v);
					break;
				}
				}
			}
			add_group(src, 0, true, { { cases[c].stream, &st } });
			CReaderInterval r;
			check(r.Decode(src, 0) == IV_OK, std::string("limit of ") + cases[c].what + " decodes");
			const SSrmInterval& iv = r.View();
			hash[extra] = SceneHash(iv, 1000000, 0);
			refused[extra] = iv.refused;
			float pos[3];
			for (uint32_t i = 0; i < iv.puppets; ++i) live[extra] += Live(iv.puppet[i].t0_us, iv.puppet[i].t1_us, 1000000);
			for (uint32_t i = 0; i < iv.lights; ++i) live[extra] += Live(iv.light[i].t0_us, iv.light[i].t1_us, 1000000);
			for (uint32_t i = 0; i < iv.effects; ++i) live[extra] += Live(iv.effect[i].t0_us, iv.effect[i].t1_us, 1000000);
			for (uint32_t i = 0; i < iv.voices; ++i) live[extra] += Live(iv.voice[i].t0_us, iv.voice[i].t1_us, 1000000);
			for (uint32_t i = 0; i < iv.bullets; ++i) live[extra] += BulletAt(iv.bullet[i], 1000000, pos);
		}
		const std::string w = std::string("limit of ") + cases[c].what;
		check(live[0] == cases[c].limit && live[1] == cases[c].limit, w + ": " + num(live[1]) + " live");
		check(refused[0] == 0 && refused[1] == 1, w + ": the record over it is refused and counted (" + num(refused[1]) + ")");
		check(hash[0] == hash[1], w + ": the scene is unchanged");
	}
}

// C6: a bolt whose life crosses a key group is still shown after it; a life above 10 s is refused.
static void test_bolts()
{
	TSource src;
	init_kinds(src);
	std::vector<SStream> env(6);
	SEnvBolt b = SEnvBolt();
	b.model = 1;
	b.life = 0.5f;
	put(env[3], 3900000, ENV_BOLT, b);			// lives to 4.4 s
	b.model = 2;
	b.life = 0.05f;
	put(env[3], 3950000, ENV_BOLT, b);			// lives to 4.0 s
	b.model = 3;
	b.life = 10.5f;
	put(env[3], 3960000, ENV_BOLT, b);			// refused
	for (uint32_t g = 0; g < 6; ++g) add_group(src, g * 1000000ull, g % 4 == 0, { { BT_ENV, &env[g] } });
	CIntervalCache c;
	const SSrmInterval* iv = interval_at(c, src, 3990000);
	uint32_t idx[16];
	if (check(iv != nullptr, "bolts: interval at 3.99 s")) {
		check(BoltsAt(*iv, 3990000, idx, 16) == 2, "bolts: two at 3.99 s");
		check(iv->refused == 1, "bolts: a life of 10.5 s is refused (" + num(iv->refused) + ")");
	}
	iv = interval_at(c, src, 4100000);
	if (check(iv != nullptr, "bolts: interval at 4.1 s")) {
		const uint32_t n = BoltsAt(*iv, 4100000, idx, 16);
		check(n == 1 && iv->bolt[idx[0]].model == 1, "bolts: the bolt of 3.9 s is shown at 4.1 s");
		check(BoltsAt(*iv, 4500000, idx, 16) == 0, "bolts: gone at 4.5 s");
		check(iv->refused == 0, "bolts: the history's refusal is not counted again");
	}
}

// C10: a lost FX block ends the bullets in flight.
static void test_bullet_loss()
{
	TSource src;
	init_kinds(src);
	std::vector<SStream> fx(4);
	SFxBullet v = SFxBullet();
	v.bullet = 1;
	v.direction[0] = 1.f;
	v.speed = 700.f;
	put(fx[1], 1000000, FX_BULLET, v);
	SFxBulletEnd e = SFxBulletEnd();
	e.bullet = 1;
	put(fx[2], 2000000, FX_BULLETEND, e);
	for (uint32_t g = 0; g < 4; ++g) add_group(src, g * 1000000ull, g == 0, { { BT_FX, &fx[g] } });
	src.groups[2].blocks[0].unreadable = true;
	CReaderInterval r;
	r.Decode(src, 0);
	const SSrmInterval& iv = r.View();
	float pos[3];
	if (check(iv.bullets == 1, "bullet loss: one bullet")) {
		check(BulletAt(iv.bullet[0], 1500000, pos), "bullet loss: in flight before the loss");
		check(!BulletAt(iv.bullet[0], 3900000, pos), "bullet loss: ended by the lost block");
		check(iv.bullet[0].t1_us == 2000000 && fabsf(iv.bullet[0].end[0] - 700.f) < 0.01f, "bullet loss: ends at its flight position");
	}
}

// F1 of round 2: a block whose header is not known stops every state stream of the interval at its group's time.
static void test_head_unknown()
{
	TSource src;
	init_kinds(src);
	std::vector<SStream> w(4), e(4);
	put(w[0], 1000, WORLD_SPAWN, spawn_of(1, 0));
	for (uint32_t g = 0; g < 4; ++g) add_group(src, g * 1000000ull, g == 0, { { BT_WORLD, &w[g] }, { BT_ENV, &e[g] } });
	src.groups[1].blocks[1].head_unknown = true;
	CReaderInterval r;
	const uint32_t res = r.Decode(src, 0);
	const SSrmInterval& iv = r.View();
	check(res == IV_OK && iv.refused == 1, "head unknown: decodes, one refused (" + num(iv.refused) + ")");
	check(iv.puppets == 1 && iv.puppet[0].t1_us == 1000000, "head unknown: the puppet ends at the group's time");
}

// C3, C4: only the blocks that are read are inflated, and forward play reads the 300 s of FX only once.
static void test_reads()
{
	TSource src;
	init_kinds(src);
	const uint32_t groups = 440;
	const uint8_t types[12] = { BT_FRAME, BT_INPUT, BT_EVT, BT_LEDGER, BT_UI2D, BT_ACTOR, BT_CAM, BT_WORLD, BT_WORLD,
		BT_ENV, BT_FX, BT_SND };
	std::vector<uint64_t> marks;
	for (uint32_t g = 0; g < groups; ++g) {
		const uint64_t T = g * 1000000ull;
		std::vector<SStream> st(12);
		SCamPp pp = SCamPp();
		put(st[6], T + 1000, CAM_PP, pp);
		SEnvBolt b = SEnvBolt();
		b.life = 0.5f;
		put(st[9], T + 500000, ENV_BOLT, b);
		SFxWallmark w = SFxWallmark();
		w.texture = DICT_TEXTURE0;
		w.size = 0.1f;
		w.triangle = g;
		put(st[10], T + 1000, FX_WALLMARK, w);
		marks.push_back(T + 1000);
		std::vector<std::pair<uint8_t, SStream*> > list;
		for (int k = 0; k < 12; ++k) list.push_back(std::make_pair(types[k], &st[k]));
		add_group(src, T, g % 4 == 0, list);
	}
	CIntervalCache c;
	std::vector<uint32_t> per_decode;
	uint32_t bad = 0;
	std::map<uint64_t, uint64_t> fwd;
	for (uint64_t t = 400000000; t < 440000000; t += 50000) {
		const uint32_t d0 = c.Decodes(), r0 = src.payload_reads;
		const SSrmInterval* iv = nullptr;
		if (c.At(src, t, &iv) != IV_OK || !iv) { ++bad; continue; }
		if (c.Decodes() != d0) per_decode.push_back(src.payload_reads - r0);
		if (t % 500000 == 0) fwd[t] = SceneHash(*iv, t, 0);
		uint32_t idx[kWallmarksShown];
		const uint32_t n = WallmarksAt(*iv, t, idx, kWallmarksShown);
		std::vector<uint64_t> want;
		for (uint64_t m : marks) if (m <= t && m + kWallmarkReachUs > t) want.push_back(m);
		if (want.size() > kWallmarksShown) want.erase(want.begin(), want.end() - kWallmarksShown);
		bool ok = n == want.size();
		for (uint32_t k = 0; ok && k < n; ++k) ok = iv->wallmark[idx[k]].t_us == want[k];
		bad += !ok;
	}
	check(bad == 0, "reads: wallmarks in forward play (" + num(bad) + " bad)");
	// First decode: FX of groups 99 to 399 (301), ENV of 389 to 399 (11), CAM and WORLD of 398 and 399 (6), the interval
	// (4 x 6), the next key group's CAM, WORLD, ENV (4). Then FX of the 5 groups of the bullet reach instead of 301; the last interval has no next
	// key group.
	bool counts = per_decode.size() == 10 && per_decode[0] == 346 && per_decode[9] == 46;
	for (size_t i = 1; counts && i < 9; ++i) counts = per_decode[i] == 50;
	std::string got;
	for (uint32_t n : per_decode) got += " " + num(n);
	check(counts, "reads: payloads per decode 346, then 50, the last 46 (" + got + " )");
	uint32_t other = 0;
	for (auto& e : src.payload_by_type)
		if (e.first != BT_CAM && e.first != BT_WORLD && e.first != BT_ENV && e.first != BT_FX && e.first != BT_SND) other += e.second;
	check(other == 0, "reads: no payload of a stream the decoder does not read (" + num(other) + ")");
	uint32_t differ = 0;
	for (auto& e : fwd) {
		CIntervalCache one;
		const SSrmInterval* iv = interval_at(one, src, e.first);
		differ += !iv || SceneHash(*iv, e.first, 0) != e.second;
	}
	check(differ == 0, "reads: forward play equals direct seeks (" + num(differ) + " differ)");
}

// C5: an interval holds at most its budget after Decode, also when the budget ended the decoding.
static void test_memory()
{
	SGen gen;
	gen.run();
	TSource& src = gen.src;
	for (uint32_t budget : { (uint32_t)kIntervalMemory, 1u << 20, 96u * 1024 }) {
		uint64_t worst = 0;
		uint32_t limited = 0;
		for (uint32_t g = 0; g < src.groups.size(); ++g)
			if (src.groups[g].g.flags & IGF_KEY) {
				CReaderInterval r(budget);
				limited += r.Decode(src, g) == IV_LIMIT;
				worst = std::max(worst, r.Memory());
			}
		printf("memory: budget %u, held at most %llu, %u intervals limited\n", budget, (unsigned long long)worst, limited);
		check(worst > 0 && worst <= budget, "memory: held " + num(worst) + " of a budget of " + num(budget) + " (" +
			num(limited) + " limited)");
	}
}

// A key group between two ticks repeats the state of the tick before it under its own time. Everything must go on through
// it as through any other gap, and both intervals must give the same there. Ticks every 40 ms, 25 to each side of 4 s.
// 1: a man who runs and turns his look (X, SPINS, TICK at every tick); 2: a crow with an X every 200 ms; 3: a man nobody
// draws, every 600 ms; 4: a body part; 5: a man who stood for long and goes at the first tick behind the key group; a lamp.
static void test_key_border()
{
	TSource src;
	init_kinds(src);
	for (uint64_t t = 0; t < 7000000; t += 20000)
		src.frames.push_back(std::make_pair(t, (int64_t)(kFirstFrameMs + t / 1000)));
	const uint8_t cls[6] = { 0, PC_STALKER, PC_CROW, PC_STALKER, PC_PHYSICS, PC_STALKER };
	struct SState { int32_t x; uint64_t rot; uint64_t turn; uint32_t bone; int16_t bone_x; float colour; };
	const auto at = [](uint64_t t) {
		SState s;
		const float a = (float)(t / 1000) * 0.0002f;
		const float q[4] = { 0.f, sinf(a), 0.f, cosf(a) };
		s.x = (int32_t)(t / 500);			// 2 m/s
		s.rot = s.turn = QuatPack(q, 15);
		s.bone = (uint32_t)QuatPack(q, 10);
		s.bone_x = (int16_t)(t / 1000);
		s.colour = (float)(t / 1000) * 0.0001f;
		return s;
	};
	SState now[6];
	SBlendState bl = SBlendState();
	std::mt19937 rng(7);
	{
		SGen g;
		std::vector<SBlendState> one;
		g.add_blend(one);
		bl = one[0];
	}
	std::map<uint32_t, SWorldX> base;
	const auto put_x = [&](SStream& w, uint64_t t, uint32_t id) {
		SWorldX x = SWorldX();
		x.puppet = id;
		x.position[0] = now[id].x;
		x.rotation = now[id].rot;
		uint8_t buf[128];
		const size_t n = Encode(x, base.count(id) ? base[id] : SWorldX(), buf, sizeof buf);
		w.put(t, WORLD_X, buf, n);
		base[id] = x;
	};
	const auto put_spins = [&](SStream& w, uint64_t t, uint32_t id) {
		SSpin sp = { 9, 0, now[id].turn };
		SWorldSpins v = { id, 1, &sp };
		put(w, t, WORLD_SPINS, v);
	};
	const auto put_bones = [&](SStream& w, uint64_t t) {
		SBonePose b = SBonePose();
		b.bone = 2;
		b.rotation = now[4].bone;
		b.position[0] = now[4].bone_x;
		SWorldBones v = { 4, 1, &b };
		put(w, t, WORLD_BONES, v);
	};
	const auto put_light = [&](SStream& e, uint64_t t) {
		SEnvLight l = SEnvLight();
		l.light = 1;
		l.rotation = now[1].rot;
		l.colour[0] = now[1].colour;
		l.range_cm = 100;
		put(e, t, ENV_LIGHT, l);
	};
	const auto put_blends = [&](SStream& w, uint64_t t, uint64_t u) {
		SWorldBlends v = SWorldBlends();
		v.puppet = 1;
		v.blends.age_ms = (int32_t)((src.FrameGlobalMs(t) * 1000 - (int64_t)u) / 1000);
		v.blends.count = 1;
		v.blends.items = &bl;
		put(w, t, WORLD_BLENDS, v);
	};
	int64_t u = 0;
	for (uint32_t g = 0; g < 7; ++g) {
		const uint64_t T = g * 1000000ull;
		const bool key = g % 4 == 0;
		SStream w, e;
		base.clear();
		if (key) {
			if (!g) for (auto& s : now) s = at(0);
			for (uint32_t id = 1; id < 6; ++id) {
				SWorldSpawn sp = SWorldSpawn();
				sp.puppet = id;
				sp.cls = cls[id];
				sp.visual = DICT_VISUAL0;
				sp.section = DICT_SECTION0;
				put(w, T, WORLD_SPAWN, sp);
				if (id == 1) put_blends(w, T, u ? u : (uint64_t)src.FrameGlobalMs(T) * 1000);
				if (id == 1) put_spins(w, T, id);
				if (id == 4) put_bones(w, T);
				put_x(w, T, id);
			}
			put_light(e, T);
		}
		for (uint64_t t = T + 15000; t < T + 1000000; t += 40000) {
			now[1] = now[4] = at(t);
			u = src.FrameGlobalMs(t) * 1000;
			put_blends(w, t, u);
			put_spins(w, t, 1);
			put_x(w, t, 1);
			put_x(w, t, 4);
			put_bones(w, t);
			put_light(e, t);
			const uint64_t k = t / 40000;
			if (k % 5 == 0) { now[2] = at(t); put_x(w, t, 2); }
			if (k % 15 == 7) { now[3] = at(t); put_x(w, t, 3); }
			if (t > 4000000) { now[5] = at(t - 3900000); put_x(w, t, 5); }
		}
		add_group(src, T, key, { { BT_WORLD, &w }, { BT_ENV, &e } });
	}
	CReaderInterval r[2];
	if (!check(r[0].Decode(src, 0) == IV_OK && r[1].Decode(src, 4) == IV_OK && !r[0].View().refused && !r[1].View().refused, "key border: decodes"))
		return;
	const auto find = [](const SSrmInterval& iv, uint32_t id) { return iv.puppet + (id - 1); };
	const auto places = [&](const SSrmInterval& iv, uint64_t t, float* out) {
		float rot[4], pos[3];
		for (uint32_t id = 1; id < 6; ++id) {
			PuppetAt(iv, *find(iv, id), t, pos, rot);
			*out++ = pos[0];
			*out++ = rot[1];
		}
		SSrmSpin sp[kMaxSpins];
		*out++ = SpinsAt(iv, *find(iv, 1), t, sp) == 1 ? sp[0].rot[1] : -9.f;
		SSrmBone b[kMaxBones];
		*out++ = BonesAt(iv, *find(iv, 4), t, b) == 1 ? b[0].pos[0] : -9.f;
		SSrmLightSample l;
		*out++ = LightAt(iv, iv.light[0], t, l) ? l.colour[0] : -9.f;
	};
	const uint64_t T = 4000000;
	float a[13], b[13], c[13], d[13];
	places(r[0].View(), T - 1, a);
	places(r[1].View(), T, b);
	float worst = 0.f;
	for (int i = 0; i < 13; ++i) worst = std::max(worst, fabsf(a[i] - b[i]));
	check(worst < 2e-5f, "key border: the same on both sides, worst " + std::to_string(worst));
	// Half way between the ticks at 3.975 and 4.015 s the runner, his look, the bone and the lamp are half way. The crow and
	// the man nobody draws are on their way between their own records.
	places(r[0].View(), 3975000, c);
	places(r[1].View(), 4015000, d);
	places(r[0].View(), 3985000, a);
	places(r[1].View(), 4005000, b);
	for (int i : { 0, 1, 6, 7, 8, 10, 11, 12 }) {
		const float mid = (a[i] + b[i]) / 2;
		check(d[i] > c[i] && fabsf(mid - (c[i] + d[i]) / 2) < 2e-3f * (d[i] - c[i]) + 2e-6f && b[i] - a[i] > 0.2f * (d[i] - c[i]),
			"key border: value " + std::to_string(i) + " goes on: " + std::to_string(c[i]) + " " + std::to_string(a[i]) + " " +
			std::to_string(b[i]) + " " + std::to_string(d[i]));
	}
	check(fabsf(b[2] - a[2] - 0.04f) < 1e-4f && fabsf(b[4] - a[4] - 0.04f) < 1e-4f, "key border: crow and unseen man at their speed: " +
		std::to_string(b[2] - a[2]) + " " + std::to_string(b[4] - a[4]));
}

// C9: dwTimeGlobal is asked for blend records only, once per record time.
static void test_frame_asks()
{
	SGen gen;
	gen.run();
	gen.src.frame_asks = 0;
	CReaderInterval r;
	r.Decode(gen.src, 4);
	// Blend records lie on the ticks of 4 to 8 s and of the next key group (at most 250 times), in the CAM block and
	// in one of the two WORLD blocks of their group.
	printf("frame asks %u for the interval 4 to 8 s (%u X samples, %u blend states)\n", gen.src.frame_asks, r.View().xs,
		r.View().blend_states);
	check(gen.src.frame_asks > 0 && gen.src.frame_asks <= 2 * 252, "frame asks " + num(gen.src.frame_asks) + " for " +
		num(r.View().xs) + " X samples");
}

// C7 (b): the hash tells two takes apart at the same time.
static void test_two_takes()
{
	SGen a(12345), b(54321);
	a.run();
	b.run();
	std::mt19937 rng(31);
	uint32_t same = 0;
	const std::vector<uint64_t> times = random_times(rng, 100, kGroups * kGroupUs);
	for (uint64_t t : times) {
		CIntervalCache ca, cb;
		same += hash_at(ca, a.src, t) == hash_at(cb, b.src, t);
	}
	check(same == 0, "two takes have different hashes at the same time (" + num(same) + " equal)");
}

// A puppet moves from the last world tick before its record on; a crow has 200 ms between its samples; a creature that nobody
// draws walks from one of its rare samples to the next.
static void test_rest()
{
	SSrmXSample x[3] = { { 1000000, { 0, 0, 0 }, { 0, 0, 0, 1 }, 0 }, { 1080000, { 8, 0, 0 }, { 0, 0, 0, 1 }, 0 }, { 3000000, { 18, 0, 0 }, { 0, 0, 0, 1 }, 0 } };
	uint64_t ticks[5] = { 1000000, 1080000, 2000000, 2960000, 3000000 };
	float pos[3], rot[4];
	SSrmInterval iv;
	memset(&iv, 0, sizeof iv);
	iv.x = x; iv.xs = 3;
	iv.tick_us = ticks; iv.ticks = 5;
	SSrmPuppetTrack p;
	memset(&p, 0, sizeof p);
	p.x_count = 3; p.cls = PC_ITEM;
	check(MoveAt(x, 3, 2040000, pos, rot) && fabsf(pos[0] - 13.f) < 1e-5f, "rest: without ticks (the hands) all is linear");
	check(PuppetAt(iv, p, 1040000, pos, rot) && fabsf(pos[0] - 4.f) < 1e-5f, "rest: no tick between: linear");
	check(PuppetAt(iv, p, 2960000, pos, rot) && pos[0] == 8.f, "rest: the last tick before the record found it at rest");
	check(PuppetAt(iv, p, 2980000, pos, rot) && fabsf(pos[0] - 13.f) < 1e-5f, "rest: it moves from that tick on");
	iv.ticks = 2;				// as if nothing left a record
	check(PuppetAt(iv, p, 2949999, pos, rot) && pos[0] == 8.f, "rest: nothing recorded for 1.9 s: it stands");
	check(PuppetAt(iv, p, 2975000, pos, rot) && fabsf(pos[0] - 13.f) < 1e-5f, "rest: and goes in the last 50 ms");
	x[2].t_us = 1285000;		// a hitch of 205 ms
	check(PuppetAt(iv, p, 1182500, pos, rot) && fabsf(pos[0] - 13.f) < 1e-5f, "rest: a hitch without a tick is no rest");
	ticks[2] = 1100000; ticks[3] = 1252000; ticks[4] = 1285000;
	iv.ticks = 5;
	check(PuppetAt(iv, p, 1252000, pos, rot) && pos[0] == 8.f, "rest: an item that jumps stands until the last tick");
	p.cls = PC_STALKER;
	check(PuppetAt(iv, p, 1182500, pos, rot) && fabsf(pos[0] - 13.f) < 1e-5f, "rest: a stalker that nobody drew walks");
	x[2].pos[0] = 8.1f;
	check(PuppetAt(iv, p, 1252000, pos, rot) && pos[0] == 8.f, "rest: a stalker that begins to move stood until then");
	x[2].pos[0] = 18.f;
	x[2].t_us = ticks[4] = 2180000;
	check(PuppetAt(iv, p, 1252000, pos, rot) && pos[0] == 8.f, "rest: more than a second is a rest for him too");
	x[1].t_us = 1200000;
	ticks[1] = 1100000; ticks[2] = 1200000;
	p.cls = PC_CROW;
	check(PuppetAt(iv, p, 1100000, pos, rot) && fabsf(pos[0] - 4.f) < 1e-5f, "rest: a crow is linear over 200 ms");
	x[2].pos[0] = 9.f;		// from 8 in 980 ms: it sat and took off
	check(PuppetAt(iv, p, 1980000, pos, rot) && pos[0] == 8.f && PuppetAt(iv, p, 2080000, pos, rot) && fabsf(pos[0] - 8.5f) < 1e-5f,
		"rest: a crow after a rest flies its last 200 ms");
	x[2].pos[0] = 12.f;		// 4 m in 980 ms: one far away, recorded once a second
	check(PuppetAt(iv, p, 1690000, pos, rot) && fabsf(pos[0] - 10.f) < 1e-5f, "rest: a far crow flies all the way");
}

// Spins between two records (fix 2): the turn of a stands until the last tick before b, then a slerp to b.
static void test_spins()
{
	const float h = 0.70710678f;
	const SSrmSpin sp[6] = {
		{ 5, 0, { 0, 0, 0, 1 } }, { 6, 0, { 0, 0, 0, 1 } }, { 7, 1, { 0, 0, 0, 1 } },		// a: 5, 6 left, 7 right
		{ 5, 0, { 0, h, 0, h } }, { 7, 0, { 0, h, 0, h } }, { 8, 0, { 0, h, 0, h } } };		// b: 5, 8, and 7 left
	const SSrmSpinList list[4] = { { 0, 3 }, { 3, 3 }, { 0, 0 }, { 5, 2 } };
	SSrmPuppetEvent ev[4] = { { 1000000, SPE_SPINS, 0 }, { 1010000, SPE_MASK, 0 }, { 2000000, SPE_SPINS, 1 }, { 3000000, SPE_SPINS, 2 } };
	uint64_t ticks[5] = { 1000000, 1010000, 1940000, 1960000, 2000000 };
	SSrmInterval iv;
	memset(&iv, 0, sizeof iv);
	iv.event = ev; iv.events = 4;
	iv.spin_list = list; iv.spin_lists = 4;
	iv.spins = sp; iv.spin_count = 6;
	iv.tick_us = ticks; iv.ticks = 5;
	SSrmPuppetTrack p;
	memset(&p, 0, sizeof p);
	p.event_count = 4;
	SSrmSpin out[kMaxSpins];
	check(SpinsAt(iv, p, 999999, out) == 0, "spins: none before the first record");
	check(SpinsAt(iv, p, 1960000, out) == 3 && out[0].rot[1] == 0.f, "spins: exact at the last tick before");
	check(SpinsAt(iv, p, 1980000, out) == 3 && fabsf(out[0].rot[1] - sinf(3.14159265f / 8)) < 1e-5f &&
		fabsf(out[0].rot[3] - cosf(3.14159265f / 8)) < 1e-5f, "spins: half way between the two ticks");
	check(out[1].rot[1] == 0.f && out[2].side == 1 && out[2].rot[1] == 0.f, "spins: one list only, or the other side: step");
	check(SpinsAt(iv, p, 2000000, out) == 3 && out[0].rot[1] == h && out[2].bone == 8, "spins: b at its time");
	check(SpinsAt(iv, p, 2990000, out) == 3 && out[0].rot[1] == h && SpinsAt(iv, p, 3000000, out) == 0, "spins: an empty list ends them");
	iv.ticks = 2;				// a hitch of 400 ms
	ev[1].t_us = 1000000; ev[2].t_us = 1410000;
	check(SpinsAt(iv, p, 1210000, out) == 3 && fabsf(out[0].rot[1] - sinf(3.14159265f / 8)) < 1e-5f, "spins: no tick between: all the way");
	iv.ticks = 1;
	ev[2].t_us = 1020000;		// closer than 50 ms: from a on
	check(SpinsAt(iv, p, 1010000, out) == 3 && fabsf(out[0].rot[1] - sinf(3.14159265f / 8)) < 1e-5f, "spins: one tick apart");
	ev[2].index = 3;			// beyond the items: nothing is read
	check(SpinsAt(iv, p, 1010000, out) == 3 && out[0].rot[1] == 0.f && SpinsAt(iv, p, 1020000, out) == 0, "spins: list out of bounds");
	ev[2].t_us = 1064000; ev[2].index = 1; ticks[0] = 1017000; iv.tick_us = ticks; iv.ticks = 1;
	SSrmBlendState st[2] = { { 999000, 0, 0, 1, 1000000 }, { 1038000, 0, 0, 1, 1064000 } };		// u, first, count, full, t
	iv.blend_state = st; iv.blend_states = 2; p.blend_first = 0; p.blend_count = 2;
	check(SpinsAt(iv, p, 1032000, out) == 3 && fabsf(out[0].rot[1] - sinf(3.14159265f / 8)) < 1e-5f,
		"spins: a tick that took no animations of the puppet tells nothing about its look");
	st[1].t_us = 1017000;
	check(SpinsAt(iv, p, 1017000, out) == 3 && out[0].rot[1] == 0.f, "spins: one that did and has no spins: unchanged");
}

// ---------------------------------------------------------------------------------------------
// The pace map (2026-12-18-srm-demos-destutter P1): the decoded interval in demo time
// ---------------------------------------------------------------------------------------------

// The arrays of a paced interval are those of the same interval in file time with every demo time mapped through w, and
// nothing else changed. The time fields are listed here from the structs of SrmReaderInterval.h, independently of Decode.
template <class T, class M> static bool same_mapped(const T* p, uint32_t pn, const T* f, uint32_t fn, M map)
{
	if (pn != fn) return false;
	std::vector<T> v(f, f + fn);
	for (T& e : v) map(e);
	return !fn || memcmp(v.data(), p, fn * sizeof(T)) == 0;
}
// The same for a struct with padding: field by field.
template <class T, class M, class E> static bool same_mapped(const T* p, uint32_t pn, const T* f, uint32_t fn, M map, E eq)
{
	if (pn != fn) return false;
	for (uint32_t i = 0; i < fn; ++i) {
		T e = f[i];
		map(e);
		if (!eq(e, p[i])) return false;
	}
	return true;
}
#define SRM_SAME(f) (a.f == b.f)
#define SRM_SAME_N(f, n) (memcmp(a.f, b.f, (n) * sizeof(a.f[0])) == 0)

static std::string paced_differs(const SSrmInterval& p, const SSrmInterval& f, const CPaceMap& w)
{
	auto m = [&w](uint64_t& t) { t = w.Map(t); };
	std::string bad;
	if (p.t0_us != w.Map(f.t0_us) || p.t1_us != w.Map(f.t1_us) || p.epoch != f.epoch) bad += " range";
	if (!same_mapped(p.puppet, p.puppets, f.puppet, f.puppets, [&](SSrmPuppetTrack& e) { m(e.t0_us); m(e.t1_us); },
		[](const SSrmPuppetTrack& a, const SSrmPuppetTrack& b) {
			return SRM_SAME(id) && SRM_SAME(cls) && SRM_SAME(visual) && SRM_SAME(section) && SRM_SAME(flags) && SRM_SAME(t0_us) &&
				SRM_SAME(t1_us) && SRM_SAME(x_first) && SRM_SAME(x_count) && SRM_SAME(blend_first) && SRM_SAME(blend_count) &&
				SRM_SAME(bone_first) && SRM_SAME(bone_count) && SRM_SAME(event_first) && SRM_SAME(event_count); })) bad += " puppet";
	if (!same_mapped(p.x, p.xs, f.x, f.xs, [&](SSrmXSample& e) { m(e.t_us); })) bad += " x";
	if (!same_mapped(p.blend_state, p.blend_states, f.blend_state, f.blend_states, [&](SSrmBlendState& e) { m(e.t_us); },
		[](const SSrmBlendState& a, const SSrmBlendState& b) {
			return SRM_SAME(u_us) && SRM_SAME(first) && SRM_SAME(count) && SRM_SAME(full) && SRM_SAME(t_us); })) bad += " blend_state";
	if (!same_mapped(p.blends, p.blend_count, f.blends, f.blend_count, [](SBlendState&) {})) bad += " blends";
	if (!same_mapped(p.bone_sample, p.bone_samples, f.bone_sample, f.bone_samples, [&](SSrmBoneSample& e) { m(e.t_us); })) bad += " bone_sample";
	if (!same_mapped(p.bones, p.bone_count, f.bones, f.bone_count, [](SSrmBone&) {},
		[](const SSrmBone& a, const SSrmBone& b) { return SRM_SAME(bone) && SRM_SAME_N(rot, 4) && SRM_SAME_N(pos, 3); })) bad += " bones";
	if (!same_mapped(p.event, p.events, f.event, f.events, [&](SSrmPuppetEvent& e) { m(e.t_us); })) bad += " event";
	if (!same_mapped(p.mask, p.masks, f.mask, f.masks, [](uint64_t&) {})) bad += " mask";
	if (!same_mapped(p.pose, p.poses, f.pose, f.poses, [](SSrmPose&) {})) bad += " pose";
	if (!same_mapped(p.spin_list, p.spin_lists, f.spin_list, f.spin_lists, [](SSrmSpinList&) {})) bad += " spin_list";
	if (!same_mapped(p.spins, p.spin_count, f.spins, f.spin_count, [](SSrmSpin&) {})) bad += " spins";
	if (!same_mapped(p.attach, p.attaches, f.attach, f.attaches, [](SAttachment&) {})) bad += " attach";
	if (!same_mapped(p.visual, p.visuals, f.visual, f.visuals, [](uint32_t&) {})) bad += " visual";
	if (!same_mapped(p.tick_us, p.ticks, f.tick_us, f.ticks, [&](uint64_t& e) { m(e); })) bad += " tick_us";
	if (!same_mapped(p.light, p.lights, f.light, f.lights, [&](SSrmLightTrack& e) { m(e.t0_us); m(e.t1_us); },
		[](const SSrmLightTrack& a, const SSrmLightTrack& b) {
			return SRM_SAME(id) && SRM_SAME(t0_us) && SRM_SAME(t1_us) && SRM_SAME(s_first) && SRM_SAME(s_count); })) bad += " light";
	if (!same_mapped(p.light_sample, p.light_samples, f.light_sample, f.light_samples, [&](SSrmLightSample& e) { m(e.t_us); })) bad += " light_sample";
	if (!same_mapped(p.effect, p.effects, f.effect, f.effects,
		[&](SSrmEffectTrack& e) { m(e.t0_us); m(e.t1_us); e.play_us = w.MapSigned(e.play_us); },
		[](const SSrmEffectTrack& a, const SSrmEffectTrack& b) {
			return SRM_SAME(id) && SRM_SAME(effect) && SRM_SAME(flags) && SRM_SAME(t0_us) && SRM_SAME(t1_us) && SRM_SAME(play_us) &&
				SRM_SAME(ev_first) && SRM_SAME(ev_count); })) bad += " effect";
	if (!same_mapped(p.effect_event, p.effect_events, f.effect_event, f.effect_events, [&](SSrmEffectEvent& e) { m(e.t_us); })) bad += " effect_event";
	if (!same_mapped(p.parent, p.parents, f.parent, f.parents, [](SSrmParent&) {})) bad += " parent";
	if (!same_mapped(p.bullet, p.bullets, f.bullet, f.bullets, [&](SSrmBullet& e) { m(e.t0_us); m(e.t1_us); },
		[](const SSrmBullet& a, const SSrmBullet& b) {
			return SRM_SAME(id) && SRM_SAME(flags) && SRM_SAME(colour) && SRM_SAME(t0_us) && SRM_SAME(t1_us) && SRM_SAME_N(pos, 3) &&
				SRM_SAME_N(dir, 3) && SRM_SAME(speed) && SRM_SAME_N(end, 3); })) bad += " bullet";
	if (!same_mapped(p.wallmark, p.wallmarks, f.wallmark, f.wallmarks, [&](SSrmWallmark& e) { m(e.t_us); })) bad += " wallmark";
	if (!same_mapped(p.voice, p.voices, f.voice, f.voices, [&](SSrmVoiceTrack& e) { m(e.t0_us); m(e.t1_us); })) bad += " voice";
	if (!same_mapped(p.voice_event, p.voice_events, f.voice_event, f.voice_events, [&](SSrmVoiceEvent& e) { m(e.t_us); m(e.offset_t_us); })) bad += " voice_event";
	if (!same_mapped(p.globals, p.globals_count, f.globals, f.globals_count, [&](SSrmSndGlobals& e) { m(e.t_us); },
		[](const SSrmSndGlobals& a, const SSrmSndGlobals& b) {
			return SRM_SAME(t_us) && SRM_SAME(effects) && SRM_SAME(factor) && SRM_SAME(music) && SRM_SAME(master) && SRM_SAME(paused); }))
		bad += " globals";
	if (!same_mapped(p.hud_set, p.hud_sets, f.hud_set, f.hud_sets, [&](SSrmHudSet& e) { m(e.t_us); },
		[](const SSrmHudSet& a, const SSrmHudSet& b) {
			return SRM_SAME(t_us) && SRM_SAME(flags) && SRM_SAME(section) && SRM_SAME(visual) && SRM_SAME(bone_mask) && SRM_SAME(hud_fov) && SRM_SAME(x_first) && SRM_SAME(blend_first); }))
		bad += " hud_set";
	if (!same_mapped(p.hud_x, p.hud_xs, f.hud_x, f.hud_xs, [&](SSrmXSample& e) { m(e.t_us); })) bad += " hud_x";
	if (p.hud_blend_first != f.hud_blend_first || p.hud_blend_count != f.hud_blend_count) bad += " hud_blend";
	if (!same_mapped(p.pp, p.pps, f.pp, f.pps, [&](SSrmPpSample& e) { m(e.t_us); })) bad += " pp";
	if (!same_mapped(p.weather, p.weathers, f.weather, f.weathers, [&](SSrmWeather& e) { m(e.t_us); })) bad += " weather";
	if (!same_mapped(p.bolt, p.bolts, f.bolt, f.bolts, [&](SSrmBolt& e) { m(e.t_us); })) bad += " bolt";
	if (p.refused != f.refused || p.truncated != f.truncated) bad += " counts";
	return bad;
}

// A W from frames every 'step' of file time that advance the game by half of it, paused from a quarter to three tenths
// of the way, a load step at three quarters; a picture 3 ms after every F record.
static void synthetic_w(CPaceMap& w, uint64_t from, uint64_t to, uint64_t step)
{
	const uint32_t game = FRF_ACTIVE | FRF_LEVEL_READY | FRF_RENDERED | FRF_DRIVEN_BRANCH;
	const uint32_t tick = uint32_t(step / 2000);
	w.Begin(64u << 20);
	SPaceFrame f = SPaceFrame();
	f.time_global = 1000;
	f.time_delta = tick;
	for (uint64_t t = from; t < to; t += step) {
		const bool paused = t >= from + (to - from) / 4 && t < from + (to - from) * 3 / 10;
		if (t == from + (to - from) * 3 / 4)
			w.LoadStep();
		f.t_us = t;
		f.picture_us = t + 3000;
		f.flags = paused ? game | FRF_PAUSED : game;
		++f.frame;
		w.Frame(f);
		f.time_global += paused ? 0 : tick;
	}
	w.End();
}

// The source moved by d in file time: block and group times move, so every record does; dwTimeGlobal stays.
struct TShift : IIntervalSource
{
	TSource& s;
	uint64_t d;
	const CPaceMap* pace;
	TShift(TSource& src, uint64_t by, const CPaceMap* w) : s(src), d(by), pace(w) {}
	TShift& operator=(const TShift&) = delete;
	uint32_t Groups() override { return s.Groups(); }
	bool Group(uint32_t g, SIvGroup& out) override { const bool ok = s.Group(g, out); out.t_us += d; return ok; }
	bool BlockHead(uint32_t g, uint32_t i, SIvBlock& head) override { const bool ok = s.BlockHead(g, i, head); head.t_us += d; return ok; }
	bool BlockPayload(uint32_t g, uint32_t i, const uint8_t*& payload, uint32_t& n) override { return s.BlockPayload(g, i, payload, n); }
	uint64_t CutUs() override { const uint64_t c = s.CutUs(); return c == kInf ? kInf : c + d; }
	int64_t FrameGlobalMs(uint64_t t_us) override { return s.FrameGlobalMs(t_us >= d ? t_us - d : 0); }
	uint32_t DictKind(uint32_t id) override { return s.DictKind(id); }
	const CPaceMap* PaceMap() override { return pace; }
};

// Hash at demo time p as the reader front asks: the interval of the file time Unmap(p), the scene at p.
template <class S> static uint64_t paced_hash(CIntervalCache& cache, S& src, const CPaceMap& w, uint64_t p, TSource& frames)
{
	const uint64_t t = w.Unmap(p);
	const SSrmInterval* iv = nullptr;
	if (cache.At(src, t, &iv) == IV_NONE || !iv) return 1;
	return SceneHash(*iv, p, frames.GlobalUs(t)) & ~1ull;
}

static void test_paced()
{
	SGen gen;
	gen.run();
	TSource& src = gen.src;
	const uint64_t end = kGroups * kGroupUs;
	std::mt19937 rng(31);
	const std::vector<uint64_t> times = random_times(rng, 300, end);

	// A W that is the identity, but given: the pass runs and changes nothing.
	CPaceMap same;
	TSource id = src;
	id.pace = &same;
	uint32_t differ = 0;
	{
		CIntervalCache a, b;
		for (uint64_t t : times) differ += hash_at(a, src, t) != hash_at(b, id, t);
	}
	check(differ == 0, "paced: an identity W keeps every scene hash (" + num(differ) + " differ)");

	// A pure offset W = t + c (R13): the interval of the take moved by 1 s, paced, is the interval of the take moved by
	// 1 s + c, decoded without W: every array the same, every scene hash the same. A missed time field would differ by c.
	{
		CPaceMap w;
		w.Begin(1u << 20);
		SPaceFrame f = SPaceFrame();
		f.flags = FRF_LEVEL_READY | FRF_DRIVEN_BRANCH;
		f.picture_us = kPaceNoPicture;
		f.time_global = 100;
		f.time_delta = 37;
		f.frame = 1;
		w.Frame(f);
		f.t_us = 1;
		f.time_global = 137;
		f.frame = 2;
		w.Frame(f);
		w.End();
		const uint64_t c = w.Map(1000000) - 1000000;
		check(c == 36999 && w.Map(1) == 37000, "paced: the offset W (" + num(c) + ")");
		TShift moved(src, kGroupUs, &w), truth(src, kGroupUs + c, nullptr);
		CPaceMap none;
		CIntervalCache cm, ct;
		uint32_t bad = 0, hashes = 0, seen = 0;
		std::string first;
		for (uint64_t t : times) {
			const SSrmInterval* a = nullptr;
			const SSrmInterval* b = nullptr;
			const uint32_t ra = cm.At(moved, t + kGroupUs, &a), rb = ct.At(truth, t + kGroupUs + c, &b);
			if (ra != rb || !a != !b) { ++bad; continue; }
			if (!a) continue;
			++seen;
			const std::string why = paced_differs(*a, *b, none);
			if (!why.empty() && ++bad == 1) first = why;
			const int64_t e = src.GlobalUs(t);
			hashes += SceneHash(*a, t + kGroupUs + c, e) != SceneHash(*b, t + kGroupUs + c, e);
		}
		check(bad == 0 && seen > 100, "paced: an offset W gives the moved take's interval (" + num(bad) + " bad of " + num(seen) + ":" +
			first + ")");
		check(hashes == 0, "paced: an offset W gives the moved take's scene hashes (" + num(hashes) + " differ)");
	}

	CPaceMap w;
	synthetic_w(w, 2 * kGroupUs, 30 * kGroupUs, 20000);
	check(!w.IsIdentity() && w.Map(30 * kGroupUs) < 30 * kGroupUs, "paced: the synthetic W");
	TSource paced = src;
	paced.pace = &w;
	CIntervalCache cf, cp;
	uint32_t bad = 0, seen = 0;
	std::string first;
	for (uint64_t t : times) {
		const SSrmInterval* f = nullptr;
		const SSrmInterval* p = nullptr;
		const uint32_t rf = cf.At(src, t, &f), rp = cp.At(paced, t, &p);
		if (rf != rp || !f != !p) {
			++bad;
			continue;
		}
		if (!f) continue;
		++seen;
		const std::string why = paced_differs(*p, *f, w);
		if (!why.empty() && ++bad == 1) first = why;
		// The interval asked for by file time holds it; its range is demo time.
		if (!(p->t0_us <= w.Map(t) && (p->t1_us == kInf || w.Map(t) < p->t1_us))) ++bad;
	}
	check(bad == 0 && seen > 100, "paced: every demo time of the interval is mapped, nothing else (" + num(bad) + " bad of " +
		num(seen) + ":" + first + ")");
	check(cf.Decodes() == cp.Decodes(), "paced: the cache decodes as often (" + num(cf.Decodes()) + ", " + num(cp.Decodes()) + ")");

	// R1: forward, reverse and random seeks in demo time give the same scenes as direct seeks.
	{
		std::vector<uint64_t> ps;
		for (uint64_t t : times) ps.push_back(w.Map(t));
		std::vector<uint64_t> sorted = ps;
		std::sort(sorted.begin(), sorted.end());
		std::map<uint64_t, uint64_t> direct;
		for (uint64_t p : sorted) {
			CIntervalCache c;
			direct[p] = paced_hash(c, paced, w, p, src);
		}
		CIntervalCache fwd, rev, rnd;
		uint32_t bf = 0, br = 0, bx = 0;
		for (uint64_t p : sorted) bf += paced_hash(fwd, paced, w, p, src) != direct[p];
		for (size_t i = sorted.size(); i-- > 0;) br += paced_hash(rev, paced, w, sorted[i], src) != direct[sorted[i]];
		for (uint64_t p : ps) bx += paced_hash(rnd, paced, w, p, src) != direct[p];
		check(bf == 0 && br == 0 && bx == 0, "paced: forward, reverse and random seeks equal direct ones (" + num(bf) + ", " +
			num(br) + ", " + num(bx) + ")");
	}

	// Forward play takes the wallmarks of the interval before in file time, and reads no more than without W.
	std::vector<uint64_t> marks;
	TSource ws = wallmark_source(marks);
	const uint64_t step = 50000000;
	CPaceMap ww;
	synthetic_w(ww, 0, 12 * step, 500000);
	TSource wp = ws;
	wp.pace = &ww;
	CIntervalCache fwd_f, fwd_p;
	uint32_t wbad = 0;
	const uint32_t reads_f0 = ws.payload_reads, reads_p0 = wp.payload_reads;
	for (uint64_t t = 0; t < 12 * step; t += step / 10) {
		const SSrmInterval* a = nullptr;
		const SSrmInterval* b = nullptr;
		fwd_f.At(ws, t, &a);
		fwd_p.At(wp, t, &b);
		if (!a || !b || !paced_differs(*b, *a, ww).empty()) ++wbad;
	}
	const uint32_t reads_f = ws.payload_reads - reads_f0, reads_p = wp.payload_reads - reads_p0;
	for (uint64_t t = 0; t < 12 * step; t += step / 10) {
		CIntervalCache one;
		const SSrmInterval* a = nullptr;
		const SSrmInterval* c = nullptr;
		CIntervalCache onef;
		onef.At(ws, t, &a);
		one.At(wp, t, &c);
		if (!a || !c || !paced_differs(*c, *a, ww).empty()) ++wbad;
	}
	check(wbad == 0, "paced: forward play with W and direct seeks equal the file time view (" + num(wbad) + " differ)");
	check(reads_f == reads_p, "paced: forward play reads as few blocks as without W (" + num(reads_f) + ", " + num(reads_p) + ")");
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
	printf("x87 precision 24 bits\n");
#endif
	test_show();
	test_spins();
	test_rest();
	test_wallmark_reach();
	test_cut_and_budget();
	test_damage();
	test_parent_depth();
	test_limits();
	test_bolts();
	test_bullet_loss();
	test_head_unknown();
	test_reads();
	test_memory();
	test_key_border();
	test_hud_key_switch();
	test_frame_asks();
	test_two_takes();
	test_paced();
	printf("%d checks, %d failed\n", g_checks, g_failed);
	if (g_failed) return 1;
	printf("all ok\n");
	return 0;
}
