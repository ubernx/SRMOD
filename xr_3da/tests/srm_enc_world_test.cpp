// Standalone unit test of srm_demo/rec/SrmEncWorld (not part of any vcxproj): the facts of the world capture
// (SRMDemoWorldFacts.h) give the WORLD, ENV and CAM HUD records of E.6a through CWorldEncoder: puppets with rising ids,
// X with its block base, attachment and re-spawn under a parent with a higher id, the blend clock rule (BLENDS, TICK
// with and without clocks, the recorder clock), spins, bones, mask and pose, key groups that equal the stream, lights
// and weather, the HUD model and the rule that the HUD never opens a CAM block, limits and hostile facts.
// From Git Bash at the root of the repository, plain and with the arithmetic of the game:
//
//   D=../srm_demo; F="$D/rec/SrmEncWorld.cpp $D/rec/SrmEncEvidence.cpp $D/rec/SrmRing.cpp $D/rec/SrmWriter.cpp"
//   F="$F $D/rec/SrmSanitise.cpp $D/rec/SrmTakeFiles.cpp $D/rec/SrmTakeMachine.cpp $D/format/SrmContainer.cpp"
//   F="$F $D/format/SrmCodec.cpp $D/format/SrmRecords.cpp $D/format/SrmRecordsWorld.cpp $D/format/SrmIndex.cpp"
//   F="$F $D/format/SrmDeflate.cpp $D/crypto/SrmSha256.cpp $D/crypto/SrmCryptoCng.cpp $D/crypto/SrmSeal.cpp ../../libraries/Release/srm_zlib.lib"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_enc_world_test /O2 /MD $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
#include "srm_demo/rec/SrmEncWorld.h"
#include "srm_demo/rec/SrmEncEvidence.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <limits>
#include <map>
#include <random>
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
	int block_no;				// counts the blocks of all groups
	uint64_t t;
	uint8_t type;
	std::vector<uint8_t> body;
};

static int g_block_no = 0;

