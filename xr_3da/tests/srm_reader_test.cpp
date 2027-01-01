// Standalone test of srm_demo/dev/SrmReaderCore.h (not part of any vcxproj): the reader core on synthetic takes
// (spec L.1): info, segments and marks, g(t), the camera with cuts, the 2D list at t after any seek order, unsealed
// marks flagged and late tail records dropped, the index by scan, Check, and hostile files. From Git Bash at the root
// of the repository; srm_zlib.lib comes from xr_3da/srm_zlib/srm_zlib.vcxproj (see srm_deflate_test.cpp):
//
//   D=../srm_demo/format; C=../srm_demo/crypto
//   F="../srm_demo/dev/SrmReaderCore.cpp ../srm_demo/dev/SrmReaderInterval.cpp ../srm_demo/dev/SrmPaceMap.cpp $D/SrmStructure.cpp $D/SrmContainer.cpp $D/SrmDeflate.cpp $D/SrmCodec.cpp $D/SrmRecords.cpp $D/SrmRecordsWorld.cpp $D/SrmIndex.cpp $C/SrmSha256.cpp $C/SrmCryptoCng.cpp $C/SrmSeal.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_reader_test /O2 /MD $F ../../libraries/Release/srm_zlib.lib"
//   SRM_TEST_OUT=srm_reader_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_reader_test /O2 /MD /arch:SSE /fp:fast /DSRM_TEST_X87_24 $F ../../libraries/Release/srm_zlib.lib"
//   intermediate/srm_tests_bin/srm_reader_test/srm_reader_test.exe [demo files]
//
// With demo files (the takes of P19b, takes of srm_demo_playback; they are never committed) only the borders of their key
// intervals are tested: nothing jumps there and nothing that moves rests.
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "srm_demo/dev/SrmReaderCore.h"
#include "srm_demo/dev/SrmReaderInterval.h"
#include "srm_demo/format/SrmStructure.h"

using namespace srmd;
typedef std::vector<uint8_t> Bytes;

static int g_failed = 0, g_checks = 0;

static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_failed <= 80)
		printf("FAIL: %s\n", what.c_str());
	return ok;
}
static std::string num(uint64_t v) { return std::to_string(v); }
static void set32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i)); }
static void append(Bytes& to, const Bytes& what) { to.insert(to.end(), what.begin(), what.end()); }

static const uint64_t kMs = 1000, kSecond = 1000000;
static const uint64_t kFrequency = 10000000, kQpc0 = 123456789;

// ---------------------------------------------------------------------------------------------
// Memory source
// ---------------------------------------------------------------------------------------------

struct SMemSource : ISrmByteSource
{
	const Bytes& data;
	uint32_t reads, fail_at;		// fail_at: this read fails; 0 never
	explicit SMemSource(const Bytes& d) : data(d), reads(0), fail_at(0) {}
	bool ReadAt(uint64_t offset, void* p, size_t n) override
	{
		if (++reads == fail_at)
			return false;
		if (offset > data.size() || n > data.size() - offset) {
			check(false, "a read outside the file");
			return false;
		}
		if (n) memcpy(p, &data[size_t(offset)], n);
		return true;
	}
	uint64_t Size() const override { return data.size(); }
private:
	SMemSource& operator=(const SMemSource&);
};

// ---------------------------------------------------------------------------------------------
// A recorder of synthetic takes with real records
// ---------------------------------------------------------------------------------------------

static SPrivateKey new_key()
{
	CSigningKey k;
	SPrivateKey out = {};
	if (!k.Generate() || !k.Export(out)) check(false, "no key");
	return out;
}
static SSignature sign(const SPrivateKey& key, const SSha256& digest)
{
	CSigningKey k;
	SSignature s = {};
	if (!k.Import(key) || !k.Sign(digest, s)) check(false, "no signature");
	return s;
}

static void fix_crc(Bytes& b) { set32(&b[36], BlockCrc(&b[0], b.data() + 40, b.size() - 40)); }

static Bytes make_block(uint8_t type, uint8_t flags, uint32_t seq, uint32_t epoch, uint64_t t, uint32_t records,
	const Bytes& raw, uint8_t version = 1)
{
	SBlockHeader h = {};
	h.type = type;
	h.version = version;
	h.flags = flags;
	h.seq = seq;
	h.epoch = epoch;
	h.t_us = t;
	h.records = records;
	h.raw = h.stored = uint32_t(raw.size());
	Bytes stored = raw;
	if (raw.size() >= 64 && type != BT_HEAD && type != BT_SEAL && type != BT_END) {
		CDeflater z;
		z.Init(6);
		Bytes packed(raw.size());
		size_t n = 0;
		if (z.Compress(raw.data(), raw.size(), packed.data(), packed.size(), n) && n < raw.size()) {
			packed.resize(n);
			stored = packed;
			h.codec = 1;
			h.stored = uint32_t(n);
		}
	}
	Bytes b(40);
	EncodeBlockHeader(h, &b[0]);
	append(b, stored);
	fix_crc(b);
	return b;
}

// Records of one stream of one group, framed as E.6 wants it.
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
	void clear() { count = 0; w.Begin(buf.data(), buf.size(), 0); }
};

struct SScript;

// Layout of the take made by SRecorder::run (times in ms):
//   epoch 0: 0 to 5000. STATE (loading) at 0, level ready and LEVEL l01_escape from 1000, TIMER start at 2500,
//            camera cut at 3000.
//   epoch 1: 5000 to 6000, main menu (KERNEL disconnect at 5000).
//   epoch 2: 6000 to the end, loading (KERNEL start at 6000), dwTimeGlobal starts again at 50, level ready and
//            LEVEL l02_garbage from 7000.
// A frame every 10 ms: one F and one camera sample; a 2D list every 50 ms whose text names its number k.
// Groups of one second; key groups at 0, 4, 5 and 6 s.
struct SRecorder
{
	Bytes file;
	std::vector<uint64_t> offsets;		// of every block
	SPrologue p;
	SPrivateKey key;
	CChain chain;
	CIndexBuilder ix;
	uint32_t seq, seals, since, epoch;
	uint64_t raw;
	std::map<std::string, uint32_t> dict;
	SStream s_dict, s_evt, s_frame, s_cam, s_ui;
	SFrameAnchor frame_base;
	SCamRec cam_base;
	C2DListState ui;
	bool key_group;
	uint32_t key_flags;
	bool extras;						// also DICT FONT, UI2D VIDEO and WORLD blocks (test_sources)
	bool sequence = false;		// one over the level from 2 to 3.5 s, one over the menu at 5.2 s
	bool turns = false;			// CAM TURN records of Turn(), and one at 2605 ms that belongs to no C
	bool timer_only = false;	// lists of the timer alone from 5 to 5.2 s and from 6 to 6.1 s
	SStream s_world;
	uint8_t frame_version = 1;
	bool lock = false;			// a lockstep take: the game advances 5 ms per 10 ms frame, STATE names the feature

	SRecorder() : p(), key(), seq(0), seals(0), since(0), epoch(0), raw(0), frame_base(), cam_base(), key_group(true),
		key_flags(0), extras(false) {}

	void put(const Bytes& b)
	{
		SBlockHeader h = {};
		DecodeBlockHeader(b.data(), h);
		offsets.push_back(file.size());
		ix.Block(h.type, h.flags, h.seq, h.epoch, h.t_us, file.size());
		append(file, b);
		chain.Add(b.data(), b.data() + 40, b.size() - 40);
		raw += h.raw;
		++seq;
		++since;
	}
	void feed(uint8_t type, const Bytes& payload, uint64_t t0)
	{
		if (type != BT_FRAME && type != BT_EVT) return;
		CRecordReader r;
		r.Begin(payload.data(), payload.size(), t0);
		uint64_t t;
		uint8_t rt;
		const uint8_t* body;
		size_t n;
		while (r.Next(t, rt, body, n)) ix.Record(type, t, rt, body, n, true);
	}
	void flush(SStream& s, uint8_t type, uint8_t flags)
	{
		if (!s.count) return;
		const Bytes payload = s.bytes();
		put(make_block(type, flags, seq, epoch, s.t0, s.count, payload, type == BT_FRAME ? frame_version : uint8_t(1)));
		feed(type, payload, s.t0);
		s.clear();
	}

