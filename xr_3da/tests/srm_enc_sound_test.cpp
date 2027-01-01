// Standalone unit test of srm_demo/rec/SrmEncSound (not part of any vcxproj): the facts of the sound sink, built by
// CSndFactBuilder, give the SND records of E.6a through CSoundEncoder; voice ids of the file rise from 1 per take;
// the live voices are complete in every key group (GLOBALS, carried STARTs with the present offset, STOPPING); the
// voice limit and replaced values are counted (EVT NOTE 2 and 1); unknown ids, a new walk generation and hostile
// facts are handled.
// From Git Bash at the root of the repository, plain and with the arithmetic of the game:
//
//   D=../srm_demo; F="$D/rec/SrmEncSound.cpp $D/rec/SrmRing.cpp $D/rec/SrmWriter.cpp $D/rec/SrmSanitise.cpp"
//   F="$F $D/rec/SrmTakeFiles.cpp $D/rec/SrmTakeMachine.cpp $D/format/SrmContainer.cpp $D/format/SrmCodec.cpp"
//   F="$F $D/format/SrmRecords.cpp $D/format/SrmRecordsWorld.cpp $D/format/SrmIndex.cpp $D/format/SrmDeflate.cpp"
//   F="$F $D/crypto/SrmSha256.cpp $D/crypto/SrmCryptoCng.cpp $D/crypto/SrmSeal.cpp ../../libraries/Release/srm_zlib.lib"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_enc_sound_test /O2 /MD $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
#include "srm_demo/rec/SrmEncSound.h"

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
	if (++g_fail < 60) printf("FAIL: %s\n", what.c_str());
}

static void eq(uint64_t got, uint64_t want, const std::string& what)
{
	check(got == want, what + ": " + std::to_string(got) + ", expected " + std::to_string(want));
}

static float Nan() { return std::numeric_limits<float>::quiet_NaN(); }
static float Inf() { return std::numeric_limits<float>::infinity(); }

// ---------------------------------------------------------------------------------------------
// Reading one group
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

static std::string text(const CGroupOut& out, uint32_t id)
{
	const char* s;
	uint32_t n;
	return out.Text(id, s, n) ? std::string(s, n) : std::string("<none>");
}

template <class T> static T dec(const SRec& r)
{
	T v = T();
	check(Decode(r.body.data(), r.body.size(), v), "a record that decodes, type " + std::to_string(r.type));
	return v;
}

// Note counts of one kind in a list of records.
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
// The environment: a builder that pushes into a list, an encoder that reads the list
// ---------------------------------------------------------------------------------------------

struct SEnv
{
	CGroupOut out;
	CSoundEncoder enc;
	CSndFactBuilder b;
	std::vector<uint8_t> buf;
	std::vector<std::vector<uint8_t>> facts;
	bool refuse = false;
	uint32_t serial = 1, timer = 1000;
	uint64_t base = 0;
	uint32_t epoch = 0;