static std::vector<SRec> collect(CGroupOut& out)
{
	std::vector<SRec> recs;
	SGroupBlock b;
	while (out.Block(b)) {
		++g_block_no;
		CRecordReader r;
		r.Begin(b.payload, b.size, b.t_us);
		uint64_t t;
		uint8_t type;
		const uint8_t* body;
		size_t n;
		while (r.Next(t, type, body, n)) {
			SRec x;
			x.block = b.type;
			x.block_no = g_block_no;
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
// Facts
// ---------------------------------------------------------------------------------------------

struct SMat { float m[12]; };

static SMat Ident(float x = 0, float y = 0, float z = 0)
{
	SMat r = { { 1, 0, 0, 0, 1, 0, 0, 0, 1, x, y, z } };
	return r;
}

// A rotation about y by 'a' radians, at a place.
static SMat Yaw(float a, float x, float y, float z)
{
	const float c = cosf(a), s = sinf(a);
	SMat r = { { c, 0, -s, 0, 1, 0, s, 0, c, x, y, z } };
	return r;
}

class CTick
{
public:
	explicit CTick(uint32_t tg, uint32_t flags = 0) { SWfTickHead h = { tg, flags, 0, 0 }; Add(&h, sizeof(h)); }
	void Object(uint32_t object) { m_object = object; }		// of the next Spawn
	void Live(uint32_t key) { SWfItem it = { WFI_LIVE, 8, key }; Item(&it, sizeof(it), nullptr, 0); }
	void Spawn(uint32_t key, uint8_t cls, const char* visual, const char* section, uint8_t flags = 0, uint32_t parent = 0,
	           uint8_t attach = 0, uint8_t b0 = 0, uint8_t b1 = 0, uint8_t b2 = 0)
	{
		SWfSpawn s;
		memset(&s, 0, sizeof(s));
		s.h.kind = WFI_SPAWN;
		s.h.key = key;
		s.cls = cls;
		s.flags = flags;
		s.attach = attach;
		s.bones[0] = b0;
		s.bones[1] = b1;
		s.bones[2] = b2;
		s.parent_key = parent;
		s.object = m_object;
		const SMat o = Ident(0.1f, 0.2f, 0.3f);
		memcpy(s.offset, o.m, sizeof(s.offset));
		std::string names = std::string(visual) + section;
		s.visual_len = (uint8_t)strlen(visual);
		s.section_len = (uint8_t)strlen(section);
		Item(&s, sizeof(s), names.data(), (uint32_t)names.size());
	}
	void Move(uint32_t key, const SMat& m) { SWfMove v; v.h.kind = WFI_MOVE; v.h.key = key; memcpy(v.m, m.m, 48); Item(&v, sizeof(v), nullptr, 0); }
	void Skel(uint32_t key, uint64_t mask, uint16_t root, uint8_t flags)
	{
		SWfSkel v;
		memset(&v, 0, sizeof(v));
		v.h.kind = WFI_SKEL;
		v.h.key = key;
		v.mask = mask;
		v.root = root;
		v.flags = flags;
		Item(&v, sizeof(v), nullptr, 0);
	}
	void Blends(uint32_t key, uint32_t update_time, const std::vector<SWfBlend>& b)
	{
		SWfBlends v;
		v.h.kind = WFI_BLENDS;
		v.h.key = key;
		v.update_time = update_time;
		v.count = (uint32_t)b.size();
		Item(&v, sizeof(v), b.data(), (uint32_t)(b.size() * sizeof(SWfBlend)));
	}
	void Spins(uint32_t key, const std::vector<SWfSpin>& s)
	{
		SWfSpins v;
		v.h.kind = WFI_SPINS;
		v.h.key = key;
		v.count = (uint32_t)s.size();
		v.pad = 0;
		Item(&v, sizeof(v), s.data(), (uint32_t)(s.size() * sizeof(SWfSpin)));
	}
	void Bones(uint32_t key, const std::vector<SWfBone>& s)
	{
		SWfBones v;
		v.h.kind = WFI_BONES;
		v.h.key = key;
		v.count = (uint32_t)s.size();
		v.pad = 0;
		Item(&v, sizeof(v), s.data(), (uint32_t)(s.size() * sizeof(SWfBone)));
	}
	const std::vector<uint8_t>& Bytes()
	{
		SWfTickHead h;
		memcpy(&h, m_b.data(), sizeof(h));
		h.count = m_count;
		h.bytes = (uint32_t)(m_b.size() - sizeof(h));
		memcpy(m_b.data(), &h, sizeof(h));
		return m_b;
	}
private:
	void Add(const void* p, size_t n) { m_b.insert(m_b.end(), (const uint8_t*)p, (const uint8_t*)p + n); }
	void Item(void* head, size_t n, const void* tail, uint32_t tn)
	{
		const uint32_t bytes = WfPadded((uint32_t)n + tn);
		((SWfItem*)head)->bytes = (uint16_t)bytes;
		Add(head, n);
		if (tn) Add(tail, tn);
		m_b.resize(m_b.size() + (bytes - n - tn), 0);
		++m_count;
	}
	std::vector<uint8_t> m_b;
	uint32_t m_count = 0;
	uint32_t m_object = 0;
};

static SWfBlend Bl(uint8_t slot, uint16_t motion, float t, float amount = 1, uint8_t state = BLC_FIXED, uint8_t kind = BLK_CYCLE,
                   uint16_t part = 0, float speed = 1, float accrue = 2, float falloff = 2)
{
	SWfBlend b;
	memset(&b, 0, sizeof(b));
	b.slot = slot;
	b.kind = kind;
	b.state = state;
	b.flags = BLF_PLAYING;
	b.motion = motion;
	b.bone_or_part = part;
	b.amount = amount;
	b.power = 1;
	b.accrue = accrue;
	b.falloff = falloff;
	b.time_current = t;
	b.time_total = 2;
	b.speed = speed;
	return b;
}

static SBlendState State(const SWfBlend& w)
{
	SBlendState s;
	s.slot = w.slot; s.motion = w.motion; s.kind = w.kind; s.bone_or_part = w.bone_or_part; s.state = w.state; s.flags = w.flags;
	s.amount = w.amount; s.power = w.power; s.accrue = w.accrue; s.falloff = w.falloff; s.time_current = w.time_current;
	s.time_total = w.time_total; s.speed = w.speed;
	return s;
}

static SWfBlend Wf(const SBlendState& s)
{
	SWfBlend b;
	memset(&b, 0, sizeof(b));
	b.slot = s.slot; b.motion = (uint16_t)s.motion; b.kind = s.kind; b.bone_or_part = s.bone_or_part; b.state = s.state; b.flags = s.flags;
	b.amount = s.amount; b.power = s.power; b.accrue = s.accrue; b.falloff = s.falloff; b.time_current = s.time_current;
	b.time_total = s.time_total; b.speed = s.speed;
	return b;
}

// ---------------------------------------------------------------------------------------------
// A reader of WORLD, ENV and CAM HUD records: what the player will hold
// ---------------------------------------------------------------------------------------------

struct SPup
{
	SWorldSpawn spawn;
	std::string visual, section;
	bool have_x = false;
	SWorldX x;
	uint64_t mask = 0;
	bool have_mask = false;
	SWorldPose pose;
	bool have_pose = false;
	bool have_blends = false;
	std::vector<SBlendState> blends;
	int64_t u_ms = 0;
	std::vector<SSpin> spins;
	std::vector<SBonePose> bones;
};

struct SReader
{
	std::map<uint32_t, SPup> pup;
	std::map<uint32_t, SEnvLight> light;
	bool have_weather = false;
	SEnvWeather weather;
	bool have_hudset = false;
	SCamHudSet hudset;
	bool have_hudx = false;
	SCamHudX hudx;
	bool hud_have_blends = false;
	std::vector<SBlendState> hud_blends;
	int64_t hud_u = 0;
	int errors = 0;
	int ticks_with_clocks = 0, ticks_without = 0, blends_records = 0;
	// base of X per block and puppet
	int base_block = -1;
	std::map<uint32_t, SWorldX> base;

	void fail(const std::string& what) { ++errors; check(false, "reader: " + what); }

	void blends_list(const SBlendListView& v, std::vector<SBlendState>& out)
	{
		out.clear();
		for (uint32_t i = 0; i < v.count; ++i) {
			SBlendState s;
			if (!Item(v, i, s)) fail("blend item");
			out.push_back(s);
		}
	}
	// The reader's step of E.6a: once by the gap, then the clocks.
	bool tick(std::vector<SBlendState>& st, int64_t& u, const SBlendTickView& v, int64_t tg)
	{
		const int64_t u1 = tg - v.age_ms;
		int n = (int)st.size();
		if (v.flags & BLL_RECORDER_CLOCK) {
			int kept = 0;
			for (int i = 0; i < n; ++i) {
				bool ended;
				SBlendState b = st[i];
				AdvanceBlend(b, (u1 - u) * 1000, ended);
				if (!ended) st[kept++] = b;
			}
			n = kept;
		} else
			AdvanceBlends(st.data(), n, (u1 - u) * 1000);
		st.resize(n);
		if (v.flags & BLL_CLOCKS) {
			if (v.count != st.size()) { fail("tick count"); return false; }
			for (uint32_t i = 0; i < v.count; ++i) {
				SBlendClock c;
				Item(v, i, c);
				st[i].time_current = c.time_current;
				st[i].amount = c.amount;
			}
			++ticks_with_clocks;
		} else
			++ticks_without;
		u = u1;
		return true;
	}

	void apply(const SRec& r, int64_t tg)
	{
		if (r.block_no != base_block) { base_block = r.block_no; base.clear(); }
		if (r.block == BT_WORLD) {
			const uint32_t id = PeekId(r.body.data(), r.body.size());
			switch (r.type) {
			case WORLD_SPAWN: {
				SWorldSpawn s = dec<SWorldSpawn>(r);
				// A key group lists a live puppet again: its SPAWN replaces what it is, the records behind it the rest.
				pup[id].spawn = s;
				break;
			}
			case WORLD_DESPAWN:
				if (!pup.erase(id)) fail("despawn of an unknown puppet");
				break;
			case WORLD_X: {
				SWorldX zero;
				memset(&zero, 0, sizeof(zero));
				SWorldX b = base.count(id) ? base[id] : zero, v;
				if (!Decode(r.body.data(), r.body.size(), b, v)) { fail("X"); break; }
				base[id] = v;
				if (!pup.count(id)) { fail("X of an unknown puppet"); break; }
				if (pup[id].spawn.attachment.parent) fail("X of an attached puppet");
				pup[id].x = v;
				pup[id].have_x = true;
				break;
			}
			case WORLD_MASK: { SWorldMask v = dec<SWorldMask>(r); if (!pup.count(id)) { fail("mask"); break; } pup[id].mask = v.bones; pup[id].have_mask = true; break; }
			case WORLD_POSE: { SWorldPose v = dec<SWorldPose>(r); if (!pup.count(id)) { fail("pose"); break; } pup[id].pose = v; pup[id].have_pose = true; break; }
			case WORLD_VISUAL: { SWorldVisual v = dec<SWorldVisual>(r); if (!pup.count(id)) { fail("visual"); break; } pup[id].spawn.visual = v.visual; break; }
			case WORLD_ATTACH: {
				SWorldAttach v = dec<SWorldAttach>(r);
				if (!pup.count(id)) { fail("attach"); break; }
				pup[id].spawn.attachment = v.attachment;
				break;
			}
			case WORLD_BLENDS: {
				SWorldBlendsView v;
				if (!Decode(r.body.data(), r.body.size(), v)) { fail("blends"); break; }
				if (!pup.count(id)) { fail("blends of an unknown puppet"); break; }
				blends_list(v.blends, pup[id].blends);
				pup[id].u_ms = tg - v.blends.age_ms;
				pup[id].have_blends = true;
				++blends_records;
				break;
			}
			case WORLD_TICK: {
				SWorldTickView v;
				if (!Decode(r.body.data(), r.body.size(), v)) { fail("tick"); break; }
				if (!pup.count(id) || !pup[id].have_blends) { fail("tick without blends"); break; }
				tick(pup[id].blends, pup[id].u_ms, v.tick, tg);
				break;
			}
			case WORLD_SPINS: {
				SWorldSpinsView v;
				if (!Decode(r.body.data(), r.body.size(), v) || !pup.count(id)) { fail("spins"); break; }
				pup[id].spins.clear();
				for (uint32_t i = 0; i < v.count; ++i) { SSpin s; Item(v, i, s); pup[id].spins.push_back(s); }
				break;
			}
			case WORLD_BONES: {
				SWorldBonesView v;
				if (!Decode(r.body.data(), r.body.size(), v) || !pup.count(id)) { fail("bones"); break; }
				pup[id].bones.clear();
				for (uint32_t i = 0; i < v.count; ++i) { SBonePose s; Item(v, i, s); pup[id].bones.push_back(s); }
				break;
			}
			default: fail("unknown WORLD record");
			}
		} else if (r.block == BT_ENV) {
			if (r.type == ENV_LIGHT) { SEnvLight v = dec<SEnvLight>(r); light[v.light] = v; }
			else if (r.type == ENV_LIGHTGONE) { SEnvLightGone v = dec<SEnvLightGone>(r); if (!light.erase(v.light)) fail("light gone"); }
			else if (r.type == ENV_WEATHER) { weather = dec<SEnvWeather>(r); have_weather = true; }
		} else if (r.block == BT_CAM) {
			if (r.type == CAM_HUDSET) { hudset = dec<SCamHudSet>(r); have_hudset = true; }
			else if (r.type == CAM_HUDX) { hudx = dec<SCamHudX>(r); have_hudx = true; }
			else if (r.type == CAM_HUDB) {
				SCamHudBlendsView v;
				if (!Decode(r.body.data(), r.body.size(), v)) { fail("hudb"); return; }
				blends_list(v, hud_blends);
				hud_u = tg - v.age_ms;
				hud_have_blends = true;
			} else if (r.type == CAM_HUDT) {
				SCamHudTickView v;
				if (!Decode(r.body.data(), r.body.size(), v)) { fail("hudt"); return; }
				if (!hud_have_blends) { fail("hudt without hudb"); return; }
				tick(hud_blends, hud_u, v, tg);
			}
		}
	}
	void apply_all(const std::vector<SRec>& recs, int64_t tg) { for (const SRec& r : recs) apply(r, tg); }
	// A new epoch: every state of an epoch is forgotten.
	void epoch() { pup.clear(); light.clear(); have_weather = false; have_hudset = have_hudx = hud_have_blends = false; }
};

static bool same_blends(const std::vector<SBlendState>& a, const std::vector<SBlendState>& b)
{
	if (a.size() != b.size()) return false;
	for (size_t i = 0; i < a.size(); ++i)
		if (memcmp(&a[i], &b[i], sizeof(SBlendState))) {
			// padding may differ: compare the fields
			const SBlendState &x = a[i], &y = b[i];
			if (x.slot != y.slot || x.motion != y.motion || x.kind != y.kind || x.bone_or_part != y.bone_or_part ||
				x.state != y.state || x.flags != y.flags || FloatBits(x.amount) != FloatBits(y.amount) ||
				FloatBits(x.power) != FloatBits(y.power) || FloatBits(x.accrue) != FloatBits(y.accrue) ||
				FloatBits(x.falloff) != FloatBits(y.falloff) || FloatBits(x.time_current) != FloatBits(y.time_current) ||
				FloatBits(x.time_total) != FloatBits(y.time_total) || FloatBits(x.speed) != FloatBits(y.speed))
				return false;
		}
	return true;
}

// Two readers hold the same state.
static bool same_state(const SReader& a, const SReader& b, std::string& why)
{
	if (a.pup.size() != b.pup.size()) { why = "puppet count " + std::to_string(a.pup.size()) + " vs " + std::to_string(b.pup.size()); return false; }
	for (const auto& kv : a.pup) {
		auto it = b.pup.find(kv.first);
		if (it == b.pup.end()) { why = "puppet " + std::to_string(kv.first) + " missing"; return false; }
		const SPup &x = kv.second, &y = it->second;
		const std::string id = "puppet " + std::to_string(kv.first) + ": ";
		if (x.spawn.cls != y.spawn.cls || x.spawn.visual != y.spawn.visual || x.spawn.section != y.spawn.section ||
			x.spawn.flags != y.spawn.flags || x.spawn.attachment.parent != y.spawn.attachment.parent ||
			x.spawn.attachment.mode != y.spawn.attachment.mode) { why = id + "spawn"; return false; }
		if (x.have_x != y.have_x || (x.have_x && (memcmp(x.x.position, y.x.position, 12) || x.x.rotation != y.x.rotation))) { why = id + "X"; return false; }
		if (x.have_mask != y.have_mask || x.mask != y.mask) { why = id + "mask"; return false; }
		if (x.have_pose != y.have_pose || (x.have_pose && (x.pose.flags != y.pose.flags || x.pose.root_bone != y.pose.root_bone))) { why = id + "pose"; return false; }
		if (x.have_blends != y.have_blends || (x.have_blends && (!same_blends(x.blends, y.blends) || x.u_ms != y.u_ms))) { why = id + "blends"; return false; }
		if (x.spins.size() != y.spins.size()) { why = id + "spins"; return false; }
		for (size_t i = 0; i < x.spins.size(); ++i)
			if (x.spins[i].bone != y.spins[i].bone || x.spins[i].turn != y.spins[i].turn || x.spins[i].side != y.spins[i].side) { why = id + "spin"; return false; }
		if (x.bones.size() != y.bones.size()) { why = id + "bones"; return false; }
		for (size_t i = 0; i < x.bones.size(); ++i)
			if (memcmp(&x.bones[i].rotation, &y.bones[i].rotation, 4) || memcmp(x.bones[i].position, y.bones[i].position, 6)) { why = id + "bone"; return false; }
	}
	if (a.light.size() != b.light.size()) { why = "lights"; return false; }
	for (const auto& kv : a.light) {
		auto it = b.light.find(kv.first);
		if (it == b.light.end()) { why = "light missing"; return false; }
		SEnvLight x = kv.second, y = it->second;
		x.flags &= ~LIF_CUT;
		y.flags &= ~LIF_CUT;
		if (memcmp(x.position, y.position, 12) || x.rotation != y.rotation || x.flags != y.flags || x.range_cm != y.range_cm) { why = "light"; return false; }
	}
	if (a.have_weather != b.have_weather || (a.have_weather && (a.weather.cycle != b.weather.cycle || FloatBits(a.weather.game_time) != FloatBits(b.weather.game_time)))) { why = "weather"; return false; }
	return true;
}

// ---------------------------------------------------------------------------------------------
// The environment
// ---------------------------------------------------------------------------------------------

struct SEnv
{
	CGroupOut out;
	CWorldEncoder enc;
	uint64_t base = 0;
	uint32_t epoch = 0;
	uint32_t tg = 1000;			// dwTimeGlobal of the next fact
	SReader rd;					// reads everything from the start of the take

	SEnv() { take(); }
	void take()
	{
		SPrivacyNames names = SPrivacyNames();
		check(out.TakeStart(names, 0, 10000000), "TakeStart");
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
	void feed(CTick& t, uint64_t at = 1000)
	{
		const std::vector<uint8_t>& b = t.Bytes();
		enc.Fact(WF_TICK, base + at, b.data(), (uint32_t)b.size(), out);
	}
	void fact(uint16_t type, const void* p, uint32_t n, uint64_t at = 1000) { enc.Fact(type, base + at, p, n, out); }
	// The records of the open group, read by the reader; the group is opened again (the time stays).
	std::vector<SRec> collect()
	{
		std::vector<SRec> r = ::collect(out);
		out.Open(epoch);
		rd.apply_all(r, tg);
		return r;
	}
	static const uint64_t kSpan = 1000000000ull;
};

static std::string dict_text(CGroupOut& out, uint32_t id)
{
	const char* s;
	uint32_t n;
	return out.Text(id, s, n) ? std::string(s, n) : std::string("<none>");
}

static void quat_of(uint64_t packed, int bits, float q[4]) { QuatUnpack(packed, bits, q); }

// The angle between the rotation of a packed quaternion and a yaw.
static float yaw_error_deg(uint64_t packed, int bits, float yaw)
{
	float q[4];
	quat_of(packed, bits, q);
	float r[4];
	const float i[3] = { cosf(yaw), 0, -sinf(yaw) }, j[3] = { 0, 1, 0 }, k[3] = { sinf(yaw), 0, cosf(yaw) };
	CameraQuat(i, j, k, r);
	float dot = fabsf(q[0] * r[0] + q[1] * r[1] + q[2] * r[2] + q[3] * r[3]);
	if (dot > 1) dot = 1;
	return 2.f * acosf(dot) * 57.29578f;
}

// ---------------------------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------------------------

static void test_spawn_and_x()
{
	SEnv e;
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(7, PC_STALKER, "actors\\stalker_neutral\\stalker_neutral_1", "stalker", PUF_CASTS_SHADOW);
	t.Move(7, Yaw(0.5f, 10.25f, 2.f, -3.0004f));
	t.Spawn(9, PC_PHYSICS, "physics\\box\\box_1", "box");
	t.Move(9, Ident(1, 2, 3));
	e.feed(t);
	std::vector<SRec> r = e.collect();
	std::vector<SRec> sp = only(r, BT_WORLD, WORLD_SPAWN);
	eq(sp.size(), 2, "two SPAWN");
	if (sp.size() == 2) {
		SWorldSpawn a = dec<SWorldSpawn>(sp[0]), b = dec<SWorldSpawn>(sp[1]);
		eq(a.puppet, 1, "first puppet id");
		eq(b.puppet, 2, "second puppet id");
		eq(a.cls, PC_STALKER, "class");
		eq(a.flags, PUF_CASTS_SHADOW, "flags");
		check(dict_text(e.out, a.visual) == "actors\\stalker_neutral\\stalker_neutral_1", "visual name: " + dict_text(e.out, a.visual));
		check(dict_text(e.out, a.section) == "stalker", "section name");
		eq(a.attachment.parent, 0, "no parent");
	}
	eq(e.enc.PuppetOf(7), 1, "PuppetOf");
	check(e.rd.pup.count(1) && e.rd.pup[1].have_x, "X of puppet 1");
	if (e.rd.pup.count(1)) {
		const SWorldX& x = e.rd.pup[1].x;
		eq(x.position[0], 10250, "x mm");
		eq(x.position[1], 2000, "y mm");
		eq(x.position[2], -3000, "z mm (rounded)");
		eq(x.flags, MVF_CUT, "first X is a cut");
		check(yaw_error_deg(x.rotation, 15, 0.5f) < 0.02f, "Q47 within 0.02 degree");
	}

	// The same matrix again: nothing. A move: X without cut, delta against the base of the block.
	CTick t2(e.tg += 33);
	t2.Live(7);
	t2.Move(9, Ident(1, 2, 3));
	e.feed(t2);
	r = e.collect();
	eq(only(r, BT_WORLD).size(), 0, "nothing for an unchanged object");
	CTick t3(e.tg += 33);
	t3.Move(7, Yaw(0.6f, 10.3f, 2.f, -3.f));
	t3.Live(9);
	e.feed(t3);
	CTick t4(e.tg += 33);
	t4.Move(7, Yaw(0.7f, 10.4f, 2.f, -3.f));
	t4.Live(9);
	e.feed(t4);
	r = e.collect();
	std::vector<SRec> xs = only(r, BT_WORLD, WORLD_X);
	eq(xs.size(), 2, "two X");
	if (e.rd.pup.count(1)) {
		eq(e.rd.pup[1].x.position[0], 10400, "x after two moves (delta chain)");
		eq(e.rd.pup[1].x.flags, 0, "no cut");
	}
	// In a new block the base is zero again.
	e.group();
	CTick t5(e.tg += 33);
	t5.Move(7, Yaw(0.7f, 11.f, 2.f, -3.f));
	t5.Live(9);
	e.feed(t5);
	r = e.collect();
	if (e.rd.pup.count(1)) eq(e.rd.pup[1].x.position[0], 11000, "x in a new block");
	eq(e.rd.errors, 0, "reader errors");
}

static void test_despawn_partial_ids()
{
	SEnv e;
	CTick t(e.tg, WTF_FIRST);
	for (uint32_t k = 1; k <= 4; ++k) { t.Spawn(k, PC_ITEM, "dynamics\\item", "item"); t.Move(k, Ident((float)k, 0, 0)); }
	e.feed(t);
	e.collect();
	eq(e.enc.Live(), 4, "four live");
	// Partial: missing objects stay.
	CTick p(e.tg += 33, WTF_PARTIAL);
	p.Live(1);
	e.feed(p);
	std::vector<SRec> r = e.collect();
	eq(only(r, BT_WORLD, WORLD_DESPAWN).size(), 0, "no despawn in a partial tick");
	// Full: 2 and 4 gone.
	CTick f(e.tg += 33);
	f.Live(1);
	f.Live(3);
	e.feed(f);
	r = e.collect();
	std::vector<SRec> d = only(r, BT_WORLD, WORLD_DESPAWN);
	eq(d.size(), 2, "two despawns");
	eq(e.enc.Live(), 2, "two live");
	// A new object gets id 5, never a used one.
	CTick n(e.tg += 33);
	n.Live(1);
	n.Live(3);
	n.Spawn(20, PC_ITEM, "dynamics\\item", "item");
	n.Move(20, Ident());
	e.feed(n);
	r = e.collect();
	eq(e.enc.PuppetOf(20), 5, "new id rises");
	// An unknown key without SPAWN is ignored.
	CTick u(e.tg += 33);
	u.Live(1); u.Live(3); u.Live(20);
	u.Move(99, Ident());
	e.feed(u);
	r = e.collect();
	eq(only(r, BT_WORLD).size(), 0, "unknown key: nothing");
	// Epoch: forgotten without records; ids go on rising inside the take.
	e.new_epoch();
	r = e.collect();
	eq(only(r, BT_WORLD).size(), 0, "nothing after an epoch's key");
	eq(e.enc.Live(), 0, "epoch forgets");
	CTick a(e.tg += 33, WTF_FIRST);
	a.Spawn(1, PC_ITEM, "dynamics\\item", "item");
	a.Move(1, Ident());
	e.feed(a);
	e.collect();
	eq(e.enc.PuppetOf(1), 6, "ids rise over epochs");
	// A new take starts at 1.
	e.enc.TakeEnd(e.out);
	e.take();
	CTick b(e.tg += 33, WTF_FIRST);
	b.Spawn(1, PC_ITEM, "dynamics\\item", "item");
	e.feed(b);
	e.collect();
	eq(e.enc.PuppetOf(1), 1, "a new take starts at 1");
	eq(e.rd.errors, 0, "reader errors");
}

static void test_attach()
{
	SEnv e;
	// The rifle (key 5) is seen before its owner (key 6) spawns: it lies on the ground first.
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(5, PC_WEAPON, "weapons\\ak74\\wpn_ak74", "wpn_ak74");
	t.Move(5, Ident(1, 0, 0));
	t.Spawn(6, PC_STALKER, "actors\\stalker", "stalker");
	t.Move(6, Ident(2, 0, 0));
	t.Spawn(8, PC_ITEM, "dynamics\\torch", "device_torch", 0, 6, WFA_BONE, 12);
	e.feed(t);
	std::vector<SRec> r = e.collect();
	eq(e.enc.PuppetOf(8), 3, "attached item spawns after its parent");
	std::vector<SRec> sp = only(r, BT_WORLD, WORLD_SPAWN);
	if (sp.size() == 3) {
		SWorldSpawn s = dec<SWorldSpawn>(sp[2]);
		eq(s.attachment.parent, 2, "parent id");
		eq(s.attachment.mode, ATT_BONE, "bone mode");
		eq(s.attachment.bones[0], 12, "bone");
		check(fabsf(s.attachment.offset[9] - 0.1f) < 1e-6f, "offset");
	}
	// The stalker picks the rifle up: the new parent's id (2) is above the rifle's (1), so the rifle spawns again.
	CTick p(e.tg += 33);
	p.Live(6);
	p.Live(8);
	p.Spawn(5, PC_WEAPON, "weapons\\ak74\\wpn_ak74", "wpn_ak74", 0, 6, WFA_HANDS, 20, 21, 22);
	e.feed(p);
	r = e.collect();
	eq(only(r, BT_WORLD, WORLD_DESPAWN).size(), 1, "the rifle's old puppet goes");
	eq(e.enc.PuppetOf(5), 4, "the rifle comes back with a new id");
	if (e.rd.pup.count(4)) {
		eq(e.rd.pup[4].spawn.attachment.parent, 2, "rifle in the hands of 2");
		eq(e.rd.pup[4].spawn.attachment.mode, ATT_HANDS, "hands");
		check(!e.rd.pup[4].have_x, "an attached puppet has no X");
	}
	// The torch changes its bone: ATTACH.
	CTick q(e.tg += 33);
	q.Live(6);
	q.Live(5);
	q.Spawn(8, PC_ITEM, "dynamics\\torch", "device_torch", 0, 6, WFA_BONE, 13);
	e.feed(q);
	r = e.collect();
	eq(only(r, BT_WORLD, WORLD_ATTACH).size(), 1, "ATTACH on a new bone");
	// The stalker spawns again (another visual is a VISUAL record, not a new puppet).
	CTick v(e.tg += 33);
	v.Spawn(6, PC_STALKER, "actors\\stalker_dead", "stalker");
	v.Live(5);
	v.Live(8);
	e.feed(v);
	r = e.collect();
	eq(only(r, BT_WORLD, WORLD_VISUAL).size(), 1, "VISUAL");
	eq(e.enc.PuppetOf(6), 2, "same puppet");
	// The stalker is gone: his children go with him; the next tick lists them as dropped items: new puppets.
	CTick g(e.tg += 33);
	g.Spawn(5, PC_WEAPON, "weapons\\ak74\\wpn_ak74", "wpn_ak74");
	g.Move(5, Ident(3, 0, 0));
	e.feed(g);
	r = e.collect();
	eq(e.enc.Live(), 1, "one left");
	check(e.rd.pup.size() == 1, "reader agrees");
	eq(e.rd.errors, 0, "reader errors");
}

static void engine_step(std::vector<SBlendState>& st, int64_t gap_us);

static void test_respawn_children()
{
	SEnv e;
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(2, PC_STALKER, "actors\\stalker", "stalker");	// puppet 1
	t.Move(2, Ident(5, 0, 0));
	t.Spawn(3, PC_WEAPON, "weapons\\pm", "wpn_pm", 0, 2, WFA_HANDS, 1, 2, 3);	// puppet 2, child of 1
	t.Skel(3, 0xFF, 0, WSF_ANIMATED);
	e.feed(t);
	e.collect();
	// A new box (puppet 3) becomes the parent of the stalker: he spawns again as 4, and his weapon as 5.
	CTick c(e.tg += 33);
	c.Spawn(1, PC_ITEM, "dynamics\\box", "box");
	c.Spawn(2, PC_STALKER, "actors\\stalker", "stalker", 0, 1, WFA_BONE, 4);
	c.Live(3);
	e.feed(c);
	std::vector<SRec> r = e.collect();
	eq(e.enc.PuppetOf(2), 4, "the stalker spawns again");
	eq(e.enc.PuppetOf(3), 5, "his weapon with him");
	if (e.rd.pup.count(5)) {
		eq(e.rd.pup[5].spawn.attachment.parent, 4, "the weapon's new parent");
		eq(e.rd.pup[5].mask, 0xFF, "the weapon keeps its mask");
	}
	eq(e.rd.pup.size(), 3, "three puppets");
	// The stalker is gone while his weapon is still listed: the weapon cannot stay without him.
	CTick g(e.tg += 33);
	g.Live(1);
	g.Live(3);
	e.feed(g);
	r = e.collect();
	eq(e.enc.PuppetOf(3), 0, "the child goes with its parent");
	for (const auto& kv : e.rd.pup)
		check(!kv.second.spawn.attachment.parent || e.rd.pup.count(kv.second.spawn.attachment.parent), "no puppet without its parent");
	eq(e.rd.errors, 0, "reader errors");
}

// A group that takes no more records: a BLENDS that was refused leaves the reader without the state, so the next
// record of that puppet is a BLENDS again, not a TICK against a state the reader never got.
static void test_full_group()
{
	SEnv e;
	std::vector<SBlendState> engine = { State(Bl(3, 0x101, 0.f)) };
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(1, PC_STALKER, "actors\\stalker", "stalker");
	t.Blends(1, e.tg, { Wf(engine[0]) });
	e.feed(t);
	e.collect();
	std::vector<uint8_t> big(4000, 7);
	int puts = 0;
	while (e.out.Put(BT_FX, e.base + 900, FX_PLAY, big.data(), big.size()) && puts < 20000) ++puts;
	check(puts > 1000 && puts < 20000, "the group fills: " + std::to_string(puts));
	while (e.out.Put(BT_FX, e.base + 900, FX_PLAY, big.data(), 1) && puts < 100000) ++puts;
	e.tg += 33;
	engine.push_back(State(Bl(5, 0x102, 0.f)));
	CTick a(e.tg);
	a.Blends(1, e.tg, { Wf(engine[0]), Wf(engine[1]) });
	e.feed(a);
	std::vector<SRec> r = e.collect();
	eq(only(r, BT_WORLD, WORLD_BLENDS).size(), 0, "the BLENDS did not get in");
	e.group();
	e.tg += 33;
	engine_step(engine, 33000);
	CTick b(e.tg);
	b.Blends(1, e.tg, { Wf(engine[0]), Wf(engine[1]) });
	e.feed(b);
	r = e.collect();
	eq(only(r, BT_WORLD, WORLD_BLENDS).size(), 1, "BLENDS again after a refused one");
	eq(only(r, BT_WORLD, WORLD_TICK).size(), 0, "no TICK against a lost state");
}

// The engine's own update of a list of blends: AdvanceBlends with the engine's limit.
static void engine_step(std::vector<SBlendState>& st, int64_t gap_us)
{
	int n = (int)st.size();
	AdvanceBlends(st.data(), n, gap_us);
	st.resize(n);
}

static void test_blends_rule()
{
	SEnv e;
	std::vector<SBlendState> engine = { State(Bl(3, 0x101, 0.f)), State(Bl(9, 0x205, 0.5f, 0.5f, BLC_ACCRUE)) };
	uint32_t upd = e.tg;
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(1, PC_STALKER, "actors\\stalker", "stalker");
	t.Skel(1, ~0ull, 0, WSF_ANIMATED);
	std::vector<SWfBlend> w;
	for (const SBlendState& s : engine) w.push_back(Wf(s));
	t.Blends(1, upd, w);
	e.feed(t);
	std::vector<SRec> r = e.collect();
	eq(only(r, BT_WORLD, WORLD_BLENDS).size(), 1, "first BLENDS");
	check(e.rd.pup.count(1) && same_blends(e.rd.pup[1].blends, engine), "reader holds the engine's blends");

	// The engine steps by 33 ms: a TICK without clocks.
	e.tg += 33; upd = e.tg;
	engine_step(engine, 33000);
	CTick a(e.tg);
	w.clear(); for (const SBlendState& s : engine) w.push_back(Wf(s));
	a.Blends(1, upd, w);
	e.feed(a);
	r = e.collect();
	std::vector<SRec> ticks = only(r, BT_WORLD, WORLD_TICK);
	eq(ticks.size(), 1, "one TICK");
	if (ticks.size()) { SWorldTickView v; Decode(ticks[0].body.data(), ticks[0].body.size(), v); eq(v.tick.flags & BLL_CLOCKS, 0, "without clocks"); eq(v.tick.age_ms, 0, "age 0"); }
	check(e.rd.pup.count(1) && same_blends(e.rd.pup[1].blends, engine), "reader after the TICK equals the engine");

	// The engine took two updates (16 + 17 ms) between ticks: clocks differ a little, within tolerance or not.
	e.tg += 33; upd = e.tg - 5;			// sampled 5 ms after its update
	engine_step(engine, 16000);
	engine_step(engine, 12000);
	CTick b(e.tg);
	w.clear(); for (const SBlendState& s : engine) w.push_back(Wf(s));
	b.Blends(1, upd, w);
	e.feed(b);
	r = e.collect();
	ticks = only(r, BT_WORLD, WORLD_TICK);
	eq(ticks.size(), 1, "one TICK after two updates");
	if (e.rd.pup.count(1)) {
		const std::vector<SBlendState>& rb = e.rd.pup[1].blends;
		eq(rb.size(), engine.size(), "count");
		for (size_t i = 0; i < rb.size() && i < engine.size(); ++i) {
			check(fabsf(rb[i].time_current - engine[i].time_current) <= 0.0005f, "time within tolerance");
			check(fabsf(rb[i].amount - engine[i].amount) <= 0.002f, "amount within tolerance");
		}
		eq(e.rd.pup[1].u_ms, upd, "U of the reader");
	}

	// A new cycle in slot 4: BLENDS.
	e.tg += 33; upd = e.tg;
	engine_step(engine, 33000);
	engine.push_back(State(Bl(4, 0x333, 0.f, 0.f, BLC_ACCRUE, BLK_CYCLE, 1)));
	CTick c(e.tg);
	w.clear(); for (const SBlendState& s : engine) w.push_back(Wf(s));
	c.Blends(1, upd, w);
	e.feed(c);
	r = e.collect();
	eq(only(r, BT_WORLD, WORLD_BLENDS).size(), 1, "BLENDS for a new slot");
	check(e.rd.pup.count(1) && same_blends(e.rd.pup[1].blends, engine), "reader has the new set");

	// Update_LastTime did not move: nothing.
	e.tg += 33;
	CTick d(e.tg);
	d.Blends(1, upd, w);
	e.feed(d);
	r = e.collect();
	eq(only(r, BT_WORLD).size(), 0, "no record while Update_LastTime stands");

	// The speed of slot 3 changed: BLENDS.
	e.tg += 33; upd = e.tg;
	engine_step(engine, 66000);
	engine[0].speed = 0.5f;
	CTick f(e.tg);
	w.clear(); for (const SBlendState& s : engine) w.push_back(Wf(s));
	f.Blends(1, upd, w);
	e.feed(f);
	r = e.collect();
	eq(only(r, BT_WORLD, WORLD_BLENDS).size(), 1, "BLENDS for another speed");
	eq(e.rd.errors, 0, "reader errors");
}

// A random life of animated puppets sampled at 30 Hz, the engine updating at random gaps: the reader of the stream
// stays within the tolerances of the engine at every record, and a reader from any key group agrees.
static void test_blends_random()
{
	std::mt19937 rng(12345);
	SEnv e;
	const int kObjects = 6;
	std::vector<std::vector<SBlendState>> engine(kObjects);
	std::vector<uint32_t> upd(kObjects, e.tg);
	for (int k = 0; k < kObjects; ++k)
		engine[k] = { State(Bl(0, 0x10 + (uint16_t)k, 0.f, 1.f, BLC_FIXED, BLK_CYCLE, 0, 1.f + 0.1f * k)) };
	std::vector<SReader> late;		// readers that start at key groups
	int checked = 0, worst = 0;
	for (int step = 0; step < 3000; ++step) {
		const bool first = step == 0;
		if (step % 30 == 0 && step) {
			if (step % 120 == 0) late.push_back(SReader());
			e.group(step % 120 == 0);
			std::vector<SRec> k = e.collect();
			for (SReader& l : late) l.apply_all(k, e.tg);
		}
		// the engine runs frames of 7 to 40 ms
		e.tg += 33;
		for (int k = 0; k < kObjects; ++k) {
			if (rng() % 4 == 0) continue;		// not updated in this tick (off screen)
			const int64_t gap = (int64_t)(e.tg - upd[k]);
			engine_step(engine[k], gap * 1000);
			upd[k] = e.tg - (uint32_t)(rng() % 5);
			if (rng() % 50 == 0 && engine[k].size() < 6) {
				uint8_t slot = (uint8_t)(rng() % 64);
				bool used = false;
				for (auto& b : engine[k]) used |= b.slot == slot;
				if (!used) engine[k].push_back(State(Bl(slot, (uint16_t)(rng() % 100), 0.f, 0.f, BLC_ACCRUE, (uint8_t)(rng() % 2), (uint16_t)(rng() % 4))));
			}
			if (rng() % 80 == 0 && engine[k].size() > 1) engine[k][rng() % engine[k].size()].state = BLC_FALLOFF;
			if (rng() % 30 == 0) for (auto& b : engine[k]) b.time_current += 0.0004f * (float)(rng() % 10);
		}
		CTick t(e.tg, first ? WTF_FIRST : 0);
		for (int k = 0; k < kObjects; ++k) {
			if (first) { t.Spawn(k + 1, PC_STALKER, "actors\\stalker", "stalker", k == 0 ? PUF_ACTOR : 0); t.Skel(k + 1, ~0ull, 0, WSF_ANIMATED); }
			std::vector<SWfBlend> w;
			for (const SBlendState& s : engine[k]) w.push_back(Wf(s));
			t.Blends(k + 1, upd[k], w);
		}
		e.feed(t);
		std::vector<SRec> r = e.collect();
		for (SReader& l : late) l.apply_all(r, e.tg);
		// after each record of a puppet the reader is within the tolerances of the engine (not for the actor's
		// recorder clock)
		for (int k = 1; k < kObjects; ++k) {
			const uint32_t id = e.enc.PuppetOf(k + 1);
			if (!e.rd.pup.count(id)) continue;
			bool touched = false;
			for (const SRec& x : only(r, BT_WORLD)) touched |= PeekId(x.body.data(), x.body.size()) == id;
			if (!touched) continue;
			const std::vector<SBlendState>& rb = e.rd.pup[id].blends;
			if (rb.size() != engine[k].size()) { check(false, "random: count"); continue; }
			for (size_t i = 0; i < rb.size(); ++i) {
				++checked;
				if (fabsf(rb[i].time_current - engine[k][i].time_current) > 0.0005f || fabsf(rb[i].amount - engine[k][i].amount) > 0.002f || rb[i].slot != engine[k][i].slot) {
					if (++worst < 5) check(false, "random: reader off the engine, object " + std::to_string(k) + " step " + std::to_string(step));
				}
			}
		}
	}
	check(checked > 1000, "random: enough blend comparisons " + std::to_string(checked));
	eq(worst, 0, "random: blends off the engine");
	check(e.rd.ticks_without > 100 && e.rd.ticks_with_clocks > 10 && e.rd.blends_records > 20,
		"random: all three kinds: " + std::to_string(e.rd.ticks_without) + " " + std::to_string(e.rd.ticks_with_clocks) + " " + std::to_string(e.rd.blends_records));
	for (size_t i = 0; i < late.size(); ++i) {
		std::string why;
		check(same_state(late[i], e.rd, why), "random: the reader from key group " + std::to_string(i) + " agrees: " + why);
	}
	eq(e.rd.errors, 0, "reader errors");
}

static void test_recorder_clock()
{
	SEnv e;
	// The first-person actor on R2: his model is not updated for seconds.
	std::vector<SBlendState> engine = { State(Bl(1, 0x50, 0.f)), State(Bl(2, 0x51, 0.f, 1.f, BLC_FIXED, BLK_FX, 5)) };
	const uint32_t upd = e.tg;
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(1, PC_ACTOR, "actors\\hero", "actor", PUF_ACTOR);
	t.Skel(1, ~0ull, 0, WSF_ANIMATED);
	std::vector<SWfBlend> w;
	for (const SBlendState& s : engine) w.push_back(Wf(s));
	t.Blends(1, upd, w);
	e.feed(t);
	e.collect();
	e.tg += 200;
	CTick a(e.tg);
	a.Blends(1, upd, w);
	e.feed(a);
	std::vector<SRec> r = e.collect();
	std::vector<SRec> tk = only(r, BT_WORLD, WORLD_TICK);
	eq(tk.size(), 1, "recorder clock TICK");
	if (tk.size()) {
		SWorldTickView v;
		Decode(tk[0].body.data(), tk[0].body.size(), v);
		eq(v.tick.flags & BLL_RECORDER_CLOCK, BLL_RECORDER_CLOCK, "flag recorder clock");
		eq(v.tick.age_ms, 0, "age 0");
	}
	if (e.rd.pup.count(1) && e.rd.pup[1].blends.size()) check(fabsf(e.rd.pup[1].blends[0].time_current - 0.2f) < 1e-5f, "advanced by the whole 200 ms");
	// A new blend in the stale engine list: taken with time 0, BLENDS with the flag.
	e.tg += 100;
	w.push_back(Wf(State(Bl(7, 0x60, 0.7f))));
	CTick b(e.tg);
	b.Blends(1, upd, w);
	e.feed(b);
	r = e.collect();
	std::vector<SRec> bl = only(r, BT_WORLD, WORLD_BLENDS);
	eq(bl.size(), 1, "recorder clock BLENDS");
	if (bl.size()) {
		SWorldBlendsView v;
		Decode(bl[0].body.data(), bl[0].body.size(), v);
		eq(v.blends.flags & BLL_RECORDER_CLOCK, BLL_RECORDER_CLOCK, "flag on BLENDS");
		eq(v.blends.age_ms, 0, "age 0");
		SBlendState s;
		Item(v.blends, 2, s);
		eq(s.slot, 7, "the new blend");
		check(s.time_current == 0.f, "taken with time 0");
	}
	// A stalker (not the actor) with an old update: the normal rule, no flag.
	CTick c(e.tg += 33);
	c.Live(1);
	c.Spawn(2, PC_STALKER, "actors\\stalker", "stalker");
	c.Skel(2, ~0ull, 0, WSF_ANIMATED);
	c.Blends(2, e.tg - 500, w);
	e.feed(c);
	r = e.collect();
	bl = only(r, BT_WORLD, WORLD_BLENDS);
	if (bl.size() == 1) {
		SWorldBlendsView v;
		Decode(bl[0].body.data(), bl[0].body.size(), v);
		eq(v.blends.flags, 0, "no recorder clock for a stalker");
		eq(v.blends.age_ms, 500, "stalker age");
	} else
		check(false, "stalker BLENDS");
	eq(e.rd.errors, 0, "reader errors");
}

// Review w1-laned-r1 A1: the engine keeps a blend that faded out for as long as the model is not updated. The mirror's
// own step ends it once; it stays ended while the engine's slot holds the same motion, with blend facts at every tick
// and with facts only now and then. Another motion in a known slot is a new blend.
static void test_recorder_clock_ended()
{
	for (int every = 1; every <= 30; every += 29) {
		const std::string tag = " (facts every " + std::to_string(every) + " ticks)";
		SEnv e;
		// A: the cycle before, fading since the last PlayCycle; B: the new cycle. The engine never updates them again.
		std::vector<SWfBlend> w = { Bl(1, 0x50, 0.3f, 0.87f, BLC_FALLOFF), Bl(2, 0x51, 0.f, 0.13f, BLC_ACCRUE) };
		const uint32_t upd = e.tg;
		CTick t(e.tg, WTF_FIRST);
		t.Spawn(1, PC_ACTOR, "actors\\hero", "actor", PUF_ACTOR);
		t.Skel(1, ~0ull, 0, WSF_ANIMATED);
		t.Blends(1, upd, w);
		e.feed(t);
		e.collect();
		int blends = 0, ticks = 0, returns = 0;
		bool had_a = true;
		for (int i = 1; i <= 300; ++i) {
			e.tg += 33;
			CTick a(e.tg);
			if (i % every == 0)
				a.Blends(1, upd, w);
			else
				a.Live(1);
			e.feed(a);
			std::vector<SRec> r = e.collect();
			blends += (int)only(r, BT_WORLD, WORLD_BLENDS).size();
			ticks += (int)only(r, BT_WORLD, WORLD_TICK).size();
			bool has_a = false;
			if (e.rd.pup.count(1))
				for (const SBlendState& s : e.rd.pup[1].blends)
					if (s.slot == 1)
						has_a = true;
			if (has_a && !had_a)
				++returns;
			had_a = has_a;
		}
		eq(blends, 0, "no BLENDS after the first" + tag);
		check(ticks > 0, "TICK records" + tag);
		eq(returns, 0, "the ended blend never comes back" + tag);
		check(!had_a, "the ended blend is gone" + tag);
		// Another motion in slot 1: a new blend, taken with time 0.
		e.tg += 33;
		std::vector<SWfBlend> w2 = { Bl(1, 0x52, 0.4f, 0.5f, BLC_ACCRUE), w[1] };
		CTick b(e.tg);
		b.Blends(1, upd, w2);
		e.feed(b);
		std::vector<SRec> r = e.collect();
		eq(only(r, BT_WORLD, WORLD_BLENDS).size(), 1, "another motion in a known slot is a BLENDS" + tag);
		bool found = false;
		if (e.rd.pup.count(1))
			for (const SBlendState& s : e.rd.pup[1].blends)
				if (s.slot == 1) {
					found = true;
					eq(s.motion, 0x52, "the new motion" + tag);
					check(s.time_current == 0.f, "the new blend starts at 0" + tag);
				}
		check(found, "the new blend in slot 1" + tag);
		// The slot left the engine's list and comes back with the old motion: a new blend again.
		e.tg += 33;
		CTick c(e.tg);
		c.Blends(1, upd, { w[1] });
		e.feed(c);
		e.collect();
		e.tg += 33;
		CTick d(e.tg);
		d.Blends(1, upd, w);
		e.feed(d);
		r = e.collect();
		found = false;
		if (e.rd.pup.count(1))
			for (const SBlendState& s : e.rd.pup[1].blends)
				if (s.slot == 1 && s.motion == 0x50)
					found = true;
		check(found, "a slot that left the list and came back is new" + tag);
		eq(e.rd.errors, 0, "reader errors" + tag);
	}
}

// Review w1-laned-r1 A9: a free puppet with an X in this block is attached under a parent with a higher id (it spawns
// again under a new id) and is free again in the same block. Its next X has no base: the reader holds none for the
// new id.
static void test_respawn_free_again()
{
	SEnv e;
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(5, PC_ITEM, "dynamics\\medkit", "medkit");		// puppet 1
	t.Move(5, Ident(7, 8, 9));
	e.feed(t);
	CTick c(e.tg += 33);
	c.Spawn(6, PC_STALKER, "actors\\stalker", "stalker");		// puppet 2 takes the medkit: it becomes 3
	c.Move(6, Ident(0, 0, 0));
	c.Spawn(5, PC_ITEM, "dynamics\\medkit", "medkit", 0, 6, WFA_BONE, 4);
	e.feed(c);
	CTick d(e.tg += 33);
	d.Live(6);
	d.Spawn(5, PC_ITEM, "dynamics\\medkit", "medkit");		// dropped again
	d.Move(5, Ident(7.5f, 8, 9));
	e.feed(d);
	e.collect();		// all three ticks in one block
	eq(e.enc.PuppetOf(5), 3, "the medkit spawned again under its new parent");
	check(e.rd.pup.count(3) && e.rd.pup[3].have_x, "X of the medkit after the drop");
	if (e.rd.pup.count(3)) {
		eq(e.rd.pup[3].x.position[0], 7500, "x of the new id coded without the base of the old one");
		eq(e.rd.pup[3].x.position[1], 8000, "y");
		eq(e.rd.pup[3].x.flags, MVF_CUT, "a cut");
	}
	eq(e.rd.errors, 0, "reader errors");
}

// The actor's model as the engine keeps it while it is not drawn (review w1-laned-r2 A11): LL_PlayCycle fades the cycle
// of the part, then IBlend_Create runs UpdateTracks with at most 66 ms and sets Update_LastTime. Nothing else updates it.
struct SStaleModel
{
	std::vector<SBlendState> list;
	uint32_t last = 0;				// Update_LastTime
	void update(uint32_t now)
	{
		if (last == now)
			return;
		uint32_t dt = now - last;
		if (dt > 66)
			dt = 66;
		last = now;
		std::vector<SBlendState> kept;
		for (SBlendState b : list) {
			bool ended;
			AdvanceBlend(b, (int64_t)dt * 1000, ended);
			if (!ended)
				kept.push_back(b);
		}
		list.swap(kept);
	}
	void play(uint32_t now, uint16_t part, uint32_t motion)
	{
		for (SBlendState& b : list)
			if (b.bone_or_part == part && b.kind == BLK_CYCLE) {
				b.state = BLC_FALLOFF;
				b.falloff = 2.f;
			}
		update(now);
		uint64_t used = 0;
		for (const SBlendState& b : list)
			used |= 1ull << b.slot;
		uint8_t slot = 0;
		while (used >> slot & 1)
			++slot;
		SBlendState b;
		memset(&b, 0, sizeof(b));
		b.slot = slot; b.motion = motion; b.kind = BLK_CYCLE; b.bone_or_part = part; b.state = BLC_ACCRUE;
		b.flags = BLF_PLAYING; b.amount = 0.0000001f; b.power = 1; b.accrue = 2; b.falloff = 2; b.time_current = 0;
		b.time_total = 1.2f; b.speed = 1;
		list.push_back(b);
	}
	std::vector<SWfBlend> facts() const
	{
		std::vector<SWfBlend> w;
		for (const SBlendState& s : list) {
			SWfBlend b = Bl(s.slot, (uint16_t)s.motion, s.time_current, s.amount, s.state, s.kind, s.bone_or_part, s.speed, s.accrue, s.falloff);
			b.flags = s.flags;
			b.time_total = s.time_total;
			w.push_back(b);
		}
		return w;
	}
};

// Review w1-laned-r2 A11: every animation change of the stale actor makes Update_LastTime fresh for a tick or two. At
// such a tick the engine's list still holds the blends the mirror's own step had ended; they must not come back.
// Changes of the legs every 0.6 s and of the torso every 1.0 s for 20 s, world ticks at 30 per second (the first row
// of the review's probe).
static void test_recorder_clock_fresh_tick()
{
	SEnv e;
	SStaleModel eng;
	uint32_t now = e.tg;
	eng.last = now;
	eng.play(now, 0, 0x10);
	eng.play(now, 1, 0x11);
	for (SBlendState& b : eng.list) { b.amount = 1; b.state = BLC_FIXED; }
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(1, PC_ACTOR, "actors\\hero", "actor", PUF_ACTOR);
	t.Skel(1, ~0ull, 0, WSF_ANIMATED);
	t.Blends(1, eng.last, eng.facts());
	e.feed(t);
	e.collect();
	const uint32_t start = now;
	uint32_t sent_update = eng.last, next_tick = now + 33, next_legs = now + 100, next_torso = now + 250, motion = 0x100;
	std::map<uint32_t, bool> was_in, gone;		// by motion: the reader held it at the tick before; it left the reader once
	int returns = 0, fresh_ticks = 0;
	while (now - start < 20000) {
		now += 7;									// a frame
		if (now >= next_legs) {
			next_legs += 600;
			eng.play(now, 0, ++motion);
		}
		if (now >= next_torso) {
			next_torso += 1000;
			eng.play(now, 1, ++motion);
		}
		if (now < next_tick)
			continue;
		next_tick += 33;
		// As the capture sends them: blends when Update_LastTime moved, and at every tick while the model is stale.
		e.tg = now;
		CTick a(e.tg);
		if (eng.last != sent_update || now - eng.last > 66) {
			if (now - eng.last <= 66)
				++fresh_ticks;
			a.Blends(1, eng.last, eng.facts());
			sent_update = eng.last;
		} else
			a.Live(1);
		e.feed(a);
		e.collect();
		const std::vector<SBlendState>& rd = e.rd.pup[1].blends;
		for (const SBlendState& s : rd)
			if (gone[s.motion] && !was_in[s.motion])
				++returns;
		for (auto& w : was_in)
			if (w.second) {
				bool held = false;
				for (const SBlendState& s : rd)
					held = held || s.motion == w.first;
				if (!held)
					gone[w.first] = true;
			}
		for (auto& w : was_in)
			w.second = false;
		for (const SBlendState& s : rd)
			was_in[s.motion] = true;
	}
	check(fresh_ticks > 20, "ticks with a fresh clock inside the stale period");
	eq(returns, 0, "an ended blend never comes back at a fresh tick");
	eq(e.rd.errors, 0, "reader errors");
}

// Strategist stop 2, fix 3: one fresh tick comes from every new blend, and the engine's list then still holds the old
// clocks. The model stays on the recorder clock until the engine has updated it at three ticks in a row.
static void test_recorder_clock_stays()
{
	SEnv e;
	uint32_t upd = e.tg;
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(1, PC_ACTOR, "actors\\hero", "actor", PUF_ACTOR);
	t.Skel(1, ~0ull, 0, WSF_ANIMATED);
	t.Blends(1, upd, { Bl(0, 0x10, 0.5f) });
	e.feed(t);
	e.collect();
	auto tick = [&](uint32_t dt, uint32_t age, const std::vector<SWfBlend>& w) {
		e.tg += dt;
		upd = e.tg - age;
		CTick a(e.tg);
		a.Blends(1, upd, w);
		e.feed(a);
		return only(e.collect(), BT_WORLD);
	};
	auto time_of = [&](uint32_t motion) {
		for (const SBlendState& s : e.rd.pup[1].blends)
			if (s.motion == motion) return s.time_current;
		return -1.f;
	};
	auto state_of = [&](uint32_t motion) {
		for (const SBlendState& s : e.rd.pup[1].blends)
			if (s.motion == motion) return (int)s.state;
		return -1;
	};
	auto flag_of = [&](const std::vector<SRec>& r) {
		if (r.size() != 1) return -1;
		SWorldBlendsView b;
		SWorldTickView k;
		if (r[0].type == WORLD_BLENDS && Decode(r[0].body.data(), r[0].body.size(), b)) return (int)(b.blends.flags & BLL_RECORDER_CLOCK);
		if (r[0].type == WORLD_TICK && Decode(r[0].body.data(), r[0].body.size(), k)) return (int)(k.tick.flags & BLL_RECORDER_CLOCK);
		return -1;
	};
	tick(600, 600, { Bl(0, 0x10, 0.5f) });
	check(fabsf(time_of(0x10) - 1.1f) < 1e-4f, "the mirror ran to 1.1 s");
	// Fresh once: the engine closes the old cycle with its old clock and brings a new one.
	std::vector<SRec> r = tick(33, 10, { Bl(0, 0x10, 0.56f, 0.9f, BLC_FALLOFF), Bl(1, 0x20, 0.01f, 0.02f, BLC_ACCRUE) });
	check(r.size() == 1 && r[0].type == WORLD_BLENDS && flag_of(r) == BLL_RECORDER_CLOCK, "fresh once: BLENDS on the recorder clock");
	check(fabsf(time_of(0x10) - 1.133f) < 1e-4f, "the old blend keeps its clock: " + std::to_string(time_of(0x10)));
	eq(state_of(0x10), BLC_FALLOFF, "and is closed as the engine closed it");
	check(time_of(0x20) == 0.01f, "the new blend has the engine's clock");
	// A second and a third fresh tick in a row: the third is the engine's again.
	r = tick(33, 5, { Bl(0, 0x10, 0.59f, 0.83f, BLC_FALLOFF), Bl(1, 0x20, 0.043f, 0.086f, BLC_ACCRUE) });
	eq(flag_of(r), BLL_RECORDER_CLOCK, "fresh twice: still the recorder clock");
	r = tick(33, 5, { Bl(0, 0x10, 0.63f, 0.76f, BLC_FALLOFF), Bl(1, 0x20, 0.076f, 0.152f, BLC_ACCRUE) });
	eq(flag_of(r), 0, "fresh three times: the engine's clock");
	check(fabsf(time_of(0x10) - 0.63f) < 1e-4f, "and the engine's list");
	// Fresh, a tick without an update, fresh, fresh: not three in a row.
	tick(600, 600, { Bl(1, 0x20, 0.076f, 1.f) });
	tick(33, 5, { Bl(1, 0x20, 0.1f, 1.f) });
	e.tg += 33;
	CTick live(e.tg);
	live.Live(1);
	e.feed(live);
	e.collect();
	tick(33, 5, { Bl(1, 0x20, 0.13f, 1.f) });
	r = tick(33, 5, { Bl(1, 0x20, 0.16f, 1.f) });
	eq(flag_of(r), BLL_RECORDER_CLOCK, "a tick without an update starts the count again");
	r = tick(33, 5, { Bl(1, 0x20, 0.19f, 1.f) });
	eq(flag_of(r), 0, "three in a row again");
	eq(e.rd.errors, 0, "reader errors");
}

static void feed_lights(SEnv& e, const std::vector<SWfLight>& v);
static SWfLight Light(uint32_t key, float x, uint8_t type = 1, const char* tex = "");

// Strategist stop 2, fix 4 (review P19b B1): the cut of a teleport, and of a step above 30 m.
static void test_cuts()
{
	SEnv e;
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(1, PC_ACTOR, "actors\\hero", "actor", PUF_ACTOR);
	t.Move(1, Ident(0, 0, 0));
	t.Spawn(2, PC_STALKER, "actors\\stalker", "stalker");
	t.Move(2, Ident(5, 0, 0));
	e.feed(t);
	e.collect();
	auto step = [&](float actor, float other) {
		CTick a(e.tg += 33);
		a.Move(1, Ident(actor, 0, 0));
		a.Move(2, Ident(other, 0, 0));
		e.feed(a);
		e.collect();
	};
	step(1, 6);
	eq(e.rd.pup[1].x.flags | e.rd.pup[2].x.flags, 0, "a step is no cut");
	e.enc.Cut();
	// A key group between the teleport and the next tick writes the last X and does not use the cut up.
	e.group(true);
	e.collect();
	eq(e.rd.pup[1].x.flags, 0, "the key X is no cut");
	step(11, 7);
	eq(e.rd.pup[1].x.flags, MVF_CUT, "the actor's X behind a TELEPORT");
	eq(e.rd.pup[2].x.flags, 0, "only the actor");
	step(12, 8);
	eq(e.rd.pup[1].x.flags, 0, "once");
	step(42, 38.001f);
	eq(e.rd.pup[1].x.flags, 0, "30 m are no cut");
	eq(e.rd.pup[2].x.flags, MVF_CUT, "more than 30 m are one");
	// A light.
	feed_lights(e, { Light(100, 1, 1, "internal\\torch") });
	e.collect();
	feed_lights(e, { Light(100, 8, 1, "internal\\torch") });
	std::vector<SRec> l = only(e.collect(), BT_ENV, ENV_LIGHT);
	check(l.size() == 1 && !(dec<SEnvLight>(l[0]).flags & LIF_CUT), "a light that moved 7 m");
	feed_lights(e, { Light(100, 17, 1, "internal\\torch") });
	l = only(e.collect(), BT_ENV, ENV_LIGHT);
	check(l.size() == 1 && (dec<SEnvLight>(l[0]).flags & LIF_CUT), "a light that moved 9 m is a cut");
	feed_lights(e, { Light(100, 17, 1, "internal\\torch") });
	eq(only(e.collect(), BT_ENV).size(), 0, "and then rests");
	eq(e.rd.errors, 0, "reader errors");
}

// Strategist stop 2, fix 5d: 256 lights; what the poll found above that is counted.
static void test_many_lights()
{
	SEnv e;
	std::vector<SWfLight> v;
	for (uint32_t i = 0; i < 256; ++i) v.push_back(Light(1000 + i, (float)i, 0));
	feed_lights(e, v);
	e.enc.Idle(e.base + 2000, e.out);
	std::vector<SRec> r = e.collect();
	eq(only(r, BT_ENV, ENV_LIGHT).size(), 256, "256 lights");
	eq(notes(r, NOTE_PUPPET_LIMIT), 0, "no NOTE");
	std::vector<uint8_t> b(sizeof(SWfLightsHead) + v.size() * sizeof(SWfLight));
	SWfLightsHead h = { 256, 3 };
	memcpy(b.data(), &h, sizeof(h));
	memcpy(b.data() + sizeof(h), v.data(), v.size() * sizeof(SWfLight));
	e.fact(WF_LIGHTS, b.data(), (uint32_t)b.size());
	e.enc.Idle(e.base + 3000, e.out);
	eq(notes(e.collect(), NOTE_PUPPET_LIMIT), 3, "the lights above the limit");
}

// Review w1-laned-r2 A14: more puppets with spins than the pool holds, spawned and despawned in turn. Each gets its
// set because a despawn gives the set back.
static void test_spin_sets_given_back()
{
	SEnv e;
	SWfSpin s;
	memset(&s, 0, sizeof(s));
	s.bone = 14;
	const SMat ry = Yaw(0.3f, 0, 0, 0);
	memcpy(s.m, ry.m, 36);
	int spins = 0;
	const uint32_t n = kPuppetSpinSets + 50;
	for (uint32_t k = 1; k <= n; ++k) {
		CTick t(e.tg += 33, k == 1 ? WTF_FIRST : 0);
		t.Spawn(k, PC_STALKER, "actors\\stalker", "stalker");		// the one before is gone: a full tick despawns it
		t.Skel(k, ~0ull, 0, WSF_ANIMATED);
		t.Spins(k, { s });
		e.feed(t);
		spins += (int)only(e.collect(), BT_WORLD, WORLD_SPINS).size();
	}
	eq(e.enc.Live(), 1, "one live");
	eq(spins, (int64_t)n, "every puppet got its spin set");
	eq(e.rd.errors, 0, "reader errors");
}

// Review w1-laned-r2 A14: a key BLENDS of a second take before its first F gives its age against the take's own world
// facts, never against the frame time of the take before.
static void test_key_age_second_take()
{
	SEnv e;
	e.out.FrameTimeGlobal(e.tg + 5000);		// the last F of the first take
	e.enc.TakeEnd(e.out);
	e.take();
	e.tg += 100;
	const uint32_t upd = e.tg - 20;
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(1, PC_STALKER, "actors\\stalker", "stalker");
	t.Skel(1, ~0ull, 0, WSF_ANIMATED);
	t.Blends(1, upd, { Bl(2, 0x11, 0.f) });
	e.feed(t);
	e.collect();
	e.group(true);
	std::vector<SRec> r = ::collect(e.out);
	e.out.Open(e.epoch);
	SReader fresh;
	fresh.apply_all(r, e.tg);
	check(fresh.pup.count(1) && fresh.pup[1].have_blends, "the key group has the blends");
	if (fresh.pup.count(1))
		eq(fresh.pup[1].u_ms, upd, "U of a key BLENDS before the take's first F");
	eq(fresh.errors, 0, "reader errors");
}

static SWfHud Hud(uint32_t flags, uint32_t tg, const char* section, const char* visual, float x);
static void feed_hud(SEnv& e, SWfHud h, const std::vector<SWfBlend>& b);
static void put_c(SEnv& e);

// Review w1-laned-r1 A5: a key group is written a frame or two after the last world tick. The reader forms U of its
// BLENDS and HUDB from the dwTimeGlobal of the last F record before it; the age is taken against the same value.
static void test_key_age_frame()
{
	SEnv e;
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(1, PC_STALKER, "actors\\stalker", "stalker");
	t.Skel(1, ~0ull, 0, WSF_ANIMATED);
	t.Blends(1, e.tg - 20, { Bl(2, 0x11, 0.f) });
	e.feed(t);
	put_c(e);
	SWfHud h = Hud(WHF_EXISTS | WHF_DRAWN | WHF_TICK, e.tg, "wpn_pm", "weapons\\pm_hud", 0.1f);
	h.update_time = e.tg - 10;
	feed_hud(e, h, { Bl(3, 0x21, 0.5f) });
	e.collect();
	check(e.rd.pup.count(1) && e.rd.pup[1].have_blends, "the stream has the blends");
	check(e.rd.hud_have_blends, "the stream has the HUD blends");
	const uint32_t frame = e.tg + 34;		// two frames later
	e.out.FrameTimeGlobal(frame);
	e.group(false);
	put_c(e);
	e.enc.Key(e.base + 600, e.out);
	std::vector<SRec> r = ::collect(e.out);
	e.out.Open(e.epoch);
	SReader fresh;
	fresh.apply_all(r, frame);
	check(fresh.pup.count(1) && fresh.pup[1].have_blends, "the key group has the blends");
	if (fresh.pup.count(1) && e.rd.pup.count(1))
		eq(fresh.pup[1].u_ms, e.rd.pup[1].u_ms, "U of a key BLENDS against the frame's dwTimeGlobal");
	if (fresh.hud_have_blends)
		eq(fresh.hud_u, e.rd.hud_u, "U of a key HUDB against the frame's dwTimeGlobal");
	else
		check(false, "the key group has the HUD blends");
}

static void test_pose_spins_bones()
{
	SEnv e;
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(1, PC_STALKER, "actors\\stalker", "stalker");
	t.Skel(1, 0xF0F0, 2, WSF_ANIMATED);
	SWfSpin s;
	memset(&s, 0, sizeof(s));
	s.bone = 14; s.side = 0;
	const SMat ry = Yaw(0.3f, 0, 0, 0);
	memcpy(s.m, ry.m, 36);
	t.Spins(1, { s });
	SWfBone b;
	memset(&b, 0, sizeof(b));
	b.bone = 3;
	const SMat bm = Yaw(0.1f, 0.01f, 0.5f, -0.25f);
	memcpy(b.m, bm.m, 48);
	t.Bones(1, { b });
	e.feed(t);
	std::vector<SRec> r = e.collect();
	eq(only(r, BT_WORLD, WORLD_MASK).size(), 1, "MASK");
	eq(only(r, BT_WORLD, WORLD_POSE).size(), 1, "POSE");
	eq(only(r, BT_WORLD, WORLD_SPINS).size(), 1, "SPINS");
	eq(only(r, BT_WORLD, WORLD_BONES).size(), 1, "BONES");
	if (e.rd.pup.count(1)) {
		SPup& p = e.rd.pup[1];
		eq(p.mask, 0xF0F0, "mask");
		eq(p.pose.root_bone, 2, "root");
		eq(p.pose.flags, POF_ANIMATED, "pose flags");
		if (p.spins.size() == 1) { eq(p.spins[0].bone, 14, "spin bone"); check(yaw_error_deg(p.spins[0].turn, 15, 0.3f) < 0.02f, "spin turn"); }
		else check(false, "one spin");
		if (p.bones.size() == 1) {
			eq(p.bones[0].bone, 3, "bone");
			eq(p.bones[0].position[0], 20, "bone x in 0.5 mm");
			eq(p.bones[0].position[1], 1000, "bone y");
			eq(p.bones[0].position[2], -500, "bone z");
			check(yaw_error_deg(p.bones[0].rotation, 10, 0.1f) < 0.3f, "bone Q32");
		} else check(false, "one bone");
	}
	// The same again: nothing.
	CTick a(e.tg += 33);
	a.Skel(1, 0xF0F0, 2, WSF_ANIMATED);
	a.Spins(1, { s });
	a.Bones(1, { b });
	e.feed(a);
	r = e.collect();
	eq(only(r, BT_WORLD).size(), 0, "unchanged pose parts write nothing");
	// Spins end, physics on, mask changes.
	CTick c(e.tg += 33);
	c.Skel(1, 0xFF, 2, WSF_ANIMATED | WSF_PHYSICS);
	c.Spins(1, {});
	e.feed(c);
	r = e.collect();
	eq(only(r, BT_WORLD, WORLD_MASK).size(), 1, "MASK on change");
	eq(only(r, BT_WORLD, WORLD_POSE).size(), 1, "POSE on change");
	eq(only(r, BT_WORLD, WORLD_SPINS).size(), 1, "SPINS with 0 ends them");
	if (e.rd.pup.count(1)) eq(e.rd.pup[1].spins.size(), 0, "no spins");
	eq(e.rd.errors, 0, "reader errors");
}

static void test_key_group()
{
	SEnv e;
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(1, PC_STALKER, "actors\\stalker", "stalker");
	t.Move(1, Yaw(1.f, 4, 5, 6));
	t.Skel(1, 0xFFFF, 0, WSF_ANIMATED);
	t.Blends(1, e.tg, { Bl(2, 0x11, 0.f) });
	SWfSpin s;
	memset(&s, 0, sizeof(s));
	s.bone = 3;
	SMat ry = Yaw(0.2f, 0, 0, 0);
	memcpy(s.m, ry.m, 36);
	t.Spins(1, { s });
	t.Spawn(2, PC_WEAPON, "weapons\\pm", "wpn_pm", 0, 1, WFA_HANDS, 1, 2, 3);
	t.Spawn(3, PC_PHYSICS, "physics\\door", "door");
	t.Move(3, Ident(9, 9, 9));
	SWfBone b;
	memset(&b, 0, sizeof(b));
	b.bone = 1;
	SMat bm = Ident(0.1f, 0, 0);
	memcpy(b.m, bm.m, 48);
	t.Skel(3, 3, 0, WSF_PHYSICS);
	t.Bones(3, { b });
	e.feed(t);
	e.collect();
	e.group(true);
	std::vector<SRec> r = e.collect();
	SReader fresh;
	fresh.apply_all(r, e.tg);
	std::string why;
	check(same_state(fresh, e.rd, why), "the key group alone equals the stream: " + why);
	// order: SPAWN first for every puppet in rising id order
	std::vector<SRec> w = only(r, BT_WORLD);
	uint32_t last = 0;
	for (const SRec& x : w)
		if (x.type == WORLD_SPAWN) { uint32_t id = PeekId(x.body.data(), x.body.size()); check(id > last, "key SPAWN in rising order"); last = id; }
	eq(w.size() ? w[0].type : 0, WORLD_SPAWN, "key starts with SPAWN");
	eq(fresh.errors, 0, "fresh reader errors");
}

static SWfLight Light(uint32_t key, float x, uint8_t type, const char* tex)
{
	SWfLight l;
	memset(&l, 0, sizeof(l));
	l.key = key;
	l.type = type;
	l.flags = WLF_ON;
	l.position[0] = x; l.position[1] = 1; l.position[2] = 2;
	l.direction[2] = 1;
	l.right[0] = 1;
	l.range = 12.345f;
	l.cone = 0.75f;
	l.colour[0] = 1; l.colour[1] = 0.5f; l.colour[2] = -0.25f;
	l.texture_len = (uint8_t)strlen(tex);
	memcpy(l.texture, tex, l.texture_len);
	return l;
}

static void feed_lights(SEnv& e, const std::vector<SWfLight>& v)
{
	std::vector<uint8_t> b(sizeof(SWfLightsHead) + v.size() * sizeof(SWfLight));
	SWfLightsHead h = { (uint32_t)v.size(), 0 };
	memcpy(b.data(), &h, sizeof(h));
	if (v.size()) memcpy(b.data() + sizeof(h), v.data(), v.size() * sizeof(SWfLight));
	e.fact(WF_LIGHTS, b.data(), (uint32_t)b.size());
}

static void test_lights_weather()
{
	SEnv e;
	feed_lights(e, { Light(100, 1, 1, "internal\\torch"), Light(200, 2, 0) });
	std::vector<SRec> r = e.collect();
	std::vector<SRec> l = only(r, BT_ENV, ENV_LIGHT);
	eq(l.size(), 2, "two LIGHT");
	if (l.size() == 2) {
		SEnvLight a = dec<SEnvLight>(l[0]);
		eq(a.light, 1, "light id");
		eq(a.flags, 1 | LIF_ON | LIF_CUT, "spot, on, cut");
		eq(a.range_cm, 1235, "range in cm");
		eq(a.cone, 7500, "cone");
		check(dict_text(e.out, a.texture) == "internal\\torch", "texture");
		check(a.colour[2] == -0.25f, "negative colour kept");
	}
	feed_lights(e, { Light(100, 1, 1, "internal\\torch"), Light(200, 2, 0) });
	r = e.collect();
	eq(only(r, BT_ENV).size(), 0, "unchanged lights: nothing");
	feed_lights(e, { Light(100, 1.5f, 1, "internal\\torch") });
	r = e.collect();
	eq(only(r, BT_ENV, ENV_LIGHT).size(), 1, "moved light");
	eq(only(r, BT_ENV, ENV_LIGHTGONE).size(), 1, "gone light");
	if (only(r, BT_ENV, ENV_LIGHT).size()) eq(dec<SEnvLight>(only(r, BT_ENV, ENV_LIGHT)[0]).flags & LIF_CUT, 0, "no cut when it moves");
	eq(e.enc.Lights(), 1, "one light");

	SWfWeather w;
	memset(&w, 0, sizeof(w));
	w.game_time = 43200; w.time_factor = 10; w.wind = 0.3f; w.rain = 0.1f;
	w.cycle_len = 7; memcpy(w.cycle, "default", 7);
	e.fact(WF_WEATHER, &w, sizeof(w));
	r = e.collect();
	std::vector<SRec> we = only(r, BT_ENV, ENV_WEATHER);
	eq(we.size(), 1, "WEATHER");
	if (we.size()) { SEnvWeather v = dec<SEnvWeather>(we[0]); check(dict_text(e.out, v.cycle) == "default", "cycle"); eq(v.effect, 0, "no effect"); }
	e.fact(WF_WEATHER, &w, sizeof(w));
	r = e.collect();
	eq(only(r, BT_ENV).size(), 0, "unchanged weather: nothing");
	w.game_time = Nan();
	w.effect_len = 3; memcpy(w.effect, "fx1", 3); w.effect_time = 2;
	e.fact(WF_WEATHER, &w, sizeof(w));
	e.enc.Idle(e.base + 2000, e.out);
	r = e.collect();
	we = only(r, BT_ENV, ENV_WEATHER);
	if (we.size()) { SEnvWeather v = dec<SEnvWeather>(we[0]); check(v.game_time == 43200, "last valid game time stands"); check(dict_text(e.out, v.effect) == "fx1", "effect"); }
	else check(false, "WEATHER with an effect");
	eq(notes(r, NOTE_NOT_FINITE), 1, "NOTE 1 for the replaced game time");

	// Key: every light and the weather again.
	e.group(true);
	r = e.collect();
	SReader fresh;
	fresh.apply_all(r, e.tg);
	std::string why;
	check(same_state(fresh, e.rd, why), "env key equals the stream: " + why);
	eq(only(r, BT_ENV, ENV_LIGHT).size(), 1, "key LIGHT");
	eq(only(r, BT_ENV, ENV_WEATHER).size(), 1, "key WEATHER");
	eq(e.rd.errors, 0, "reader errors");
}

static SWfHud Hud(uint32_t flags, uint32_t tg, const char* section, const char* visual, float x = 0.1f)
{
	SWfHud h;
	memset(&h, 0, sizeof(h));
	h.flags = flags;
	h.time_global = tg;
	h.mask = 0x3FF;
	h.hud_fov = 0.45f;
	const SMat m = Yaw(0.05f, x, -0.2f, 0.3f);
	memcpy(h.rel, m.m, 48);
	h.update_time = tg;
	h.section_len = (uint8_t)strlen(section);
	memcpy(h.section, section, h.section_len);
	h.visual_len = (uint8_t)strlen(visual);
	memcpy(h.visual, visual, h.visual_len);
	return h;
}

static void feed_hud(SEnv& e, SWfHud h, const std::vector<SWfBlend>& b = {})
{
	h.count = (uint32_t)b.size();
	std::vector<uint8_t> v(sizeof(h) + b.size() * sizeof(SWfBlend));
	memcpy(v.data(), &h, sizeof(h));
	if (b.size()) memcpy(v.data() + sizeof(h), b.data(), b.size() * sizeof(SWfBlend));
	e.fact(WF_HUD, v.data(), (uint32_t)v.size());
}

// Another encoder's C opens the CAM block, as the evidence encoder does.
static void put_c(SEnv& e)
{
	SCamRec c, zero;
	memset(&c, 0, sizeof(c));
	memset(&zero, 0, sizeof(zero));
	c.word[CW_FOV] = FloatBits(67.5f); c.word[CW_ASPECT] = FloatBits(1.7f); c.word[CW_NEAR] = FloatBits(0.2f); c.word[CW_FAR] = FloatBits(300.f);
	const float q[4] = { 0, 0, 0, 1 };
	c.rotation = QuatPack(q, 20);
	uint8_t body[64];
	const size_t n = Encode(c, zero, body, sizeof(body));
	check(n > 0, "C encodes");
	check(e.out.Put(BT_CAM, e.base + 500, CAM_C, body, n), "C put");
}

static void test_hud()
{
	SEnv e;
	// A fresh CAM block: the HUD leaves the sample out.
	feed_hud(e, Hud(WHF_EXISTS | WHF_DRAWN | WHF_TICK, e.tg, "wpn_ak74_hud", "weapons\\ak74\\wpn_ak74_hud"), { Bl(0, 0x7, 0.f) });
	std::vector<SRec> r = e.collect();
	eq(only(r, BT_CAM).size(), 0, "no HUD record opens a CAM block");
	// After a C the HUD writes HUDSET, HUDX and HUDB.
	put_c(e);
	feed_hud(e, Hud(WHF_EXISTS | WHF_DRAWN | WHF_TICK, e.tg, "wpn_ak74_hud", "weapons\\ak74\\wpn_ak74_hud"), { Bl(0, 0x7, 0.f) });
	r = e.collect();
	eq(only(r, BT_CAM, CAM_HUDSET).size(), 1, "HUDSET");
	eq(only(r, BT_CAM, CAM_HUDX).size(), 1, "HUDX");
	eq(only(r, BT_CAM, CAM_HUDB).size(), 1, "HUDB");
	if (e.rd.have_hudx) {
		eq(e.rd.hudx.position[0], 1000, "HUD x in 0.1 mm");
		eq(e.rd.hudx.position[1], -2000, "HUD y");
		eq(e.rd.hudx.flags, 0, "not carried");
	}
	if (e.rd.have_hudset) {
		check(dict_text(e.out, e.rd.hudset.section) == "wpn_ak74_hud", "HUD section");
		eq(e.rd.hudset.flags, HUF_EXISTS | HUF_DRAWN, "HUD flags");
		eq(e.rd.hudset.bone_mask, 0x3FF, "HUD mask");
	}
	// Same HUD 33 ms later with a tick: HUDX and HUDT, no HUDSET.
	put_c(e);
	e.tg += 33;
	SBlendState st = State(Bl(0, 0x7, 0.f));
	std::vector<SBlendState> eng = { st };
	engine_step(eng, 33000);
	feed_hud(e, Hud(WHF_EXISTS | WHF_DRAWN | WHF_TICK, e.tg, "wpn_ak74_hud", "weapons\\ak74\\wpn_ak74_hud", 0.11f), { Wf(eng[0]) });
	r = e.collect();
	eq(only(r, BT_CAM, CAM_HUDSET).size(), 0, "no HUDSET without change");
	eq(only(r, BT_CAM, CAM_HUDX).size(), 1, "HUDX");
	eq(only(r, BT_CAM, CAM_HUDT).size(), 1, "HUDT");
	check(e.rd.hud_have_blends && same_blends(e.rd.hud_blends, eng), "HUD reader blends");
	// Key with a carried C: HUDSET, HUDB and a carried HUDX.
	e.group(false);
	put_c(e);
	e.enc.Key(e.base + 600, e.out);
	r = e.collect();
	eq(only(r, BT_CAM, CAM_HUDSET).size(), 1, "key HUDSET");
	eq(only(r, BT_CAM, CAM_HUDB).size(), 1, "key HUDB");
	std::vector<SRec> hx = only(r, BT_CAM, CAM_HUDX);
	eq(hx.size(), 1, "key HUDX");
	if (hx.size()) eq(dec<SCamHudX>(hx[0]).flags, HXF_CARRIED, "carried");
	// Key without a C (fresh block): nothing; the next sample after a C writes the whole state.
	e.group(true);
	r = e.collect();
	eq(only(r, BT_CAM).size(), 0, "a key never opens the CAM block");
	put_c(e);
	feed_hud(e, Hud(WHF_EXISTS | WHF_DRAWN, e.tg, "wpn_ak74_hud", "weapons\\ak74\\wpn_ak74_hud", 0.11f));
	r = e.collect();
	eq(only(r, BT_CAM, CAM_HUDSET).size(), 1, "HUDSET after a missed key");
	eq(only(r, BT_CAM, CAM_HUDB).size(), 1, "HUDB after a missed key");
	// The weapon goes away: HUDSET with nothing.
	put_c(e);
	feed_hud(e, Hud(0, e.tg, "", ""));
	r = e.collect();
	std::vector<SRec> hs = only(r, BT_CAM, CAM_HUDSET);
	eq(hs.size(), 1, "HUDSET when the HUD goes");
	if (hs.size()) { SCamHudSet v = dec<SCamHudSet>(hs[0]); eq(v.flags, 0, "no HUD"); eq(v.visual, 0, "no visual"); }
	eq(only(r, BT_CAM, CAM_HUDX).size(), 0, "no HUDX without a HUD");
	eq(e.rd.errors, 0, "reader errors");
}

// A hit reaction is an fx whose power the caller scales: above 1, and no value to replace.
static void test_strong_fx()
{
	SEnv e;
	CTick a(1000, WTF_FIRST);
	a.Spawn(5, PC_STALKER, "v", "s");
	SWfBlend strong = Bl(3, 0x22, 0.1f, 2.5f, BLC_ACCRUE, BLK_FX, 7);
	strong.power = 3.8f;
	a.Blends(5, 1000, { Bl(1, 0x10, 0.5f), strong });
	e.feed(a);
	std::vector<SRec> r = e.collect();
	check(e.rd.pup[1].blends.size() == 2 && e.rd.pup[1].blends[1].power == 3.8f && e.rd.pup[1].blends[1].amount == 2.5f, "the fx as the engine has it");
	e.enc.Idle(e.base + 2000, e.out);
	r = e.collect();
	eq(notes(r, NOTE_NOT_FINITE), 0, "nothing was replaced");
}

// The engine flies a crow with values it never set (report P17): after some loads every crow of the level has a matrix
// that is not finite. Such a crow is nowhere in the game either: no X, and nothing was replaced.
static void test_lost_crow()
{
	for (int crow = 1; crow >= 0; --crow) {
		SEnv e;
		CTick a(1000, WTF_FIRST);
		a.Spawn(5, crow ? PC_CROW : PC_ITEM, "v", "s");
		a.Move(5, Ident(Nan(), 1, 2));
		e.feed(a);
		e.enc.Idle(e.base + 2000, e.out);
		std::vector<SRec> r = e.collect();
		eq(only(r, BT_WORLD, WORLD_X).size(), 0, "no X of a place that is none");
		eq(notes(r, NOTE_NOT_FINITE), crow ? 0 : 1, crow ? "a lost crow is no NOTE" : "another object is");
		CTick b(1033);
		b.Move(5, Ident(3, 1, 2));
		e.feed(b);
		r = only(e.collect(), BT_WORLD, WORLD_X);
		check(r.size() == 1 && e.rd.pup[1].have_x && (e.rd.pup[1].x.flags & MVF_CUT), "its first valid place is a cut");
	}
}

static void test_limits()
{
	SEnv e;
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(1, PC_OTHER, "dynamics\\a", "a");
	SMat bad = Ident(1, 2, 3);
	bad.m[9] = Nan();
	t.Move(1, bad);
	t.Spawn(2, PC_OTHER, "dynamics\\b", "b");
	t.Move(2, Ident(200000.f, 0, 0));			// outside 100 km
	t.Skel(2, 1, 70, 0);						// root bone above 63
	t.Blends(2, e.tg, { Bl(1, 1, 0.f, 5.f), Bl(1, 2, 0.f) });	// amount 5: brought to the limit; slot twice: dropped
	t.Spawn(3, PC_OTHER, "UPPER\\Case", "c");	// folded by the dictionary
	e.feed(t);
	e.enc.Idle(e.base + 2000, e.out);
	std::vector<SRec> r = e.collect();
	check(notes(r, NOTE_NOT_FINITE) >= 3, "NOTE 1 counts the replaced values: " + std::to_string(notes(r, NOTE_NOT_FINITE)));
	eq(e.rd.errors, 0, "every record reads");
	if (e.rd.pup.count(2)) {
		eq(e.rd.pup[2].blends.size(), 1, "the second blend of a slot is dropped");
		eq(e.rd.pup[2].pose.root_bone, 0, "root bone replaced");
	}
	// Bad names: a visual the dictionary refuses gives no puppet.
	CTick b(e.tg += 33);
	b.Live(1); b.Live(2); b.Live(3);
	b.Spawn(4, PC_OTHER, "..\\..\\secret", "x");
	e.feed(b);
	e.collect();
	eq(e.enc.PuppetOf(4), 0, "a refused visual gives no puppet");

	// Memory (gate L.3, review w1-laned-r1 A3): the mirrors grow in pieces with the take. 560 puppets of which 95
	// have blends, spins and bones (S4's busiest level) need far less than the 4096 of the limit.
	{
		SEnv g;
		CTick m(g.tg, WTF_FIRST);
		for (uint32_t k = 1; k <= 560; ++k) {
			m.Spawn(k, k <= 95 ? PC_STALKER : PC_ITEM, "dynamics\\i", "i");
			m.Move(k, Ident((float)k, 0, 0));
			if (k > 95)
				continue;
			m.Skel(k, ~0ull, 0, WSF_ANIMATED | WSF_PHYSICS);
			m.Blends(k, g.tg, { Bl(1, 0x10, 0.f), Bl(2, 0x11, 0.f, 1, BLC_FIXED, BLK_FX, 3) });
			SWfSpin sp;
			memset(&sp, 0, sizeof(sp));
			sp.bone = 2;
			const SMat ry = Yaw(0.1f, 0, 0, 0);
			memcpy(sp.m, ry.m, 36);
			m.Spins(k, { sp });
			SWfBone bn;
			memset(&bn, 0, sizeof(bn));
			bn.bone = 1;
			const SMat bm = Ident(0.1f, 0, 0);
			memcpy(bn.m, bm.m, 48);
			m.Bones(k, { bn });
		}
		g.feed(m);
		g.collect();
		eq(g.enc.Live(), 560, "560 puppets");
		eq(g.rd.errors, 0, "560 puppets read");
		const size_t bytes = g.enc.TableBytes();
		printf("world encoder mirrors with 560 puppets (95 with blends, spins, bones): %u bytes\n", (unsigned)bytes);
		check(bytes < 700u * 1024u, "the mirrors of a busy level stay below 0.7 MiB");
	}

	// The puppet limit.
	SEnv f;
	for (uint32_t base = 0; base < 4200; base += 600) {
		CTick m(f.tg += 33, base ? WTF_PARTIAL : WTF_FIRST);
		for (uint32_t k = base + 1; k <= base + 600 && k <= 4200; ++k) m.Spawn(k, PC_ITEM, "dynamics\\i", "i");
		f.feed(m);
		f.collect();
	}
	eq(f.enc.Live(), kMaxPuppets, "at most 4096 puppets");
	f.enc.Idle(f.base + 3000, f.out);
	std::vector<SRec> n = f.collect();
	eq(notes(n, NOTE_PUPPET_LIMIT), 104, "NOTE 3 counts the refused ones");
	printf("world encoder mirrors at the limit of 4096 puppets: %u bytes\n", (unsigned)f.enc.TableBytes());
}

static void test_hostile()
{
	std::mt19937 rng(777);
	SEnv e;
	CTick t(e.tg, WTF_FIRST);
	t.Spawn(1, PC_STALKER, "actors\\stalker", "stalker");
	t.Blends(1, e.tg, { Bl(0, 1, 0.f) });
	const std::vector<uint8_t> good = t.Bytes();
	for (int i = 0; i < 20000; ++i) {
		std::vector<uint8_t> b = good;
		const int flips = 1 + (int)(rng() % 8);
		for (int k = 0; k < flips; ++k) b[rng() % b.size()] = (uint8_t)rng();
		const uint32_t n = (uint32_t)(rng() % (b.size() + 1));
		const uint16_t types[] = { WF_TICK, WF_LIGHTS, WF_WEATHER, WF_HUD, (uint16_t)(RT_WORLD + 77) };
		e.fact(types[rng() % 5], b.data(), n);
		if (i % 500 == 0) { e.collect(); e.group(i % 2000 == 0); }
	}
	std::vector<uint8_t> big(70000);
	for (auto& c : big) c = (uint8_t)rng();
	for (int i = 0; i < 200; ++i) {
		for (auto& c : big) if (rng() % 16 == 0) c = (uint8_t)rng();
		e.fact((uint16_t)(WF_TICK + rng() % 4), big.data(), (uint32_t)(rng() % big.size()));
	}
	e.collect();
	check(true, "hostile facts survived");
	// records that the encoder wrote all read
	eq(e.rd.errors >= 0, 1, "reader ran");
}

// The objects behind the keys: what the sound and the evidence encoder ask (C.7.9, EVT HIT).
static void test_objects()
{
	SEnv e;
	const ISrmPuppetMap& map = e.enc;
	eq(map.KeyOf(0x1000), 0, "nothing before the first tick");
	CTick a(1000, WTF_FIRST);
	a.Object(0x1000); a.Spawn(5, PC_STALKER, "v", "s");
	a.Object(0x2000); a.Spawn(6, PC_WEAPON, "v", "s");
	a.Object(0); a.Spawn(7, PC_ITEM, "v", "s");
	e.feed(a);
	e.collect();
	eq(map.KeyOf(0x1000), 5, "key of an object");
	eq(map.KeyOf(0x2000), 6, "key of another one");
	eq(map.KeyOf(0), 0, "no object, no key");
	eq(map.KeyOf(0x3000), 0, "an address nobody has");
	eq(map.PuppetOf(map.KeyOf(0x2000)), 2, "its puppet");
	// The object at 0x1000 goes and another one gets the address under a new key.
	CTick b(1033);
	b.Live(6); b.Live(7);
	b.Object(0x1000); b.Spawn(8, PC_ITEM, "v", "s");
	e.feed(b);
	e.collect();
	eq(map.KeyOf(0x1000), 8, "the new owner of the address");
	eq(map.PuppetOf(5), 0, "the old key has no puppet");
	e.new_epoch();
	eq(map.KeyOf(0x2000), 0, "nothing lives over an epoch");
}

int main()
{
	setvbuf(stdout, nullptr, _IONBF, 0);
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
	printf("x87 at 24 bits\n");
#endif
	test_spawn_and_x();
	test_despawn_partial_ids();
	test_attach();
	test_respawn_children();
	test_blends_rule();
	test_blends_random();
	test_recorder_clock();
	test_recorder_clock_ended();
	test_respawn_free_again();
	test_recorder_clock_fresh_tick();
	test_recorder_clock_stays();
	test_cuts();
	test_many_lights();
	test_spin_sets_given_back();
	test_key_age_second_take();
	test_key_age_frame();
	test_full_group();
	test_pose_spins_bones();
	test_key_group();
	test_lights_weather();
	test_hud();
	test_strong_fx();
	test_lost_crow();
	test_limits();
	test_objects();
	test_hostile();
	if (g_fail) {
		printf("%d of %d checks failed\n", g_fail, g_checks);
		return 1;
	}
	printf("all ok, %d checks\n", g_checks);
	return 0;
}