	void begin(uint8_t head_version = 1)
	{
		RandomBytes(p.take_id, 16);
		RandomBytes(p.process_id, 16);
		p.ordinal = 2;
		file.resize(64);
		EncodePrologue(p, &file[0]);
		chain.Start(file.data());
		ix.Reset();
		ix.Frequency(kFrequency);
		key = new_key();
		SPublicKey pub = {};
		{
			CSigningKey k;
			k.Import(key);
			pub = k.Public();
		}
		uint8_t buf[4096];
		CHeadWriter w;
		w.Begin(buf, sizeof(buf));
		const char* t1 = "schema=1\nbuilt=2026-12-14\n";
		w.Text(HT_SCHEMA, t1, strlen(t1));
		const char* t2 = "branch=feat-srm-demos\ncommit=0123456789abcdef0123456789abcdef01234567\nconfig=Release\nmaster_gold=0\nflavour=00000005\n";
		w.Text(HT_BUILD, t2, strlen(t2));
		w.Bin(HT_KEY0, pub.xy, 64);
		SHeadClock clock = {};
		clock.qpc = kQpc0;
		clock.qpc_frequency = kFrequency;
		SYSTEMTIME st = {};
		st.wYear = 2026; st.wMonth = 12; st.wDay = 14; st.wHour = 21; st.wMinute = 3; st.wSecond = 5;
		FILETIME ft = {};
		SystemTimeToFileTime(&st, &ft);
		clock.utc_filetime = (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
		uint8_t c[96];
		check(Encode(clock, c, sizeof(c)) == 96, "clock tag");
		w.Bin(HT_CLOCK, c, 96);
		const char* t11 = "width=1280\nheight=720\nfullscreen=1\ngamma=3fa00000\nbrightness=7fc00000\n";		// 1.25, not a number, none
		w.Text(HT_VIDEO, t11, strlen(t11));
		check(w.Ok(), "HEAD written");
		put(make_block(BT_HEAD, 0, 0, 0, 0, 0, Bytes(buf, buf + w.Size()), head_version));
		since = 1;
	}

	uint32_t name(uint8_t kind, const std::string& s, uint64_t t)
	{
		const std::string k = num(kind) + "/" + s;
		auto it = dict.find(k);
		if (it != dict.end()) return it->second;
		const uint32_t id = uint32_t(dict.size() + 1);
		dict[k] = id;
		SDictEntry e = {};
		e.id = id;
		e.kind = kind;
		e.s = s.c_str();
		e.n = uint32_t(s.size());
		uint8_t b[512];
		const size_t n = Encode(e, b, sizeof(b));
		check(n > 0, "dictionary entry");
		s_dict.put(t, DICT_ENTRY, b, n);
		return id;
	}

	template <class T> void evt(uint64_t t, uint8_t type, const T& v)
	{
		uint8_t b[512];
		const size_t n = Encode(v, b, sizeof(b));
		check(n > 0 || type == EVT_DEATH, "EVT record " + num(type));
		s_evt.put(t, type, b, n);
	}

	void seal(uint64_t t)
	{
		flush(s_dict, BT_DICT, 0);
		flush(s_evt, BT_EVT, 0);
		flush(s_frame, BT_FRAME, 0);
		flush(s_cam, BT_CAM, uint8_t(key_flags));
		flush(s_world, BT_WORLD, uint8_t(key_flags));
		flush(s_ui, BT_UI2D, uint8_t(key_flags));
		const SPrivateKey next = new_key();
		SPublicKey next_pub = {};
		{
			CSigningKey k;
			k.Import(next);
			next_pub = k.Public();
		}
		SSealPayload s = {};
		s.index = seals;
		s.blocks = since;
		s.chain = chain.Head();
		s.t_us = t;
		s.next_key = next_pub;
		s.seq = seq;
		s.epoch = epoch;
		uint8_t pay[kSealSize];
		Encode(s, pay, sizeof(pay));
		s.sig = sign(key, SealDigest(p.take_id, pay));
		Encode(s, pay, sizeof(pay));
		SBlockHeader h = {};
		h.type = BT_SEAL;
		h.version = 1;
		h.seq = seq;
		h.epoch = epoch;
		h.t_us = t;
		h.stored = h.raw = kSealSize;
		Bytes b(40);
		EncodeBlockHeader(h, &b[0]);
		b.insert(b.end(), pay, pay + kSealSize);
		fix_crc(b);
		put(b);
		++seals;
		since = 0;
		key = next;
	}

	void finish()
	{
		const uint64_t raw_before = raw;
		const uint64_t at = file.size();
		Bytes index(ix.Bound());
		index.resize(ix.Finish(index.data(), index.size()));
		Bytes ib = make_block(BT_INDEX, 0, seq, epoch, last_t, 0, index);
		put(ib);
		SEndPayload e = {};
		e.reason = 1;
		e.seq = seq;
		e.t_us = last_t;
		e.seals = seals;
		e.raw_bytes = raw_before;
		e.chain = chain.Head();
		e.index_hash = Sha256(ib.data() + 40, ib.size() - 40);
		e.epoch = epoch;
		uint8_t pay[kEndSize];
		Encode(e, pay, sizeof(pay));
		e.sig = sign(key, EndDigest(p.take_id, pay));
		Encode(e, pay, sizeof(pay));
		SBlockHeader h = {};
		h.type = BT_END;
		h.version = 1;
		h.seq = seq;
		h.epoch = epoch;
		h.t_us = last_t;
		h.stored = h.raw = kEndSize;
		Bytes b(40);
		EncodeBlockHeader(h, &b[0]);
		b.insert(b.end(), pay, pay + kEndSize);
		fix_crc(b);
		put(b);
		uint8_t tr[16];
		EncodeTrailer(at, tr);
		file.insert(file.end(), tr, tr + 16);
	}

	uint64_t last_t = 0;

	// One frame at ms: F, camera, and every 50 ms a 2D list.
	void frame(uint64_t ms, uint32_t frame_flags = 0)
	{
		const uint64_t t = ms * kMs;
		last_t = t;
		const bool ready = (ms >= 1000 && ms < 5000) || ms >= 7000;
		if (!s_frame.count) {
			uint8_t b[64];
			const size_t n = Encode(frame_base, b, sizeof(b));
			s_frame.put(t, FRAME_ANCHOR, b, n);
		}
		SFrameRec f = {};
		f.qpc = kQpc0 + ms * (kFrequency / 1000);
		f.flags = FRF_ACTIVE | FRF_RENDERED | (ready ? FRF_LEVEL_READY : 0u) | (lock ? FRF_DRIVEN_BRANCH : 0u) | frame_flags;
		f.time_global = uint32_t(lock ? 1000 + ms / 10 * 5 : TimeGlobal(ms));
		f.ftime_delta = 0x3C23D70A;
		f.measured = 0x3C23D70A;
		f.time_delta = lock ? 5 : 10;
		f.frame = frame_base.frame + 1;
		f.steps = frame_base.steps + 1;
		uint8_t b[128];
		const size_t n = Encode(f, frame_base, b, sizeof(b));
		check(n > 0, "F record");
		s_frame.put(t, FRAME_F, b, n);
		Advance(frame_base, f);

		if (!s_cam.count) cam_base = SCamRec();
		SCamRec c = Cam(ms);
		const size_t m = Encode(c, cam_base, b, sizeof(b));
		check(m > 0, "C record");
		s_cam.put(lock ? t + 3 * kMs : t, CAM_C, b, m);		// lockstep: the picture after the pacer, as the game takes it
		cam_base = c;
		SCamTurn turn;
		if (turns && Turn(ms, turn))
			s_cam.put(t, CAM_TURN, b, Encode(turn, b, sizeof(b)));
		if (turns && ms == 2600) {
			const SCamTurn stray = { 1.f, 1.f, { 9, 9, 9 } };
			s_cam.put(t + 5 * kMs, CAM_TURN, b, Encode(stray, b, sizeof(b)));
		}

		if (ms % 50 == 0) list(t, ms / 50);
		if (extras) more(t, ms);
	}

	// A font record at 500 ms, a second one of the same font and one whose texture is no texture at 600 ms; two films on
	// every list from 2000 to 2500 ms; a puppet that a key group states and that moves 10 times per second.
	void font(uint64_t t, uint32_t texture, uint16_t w)
	{
		static const SFontGlyph glyphs[3] = { { 1, 2, 3 }, { 4, 5, 6 }, { 7, 8, 9 } };
		SDictFont f = {};
		f.font = name(DK_FONT, "ui_font_letter_18", t);
		f.texture = texture;
		f.texture_width = w; f.texture_height = 256; f.line_height = 18; f.interval_x = 1; f.interval_y = 1;
		f.count = 3; f.items = glyphs;
		uint8_t b[256];
		const size_t n = Encode(f, b, sizeof(b));
		check(n > 0, "DICT FONT");
		s_dict.put(t, DICT_FONT, b, n);
	}
	void more(uint64_t t, uint64_t ms)
	{
		uint8_t b[256];
		if (ms == 500) font(t, name(DK_TEXTURE, "ui/font", t), 512);
		if (ms == 600) { font(t, name(DK_TEXTURE, "ui/font", t), 1024); font(t, name(DK_LEVEL, "l01_escape", t), 512); }
		if (ms % 50 == 0 && ms >= 2000 && ms < 2500)
			for (uint32_t i = 0; i < 2; ++i) {
				const SUi2dVideo v = { name(DK_TEXTURE, i ? "ui/film2" : "ui/film1", t), uint32_t(ms + i) };
				s_ui.put(t, UI2D_VIDEO, b, Encode(v, b, sizeof(b)));
			}
		if (ms % 1000 == 0 && (ms == 0 || ms == 4000 || ms == 5000 || ms == 6000)) {
			SWorldSpawn w = {};
			w.puppet = 7; w.cls = 1; w.visual = name(DK_VISUAL, "actors/hero", t); w.section = name(DK_SECTION, "stalker", t);
			const size_t n = Encode(w, b, sizeof(b));
			check(n > 0, "SPAWN");
			s_world.put(t, WORLD_SPAWN, b, n);
		}
	}

	void list(uint64_t t, uint64_t k)
	{
		S2DCmd cmd[3] = {};
		S2DVertex v[4] = {};
		cmd[0].prim = PRIM_QUAD; cmd[0].group = 1; cmd[0].colour = 0xFF00FF00u; cmd[0].vertex_count = 2;
		v[0].x = float(k); v[0].y = 2; v[1].x = float(k) + 10; v[1].y = 12;
		cmd[1].prim = PRIM_TEXT; cmd[1].group = 6; cmd[1].colour = 0xFFFFFFFFu; cmd[1].vertex_count = 1;
		cmd[1].first_vertex = 2; cmd[1].font = name(DK_FONT, "ui_font_letter_18", t); cmd[1].text_height = 18;
		cmd[1].text_scale = 1; sprintf_s(cmd[1].text, "k=%u", unsigned(k));
		v[2].x = 100; v[2].y = 200;
		cmd[2].prim = PRIM_TEXT; cmd[2].group = 11; cmd[2].colour = 0xFFFFFF00u; cmd[2].vertex_count = 1;
		cmd[2].first_vertex = 3; cmd[2].font = cmd[1].font; cmd[2].text_height = 18; cmd[2].text_scale = 1;
		strcpy_s(cmd[2].text, "timer");
		v[3].x = 10; v[3].y = 20;
		S2DList l = {};
		l.width = 1920; l.height = 1080; l.count = 3; l.cmd = cmd; l.vtx = v; l.vertex_total = 4;
		const uint64_t ms = k * 50;
		if (timer_only && ((ms >= 5000 && ms < 5200) || (ms >= 6000 && ms < 6100))) {
			l.count = 1;
			l.cmd = cmd + 2;
		}
		Bytes out(1 << 16);
		size_t written = 0;
		uint32_t records = 0;
		check(ui.Diff(l, key_group, out.data(), out.size(), written, records), "Diff");
		key_group = false;
		CRecordReader r;
		r.Begin(out.data(), written, t);
		uint64_t rt_t;
		uint8_t rt;
		const uint8_t* body;
		size_t n;
		while (r.Next(rt_t, rt, body, n)) s_ui.put(t, rt, body, n);
	}

	// Not a straight line, so that a g(t) from the wrong pair of frames shows.
	static uint64_t TimeGlobal(uint64_t ms) { return (ms < 6000 ? 1000 + ms : 50 + (ms - 6000)) + (ms % 30 == 0 ? 5 : 0); }
	static float CamX(uint64_t ms) { return float(ms) / 1000 + (ms >= 3000 ? 100.0f : 0.0f); }
	// Past 7.85 s the largest component of the packed rotation is y, and its sign flips: the slerp has to notice.
	static float Angle(uint64_t ms) { return -float(ms) / 1000 * 0.2f; }
	static SCamRec Cam(uint64_t ms)
	{
		SCamRec c = {};
		c.flags = ms == 3000 ? CAF_CUT : 0;
		c.word[0] = FloatBits(CamX(ms));
		c.word[1] = FloatBits(2.0f);
		c.word[2] = FloatBits(3.0f);
		c.word[CW_FOV] = FloatBits(67.5f + float(ms) / 1000);
		c.word[CW_ASPECT] = FloatBits(1.7777f);
		c.word[CW_NEAR] = FloatBits(0.2f);
		c.word[CW_FAR] = FloatBits(300.0f);
		const float a = Angle(ms);
		const float q[4] = { 0, sinf(a / 2), 0, cosf(a / 2) };
		c.rotation = QuatPack(q, 20);
		return c;
	}

	// From 1.5 to 2.5 s a tool's view turns by up to 0.6 rad; from 2 s on a turn of 0.25 rad is drawn too. False: no TURN.
	static bool Turn(uint64_t ms, SCamTurn& out)
	{
		out = SCamTurn();
		if (ms < 1500 || ms >= 2500)
			return false;
		out.drawn = ms >= 2000 ? 0.25f : 0.f;
		out.view = 0.1f + float(ms - 1500) / 2000;
		out.hud[0] = int16_t(ms / 10 % 100);
		out.hud[1] = -5;
		out.hud[2] = 7;
		return true;
	}

	STimerFacts tf() const { STimerFacts f = {}; f.split_index = -1; return f; }

	// Events at the start of a group, by second.
	void events(uint64_t s)
	{
		const uint64_t t = s * kSecond;
		if (key_group) {
			SEvtState st = {};
			st.tf = tf();
			if (s >= 3) st.tf.state = TFS_RUNNING;
			st.time_factor = 1;
			st.features = lock ? 1u << kPacedTimeFeatureBit : 0u;
			st.flags = STF_ACTIVE | (s == 0 || s == 6 ? STF_LOADING : 0) | (s == 5 ? STF_MENU : 0) |
				(s >= 1 && s < 5 ? STF_LEVEL_READY : 0);
			if (s >= 1 && s < 5) st.level = name(DK_LEVEL, "l01_escape", t);
			evt(t, EVT_STATE, st);
		}
		if (s == 5) { SEvtKernel k = {}; k.kind = KERNEL_DISCONNECT; evt(t, EVT_KERNEL, k); }
		if (s == 6) { SEvtKernel k = {}; k.kind = KERNEL_START; evt(t, EVT_KERNEL, k); }
	}
	void event_at(uint64_t ms)
	{
		const uint64_t t = ms * kMs;
		if (ms == 1000) { SEvtLevel l = { name(DK_LEVEL, "l01_escape", t) }; evt(t, EVT_LEVEL, l); }
		if (ms == 7000) { SEvtLevel l = { name(DK_LEVEL, "l02_garbage", t) }; evt(t, EVT_LEVEL, l); }
		if (sequence && (ms == 2000 || ms == 3500 || ms == 5200)) {
			SEvtSequence q = { ms != 3500, name(DK_NAME, "game_over", t) };
			evt(t, EVT_SEQUENCE, q);
		}
		if (ms == 2500) {
			SEvtTimer tm = {};
			tm.kind = TIMER_START;
			tm.tf = tf();
			tm.tf.state = TFS_RUNNING;
			tm.tf.start_reason = 3;
			evt(t, EVT_TIMER, tm);
		}
		if (ms == 1500) {
			// An id that does not rise: the reader ignores the entry.
			SDictEntry e = {};
			e.id = 1;
			e.kind = DK_LEVEL;
			e.s = "zzz";
			e.n = 3;
			uint8_t b[64];
			s_dict.put(t, DICT_ENTRY, b, Encode(e, b, sizeof(b)));
		}
		if (ms == 3500) {
			// A name outside the character set: the reader keeps the entry and resolves it to nothing.
			name(DK_LEVEL, "bad:name", t);
			SEvtTimer tm = {};
			tm.kind = TIMER_SPLIT;
			tm.tf = tf();
			tm.tf.state = TFS_RUNNING;
			tm.tf.split_index = 0;
			tm.tf.split_name = name(DK_TEXT, "first split", t);
			evt(t, EVT_TIMER, tm);
		}
	}

	// Seconds [from, to): groups of one second, sealed. A tail: the groups up to 'to', then an unsealed rest up to
	// tail_end_ms with extra events, and no END.
	void run(uint64_t to_s, bool close)
	{
		for (uint64_t s = 0; s < to_s; ++s) {
			if (s == 5 || s == 6) { ++epoch; ui_key(); }
			if (s == 4) ui_key();
			// The key group at 4 s repeats the camera of the last rendered frame (E.6a CAM): forward play must not
			// take it as a sample, or the camera would stand still from 3990 to 3995 ms.
			if (s == 4) carried(3995 * kMs, 3990);
			events(s);
			for (uint64_t ms = s * 1000; ms < s * 1000 + 1000; ms += 10) {
				event_at(ms);
				frame(ms);
			}
			seal(s * kSecond + 995 * kMs);
			key_flags = 0;
		}
		if (close) finish();
	}
	void ui_key() { key_group = true; key_flags = BF_KEY; }
	void carried(uint64_t t, uint64_t ms)
	{
		if (!s_cam.count) cam_base = SCamRec();
		SCamRec c = Cam(ms);
		c.flags = CAF_CARRIED;
		uint8_t b[128];
		const size_t m = Encode(c, cam_base, b, sizeof(b));
		check(m > 0, "carried C record");
		s_cam.put(t, CAM_C, b, m);
		cam_base = c;
	}

	// Unsealed records from 'from_s' seconds to tail_end_ms in one group; a TIMER split at +100 ms, a DEATH at
	// +1600 ms.
	void tail(uint64_t from_s, uint64_t tail_end_ms)
	{
		const uint64_t s0 = from_s * 1000;
		for (uint64_t ms = s0; ms < tail_end_ms; ms += 10) {
			if (ms == s0 + 100) {
				SEvtTimer tm = {};
				tm.kind = TIMER_SPLIT;
				tm.tf = tf();
				tm.tf.split_index = 1;
				evt(ms * kMs, EVT_TIMER, tm);
			}
			if (ms == s0 + 1600) evt(ms * kMs, EVT_DEATH, SEvtDeath());
			frame(ms);
		}
		flush(s_dict, BT_DICT, 0);
		flush(s_evt, BT_EVT, 0);
		flush(s_frame, BT_FRAME, 0);
		flush(s_cam, BT_CAM, 0);
		flush(s_ui, BT_UI2D, 0);
	}
};

// ---------------------------------------------------------------------------------------------
// Expectations
// ---------------------------------------------------------------------------------------------

static bool near_f(float a, float b, float tol) { return fabsf(a - b) <= tol; }

// The camera that the reader has to give at t (in microseconds), from the samples of SRecorder.
static bool expected_cam(uint64_t t, uint64_t last_ms, uint64_t end_ms, SReaderCam& out)
{
	const uint64_t ms = t / kMs;
	const bool level = (ms >= 1000 && ms < 5000) || (ms >= 7000 && t < end_ms * kMs);
	if (!level) return false;
	uint64_t m0 = (t / (10 * kMs)) * 10;
	if (m0 > last_ms) m0 = last_ms;
	const uint64_t m1 = m0 + 10;
	float f = float(int64_t(t - m0 * kMs)) / float(10 * kMs);
	const bool hold = m1 > last_ms || m1 >= end_ms || m1 == 3000 || m1 == 5000;
	if (hold) f = 0;
	const SCamRec a = SRecorder::Cam(m0), b = SRecorder::Cam(hold ? m0 : m1);
	for (int i = 0; i < 3; ++i) {
		const float x0 = BitsFloat(a.word[i]), x1 = BitsFloat(b.word[i]);
		out.pos[i] = x0 + (x1 - x0) * f;
	}
	out.fov = BitsFloat(a.word[CW_FOV]) + (BitsFloat(b.word[CW_FOV]) - BitsFloat(a.word[CW_FOV])) * f;
	const float angle = SRecorder::Angle(m0) + (SRecorder::Angle(hold ? m0 : m1) - SRecorder::Angle(m0)) * f;
	out.rot[0] = 0; out.rot[1] = sinf(angle / 2); out.rot[2] = 0; out.rot[3] = cosf(angle / 2);
	out.flags = a.flags;
	return true;
}

static int64_t expected_g(uint64_t t, uint64_t last_ms)
{
	uint64_t m0 = (t / (10 * kMs)) * 10;
	if (m0 >= last_ms) return int64_t(SRecorder::TimeGlobal(last_ms) * 1000);
	const uint64_t m1 = m0 + 10;
	const int64_t g0 = int64_t(SRecorder::TimeGlobal(m0) * 1000), g1 = int64_t(SRecorder::TimeGlobal(m1) * 1000);
	if (g1 < g0) return g0;
	return g0 + (g1 - g0) * int64_t(t - m0 * kMs) / int64_t(10 * kMs);
}

// The 2D list at t names k = the last list at or before t.
static bool list_is(const S2DList& l, uint64_t k)
{
	if (l.count != 3 || l.width != 1920) return false;
	char want[32];
	sprintf_s(want, "k=%u", unsigned(k));
	bool text = false, quad = false;
	for (uint32_t i = 0; i < l.count; ++i) {
		const S2DCmd& c = l.cmd[i];
		if (c.prim == PRIM_TEXT && c.group == 6) text = strcmp(c.text, want) == 0;
		if (c.prim == PRIM_QUAD && c.first_vertex < l.vertex_total) quad = l.vtx[c.first_vertex].x == float(k);
	}
	return text && quad;
}

static std::string seg_text(const CReaderCore& r)
{
	std::string s;
	for (uint32_t i = 0; i < r.SegmentCount(); ++i) {
		SReaderSegment g = {};
		r.Segment(i, g);
		s += num(g.kind) + "/" + num(g.epoch) + ":" + num(g.t0_us / kMs) + "-" + num(g.t1_us / kMs) + "[" + g.level + "] ";
	}
	return s;
}
static std::string mark_text(const CReaderCore& r)
{
	std::string s;
	for (uint32_t i = 0; i < r.MarkCount(); ++i) {
		SReaderMark m = {};
		r.Mark(i, m);
		s += num(m.kind) + "@" + num(m.t_us / kMs) + (m.unsealed ? "u" : "") + "[" + m.text + "] ";
	}
	return s;
}

// ---------------------------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------------------------

// last_ms: the last frame that may be used; end_ms: the end of the last segment.
static void test_queries(CReaderCore& r, uint64_t last_ms, uint64_t end_ms, const std::string& what, std::mt19937& rng)
{
	// g(t)
	int bad = 0;
	for (int i = 0; i < 3000; ++i) {
		const uint64_t t = rng() % ((last_ms + 500) * kMs);
		const int64_t g = r.GlobalUs(t), want = expected_g(t, last_ms);
		if (g != want && ++bad < 4) check(false, what + ": g(" + num(t) + ") = " + num(g) + ", want " + num(want));
	}
	check(bad == 0, what + ": g(t) at 3000 times");

	// The camera, in random order.
	bad = 0;
	for (int i = 0; i < 3000; ++i) {
		const uint64_t t = rng() % ((last_ms + 500) * kMs);
		SReaderCam c = {}, e = {};
		const bool got = r.Camera(t, c), want = expected_cam(t, last_ms, end_ms, e);
		bool ok = got == want;
		if (ok && got)
			ok = near_f(c.pos[0], e.pos[0], 2e-4f) && near_f(c.pos[1], e.pos[1], 1e-5f) && near_f(c.fov, e.fov, 1e-4f) &&
				near_f(fabsf(c.rot[1]), fabsf(e.rot[1]), 2e-5f) && near_f(fabsf(c.rot[3]), fabsf(e.rot[3]), 2e-5f) &&
				c.flags == e.flags && near_f(c.aspect, 1.7777f, 0) && near_f(c.zfar, 300, 0);
		if (!ok && ++bad < 4)
			check(false, what + ": camera at " + num(t) + " got " + num(got) + " x " + std::to_string(c.pos[0]) +
				" want " + num(want) + " x " + std::to_string(e.pos[0]));
	}
	check(bad == 0, what + ": camera at 3000 times");

	// The span without a cut: the camera is there from 1 to 5 s with a cut at 3 s, and from 7 s.
	struct SSpan { uint64_t t, t0, t1; };
	const SSpan spans[] = { { 2000 * kMs, 1850 * kMs, 2150 * kMs }, { 2950 * kMs, 2800 * kMs, 3000 * kMs - 1 }, { 3000 * kMs, 3000 * kMs, 3150 * kMs },
		{ 3000 * kMs - 1, 2850 * kMs - 1, 3000 * kMs - 1 }, { 3100 * kMs, 3000 * kMs, 3250 * kMs }, { 1050 * kMs, 1000 * kMs, 1200 * kMs },
		{ 4900 * kMs, 4750 * kMs, 5000 * kMs - 1 } };
	for (size_t i = 0; i < sizeof(spans) / sizeof(spans[0]); ++i) {
		const SSpan& s = spans[i];
		uint64_t t0 = 0, t1 = 0;
		if (last_ms < 5000) break;
		const bool got = r.CameraSpan(s.t, 150 * kMs, t0, t1);
		check(got && t0 == s.t0 && t1 == s.t1, what + ": span at " + num(s.t) + " is " + num(t0) + " to " + num(t1));
	}
	uint64_t none0 = 0, none1 = 0;
	check(!r.CameraSpan(500 * kMs, 150 * kMs, none0, none1) && none0 == 500 * kMs && none1 == none0, what + ": no span where no camera is");

	// The 2D list after any seek order: random, forward, backward.
	std::vector<uint64_t> times;
	for (int i = 0; i < 400; ++i) times.push_back(rng() % ((last_ms + 300) * kMs));
	for (uint64_t t = 0; t < (last_ms + 100) * kMs; t += 37 * kMs) times.push_back(t);
	for (uint64_t t = (last_ms + 100) * kMs; t > 41 * kMs; t -= 41 * kMs) times.push_back(t);
	bad = 0;
	for (size_t i = 0; i < times.size(); ++i) {
		const uint64_t t = times[i];
		uint64_t k = t / (50 * kMs);
		if (k * 50 > last_ms) k = last_ms / 50;
		S2DList l = {};
		const bool got = r.List2D(t, l);
		if ((!got || !list_is(l, k) || r.List2DTime() != k * 50 * kMs) && ++bad < 4)
			check(false, what + ": 2D list at " + num(t) + " (" + num(got) + ", " + num(l.count) + ", " + num(r.List2DTime()) + ")");
	}
	check(bad == 0, what + ": 2D list at " + num(times.size()) + " times in any order");
}

static void test_closed()
{
	std::mt19937 rng(7);
	SRecorder rec;
	rec.begin();
	rec.run(10, true);
	SMemSource src(rec.file);
	CReaderCore r;
	check(r.Open(src) == RO_OK, "closed: Open");
	SReaderInfo info = {};
	r.Info(info);
	check(memcmp(info.take_id, rec.p.take_id, 16) == 0 && info.ordinal == 2, "closed: take id and ordinal");
	check(info.checked == 0 && info.state == ST_CLOSED && info.end_reason == 1, "closed: unchecked state from END");
	check(info.flavour == 5, "closed: flavour " + num(info.flavour));
	check(info.fullscreen == 1 && info.gamma == 1.25f && info.brightness == 1.f && info.contrast == 1.f, "closed: the picture of HEAD");
	check(strcmp(info.build, "feat-srm-demos 0123456789ab Release") == 0, std::string("closed: build ") + info.build);
	check(strcmp(info.recorded_utc, "2026-12-14 21:03:05 UTC") == 0, std::string("closed: utc ") + info.recorded_utc);
	check(info.length_us == 9995 * kMs, "closed: length " + num(info.length_us));
	check(info.file_bytes == rec.file.size() && info.source == RS_NONE && info.playable == 1, "closed: size, source");
	check(info.last_seal_us == 9995 * kMs, "closed: last seal " + num(info.last_seal_us));

	volatile long percent = 0;
	check(r.Index(nullptr, &percent) == RO_OK && percent == 100, "closed: Index");
	r.Info(info);
	check(info.source == RS_INDEX, "closed: from INDEX");
	check(strcmp(info.first_level, "l01_escape") == 0, std::string("closed: first level ") + info.first_level);
	check(info.run_state == TFS_RUNNING, "closed: run state");

	const std::string segs = seg_text(r);
	check(segs == "1/0:0-1000[] 2/0:1000-5000[l01_escape] 0/1:5000-6000[] 1/2:6000-7000[] 2/2:7000-9995[l02_garbage] ",
		"closed: segments " + segs);
	const std::string marks = mark_text(r);
	check(marks == "1@2500[] 2@3500[first split] 5@7000[l02_garbage] ", "closed: marks " + marks);

	uint32_t kind = 9;
	const char* s = r.DictString(rec.dict["7/l02_garbage"], &kind);
	check(s && strcmp(s, "l02_garbage") == 0 && kind == DK_LEVEL, "closed: dictionary");
	kind = 9;
	check(!r.DictString(rec.dict["7/bad:name"], &kind) && kind == DK_LEVEL, "closed: refused name has its kind");
	kind = 9;
	check(!r.DictString(0, &kind) && kind == 0 && !r.DictString(100000, &kind) && kind == 0, "closed: unknown id");
	check(r.DictString(1, nullptr) != nullptr, "closed: kind may be NULL");
	s = r.DictString(1, &kind);
	check(s && strcmp(s, "ui_font_letter_18") == 0 && kind == DK_FONT, "closed: an id that does not rise is ignored");

	test_queries(r, 9990, 9995, "closed", rng);

	percent = 0;
	check(r.Check(nullptr, &percent) == ST_CLOSED && percent == 100, "closed: Check");
	r.Info(info);
	check(info.checked == 1 && info.state == ST_CLOSED && info.head_signature == 0 && info.source == RS_INDEX,
		"closed: after Check");
	test_queries(r, 9990, 9995, "closed after Check", rng);
	r.Close();
	check(r.SegmentCount() == 0 && r.MarkCount() == 0 && !r.DictString(1, nullptr), "closed: Close forgets");
}

// CAM TURN (E.6a): every sample is turned about the world's up axis by what the chosen view asks for, then interpolated, and
// the first person model is moved by the shift of a view that is drawn. A TURN that follows no C of its time is ignored.
// The recorded rotation is a turn by Angle about y, whose camera yaw is -Angle: a turn of the yaw by d is Angle - d.
static void test_turn()
{
	SRecorder rec;
	rec.turns = true;
	rec.begin();
	rec.run(10, true);
	SMemSource src(rec.file);
	CReaderCore r;
	check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "turn: Open and Index");
	static const uint32_t shown[3] = { CTS_DRAWN, CTS_NONE, CTS_VIEW };
	static const char* const names[3] = { "drawn", "none", "view" };
	int bad = 0;
	for (int m = 0; m < 3; ++m)
		for (uint64_t t = 1000 * kMs; t < 2900 * kMs; t += 3 * kMs + 7) {
			SReaderCam c = {};
			if (!r.Camera(t, c, shown[m])) {
				check(false, std::string("turn: no camera at ") + num(t));
				continue;
			}
			const uint64_t m0 = (t / (10 * kMs)) * 10, m1 = m0 + 10;
			const float f = float(int64_t(t - m0 * kMs)) / float(10 * kMs);
			float angle[2], hud[2][3];
			for (int k = 0; k < 2; ++k) {
				const uint64_t ms = k ? m1 : m0;
				SCamTurn turn;
				const bool has = SRecorder::Turn(ms, turn);
				const float d = !has ? 0.f : shown[m] == CTS_NONE ? -turn.drawn : shown[m] == CTS_VIEW ? turn.view - turn.drawn : 0.f;
				const bool moved = has && (shown[m] == CTS_VIEW ? turn.view != 0.f : shown[m] == CTS_DRAWN && turn.drawn != 0.f);
				angle[k] = SRecorder::Angle(ms) - d;
				for (int i = 0; i < 3; ++i)
					hud[k][i] = moved ? float(turn.hud[i]) * 0.0001f : 0.f;
			}
			const float a = angle[0] + (angle[1] - angle[0]) * f;
			bool ok = near_f(c.rot[0], 0, 2e-5f) && near_f(c.rot[2], 0, 2e-5f) &&
				near_f(fabsf(c.rot[1]), fabsf(sinf(a / 2)), 4e-5f) && near_f(fabsf(c.rot[3]), fabsf(cosf(a / 2)), 4e-5f) &&
				near_f(c.pos[0], SRecorder::CamX(m0) + (SRecorder::CamX(m1) - SRecorder::CamX(m0)) * f, 2e-4f);
			for (int i = 0; i < 3; ++i)
				ok = ok && near_f(c.hud[i], hud[0][i] + (hud[1][i] - hud[0][i]) * f, 1e-6f);
			if (!ok && ++bad < 6)
				check(false, std::string("turn ") + names[m] + ": camera at " + num(t) + " rot " + std::to_string(c.rot[1]) + "," +
					std::to_string(c.rot[3]) + " want angle " + std::to_string(a) + ", hud " + std::to_string(c.hud[0]));
		}
	check(bad == 0, "turn: every view at every time");