	static bool push(void* c, const void* p, uint32_t n)
	{
		SEnv* e = (SEnv*)c;
		if (e->refuse) return false;
		e->facts.push_back(std::vector<uint8_t>((const uint8_t*)p, (const uint8_t*)p + n));
		return true;
	}
	explicit SEnv(uint32_t cap = kSndBuffer) : buf(cap)
	{
		b.Attach(buf.data(), cap, push, this);
		take();
	}
	void take()
	{
		SPrivacyNames names = SPrivacyNames();
		check(out.TakeStart(names, 0, 10000000), "TakeStart");
		base = 0;
		enc.TakeStart(out);
		out.Open(epoch);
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
	void key_at(uint64_t t)		// a key group that starts at base + t
	{
		base += t;
		out.Open(epoch);
		out.Now(base + kSpan);
		enc.Key(base, out);
	}
	// Ends the update of the builder and gives its facts to the encoder at base + t.
	void feed(uint64_t t)
	{
		b.End();
		for (const std::vector<uint8_t>& f : facts) enc.Fact(SF_EVENTS, base + t, f.data(), (uint32_t)f.size(), out);
		facts.clear();
	}
	// The records of the open group; the group is opened again (records drop, the time stays).
	std::vector<SRec> collect()
	{
		std::vector<SRec> r = ::collect(out);
		out.Open(epoch);
		return r;
	}
	void begin(uint32_t ms) { timer = ms; b.Begin(serial, ms); }
	void start(uint32_t id, const char* name, uint32_t flags = 0, uint32_t offset = 0, float x = 1, float vol = 0.5f,
	           float freq = 1, float mn = 2, float mx = 50, float occ = 1)
	{
		const float p[3] = { x, 2, 3 };
		b.Start(id, name, flags, offset, p, vol, freq, mn, mx, occ);
	}
	static const uint64_t kSpan = 1000000000ull;
};

static SSndStart start_of(const SRec& r) { return dec<SSndStart>(r); }

// ---------------------------------------------------------------------------------------------
// Records
// ---------------------------------------------------------------------------------------------

static void test_records()
{
	SEnv e;
	e.begin(5000);
	e.b.Globals(0.8f, 1, 0.5f, 1, 0);
	e.start(1001, "ambient\\wind", VOF_LOOP | VOF_2D, 120, 4, 0.25f, 1.5f, 3, 70, 0.5f);
	e.start(1002, "weapons\\ak74_shot", VOF_ACTOR | VOF_DELAYED, 0, 7);
	e.feed(1000);
	std::vector<SRec> r = e.collect();
	std::vector<SRec> s = only(r, BT_SND);
	eq(s.size(), 3, "GLOBALS and two STARTs");
	check(s[0].type == SND_GLOBALS, "GLOBALS first");
	SSndGlobals g = dec<SSndGlobals>(s[0]);
	check(g.effects == 0.8f && g.factor == 1 && g.music == 0.5f && g.master == 1 && !g.paused, "GLOBALS values");
	SSndStart a = start_of(s[1]), b = start_of(s[2]);
	eq(a.voice, 1, "first voice of the take");
	eq(b.voice, 2, "second voice");
	check(text(e.out, a.sound) == "ambient\\wind" && text(e.out, b.sound) == "weapons\\ak74_shot", "sound names");
	eq(a.flags, VOF_LOOP | VOF_2D, "flags as given");
	eq(b.flags, VOF_ACTOR | VOF_DELAYED, "actor flag kept");
	eq(a.offset_ms, 120, "start offset");
	check(a.position[0] == 4 && a.position[1] == 2 && a.position[2] == 3, "position");
	check(a.volume == 0.25f && a.frequency == 1.5f && a.min_distance == 3 && a.max_distance == 70, "scalars");
	eq(a.occlusion, 128, "occlusion 0.5 as byte");
	eq(b.occlusion, 255, "occlusion 1 as byte");
	eq(a.puppet, 0, "no puppet");
	eq(e.enc.FileId(1001), 1, "map 1001");
	eq(e.enc.FileId(1002), 2, "map 1002");

	// UPDATE with each mask, REWIND, STOPPING, STOP.
	e.begin(5100);
	const float p[3] = { 9, 8, 7 };
	e.b.Update(1001, VUF_POSITION, p, 0, 0, 0);
	e.b.Update(1001, VUF_VOLUME | VUF_OCCLUSION, p, 0.75f, 0, 0.25f);
	e.b.Update(1002, VUF_FREQUENCY, p, 0, 2, 0);
	e.b.Update(1002, 0, p, 0, 0, 0);						// nothing: no record
	e.b.Rewind(1002, 15);
	e.b.Stopping(1001);
	e.b.Stop(1002, 0);
	e.feed(2000);
	s = only(e.collect(), BT_SND);
	eq(s.size(), 6, "six records");
	SSndUpdate u = dec<SSndUpdate>(s[0]);
	check(s[0].type == SND_UPDATE && u.voice == 1 && u.mask == VUF_POSITION && u.position[0] == 9 && u.position[2] == 7, "position update");
	u = dec<SSndUpdate>(s[1]);
	check(u.mask == (VUF_VOLUME | VUF_OCCLUSION) && u.volume == 0.75f && u.occlusion == 64, "volume and occlusion update");
	u = dec<SSndUpdate>(s[2]);
	check(u.voice == 2 && u.mask == VUF_FREQUENCY && u.frequency == 2, "frequency update");
	SSndRewind w = dec<SSndRewind>(s[3]);
	check(s[3].type == SND_REWIND && w.voice == 2 && w.offset_ms == 15, "rewind");
	SSndStopping st = dec<SSndStopping>(s[4]);
	check(s[4].type == SND_STOPPING && st.voice == 1, "stopping");
	SSndStop sp = dec<SSndStop>(s[5]);
	check(s[5].type == SND_STOP && sp.voice == 2 && !sp.cut, "stop, natural end");
	eq(e.enc.Live(), 1, "one voice left");
	eq(e.enc.FileId(1002), 0, "the stopped one is gone");

	// Unknown ids and a second START of a live id give nothing.
	e.begin(5200);
	e.b.Update(4444, VUF_VOLUME, p, 1, 0, 0);
	e.b.Rewind(4444, 1);
	e.b.Stopping(4444);
	e.b.Stop(4444, 1);
	e.start(1001, "other");
	e.feed(3000);
	s = only(e.collect(), BT_SND);
	eq(s.size(), 0, "nothing for unknown ids and a live id");
	// A STOP with cut 1.
	e.begin(5300);
	e.b.Stop(1001, 1);
	e.start(1003, "ambient\\wind");
	e.feed(4000);
	s = only(e.collect(), BT_SND);
	eq(s.size(), 2, "STOP and START");
	sp = dec<SSndStop>(s[0]);
	check(sp.voice == 1 && sp.cut, "cut stop");
	SSndStart c = start_of(s[1]);
	eq(c.voice, 3, "ids are never reused");
	eq(c.sound, a.sound, "the same name keeps its dictionary id");
}

// The record times are the fact's time.
static void test_times()
{
	SEnv e;
	e.begin(10);
	e.start(1, "a");
	e.feed(777);
	std::vector<SRec> s = only(e.collect(), BT_SND);
	check(s.size() == 1 && s[0].t == 777, "the START has the time of its fact");
}

// ---------------------------------------------------------------------------------------------
// Key groups
// ---------------------------------------------------------------------------------------------

static void test_key()
{
	SEnv e;
	// The take's first Key had empty mirrors: nothing.
	check(only(e.collect(), BT_SND).empty(), "no record in the first Key of a take");
	e.group(true);
	check(only(e.collect(), BT_SND).empty(), "no record in a Key without state");

	e.begin(1000);
	e.b.Globals(1, 0.9f, 0.4f, 1, 0);
	e.start(10, "a", VOF_LOOP, 100, 1, 0.5f);
	e.start(11, "b", VOF_DELAYED, 0, 2, 0.6f);
	e.start(12, "c", 0, 50, 3, 0.7f);
	e.feed(1000000);					// at 1 s
	const float p[3] = { 5, 6, 7 };
	e.begin(1500);
	e.b.Update(11, VUF_POSITION | VUF_VOLUME | VUF_FREQUENCY | VUF_OCCLUSION, p, 0.3f, 1.25f, 0.5f);
	e.b.Stopping(12);
	e.b.Rewind(10, 20);
	e.feed(1500000);
	e.collect();

	// A key group 2.5 s after the start of the group: the present offsets are those at the key's time.
	e.key_at(2500000);
	std::vector<SRec> s = only(e.collect(), BT_SND);
	eq(s.size(), 5, "GLOBALS, three STARTs, one STOPPING");
	check(s[0].type == SND_GLOBALS, "GLOBALS first in the key group");
	SSndGlobals g = dec<SSndGlobals>(s[0]);
	check(g.factor == 0.9f && g.music == 0.4f, "the last GLOBALS");
	std::map<uint32_t, SSndStart> st;
	bool stopping_after_start = false;
	for (size_t i = 1; i < s.size(); ++i) {
		if (s[i].type == SND_START) {
			SSndStart v = start_of(s[i]);
			st[v.voice] = v;
		} else if (s[i].type == SND_STOPPING) {
			SSndStopping v = dec<SSndStopping>(s[i]);
			stopping_after_start = st.count(v.voice) && v.voice == 3;
		}
	}
	eq(st.size(), 3, "every live voice");
	check(stopping_after_start, "the fading voice gets STOPPING behind its START");
	for (auto& kv : st) check((kv.second.flags & VOF_CARRIED) != 0, "carried flag");
	// Voice 1: rewound to 20 ms at 1.5 s, key at 2.5 s: 1020 ms.
	eq(st[1].offset_ms, 1020, "offset after a rewind");
	eq(st[1].flags, VOF_LOOP | VOF_CARRIED, "flags of voice 1");
	// Voice 2: started at 1 s with 0, key at 2.5 s.
	eq(st[2].offset_ms, 1500, "offset of a running voice");
	eq(st[2].flags, VOF_DELAYED | VOF_CARRIED, "delayed bit stays");
	check(st[2].position[0] == 5 && st[2].volume == 0.3f && st[2].frequency == 1.25f && st[2].occlusion == 128, "the last values");
	eq(st[3].offset_ms, 1550, "offset of voice 3");
	check(text(e.out, st[3].sound) == "c", "sound of voice 3");

	// The key group decodes alone: the same records come again in the next key group.
	e.key_at(1000000);
	s = only(e.collect(), BT_SND);
	eq(s.size(), 5, "again in the next key group");
	eq(start_of(s[2]).offset_ms + start_of(s[1]).offset_ms + start_of(s[3]).offset_ms, 1020 + 1500 + 1550 + 3000, "all one second later");

	// A REWIND ends STOPPING.
	e.begin(1600);
	e.b.Rewind(12, 0);
	e.feed(10);
	e.collect();
	e.key_at(1000);
	s = only(e.collect(), BT_SND);
	eq(only(s, BT_SND, SND_STOPPING).size(), 0, "no STOPPING after a REWIND");
}

static void test_pause()
{
	SEnv e;
	e.begin(1000);
	e.b.Globals(1, 1, 1, 1, 0);
	e.start(1, "a", VOF_LOOP, 0);
	e.feed(0);
	// Paused at 1 s; a menu sound starts at 2 s while paused (it plays: the core pauses what exists).
	e.begin(2000);
	e.b.Globals(1, 1, 1, 1, 1);
	e.feed(1000000);
	e.begin(3000);
	e.start(2, "menu", VOF_2D, 0);
	e.feed(2000000);
	e.collect();
	e.key_at(4000000);					// paused still
	std::vector<SRec> s = only(only(e.collect(), BT_SND), BT_SND, SND_START);
	eq(s.size(), 2, "two voices");
	eq(start_of(s[0]).offset_ms, 1000, "the paused voice stands at the pause");
	eq(start_of(s[1]).offset_ms, 2000, "the voice started in the pause runs");
	// Resumed at 1 s into this group: the paused voice runs again from 1000.
	e.begin(6000);
	e.b.Globals(1, 1, 1, 1, 0);
	e.feed(1000000);
	e.collect();
	e.key_at(3000000);
	s = only(only(e.collect(), BT_SND), BT_SND, SND_START);
	eq(start_of(s[0]).offset_ms, 1000 + 2000, "runs again after the pause");
	eq(start_of(s[1]).offset_ms, 2000 + 3000, "the other one ran on");
}

// ---------------------------------------------------------------------------------------------
// Takes, epochs, generations
// ---------------------------------------------------------------------------------------------

static void test_take_and_generation()
{
	SEnv e;
	e.begin(100);
	for (uint32_t i = 0; i < 5; ++i) e.start(100 + i, "a");
	e.feed(0);
	e.collect();
	eq(e.enc.Live(), 5, "five live");

	// An epoch keeps the voices: they still play.
	e.epoch = 1;
	e.enc.Epoch(1, e.out);
	e.group(true);
	eq(only(e.collect(), BT_SND, SND_START).size(), 5, "the epoch's key group lists them");

	// A new generation of the walk (another sink, or a lost fact): every live voice is cut, then the walk starts them again.
	e.serial = 2;
	e.begin(200);
	e.b.Stop(100, 1);					// the walk's STOP of the old generation goes to the new sink
	e.start(900, "a");
	e.feed(10);
	std::vector<SRec> s = only(e.collect(), BT_SND);
	eq(s.size(), 6, "five STOPs and a START");
	std::set<uint32_t> cut;
	for (size_t i = 0; i < 5 && i < s.size(); ++i) {
		SSndStop v = dec<SSndStop>(s[i]);
		check(s[i].type == SND_STOP && v.cut, "cut STOP");
		cut.insert(v.voice);
	}
	eq(cut.size(), 5, "each voice once");
	eq(start_of(s[5]).voice, 6, "the new voice has the next id");
	eq(e.enc.Live(), 1, "one live");

	// A new take: ids from 1, nothing carried, the first Key empty.
	e.take();
	check(only(e.collect(), BT_SND).empty(), "the new take's first Key is empty");
	eq(e.enc.Live(), 0, "no voice in a new take");
	e.serial = 3;
	e.begin(300);
	e.b.Stop(900, 1);
	e.start(901, "b");
	e.feed(5);
	s = only(e.collect(), BT_SND);
	check(s.size() == 1 && s[0].type == SND_START && start_of(s[0]).voice == 1, "ids from 1 in a new take");
}

// ---------------------------------------------------------------------------------------------
// Limits
// ---------------------------------------------------------------------------------------------

static void test_limit()
{
	SEnv e;
	e.begin(1);
	for (uint32_t i = 0; i < 600; ++i) e.start(10000 + i, "loop");
	e.feed(0);
	e.enc.Idle(e.base + 1, e.out);
	std::vector<SRec> r = e.collect();
	eq(only(r, BT_SND, SND_START).size(), kMaxVoices, "512 STARTs");
	eq(notes(r, NOTE_VOICE_LIMIT), 88, "88 voices counted");
	eq(e.enc.Live(), kMaxVoices, "512 live");
	// Events of a voice that was not recorded give nothing.
	e.begin(2);
	e.b.Stop(10599, 1);
	e.b.Stop(10000, 0);
	e.start(20000, "loop");
	e.feed(10);
	e.enc.Idle(e.base + 11, e.out);
	r = e.collect();
	std::vector<SRec> s = only(r, BT_SND);
	eq(s.size(), 2, "the STOP of a recorded voice and a new START");
	check(s.size() == 2 && dec<SSndStop>(s[0]).voice == 1 && start_of(s[1]).voice == kMaxVoices + 1, "ids go on");
	eq(notes(r, NOTE_VOICE_LIMIT), 0, "no note without a refusal");
	e.group(true);
	eq(only(e.collect(), BT_SND, SND_START).size(), kMaxVoices, "the key group holds 512");
}

static void test_values()
{
	SEnv e;
	e.begin(1);
	e.b.Globals(Nan(), 20, -1, 1, 0);
	{
		const float p[3] = { Nan(), 2e5f, -3 };
		e.b.Start(1, "a", 0, 0, p, Inf(), 1000, Nan(), 2e4f, Nan());
	}
	e.feed(0);
	e.enc.Idle(e.base + 1, e.out);
	std::vector<SRec> r = e.collect();
	std::vector<SRec> s = only(r, BT_SND);
	check(s.size() == 2, "GLOBALS and START are written");
	SSndGlobals g = dec<SSndGlobals>(s[0]);
	check(g.effects == 1 && g.factor == 16 && g.music == 0 && g.master == 1, "GLOBALS replaced within the limits");
	SSndStart a = start_of(s[1]);
	check(a.position[0] == 0 && a.position[1] == 0 && a.position[2] == -3, "positions replaced");
	check(a.volume == 0 && a.frequency == 100 && a.min_distance == 1 && a.max_distance == 10000, "scalars replaced");
	eq(a.occlusion, 0, "a NaN occlusion is 0");
	eq(notes(r, NOTE_NOT_FINITE), 3 + 2 + 4, "nine values replaced");

	// UPDATE: the last valid value stands.
	e.begin(2);
	const float good[3] = { 10, 20, 30 };
	e.b.Update(1, VUF_POSITION | VUF_VOLUME | VUF_FREQUENCY, good, 2, 3, 0);
	const float bad[3] = { Inf(), 21, -1e6f };
	e.b.Update(1, VUF_POSITION | VUF_VOLUME | VUF_FREQUENCY, bad, -0.5f, 0.001f, 0);
	e.b.Globals(0.5f, 0.5f, 0.5f, Nan(), 0);
	e.feed(10);
	e.enc.Idle(e.base + 11, e.out);
	r = e.collect();
	s = only(r, BT_SND);
	check(s.size() == 3, "two UPDATEs and GLOBALS");
	SSndUpdate u = dec<SSndUpdate>(s[1]);
	check(u.position[0] == 10 && u.position[1] == 21 && u.position[2] == 30 && u.volume == 2 && u.frequency == 3, "last valid values");
	g = dec<SSndGlobals>(s[2]);
	check(g.effects == 0.5f && g.master == 1, "master: the last valid one");
	eq(notes(r, NOTE_NOT_FINITE), 5, "five values replaced");
	e.enc.Idle(e.base + 12, e.out);
	eq(notes(e.collect(), NOTE_NOT_FINITE), 0, "the count starts again");
	// The exact limits pass.
	e.begin(3);
	const float edge[3] = { 100000, -100000, 0 };
	e.b.Update(1, VUF_POSITION | VUF_VOLUME | VUF_FREQUENCY, edge, 16, 0.01f, 0);
	e.feed(20);
	e.enc.Idle(e.base + 21, e.out);
	r = e.collect();
	u = dec<SSndUpdate>(only(r, BT_SND)[0]);
	check(u.position[0] == 100000 && u.volume == 16 && u.frequency == 0.01f, "values on the limit stay");
	eq(notes(r, NOTE_NOT_FINITE), 0, "nothing replaced on the limit");
}

static void test_dictionary()
{
	SEnv e;
	e.begin(1);
	e.start(1, "c:\\bad:name");		// outside the character set: refused by the dictionary
	e.start(2, "");						// a source without a file name: not a name either (E.12)
	e.start(3, "ok");
	e.feed(0);
	std::vector<SRec> s = only(e.collect(), BT_SND);
	eq(s.size(), 1, "the refused names give no START");
	eq(e.enc.FileId(1) + e.enc.FileId(2), 0, "and no voice");
	check(s.size() == 1 && start_of(s[0]).voice == 1 && text(e.out, start_of(s[0]).sound) == "ok", "the good one is voice 1");
	e.begin(2);
	const float p[3] = { 0, 0, 0 };
	e.b.Update(1, VUF_VOLUME, p, 1, 0, 0);
	e.b.Stop(1, 1);
	e.feed(10);
	eq(only(e.collect(), BT_SND).size(), 0, "its events give nothing");
}


// Walk ids that fall on the same place of the encoder's table: removing one must not hide the ones behind it.
static void test_table()
{
	SEnv e;
	std::mt19937 rng(99);
	std::vector<uint32_t> live;
	std::map<uint32_t, uint32_t> file;		// walk id -> voice id of the file
	uint32_t round = 0;
	for (int step = 0; step < 4000; ++step) {
		e.begin(step);
		const bool add = live.size() < 40 && (live.empty() || rng() % 2);
		if (add) {
			// Ids that differ by multiples of 1024 share their home in a table of 1024 places.
			const uint32_t id = 7 + 1024 * (++round) + (rng() % 3) * 512;
			if (file.count(id)) { e.b.End(); continue; }
			e.start(id, "a");
			e.feed(step);
			std::vector<SRec> s = only(e.collect(), BT_SND);
			if (s.size() == 1) file[id] = start_of(s[0]).voice;
			live.push_back(id);
		} else {
			const size_t i = rng() % live.size();
			e.b.Stop(live[i], 1);
			e.feed(step);
			std::vector<SRec> s = only(e.collect(), BT_SND);
			check(s.size() == 1 && dec<SSndStop>(s[0]).voice == file[live[i]], "the STOP finds its voice");
			file.erase(live[i]);
			live.erase(live.begin() + i);
		}
		if (step % 50 == 0) {
			for (uint32_t id : live) if (e.enc.FileId(id) != file[id]) { check(false, "a voice was lost in the table"); break; }
			eq(e.enc.Live(), live.size(), "live count");
		}
	}
}

// A group that takes no more records: a START that is not in the file makes no voice.
static void test_full_group()
{
	SEnv e;
	e.begin(1);
	e.start(1, "a");
	e.feed(0);
	const float p[3] = { 1, 2, 3 };
	e.out.TakeLost();
	bool full = false;
	for (int f = 0; f < 4000 && !full; ++f) {
		e.begin(2);
		for (int i = 0; i < 4000; ++i) e.b.Update(1, VUF_POSITION | VUF_VOLUME | VUF_FREQUENCY, p, 1, 1, 0);
		e.feed(1);
		full = e.out.TakeLost() != 0;
	}
	check(full, "the group is full");
	e.begin(3);
	e.start(2, "b");
	e.feed(2);
	eq(e.enc.FileId(2), 0, "the refused START makes no voice");
	eq(e.enc.Live(), 1, "one voice");
	e.collect();
	e.begin(4);
	e.b.Update(2, VUF_VOLUME, p, 1, 1, 0);
	e.start(3, "c");
	e.feed(3);
	std::vector<SRec> s = only(e.collect(), BT_SND);
	check(s.size() == 1 && s[0].type == SND_START && start_of(s[0]).voice == 2, "the next voice takes the id that was not written");
}

// ---------------------------------------------------------------------------------------------
// The builder
// ---------------------------------------------------------------------------------------------

static void test_builder()
{
	{
		SEnv e(kSndFactMin);
		e.begin(1);
		e.b.End();
		eq(e.facts.size(), 0, "an update without events pushes nothing");
		// 50 STARTs with long names in a small buffer: several facts, one stream of events.
		e.begin(2);
		std::string long_name(300, 'x');
		for (uint32_t i = 0; i < 50; ++i) e.start(i + 1, i == 7 ? long_name.c_str() : ("s" + std::to_string(i)).c_str());
		e.b.End();
		check(e.facts.size() >= 3, "the buffer was flushed in between: " + std::to_string(e.facts.size()));
		uint32_t items = 0;
		bool sizes = true;
		for (auto& f : e.facts) {
			SSndFactHead h;
			memcpy(&h, f.data(), sizeof(h));
			items += h.count;
			sizes = sizes && h.serial == 1 && h.timer_ms == 2 && h.bytes + sizeof(h) == f.size() && f.size() <= kSndFactMin;
			// The long name is cut at kSndNameMax.
			const uint8_t* p = f.data() + sizeof(h);
			for (uint32_t i = 0; i < h.count; ++i) {
				SSndItem it;
				memcpy(&it, p, sizeof(it));
				if (it.id == 8) eq(it.name_len, kSndNameMax, "long name cut");
				p += sizeof(it) + ((it.name_len + 3u) & ~3u);
			}
		}
		eq(items, 50, "every item once");
		check(sizes, "heads right, no fact over the buffer");
		e.feed(0);
		eq(e.enc.Live(), 49, "49 voices: the long name is refused by the dictionary");
	}
	{
		// A refused push is reported once.
		SEnv e;
		check(!e.b.TakeRefused(), "nothing refused yet");
		e.refuse = true;
		e.begin(1);
		e.start(1, "a");
		e.b.End();
		check(e.b.TakeRefused(), "the refusal is reported");
		check(!e.b.TakeRefused(), "and only once");
		e.refuse = false;
		e.begin(2);
		e.b.End();
		check(!e.b.TakeRefused(), "an empty update refuses nothing");
	}
	{
		// A builder without a buffer does nothing.
		CSndFactBuilder b;
		b.Begin(1, 1);
		const float p[3] = { 0, 0, 0 };
		b.Start(1, "a", 0, 0, p, 1, 1, 1, 1, 1);
		b.End();
		check(!b.TakeRefused(), "no buffer, no push");
		// A NULL name is an empty one: the item goes, the dictionary refuses it.
		SEnv e;
		e.begin(1);
		e.b.Start(5, nullptr, 0, 0, p, 1, 1, 1, 1, 1);
		e.b.End();
		check(e.facts.size() == 1 && e.facts[0].size() == sizeof(SSndFactHead) + sizeof(SSndItem), "NULL name: an item without name bytes");
		e.feed(0);
		check(only(e.collect(), BT_SND).empty() && e.enc.Live() == 0, "and no voice");
	}
}

// ---------------------------------------------------------------------------------------------
// Hostile facts
// ---------------------------------------------------------------------------------------------

static void test_hostile()
{
	SEnv e;
	std::mt19937 rng(7);
	// Short, wrong type, counts and lengths that do not fit.
	uint8_t junk[64] = {};
	e.enc.Fact(SF_EVENTS, 1, junk, 3, e.out);
	e.enc.Fact(SF_EVENTS + 1, 1, junk, sizeof(junk), e.out);
	SSndFactHead h = { 1, 1, 1000, 1000 };
	memcpy(junk, &h, sizeof(h));
	e.enc.Fact(SF_EVENTS, 1, junk, sizeof(junk), e.out);
	// One good item behind a head that claims two, the second with a name longer than the fact.
	const size_t second = sizeof(SSndFactHead) + sizeof(SSndItem) + 4;
	std::vector<uint8_t> f(second + sizeof(SSndItem));
	SSndItem it = SSndItem();
	it.kind = SI_START;
	it.id = 1;
	it.name_len = 1;
	it.f[3] = 1;
	it.f[4] = 1;
	it.f[5] = 1;
	it.f[6] = 2;
	memcpy(&f[sizeof(SSndFactHead)], &it, sizeof(it));
	f[sizeof(SSndFactHead) + sizeof(it)] = 'a';
	it.id = 2;
	it.name_len = 200;
	memcpy(&f[second], &it, sizeof(it));
	h.count = 2;
	h.bytes = (uint32_t)(f.size() - sizeof(h));
	memcpy(f.data(), &h, sizeof(h));
	e.enc.Fact(SF_EVENTS, 2, f.data(), (uint32_t)f.size(), e.out);
	eq(e.enc.Live(), 1, "the good item counts, the bad one not");
	// A name over kSndNameMax, an unknown kind.
	it.name_len = kSndNameMax + 1;
	memcpy(&f[second], &it, sizeof(it));
	e.enc.Fact(SF_EVENTS, 3, f.data(), (uint32_t)f.size(), e.out);
	it.kind = 99;
	it.name_len = 0;
	memcpy(&f[second], &it, sizeof(it));
	e.enc.Fact(SF_EVENTS, 4, f.data(), (uint32_t)f.size(), e.out);
	eq(e.enc.Live(), 1, "nothing more");
	e.collect();
	// Random bytes: nothing breaks.
	for (int round = 0; round < 20000; ++round) {
		std::vector<uint8_t> b(rng() % 400);
		for (auto& x : b) x = (uint8_t)rng();
		if (b.size() >= sizeof(SSndFactHead)) {
			SSndFactHead hh;
			memcpy(&hh, b.data(), sizeof(hh));
			hh.serial = 1;
			hh.count %= 8;
			if (rng() % 2) hh.bytes = (uint32_t)(b.size() - sizeof(hh));
			memcpy(b.data(), &hh, sizeof(hh));
			for (size_t o = sizeof(hh); o + 1 < b.size(); o += sizeof(SSndItem)) b[o] = (uint8_t)(1 + rng() % 7);
		}
		e.enc.Fact(SF_EVENTS, 10 + round, b.data(), (uint32_t)b.size(), e.out);
		if (round % 100 == 0) {
			e.collect();
			e.group(round % 400 == 0);
		}
	}
	e.collect();
	check(e.enc.Live() <= kMaxVoices, "never above the limit");
}

// ---------------------------------------------------------------------------------------------
// A random life against a reader: the key groups hold the whole state
// ---------------------------------------------------------------------------------------------

struct SReaderVoice { uint32_t sound; uint8_t flags; float pos[3], volume, frequency; uint8_t occlusion; bool stopping; };

// Applies SND records as a player would; false on an event the reader cannot place.
struct SReader
{
	std::map<uint32_t, SReaderVoice> live;
	uint32_t last_id = 0;
	bool ok = true;
	void apply(const SRec& r)
	{
		switch (r.type) {
		case SND_START: {
			SSndStart s = start_of(r);
			if (!(s.flags & VOF_CARRIED)) {
				if (s.voice <= last_id) ok = false;			// ids rise
				last_id = s.voice;
				if (live.count(s.voice)) ok = false;
			}
			SReaderVoice v = { s.sound, (uint8_t)(s.flags & ~VOF_CARRIED), { s.position[0], s.position[1], s.position[2] },
			                   s.volume, s.frequency, s.occlusion, false };
			live[s.voice] = v;
			break;
		}
		case SND_UPDATE: {
			SSndUpdate u = dec<SSndUpdate>(r);
			auto it = live.find(u.voice);
			if (it == live.end()) { ok = false; break; }
			if (u.mask & VUF_POSITION) memcpy(it->second.pos, u.position, sizeof(u.position));
			if (u.mask & VUF_VOLUME) it->second.volume = u.volume;
			if (u.mask & VUF_FREQUENCY) it->second.frequency = u.frequency;
			if (u.mask & VUF_OCCLUSION) it->second.occlusion = u.occlusion;
			break;
		}
		case SND_REWIND: {
			auto it = live.find(dec<SSndRewind>(r).voice);
			if (it == live.end()) ok = false; else it->second.stopping = false;
			break;
		}
		case SND_STOPPING: {
			auto it = live.find(dec<SSndStopping>(r).voice);
			if (it == live.end()) ok = false; else it->second.stopping = true;
			break;
		}
		case SND_STOP:
			if (!live.erase(dec<SSndStop>(r).voice)) ok = false;
			break;
		}
	}
};

static bool same(const std::map<uint32_t, SReaderVoice>& a, const std::map<uint32_t, SReaderVoice>& b)
{
	if (a.size() != b.size()) return false;
	for (auto& kv : a) {
		auto it = b.find(kv.first);
		if (it == b.end()) return false;
		const SReaderVoice &x = kv.second, &y = it->second;
		if (x.sound != y.sound || x.flags != y.flags || memcmp(x.pos, y.pos, sizeof(x.pos)) || x.volume != y.volume ||
		    x.frequency != y.frequency || x.occlusion != y.occlusion || x.stopping != y.stopping)
			return false;
	}
	return true;
}

// The map of the world encoder, as the sound encoder sees it.
struct SMap : ISrmPuppetMap
{
	std::map<uint32_t, uint32_t> key_of, puppet_of;
	uint32_t KeyOf(uint32_t object) const { auto i = key_of.find(object); return i == key_of.end() ? 0 : i->second; }
	uint32_t PuppetOf(uint32_t key) const { auto i = puppet_of.find(key); return i == puppet_of.end() ? 0 : i->second; }
};

// START carries the puppet of the sound's object (C.7.9): looked up at the start, and once more by the first key group
// that comes at least a second later; afterwards by the capture's key, so a reused address is never taken for it.
static void test_puppets()
{
	SEnv e;
	SMap m;
	const float p[3] = { 1, 2, 3 };
	e.begin(1);
	e.b.Start(1, "a", 0, 0, p, 1, 1, 1, 10, 0, 0xA0);
	e.feed(0);
	eq(start_of(only(e.collect(), BT_SND)[0]).puppet, 0, "without a map no puppet");

	e.take();
	e.enc.Puppets(&m);
	m.key_of[0xA0] = 7;
	m.puppet_of[7] = 3;
	e.begin(2);
	e.b.Start(1, "a", 0, 0, p, 1, 1, 1, 10, 0, 0xA0);		// known
	e.b.Start(2, "b", 0, 0, p, 1, 1, 1, 10, 0, 0xB0);		// its puppet comes with the next world tick
	e.b.Start(3, "c", 0, 0, p, 1, 1, 1, 10, 0, 0xC0);		// never gets one
	e.b.Start(4, "d", 0, 0, p, 1, 1, 1, 10, 0);				// no object
	e.feed(0);
	std::vector<SRec> r = only(e.collect(), BT_SND, SND_START);
	eq(r.size(), 4, "four starts");
	eq(start_of(r[0]).puppet, 3, "the puppet of a known object");
	eq(start_of(r[1]).puppet, 0, "not known yet");
	eq(start_of(r[3]).puppet, 0, "no object");
	m.key_of[0xB0] = 8;
	m.puppet_of[8] = 4;
	m.puppet_of[7] = 9;				// the same object under a new puppet id
	e.key_at(500000);
	r = only(e.collect(), BT_SND, SND_START);
	eq(start_of(r[0]).puppet, 9, "key: the id the puppet has now");
	eq(start_of(r[1]).puppet, 4, "key: the puppet that came after the start");
	eq(start_of(r[2]).puppet, 0, "key: still none");
	e.key_at(4000000);
	e.collect();
	m.key_of[0xC0] = 10;			// another object at the address of one that is gone
	m.puppet_of[10] = 11;
	m.puppet_of.erase(8);			// the object of b is gone
	m.key_of[0xB0] = 12;			// and its address has a new owner
	m.puppet_of[12] = 13;
	e.key_at(4000000);
	r = only(e.collect(), BT_SND, SND_START);
	eq(start_of(r[0]).puppet, 9, "a keeps its puppet");
	eq(start_of(r[1]).puppet, 0, "b: the puppet is gone, the new owner of the address is not taken");
	eq(start_of(r[2]).puppet, 0, "c: an address is not asked again after a second");
	// A new epoch: the objects are gone, the voices play on.
	e.enc.Epoch(1, e.out);
	e.key_at(4000000);
	r = only(e.collect(), BT_SND, SND_START);
	eq(r.size(), 4, "the voices live on");
	for (const SRec& x : r) eq(start_of(x).puppet, 0, "no puppet of the epoch before");
}

static void test_random_life()
{
	std::mt19937 rng(12345);
	SEnv e;
	std::vector<uint32_t> walk_live;
	uint32_t next_walk = 1;
	SReader full;
	std::vector<SReader> from_key;			// readers that began at a key group
	int mismatches = 0;
	for (int g = 0; g < 300; ++g) {
		const bool key = g % 4 == 3;
		if (g) e.group(key);
		if (key) {
			std::vector<SRec> k = only(e.collect(), BT_SND);
			SReader r;
			for (const SRec& x : k) r.apply(x);
			for (SReader& o : from_key) for (const SRec& x : k) if (x.type == SND_GLOBALS) o.apply(x);
			for (const SRec& x : k) full.apply(x);	// carried STARTs replace equal state
			check(r.ok, "a key group reads alone");
			if (!same(r.live, full.live)) ++mismatches;
			from_key.push_back(r);
			if (from_key.size() > 6) from_key.erase(from_key.begin());
		}
		for (int u = 0; u < 20; ++u) {
			e.begin(1000 + g * 1000 + u * 50);
			const int events = rng() % 12;
			for (int k = 0; k < events; ++k) {
				const int what = rng() % 10;
				if (what < 2 || walk_live.empty()) {
					const uint32_t id = next_walk++;
					e.start(id, ("s" + std::to_string(rng() % 40)).c_str(), rng() % 32, rng() % 1000, (float)(rng() % 100));
					walk_live.push_back(id);
				} else {
					const size_t i = rng() % walk_live.size();
					const uint32_t id = walk_live[i];
					const float p[3] = { (float)(rng() % 1000), 1, 2 };
					if (what < 6) e.b.Update(id, rng() % 16, p, (rng() % 100) / 10.f, 0.5f + (rng() % 10) / 4.f, (rng() % 256) / 255.f);
					else if (what == 6) e.b.Rewind(id, rng() % 500);
					else if (what == 7) e.b.Stopping(id);
					else { e.b.Stop(id, rng() % 2); walk_live.erase(walk_live.begin() + i); }
				}
			}
			e.feed(u * 40000);
		}
		std::vector<SRec> s = only(e.collect(), BT_SND);
		for (const SRec& x : s) full.apply(x);
		for (SReader& o : from_key) for (const SRec& x : s) o.apply(x);
		for (SReader& o : from_key) if (!same(o.live, full.live) || !o.ok) ++mismatches;
		check(full.ok, "the whole stream reads");
		if (full.live.size() != e.enc.Live()) ++mismatches;
	}
	eq(mismatches, 0, "readers from any key group agree with the whole stream");
	check(full.live.size() == walk_live.size() || walk_live.size() > kMaxVoices, "the reader holds what the walk holds");
}

int main()
{
	setvbuf(stdout, nullptr, _IONBF, 0);
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
	printf("x87 at 24 bits\n");
#endif
	test_records();
	test_times();
	test_key();
	test_pause();
	test_take_and_generation();
	test_limit();
	test_values();
	test_dictionary();
	test_table();
	test_full_group();
	test_builder();
	test_hostile();
	test_puppets();
	test_random_life();
	if (g_fail) {
		printf("%d of %d checks failed\n", g_fail, g_checks);
		return 1;
	}
	printf("all ok, %d checks\n", g_checks);
	return 0;
}