	// The take without TURN records is the same in every view.
	SRecorder plain;
	plain.begin();
	plain.run(4, true);
	SMemSource plain_src(plain.file);
	CReaderCore p;
	check(p.Open(plain_src) == RO_OK && p.Index(nullptr, nullptr) == RO_OK, "turn: plain take");
	struct SSame
	{
		static bool Cams(const SReaderCam& a, const SReaderCam& b)
		{
			return a.t_us == b.t_us && !memcmp(a.pos, b.pos, sizeof(a.pos)) && !memcmp(a.rot, b.rot, sizeof(a.rot)) && a.fov == b.fov &&
				a.flags == b.flags && !memcmp(a.hud, b.hud, sizeof(a.hud));
		}
	};
	bool same = true;
	for (uint64_t t = 1000 * kMs; t < 3900 * kMs; t += 11 * kMs + 3) {
		SReaderCam a = {}, b = {}, c = {};
		same = same && p.Camera(t, a, CTS_DRAWN) && p.Camera(t, b, CTS_NONE) && p.Camera(t, c, CTS_VIEW) &&
			SSame::Cams(a, b) && SSame::Cams(a, c) && !a.hud[0] && !a.hud[1] && !a.hud[2];
	}
	check(same, "turn: a take without turns is shown alike in every view");
}

// FirstList: the first picture of some groups that the recorded game presented in a span; List2D goes on where it was.
static void test_first_list()
{
	const uint32_t any = 0xFFFFFFFFu, screen = ~(1u << 11);
	SRecorder rec;
	rec.begin();
	rec.run(10, true);
	SMemSource src(rec.file);
	CReaderCore r;
	check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "first list: Open and Index");
	S2DList l = {};
	check(r.List2D(5030 * kMs, l) && list_is(l, 100), "first list: List2D before");
	check(r.FirstList(5000 * kMs, 6000 * kMs, any) == 5000 * kMs, "first list: the menu begins with one");
	check(r.FirstList(5001 * kMs, 5049 * kMs, any) == UINT64_MAX, "first list: none between two");
	check(r.FirstList(5001 * kMs, 5051 * kMs, any) == 5050 * kMs, "first list: the next one");
	check(r.FirstList(6990 * kMs, 7020 * kMs, any) == 7000 * kMs, "first list: over a group's border");
	check(r.FirstList(6000 * kMs, 6000 * kMs, any) == UINT64_MAX && r.FirstList(9999 * kMs, 20000 * kMs, any) == UINT64_MAX,
		"first list: an empty span, a span behind the last one");
	check(r.FirstList(0, 30 * kMs, any) == 0, "first list: at the start");
	check(r.FirstList(5000 * kMs, 6000 * kMs, screen) == 5000 * kMs, "first list: every list has more than the timer");
	check(r.FirstList(5000 * kMs, 6000 * kMs, 1u << 20) == UINT64_MAX, "first list: no list has group 20");
	check(r.List2D(5080 * kMs, l) && list_is(l, 101), "first list: List2D goes on");

	// Lists of the timer alone are no picture of the game: the search follows the run table from the key group, also over
	// the lists that leave it out because it stayed the same.
	SRecorder lone;
	lone.timer_only = true;
	lone.begin();
	lone.run(10, true);
	SMemSource lone_src(lone.file);
	CReaderCore q;
	check(q.Open(lone_src) == RO_OK && q.Index(nullptr, nullptr) == RO_OK, "first list: timer alone: Open and Index");
	check(q.List2D(5100 * kMs, l) && l.count == 1 && l.cmd[0].group == 11, "first list: timer alone: the list of 5.1 s");
	check(q.FirstList(5000 * kMs, 6000 * kMs, any) == 5000 * kMs, "first list: the timer alone is a list");
	check(q.FirstList(5000 * kMs, 6000 * kMs, screen) == 5200 * kMs, "first list: the first one beside the timer");
	check(q.FirstList(5100 * kMs, 5300 * kMs, screen) == 5200 * kMs, "first list: from within the key group's span");
	check(q.FirstList(5000 * kMs, 5200 * kMs, screen) == UINT64_MAX, "first list: none before it");
	check(q.FirstList(5201 * kMs, 6000 * kMs, screen) == 5250 * kMs, "first list: a list without its run table keeps the runs");
	check(q.FirstList(6000 * kMs, 7000 * kMs, screen) == 6100 * kMs, "first list: the loading segment, after its own key");
	check(q.FirstList(7020 * kMs, 7100 * kMs, screen) == 7050 * kMs, "first list: a group without a key takes the runs from the one before");
	check(q.FirstList(5000 * kMs, 6000 * kMs, 1u << 11) == 5000 * kMs, "first list: the timer alone, asked for");
	check(q.List2D(5230 * kMs, l) && list_is(l, 104), "first list: timer alone: List2D goes on");
}

// The same take without INDEX, END and trailer: the scan must give what the INDEX gave.
static void test_scan_equals_index()
{
	std::mt19937 rng(11);
	SRecorder rec;
	rec.begin();
	rec.run(10, true);
	const uint64_t index_at = rec.offsets[rec.offsets.size() - 2];
	Bytes cut(rec.file.begin(), rec.file.begin() + size_t(index_at));
	SMemSource a(rec.file), b(cut);
	CReaderCore ra, rb;
	check(ra.Open(a) == RO_OK && rb.Open(b) == RO_OK, "scan: Open");
	SReaderInfo ib = {};
	rb.Info(ib);
	check(ib.state == ST_NOT_CLOSED && ib.end_reason == 0, "scan: no END, not closed");
	check(ra.Index(nullptr, nullptr) == RO_OK && rb.Index(nullptr, nullptr) == RO_OK, "scan: Index");
	SReaderInfo ia = {};
	ra.Info(ia);
	rb.Info(ib);
	check(ib.source == RS_SCAN && ib.tail_blocks == 0 && ib.last_seal_us == 9995 * kMs, "scan: scanned, no tail");
	check(ia.length_us == ib.length_us && ia.run_rta_us == ib.run_rta_us && ia.features == ib.features &&
		strcmp(ia.first_level, ib.first_level) == 0, "scan: summary equal");
	check(seg_text(ra) == seg_text(rb), "scan: segments equal: " + seg_text(rb));
	check(mark_text(ra) == mark_text(rb), "scan: marks equal: " + mark_text(rb));
	test_queries(rb, 9990, 9995, "scan", rng);
	check(rb.Check(nullptr, nullptr) == ST_NOT_CLOSED, "scan: Check says not closed");
	test_queries(rb, 9990, 9995, "scan after Check", rng);
}

// An open take with an unsealed tail of two seconds: records later than the last seal + 1.5 s are not used.
static void test_tail()
{
	std::mt19937 rng(13);
	SRecorder rec;
	rec.begin();
	rec.run(8, false);
	rec.tail(8, 10000);
	SMemSource src(rec.file);
	CReaderCore r;
	check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "tail: Open, Index");
	SReaderInfo info = {};
	r.Info(info);
	const uint64_t seal = 7995 * kMs, cut = seal + 1500 * kMs;
	check(info.source == RS_SCAN && info.last_seal_us == seal && info.tail_blocks == 4, "tail: tail blocks " +
		num(info.tail_blocks));
	check(info.tail_dropped > 0, "tail: late records counted " + num(info.tail_dropped));
	check(info.length_us <= cut, "tail: length " + num(info.length_us));
	const std::string marks = mark_text(r);
	check(marks == "1@2500[] 2@3500[first split] 5@7000[l02_garbage] 2@8100u[] ", "tail: marks " + marks);

	// Every query holds what it had at the cut.
	const uint64_t last_ms = 9490;
	test_queries(r, last_ms, last_ms, "tail", rng);
	check(r.GlobalUs(9900 * kMs) == int64_t(SRecorder::TimeGlobal(9490) * 1000), "tail: g after the cut");

	check(r.Check(nullptr, nullptr) == ST_NOT_CLOSED, "tail: Check");
	r.Info(info);
	check(info.checked == 1 && info.last_seal_us == seal && info.tail_blocks == 4, "tail: after Check");
	test_queries(r, last_ms, last_ms, "tail after Check", rng);
}

// A tail whose blocks claim times inside the sealed part (forged behind a cut): the reader uses none of their records,
// and Check calls the file altered (review F1).
static void test_tail_before_seal()
{
	SRecorder rec;
	rec.begin();
	rec.run(8, false);
	rec.tail(7, 9000);		// starts at 7000 ms, the last seal is at 7995 ms
	SMemSource src(rec.file);
	CReaderCore r;
	check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "early tail: Open, Index");
	SReaderInfo info = {};
	r.Info(info);
	check(info.source == RS_SCAN && info.last_seal_us == 7995 * kMs && info.tail_dropped > 0, "early tail: dropped " +
		num(info.tail_dropped));
	const std::string marks = mark_text(r);
	check(marks == "1@2500[] 2@3500[first split] 5@7000[l02_garbage] ", "early tail: no mark of it: " + marks);
	check(info.length_us <= 7995 * kMs, "early tail: length " + num(info.length_us));
	check(r.Check(nullptr, nullptr) == ST_ALTERED, "early tail: Check says altered");
}

// A changed block with a fitting CRC: Check finds it, and the reader drops the INDEX it had used and scans.
static void test_altered()
{
	std::mt19937 rng(17);
	SRecorder rec;
	rec.begin();
	rec.run(10, true);
	Bytes f = rec.file;
	// The time in the header of the third camera block, with its CRC fixed.
	size_t at = 0;
	int cams = 0;
	for (size_t i = 0; i < rec.offsets.size(); ++i)
		if (f[size_t(rec.offsets[i]) + 4] == BT_CAM && ++cams == 3) { at = size_t(rec.offsets[i]); break; }
	check(at != 0, "altered: a CAM block");
	f[at + 16] ^= 1;
	{
		SBlockHeader h = {};
		DecodeBlockHeader(&f[at], h);
		set32(&f[at + 36], BlockCrc(&f[at], &f[at + 40], h.stored));
	}
	SMemSource src(f);
	CReaderCore r;
	check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "altered: Open, Index");
	SReaderInfo info = {};
	r.Info(info);
	check(info.source == RS_INDEX, "altered: INDEX first");
	check(r.Check(nullptr, nullptr) == ST_ALTERED, "altered: Check");
	r.Info(info);
	check(info.checked == 1 && info.state == ST_ALTERED && info.source == RS_SCAN, "altered: scanned after Check");
	check(seg_text(r).find("l02_garbage") != std::string::npos, "altered: still plays: " + seg_text(r));
	S2DList l = {};
	check(r.List2D(8000 * kMs, l) && list_is(l, 160), "altered: 2D list");
}

// A sequence over a level ("game over", a tutorial) shows the level on: it has the camera, without a hole at its ends. One
// over the menu has none.
static void test_sequence()
{
	SRecorder rec;
	rec.sequence = true;
	rec.begin();
	rec.run(10, true);
	SMemSource src(rec.file);
	CReaderCore r;
	check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "sequence: Open, Index");
	check(r.SegmentCount() == 8, "sequence: " + seg_text(r));
	SReaderSegment s = {};
	check(r.Segment(2, s) && s.kind == SEG_SEQUENCE && !strcmp(s.level, "l01_escape"), "sequence: it names the level");
	SReaderCam c = {};
	check(r.Camera(2500 * kMs, c) && near_f(c.pos[0], 2.5f, 1e-4f), "sequence: camera");
	check(r.Camera(2000 * kMs + 1, c) && near_f(c.pos[0], 2.f, 1e-4f), "sequence: camera at its start");
	check(r.Camera(3500 * kMs + 1, c) && near_f(c.pos[0], 103.5f, 1e-4f), "sequence: camera behind its end");
	check(!r.Camera(5300 * kMs, c) && !r.Camera(5100 * kMs, c), "sequence: none over the menu");
	// The span goes over the borders between the level and the sequence to both sides, and not into the menu.
	const uint64_t at[] = { 1900 * kMs, 2000 * kMs - 1, 2000 * kMs, 2100 * kMs, 3400 * kMs, 3500 * kMs - 1, 3500 * kMs, 3600 * kMs };
	for (uint64_t t : at) {
		uint64_t t0 = 0, t1 = 0;
		const bool got = r.CameraSpan(t, 150 * kMs, t0, t1);
		check(got && t0 == t - 150 * kMs && t1 == t + 150 * kMs, "sequence: span at " + num(t) + " is " + num(t0) + " to " + num(t1));
	}
	uint64_t t0 = 0, t1 = 0;
	const bool got = r.CameraSpan(4900 * kMs, 150 * kMs, t0, t1);
	check(got && t1 == 5000 * kMs - 1, "sequence: the span ends at the menu, " + num(t1));
}

struct SPresentationCapture : IPresentationSink
{
	std::vector<SPresentationCue> cues;
	bool keep_going = true;
	volatile long* cancel = nullptr;

	bool Cue(const SPresentationCue& cue) override
	{
		cues.push_back(cue);
		if (cancel && cue.kind == PC_SEQUENCE_START)
			*cancel = 1;
		return keep_going;
	}
};

static void test_presentation()
{
	SRecorder rec;
	rec.begin();
	rec.events(0);
	for (uint64_t ms = 0; ms < 1000; ms += 10)
		rec.frame(ms, FRF_PRECACHE);	// Loading frames are not level-ready and must not emit cues.
	rec.seal(995 * kMs);
	const auto pause = [&](uint64_t ms, const char* reason, bool on, bool timer, bool sound) {
		const uint64_t t = ms * kMs;
		const SEvtPause p = { on, timer, sound, rec.name(DK_TEXT, reason, t) };
		rec.evt(t, EVT_PAUSE, p);
	};
	rec.event_at(1000);
	pause(1100, "CChangeLevelWnd_show", true, true, true);
	pause(1200, "CChangeLevelWnd_hide", false, true, true);
	pause(1300, "li_pause_key", true, true, true);
	pause(1400, "li_pause_key", false, true, true);
	pause(1500, "videoitem_start", true, true, false);
	pause(1600, "videoitem_stop", false, true, false);
	pause(1700, "videoitem_start", true, false, true);
	pause(1800, "videoitem_stop", false, false, true);
	// A video temporarily unpausing a paused game must not leave the movie gate on at its end.
	pause(1900, "videoitem_start", false, true, true);
	pause(2000, "videoitem_stop", true, true, true);
	const uint32_t sequence = rec.name(DK_NAME, "game_over", 2100 * kMs);
	rec.evt(2100 * kMs, EVT_SEQUENCE, SEvtSequence{ true, sequence });
	rec.evt(2200 * kMs, EVT_SEQUENCE, SEvtSequence{ false, sequence });
	for (uint64_t ms = 1000; ms < 4000; ms += 10) {
		const bool precache = ms < 1030 || (ms >= 3000 && ms < 3030);
		rec.frame(ms, precache ? FRF_PRECACHE : 0);
	}
	rec.seal(3995 * kMs);

	// One unsealed EVT block straddles the last seal + 1.5 s cutoff.
	const uint64_t cutoff_ms = 5495;
	pause(cutoff_ms, "CChangeLevelWnd_show", true, true, true);
	const uint64_t late_t = cutoff_ms * kMs + 1;
	const SEvtPause late = { false, true, true, rec.name(DK_TEXT, "CChangeLevelWnd_hide", late_t) };
	rec.evt(late_t, EVT_PAUSE, late);
	rec.flush(rec.s_evt, BT_EVT, 0);

	SMemSource src(rec.file);
	CReaderCore r;
	if (!check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "presentation: Open and Index"))
		return;

	const SPresentationCue expected[] = {
		{ 1100 * kMs, PC_CHANGE_SHOW, 0 }, { 1200 * kMs, PC_CHANGE_HIDE, 0 },
		{ 1700 * kMs, PC_MOVIE_PAUSE, 0 }, { 1800 * kMs, PC_MOVIE_RESUME, 0 },
		{ 2100 * kMs, PC_SEQUENCE_START, sequence }, { 2200 * kMs, PC_SEQUENCE_STOP, sequence },
		{ 1000 * kMs, PC_LEVEL_PRECACHE, 0 }, { 1030 * kMs, PC_LEVEL_READY, 0 },
		{ 3000 * kMs, PC_LEVEL_PRECACHE, 0 }, { 3030 * kMs, PC_LEVEL_READY, 0 },
		{ 3000 * kMs, PC_CAMERA_CUT, 0 },
		{ cutoff_ms * kMs, PC_CHANGE_SHOW, 0 }
	};

	SPresentationCapture all;
	r.Presentation(all, nullptr);
	check(all.cues.size() == sizeof(expected) / sizeof(expected[0]), "presentation: exact cue count");
	for (size_t i = 0; i < all.cues.size() && i < sizeof(expected) / sizeof(expected[0]); ++i) {
		const SPresentationCue& cue = all.cues[i];
		check(cue.t_us == expected[i].t_us && cue.kind == expected[i].kind && cue.id == expected[i].id,
			"presentation: cue " + num(i) + " is kind " + num(cue.kind) + " at " + num(cue.t_us));
	}

	SPresentationCapture stopped;
	stopped.keep_going = false;
	r.Presentation(stopped, nullptr);
	check(stopped.cues.size() == 1, "presentation: sink can stop after its first cue");

	volatile long cancel = 1;
	SPresentationCapture cancelled;
	r.Presentation(cancelled, &cancel);
	check(cancelled.cues.empty(), "presentation: already cancelled");
	cancel = 0;
	cancelled.cancel = &cancel;
	r.Presentation(cancelled, &cancel);
	check(cancel && !cancelled.cues.empty() && cancelled.cues.back().kind == PC_SEQUENCE_START,
		"presentation: cancellation inside the EVT block suppresses the next cue");
}

static void test_damage_presentation()
{
	SRecorder rec;
	rec.begin();
	rec.events(0);
	rec.evt(100 * kMs, EVT_HIT, SEvtHit{ 0.25f, 0, 0 });
	rec.evt(110 * kMs, EVT_HIT, SEvtHit{ 0.f, 7, 0 }); // Invulnerable actor.
	rec.evt(120 * kMs, EVT_HIT, SEvtHit{ -1.f, 0, 0 });
	uint8_t bytes[128];
	const size_t hit_size = Encode(SEvtHit{ 0.f, 0, 0 }, bytes, sizeof(bytes));
	bytes[2] = 0xc0;
	bytes[3] = 0x7f; // Quiet NaN in the wire power field.
	rec.s_evt.put(130 * kMs, EVT_HIT, bytes, hit_size);
	rec.evt(140 * kMs, EVT_HIT, SEvtHit{ 0.5f, 8, 0 }); // Typed fire wound.
	rec.evt(330 * kMs, EVT_DEATH, SEvtDeath());

	SStream snd;
	const SSndGlobals globals = { 1, 1, 1, 1, false };
	snd.put(0, SND_GLOBALS, bytes, Encode(globals, bytes, sizeof(bytes)));
	const char* tinnitus = "affects\\tinnitus3a";
	const auto start = [&](uint64_t ms, uint8_t flags, uint8_t kind, const char* name) {
		SSndStart sound = {};
		sound.voice = uint32_t(ms);
		sound.sound = rec.name(kind, name, ms * kMs);
		sound.flags = flags;
		sound.volume = sound.frequency = sound.min_distance = sound.max_distance = 1.f;
		snd.put(ms * kMs, SND_START, bytes, Encode(sound, bytes, sizeof(bytes)));
	};
	start(200, VOF_CARRIED | VOF_ACTOR, DK_SOUND, tinnitus);
	start(210, VOF_LOOP | VOF_ACTOR, DK_SOUND, tinnitus);
	start(220, VOF_MUSIC | VOF_ACTOR, DK_SOUND, tinnitus);
	start(230, VOF_2D | VOF_ACTOR, DK_SOUND, tinnitus);
	start(240, VOF_ACTOR, DK_TEXT, tinnitus);
	start(250, VOF_ACTOR, DK_SOUND, "affects\\tinnitus3ab");
	start(260, VOF_ACTOR, DK_SOUND, "affects\\tinnitus3b");
	start(270, VOF_ACTOR, DK_SOUND, tinnitus);
	start(280, 0, DK_SOUND, tinnitus);
	start(290, VOF_2D, DK_SOUND, tinnitus); // Scripted playback.
	rec.flush(snd, BT_SND, 0);

	const auto pp = [&](uint64_t ms, float horizontal, float vertical, float noise = 0.f) {
		SCamPp sample = {};
		sample.value[1] = 1.f; // Other postprocess values are not duality.
		sample.value[2] = horizontal;
		sample.value[3] = vertical;
		sample.value[4] = noise;
		rec.s_cam.put(ms * kMs, CAM_PP, bytes, Encode(sample, bytes, sizeof(bytes)));
	};
	for (uint64_t second = 0; second < 3; ++second) {
		if (second == 2) {
			++rec.epoch;
			rec.ui_key();
			SEvtKernel event = {};
			event.kind = KERNEL_DISCONNECT;
			rec.evt(2000 * kMs, EVT_KERNEL, event);
		}
		for (uint64_t ms = second * 1000; ms < (second + 1) * 1000; ms += 10) {
			rec.frame(ms);
			if (ms == 0) pp(ms, 0.f, 0.f);
			if (ms == 290) pp(ms, 0.f, 0.f, 0.5f);
			if (ms == 300 || ms == 1000) pp(ms, 0.125f, 0.f, 0.5f);
			if (ms == 310) pp(ms, -0.125f, 0.0625f, 0.5f);
			if (ms == 320) pp(ms, 0.f, 0.f);
			if (ms == 2000) pp(ms, 0.f, -0.125f);
		}
		rec.seal((second * 1000 + 995) * kMs);
	}
	rec.evt(4495 * kMs + 1, EVT_HIT, SEvtHit{ 1.f, 0, 0 });
	rec.flush(rec.s_evt, BT_EVT, 0);

	SMemSource src(rec.file);
	CReaderCore r;
	if (!check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "damage: Open and Index"))
		return;
	float frame_dt = 0.f;
	r.GlobalUs(305 * kMs, &frame_dt);
	check(frame_dt == 0.01f, "damage: use recorded frame delta between frames");
	SPresentationCapture capture;
	r.Presentation(capture, nullptr);
	std::vector<SPresentationCue> hits;
	std::vector<uint64_t> tinnitus_times, actor_pp_times, deaths;
	for (const SPresentationCue& cue : capture.cues) {
		if (cue.kind == PC_ACTOR_HIT)
			hits.push_back(cue);
		else if (cue.kind == PC_TINNITUS)
			tinnitus_times.push_back(cue.t_us);
		else if (cue.kind == PC_ACTOR_PP)
			actor_pp_times.push_back(cue.t_us);
		else if (cue.kind == PC_ACTOR_DEATH)
			deaths.push_back(cue.t_us);
	}
	if (check(hits.size() == 2, "damage: reject invalid, out-of-cut and typed non-explosion hits")) {
		check(hits[0].t_us == 100 * kMs && hits[0].id == 0 && hits[0].power == 0.25f, "damage: legacy hit cue");
		check(hits[1].t_us == 110 * kMs && hits[1].id == 7 && hits[1].power == 0.f, "damage: zero-power explosion hit cue");
	}
	check(tinnitus_times == std::vector<uint64_t>{270 * kMs}, "damage: exact fresh positional actor tinnitus sound");
	check(actor_pp_times == std::vector<uint64_t>{290 * kMs, 2000 * kMs}, "damage: first grain or duality per epoch");
	check(deaths == std::vector<uint64_t>{330 * kMs}, "damage: actor death ends shock");

	CIntervalCache cache;
	const SSrmInterval* iv = nullptr;
	if (check(cache.At(r, 300 * kMs, &iv) == IV_OK && iv, "damage: decoded camera interval")) {
		float v[16];
		check(!ActorPpAt(*iv, 290 * kMs - 1, v), "damage: no grain before the hit");
		check(ActorPpAt(*iv, 290 * kMs, v) && v[4] == 0.5f, "damage: grain at onset before the images separate");
		check(ActorPpAt(*iv, 305 * kMs, v) && v[2] == 0.f && v[3] == 0.03125f, "damage: interpolate signed duality");
		check(ActorPpAt(*iv, 320 * kMs - 1, v) && v[2] == -0.125f, "damage: hold to removal");
		check(!ActorPpAt(*iv, 320 * kMs, v), "damage: recorded neutral ends the effect");
	}
}

static void test_springboard_pp()
{
	// Clean Cordon recording. Grain is at full strength on entry even though
	// the colour and blur are still ramping up. Duality stays zero throughout.
	const SSrmPpSample pp[] = {
		{0, {0, 0, 0, 0, 0, 1, 30, .5f, .5f, .5f, .333f, .333f, .333f}},
		{100000, {.01557f, .09343f, 0, 0, 1, 1, 1500, .718f, .749f, .718f, .43577f, .43577f, .43577f}},
		{120000, {.05f, .3f, 0, 0, 1, 1, 1500, 1.2f, 1.3f, 1.2f, .663f, .663f, .663f}},
		{140000, {0, 0, 0, 0, 0, 1, 30, .5f, .5f, .5f, .333f, .333f, .333f}}
	};
	SSrmInterval iv = {};
	iv.pps = 4;
	iv.pp = pp;
	float v[16];
	check(!ActorPpAt(iv, 99999, v), "springboard: no early grain");
	check(ActorPpAt(iv, 100000, v) && v[4] == 1 && v[7] == .718f, "springboard: approach without a hit");
	check(ActorPpAt(iv, 110000, v) && near_f(v[7], .959f, 1e-5f) && v[4] == 1, "springboard: interpolate colour");
	check(ActorPpAt(iv, 139999, v) && v[8] == 1.3f && v[1] == .3f, "springboard: hold until removal");
	check(!ActorPpAt(iv, 140000, v) && ActorPpAt(iv, 120000, v) && v[0] == .05f, "springboard: exit and reverse seek");
}

static void test_menu_sound_presentation()
{
	SRecorder rec;
	rec.begin();
	SEvtState st = {};
	st.tf = rec.tf();
	st.time_factor = 1;
	st.flags = STF_ACTIVE | STF_MENU;
	rec.evt(0, EVT_STATE, st);
	rec.evt(25 * kMs, EVT_MENU, SEvtMenu{ true });
	rec.evt(250 * kMs, EVT_MENU, SEvtMenu{ false });
	const auto kernel = [&](uint64_t ms, uint8_t kind) {
		SEvtKernel event = {};
		event.kind = kind;
		rec.evt(ms * kMs, EVT_KERNEL, event);
	};
	kernel(300, KERNEL_START);
	kernel(400, KERNEL_DISCONNECT);
	kernel(600, KERNEL_START);
	kernel(700, KERNEL_DISCONNECT);
	SStream snd;
	const auto start = [&](uint64_t ms, uint8_t flags, uint8_t dict_kind) {
		const uint64_t t = ms * kMs;
		SSndStart v = {};
		v.voice = uint32_t(ms);
		v.sound = rec.name(dict_kind, "music", t);
		v.flags = flags;
		v.volume = v.frequency = v.min_distance = v.max_distance = 1.f;
		uint8_t bytes[128];
		const size_t n = Encode(v, bytes, sizeof(bytes));
		check(n > 0, "menu sound: encode voice");
		snd.put(t, SND_START, bytes, n);
	};
	const auto globals = [&](uint64_t ms, bool paused) {
		const SSndGlobals sound = { 1, 1, 1, 1, paused };
		uint8_t bytes[128];
		const size_t n = Encode(sound, bytes, sizeof(bytes));
		snd.put(ms * kMs, SND_GLOBALS, bytes, n);
	};
	globals(0, true); // The core's initial pause count is not a transition.
	start(50, VOF_CARRIED, DK_SOUND);
	globals(90, true);
	start(100, 0, DK_TEXT);
	start(150, 0, DK_SOUND);
	start(200, 0, DK_SOUND);
	start(350, 0, DK_SOUND); // Loading
	start(450, VOF_CARRIED, DK_SOUND); // Menu with only carried audio
	globals(550, false);
	globals(560, true);
	globals(580, false);
	start(750, 0, DK_SOUND); // A later menu epoch can emit again
	rec.flush(snd, BT_SND, 0);
	for (uint64_t ms = 0; ms < 1000; ms += 10)
		rec.frame(ms);
	rec.seal(995 * kMs);
	SMemSource src(rec.file);
	CReaderCore r;
	if (!check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "menu sound: Open and Index"))
		return;
	SPresentationCapture capture;
	r.Presentation(capture, nullptr);
	std::vector<uint64_t> times, running;
	std::vector<uint32_t> menu;
	for (const SPresentationCue& cue : capture.cues) {
		if (cue.kind == PC_MENU_SOUND) {
			times.push_back(cue.t_us);
			check(cue.id == cue.t_us / kMs, "menu sound: cue identifies the voice");
		}
		else if (cue.kind == PC_SOUND_RUNNING)
			running.push_back(cue.t_us);
		else if (cue.kind == PC_MENU_ON || cue.kind == PC_MENU_OFF) {
			menu.push_back(cue.kind);
			check(cue.t_us == (cue.kind == PC_MENU_ON ? 25 : 250) * kMs && !cue.id, "menu: activation cue time");
		}
	}
	check(menu == std::vector<uint32_t>{PC_MENU_ON, PC_MENU_OFF}, "menu: activation cues");
	check(times == std::vector<uint64_t>{150 * kMs, 750 * kMs}, "menu sound: first valid new start per menu epoch");
	check(running == std::vector<uint64_t>{550 * kMs}, "sound: first running snapshot ends the initial pause baseline");
}

static void test_initial_sequence_presentation()
{
	struct SCase {
		const char* name;
		bool initial, explicit_start, disconnect, expect_start, expect_movie, omit_stop;
	};
	const SCase cases[] = {
		{ "mov_end", true, false, false, true, false, false },
		{ "credits_seq", true, true, false, true, false, false },
		{ "tutorial_example", true, false, false, true, false, false },
		{ "tutorial_example", true, true, false, true, false, true },
		{ "mov_end", false, false, false, false, false, false },
		{ "mov_end", true, false, true, false, false, false },
		{ nullptr, true, false, false, false, true, true },
		{ nullptr, true, false, true, false, false, true }
	};
	for (const SCase& c : cases) {
		SRecorder rec;
		rec.begin();
		SEvtState st = {};
		st.tf = rec.tf();
		st.time_factor = 1;
		st.flags = STF_ACTIVE | STF_LEVEL_READY | (c.initial ? STF_SEQUENCE : 0);
		st.level = rec.name(DK_LEVEL, "l01_escape", 0);
		rec.evt(0, EVT_STATE, st);
		const uint64_t stop = 500 * kMs;
		const uint32_t name = c.name ? rec.name(DK_NAME, c.name, c.explicit_start ? 0 : stop) : 0;
		if (c.explicit_start)
			rec.evt(0, EVT_SEQUENCE, SEvtSequence{ true, name });
		if (c.initial && !c.disconnect && !c.explicit_start)
			rec.evt(75 * kMs, EVT_SLEEPGAP, SEvtSleepGap{ 25 * kMs });
		if (c.disconnect) {
			SEvtKernel kernel = {};
			kernel.kind = KERNEL_DISCONNECT;
			rec.evt(400 * kMs, EVT_KERNEL, kernel);
		}
		if (!c.omit_stop)
			rec.evt(stop, EVT_SEQUENCE, SEvtSequence{ false, name });
		SStream snd;
		const uint64_t film_time = (c.disconnect ? 450 : 100) * kMs;
		SSndStart sound = {};
		sound.sound = rec.name(DK_SOUND, "music\\credits", film_time);
		sound.flags = VOF_CARRIED | VOF_2D | VOF_MUSIC;
		sound.volume = sound.frequency = sound.min_distance = sound.max_distance = 1.f;
		for (uint32_t voice = 1; voice <= 2; ++voice) {
			sound.voice = voice;
			uint8_t bytes[128];
			const size_t n = Encode(sound, bytes, sizeof(bytes));
			check(n > 0, "initial sequence: encode soundtrack");
			snd.put(film_time, SND_START, bytes, n);
		}
		rec.flush(snd, BT_SND, 0); // Read soundtrack evidence before the named transitions.
		for (uint64_t ms = 0; ms < 1000; ms += 10)
			rec.frame(ms, FRF_LEVEL_READY);
		rec.seal(995 * kMs);
		SMemSource src(rec.file);
		CReaderCore r;
		if (!check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "initial sequence: Open and Index"))
			continue;
		SPresentationCapture capture;
		r.Presentation(capture, nullptr);
		unsigned starts = 0, stops = 0, movies = 0;
		for (const SPresentationCue& cue : capture.cues) {
			if (cue.kind == PC_SEQUENCE_START) {
				++starts;
				check(cue.t_us == 0 && cue.id == name, "initial sequence: name at take origin");
			}
			if (cue.kind == PC_SEQUENCE_STOP) {
				++stops;
				check(cue.t_us == stop && cue.id == name, "initial sequence: original stop");
			}
			if (cue.kind == PC_INITIAL_MOVIE) {
				++movies;
				check(cue.t_us == 0 && !cue.id, "initial sequence: unnamed film cue at take origin");
			}
			check(cue.kind != PC_MOVIE_PAUSE, "initial sequence: no generic movie pause");
		}
		check(starts == unsigned(c.expect_start) && stops == unsigned(!c.omit_stop) &&
			movies == unsigned(c.expect_movie), "initial sequence: exact transition count");
	}
}

// A damaged UI2D block: the lists after it are not shown until the next key group; the other streams lose nothing.
static void test_damage()
{
	SRecorder rec;
	rec.begin();
	rec.run(10, true);
	Bytes f = rec.file;
	int ui = 0;
	for (size_t i = 0; i < rec.offsets.size(); ++i)
		if (f[size_t(rec.offsets[i]) + 4] == BT_UI2D && ++ui == 3) {
			f[size_t(rec.offsets[i]) + 45] ^= 0x10;		// payload; the CRC no longer fits
			break;
		}
	check(ui == 3, "damage: a UI2D block");
	const uint64_t index_at = rec.offsets[rec.offsets.size() - 2];
	Bytes cut(f.begin(), f.begin() + size_t(index_at));
	for (int pass = 0; pass < 2; ++pass) {
		const std::string what = pass ? "damage, scan" : "damage, INDEX";
		SMemSource src(pass ? cut : f);
		CReaderCore r;
		check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, what + ": Open, Index");
		SReaderInfo info = {};
		r.Info(info);
		check(info.source == uint32_t(pass ? RS_SCAN : RS_INDEX), what + ": source");
		S2DList l = {};
		check(r.List2D(1900 * kMs, l) && list_is(l, 38), what + ": list before the damage");
		check(!r.List2D(2500 * kMs, l) && !r.List2D(3900 * kMs, l), what + ": no list until the key group");
		check(r.List2D(4100 * kMs, l) && list_is(l, 82), what + ": list from the key group on");
		check(!r.List2D(2600 * kMs, l), what + ": no list after a seek back");
		SReaderCam cam = {};
		check(r.Camera(2500 * kMs, cam) && near_f(cam.pos[0], 2.5f, 1e-4f), what + ": camera");
		check(r.GlobalUs(2500 * kMs) == int64_t(3500 * kMs), what + ": g(t)");
	}
}

static void test_not_demos()
{
	Bytes junk(300, 7);
	SMemSource a(junk);
	CReaderCore r;
	check(r.Open(a) == RO_NOT_SRDM, "junk: not a demo");
	Bytes tiny(10, 0);
	SMemSource b(tiny);
	check(r.Open(b) == RO_NOT_SRDM, "small: not a demo");

	SRecorder rec;
	rec.begin();
	rec.run(2, true);
	Bytes v2 = rec.file;
	v2[8] = 2;		// container version 2, CRC fixed
	set32(&v2[60], Crc32(0, v2.data(), 60));
	SMemSource c(v2);
	check(r.Open(c) == RO_VERSION, "container version 2");

	SRecorder newer;
	newer.begin(2);
	newer.run(2, true);
	SMemSource d(newer.file);
	check(r.Open(d) == RO_VERSION, "HEAD version 2");
	SReaderInfo info = {};
	r.Info(info);
	check(info.playable == 0 && info.ordinal == 2, "HEAD version 2: info, not playable");
	check(r.Index(nullptr, nullptr) == RO_OK && r.SegmentCount() > 0, "HEAD version 2: Index for the time line");
	S2DList l = {};
	SReaderCam cam = {};
	check(!r.List2D(500 * kMs, l) && !r.Camera(1500 * kMs, cam) && r.GlobalUs(500 * kMs) == 0, "HEAD version 2: no picture");
	check(r.Check(nullptr, nullptr) == ST_CLOSED, "HEAD version 2: Check works");

	// FRAME blocks of a newer version (E.11): the file opens and has its time line, and Info says that it cannot be played.
	// The session refuses it by that (play/SrmSession.cpp).
	SRecorder frames;
	frames.frame_version = 2;
	frames.begin();
	frames.run(2, true);
	SMemSource fs(frames.file);
	check(r.Open(fs) == RO_OK && r.Index(nullptr, nullptr) == RO_OK && r.SegmentCount() > 0, "FRAME version 2: Index for the time line");
	info = SReaderInfo();
	r.Info(info);
	check(info.playable == 0, "FRAME version 2: info, not playable");
	check(!r.List2D(500 * kMs, l) && !r.Camera(1500 * kMs, cam) && r.GlobalUs(500 * kMs) == 0, "FRAME version 2: no picture");
	check(r.Check(nullptr, nullptr) == ST_CLOSED, "FRAME version 2: Check works");
	info = SReaderInfo();
	r.Info(info);
	check(info.playable == 0, "FRAME version 2: not playable after Check");

	// A read error at every read of Open and Index.
	SMemSource e(rec.file);
	CReaderCore q;
	q.Open(e);
	q.Index(nullptr, nullptr);
	const uint32_t reads = e.reads;
	int io = 0;
	for (uint32_t k = 1; k <= reads; ++k) {
		SMemSource s(rec.file);
		s.fail_at = k;
		CReaderCore x;
		const uint32_t o = x.Open(s);
		const uint32_t i = o == RO_OK ? x.Index(nullptr, nullptr) : RO_IO;
		io += (o == RO_IO || i == RO_IO) ? 1 : 0;
		x.List2D(1200 * kMs, l);
		x.Camera(1500 * kMs, cam);
	}
	check(io > 0, "read errors: some give RO_IO (" + num(io) + " of " + num(reads) + ")");

	// Cancel.
	volatile long cancel = 1;
	Bytes cut(rec.file.begin(), rec.file.end() - 16);
	SMemSource g(cut);
	CReaderCore y;
	check(y.Open(g) == RO_OK && y.Index(&cancel, nullptr) == RO_IO, "cancelled Index");
	check(y.Check(&cancel, nullptr) == ST_CANCELLED, "cancelled Check");
	y.Info(info);
	check(info.checked == 0, "cancelled Check leaves it unchecked");
	cancel = 0;
	check(y.Index(&cancel, nullptr) == RO_OK && y.SegmentCount() > 0, "Index after a cancel");
}

// An INDEX that points outside the file, or at a block that is no group: the reader scans instead.
static void test_forged_index()
{
	SRecorder rec;
	rec.begin();
	rec.run(3, true);
	// Rebuild INDEX with a group offset behind the file and patch END and trailer: END's hash no longer fits, but the
	// reader does not check before Check.
	CIndexView v;
	const uint64_t at = rec.offsets[rec.offsets.size() - 2];
	SBlockHeader h = {};
	DecodeBlockHeader(&rec.file[size_t(at)], h);
	Bytes pay(h.raw);
	{
		CInflater z;
		if (h.codec == 1) z.Decompress(&rec.file[size_t(at) + 40], h.stored, pay.data(), h.raw);
		else memcpy(pay.data(), &rec.file[size_t(at) + 40], h.raw);
	}
	check(v.Open(pay.data(), pay.size()), "forged: INDEX opens");
	// Group section: id 2. Find it and set the offset of the last group far behind the file.
	size_t p = 0;
	bool done = false;
	while (p + 5 <= pay.size()) {
		const uint32_t len = pay[p + 1] | pay[p + 2] << 8 | pay[p + 3] << 16 | uint32_t(pay[p + 4]) << 24;
		if (pay[p] == 2 && len >= 32) {
			uint8_t* g = &pay[p + 5 + len - 32];
			const uint64_t behind = uint64_t(1) << 40;
			for (int i = 0; i < 8; ++i) g[8 + i] = uint8_t(behind >> (8 * i));
			done = true;
		}
		p += 5 + len;
	}
	check(done, "forged: group section found");
	Bytes f(rec.file.begin(), rec.file.begin() + size_t(at));
	const Bytes ib = make_block(BT_INDEX, 0, h.seq, h.epoch, h.t_us, 0, pay);
	append(f, ib);
	append(f, Bytes(rec.file.begin() + size_t(rec.offsets.back()), rec.file.end() - 16));
	uint8_t tr[16];
	EncodeTrailer(at, tr);
	f.insert(f.end(), tr, tr + 16);
	SMemSource src(f);
	CReaderCore r;
	check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "forged: Open, Index");
	SReaderInfo info = {};
	r.Info(info);
	check(info.source == RS_SCAN, "forged: scanned instead of the INDEX");
	S2DList l = {};
	check(r.List2D(2100 * kMs, l) && list_is(l, 42), "forged: plays");
	check(r.Check(nullptr, nullptr) == ST_ALTERED, "forged: altered");
}

// A mark of an unknown kind in the INDEX is left out.
static void test_unknown_mark()
{
	SRecorder rec;
	rec.begin();
	rec.run(4, true);
	const uint64_t at = rec.offsets[rec.offsets.size() - 2];
	SBlockHeader h = {};
	DecodeBlockHeader(&rec.file[size_t(at)], h);
	Bytes pay(h.raw);
	if (h.codec == 1) { CInflater z; z.Decompress(&rec.file[size_t(at) + 40], h.stored, pay.data(), h.raw); }
	else memcpy(pay.data(), &rec.file[size_t(at) + 40], h.raw);
	bool done = false;
	for (size_t p = 0; p + 5 <= pay.size();) {
		const uint32_t len = pay[p + 1] | pay[p + 2] << 8 | pay[p + 3] << 16 | uint32_t(pay[p + 4]) << 24;
		if (pay[p] == 5 && len >= 24) { pay[p + 5 + 8] = 200; done = true; }
		p += 5 + len;
	}
	check(done, "unknown mark: mark section found");
	Bytes f(rec.file.begin(), rec.file.begin() + size_t(at));
	append(f, make_block(BT_INDEX, 0, h.seq, h.epoch, h.t_us, 0, pay));
	append(f, Bytes(rec.file.begin() + size_t(rec.offsets.back()), rec.file.end() - 16));
	uint8_t tr[16];
	EncodeTrailer(at, tr);
	f.insert(f.end(), tr, tr + 16);
	SMemSource src(f);
	CReaderCore r;
	check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "unknown mark: Open, Index");
	SReaderInfo info = {};
	r.Info(info);
	check(info.source == RS_INDEX && mark_text(r) == "2@3500[first split] ", "unknown mark: left out: " + mark_text(r));
}

// Mutated files through Open, Index, the queries and sometimes Check: nothing crashes, nothing reads outside the file,
// values stay inside their limits.
static void test_hostile()
{
	std::mt19937 rng(23);
	SRecorder a;
	a.begin();
	a.run(4, true);
	SRecorder b;
	b.begin();
	b.run(3, false);
	b.tail(3, 4800);
	const Bytes* base[2] = { &a.file, &b.file };
	const std::vector<uint64_t>* offs[2] = { &a.offsets, &b.offsets };
	int runs = 0;
	for (int i = 0; i < 1500; ++i) {
		const int which = i & 1;
		Bytes f = *base[which];
		const int kind = rng() % 5;
		if (kind == 0) {
			const int flips = 1 + rng() % 8;
			for (int k = 0; k < flips; ++k) f[rng() % f.size()] ^= uint8_t(1 << (rng() % 8));
		}
		else if (kind == 1) f.resize(rng() % f.size());
		else if (kind == 2) {
			const size_t at = rng() % f.size(), n = std::min<size_t>(f.size() - at, 1 + rng() % 200);
			for (size_t k = 0; k < n; ++k) f[at + k] = uint8_t(rng());
		}
		else {
			// Change bytes inside one block and make its CRC fit, so the content reaches the decoders.
			const std::vector<uint64_t>& o = *offs[which];
			const size_t bi = 1 + rng() % (o.size() - 1);
			const size_t at = size_t(o[bi]);
			SBlockHeader h = {};
			if (!DecodeBlockHeader(&f[at], h) || at + 40 + h.stored > f.size()) continue;
			if (h.stored) {
				const int flips = 1 + rng() % 4;
				for (int k = 0; k < flips; ++k) f[at + 40 + rng() % h.stored] ^= uint8_t(1 << (rng() % 8));
			}
			if (kind == 4) {
				// A header field: time, records, epoch.
				const int field = rng() % 3;
				if (field == 0) f[at + 16 + rng() % 8] = uint8_t(rng());
				if (field == 1) f[at + 32 + rng() % 4] = uint8_t(rng());
				if (field == 2) f[at + 12] = uint8_t(rng());
			}
			set32(&f[at + 36], BlockCrc(&f[at], &f[at + 40], h.stored));
		}
		SMemSource src(f);
		CReaderCore r;
		if (r.Open(src) == RO_NOT_SRDM) continue;
		++runs;
		r.Index(nullptr, nullptr);
		if (i % 10 == 0) r.Check(nullptr, nullptr);
		for (int q = 0; q < 20; ++q) {
			const uint64_t t = rng() % (6 * kSecond);
			S2DList l = {};
			if (r.List2D(t, l)) {
				check(l.count <= kMax2DCommands && l.vertex_total <= kMax2DVertices, "hostile: list limits");
				for (uint32_t c = 0; c < l.count; ++c)
					if (l.cmd[c].first_vertex + l.cmd[c].vertex_count > l.vertex_total) check(false, "hostile: vertex range");
			}
			SReaderCam cam = {};
			if (r.Camera(t, cam))
				check(_finite(cam.pos[0]) && _finite(cam.pos[1]) && _finite(cam.pos[2]) && _finite(cam.fov) &&
					_finite(cam.rot[3]), "hostile: camera finite");
			r.GlobalUs(t);
		}
		for (uint32_t s = 0; s < r.SegmentCount(); ++s) {
			SReaderSegment g = {};
			check(r.Segment(s, g) && g.level[63] == 0 && g.save[63] == 0 && g.t0_us <= g.t1_us, "hostile: segment");
		}
		for (uint32_t m = 0; m < r.MarkCount(); ++m) {
			SReaderMark k = {};
			check(r.Mark(m, k) && k.text[95] == 0 && k.kind >= 1 && k.kind <= 16, "hostile: mark");
		}
		SReaderInfo info = {};
		r.Info(info);
		check(info.build[63] == 0 && info.first_level[63] == 0 && info.recorded_utc[23] == 0, "hostile: info texts");
	}
	check(runs > 1000, "hostile: runs " + num(runs));
}

// The fonts and films of a take, and the groups and blocks the interval decoder reads.
static void test_sources()
{
	for (int closed = 0; closed < 2; ++closed) {
		const std::string what = closed ? "sources: " : "sources, tail: ";
		SRecorder rec;
		rec.extras = true;
		rec.begin();
		rec.run(8, closed != 0);
		if (!closed) rec.tail(8, 10000);
		SMemSource src(rec.file);
		CReaderCore r;
		check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, what + "Open, Index");

		SDictFontView f = {};
		SFontGlyph g = {};
		const uint32_t font = rec.dict[num(DK_FONT) + "/ui_font_letter_18"];
		check(r.Font(font, f) && f.texture_width == 512 && f.count == 3 && Item(f, 2, g) && g.w == 9, what + "the first font record");
		check(!r.Font(font + 1000, f) && !r.Font(0, f), what + "no such font");
		check(r.DictKind(font) == DK_FONT && r.DictKind(0) == 0 && r.DictKind(100000) == 0, what + "DictKind");

		S2DList l = {};
		SReaderVideo v[kReaderVideos] = {};
		check(r.List2D(2120 * kMs, l) && r.Videos(v) == 2 && v[0].time_ms == 2100 && v[1].time_ms == 2101 &&
			!strcmp(r.DictString(v[1].texture, nullptr), "ui/film2"), what + "the films of the list at 2.1 s");
		check(r.List2D(2500 * kMs, l) && r.Videos(v) == 0, what + "no film from 2.5 s on");
		check(r.List2D(2000 * kMs, l) && r.Videos(v) == 2 && v[0].time_ms == 2000, what + "films after a seek back");
		check(r.List2D(1990 * kMs, l) && r.Videos(v) == 0, what + "no film before 2 s");

		check(r.Groups() == (closed ? 8u : 9u), what + "groups " + num(r.Groups()));
		check(r.CutUs() == (closed ? UINT64_MAX : (7995 + 1500) * kMs), what + "cut " + num(r.CutUs()));
		uint32_t world = 0;
		for (uint32_t i = 0; i < r.Groups(); ++i) {
			SIvGroup grp;
			check(r.Group(i, grp) && grp.epoch == (i < 5 ? 0u : i < 6 ? 1u : 2u) && ((grp.flags & IGF_KEY) != 0) ==
				(i == 0 || (i >= 4 && i <= 6)), what + "group " + num(i));
			check(((grp.streams & IGS_WORLD) != 0) == (i == 0 || (i >= 4 && i <= 6)), what + "streams of group " + num(i));
			for (uint32_t k = 0; k < grp.blocks; ++k) {
				SIvBlock h;
				check(r.BlockHead(i, k, h) && h.type != BT_SEAL && h.version == 1, what + "block head");
				check(h.t_us >= grp.t_us, what + "a block that begins before its group " + num(i));
				const uint8_t* p = nullptr;
				uint32_t n = 0;
				check(r.BlockPayload(i, k, p, n) && n > 0, what + "payload");
				if (h.type != BT_WORLD) continue;
				++world;
				check((h.flags & BF_KEY) || i == 0, what + "key flag");
				// The payload stays while the clock is asked (the decoder does that between two records).
				check(r.FrameGlobalMs(1234 * kMs) == int64_t(SRecorder::TimeGlobal(1230)), what + "FrameGlobalMs");
				check(r.FrameGlobalMs(1230 * kMs) == int64_t(SRecorder::TimeGlobal(1230)), what + "FrameGlobalMs at a frame");
				r.GlobalUs(7300 * kMs);
				CRecordReader rr;
				rr.Begin(p, n, h.t_us);
				uint64_t t;
				uint8_t type;
				const uint8_t* body;
				size_t bn;
				SWorldSpawn w = {};
				check(rr.Next(t, type, body, bn) && type == WORLD_SPAWN && Decode(body, bn, w) && w.puppet == 7, what + "SPAWN");
			}
			SIvBlock h;
			check(!r.BlockHead(i, grp.blocks + 1, h), what + "no block behind the last");
		}
		check(world == 4, what + "world blocks " + num(world));
		SIvGroup grp;
		check(!r.Group(r.Groups(), grp), what + "no group behind the last");
		check(r.FrameGlobalMs(0) == int64_t(SRecorder::TimeGlobal(0)) && r.FrameGlobalMs(999999 * kMs) ==
			int64_t(SRecorder::TimeGlobal(closed ? 7990 : 9490)), what + "FrameGlobalMs at the ends");
		r.Close();
		check(r.Groups() == 0 && !r.Font(font, f) && r.Videos(v) == 0, what + "nothing after Close");
	}

	// A damaged block: BlockHead does not know the place, so that the decoder drops its streams.
	SRecorder rec;
	rec.extras = true;
	rec.begin();
	rec.run(8, false);
	uint32_t hit = 0;
	for (size_t i = 0; i < rec.offsets.size() && !hit; ++i) {
		SBlockHeader h = {};
		DecodeBlockHeader(&rec.file[size_t(rec.offsets[i])], h);
		if (h.type == BT_CAM && h.t_us == 2000 * kMs) {
			rec.file[size_t(rec.offsets[i]) + 45] ^= 0xFF;
			hit = 1;
		}
	}
	SMemSource src(rec.file);
	CReaderCore r;
	check(hit && r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "sources, damage: Index");
	SIvGroup grp;
	check(r.Group(2, grp), "sources, damage: group");
	uint32_t unknown = 0, known = 0;
	for (uint32_t k = 0; k < grp.blocks; ++k) {
		SIvBlock h;
		const bool ok = r.BlockHead(2, k, h);
		ok ? ++known : ++unknown;
		const uint8_t* p;
		uint32_t n;
		check(r.BlockPayload(2, k, p, n) == ok, "sources, damage: payload");
	}
	check(unknown == 1 && known >= 2, "sources, damage: one unknown place");
}

static float apart(const float* a, const float* b)
{
	const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
	return sqrtf(x * x + y * y + z * z);
}

static float turned(const float* a, const float* b)		// rad
{
	float d = 0.f, e = 0.f;
	for (int i = 0; i < 4; ++i) {
		d += (a[i] - b[i]) * (a[i] - b[i]);
		e += (a[i] + b[i]) * (a[i] + b[i]);
	}
	return 2.f * sqrtf(d < e ? d : e);
}

// Both sides of every key time of one take, and every millisecond between the two ticks around it.
static void test_borders(const char* path)
{
	std::vector<uint8_t> file;
	FILE* f = nullptr;
	if (!check(!fopen_s(&f, path, "rb") && f, std::string("borders: opens ") + path))
		return;
	uint8_t buf[65536];
	for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) file.insert(file.end(), buf, buf + n);
	fclose(f);
	SMemSource src(file);
	CReaderCore r;
	if (!check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, std::string("borders: reads ") + path))
		return;
	uint32_t borders = 0, moving = 0, looks = 0, blends = 0, blends_off = 0, unseen = 0, gaps = 0;
	float jump = 0.f, jump_look = 0.f, jump_bone = 0.f, jump_light = 0.f, jump_hud = 0.f, fast = 0.f, slow = 1e9f;
	double ms = 0., ms_worst = 0.;
	LARGE_INTEGER q0, q1, qf;
	QueryPerformanceFrequency(&qf);
	CReaderInterval iv[2];
	uint32_t at = 0;
	bool have = false;
	for (uint32_t g = 0; g < r.Groups(); ++g) {
		SIvGroup grp;
		if (!r.Group(g, grp) || !(grp.flags & IGF_KEY))
			continue;
		QueryPerformanceCounter(&q0);
		const bool ok = iv[at].Decode(r, g) == IV_OK;		// as a seek: nothing is taken over from the interval before
		QueryPerformanceCounter(&q1);
		const double d = (double)(q1.QuadPart - q0.QuadPart) * 1000. / (double)qf.QuadPart;
		ms += d;
		ms_worst = d > ms_worst ? d : ms_worst;
		++gaps;
		const SSrmInterval& b = iv[at].View();
		const SSrmInterval& a = iv[1 - at].View();
		at = 1 - at;
		const bool pair = have && ok && a.epoch == b.epoch && a.t1_us == b.t0_us;
		have = ok;
		if (!pair || b.ticks < 2 || b.tick_us[0] >= b.t0_us)
			continue;
		++borders;
		const uint64_t T = b.t0_us, t0 = b.tick_us[0], t1 = b.tick_us[1];
		const int64_t e = r.GlobalUs(r.Pace().Unmap(T));		// the interval is paced, the core takes file time
		float pa[3], ra[4], pb[3], rb[4];
		if (HudMoveAt(a, T - 1, pa, ra) && HudMoveAt(b, T, pb, rb) && b.hud_x[0].t_us < T &&
			HudSetAt(a, T - 1)->visual == HudSetAt(b, T)->visual)
			jump_hud = fmaxf(jump_hud, fmaxf(apart(pa, pb), turned(ra, rb)));
		for (uint32_t i = 0, k = 0; i < a.lights; ++i) {
			while (k < b.lights && b.light[k].id < a.light[i].id) ++k;
			SSrmLightSample x, y;
			if (k < b.lights && b.light[k].id == a.light[i].id && LightAt(a, a.light[i], T - 1, x) && LightAt(b, b.light[k], T, y))
				jump_light = fmaxf(jump_light, fmaxf(apart(x.pos, y.pos), turned(x.rot, y.rot)));
		}
		for (uint32_t i = 0, k = 0; i < a.puppets; ++i) {
			const SSrmPuppetTrack& p = a.puppet[i];
			while (k < b.puppets && b.puppet[k].id < p.id) ++k;
			if (k >= b.puppets || b.puppet[k].id != p.id || !Live(p.t0_us, p.t1_us, T - 1))
				continue;
			const SSrmPuppetTrack& o = b.puppet[k];
			if (p.x_count && o.x_count && PuppetAt(a, p, T - 1, pa, ra) && PuppetAt(b, o, T, pb, rb)) {
				const float j = apart(pa, pb);
				if (j > 0.005f)
					printf("  %s: at %llu us puppet %u class %u jumps %.1f mm\n", path, (unsigned long long)T, p.id, p.cls, j * 1000.f);
				jump = fmaxf(jump, fmaxf(j, turned(ra, rb)));
				// From tick to tick: every step of a millisecond against the mean of all. Not a crow: it rests and flies its
				// last 200 ms when its records lie further apart.
				PuppetAt(a, p, t0, pa, ra);
				PuppetAt(b, o, t1, pb, rb);
				const float way = apart(pa, pb), mean = way * 1000.f / (float)(int64_t)(t1 - t0);
				if (p.cls != PC_CROW && way > 0.02f && t1 - t0 < 200000 && p.x_count > 1) {
					++moving;
					for (uint64_t t = t0; t + 1000 <= t1; t += 1000) {
						const uint64_t n = t + 1000;
						PuppetAt(t < T ? a : b, t < T ? p : o, t, pa, ra);
						PuppetAt(n < T ? a : b, n < T ? p : o, n, pb, rb);
						const float step = apart(pa, pb) / mean;
						fast = fmaxf(fast, step);
						slow = fminf(slow, step);
					}
				}
			}
			SSrmSpin sa[kMaxSpins], sb[kMaxSpins];
			const uint32_t n = SpinsAt(a, p, T - 1, sa), m = SpinsAt(b, o, T, sb);
			looks += n > 0;
			check(n == m, "borders: as many spins on both sides");
			for (uint32_t j = 0; j < n && j < m; ++j) {
				const float w = turned(sa[j].rot, sb[j].rot);
				if (w > 0.005f)
					printf("  %s: at %llu us the look of %u jumps %.2f degrees\n", path, (unsigned long long)T, p.id, w * 57.3f);
				jump_look = fmaxf(jump_look, w);
			}
			SSrmBone ba[kMaxBones], bb[kMaxBones];
			const uint32_t na = BonesAt(a, p, T - 1, ba), nb = BonesAt(b, o, T, bb);
			for (uint32_t j = 0; j < na && j < nb; ++j)
				jump_bone = fmaxf(jump_bone, fmaxf(apart(ba[j].pos, bb[j].pos), turned(ba[j].rot, bb[j].rot)));
			SBlendState xa[kMaxBlends], xb[kMaxBlends];
			const uint32_t la = BlendsAt(a, p.blend_first, p.blend_count, e, xa), lb = BlendsAt(b, o.blend_first, o.blend_count, e, xb);
			blends += la > 0;
			bool same = la == lb;
			for (uint32_t j = 0; same && j < la; ++j)
				same = xa[j].slot == xb[j].slot && fabsf(xa[j].time_current - xb[j].time_current) < 1e-3f && fabsf(xa[j].amount - xb[j].amount) < 1e-3f;
			// Known limit (SrmReaderInterval.h): the side before does not see a record of the animations that comes more than
			// a second behind the key time.
			uint32_t next = 0;
			while (next < o.blend_count && b.blend_state[o.blend_first + next].u_us <= e) ++next;
			if (!same && (next == o.blend_count || b.blend_state[o.blend_first + next].t_us > T + 1000000)) {
				++unseen;
				continue;
			}
			if (!same)
				printf("  %s: at %llu us the blends of %u class %u differ: %u %u\n", path, (unsigned long long)T, p.id, p.cls, la, lb);
			blends_off += !same;
		}
	}
	printf("%s: %u key times; worst jump: place %.2f, look %.2f, bones %.2f, lights %.2f, hands %.2f mm or mrad; %u of %u blend sets "
		"differ (%u by a record a second later); %u looks; %u on the move, step per ms / mean %.3f to %.3f; decode %.2f ms, worst %.2f\n", path, borders, jump * 1000.f,
		jump_look * 1000.f, jump_bone * 1000.f, jump_light * 1000.f, jump_hud * 1000.f, blends_off, blends, unseen, looks, moving, slow, fast,
		gaps ? ms / gaps : 0., ms_worst);
	check(jump < 0.005f && jump_look < 0.005f && jump_bone < 0.005f && jump_light < 0.005f && jump_hud < 0.005f, std::string("borders: no jump in ") + path);
	check(!blends_off, std::string("borders: the same blends in ") + path);
	check(!moving || (slow > 0.9f && fast < 1.1f), std::string("borders: what moves goes on evenly in ") + path);
}

// The pace map W (2026-12-18-srm-demos-destutter P1). A take without lockstep keeps the identity. A lockstep take whose
// game advances 5 ms per 10 ms frame plays its ready stretches at half their file time; menu and loading keep theirs.
static void test_pace()
{
	{
		SRecorder rec;
		rec.begin();
		rec.run(10, true);
		SMemSource src(rec.file);
		CReaderCore r;
		check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, "pace: plain take opens");
		check(r.Pace().IsIdentity() && r.PaceMap() == nullptr, "pace: a take without lockstep keeps the identity");
	}
	for (int closed = 1; closed >= 0; --closed) {
		const std::string what = closed ? "pace (INDEX)" : "pace (scan)";
		SRecorder rec;
		rec.lock = true;
		rec.extras = true;
		rec.begin();
		rec.run(10, closed != 0);
		SMemSource src(rec.file);
		CReaderCore r;
		check(r.Open(src) == RO_OK && r.Index(nullptr, nullptr) == RO_OK, what + ": opens");
		SReaderInfo info = {};
		r.Info(info);
		check((info.features & 2) && info.pace_dropped == 0, what + ": the lockstep feature");
		const CPaceMap& w = r.Pace();
		check(!w.IsIdentity() && r.PaceMap() == &w, what + ": a W");
		// Ready 1 to 5 s (epoch 0) and from 7 s (epoch 2): 399 and 299 frames of 10 ms that last 5 ms paced. The knots are
		// the pictures, 3 ms after each F record; the last frame has no F after it, so its knot is its F record.
		const struct { uint64_t file_ms, paced_ms; } at[] = { { 0, 0 }, { 500, 500 }, { 1000, 1000 }, { 1003, 1003 }, { 1503, 1253 },
			{ 4993, 2998 }, { 5000, 3005 }, { 6000, 4005 }, { 7000, 5005 }, { 7003, 5008 }, { 9983, 6498 }, { 9990, 6503 } };
		for (const auto& a : at)
			check(w.Map(a.file_ms * kMs) == a.paced_ms * kMs, what + ": W(" + num(a.file_ms) + " ms) = " + num(w.Map(a.file_ms * kMs) / kMs));
		if (closed) {
			check(w.Map(info.length_us) == 6508 * kMs, what + ": paced length " + num(w.Map(info.length_us)));
			check(w.RemovedUs(0, info.length_us) == int64_t(3487 * kMs), what + ": removed " + num(w.RemovedUs(0, info.length_us)));
		}
		// The core answers in file time; the interval it decodes is paced.
		check(r.GlobalUs(7500 * kMs) == int64_t(1000 + 750 * 5) * 1000, what + ": g(t) in file time " + num(r.GlobalUs(7500 * kMs)));
		CIntervalCache cache;
		const SSrmInterval* iv = nullptr;
		check(cache.At(r, 7500 * kMs, &iv) == IV_OK && iv && iv->t0_us == w.Map(6000 * kMs) && iv->t1_us == UINT64_MAX,
			what + ": the interval of 7.5 s starts at the paced 6 s (" + num(iv ? iv->t0_us : 0) + ")");
		bool spawned = false;
		for (uint32_t i = 0; iv && i < iv->puppets; ++i) spawned |= iv->puppet[i].t0_us == w.Map(6000 * kMs);
		check(spawned, what + ": its puppet lives from the paced 6 s");
		check(cache.At(r, 7600 * kMs, &iv) == IV_OK && cache.Decodes() == 1, what + ": the cache holds the interval by its file range");
		if (closed) {
			check(r.Check(nullptr, nullptr) == ST_CLOSED && r.Pace().Map(4993 * kMs) == 2998 * kMs, what + ": W stays after Check");
		}
	}
}

// A HUDSET changes before the first HUDB of the new model, and old and new clocks can overlap.
static void test_hud_switch()
{
	SSrmHudSet sets[] = {
		{ 100000, HUF_EXISTS | HUF_DRAWN, 1, 10, 0, 0.45f, 0, 0 },
		{ 120000, HUF_EXISTS, 1, 10, 0, 0.45f, 2, 1 },
		{ 130000, HUF_EXISTS | HUF_DRAWN, 1, 10, 0, 0.45f, 2, 1 },
		{ 150000, HUF_EXISTS | HUF_DRAWN, 2, 20, 0, 0.45f, 3, 2 },
		{ 200000, 0, 0, 0, 0, 0.45f, 5, 4 },
		{ 220000, HUF_EXISTS | HUF_DRAWN, 1, 10, 0, 0.45f, 5, 4 }
	};
	SSrmXSample x[] = {
		{ 90000, { 0, 0, 0 }, { 0, 0, 0, 1 }, 0 },
		{ 110000, { 2, 0, 0 }, { 0, 0, 0, 1 }, 0 },
		{ 140000, { 3, 0, 0 }, { 0, 0, 0, 1 }, 0 },
		{ 150000, { 20, 0, 0 }, { 0, 0, 0, 1 }, 0 },
		{ 180000, { 21, 0, 0 }, { 0, 0, 0, 1 }, 0 }
	};
	SSrmBlendState states[] = {
		{ 100000, 0, 1, 1, 100000 }, { 130000, 1, 1, 1, 150000 },
		{ 145000, 2, 1, 1, 160000 }, { 180000, 3, 1, 0, 180000 }
	};
	SBlendState blends[4] = {};
	for (uint32_t i = 0; i < 4; ++i) {
		blends[i].motion = i < 2 ? 10 : 20;
		blends[i].state = BLC_FIXED;
		blends[i].flags = BLF_PLAYING;
		blends[i].amount = blends[i].power = 1.f;
		blends[i].time_current = i < 2 ? float(i) : float(i - 2);
		blends[i].time_total = 10.f;
		blends[i].speed = 1.f;
	}
	SSrmInterval iv = {};
	iv.t0_us = 100000;
	iv.hud_set = sets; iv.hud_sets = 6;
	iv.hud_x = x; iv.hud_xs = 5;
	iv.blend_state = states; iv.blend_states = iv.hud_blend_count = 4;
	iv.blends = blends; iv.blend_count = 4;
	float pos[3], rot[4];
	SBlendState out[kMaxBlends]; uint32_t count;
	check(HudMoveAt(iv, 100000, pos, rot) && near_f(pos[0], 1.f, 1e-5f), "hud: carried key transform interpolates");
	check(HudMoveAt(iv, 145000, pos, rot) && near_f(pos[0], 3.f, 1e-5f), "hud: old transform does not tilt toward new model");
	check(HudMoveAt(iv, 150000, pos, rot) && near_f(pos[0], 20.f, 1e-5f), "hud: new transform at switch");
	check(HudBlendsAt(iv, 120000, 115000, out, count) && count == 1 && out[0].motion == 10 && near_f(out[0].time_current, .5f, 1e-5f),
		"hud: visibility changes preserve same-model animation interpolation");
	check(HudBlendsAt(iv, 149999, 149999, out, count) && count == 1 && out[0].motion == 10,
		"hud: old model ignores new motion even when its clock precedes HUDSET");
	check(HudBlendsAt(iv, 150000, 140000, out, count) && count == 1 && out[0].motion == 20 && near_f(out[0].time_current, 0.f, 1e-5f),
		"hud: first correct model pose held until its blend clock");
	check(!HudMoveAt(iv, 200000, pos, rot) && !HudBlendsAt(iv, 200000, 200000, out, count), "hud: absent model has no pose");
	check(!HudMoveAt(iv, 220000, pos, rot) && !HudBlendsAt(iv, 220000, 220000, out, count), "hud: re-equipped visual has no stale pose");
}

int main(int argc, char** argv)
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
	printf("x87 precision 24 bits\n");
#endif
	if (argc > 1) {
		for (int i = 1; i < argc; ++i)
			test_borders(argv[i]);
		printf("%d checks, %d failed\n", g_checks, g_failed);
		return g_failed ? 1 : 0;
	}
	test_closed();
	test_turn();
	test_first_list();
	test_scan_equals_index();
	test_tail();
	test_tail_before_seal();
	test_altered();
	test_sequence();
	test_presentation();
	test_menu_sound_presentation();
	test_damage_presentation();
	test_springboard_pp();
	test_initial_sequence_presentation();
	test_damage();
	test_not_demos();
	test_forged_index();
	test_unknown_mark();
	test_sources();
	test_hostile();
	test_pace();
	test_hud_switch();
	printf("%d checks, %d failed\n", g_checks, g_failed);
	if (g_failed) return 1;
	printf("all ok\n");
	return 0;
}
