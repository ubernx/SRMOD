// Standalone test of the verifier rules X1 to X11, X14 and X16 to X18 (tools/srm_demo_verify/rules, spec F.6, L.1):
// each on crafted takes with its pass, unknown, finding and listed cases, and one honest case that looks odd and must
// not become a finding. Every take is verified at 24 and at 53 bits of x87 precision with the same result. Frame
// chains are made by the engine's own formulas (device.cpp:797-807) with the arithmetic of the build: in the x87
// build of this test they run at 24 bits with /arch:SSE /fp:fast, as in the game. From Git Bash at the root of the
// repository:
//
//   D=../srm_demo/format; C=../srm_demo/crypto; R=../../tools/srm_demo_verify/rules
//   F="$R/SrmVerify.cpp $R/SrmReport.cpp $R/SrmPolicy.cpp $R/SrmRuleTable.cpp $R/SrmRuleX01.cpp $R/SrmRuleX02.cpp
//      $R/SrmRuleX03.cpp $R/SrmRuleX04.cpp $R/SrmRuleX05.cpp $R/SrmRuleX06.cpp $R/SrmRuleX07.cpp $R/SrmRuleX14.cpp
//      $D/SrmRecordsWorld.cpp
//      $R/SrmRuleX08.cpp $R/SrmRuleX09.cpp $R/SrmRuleX10.cpp $R/SrmRuleX11.cpp $R/SrmRuleX12.cpp $R/SrmRuleX16.cpp
//      $R/SrmRuleX17.cpp $R/SrmRuleX18.cpp $D/SrmSealed.cpp $D/SrmStructure.cpp $D/SrmContainer.cpp $D/SrmDeflate.cpp $D/SrmCodec.cpp $D/SrmRecords.cpp
//      $D/SrmIndex.cpp $C/SrmSha256.cpp $C/SrmCryptoCng.cpp $C/SrmSeal.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_verify_rules_test /O2 /MD $F ../../libraries/Release/srm_zlib.lib"
//   intermediate/srm_tests_bin/srm_verify_rules_test/srm_verify_rules_test.exe      (SRM_KEEP=1 keeps the takes in %TEMP%)
//   SRM_TEST_OUT=srm_verify_rules_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_verify_rules_test /O2 /MD
//      /arch:SSE /fp:fast /DSRM_TEST_X87_24 $F ../../libraries/Release/srm_zlib.lib"
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "srm_demo/format/SrmIndex.h"
#include "srm_demo/format/SrmRecordsWorld.h"
#include "srm_demo/format/SrmSealed.h"
#include "srm_demo/format/SrmStructure.h"
#include "../../tools/srm_demo_verify/rules/SrmRule.h"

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
static std::string hex(const uint8_t* p, size_t n)
{
	std::string s;
	char b[3];
	for (size_t i = 0; i < n; ++i) {
		sprintf_s(b, "%02x", p[i]);
		s += b;
	}
	return s;
}
static SSha256 hash_of(const std::string& s) { return Sha256(s.data(), s.size()); }

static const uint64_t kSecond = 1000000;
static const uint64_t kFreq = 10000000;		// QPC frequency of every take here
static const uint64_t kQpc0 = 1000000;		// QPC at the take start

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

static Bytes make_block(uint8_t type, uint8_t flags, uint32_t seq, uint64_t t, uint32_t records, const Bytes& raw, uint32_t epoch = 0)
{
	SBlockHeader h = {};
	h.epoch = epoch;
	h.type = type;
	h.version = 1;
	h.flags = flags;
	h.seq = seq;
	h.t_us = t;
	h.records = records;
	h.raw = h.stored = uint32_t(raw.size());
	Bytes stored = raw;
	if (raw.size() >= 64 && type != BT_HEAD && type != BT_SEAL && type != BT_END && type != BT_SEALED) {
		CDeflater z;
		z.Init(6);
		Bytes packed(raw.size() + 64);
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

// ---------------------------------------------------------------------------------------------
// Clocks of the seals (E.8): an honest PC, and what a hook or a sleep makes of it
// ---------------------------------------------------------------------------------------------

struct SClockModel
{
	// Real time in us at take time t (a speed hack on QPC: the take's time runs faster than real time).
	std::function<uint64_t(uint64_t t)> real = [](uint64_t t) { return t; };
	uint64_t sleep_at = ~0ull, sleep_us = 0;	// the PC slept before this take time: QPC counted it, the unbiased time not
	uint64_t tick_jump_at = ~0ull;				// the tick count jumps by 200 ms here
	uint64_t tick_spike_at = ~0ull;				// the tick count of this one seal is 100 ms ahead
	uint64_t system_step_at = ~0ull;			// the user sets the system clock forward by 1 h here
	bool qpc_hooked = false;					// QPC follows the take's time, all other clocks real time
	bool main_thread_only = false;				// with qpc_hooked: the recorder's own thread reads the right QPC
	bool wine_page_off = false;				// the emulated shared page runs 1 % fast

	void At(uint64_t t, uint64_t c[8]) const
	{
		const uint64_t r = qpc_hooked ? real(t) : t;
		const uint64_t slept = t >= sleep_at ? sleep_us : 0;
		const uint64_t interrupt = 123456789ull * 10 + r * 10;			// 100 ns, counts sleep
		const uint64_t step = 156250;									// one timer interrupt
		c[0] = kQpc0 + (main_thread_only ? r : t) * 10;					// QPC: what the take's time comes from
		c[1] = 7000000000ull + r * 3000;								// rdtsc at 3 GHz
		uint64_t tick = (interrupt / step) * 15625 / 1000;				// ms
		if (t >= tick_jump_at) tick += 200;
		if (t == tick_spike_at) tick += 100;
		c[2] = tick;
		c[3] = tick & 0xFFFFFFFFu;
		const uint64_t utc = 133000000000000000ull + r * 10 + (t >= system_step_at ? 36000000000ull : 0);
		c[4] = utc;
		c[5] = ((interrupt - slept * 10) / step) * step;				// unbiased: without the sleep
		c[6] = ((wine_page_off ? interrupt + r / 10 : interrupt) / step) * step;
		c[7] = (utc / step) * step;
	}
};

// ---------------------------------------------------------------------------------------------
// A small recorder: HEAD, one group per call of seal(), the streams in the order of E.2, INDEX, END
// ---------------------------------------------------------------------------------------------

struct SRelease
{
	SPrivateKey key;
	std::string modules;		// cert lines sha256_<module>=<hex>
	SPrivateKey root;			// signs the certificate
	std::string behind;			// lines behind root_sig
};

struct SHeadOptions
{
	std::string wine = "0";
	const SRelease* release = nullptr;
	std::string schema = "1", flavour = "00000000";
	SHeadPrev prev = {};
	uint64_t qpc = kQpc0;
};

struct SRec { uint64_t t; uint8_t type; Bytes body; };
struct SFrameItem { uint64_t t; bool anchor_only; SFrameRec f; };
struct SDeviceItem { uint64_t t; uint8_t device; uint8_t result; std::vector<SInputItem> items; };
struct SActorItem { uint64_t t; SActorRec a; };
struct SInputRec { uint64_t t; bool device; SDeviceItem d; uint8_t type; Bytes body; };

struct STake
{
	SPrologue p = {};
	Bytes prologue;
	std::vector<Bytes> blocks;
	Bytes trailer;
	SPrivateKey key = {};
	CChain chain;
	uint32_t seals = 0, since = 0;
	uint64_t t = 0;
	uint64_t features = 0;
	SClockModel clocks;

	std::map<std::pair<int, std::string>, uint32_t> dict_ids;
	uint32_t dict_next = 1;
	std::vector<SRec> dict, ledger, evt, env;
	std::vector<SActorItem> actors;
	std::vector<SInputRec> input;
	std::vector<SFrameRec> frames;
	std::vector<uint64_t> frame_t;
	std::vector<std::pair<size_t, uint64_t>> load_steps;	// in front of which frame of the group, and when
	SFrameAnchor frame_base = {};		// the writer's base: the values before the next F
	std::function<void(SFrameAnchor&)> anchor_edit;		// the F of the block keep their values
	bool evt_gap = false;
	std::vector<std::vector<SRec>> sealed;		// one block each
	uint32_t epoch = 0, dropped = 0;			// of the next seal
	uint32_t gaps = 0;				// numbers that a test left out
	uint64_t load_us = 1400000;		// how much longer play() makes a frame in front of which a test leaves numbers out: about the shortest quickload
	bool menu_steps = false;		// play() makes steps without a level
	bool skip_frame = false;		// the next frame gets no F
	bool follow_hook = true;					// the times of the F records follow their QPC

	uint32_t seq() const { return uint32_t(blocks.size()); }
	size_t offset(size_t i) const
	{
		size_t at = prologue.size();
		for (size_t k = 0; k < i; ++k) at += blocks[k].size();
		return at;
	}
	Bytes bytes() const
	{
		Bytes f = prologue;
		for (const Bytes& b : blocks) append(f, b);
		append(f, trailer);
		return f;
	}
	void put(const Bytes& b)
	{
		blocks.push_back(b);
		chain.Add(b.data(), b.data() + 40, b.size() - 40);
		++since;
	}

	void begin(const SHeadOptions& o = SHeadOptions(), const uint8_t* process = 0, uint32_t ordinal = 0)
	{
		RandomBytes(p.take_id, 16);
		if (process) memcpy(p.process_id, process, 16);
		else RandomBytes(p.process_id, 16);
		p.ordinal = ordinal;
		prologue.resize(64);
		EncodePrologue(p, &prologue[0]);
		key = new_key();
		chain.Start(prologue.data());

		static uint8_t buf[16384];
		CHeadWriter w;
		w.Begin(buf, sizeof(buf));
		const std::string schema = "schema=" + o.schema + "\n";
		w.Text(HT_SCHEMA, schema.c_str(), schema.size());
		const std::string build = "branch=test\ncommit=unknown\nconfig=Release\nflavour=" + o.flavour + "\n";
		w.Text(HT_BUILD, build.c_str(), build.size());
		w.Bin(HT_KEY0, key.pub.xy, 64);
		uint8_t tmp[128];
		w.Bin(HT_PREV, tmp, Encode(o.prev, tmp, sizeof(tmp)));
		SHeadClock c = {};
		c.qpc = o.qpc;
		c.qpc_frequency = kFreq;
		w.Bin(HT_CLOCK, tmp, Encode(c, tmp, sizeof(tmp)));
		const std::string machine = "os_build=19045\nwine=" + o.wine + "\ncpu=test\n";
		w.Text(HT_MACHINE, machine.c_str(), machine.size());
		if (o.release) {
			std::string cert = "release_key=" + hex(o.release->key.pub.xy, 64) + "\nbuild_id=test\nflavour=00000000\n"
				+ o.release->modules;
			const SSignature by_root = sign(o.release->root, PurposeHash("srdm1/release", SSpan{ cert.data(), cert.size() }));
			cert += "root_sig=" + hex(by_root.rs, 64) + "\n" + o.release->behind;
			w.Text(HT_CERTIFICATE, cert.c_str(), cert.size());
			const uint8_t zero[64] = {};
			w.Bin(HT_SIGNATURE, zero, 64);
		}
		check(w.Ok(), "HEAD written");
		if (o.release) {
			const SSignature s = sign(o.release->key, TakeDigest(prologue.data(), buf, w.Size()));
			memcpy(buf + w.Size() - 64, s.rs, 64);
		}
		put(make_block(BT_HEAD, 0, 0, 0, 0, Bytes(buf, buf + w.Size())));
	}

	// Records ----------------------------------------------------------------------------------

	// 'fresh': a new entry even when the string has one (a writer need not share entries).
	uint32_t id(int kind, const std::string& s, bool fresh = false)
	{
		const auto k = std::make_pair(kind, s);
		auto it = dict_ids.find(k);
		if (it != dict_ids.end() && !fresh) return it->second;
		SDictEntry e = {};
		e.id = dict_next++;
		e.kind = uint8_t(kind);
		e.s = s.data();
		e.n = uint32_t(s.size());
		uint8_t body[600];
		const size_t n = Encode(e, body, sizeof(body));
		check(n > 0, "dict entry encoded: " + s);
		dict.push_back({ t, DICT_ENTRY, Bytes(body, body + n) });
		dict_ids[k] = e.id;
		return e.id;
	}
	template <class T> void rec(std::vector<SRec>& to, uint8_t type, const T& v)
	{
		uint8_t body[4096];
		const size_t n = Encode(v, body, sizeof(body));
		check(n > 0, "record encoded, type " + num(type));
		to.push_back({ t, type, Bytes(body, body + n) });
	}
	template <class T> void ev(uint8_t type, const T& v) { rec(evt, type, v); }
	void gap()
	{
		SEvtGap g = { 3 };
		ev(EVT_GAP, g);
		evt_gap = true;
	}
	void feature(uint8_t bit)
	{
		SEvtFeature f = {};
		f.bit = bit;
		ev(EVT_FEATURE, f);
		features |= uint64_t(1) << bit;
	}
	void cmd(const std::string& name, const std::string& args, bool enabled = true, uint8_t origin = 0, uint8_t depth = 0)
	{
		SEvtCmd c = {};
		c.name = id(DK_COMMAND, name);
		c.args = args.empty() ? 0 : id(DK_TEXT, args);
		c.enabled = enabled;
		c.origin = origin;
		c.depth = depth;
		ev(EVT_CMD, c);
	}
	void cvar(const std::string& name, const std::string& status, bool fresh = false)
	{
		SEvtCvar c = { id(DK_COMMAND, name), id(DK_TEXT, status, fresh) };
		ev(EVT_CVAR, c);
	}
	void cvarsnap(uint8_t reason, const std::vector<std::pair<std::string, std::string>>& items)
	{
		std::vector<SCvarItem> it;
		for (auto& x : items) it.push_back({ id(DK_COMMAND, x.first), id(DK_TEXT, x.second) });
		SEvtCvarSnap s = { reason, uint32_t(it.size()), it.data() };
		ev(EVT_CVARSNAP, s);
	}
	uint32_t open_ref = 1;
	uint32_t held_ms = 0;			// of the next file() that was held
	uint32_t next_archive = 0;		// archive index + 1 of the next file(), 0: loose
	// An OPEN and its HASH; returns the open reference.
	uint32_t file(const std::string& name, uint8_t cls, const SSha256& h, uint8_t status = HASH_EXACT, uint8_t flags = 0,
		uint32_t size = 1000)
	{
		SLedgerOpen o = {};
		o.ref = open_ref++;
		o.file = id(DK_FILE, name);
		o.cls = cls;
		o.flags = flags;
		o.archive = next_archive;
		o.size = size;
		o.stored = size;
		rec(ledger, LEDGER_OPEN, o);
		SLedgerHash hh = {};
		hh.ref = o.ref;
		hh.status = status;
		hh.hash = h;
		hh.held_ms = held_ms;
		rec(ledger, LEDGER_HASH, hh);
		return o.ref;
	}
	void open_only(const std::string& name, uint8_t cls, uint8_t flags, uint32_t size)
	{
		SLedgerOpen o = {};
		o.ref = open_ref++;
		o.file = id(DK_FILE, name);
		o.cls = cls;
		o.flags = flags;
		o.archive = next_archive;
		o.size = size;
		o.stored = size;
		rec(ledger, LEDGER_OPEN, o);
	}
	void archive(uint32_t index, const std::string& name, const SSha256& table)
	{
		SLedgerArchive a = {};
		a.index = index;
		a.name = id(DK_FILE, name);
		a.size = 1000000;
		a.table_hash = table;
		rec(ledger, LEDGER_ARCHIVE, a);
	}
	void module(const std::string& name, uint8_t where, const SSha256* h, bool renamed = false)
	{
		SLedgerModule m = {};
		m.renamed = renamed;
		m.name = id(DK_MODULE, name);
		m.where = where;
		m.size = 4096;
		m.has_hash = h != nullptr;
		if (h) m.hash = *h;
		rec(ledger, LEDGER_MODULE, m);
	}
	void save_written(const std::string& name, const SSha256& h)
	{
		const uint32_t ref = file(name, FC_SAVE, h, HASH_EXACT, OPF_WRITTEN);
		SEvtSaveWritten w = { id(DK_SAVE, name), 100, 100, ref };
		ev(EVT_SAVE_WRITTEN, w);
	}
	void save_load(const std::string& name, const SSha256* h, uint8_t status = HASH_EXACT)
	{
		uint32_t ref = 0;
		if (h) ref = file(name, FC_SAVE, *h, status);
		SEvtSaveLoad l = { id(DK_SAVE, name), ref };
		ev(EVT_SAVE_LOAD, l);
	}
	void frame(const SFrameRec& f)
	{
		if (skip_frame) return;
		frames.push_back(f);
		frame_t.push_back(t);
	}
	// A record at another time than that of the next ones.
	template <class T> void ev_at(uint64_t at, uint8_t type, const T& v)
	{
		const uint64_t keep = t;
		t = at;
		ev(type, v);
		t = keep;
	}
	void pause_at(uint64_t at, bool on) { const SEvtPause e = { on, true, true, 0 }; ev_at(at, EVT_PAUSE, e); }
	void picture_at(uint64_t at) { const SEvtVidMode v = { 1280, 720, false, 2, 1, 1, 1 }; ev_at(at, EVT_VIDMODE, v); }
	// A load ends the group behind its record and begins an epoch, as the recorder does it (SRMDemoOnQuickLoad, SRMDemoOnKernel).
	void epoch_at(uint64_t at)
	{
		const uint64_t keep = t;
		t = at;
		seal();
		t = keep;
		++epoch;
	}
	void quickload_at(uint64_t at)
	{
		const SEvtQuickLoad q = { id(DK_SAVE, "quick") };
		ev_at(at, EVT_QUICKLOAD, q);
		epoch_at(at);
	}
	void kernel_at(uint64_t at, uint8_t kind = KERNEL_DISCONNECT)
	{
		const SEvtKernel k = { kind, 0, 0 };
		ev_at(at, EVT_KERNEL, k);
		if (kind != KERNEL_QUIT) epoch_at(at);
	}
	void load_steps_at(uint64_t at, int n) { for (int i = 0; i < n; ++i) load_steps.push_back({ frames.size(), at }); }
	void device(uint8_t dev, const std::vector<SInputItem>& items)
	{
		SInputRec r = {};
		r.t = t;
		r.device = true;
		r.d.t = t;
		r.d.device = dev;
		r.d.items = items;
		input.push_back(r);
	}
	void delivered(uint8_t kind, uint32_t k, int dx = 0, int dy = 0)
	{
		SInputDelivered d = { kind, k, dx, dy };
		uint8_t body[64];
		const size_t n = Encode(d, body, sizeof(body));
		SInputRec r = {};
		r.t = t;
		r.type = INPUT_DELIVERED;
		r.body = Bytes(body, body + n);
		input.push_back(r);
	}

	// The sealed part; its bytes are zeros, because nothing here opens it.
	void sealed_open(uint8_t status = 0, uint8_t version = kSealedVersion)
	{
		SSealedOpen o = SSealedOpen();
		o.version = version;
		o.status = status;
		sealed.push_back({});
		rec(sealed.back(), SEALED_OPEN, o);
	}
	// 'flush': the number that the TWIN names. 'without': the piece that is left out.
	void bundle(uint32_t n, uint32_t size, uint32_t flush = 0, uint32_t without = ~0u)
	{
		static const Bytes zeros(kSealedPiece);
		SSealedTwin w = SSealedTwin();
		w.bundle = n;
		w.flush = flush;
		sealed.push_back({});
		rec(sealed.back(), SEALED_TWIN, w);
		for (uint32_t at = 0, i = 0; at < size; at += kSealedPiece, ++i) {
			SSealedPart part = SSealedPart();
			part.bundle = n;
			part.piece = i;
			part.n = std::min<uint32_t>(size - at, kSealedPiece);
			part.flags = at + part.n == size ? SPF_LAST : 0;
			part.bytes = zeros.data();
			Bytes body(kSealedPartMax);
			body.resize(Encode(part, body.data(), body.size()));
			if (i != without) sealed.back().push_back({ t, SEALED_PART, body });
		}
	}

	// Another stream that fills the group: so much memory of the recorder.
	void flood(uint32_t bytes)
	{
		for (uint32_t at = 0; at < bytes; at += 256 << 10)
			put(make_block(BT_CAM, 0, seq(), t, 1, Bytes(256 << 10), epoch));
	}

	// Blocks -----------------------------------------------------------------------------------

	void block_of(uint8_t type, std::vector<SRec>& recs, uint8_t flags = 0)
	{
		if (recs.empty()) return;
		Bytes raw(512 * 1024);
		CRecordWriter w;
		w.Begin(raw.data(), raw.size(), recs[0].t);
		for (const SRec& r : recs)
			check(w.Put(r.t, r.type, r.body.data(), r.body.size()), "record put");
		raw.resize(w.Size());
		put(make_block(type, flags, seq(), recs[0].t, w.Count(), raw, epoch));
		recs.clear();
	}
	void flush()
	{
		block_of(BT_DICT, dict);
		block_of(BT_LEDGER, ledger);
		block_of(BT_EVT, evt, evt_gap ? BF_GAP : 0);
		evt_gap = false;
		if (!input.empty()) {
			std::vector<SRec> recs;
			SInputBase base = {};
			for (const SInputRec& r : input) {
				if (!r.device) {
					recs.push_back({ r.t, r.type, r.body });
					continue;
				}
				SInputDevice d = { r.d.device, r.d.result, uint32_t(r.d.items.size()), r.d.items.data() };
				uint8_t body[4096];
				const size_t n = Encode(d, base, body, sizeof(body));
				check(n > 0, "device encoded");
				Advance(base, d);
				recs.push_back({ r.t, INPUT_DEVICE, Bytes(body, body + n) });
			}
			input.clear();
			block_of(BT_INPUT, recs);
		}
		if (!frames.empty()) {
			std::vector<SRec> recs;
			uint8_t body[256];
			if (anchor_edit) anchor_edit(frame_base);
			size_t n = Encode(frame_base, body, sizeof(body));
			recs.push_back({ frame_t[0], FRAME_ANCHOR, Bytes(body, body + n) });
			for (size_t i = 0; i < frames.size(); ++i) {
				for (const auto& x : load_steps)
					if (x.first == i) {
						const SFrameLoadStep step = { 1 };
						const size_t k = Encode(step, body, sizeof(body));
						recs.push_back({ x.second, FRAME_LOADSTEP, Bytes(body, body + k) });
					}
				n = Encode(frames[i], frame_base, body, sizeof(body));
				check(n > 0, "frame encoded");
				Advance(frame_base, frames[i]);
				recs.push_back({ frame_t[i], FRAME_F, Bytes(body, body + n) });
			}
			frames.clear();
			frame_t.clear();
			load_steps.clear();
			block_of(BT_FRAME, recs);
		}
		if (!actors.empty()) {
			std::vector<SRec> recs;
			SActorRec base = {};
			uint8_t body[256];
			for (const SActorItem& x : actors) {
				const size_t n = Encode(x.a, base, body, sizeof(body));
				check(n > 0, "actor encoded");
				base = x.a;
				recs.push_back({ x.t, ACTOR_A, Bytes(body, body + n) });
			}
			actors.clear();
			block_of(BT_ACTOR, recs);
		}
		block_of(BT_ENV, env);
		for (std::vector<SRec>& b : sealed) block_of(BT_SEALED, b);
		sealed.clear();
	}
	void seal(uint32_t flags = 0)
	{
		flush();
		const SPrivateKey next = new_key();
		SSealPayload s = {};
		s.index = seals;
		s.blocks = since;
		s.chain = chain.Head();
		s.t_us = t;
		clocks.At(t, s.clock);
		s.flags = flags;
		s.next_key = next.pub;
		s.seq = seq();
		s.epoch = epoch;
		s.dropped = dropped;
		dropped = 0;
		uint8_t pay[kSealSize];
		Encode(s, pay, sizeof(pay));
		s.sig = sign(key, SealDigest(p.take_id, pay));
		Encode(s, pay, sizeof(pay));
		SBlockHeader h = {};
		h.type = BT_SEAL;
		h.version = 1;
		h.seq = seq();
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
	// Seals every second up to the time 'until'.
	void run_to(uint64_t until)
	{
		while (t + kSecond <= until) {
			t += kSecond;
			seal();
		}
	}
	void finish()
	{
		const size_t at = offset(blocks.size());
		CIndexBuilder ix;
		for (size_t i = 0; i < blocks.size(); ++i) {
			SBlockHeader h = {};
			DecodeBlockHeader(blocks[i].data(), h);
			ix.Block(h.type, h.flags, h.seq, h.epoch, h.t_us, offset(i));
		}
		Bytes index(ix.Bound());
		index.resize(ix.Finish(index.data(), index.size()));
		uint64_t raw = 0;
		for (const Bytes& b : blocks) {
			SBlockHeader h = {};
			DecodeBlockHeader(b.data(), h);
			raw += h.raw;
		}
		const Bytes ib = make_block(BT_INDEX, 0, seq(), t, 0, index, epoch);
		put(ib);
		SEndPayload e = {};
		e.reason = 1;
		e.seq = seq();
		e.t_us = t;
		e.seals = seals;
		e.raw_bytes = raw;
		e.features = features;
		e.epoch = epoch;
		e.chain = chain.Head();
		e.index_hash = Sha256(ib.data() + 40, ib.size() - 40);
		uint8_t pay[kEndSize];
		Encode(e, pay, sizeof(pay));
		e.sig = sign(key, EndDigest(p.take_id, pay));
		Encode(e, pay, sizeof(pay));
		SBlockHeader h = {};
		h.type = BT_END;
		h.version = 1;
		h.seq = seq();
		h.epoch = epoch;
		h.t_us = t;
		h.stored = h.raw = kEndSize;
		Bytes b(40);
		EncodeBlockHeader(h, &b[0]);
		b.insert(b.end(), pay, pay + kEndSize);
		fix_crc(b);
		put(b);
		trailer.resize(16);
		EncodeTrailer(at, &trailer[0]);
	}
};

// ---------------------------------------------------------------------------------------------
// The engine's frame loop (device.cpp:797-807), as a source of frame chains
// ---------------------------------------------------------------------------------------------

struct SEngine
{
	uint64_t qpc = kQpc0;			// at the hook of the last frame
	uint64_t timer_start = kQpc0;	// Timer.Start() of the last frame (the hook follows it by a few us)
	uint64_t global_start = kQpc0;	// TimerGlobal: start minus paused time
	uint64_t paused_since = 0;
	bool paused = false;
	float ftime_delta = 0;
	uint32_t time_global = 0, frame = 0, steps = 0;
	STake* records = nullptr;		// gets the records of its pauses

	// One FrameMove at the hook QPC 'q'. Returns the F record of it. measured_scale stands for a hook on the
	// device timer alone; time_scale for one on dwTimeGlobal.
	SFrameRec step(uint64_t q, uint32_t flags, float measured_scale = 1, double global_scale = 1)
	{
		const uint64_t start = q - 30;	// Timer.Start() runs 3 us before the hook
		float measured = float(double((paused ? paused_since : start) - timer_start) / double(kFreq));	// a paused timer holds what it had
		measured *= measured_scale;
		if (!paused) timer_start = start;
		float fd = 0.1f * ftime_delta + 0.9f * measured;
		if (fd > .1f) fd = .1f;
		if (flags & FRF_PAUSED) fd = 0.0f;
		ftime_delta = fd;
		if (!paused || paused_since > global_start)
			time_global = uint32_t(double(((paused ? paused_since : start) - global_start) * 1000 / kFreq) * global_scale);
		++frame;
		steps += 2;
		SFrameRec r = {};
		r.qpc = q;
		r.flags = flags | FRF_ACTIVE | FRF_LEVEL_READY | FRF_RENDERED;
		r.time_global = time_global;
		memcpy(&r.ftime_delta, &fd, 4);
		memcpy(&r.measured, &measured, 4);
		r.time_delta = 0;
		r.frame = frame;
		r.steps = steps;
		qpc = q;
		return r;
	}
	// The pause of the device timer: Timer and TimerGlobal stop (CTimer_paused, ftimer.h).
	void pause(uint64_t q, bool on)
	{
		if (on == paused) return;
		if (records) records->pause_at((q - kQpc0) / 10, on);
		if (on) paused_since = q;
		else {
			timer_start += q - paused_since;
			global_start += q - paused_since;
		}
		paused = on;
	}
};

// Frames from the engine's last frame up to t1 at 'fps' with a few percent of jitter, sealed every second. 'edit' is
// called twice per frame: first with an empty F to choose the flags, then with the F the engine made, to change it
// before it is written (a cheat). A hook that is late moves the time of the record too, as in the recorder.
static void play(STake& take, SEngine& e, uint64_t t1, uint32_t fps,
	const std::function<void(uint64_t t, SFrameRec& f, uint32_t& flags)>& edit = nullptr, float measured_scale = 1,
	double global_scale = 1)
{
	uint32_t n = 0;
	uint64_t end = t1;
	while (true) {
		const uint64_t jitter = (uint64_t(n) * 7919 % 13) * (1000000 / fps) / 200;	// up to 6 %
		const uint64_t dt = 1000000 / fps + jitter;
		uint64_t frame_t = (e.qpc - kQpc0) / 10 + dt;
		if (frame_t > t1) break;
		while (take.t + kSecond <= frame_t) {
			take.t += kSecond;
			take.seal();
		}
		uint64_t keep = take.t;
		take.t = frame_t;
		uint32_t flags = 0;
		SFrameRec probe = {};
		const uint32_t number = e.frame;
		if (edit) edit(frame_t, probe, flags);
		if (e.frame != number && take.load_us) {
			// The numbers that are missing are those of a load. Its LOADSTEP stand in the group of its end.
			const size_t steps = std::count_if(take.load_steps.begin(), take.load_steps.end(), [&](const auto& x) { return x.first == take.frames.size(); });
			frame_t += take.load_us;
			if (frame_t + kSecond > end) end = frame_t + kSecond;
			take.t = keep;
			while (take.t + kSecond <= frame_t) {
				take.t += kSecond;
				take.seal();
			}
			keep = take.t;
			take.t = frame_t;
			if (take.frames.empty()) {
				take.load_steps.clear();
				take.load_steps_at(frame_t - 1000 > keep ? frame_t - 1000 : keep, int(steps));
			}
		}
		SFrameRec f = e.step(kQpc0 + frame_t * 10, flags, measured_scale, global_scale);
		if (edit) edit(frame_t, f, flags);
		if (!(f.flags & FRF_LEVEL_READY) && !take.menu_steps) f.steps = e.steps -= 2;		// no world, no steps
		const uint64_t hook_t = f.qpc > kQpc0 ? (f.qpc - kQpc0) / 10 : 0;
		if (take.follow_hook && hook_t > frame_t) {
			take.t = keep;
			while (take.t + kSecond <= hook_t) {
				take.t += kSecond;
				take.seal();
			}
			keep = take.t;
			take.t = hook_t;
		}
		if (!take.frame_t.empty() && take.t < take.frame_t.back()) take.t = take.frame_t.back();
		take.frame(f);
		take.t = keep;
		++n;
	}
	take.run_to(end);
}

// ---------------------------------------------------------------------------------------------
// Files and the verifier
// ---------------------------------------------------------------------------------------------

static std::wstring g_root;

static std::wstring folder(const std::wstring& name)
{
	const std::wstring d = g_root + L"\\" + name;
	CreateDirectoryW(d.c_str(), 0);
	return d;
}
static std::wstring write(const std::wstring& dir, const std::wstring& name, const Bytes& b)
{
	const std::wstring path = dir + L"\\" + name;
	FILE* f = 0;
	if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) {
		check(false, "cannot write a test file");
		return path;
	}
	if (!b.empty()) fwrite(b.data(), 1, b.size(), f);
	fclose(f);
	return path;
}
static void write_text(const std::wstring& dir, const std::wstring& name, const std::string& text)
{
	write(dir, name, Bytes(text.begin(), text.end()));
}

struct SOut : IVerifyOut
{
	std::vector<SVerifyLine> lines;
	std::string report;
	void Line(const SVerifyLine& l) override { lines.push_back(l); }
	void Report(const char* text) override { report = text; }
};

struct SRun
{
	int result = -1;
	std::string report;
	std::vector<SVerifyLine> lines;
	std::string all(const char* rule) const
	{
		std::string s;
		for (const SVerifyLine& l : lines)
			if (!rule || strcmp(l.rule, rule) == 0) s += std::string(l.rule) + "/" + num(l.result) + ": " + l.text + " | ";
		return s;
	}
	// Lines of one rule with one result.
	int count(const char* rule, int kind) const
	{
		int n = 0;
		for (const SVerifyLine& l : lines) n += strcmp(l.rule, rule) == 0 && l.result == kind;
		return n;
	}
	bool has(const char* rule, int kind, const std::string& part) const
	{
		for (const SVerifyLine& l : lines)
			if (strcmp(l.rule, rule) == 0 && l.result == kind && std::string(l.text).find(part) != std::string::npos)
				return true;
		return false;
	}
};

static const char* const kBanned[] = { "clean", "legit", "verified", "intact", "cheat", "cheater" };

static SRun verify_once(const std::wstring& path, const wchar_t* policy, const wchar_t* links)
{
	SOut out;
	SVerifyOptions o = { policy, links, 0, 0 };
	SRun r;
	r.result = VerifyFile(path.c_str(), o, out);
	r.report = out.report;
	r.lines = out.lines;
	return r;
}

// With less memory a rule may know less, but it finds nothing that it does not find with all of it, and it says so when a finding
// is not there any more.
static void check_less(const SRun& all, const SRun& less, const std::string& what)
{
	check(less.result == 0 && less.report.find("cannot be read\n") == std::string::npos, what + ": a report with little memory: " + less.report.substr(0, 300));
	for (const SVerifyLine& l : less.lines) {
		check(l.result != VR_FINDING || all.count(l.rule, VR_FINDING), what + ": a finding only with little memory: " + l.rule + " " + l.text);
		for (const char* listed : { "outside the recording", "other writer of the view angles" })
			check(!strstr(l.text, listed) || all.has(l.rule, l.result, listed), what + ": listed only with little memory: " + l.text);
	}
	for (const SVerifyLine& l : all.lines) {
		if (l.result != VR_FINDING || less.count(l.rule, VR_FINDING)) continue;
		bool told = false;
		for (const SVerifyLine& k : less.lines)
			told = told || (!strcmp(k.rule, l.rule) && k.result == VR_UNKNOWN && !all.has(k.rule, VR_UNKNOWN, k.text));
		check(told, what + ": a finding is gone with little memory, and nothing says so: " + l.rule + " " + l.text + ", got " + less.all(l.rule));
	}
}

static SRun verify(const std::wstring& path, const wchar_t* policy = 0, const wchar_t* links = 0)
{
	unsigned int before = 0, unused = 0;
	_controlfp_s(&before, 0, 0);
	_controlfp_s(&unused, _PC_24, _MCW_PC);
	const SRun a = verify_once(path, policy, links);
	_controlfp_s(&unused, _PC_53, _MCW_PC);
	const SRun b = verify_once(path, policy, links);
	_controlfp_s(&unused, before, _MCW_PC);
	bool same = a.result == b.result && a.report == b.report && a.lines.size() == b.lines.size();
	for (size_t i = 0; same && i < a.lines.size(); ++i)
		same = strcmp(a.lines[i].text, b.lines[i].text) == 0 && a.lines[i].result == b.lines[i].result;
	check(same, "the same report at 24 and 53 bits:\n" + a.report + "---\n" + b.report);
	check(a.result == 0, "verified to the end");
	std::string low = a.report;
	for (const SVerifyLine& l : a.lines) low += l.text;
	std::transform(low.begin(), low.end(), low.begin(), [](char c) { return char(tolower((unsigned char)c)); });
	for (const char* w : kBanned) check(low.find(w) == std::string::npos, std::string("banned word ") + w + " in " + low);
	const size_t memory = g_verify_memory;
	for (size_t kib : { 12, 40, 100, 250, 700 }) {
		g_verify_memory = kib << 10;
		check_less(a, verify_once(path, policy, links), num(kib) + " KiB");
	}
	g_verify_memory = memory;
	return a;
}

// One result of one rule: exactly that kind of line appears and the text holds 'part'.
static void expect(const SRun& r, const char* rule, int result, const std::string& part, const std::string& what)
{
	check(r.has(rule, result, part), what + ": want " + rule + "/" + num(result) + " '" + part + "', got " + r.all(rule));
}
static void expect_no(const SRun& r, const char* rule, int result, const std::string& what)
{
	check(r.count(rule, result) == 0, what + ": no " + rule + "/" + num(result) + ", got " + r.all(rule));
}

static void expect_no_part(const SRun& r, const char* rule, const std::string& part, const std::string& what)
{
	check(!r.has(rule, VR_FINDING, part), what + ": no '" + part + "', got " + r.all(rule));
}

// ---------------------------------------------------------------------------------------------
// X1
// ---------------------------------------------------------------------------------------------

static void test_x1()
{
	const std::wstring d = folder(L"x1");
	{
		STake a;
		a.begin();
		a.run_to(300 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"honest.srdm", a.bytes()));
		expect(r, "X1", VR_PASS, "300 clock samples in 1 stretches", "X1 pass over 5 minutes");
		expect_no(r, "X1", VR_FINDING, "X1 honest");
		expect_no(r, "X1", VR_UNKNOWN, "X1 honest");
	}
	{
		STake a;
		a.begin();
		a.run_to(2 * kSecond);
		const SRun r = verify(write(d, L"short.srdm", a.bytes()));
		expect(r, "X1", VR_UNKNOWN, "2 clock samples, too few", "X1 unknown with two seals");
	}
	{
		// QPC hooked to run 1.5 times as fast as real time: every other clock disagrees with it.
		STake a;
		a.clocks.qpc_hooked = true;
		a.clocks.real = [](uint64_t t) { return t * 2 / 3; };
		a.begin();
		a.run_to(120 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"speed.srdm", a.bytes()));
		expect(r, "X1", VR_FINDING, "against QPC: slope off by", "X1 finding: QPC runs fast");
		expect_no(r, "X1", VR_PASS, "X1 speed hack");
	}
	{
		// A hook that runs QPC fast for a minute and slow for the next: the whole take's slope is 1, two windows' are not.
		STake a;
		a.clocks.qpc_hooked = true;
		a.clocks.real = [](uint64_t t) {
			if (t < 120 * kSecond) return t;
			if (t < 180 * kSecond) return 120 * kSecond + (t - 120 * kSecond) * 9 / 10;
			if (t < 240 * kSecond) return 174 * kSecond + (t - 180 * kSecond) * 11 / 10;
			return t;
		};
		a.begin();
		a.run_to(600 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"window.srdm", a.bytes()));
		expect(r, "X1", VR_FINDING, "slope changes by", "X1 finding: a hook for two minutes");
	}
	{
		// The tick count jumps by 200 ms once.
		STake a;
		a.clocks.tick_jump_at = 50 * kSecond;
		a.begin();
		a.run_to(100 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"jump.srdm", a.bytes()));
		expect(r, "X1", VR_FINDING, "tick count", "X1 finding: tick count jumps");
	}
	{
		// One seal's tick count 100 ms ahead, in the middle of a window: only its residual shows it.
		STake a;
		a.clocks.tick_spike_at = 150 * kSecond;
		a.begin();
		a.run_to(300 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"spike.srdm", a.bytes()));
		expect(r, "X1", VR_FINDING, "tick count against QPC: off its line by 10", "X1 finding: residual");
	}
	{
		// The PC slept for 30 s; the recorder wrote SLEEPGAP. Odd, honest: no finding.
		STake a;
		a.clocks.sleep_at = 40 * kSecond;
		a.clocks.sleep_us = 30 * kSecond;
		a.begin();
		a.run_to(39 * kSecond);
		a.t = 70 * kSecond;
		SEvtSleepGap g = { 30 * kSecond };
		a.ev(EVT_SLEEPGAP, g);
		a.seal(SEF_LOADING);	// X16 would see a gap otherwise; this test is about the clocks
		a.run_to(130 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"sleep.srdm", a.bytes()));
		expect(r, "X1", VR_PASS, "in 2 stretches", "X1: a sleep with its SLEEPGAP is no finding");
		expect_no(r, "X1", VR_FINDING, "X1 sleep");

		// The same without the record: the unbiased time does not count the sleep.
		STake b;
		b.clocks = a.clocks;
		b.begin();
		b.run_to(39 * kSecond);
		b.t = 70 * kSecond;
		b.seal(SEF_LOADING);
		b.run_to(130 * kSecond);
		b.finish();
		const SRun s = verify(write(d, L"sleep_unmarked.srdm", b.bytes()));
		expect(s, "X1", VR_FINDING, "unbiased interrupt time", "X1 finding: a sleep without SLEEPGAP");
	}
	{
		// The user sets the system clock: an anchor only, unknown.
		STake a;
		a.clocks.system_step_at = 30 * kSecond;
		a.begin();
		a.run_to(90 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"systime.srdm", a.bytes()));
		expect(r, "X1", VR_UNKNOWN, "system time steps or drifts against QPC", "X1 unknown: system time set");
		expect(r, "X1", VR_PASS, "clock pairs agree", "X1: the pairs still agree");
		expect_no(r, "X1", VR_FINDING, "X1 system time");
	}
	{
		// Wine: the shared page is emulated; its interrupt time is off, but only unknown.
		STake a;
		SHeadOptions o;
		o.wine = "8.0";
		a.clocks.wine_page_off = true;
		a.begin(o);
		a.run_to(60 * kSecond);
		// Pre-empted samples with nonsense clocks are left out.
		a.t += 500000;
		a.clocks.qpc_hooked = true;
		a.clocks.real = [](uint64_t t) { return t / 2; };
		a.seal(SEF_PREEMPTED);
		a.clocks.qpc_hooked = false;
		a.run_to(90 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"wine.srdm", a.bytes()));
		expect(r, "X1", VR_UNKNOWN, "shared-page clocks under Wine", "X1 unknown under Wine");
		expect(r, "X1", VR_PASS, "1 pre-empted left out", "X1: the pre-empted sample is left out");
		expect_no(r, "X1", VR_FINDING, "X1 Wine");
	}
}

// ---------------------------------------------------------------------------------------------
// X2
// ---------------------------------------------------------------------------------------------

static void test_x2()
{
	const std::wstring d = folder(L"x2");
	{
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 50 * kSecond, 144);
		play(a, e, 60 * kSecond, 8);	// frames of 125 ms: the engine's limit of 0.1 s holds fTimeDelta
		a.finish();
		const SRun r = verify(write(d, L"honest.srdm", a.bytes()));
		expect(r, "X2", VR_PASS, "frames and 0 timer events agree with QPC", "X2 pass at 144 fps");
		expect_no(r, "X2", VR_FINDING, "X2 honest");
	}
	{
		STake a;
		a.begin();
		a.run_to(5 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"none.srdm", a.bytes()));
		expect(r, "X2", VR_UNKNOWN, "no frame records", "X2 unknown without frames");
	}
	{
		STake a;
		a.begin();
		SEngine e;
		e.records = &a;
		e.pause(kQpc0 + 20, true);
		play(a, e, 10 * kSecond, 60, [](uint64_t, SFrameRec&, uint32_t& flags) { flags = FRF_PAUSED; });
		a.finish();
		const SRun r = verify(write(d, L"paused.srdm", a.bytes()));
		expect(r, "X2", VR_UNKNOWN, "frames, none compared: " + num(e.frame) + " paused", "X2 unknown: all paused");
	}
	{
		// A pause from 20 s to 25 s: the first frame behind it has a measured value from the paused timer. Honest.
		STake a;
		a.begin();
		SEngine e;
		e.records = &a;
		play(a, e, 20 * kSecond, 100);
		e.pause(e.qpc + 5000 * 10, true);		// 5 ms into the frame
		play(a, e, 25 * kSecond, 100, [](uint64_t, SFrameRec&, uint32_t& flags) { flags = FRF_PAUSED; });
		e.pause(e.qpc + 2000 * 10, false);
		play(a, e, 40 * kSecond, 100);
		a.finish();
		// With no failing frame allowed at all: the exempt frame behind the pause must not count.
		const std::wstring strict = folder(L"x2_strict");
		write_text(strict, L"limits.txt", "x2_window_share 0\n");
		const SRun r = verify(write(d, L"unpause.srdm", a.bytes()), strict.c_str());
		expect(r, "X2", VR_PASS, "agree with QPC", "X2: the frame after a pause is no finding");
		expect_no(r, "X2", VR_FINDING, "X2 unpause");
	}
	// No failing frame allowed at all: what one frame lacks must show.
	const std::wstring none = folder(L"x2_none");
	write_text(none, L"limits.txt", "x2_window_share 0\nx2_window_frames 1\n");
	for (int how = 0; how < 9; ++how) {
		// Playtest w2-p35-laned-r2 G1: the box of a level change is answered in the frame that shows it. The timers stand for
		// 43 ms between two frames, and neither of them has the flag "paused". Honest with the two PAUSE records (0); without
		// them (1), with a pause of the sound alone (2), with the pause one frame earlier (3) or with two records that are 1 ms
		// apart (4) the time is missing. Without the "off" the game runs while the records say that it is paused (5), and an "off" alone
		// changes nothing, so the time is missing too (6). Records that repeat the state before them change nothing (7). A pause that the
		// timers did not make (8): they run ahead by its time.
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 5400000, 60);
		const uint64_t last = (e.qpc - kQpc0) / 10, keep = a.t;
		const auto record = [&](uint64_t at, bool on) {
			const SEvtPause p = { on, how != 2, true, 0 };
			a.t = how == 3 ? at - 60000 : how == 4 && !on ? at - 42300 : at;
			if (how != 1 && how != (on ? 6 : 5)) a.ev(EVT_PAUSE, p);
		};
		const auto pause = [&](uint64_t at, bool on) {
			if (how != 8) e.pause(kQpc0 + at * 10, on);
			record(at, on);
			if (how == 7) record(at + 5000, on);
		};
		pause(last + 2000, true);
		pause(last + 45300, false);
		a.t = last + 105300;
		a.frame(e.step(kQpc0 + a.t * 10, 0));
		a.t = keep;
		play(a, e, 6 * kSecond, 60);
		a.finish();
		const SRun r = verify(write(d, L"short_pause.srdm", a.bytes()));
		if (how == 5) {
			expect(r, "X2", VR_FINDING, "1 times frames are not marked as paused while the game is paused by its records, first at 00:00:05.4", "X2 finding: a pause without its end");
			check(r.count("X2", VR_FINDING) == 1, "X2: a pause without its end, no other line: " + r.all("X2"));
		} else if (how == 8 || how == 6 || (how >= 1 && how <= 4)) {
			// One frame that is off by so much can be a late hook at the end of the take: listed, and a finding where no frame may fail.
			expect(r, "X2", VR_LISTED, how == 8 ? "up to 43 ms ahead of it" : "ms behind it", "X2 listed: 43 ms, " + num(how));
			expect(verify(write(d, L"short_pause.srdm", a.bytes()), none.c_str()), "X2", VR_FINDING, "frame times disagree in 1 windows", "X2 finding: 43 ms, " + num(how));
		} else {
			// The first frame has none before it.
			const uint32_t checked = e.frame - 1;
			expect(r, "X2", VR_PASS, num(checked) + " of " + num(e.frame) + " frames and 0 timer events agree",
				"X2 pass: a pause inside one frame, " + num(how));
			expect_no(r, "X2", VR_FINDING, "X2 short pause, " + num(how));
			expect_no(verify(write(d, L"short_pause.srdm", a.bytes()), none.c_str()), "X2", VR_FINDING, "X2 short pause, strict, " + num(how));
		}
	}
	for (uint64_t lacks : { 0, 5000 }) {
		// Ten such pauses in one window, two in every fifth frame. With 5 ms less in each "off" record, time is missing.
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 2 * kSecond, 60);
		for (int i = 0; i < 5; ++i) {
			uint64_t last = (e.qpc - kQpc0) / 10;
			const uint64_t keep = a.t;
			for (int k = 0; k < 2; ++k) {
				for (bool on : { true, false }) {
					const uint64_t at = last + 1000 + k * 20000 + (on ? 0 : 16000);
					e.pause(kQpc0 + at * 10, on);
					const SEvtPause p = { on, true, true, 0 };
					a.t = at - (on ? 0 : lacks);
					a.ev(EVT_PAUSE, p);
				}
			}
			a.t = last + 50000;
			a.frame(e.step(kQpc0 + a.t * 10, 0));
			a.t = keep;
			play(a, e, last + 150000, 60);
		}
		play(a, e, 9 * kSecond, 60);
		a.finish();
		const SRun r = verify(write(d, L"short_pauses.srdm", a.bytes()));
		if (lacks) expect(r, "X2", VR_FINDING, "the frame time is off QPC in 1 windows of 10 s, first at 00:00:00.0 by -50 ms", "X2 finding: pauses longer than their records");
		else {
			expect(r, "X2", VR_PASS, num(e.frame - 1) + " of " + num(e.frame) + " frames", "X2 pass: ten pauses inside frames");
			expect_no(verify(write(d, L"short_pauses.srdm", a.bytes()), none.c_str()), "X2", VR_FINDING, "X2 ten pauses, strict");
		}
	}
	{
		// A hook on the device timer: the measured value is 1.3 times the QPC stretch.
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 30 * kSecond, 144, nullptr, 1.3f);
		a.finish();
		const SRun r = verify(write(d, L"measured.srdm", a.bytes()));
		expect(r, "X2", VR_FINDING, "frame times disagree in", "X2 finding: windows");
		expect(r, "X2", VR_FINDING, "the mean frame time is", "X2 finding: mean ratio");
	}
	{
		// fTimeDelta edited in memory in every frame from 10 s on: (a) fails, (b) holds.
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 30 * kSecond, 144, [](uint64_t t, SFrameRec& f, uint32_t&) {
			if (t >= 10 * kSecond && f.qpc) {
				float v;
				memcpy(&v, &f.ftime_delta, 4);
				v *= 0.5f;
				memcpy(&f.ftime_delta, &v, 4);
			}
		});
		a.finish();
		const SRun r = verify(write(d, L"filter.srdm", a.bytes()));
		expect(r, "X2", VR_FINDING, "first at 00:00:10.0", "X2 finding: (a)");
		expect_no(r, "X2", VR_PASS, "X2 (a)");
	}
	{
		// Playtest w2-p35-laned-r1 F2: 46 fps, and Windows takes the processor away between the engine's timer and the hook
		// three times in ten seconds. Each time that frame and the next one are off by as much, in both directions.
		const auto late = [&](const wchar_t* name, uint32_t every, uint32_t us, uint64_t until) {
			STake a;
			a.begin();
			SEngine e;
			play(a, e, until, 46, [every, us](uint64_t, SFrameRec& f, uint32_t&) {
				if (f.qpc && f.frame % every == 0) f.qpc += uint64_t(us) * 10;
			});
			a.finish();
			return verify(write(d, name, a.bytes()));
		};
		SRun r = late(L"late.srdm", 130, 90, 30 * kSecond);
		expect(r, "X2", VR_PASS, "agree with QPC", "X2 pass: a late hook, made up by the next frame");
		expect_no(r, "X2", VR_FINDING, "X2 late hook");
		// Pairs that are off by more than any wait of the hook are no such pairs.
		r = late(L"late_far.srdm", 10, 45000, 30 * kSecond);
		expect(r, "X2", VR_FINDING, "frame times disagree in 3 windows", "X2 finding: pairs that are off by 45 ms");
	}
	for (uint32_t bad : { 2u, 3u }) {
		// Single frames whose filtered time is wrong, in the short last window of a take.
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 11 * kSecond, 46, [bad, &e](uint64_t t, SFrameRec& f, uint32_t&) {
			if (!f.qpc || t < 10 * kSecond || f.frame % 10 || t > 10 * kSecond + bad * 10 * 23000) return;
			float v;
			memcpy(&v, &f.ftime_delta, 4);
			v += 0.0001f;
			e.ftime_delta = v;	// the filter carries a tenth of it into the next frame, as in the game
			memcpy(&f.ftime_delta, &v, 4);
		});
		a.finish();
		const SRun r = verify(write(d, L"few.srdm", a.bytes()));
		check(r.count("X2", VR_FINDING) == (bad < 3 ? 0 : 1), "X2: " + num(bad) + " edited frames in a short window: " + r.all("X2"));
	}
	{
		// dwTimeGlobal at 0.8 of real time: (c).
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 20 * kSecond, 60, nullptr, 1, 0.8);
		a.finish();
		const SRun r = verify(write(d, L"global.srdm", a.bytes()));
		expect(r, "X2", VR_FINDING, "frame times disagree in", "X2 finding: (c)");
	}
	{
		// TIMER events: one honest at a frame, one honest 8 ms after the frame (RTA of that frame), one 50 ms off.
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 5 * kSecond, 60);
		auto timer = [&](uint64_t at, uint64_t rta_us, uint8_t kind) {
			const uint64_t keep = a.t;
			a.t = at;
			SEvtTimer tm = {};
			tm.kind = kind;
			tm.tf.state = TFS_RUNNING;
			tm.tf.zero_qpc = kQpc0 + 1 * kSecond * 10;
			tm.tf.rta_ticks = rta_us * 10;
			a.ev(EVT_TIMER, tm);
			a.t = keep;
		};
		const uint64_t last_frame = (e.qpc - kQpc0) / 10;
		timer(last_frame, last_frame - kSecond, TIMER_SPLIT);				// honest
		timer(last_frame + 8000, last_frame - kSecond, TIMER_SPLIT);		// honest: RTA of the last frame
		a.t = 5 * kSecond;
		play(a, e, 8 * kSecond, 60);
		const SRun r0 = [&] {
			STake b = a;
			b.finish();
			return verify(write(d, L"timer_ok.srdm", b.bytes()));
		}();
		expect(r0, "X2", VR_PASS, "and 2 timer events agree", "X2 pass: two honest timer events");
		const uint64_t lf = (e.qpc - kQpc0) / 10;
		timer(lf, lf - kSecond + 300000, TIMER_SPLIT);	// RTA 0.3 s ahead of QPC
		play(a, e, 10 * kSecond, 60);
		a.finish();
		const SRun r = verify(write(d, L"timer_off.srdm", a.bytes()));
		expect(r, "X2", VR_FINDING, "timer RTA is off QPC by 0.3 s in 1 of 3 events", "X2 finding: (d)");
	}
	{
		// The events of a timer frame come before the frame credits its stretch. A load of 4 s starts the run, one of 5 s
		// ends in the split of a level change, the finish lies in an ordinary frame. A timer frame runs 1 us behind
		// its F, its events 2 us. As recorded in fx_loads of playtest w1-p17 and in the takes of w2-lanec-r2.
		STake a;
		a.begin();
		SEngine e;
		const auto last = [&] { return (e.qpc - kQpc0) / 10; };
		const auto timer = [](STake& to, uint64_t at, uint8_t kind, uint64_t zero, uint64_t rta_us) {
			const uint64_t keep = to.t;
			to.t = at;
			SEvtTimer tm = {};
			tm.kind = kind;
			tm.tf.state = kind == TIMER_FINISH ? TFS_FINISHED : TFS_RUNNING;
			tm.tf.zero_qpc = kQpc0 + zero * 10;
			tm.tf.rta_ticks = rta_us * 10;
			to.ev(EVT_TIMER, tm);
			to.t = keep;
		};
		const auto after_load = [&](uint64_t at) {		// no frame up to 'at', then one
			a.run_to(at / kSecond * kSecond);
			a.t = at;
			a.frame(e.step(kQpc0 + at * 10, 0));
			a.t = at / kSecond * kSecond;
		};
		play(a, e, 2 * kSecond, 60);
		const uint64_t zero = last() + 1;				// the last timer frame before the load
		after_load(6 * kSecond + 100000);
		timer(a, last() + 2, TIMER_START, zero, 0);
		play(a, e, 9 * kSecond, 60);
		const auto ended = [&](const wchar_t* name, uint8_t kind, uint64_t z, uint64_t rta_us) {
			STake b = a;
			timer(b, last() + 2, kind, z, rta_us);
			b.run_to(b.t + kSecond);
			b.finish();
			return verify(write(d, name, b.bytes()));
		};
		expect(ended(L"load_reset.srdm", TIMER_RESET, zero, last() + 1 - zero), "X2", VR_PASS, "and 2 timer events agree",
			"X2 pass: a run that a load starts, reset later");
		// The fact before the fix: the zero at the start frame itself, the load credited.
		expect(ended(L"load_zero.srdm", TIMER_RESET, 6 * kSecond + 100001, last() + 1 - zero), "X2", VR_FINDING,
			"timer RTA is off QPC by 4.1 s in 1 of 2 events", "X2 finding: the zero without the credited load");

		const uint64_t before = last();
		after_load(14 * kSecond + 200000);
		// A reset is no event of the timer frame: it may not lag by the load.
		expect(ended(L"load_short.srdm", TIMER_RESET, zero, before + 1 - zero), "X2", VR_FINDING, "in 1 of 2 events",
			"X2 finding: a reset whose RTA lacks a load");
		expect(ended(L"split_short.srdm", TIMER_SPLIT, zero, before + 1 - zero - 310000), "X2", VR_FINDING,
			"timer RTA is off QPC by 0.3 s in 1 of 2 events", "X2 finding: a split that lags by more than its frame");
		timer(a, last() + 2, TIMER_SPLIT, zero, before + 1 - zero);
		play(a, e, 16 * kSecond, 60);
		const uint64_t before_finish = last();
		play(a, e, before_finish + 18000, 60);			// one frame more
		check(last() > before_finish, "X2 finish: a frame more");
		expect(ended(L"load_finish.srdm", TIMER_FINISH, zero, before_finish + 1 - zero), "X2", VR_PASS,
			"and 3 timer events agree", "X2 pass: start, split and finish inside the timer frame");
	}
	{
		// The take begins in the frame before the start: its last timer frame is not in the take, nothing to compare.
		STake a;
		a.begin();
		SEngine e;
		a.t = 5000;
		a.frame(e.step(kQpc0 + 5000 * 10, 0));
		a.t = 5002;
		SEvtTimer tm = {};
		tm.kind = TIMER_START;
		tm.tf.state = TFS_RUNNING;
		tm.tf.zero_qpc = kQpc0 - 60000;
		a.ev(EVT_TIMER, tm);
		a.t = 0;
		play(a, e, 5 * kSecond, 60);
		a.finish();
		const SRun r = verify(write(d, L"timer_first.srdm", a.bytes()));
		expect(r, "X2", VR_PASS, "and 0 timer events agree", "X2: a start without the frame before it is not compared");
	}
}

// How late the hook is, in us, in the frames of a row; the others are on time. From one frame to the next it makes up for less than a
// frame takes: the hooks stay in order.
static std::function<void(uint64_t, SFrameRec&, uint32_t&)> late_hook(const std::vector<uint32_t>& us, uint32_t every, uint32_t from = 30)
{
	return [us, every, from](uint64_t, SFrameRec& f, uint32_t&) {
		if (f.qpc && f.frame >= from && (f.frame - from) % every < us.size()) f.qpc += uint64_t(us[(f.frame - from) % every]) * 10;
	};
}

// Playtest R3d-rest-r1 F1: a full PC, and the hook is late in several frames in a row, each time by another time.
static void test_x2_stretch()
{
	const std::wstring d = folder(L"x2_stretch");
	const std::wstring none = folder(L"x2_stretch_none");
	write_text(none, L"limits.txt", "x2_window_share 0\nx2_window_frames 1\n");
	const auto take = [&](const std::function<void(uint64_t, SFrameRec&, uint32_t&)>& edit, const wchar_t* policy = 0) {
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 30 * kSecond, 144, edit);
		a.finish();
		return verify(write(d, L"stretch.srdm", a.bytes()), policy);
	};
	const std::vector<uint32_t> three = { 90, 400, 150 }, slice = { 200, 15000, 11000, 30000, 24000, 18000, 12000, 6000 }, longest(15, 500), longer(16, 500);
	for (const wchar_t* policy : { (const wchar_t*)0, none.c_str() }) {
		const std::string with = policy ? ", no failing frame allowed" : "";
		expect_no(take(late_hook(three, 60), policy), "X2", VR_FINDING, "X2 stretch: three late frames in a row" + with);
		expect_no(take(late_hook(slice, 60), policy), "X2", VR_FINDING, "X2 stretch: 4 to 30 ms, dwTimeGlobal is off too" + with);
		expect_no(take(late_hook(longest, 60), policy), "X2", VR_FINDING, "X2 stretch: 16 frames" + with);
	}
	// A step that nothing makes up for counts once: the late frames behind it still belong together.
	const auto step = [&](uint32_t every) {
		return [&, every](uint64_t t, SFrameRec& f, uint32_t& flags) {
			if (f.qpc) f.qpc += uint64_t((f.frame + every - 25) / every) * 1200;
			late_hook(three, 60)(t, f, flags);
		};
	};
	expect_no(take(step(900)), "X2", VR_FINDING, "X2 stretch: one step in 6 s, late frames behind it");
	expect(take(step(60)), "X2", VR_FINDING, "frame times disagree in 3 windows of 10 s, first at 00:00:00.0 (16 of 1000 frames)", "X2 stretch: a step in every 60th frame");
	// 17 frames: the first and the last of them fail alone, and both count.
	expect(take(late_hook(longer, 60)), "X2", VR_FINDING, "frame times disagree in 3 windows", "X2 stretch: 17 frames");
	// Time that never comes back: the device timer lacks 0.3 ms in every twentieth frame.
	const auto lost = [](uint64_t, SFrameRec& f, uint32_t&) { if (f.qpc) f.qpc += uint64_t(f.frame / 20) * 3000; };
	expect(take(lost), "X2", VR_FINDING, "frame times disagree in 3 windows", "X2 stretch: time that is lost");
	// A frame that is not checked ends a stretch: nobody knows what it made up for.
	const auto broken = [&](uint32_t exempt) {
		return take([&, exempt](uint64_t t, SFrameRec& f, uint32_t& flags) {
			static uint32_t frame;
			if (!f.qpc) flags = exempt && (frame + 1) % 60 == exempt ? uint32_t(FRF_PRECACHE) : 0;
			else frame = f.frame;
			late_hook(three, 60)(t, f, flags);
		}, none.c_str());
	};
	expect_no(broken(0), "X2", VR_FINDING, "X2 stretch: not broken");
	expect(broken(31), "X2", VR_FINDING, "frame times disagree in 3 windows", "X2 stretch: broken by a frame that is not checked");
	{
		// A stretch across the border of two windows, three frames on each side. When it agrees, it counts in neither of them; when it does
		// not, in both.
		for (int agrees = 0; agrees < 2; ++agrees) {
			uint32_t first = 0;
			const SRun r = take([&](uint64_t t, SFrameRec& f, uint32_t&) {
				if (!f.qpc) return;
				if (!first && t >= 10 * kSecond) first = f.frame;
				if (!first && t >= 10 * kSecond - 3 * 7200) f.qpc += (f.frame % 2 ? 4000 : 9000);
				if (first && f.frame - first < 2) f.qpc += f.frame % 2 ? 4000 : 9000;
				if (first && f.frame - first >= 2 && !agrees) f.qpc += 20000;
			}, none.c_str());
			if (agrees) expect_no(r, "X2", VR_FINDING, "X2 stretch: across two windows");
			else expect(r, "X2", VR_FINDING, "frame times disagree in 2 windows of 10 s, first at 00:00:00.0", "X2 stretch: across two windows, time is lost");
		}
	}
}

// Clocks at another speed, in the device timer alone: which of them X2 tells, in windows ('w') or by the mean of the take ('m').
// A row for every rate of the frames, a column for every speed.
static void test_x2_speeds()
{
	const std::wstring d = folder(L"x2_speeds"), shipped = folder(L"x2_speeds_policy");
	write_text(shipped, L"limits.txt", "x2_mean_ratio 0.002\n");
	static const uint32_t rates[] = { 60, 144, 300, 1000 };
	static const double speeds[] = { 0.005, 0.01, 0.02, 0.05 };
	static const struct { const char* what; const char* want[2]; } kinds[] = {
		{ "always", { "BBBB BBBB BBBB BBBB", "BBBB BBBB BBBB BBBB" } },
		{ "for 3 s", { "wwwB wwwB -wwB -wwB", "wwwB wwwB wwwB -wwB" } },
		{ "now and then", { "wBBB wBBB wBBB wBBB", "wBBB wBBB wBBB wBBB" } },
		{ "between two speeds", { "wBBB wBBB wBBB wBBB", "wBBB wBBB wBBB wBBB" } },
		{ "between too fast and too slow", { "wwww wwww -www --ww", "wwww wwww wwww --ww" } },
	};
	for (int kind = 0; kind < 5; ++kind) {
		for (int rough = 0; rough < 2; ++rough) {
			std::string got;
			for (uint32_t rate : rates) {
				if (!got.empty()) got += " ";
				for (double speed : speeds) {
					STake a;
					a.begin();
					SEngine e;
					float before = 0;
					play(a, e, 21 * kSecond, rate, [&](uint64_t t, SFrameRec& f, uint32_t&) {
						if (!f.qpc) return;
						const uint64_t part = t / 250000 % 2;
						double by = 1;
						if (kind == 0 || (kind == 1 && t >= 12 * kSecond && t < 15 * kSecond) || (kind == 2 && part)) by += speed;
						if (kind == 3) by += part ? speed : speed / 2;
						if (kind == 4) by += part ? speed : -speed;
						float v;
						memcpy(&v, &f.measured, 4);
						v = float(v * by);
						memcpy(&f.measured, &v, 4);
						v = 0.1f * before + 0.9f * v;
						if (v > .1f) v = .1f;
						memcpy(&f.ftime_delta, &v, 4);
						before = v;
						// An honest PC: some us in every frame, and now and then a hook that is late.
						if (rough) f.qpc += f.frame * 7919u % 101 + (f.frame % 397 == 0 ? 6000 : 0);
					});
					a.finish();
					const SRun r = verify(write(d, L"speed.srdm", a.bytes()), shipped.c_str());
					const bool frames = r.has("X2", VR_FINDING, "windows of 10 s"), mean = r.has("X2", VR_FINDING, "ppm off QPC time");
					got += frames ? (mean ? "B" : "w") : mean ? "m" : "-";
				}
			}
			check(got == kinds[kind].want[rough], std::string("X2 a clock at another speed, ") + kinds[kind].what + (rough ? ", rough: " : ": ") + got + ", want " + kinds[kind].want[rough]);
		}
	}
}

// The same with dwTimeGlobal alone, and with both timers. dwTimeGlobal counts whole milliseconds, so most frames of a wrong speed look right
// and the wrong ones come now and then: only their sum over a window shows a small one. Frame by frame, without stretches and sums, the
// rows were ---www ----ww ------ ------, ---www ------ ------ ------, BBBBBB BBBBBB mBBBBB mmmBBB and wwwBBB wwwBBB -wwBBB ---BBB.
static void test_x2_global_speeds()
{
	const std::wstring d = folder(L"x2_global_speeds"), shipped = folder(L"x2_global_speeds_policy");
	write_text(shipped, L"limits.txt", "x2_mean_ratio 0.002\n");
	static const uint32_t rates[] = { 60, 144, 300, 1000 };
	static const double speeds[] = { 0.005, -0.01, 0.01, 0.02, 0.03, 0.05 };
	static const struct { bool both, always; const char* want[2]; } kinds[] = {
		{ false, true, { "BBBBBB BBBBBB BBBBBB BBBBBB", "BBBBBB BBBBBB BBBBBB BBBBBB" } },
		{ false, false, { "-wwwwB -wwwwB -wwwwB -wwwwB", "-wwwwB -wwwwB -wwwwB -wwwwB" } },
		{ true, true, { "BBBBBB BBBBBB BBBBBB BBBBBB", "BBBBBB BBBBBB BBBBBB BBBBBB" } },
		{ true, false, { "wwwwwB wwwwwB -wwwwB -wwwwB", "wwwwwB wwwwwB wwwwwB -wwwwB" } },
	};
	for (const auto& kind : kinds) {
		for (int rough = 0; rough < 2; ++rough) {
			std::string got;
			for (uint32_t rate : rates) {
				if (!got.empty()) got += " ";
				for (double speed : speeds) {
					STake a;
					a.begin();
					SEngine e;
					float before = 0;
					double clock = 0;
					uint64_t last = kQpc0;
					play(a, e, 21 * kSecond, rate, [&](uint64_t t, SFrameRec& f, uint32_t&) {
						if (!f.qpc) return;
						const double by = kind.always || (t >= 12 * kSecond && t < 15 * kSecond) ? 1 + speed : 1;
						clock += double(f.qpc - last) / double(kFreq) * by;
						last = f.qpc;
						f.time_global = uint32_t(clock * 1000);
						if (kind.both) {
							float v;
							memcpy(&v, &f.measured, 4);
							v = float(v * by);
							memcpy(&f.measured, &v, 4);
							v = 0.1f * before + 0.9f * v;
							if (v > .1f) v = .1f;
							memcpy(&f.ftime_delta, &v, 4);
							before = v;
						}
						if (rough) f.qpc += f.frame * 7919u % 101 + (f.frame % 397 == 0 ? 6000 : 0);
					});
					a.finish();
					const SRun r = verify(write(d, L"speed.srdm", a.bytes()), shipped.c_str());
					const bool windows = r.has("X2", VR_FINDING, "windows of 10 s"), mean = r.has("X2", VR_FINDING, "ppm off QPC time");
					got += windows ? (mean ? "B" : "w") : mean ? "m" : "-";
				}
			}
			check(got == kind.want[rough], std::string("X2 ") + (kind.both ? "both timers" : "dwTimeGlobal") + " at another speed, " + (kind.always ? "always" : "for 3 s")
				+ (rough ? ", rough: " : ": ") + got + ", want " + kind.want[rough]);
		}
	}
}

static float bits_float(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
static uint32_t float_word(float v) { uint32_t w; memcpy(&w, &v, 4); return w; }

// M of "X2 pass: N of M frames", 0 without a pass.
static uint32_t frames_in_pass(const SRun& r)
{
	for (const SVerifyLine& l : r.lines)
		if (!strcmp(l.rule, "X2") && l.result == VR_PASS && strstr(l.text, " of ")) return uint32_t(atoi(strstr(l.text, " of ") + 4));
	return 0;
}

// The measured value of a frame, and what the engine's filter makes of it.
static void measure(SFrameRec& f, SEngine& e, float before, float v)
{
	f.measured = float_word(v);
	v = 0.1f * before + 0.9f * v;
	if (v > .1f) v = .1f;
	e.ftime_delta = v;
	f.ftime_delta = float_word(v);
}

// Clocks that stay inside every tolerance of one frame.
static void test_x2_shaped()
{
	const std::wstring d = folder(L"x2_shaped"), shipped = folder(L"x2_shaped_policy");
	write_text(shipped, L"limits.txt", "x2_mean_ratio 0.002\n");
	const auto run = [&](uint32_t rate, uint64_t seconds, const std::function<void(uint64_t, SFrameRec&, SEngine&)>& edit) {
		STake a;
		a.begin();
		SEngine e;
		play(a, e, seconds * kSecond, rate, [&](uint64_t t, SFrameRec& f, uint32_t&) { if (f.qpc) edit(t, f, e); });
		a.finish();
		return verify(write(d, L"shaped.srdm", a.bytes()), shipped.c_str());
	};
	for (uint32_t rate : { 60u, 144u, 300u, 1000u }) {
		// fTimeDelta a little above what the filter gives, in every frame; the game goes on with it. Even 1 us shows.
		SRun r;
		for (float factor : { 1.0005f, 1.f }) {
			r = run(rate, 20, [factor](uint64_t, SFrameRec& f, SEngine& e) {
				e.ftime_delta = e.ftime_delta * factor + (factor > 1 ? 10e-6f : 1e-6f);
				f.ftime_delta = float_word(e.ftime_delta);
			});
			expect(r, "X2", VR_FINDING, "frame times disagree in 2 windows of 10 s, first at 00:00:00.0 (1000 of 1000 frames)", "X2 shaped: the filter, " + num(rate));
		}
		// dwTimeGlobal goes on by the most whole milliseconds that one frame may.
		uint32_t clock = 0;
		uint64_t last = kQpc0;
		r = run(rate, 20, [&](uint64_t, SFrameRec& f, SEngine&) {
			const double ms = double(f.qpc - last) / double(kFreq) * 1000;
			last = f.qpc;
			clock += uint32_t(ms + 1.019);
			f.time_global = clock;
		});
		expect(r, "X2", VR_FINDING, "dwTimeGlobal is off QPC in 2 windows of 10 s, first at 00:00:00.0 by ", "X2 shaped: whole milliseconds, " + num(rate));
		expect(r, "X2", VR_FINDING, "dwTimeGlobal is ", "X2 shaped: whole milliseconds, mean, " + num(rate));
	}
	// A device timer that is 0.6 % fast or slow within the tolerance of a frame, and one frame that hides it.
	for (int hide = 0; hide < 4; ++hide) {
		float before = 0;
		const SRun r = run(1000, 40, [&](uint64_t, SFrameRec& f, SEngine& e) {
			float v = bits_float(f.measured) * (hide == 2 ? 0.994f : 1.006f);
			if (f.frame == 5000 && hide) v = hide == 1 ? -0.12f : hide == 2 ? 0.12f : std::numeric_limits<float>::quiet_NaN();
			measure(f, e, before, v);
			before = hide == 3 && f.frame == 5000 ? 0.001f : e.ftime_delta;
			e.ftime_delta = before;
		});
		const std::string what = "X2 shaped: a mean of 0.6 %, hidden " + num(hide);
		expect(r, "X2", VR_FINDING, hide == 2 ? "the mean frame time is -" : "the mean frame time is ", what);
		if (hide == 3) expect(r, "X2", VR_FINDING, "the frame time of 1 frames is no number, first at 00:00:05.", what);
		else check(!r.has("X2", VR_FINDING, "no number"), what + ": " + r.all("X2"));
	}
	{
		// Frames with too much in a row, too few for a finding: not among those that agree, and named. What they win together is a finding,
		// unless it could be one late hook.
		for (float much : { 0.06f, 0.012f }) {
			float before = 0;
			const uint32_t many = much > 0.05f ? 3 : 2;
			const SRun r = run(144, 100, [&](uint64_t, SFrameRec& f, SEngine& e) {
				measure(f, e, before, bits_float(f.measured) + (f.frame >= 3000 && f.frame < 3000 + many ? much : 0.f));
				before = e.ftime_delta;
			});
			if (many == 3) {
				expect(r, "X2", VR_FINDING, "the frame time is off QPC in 1 windows of 10 s, first at 00:00:20.0 by 180 ms", "X2 burst");
				expect(r, "X2", VR_LISTED, "3 frames are off QPC; within a second a clock was up to 180 ms ahead of it, at 00:00:21.4", "X2 burst: listed");
				continue;
			}
			expect_no(r, "X2", VR_FINDING, "X2 burst, a small one");
			expect(r, "X2", VR_LISTED, "2 frames are off QPC; within a second a clock was up to 24 ms ahead of it, at 00:00:21.4", "X2 burst: a small one, listed");
			const uint32_t frames = frames_in_pass(r);
			expect(r, "X2", VR_PASS, num(frames - 3) + " of " + num(frames) + " frames", "X2 burst: the frames that agree");
		}
	}
	{
		// Seven frames with 5 us too much behind the filter: too few and too small for any line but the count.
		const SRun r = run(144, 100, [&](uint64_t, SFrameRec& f, SEngine& e) {
			if (f.frame % 2000 != 1999) return;
			e.ftime_delta += 5e-6f;
			f.ftime_delta = float_word(e.ftime_delta);
		});
		expect_no(r, "X2", VR_FINDING, "X2 shaped: seven frames of the filter");
		const uint32_t frames = frames_in_pass(r);
		expect(r, "X2", VR_PASS, num(frames - 1 - (frames + 1) / 2000) + " of " + num(frames) + " frames", "X2 shaped: frames of a wrong filter do not agree");
	}
	{
		// dwTimeGlobal goes back in one frame and is right again in the next one.
		const SRun r = run(144, 20, [](uint64_t, SFrameRec& f, SEngine&) { if (f.frame == 1000) f.time_global -= 12; });
		expect_no(r, "X2", VR_FINDING, "X2 shaped: dwTimeGlobal goes back");
		expect(r, "X2", VR_LISTED, "2 frames are off QPC; within a second a clock was up to 1", "X2 shaped: dwTimeGlobal goes back, listed");
		expect(r, "X2", VR_LISTED, " ms behind it, at 00:00:07.1", "X2 shaped: dwTimeGlobal goes back, listed");
	}
	{
		// dwTimeGlobal alone, 5 % fast and slow in turn: every sum stays small, and the rounding hides two frames of three. The others are told,
		// because the two timers disagree in them.
		double clock = 0;
		uint64_t last = kQpc0;
		const SRun r = run(60, 30, [&](uint64_t t, SFrameRec& f, SEngine&) {
			clock += double(f.qpc - last) / double(kFreq) * (t / 250000 % 2 ? 0.95 : 1.05);
			last = f.qpc;
			f.time_global = uint32_t(clock * 1000);
		});
		expect(r, "X2", VR_FINDING, "frame times disagree in 3 windows of 10 s, first at 00:00:00.0 (344 of 1000 frames)", "X2 shaped: dwTimeGlobal in turns");
		check(r.count("X2", VR_FINDING) == 1, "X2 shaped: dwTimeGlobal in turns, no other line: " + r.all("X2"));
	}
	{
		// A stretch that makes up for itself is no finding and is counted as well; small ones have no line.
		for (uint32_t late : { 20000u, 2000u }) {
			const SRun r = run(30, 30, [&](uint64_t, SFrameRec& f, SEngine&) { if (f.frame == 200) f.qpc += late * 10; });
			expect_no(r, "X2", VR_FINDING, "X2 stretch, counted");
			if (late > 10000) expect(r, "X2", VR_LISTED, "2 frames are off QPC; within a second a clock was up to 21 ms behind it, at 00:00:06.8", "X2 stretch: listed");
			else expect_no(r, "X2", VR_LISTED, "X2 stretch: a small one");
			const uint32_t frames = frames_in_pass(r);
			expect(r, "X2", VR_PASS, num(frames - 3) + " of " + num(frames) + " frames", "X2 stretch: the frames that agree");
		}
	}
}

// What the device timer wins in a window, and what a late hook may do at its border.
static void test_x2_windows()
{
	const std::wstring d = folder(L"x2_windows"), shipped = folder(L"x2_windows_policy");
	write_text(shipped, L"limits.txt", "x2_mean_ratio 0.002\n");
	const auto run = [&](uint32_t rate, uint64_t seconds, const std::function<void(uint64_t, SFrameRec&, SEngine&)>& edit, uint32_t* flags_of = nullptr) {
		STake a;
		a.begin();
		SEngine e;
		play(a, e, seconds * kSecond, rate, [&](uint64_t t, SFrameRec& f, uint32_t& flags) {
			if (f.qpc) edit(t, f, e);
			else if (flags_of) { flags = *flags_of; *flags_of = 0; }
		});
		a.finish();
		return verify(write(d, L"windows.srdm", a.bytes()), shipped.c_str());
	};
	static const struct { uint32_t rate; const char* text; } fast[] = {
		{ 60, "in 4 windows of 10 s, first at 00:00:00.0 by 21 ms" }, { 144, "in 4 windows of 10 s, first at 00:00:00.0 by " },
		{ 300, "in 4 windows of 10 s, first at 00:00:00.0 by " }, { 1000, "in 4 windows of 10 s, first at 00:00:00.0 by " } };
	for (const auto& x : fast) {
		// Inside the tolerance of a frame, fast for 20 s and then as much too slow: nothing is left at the end of the take.
		float before = 0;
		uint64_t last = kQpc0;
		SRun r = run(x.rate, 40, [&](uint64_t t, SFrameRec& f, SEngine& e) {
			const double dq = double(f.qpc - last) / double(kFreq);
			last = f.qpc;
			if (f.frame > 1) measure(f, e, before, float(t < 20 * kSecond ? dq * 1.00099 + 19.5e-6 : dq * 0.99901 - 19.5e-6));
			before = e.ftime_delta;
		});
		expect(r, "X2", VR_FINDING, std::string("the frame time is off QPC ") + x.text, "X2 windows: fast, then slow, " + num(x.rate));
		check(r.count("X2", VR_FINDING) == 1, "X2 windows: fast, then slow, no other line, " + num(x.rate) + ": " + r.all("X2"));
	}
	{
		// The same for a run behind a long honest part.
		float before = 0;
		const SRun r = run(144, 60, [&](uint64_t t, SFrameRec& f, SEngine& e) {
			measure(f, e, before, bits_float(f.measured) * (t < 40 * kSecond ? 1.f : 1.0034f));
			before = e.ftime_delta;
		});
		expect(r, "X2", VR_FINDING, "the frame time is off QPC in 2 windows of 10 s, first at 00:00:40.0 by 34 ms", "X2 windows: a run behind an honest part");
		check(r.count("X2", VR_FINDING) == 1, "X2 windows: a run behind an honest part, no other line: " + r.all("X2"));
	}
	for (uint32_t many : { 2u, 3u }) {
		// Frames with 9 ms too much, too far apart for the listed line. A window has nothing on top for them.
		float before = 0;
		const SRun r = run(144, 20, [&](uint64_t, SFrameRec& f, SEngine& e) {
			measure(f, e, before, bits_float(f.measured) + (f.frame % 300 == 100 && f.frame / 300 < many ? 0.009f : 0.f));
			before = e.ftime_delta;
		});
		expect_no(r, "X2", VR_LISTED, "X2 windows: small frames");
		if (many == 3) expect(r, "X2", VR_FINDING, "the frame time is off QPC in 1 windows of 10 s, first at 00:00:00.0 by 27 ms", "X2 windows: three small frames");
		else expect_no(r, "X2", VR_FINDING, "X2 windows: two small frames");
	}
	{
		// One frame that is off by more than a late hook may be: the room that it makes has a limit.
		float before = 0;
		const SRun r = run(100, 20, [&](uint64_t, SFrameRec& f, SEngine& e) {
			measure(f, e, before, bits_float(f.measured) + (f.frame == 200 ? 0.06f : 0.f));
			before = e.ftime_delta;
		});
		expect(r, "X2", VR_FINDING, "the frame time is off QPC in 1 windows of 10 s, first at 00:00:00.0 by 60 ms", "X2 windows: one frame of 60 ms");
	}
	{
		// A frame with 13 ms too much behind one with 6 ms too little: together below the listed line, alone above it.
		float before = 0;
		const SRun r = run(100, 20, [&](uint64_t, SFrameRec& f, SEngine& e) {
			measure(f, e, before, bits_float(f.measured) + (f.frame == 1000 ? -0.006f : f.frame == 1001 ? 0.013f : 0.f));
			before = e.ftime_delta;
		});
		expect(r, "X2", VR_LISTED, "2 frames are off QPC; within a second a clock was up to 13 ms ahead of it", "X2 windows: a large frame behind a small one");
	}
	for (int gap = 0; gap < 2; ++gap) {
		// A hook that is 45 ms late in the last frame of a window: the next one gives it back, or a frame that is not checked follows.
		uint32_t flags = 0;
		const SRun r = run(15, 30, [&](uint64_t t, SFrameRec& f, SEngine&) {
			if (t >= 10 * kSecond || t + 66000 < 10 * kSecond) return;
			f.qpc += 450000;
			if (gap) flags = FRF_TIMERS_DRIVEN;
		}, &flags);
		expect_no(r, "X2", VR_FINDING, "X2 windows: a late hook at the border, " + num(gap));
		expect(r, "X2", VR_LISTED, gap ? "1 frames are off QPC; within a second a clock was up to 4" : "2 frames are off QPC; within a second a clock was up to 4",
			"X2 windows: a late hook at the border, listed, " + num(gap));
		expect(r, "X2", VR_LISTED, " ms behind it, at 00:00:09.9", "X2 windows: a late hook at the border, when, " + num(gap));
	}
	for (uint32_t late : { 14200u, 45000u })
		for (uint32_t s : { 1u, 2u, 3u, 5u, 7u, 10u, 20u }) {
			// The same in the last frame of a short take.
			STake a;
			a.begin();
			SEngine e;
			play(a, e, s * kSecond, 60);
			const uint64_t keep = a.t;
			const uint64_t at = (e.qpc - kQpc0) / 10 + 16667;
			SFrameRec f = e.step(kQpc0 + at * 10, 0);
			f.qpc += uint64_t(late) * 10;
			a.t = at + late;
			a.frame(f);
			a.t = keep;
			a.run_to((s + 1) * kSecond);
			a.finish();
			expect_no(verify(write(d, L"end.srdm", a.bytes()), shipped.c_str()), "X2", VR_FINDING, "X2 windows: a late hook at the end of " + num(s) + " s, " + num(late));
		}
}

// The time that the game gets, when both timers and most frames are right: fTimeDelta alone is raised in too few frames for the share of a
// window, or the measured value pays for a fast fTimeDelta.
static void test_x2_game_time()
{
	const std::wstring d = folder(L"x2_game_time"), shipped = folder(L"x2_game_time_policy");
	write_text(shipped, L"limits.txt", "x2_mean_ratio 0.002\n");
	// edit(time, frame, stretch of QPC, fTimeDelta before) gives the fTimeDelta.
	const auto run = [&](uint32_t rate, uint64_t seconds, const std::function<float(uint64_t, SFrameRec&, double, float)>& edit) {
		STake a;
		a.begin();
		SEngine e;
		float before = 0;
		uint64_t last = kQpc0;
		play(a, e, seconds * kSecond, rate, [&](uint64_t t, SFrameRec& f, uint32_t&) {
			if (!f.qpc) return;
			if (f.frame > 1) e.ftime_delta = edit(t, f, double(f.qpc - last) / double(kFreq), before);
			f.ftime_delta = float_word(e.ftime_delta);
			before = e.ftime_delta;
			last = f.qpc;
		});
		a.finish();
		return verify(write(d, L"game_time.srdm", a.bytes()), shipped.c_str());
	};
	const auto filter = [](float before, double v) { const float r = 0.1f * before + 0.9f * float(v); return r > .1f ? .1f : r; };
	static const struct { uint32_t rate, every; float add; } raised[] = { { 60, 151, 0.0065f }, { 144, 151, 0.009f }, { 300, 101, 0.0029f },
		{ 1000, 101, 0.0008f }, { 60, 151, 0.08f }, { 144, 151, 0.09f }, { 300, 101, 0.09f }, { 1000, 1050, 0.0088f } };
	for (const auto& x : raised) {
		const SRun r = run(x.rate, 30, [&](uint64_t, SFrameRec& f, double, float before) {
			return filter(before, bits_float(f.measured)) + (f.frame % x.every == 0 ? x.add : 0.f);
		});
		const std::string what = "X2 game time: fTimeDelta raised, " + num(x.rate) + ", " + num(uint64_t(x.add * 1e6f)) + " us";
		expect(r, "X2", VR_FINDING, "the frame time is off QPC in 3 windows of 10 s, first at 00:00:00.0 by ", what);
		check(!r.has("X2", VR_FINDING, "frame times disagree"), what + ", too few frames: " + r.all("X2"));
		// One step of 9.8 ms (with what the filter hands on) in a second is below the listed line too.
		if (x.every == 1050) expect_no(r, "X2", VR_LISTED, what + ", nothing listed");
	}
	{
		// 18 ms and 21 ms in one window, in steps of 3 ms. The filter hands a tenth of each step on, so the game gets 20.0 and 23.3 ms.
		for (uint32_t steps : { 5u, 7u }) {
			const SRun r = run(144, 10, [&](uint64_t, SFrameRec& f, double, float before) {
				return filter(before, bits_float(f.measured)) + (f.frame % 200 == 100 && f.frame / 200 < steps ? 0.003f : 0.f);
			});
			if (steps == 7) expect(r, "X2", VR_FINDING, "the frame time is off QPC in 1 windows of 10 s, first at 00:00:00.0 by 23 ms", "X2 game time: with what the filter hands on");
			else expect_no(r, "X2", VR_FINDING, "X2 game time: below the limit");
		}
	}
	static const struct { uint32_t rate, paid; } fast[] = { { 144, 1 }, { 300, 2 }, { 1000, 6 } };
	for (const auto& x : fast) {
		// fTimeDelta fast inside the tolerance of (b), and a few frames whose measured value alone is 31.9 ms too small.
		uint64_t window = ~0ull;
		uint32_t in = 0;
		const SRun r = run(x.rate, 30, [&](uint64_t t, SFrameRec& f, double dq, float before) {
			if (t / (10 * kSecond) != window) { window = t / (10 * kSecond); in = 0; }
			const double v = dq * 1.00099 + 19.5e-6;
			const bool pays = in < x.paid && t % (10 * kSecond) > kSecond * (in + 1);
			in += pays;
			f.measured = float_word(float(pays ? dq - 0.0319 : v));
			return filter(before, v);
		});
		expect(r, "X2", VR_FINDING, "the frame time is off QPC in 3 windows of 10 s, first at 00:00:00.0 by ", "X2 game time: measured value pays, " + num(x.rate));
	}
	{
		// A slow fTimeDelta, and one measured value per window that is far too large: the filter cuts it off at 0.1 s, so the game does not get it.
		const SRun r = run(1000, 30, [&](uint64_t, SFrameRec& f, double dq, float before) {
			const double v = dq * 0.99901 - 19.5e-6 + (f.frame % 10000 == 5000 ? 0.3 : 0);
			f.measured = float_word(float(v));
			return filter(before, v);
		});
		expect(r, "X2", VR_FINDING, "the frame time is off QPC in 3 windows of 10 s, first at 00:00:00.0 by -", "X2 game time: a value that is cut off pays for nothing");
	}
	for (int sign : { 1, -1 }) {
		// Five seconds that lose and five that win: nothing is left at the end of any window, but a run needs only one half.
		const SRun r = run(300, 30, [&](uint64_t t, SFrameRec& f, double, float before) {
			const float v = filter(before, bits_float(f.measured));
			return f.frame % 151 ? v : v + (t / (5 * kSecond) % 2 ? sign : -sign) * 0.003f;
		});
		expect(r, "X2", VR_FINDING, "the frame time is off QPC in 3 windows of 10 s, first at 00:00:00.0 by ", "X2 game time: half a window, " + std::to_string(sign));
	}
	{
		// A hook that is 60 ms late in the middle of a window, and the next frame gives it back: listed only.
		// At 7 and at 10 frames/s the filter cuts one of the two frames off, or both. Four hooks of 30 ms leave nothing either.
		for (uint32_t rate : { 7u, 10u }) {
			const SRun four = run(rate, 60, [&](uint64_t, SFrameRec& f, double, float before) {
				if (f.frame % 12 == 5 && f.frame > 240 && f.frame < 288) f.qpc += 300000;
				return filter(before, bits_float(f.measured));
			});
			expect_no(four, "X2", VR_FINDING, "X2 game time: four late hooks, " + num(rate));
		}
		const SRun r = run(10, 30, [&](uint64_t, SFrameRec& f, double, float before) {
			if (f.frame == 150) f.qpc += 600000;
			return filter(before, bits_float(f.measured));
		});
		expect_no(r, "X2", VR_FINDING, "X2 game time: a hook that is 60 ms late");
		expect(r, "X2", VR_LISTED, "2 frames are off QPC", "X2 game time: a hook that is 60 ms late, listed");
	}
	{
		// Now and then a frame of 0.15 s, which the filter cuts off. Honest (0): nothing is off. fTimeDelta is raised by 20 ms in it (1). A
		// slow clock, and one measured value in each window that is far too large, in a long frame (2): the game does not get them, so they pay for little.
		for (int how = 0; how < 3; ++how) {
			STake a;
			a.begin();
			SEngine e;
			float before = 0;
			uint64_t last = kQpc0;
			const auto edit = [&](SFrameRec& f, bool is_long) {
				const double dq = double(f.qpc - last) / double(kFreq);
				last = f.qpc;
				if (how == 1 && is_long) e.ftime_delta += 0.02f;
				if (how == 2 && f.frame > 1) {
					const double v = dq * 0.99901 - 19.5e-6 + (is_long ? 0.3 : 0);
					f.measured = float_word(float(v));
					e.ftime_delta = filter(before, v);
				}
				f.ftime_delta = float_word(e.ftime_delta);
				before = e.ftime_delta;
			};
			const uint32_t apart = how == 2 ? 10 : 2;
			for (uint32_t s = apart; s <= 30; s += apart) {
				play(a, e, s * kSecond - 300000, 1000, [&](uint64_t, SFrameRec& f, uint32_t&) { if (f.qpc) edit(f, false); });
				const uint64_t keep = a.t;
				a.t = (e.qpc - kQpc0) / 10 + 150000;
				SFrameRec f = e.step(kQpc0 + a.t * 10, 0);
				edit(f, true);
				a.frame(f);
				a.t = keep;
			}
			a.finish();
			const SRun r = verify(write(d, L"long.srdm", a.bytes()), shipped.c_str());
			const std::string what = "X2 game time: long frames, " + num(how);
			if (how) expect(r, "X2", VR_FINDING, std::string("the frame time is off QPC in 3 windows of 10 s, first at 00:00:00.0 by ") + (how == 2 ? "-" : ""), what);
			else {
				expect_no(r, "X2", VR_FINDING, what);
				expect_no(r, "X2", VR_LISTED, what);
			}
		}
	}
}

// A frame time that the engine never gives, in frames that are compared with nothing else as well.
static void test_x2_outside()
{
	const std::wstring d = folder(L"x2_outside");
	const uint32_t none = 0;
	const struct { const char* name; float value; uint32_t flags; bool level, told; } all[] = {
		{ "a frame like any other", 0.2f, none, true, true }, { "in a pause", 5.f, FRF_PAUSED, true, true }, { "in the precache", 0.11f, FRF_PRECACHE, true, true },
		{ "without a level", 1.f, none, false, true }, { "behind a load, timers driven", 1000.f, FRF_TIMERS_DRIVEN, true, true }, { "below 0", -0.001f, FRF_PAUSED, true, true },
		{ "the next one above 0.1", nextafterf(0.1f, 1.f), FRF_PAUSED, true, true }, { "0.1 s", 0.1f, FRF_PAUSED, true, false }, { "0", 0.f, FRF_PAUSED, true, false },
		{ "a constant step", 0.2f, FRF_CONSTANT_FPS, true, false }, { "the driven branch", 0.2f, FRF_DRIVEN_BRANCH | FRF_TIMERS_DRIVEN, true, false },
	};
	for (int no_number = 0; no_number < 2; ++no_number)
	for (const auto& x : all) {
		STake a;
		a.begin();
		SEngine e;
		e.records = &a;
		play(a, e, 5 * kSecond, 60, [&](uint64_t, SFrameRec& f, uint32_t&) {
			if (f.frame == 149 && x.flags & FRF_PAUSED) e.pause(f.qpc + 100, true);
			if (f.frame < 150 || f.frame > 152) return;
			if (f.frame == 152 && x.flags & FRF_PAUSED) e.pause(f.qpc + 100, false);
			f.flags |= x.flags;
			if (!x.level) f.flags &= ~uint32_t(FRF_LEVEL_READY);
			if (x.flags & FRF_PAUSED) f.ftime_delta = 0;
			if (f.frame == 151) f.ftime_delta = no_number ? 0x7FC00000u : float_word(x.value);
		});
		a.finish();
		const SRun r = verify(write(d, L"outside.srdm", a.bytes()));
		const std::string what = std::string("X2 outside: ") + x.name + (no_number ? ", no number" : "");
		const bool own = (x.flags & (FRF_CONSTANT_FPS | FRF_DRIVEN_BRANCH)) != 0;
		if (x.flags & FRF_CONSTANT_FPS) {
			expect(r, "X2", VR_FINDING, "3 frames have the constant step of 20 ms", what);
			check(r.count("X2", VR_FINDING) == 1, what + ": " + r.all("X2"));
		} else if (!no_number && !x.told && x.value > 0 && (x.flags & FRF_PAUSED)) {
			expect(r, "X2", VR_FINDING, "the game ran on in 1 frames that are marked as paused, first at 00:00:02.5", what);
		} else if (no_number ? !own : x.told)
			expect(r, "X2", VR_FINDING, no_number ? "the frame time of 1 frames is no number, first at 00:00:02.5"
				: "the frame time of 1 frames is above 0.1 s or below 0, which the engine never gives, first at 00:00:02.5", what);
		else
			expect_no(r, "X2", VR_FINDING, what);
	}
}

// The ANCHOR of a block against the last F of the block before.
static void test_x2_anchor()
{
	const std::wstring d = folder(L"x2_anchor");
	for (int field = 0; field < 6; ++field) {
		STake a;
		a.begin();
		SEngine e;
		uint32_t blocks = 0;
		a.anchor_edit = [&](SFrameAnchor& b) {
			if (++blocks != 3) return;
			if (field == 1) b.qpc -= 10;
			if (field == 2) ++b.time_global;
			if (field == 3) --b.frame;
			if (field == 4) ++b.ftime_delta;
			if (field == 5) ++b.steps;
		};
		play(a, e, 5 * kSecond, 144);
		a.finish();
		const SRun r = verify(write(d, L"field.srdm", a.bytes()));
		const std::string what = "X2 anchor: field " + num(field);
		if (field) {
			expect(r, "X2", VR_FINDING, "1 blocks of frames do not go on from the last frame before them, first at 00:00:02.0", what);
			check(r.count("X2", VR_FINDING) == 1, what + ", and nothing is counted from it: " + r.all("X2"));
		} else {
			expect_no(r, "X2", VR_FINDING, what);
		}
	}
	{
		// The clocks of the game jump by 80 ms once a second, and the ANCHOR in front of that frame is as much too early.
		STake a;
		a.begin();
		SEngine e;
		uint64_t second = 0;
		a.anchor_edit = [](SFrameAnchor& b) { if (b.frame) b.qpc -= 800000; };
		play(a, e, 60 * kSecond, 144, [&](uint64_t t, SFrameRec& f, uint32_t&) {
			if (f.qpc || t / kSecond == second) return;
			second = t / kSecond;
			e.timer_start -= 800000;
			e.global_start -= 800000;
		});
		a.finish();
		const SRun r = verify(write(d, L"jumps.srdm", a.bytes()));
		expect(r, "X2", VR_FINDING, "59 blocks of frames do not go on", "X2 anchor: a clock that jumps");
		expect(r, "X2", VR_FINDING, "the frame time is off QPC in 6 windows of 10 s", "X2 anchor: a clock that jumps, its time");
	}
	{
		// A block that cannot be read: nobody knows the last F of it, and which numbers it had.
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 3 * kSecond, 144);
		SEngine keep = e;
		play(a, e, 3900000, 144);
		a.block_of(BT_DICT, a.dict);
		for (const SFrameRec& f : a.frames) Advance(a.frame_base, f);
		a.frames.clear();
		a.frame_t.clear();
		a.put(make_block(BT_FRAME, 0, a.seq(), a.t, 1, Bytes(100, 0xFF)));
		play(a, e, 10 * kSecond, 144);
		a.finish();
		const SRun r = verify(write(d, L"unread.srdm", a.bytes()));
		check(r.report.find("1 blocks cannot be read") != std::string::npos, "X2 anchor: a block that cannot be read: " + r.report);
		expect_no(r, "X2", VR_FINDING, "X2 anchor: behind a block that cannot be read");
	}
}

// A hook so late that the filter cuts the frame off that makes up for it. The game's thread is the one that waits, so the next frame begins behind it.
static void test_x2_late_long()
{
	const std::wstring d = folder(L"x2_late_long");
	const auto run = [&](uint32_t rate, uint32_t late, uint32_t every, uint32_t from, uint32_t to, bool given_back = true) {
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 40 * kSecond, rate, [&](uint64_t, SFrameRec& f, uint32_t&) {
			if (!f.qpc || f.frame < from || f.frame >= to || (f.frame - from) % every) return;
			f.qpc += uint64_t(late) * 10;
			e.qpc = f.qpc;
			if (!given_back) {
				e.timer_start += uint64_t(late) * 10;
				e.global_start += uint64_t(late) * 10;
			}
		});
		a.finish();
		return verify(write(d, L"late.srdm", a.bytes()));
	};
	for (uint32_t rate : { 30u, 60u, 144u })
		for (uint32_t late : { 90000u, 150000u, 200000u, 300000u, 900000u }) {
			const SRun r = run(rate, late, 1000000, 15 * rate, ~0u);
			const std::string what = "X2 late hook: " + num(rate) + " fps, " + num(late / 1000) + " ms";
			expect_no(r, "X2", VR_FINDING, what);
			expect(r, "X2", VR_LISTED, "2 frames are off QPC", what + ", listed");
			// The same time, and no frame gives it back.
			if (late > 100000) expect(run(rate, late, 1000000, 15 * rate, ~0u, false), "X2", VR_FINDING, "the frame time is off QPC in 1 windows of 10 s", what + ", lost");
		}
	for (uint32_t rate : { 6u, 7u, 8u, 9u, 10u, 11u })
		for (uint32_t many : { 3u, 4u, 6u }) {
			const SRun r = run(rate, 30000, 5, 11 * rate, 11 * rate + 5 * many);
			expect_no(r, "X2", VR_FINDING, "X2 late hook: " + num(many) + " of 30 ms at " + num(rate) + " fps");
		}
}

// A take with a frame of the precache behind a new picture mode in one of three, in which global gives dwTimeGlobal of each frame.
static SRun run_global(const std::wstring& path, uint32_t fps, uint64_t seconds, const std::function<void(uint32_t n, uint64_t t, uint32_t& global)>& global)
{
	STake a;
	a.begin();
	SEngine e;
	play(a, e, seconds * kSecond, fps, [&](uint64_t t, SFrameRec& f, uint32_t& flags) {
		if (f.qpc) {
			global(f.frame, t, f.time_global);
			return;
		}
		const uint32_t n = e.frame + 1;
		if (n >= 60 && n % 3 == 0) {
			flags = FRF_PRECACHE;
			a.picture_at(t - 100);
		}
	});
	a.finish();
	return verify(write(path, L"global.srdm", a.bytes()));
}

// Frames that are compared with nothing: what the game wins in them.
static void test_x2_left()
{
	const std::wstring d = folder(L"x2_left");
	enum EHow { CONSTANT, PAUSED, PRECACHE, NO_LEVEL, NUMBER, SHORT_RUN, HOWS };
	static const char* const kHow[HOWS] = { "constant step", "paused", "precache", "no level", "every second number", "precache for a second" };
	for (int how = 0; how < HOWS; ++how) {
		// The game runs half as fast again, and every second frame bears the flag.
		STake a;
		a.begin();
		SEngine e;
		uint32_t skipped = 0;
		const float fast = how == CONSTANT ? 1.f : 1.5f;
		play(a, e, 60 * kSecond, 100, [&](uint64_t t, SFrameRec& f, uint32_t&) {
			if (!f.qpc) return;
			const bool odd = f.frame % 2 != 0;
			if (how == NUMBER) f.frame += skipped += odd;
			if (how == PAUSED && odd) f.flags |= FRF_PAUSED;
			if (how == PRECACHE && odd) f.flags |= FRF_PRECACHE;
			if (how == NO_LEVEL && odd) f.flags &= ~uint32_t(FRF_LEVEL_READY);
			if (how == CONSTANT) {
				f.flags |= FRF_CONSTANT_FPS;
				f.measured = f.ftime_delta = float_word(0.02f);
				f.time_global = f.frame * 20;
			}
			if (how == SHORT_RUN) {
				// Honest but in one second.
				const bool on = t / kSecond == 30;
				if (on) f.flags |= FRF_PRECACHE;
				else {
					f.measured = float_word(bits_float(f.measured) / fast);
					// the filter has the right value again behind the second frame
					f.ftime_delta = float_word(e.ftime_delta = (std::min)(0.1f, 0.1f * e.ftime_delta / fast + 0.9f * bits_float(f.measured)));
				}
			}
		}, fast);
		a.finish();
		const SRun r = verify(write(d, L"left.srdm", a.bytes()));
		const std::string what = std::string("X2 left out: ") + kHow[how];
		if (how == CONSTANT) expect(r, "X2", VR_FINDING, num(e.frame) + " frames have the constant step of 20 ms", what);
		if (how == PAUSED) expect(r, "X2", VR_FINDING, num((e.frame + 1) / 2) + " frames that are marked as paused, first at 00:00:00.0", what);
		if (how == NUMBER) expect(r, "X2", VR_FINDING, "times the number of a frame in a level does not follow on the one before", what);
		if (how >= PAUSED && how <= NUMBER) expect(r, "X2", VR_FINDING, "above the limit in 6 windows of 10 s, first at 00:00:00.0", what);
		if (how == SHORT_RUN) expect(r, "X2", VR_FINDING, "above the limit in 1 windows of 10 s, first at 00:00:30.0", what);
	}
	for (int how = 0; how < 8; ++how) {
		// One number a second is missing: without a count (0), with the count of its own group (1) or of the one before (2), with the flag alone (3),
		// behind a load (4), and with the flag behind another picture mode (5). 65 numbers behind a load (6), and a load without the flag (7).
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 10 * kSecond, 100, [&](uint64_t, SFrameRec& f, uint32_t& flags) {
			const bool load = how == 4 || how >= 6;
			if (load && !f.qpc && e.frame % 105 == 104) {
				a.quickload_at(a.t - 1000);
				e.frame += how == 6 ? 65 : 1;
				if (how != 7) flags = FRF_PRECACHE;
			}
			if (load || !f.qpc || f.frame % 105) return;
			f.frame = ++e.frame;
			if (how == 1) a.dropped = 1;
			if (how >= 3) f.flags |= FRF_PRECACHE;
			if (how == 5) a.picture_at(a.t - 1000);
		});
		if (how == 2) {
			a.dropped = 1;
			a.t += kSecond;
			a.seal();
			++e.frame;
			play(a, e, 14 * kSecond, 100);
		}
		a.finish();
		const SRun r = verify(write(d, L"number.srdm", a.bytes()));
		const std::string what = "X2 numbers: " + num(how);
		if (how == 0) expect(r, "X2", VR_FINDING, "9 times the number of a frame in a level does not follow", what);
		else if (how == 1 || how == 4) expect_no(r, "X2", VR_FINDING, what);
		else expect(r, "X2", VR_FINDING, "times the number of a frame in a level does not follow", what);
		if (how == 2) expect(r, "X2", VR_FINDING, "9 times the number", what);
		if (how == 3) expect(r, "X2", VR_FINDING, "9 times frames are marked as those of a load, and no record of a load is there for it, first at 00:00:01.0", what);
		else expect_no_part(r, "X2", "marked as those of a load", what);
	}
	for (uint32_t rate : { 5u, 15u, 144u, 1000u }) {
		// Many honest pauses: the frame behind each has what the frame in front of it lost. And a late hook beside them.
		STake a;
		a.begin();
		SEngine e;
		e.records = &a;
		play(a, e, 2 * kSecond, rate);
		for (uint32_t i = 0; i < 60; ++i) {
			const uint64_t from = (e.qpc - kQpc0) / 10;
			const uint64_t in = 1000000 / rate * (i % 10 + 0) / 10;
			e.pause(e.qpc + in * 10, true);
			play(a, e, from + 3000000 / rate, rate, [](uint64_t, SFrameRec&, uint32_t& flags) { flags = FRF_PAUSED; });
			e.pause(e.qpc + 1000, false);
			play(a, e, from + 8000000 / rate, rate, [&](uint64_t, SFrameRec& f, uint32_t&) {
				if (!f.qpc || i % 3) return;
				f.qpc += 30000;
				e.qpc = f.qpc;
			});
		}
		play(a, e, a.t + 2 * kSecond, rate);
		a.finish();
		expect_no(verify(write(d, L"pauses.srdm", a.bytes())), "X2", VR_FINDING, "X2 left out: 60 honest pauses at " + num(rate) + " fps");
	}
}

// What makes a frame exempt, with and without the record that says why.
static void test_x2_marks()
{
	const std::wstring d = folder(L"x2_marks");
	const std::string no_load = " times frames are marked as those of a load, and no record of a load is there for it, first at ";
	for (int how = 0; how < 8; ++how) {
		// Frames of a precache. One a second without a record (0), or behind a new picture mode (1). A run of 60 behind one (2), of 61 (3), of 61
		// with two of them paused (4), of 61 with a second record in it (5). A lost record beside one (6). The first frames of the take (7).
		STake a;
		a.begin();
		SEngine e;
		e.records = &a;
		play(a, e, 10 * kSecond, 100, [&](uint64_t, SFrameRec& f, uint32_t& flags) {
			const uint32_t n = f.qpc ? f.frame : e.frame + 1, run = how == 2 ? 60 : 61;
			const bool one = how < 2 ? n % 100 == 50 : how == 6 ? n == 550 : how == 7 ? n <= 20 : n >= 500 && n < 500 + run;
			if (!f.qpc) {
				if (how == 4 && n == 520) e.pause(e.qpc + 100, true);
				if (how == 4 && n == 522) e.pause(e.qpc + 100, false);
				flags = (one ? FRF_PRECACHE : 0) | (how == 4 && (n == 520 || n == 521) ? FRF_PAUSED : 0);
				return;
			}
			if (one && (how == 1 || (how >= 2 && how <= 5 && (n == 500 || (how == 5 && n == 530))))) a.picture_at(a.t - 1000);
			if (one && how == 6) a.dropped = 1;
		});
		a.finish();
		const SRun r = verify(write(d, L"precache.srdm", a.bytes()));
		const std::string what = "X2 marks: precache, " + num(how);
		if (how == 0) expect(r, "X2", VR_FINDING, "10" + no_load + "00:00:00.5", what);
		else if (how == 3) expect(r, "X2", VR_FINDING, "1" + no_load + "00:00:05.7", what);
		else expect_no(r, "X2", VR_FINDING, what);
	}
	for (int how = 0; how < 8; ++how) {
		// The level is away for 1.2 s of every 5 s. The recorder writes an F in 16.7 ms then and not one for each frame, and three times as much time
		// goes by in the ones between (0, 4). With the records of a real load (1, 4), with the first half of them (2) or the second (3), and beside a
		// lost record (5). Away for one frame in ten, and each has its F (6).
		// Back behind a QUICKLOAD, which never takes the level away (7).
		STake a;
		a.begin();
		SEngine e;
		uint64_t last_f = 0, stretch = 0;
		bool was = true;
		play(a, e, 30 * kSecond, 144, [&](uint64_t t, SFrameRec& f, uint32_t&) {
			if (!f.qpc) return;
			const bool away = how == 6 ? f.frame % 10 == 9 : t % (5 * kSecond) > 3800000;
			if (away) f.flags &= ~uint32_t(FRF_LEVEL_READY);
			if (away && was && (how == 1 || how == 2 || how == 4 || how == 7)) a.kernel_at(a.t - 1000);
			if (!away && !was && how == 7) a.quickload_at(a.t - 1000);
			if (!away && !was && (how == 1 || how == 3 || how == 4)) a.load_steps.push_back({ a.frames.size(), a.t - 1000 });
			if (how == 5 && away != was) a.dropped = 1;
			was = !away;
			const uint64_t next = t + 6944 * 107 / 100;
			const bool written = !away || how == 6 || next % (5 * kSecond) <= 3800000 || t - last_f >= 16667;
			if (written) last_f = t;
			else if (how == 0 || how == 4) stretch += 2 * 69440;
			f.time_global += uint32_t(stretch / 10000);
			a.skip_frame = !written;
		});
		a.finish();
		const SRun r = verify(write(d, L"level.srdm", a.bytes()));
		const std::string what = "X2 marks: level, " + num(how);
		const std::string gone = " times a level goes away or is ready again, and no record of a load is there for it, first at 00:00:0";
		if (how == 0) expect(r, "X2", VR_FINDING, "11" + gone + "3.8", what);
		else if (how == 2 || how == 7) expect(r, "X2", VR_FINDING, "5" + gone + "5.0", what);
		else if (how == 3) expect(r, "X2", VR_FINDING, "6" + gone + "3.8", what);
		else if (how == 6) expect(r, "X2", VR_FINDING, gone + "0.0", what);
		else expect_no_part(r, "X2", gone, what);
		if (how == 1) expect_no(r, "X2", VR_FINDING, what);
	}
	for (int how = 0; how < 6; ++how) {
		// The flag "paused" in every third frame, while the timers run on (0); the game stands in them (1). Beside a lost record (2). A pause with its
		// records (3), and one that began in front of the take, as STATE says (4): the timer holds 40 ms
		// that nobody saw. One of 4 s whose first record is lost, and counted as lost (5).
		STake a;
		a.begin();
		SEngine e;
		if (how >= 3) e.records = &a;
		if (how == 4) {
			SEvtState st = {};
			st.flags = STF_PAUSED;
			a.ev(EVT_STATE, st);
			e.timer_start -= 400000;
			e.global_start -= 400000;
			e.time_global = 40;
			e.pause(kQpc0 + 20, true);
			a.evt.pop_back();
		}
		play(a, e, 30 * kSecond, how >= 3 ? 20 : 100, [&](uint64_t t, SFrameRec& f, uint32_t& flags) {
			if (how >= 3) {
				// 40 ms into a frame of 50
				if (how != 4 && !f.qpc && !e.paused && t >= 10 * kSecond && t < 12 * kSecond) {
					e.pause(e.qpc + 400000, true);
					if (how == 5) a.evt.pop_back(), a.dropped = 1;
				}
				if (!f.qpc && e.paused && t >= (how == 5 ? 14 : 12) * kSecond) e.pause(e.qpc + 40000, false);
				flags = e.paused ? FRF_PAUSED : 0;
				return;
			}
			const uint32_t n = f.qpc ? f.frame : e.frame + 1;
			const bool one = how == 2 ? n > 1000 && n < 1020 && n % 3 == 0 : n % 3 == 0;
			flags = one ? FRF_PAUSED : 0;
			if (one && how == 2 && f.qpc) a.dropped = 1;
		});
		a.finish();
		const SRun r = verify(write(d, L"paused.srdm", a.bytes()));
		const std::string what = "X2 marks: paused, " + num(how), part = " frames are marked as paused while the game runs by its records, first at 00:00:00.0";
		if (how < 2) expect(r, "X2", VR_FINDING, num(e.frame / 3) + part, what);
		else if (how == 2) expect_no_part(r, "X2", "marked as paused while", what);
		else expect_no(r, "X2", VR_FINDING, what);
	}
}

// Both clocks in frames that are compared with nothing, each with the record that says why.
static void test_x2_left_clocks()
{
	const std::wstring d = folder(L"x2_left_clocks");
	enum EWhere { PICTURE, MENU, PAUSE, WHERES };
	static const char* const kWhere[WHERES] = { "precache", "no level", "paused" };
	for (int where = 0; where < WHERES; ++where)
		for (int jump : { 0, 15, -15 }) {
			// Three frames of every third second are left out, and dwTimeGlobal jumps in the second one.
			STake a;
			a.begin();
			SEngine e;
			e.records = &a;
			int64_t ahead = 0;
			play(a, e, 60 * kSecond, 100, [&](uint64_t, SFrameRec& f, uint32_t& flags) {
				const uint32_t k = (f.qpc ? f.frame : e.frame + 1) % 300;
				const bool one = k >= 100 && k < 103;
				if (!f.qpc) {
					if (where == PAUSE && k == 100) e.pause(e.qpc + 30000, true);
					if (where == PAUSE && k == 103) e.pause(e.qpc + 30000, false);
					if (one) flags = where == PICTURE ? FRF_PRECACHE : where == PAUSE ? FRF_PAUSED : 0;
					return;
				}
				if (where == PICTURE && k == 100) a.picture_at(a.t - 1000);
				if (where == MENU && k == 100) a.kernel_at(a.t - 1000);
				if (where == MENU && k == 103) a.load_steps.push_back({ a.frames.size(), a.t - 1000 });
				if (where == MENU && one) f.flags &= ~uint32_t(FRF_LEVEL_READY);
				if (k == 101) ahead += jump;
				f.time_global += int32_t(ahead);
			});
			a.finish();
			const SRun r = verify(write(d, L"global.srdm", a.bytes()));
			const std::string what = std::string("X2 left, dwTimeGlobal: ") + kWhere[where] + ", " + num(uint64_t(jump + 100));
			if (jump > 0) expect(r, "X2", VR_FINDING, "in the frames that are not compared dwTimeGlobal wins ", what);
			if (jump > 0) expect(r, "X2", VR_FINDING, "above the limit in 6 windows of 10 s, first at 00:00:00.0", what);
			// Nobody is harmed by a clock that stands without a level.
			if (jump < 0 && where != MENU) expect(r, "X2", VR_FINDING, "in the frames that are not compared dwTimeGlobal loses ", what);
			else if (jump <= 0) expect_no(r, "X2", VR_FINDING, what);
		}

	// Frames of the precache, each behind a record. 'more': what the timers give the frame above QPC, in seconds. The filter is right everywhere.
	const auto run = [&](uint32_t fps, uint64_t seconds, const std::function<double(uint32_t n, uint32_t& flags)>& more) {
		STake a;
		a.begin();
		SEngine e;
		play(a, e, seconds * kSecond, fps, [&](uint64_t, SFrameRec& f, uint32_t& flags) {
			const uint32_t n = f.qpc ? f.frame : e.frame + 1;
			uint32_t mark = 0;
			const double by = more(n, mark);
			if (!f.qpc) {
				flags = mark;
				const int64_t ticks = int64_t(by * double(kFreq));
				e.timer_start -= ticks;
				e.global_start -= ticks;
				return;
			}
			if (mark & FRF_PRECACHE) a.picture_at(a.t - 1000);
		});
		a.finish();
		return verify(write(d, L"game.srdm", a.bytes()));
	};
	{
		// The timers run at half speed for ten frames of the precache in each window.
		const SRun r = run(100, 30, [](uint32_t n, uint32_t& flags) {
			const bool one = n % 900 >= 100 && n % 900 < 110;
			if (one) flags = FRF_PRECACHE;
			return one ? -0.005 : 0;
		});
		expect(r, "X2", VR_FINDING, "the frames that are not compared lose ", "X2 left: slow");
		expect(r, "X2", VR_FINDING, "in the frames that are not compared dwTimeGlobal loses ", "X2 left: slow, dwTimeGlobal");
		// A hook that is late there, and the next frame gives the time back.
		const SRun late = run(100, 30, [](uint32_t n, uint32_t& flags) {
			const uint32_t k = n % 300;
			if (k >= 100 && k < 110) flags = FRF_PRECACHE;
			return k == 109 ? -0.009 : k == 110 ? 0.009 : k == 105 ? -0.009 : k == 106 ? 0.009 : 0;
		});
		expect_no(late, "X2", VR_FINDING, "X2 left: late hooks in a load and at its end");
	}
	{
		// 8 ms in each window: none of them is above its limit, the take is.
		const auto little = [](uint32_t n, uint32_t& flags) {
			if (n % 980 == 500) flags = FRF_PRECACHE;
			return n % 980 == 500 ? 0.008 : 0;
		};
		const SRun r = run(100, 160, little);
		expect(r, "X2", VR_FINDING, "the frames that are not compared win 1", "X2 left: a little in every load");
		expect_no_part(r, "X2", "above the limit", "X2 left: a little in every load, no window");
		expect_no(run(100, 90, little), "X2", VR_FINDING, "X2 left: a little in every load, a shorter take");
	}
	for (uint32_t fps : { 144u, 300u }) {
		// A compared frame loses its time, one that is left out wins it back, and a compared one wins it once more.
		const uint32_t apart = 10 * fps / (fps / 25);
		const SRun r = run(fps, 60, [&](uint32_t n, uint32_t& flags) {
			const uint32_t k = n > 200 ? n % apart : 0;
			if (k == 2) flags = FRF_PRECACHE;
			return k == 1 ? -0.98 / fps : k == 2 || k == 6 ? 0.98 / fps : 0;
		});
		expect(r, "X2", VR_FINDING, "the frame time is off QPC in 6 windows of 10 s", "X2 left: time that is won twice, " + num(fps));
		expect(r, "X2", VR_FINDING, "dwTimeGlobal is off QPC in 6 windows of 10 s", "X2 left: time that is won twice, dwTimeGlobal, " + num(fps));
	}
	for (uint32_t behind : { 10u, 40u }) {
		// Time that is lost, and so many right frames until one that is left out wins it.
		const SRun r = run(100, 20, [&](uint32_t n, uint32_t& flags) {
			if (n == 501 + behind) flags = FRF_PRECACHE;
			return n >= 500 && n < 504 ? -0.0095 : n == 501 + behind ? 0.038 : 0;
		});
		if (behind == 10) expect_no_part(r, "X2", "not compared win", "X2 left: a debt");
		else expect(r, "X2", VR_FINDING, "the frames that are not compared win 38 ms on QPC, above the limit in 1 windows", "X2 left: a debt that is too old");
	}
	for (int driven = 0; driven < 2; ++driven) {
		// The frame behind those with driven clocks measures from where the timers were before.
		const SRun r = run(100, 20, [&](uint32_t n, uint32_t& flags) {
			if (n >= 500 && n < 600) flags = driven ? FRF_TIMERS_DRIVEN | FRF_DRIVEN_BRANCH : FRF_PRECACHE;
			return n == 600 ? 0.05 : 0;
		});
		if (driven) expect_no(r, "X2", VR_FINDING, "X2 left: behind driven clocks");
		else expect(r, "X2", VR_FINDING, "the frames that are not compared win 50 ms on QPC", "X2 left: behind a load");
	}
	for (int how = 0; how < 5; ++how) {
		// A new picture mode excuses 50 of 54 frames. dwTimeGlobal stands in them (0) or has half of the speed (1), stands in the first half of the take and
		// has twice the speed in the second (2), is right (3), or stands in five of them, once in 11 s, and gets the time back in
		// the next ones (4).
		int64_t off = 0;		// us
		uint64_t before = 0;
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 60 * kSecond, 100, [&](uint64_t t, SFrameRec& f, uint32_t& flags) {
			const uint32_t n = f.qpc ? f.frame : e.frame + 1, k = n % 54;
			const bool in = n >= 1296 && k < 50;
			if (!f.qpc) {
				if (in) flags = FRF_PRECACHE;
				if (in && !k) a.picture_at(t - 1000);
				return;
			}
			const int64_t dt = int64_t(t - before);
			before = t;
			if (in) off += how == 0 || (how == 2 && t < 30 * kSecond) ? -dt : how == 1 ? -dt / 2 : how == 2 && off < 0 ? dt : how == 4 && n / 54 % 20 == 0 ? (k < 5 ? -dt : k < 25 && off < 0 ? (dt / 2 < -off ? dt / 2 : -off) : 0) : 0;
			f.time_global += uint32_t(int32_t(off / 1000));
		});
		a.finish();
		const SRun r = verify(write(d, L"stands.srdm", a.bytes()));
		const std::string what = "X2 left: dwTimeGlobal in frames of the precache, " + num(how);
		if (how >= 3) expect_no(r, "X2", VR_FINDING, what);
		else expect(r, "X2", VR_FINDING, "in the frames that are not compared dwTimeGlobal loses ", what);
	}
	for (uint32_t fps : { 100u, 300u, 1000u }) for (int fast = 0; fast < 2; ++fast) {
		// One of three frames is left out, and dwTimeGlobal gets a whole millisecond more in each run than it should have, as far as 1 ms allows it. The two
		// compared frames behind it are right by themselves.
		double owed = 0, at = 0, sum = 0;
		uint64_t before = 0;
		const SRun r = run_global(d, fps, 60, [&](uint32_t n, uint64_t t, uint32_t& global) {
			const double ms = double(t - before) / 1000;
			before = t;
			if (n < 60 || !fast) {
				at += ms;
				const uint32_t whole = uint32_t(at);
				global = n == 1 ? global : whole;
				if (n == 59) owed = sum = 0;
				return;
			}
			const uint32_t k = n % 3;
			double whole;
			if (!k) owed = 0;
			if (k == 2) whole = floor(ms - sum + 0.5), sum += whole - ms;
			else whole = floor(ms + 0.999 - owed), owed += whole - ms;
			if (whole < 0) whole = 0;
			at = floor(at) + whole;
			global = uint32_t(at);
		});
		const std::string what = "X2 left: 1 ms in each run, " + num(fps) + ", " + num(fast);
		if (fast) expect(r, "X2", VR_FINDING, "dwTimeGlobal is off QPC in ", what);
		else expect_no(r, "X2", VR_FINDING, what);
	}
	{
		// The game loses half a second in one frame, and three behind it, which are left out, win 0.09 s each: no frame could have had so much too little.
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 20 * kSecond, 100, [&](uint64_t, SFrameRec& f, uint32_t& flags) {
			const uint32_t n = f.qpc ? f.frame : e.frame + 1;
			if (!f.qpc) {
				if (n >= 501 && n < 504) flags = FRF_PRECACHE;
				return;
			}
			if (n == 500) {
				f.qpc += 5000000;
				e.qpc = f.qpc;
				e.timer_start = e.qpc - 30;
				e.global_start += 5000000;
			}
			if (n >= 501 && n < 504) {
				if (n == 501) a.picture_at(a.t - 1000);
				f.ftime_delta = float_word(e.ftime_delta = 0.1f);
			}
		});
		a.finish();
		expect(verify(write(d, L"cap.srdm", a.bytes())), "X2", VR_FINDING, "the frames that are not compared win 1", "X2 left: a debt has an end");
	}
}

// One take of X2. before: the flags of frame n, and what the timers give it above QPC, in seconds; the records of the frame may be written there.
// behind: changes the F.
static SRun x2_take(const std::wstring& path, uint32_t fps, uint64_t seconds, const std::function<double(STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags)>& before,
	const std::function<void(STake& a, SEngine& e, uint32_t n, uint64_t t, SFrameRec& f)>& behind = nullptr, uint32_t* frames = nullptr, const wchar_t* policy = nullptr)
{
	STake a;
	a.begin();
	SEngine e;
	play(a, e, seconds * kSecond, fps, [&](uint64_t t, SFrameRec& f, uint32_t& flags) {
		if (f.qpc) {
			if (behind) behind(a, e, f.frame, t, f);
			return;
		}
		const int64_t ticks = int64_t(before(a, e, e.frame + 1, t, flags) * double(kFreq));
		e.timer_start -= ticks;
		e.global_start -= ticks;
	});
	a.finish();
	if (frames) *frames = e.frame;
	return verify(write(path, L"take.srdm", a.bytes()), policy);
}

// The records of a pause and the flags of the frames.
static void test_x2_pauses()
{
	const std::wstring d = folder(L"x2_pauses");
	const std::string goes_on = " times frames are not marked as paused while the game is paused by its records, first at 00:00:0", marked = " frames are marked as paused while the game runs by its records";
	const auto between = [](SEngine& e, uint64_t t) { return (t - (e.qpc - kQpc0) / 10) / 2; };		// half of the frame before t
	for (int how = 0; how < 4; ++how)
		for (uint32_t k : { 0u, 2u, 3u }) {
			// The flag "paused" in one of k frames while the timers run. Behind a pause of a second whose end has no record (0, 1), with a STATE that says
			// "paused" every 4 s (1); behind a record of a pause that the timers did not make (2); from 3 s behind a lost record on (3).
			if (how == 3 && !k) continue;
			bool on = false, end = false;
			uint64_t state = 0;
			const SRun r = x2_take(d, 100, 30, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
				if (how < 3 && !on && t > 5 * kSecond) {
					on = true;
					const uint64_t at = t - between(e, t);
					if (how < 2) e.pause(kQpc0 + at * 10, true);
					a.pause_at(at, true);
				}
				if (how < 2 && !end && t > 6 * kSecond) {
					end = true;
					e.pause(kQpc0 + (t - between(e, t)) * 10, false);
				}
				if (how == 1 && t / (4 * kSecond) != state) {
					state = t / (4 * kSecond);
					SEvtState st = {};
					st.flags = on ? STF_PAUSED : 0;
					a.ev_at(state * 4 * kSecond, EVT_STATE, st);
				}
				if (how == 3 && n == 500) a.dropped = 1;
				if (e.paused || (k && t > 8 * kSecond && n % k == 0)) flags = FRF_PAUSED;
				return 0.;
			});
			const std::string what = "X2 pauses: " + num(how) + ", 1 of " + num(k);
			if (how < 3) expect(r, "X2", VR_FINDING, (how == 1 ? "7" : "1") + goes_on + (how < 2 ? "6.0" : "5.0"), what);
			if (k) expect(r, "X2", VR_FINDING, marked, what);
			else expect_no_part(r, "X2", marked, what);
			// Without any record: dwTimeGlobal goes on in these frames, and the game does not.
			if (k) expect(r, "X2", VR_FINDING, "the frames that are not compared lose ", what);
		}
	{
		// The same in the group of the lost record, where the records say nothing.
		const SRun r = x2_take(d, 100, 20, [](STake& a, SEngine&, uint32_t n, uint64_t t, uint32_t& flags) {
			if (n == 550) a.dropped = 1;
			if (t > 5200000 && t < 5800000 && n % 2) flags = FRF_PAUSED;
			return 0.;
		});
		expect_no_part(r, "X2", marked, "X2 pauses: beside a lost record");
		expect(r, "X2", VR_FINDING, "the frames that are not compared lose ", "X2 pauses: beside a lost record, by the clocks");
	}
	for (int how = 0; how < 3; ++how) {
		// The record of the beginning lies in a block that cannot be read (0), in one of a group with a gap (1). Nothing else in the take (2).
		// The pause goes on for 4 s.
		const SRun r = x2_take(d, 60, 20, [&](STake& a, SEngine& e, uint32_t, uint64_t t, uint32_t& flags) {
			if (!e.paused && t > 5500000 && t < 6 * kSecond) {
				e.pause(e.qpc + 50000, true);
				if (how == 0) {
					const Bytes bad = make_block(BT_EVT, 0, a.seq(), a.t, 1, Bytes(100, 0xFF));
					a.put(bad);
				}
				if (how == 1) a.gap(), a.dropped = 1;
			}
			if (e.paused && t > 9500000) {
				e.pause(e.qpc + 50000, false);
				a.pause_at((e.qpc - kQpc0) / 10 + 5000, false);
			}
			if (e.paused) flags = FRF_PAUSED;
			return 0.;
		});
		const std::string what = "X2 pauses: no record of the beginning, " + num(how);
		if (how == 2) expect(r, "X2", VR_FINDING, marked, what);
		else expect_no(r, "X2", VR_FINDING, what);
	}
	for (int slow = 0; slow < 2; ++slow) {
		// Every second frame has a record that no pause ends, as Pause(FALSE) writes one while none is on. It changes nothing.
		uint32_t frames = 0;
		const SRun r = x2_take(d, 100, 30, [&](STake& a, SEngine&, uint32_t n, uint64_t t, uint32_t&) {
			if (n % 2 == 0) a.pause_at(t - 500, false);
			return slow && n % 2 == 0 ? -0.009 : 0.;
		}, nullptr, &frames);
		if (slow) expect(r, "X2", VR_FINDING, "the frame time is off QPC in 3 windows of 10 s", "X2 pauses: more ends than beginnings, slow");
		else {
			expect_no(r, "X2", VR_FINDING, "X2 pauses: more ends than beginnings");
			expect(r, "X2", VR_PASS, num(frames - 1) + " of " + num(frames) + " frames", "X2 pauses: more ends than beginnings");
		}
	}
	for (int how = 0; how < 2; ++how) {
		// A pause within one frame, and only its end has a record. Beside a lost record its length is not known (1).
		const SRun r = x2_take(d, 60, 20, [&](STake& a, SEngine& e, uint32_t n, uint64_t, uint32_t&) {
			if (n != 600) return 0.;
			const uint64_t at = (e.qpc - kQpc0) / 10;
			e.pause(kQpc0 + (at + 1000) * 10, true);
			e.pause(kQpc0 + (at + 15000) * 10, false);
			a.pause_at(at + 15000, false);
			if (how) a.gap(), a.dropped = 1;
			return 0.;
		});
		const std::string what = "X2 pauses: the end alone, " + num(how);
		expect_no(r, "X2", VR_FINDING, what);
		if (how) expect_no(r, "X2", VR_LISTED, what);
		else expect(r, "X2", VR_LISTED, "1 frames are off QPC", what);
	}
	for (int how = 0; how < 2; ++how) {
		// The same a second behind records that were lost (0), and long behind a gap (1): then the frame is compared.
		const SRun r = x2_take(d, 60, 20, [&](STake& a, SEngine& e, uint32_t n, uint64_t, uint32_t&) {
			if (how == 1 && n == 200) a.gap(), a.dropped = 1;
			if (how == 0 && n == 550) a.dropped = 1;
			if (n != 600) return 0.;
			const uint64_t at = (e.qpc - kQpc0) / 10;
			e.pause(kQpc0 + (at + 1000) * 10, true);
			e.pause(kQpc0 + (at + 15000) * 10, false);
			a.pause_at(at + 15000, false);
			return 0.;
		});
		const std::string what = "X2 pauses: the end alone, lost records before it, " + num(how);
		expect_no(r, "X2", VR_FINDING, what);
		if (how == 0) check(!r.has("X2", VR_LISTED, "are off QPC"), what + ": " + r.all("X2"));
		else expect(r, "X2", VR_LISTED, "1 frames are off QPC", what);
	}
	{
		// The record of a pause is lost, and the STATE behind it says "paused" in the same frame: when the timers stopped is not known.
		const SRun r = x2_take(d, 9, 20, [](STake& a, SEngine& e, uint32_t n, uint64_t, uint32_t& flags) {
			const uint64_t at = (e.qpc - kQpc0) / 10;
			if (n == 60) {
				e.pause(kQpc0 + (at + 20000) * 10, true);
				SEvtState st = {};
				st.flags = STF_PAUSED;
				a.ev_at(at + 100000, EVT_STATE, st);
				a.dropped = 1;
			}
			if (n == 80) e.pause(kQpc0 + (at + 20000) * 10, false), a.pause_at(at + 20000, false);
			if (e.paused) flags = FRF_PAUSED;
			return 0.;
		});
		expect_no(r, "X2", VR_FINDING, "X2 pauses: STATE says it first");
	}
	for (int how = 0; how < 3; ++how) {
		// The timers stop 9 ms behind the record of a pause, once in 10 s: in 60 windows (0) or in ten (1). They go on 9 ms too late (2).
		uint32_t pauses = 0;
		const SRun r = x2_take(d, 20, how == 1 ? 100 : 600, [&](STake& a, SEngine& e, uint32_t n, uint64_t, uint32_t& flags) {
			const uint64_t at = (e.qpc - kQpc0) / 10 + 5000;
			if (n % 200 == 50) a.pause_at(at, true), e.pause(kQpc0 + (at + (how == 2 ? 0 : 9000)) * 10, true), ++pauses;
			if (n % 200 == 55) a.pause_at(at, false), e.pause(kQpc0 + (at + (how == 2 ? 9000 : 0)) * 10, false);
			if (e.paused) flags = FRF_PAUSED;
			return 0.;
		});
		const std::string what = "X2 pauses: 9 ms at each, " + num(how);
		if (how == 1) expect_no(r, "X2", VR_FINDING, what);
		else expect(r, "X2", VR_FINDING, "at pauses and loads the clocks are off QPC by 5", what);
		expect(r, "X2", VR_LISTED, "the game was paused " + num(pauses) + " times, ", what);
	}
	for (int how = 0; how < 3; ++how) {
		// Every second frame is paused (0). Six pauses of 0.5 s within 10 s and one 30 s later (1). A pause within each frame (2). Every clock is right.
		uint32_t pauses = 0, frames = 0;
		const SRun r = x2_take(d, 100, 60, [&](STake& a, SEngine& e, uint32_t, uint64_t t, uint32_t& flags) {
			const uint64_t at = (e.qpc - kQpc0) / 10;
			const auto turn = [&](uint64_t when, bool on) { e.pause(kQpc0 + when * 10, on), a.pause_at(when, on), pauses += on; };
			if (how == 0) turn(at + 1000, !e.paused);
			if (how == 1) {
				const bool on = (t > 10 * kSecond && t < 19 * kSecond && t % 1500000 < 500000) || (t > 50 * kSecond && t < 50500000);
				if (on != e.paused) turn(at + 1000, on);
			}
			if (how == 2) turn(at + 1000, true), turn(at + 6000, false);
			if (e.paused) flags = FRF_PAUSED;
			return 0.;
		}, nullptr, &frames);
		const std::string what = "X2 pauses: their number, " + num(how);
		expect_no(r, "X2", VR_FINDING, what);
		expect(r, "X2", VR_LISTED, "the game was paused " + num(pauses) + " times, ", what);
		if (how == 0) expect(r, "X2", VR_UNKNOWN, "none compared: " + num(pauses) + " paused, " + num(frames - pauses) + " others", what);
		if (how == 1) expect(r, "X2", VR_LISTED, "paused 7 times, 3.5 s in all, at most 6 times within 10 s", what);
		if (how == 1) expect(r, "X2", VR_PASS, " paused, 8 others", what);
		if (how != 1) expect(r, "X2", VR_LISTED, how ? " s in all, at most 9" : " s in all, at most 4", what);
	}
	{
		// STATE says "paused" at the start of the take, and nothing ends it.
		const SRun r = x2_take(d, 60, 12, [](STake& a, SEngine& e, uint32_t n, uint64_t, uint32_t& flags) {
			SEvtState st = {};
			st.flags = STF_PAUSED;
			if (n == 1) a.ev(EVT_STATE, st), e.pause(kQpc0 + 20, true);
			flags = FRF_PAUSED;
			return 0.;
		});
		expect(r, "X2", VR_LISTED, "the game was paused 1 times, 11.9 s in all, at most 1 times within 10 s", "X2 pauses: the whole take");
	}
	for (int how = 0; how < 4; ++how) {
		// The clocks stand for 0.1 s in one frame of each second. A pause with both records (0), a STATE that says "paused" and one that says it runs in a
		// microsecond of it (1). Without STATE the frame has nothing for it (2). The two STATE are 50 ms
		// apart (3): the part between them counts once.
		const SRun r = x2_take(d, 8, 60, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t&) {
			if (n % 8 != 4) return 0.;
			const uint64_t at = (e.qpc - kQpc0) / 10 + 10000;
			e.pause(kQpc0 + at * 10, true), e.pause(kQpc0 + (at + 100000) * 10, false);
			if (how == 0) a.pause_at(at, true), a.pause_at(at + 100000, false);
			if (how == 1) {
				SEvtState st = {};
				st.flags = STF_PAUSED;
				a.ev_at(t - 100, EVT_STATE, st);
				st.flags = 0;
				a.ev_at(t - 99, EVT_STATE, st);
			}
			if (how == 3) {
				SEvtState st = {};
				st.flags = STF_PAUSED;
				a.ev_at(at + 20000, EVT_STATE, st);
				st.flags = 0;
				a.ev_at(at + 70000, EVT_STATE, st);
			}
			return 0.;
		});
		const std::string what = "X2 pauses: their length, " + num(how);
		if (how == 2) expect(r, "X2", VR_FINDING, "off QPC", what);
		else expect(r, "X2", VR_LISTED, " times, 5.8 s in all", what);
	}
	for (int how = 0; how < 4; ++how) {
		// Records with the time of the F: behind it (0), before it (1), and a whole pause (2). A new picture mode behind it (3).
		const SRun r = x2_take(d, 100, 20, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			const uint32_t k = n % 100, first = how == 1 ? 50u : 51u;
			if (k == first && how < 2) {
				e.pause(how ? kQpc0 + t * 10 - 35 : e.qpc, true);
				a.pause_at(how ? t : (e.qpc - kQpc0) / 10, true);
			}
			if (k == 60 && how < 2) {
				e.pause(e.qpc, false);
				a.pause_at((e.qpc - kQpc0) / 10, false);
			}
			if (k == 51 && how == 3) {
				a.picture_at((e.qpc - kQpc0) / 10);
				flags = FRF_PRECACHE;
			}
			if (k == 50 && how == 2) a.pause_at(t, true), a.pause_at(t, false);
			if (e.paused) flags = FRF_PAUSED;
			return 0.;
		});
		expect_no(r, "X2", VR_FINDING, "X2 pauses: a record with the time of the F, " + num(how));
	}
	for (int how = 0; how < 7; ++how) {
		// The thread stands between the time of a record and the timers. 9 ms (0), 25 ms and 3 ms in a pause before it (1), the 25 ms at the end of the pause (2), twice in a window (3),
		// for the game's time alone (4), for dwTimeGlobal alone (5), for 40 ms (6).
		const uint64_t slip = how == 0 ? 9000 : how == 6 ? 40000 : 25000;
		const SRun r = x2_take(d, 15, 20, [&](STake& a, SEngine& e, uint32_t n, uint64_t, uint32_t& flags) {
			const uint64_t at = (e.qpc - kQpc0) / 10 + 5000;
			const bool one = n == 60 || (how == 3 && n == 100), slight = how == 1 && n == 40;
			if (one || slight) {
				a.pause_at(at, true);
				e.pause(kQpc0 + (at + (slight ? 3000 : how == 2 ? 0 : slip)) * 10, true);
				if (how == 4) e.global_start += slip * 10;
				if (how == 5) e.timer_start += slip * 10;
			}
			if (n == 80 || (how == 3 && n == 120) || (how == 1 && n == 50)) {
				a.pause_at(at, false);
				e.pause(kQpc0 + (at + (how == 2 ? slip : 0)) * 10, false);
			}
			if (e.paused) flags = FRF_PAUSED;
			return 0.;
		});
		const std::string what = "X2 pauses: the thread stands, " + num(how);
		if (how < 3) expect_no(r, "X2", VR_FINDING, what);
		if (how == 0) check(!r.has("X2", VR_LISTED, "are off QPC"), what + ": " + r.all("X2"));
		if (how == 1 || how == 2) expect(r, "X2", VR_LISTED, "1 frames are off QPC; within a second a clock was up to 2", what);
		if (how == 3 || how == 4 || how == 6) expect(r, "X2", VR_FINDING, "the frames that are not compared win ", what);
		if (how == 3 || how == 6) expect(r, "X2", VR_FINDING, "in the frames that are not compared dwTimeGlobal wins ", what);
		if (how == 5) expect(r, "X2", VR_FINDING, "the frames that are not compared lose ", what);
	}
	for (int how = 0; how < 6; ++how) {
		// A pause of 12 s with both records. dwTimeGlobal runs on in it at 1500 fps (0) and 300 (1), or gets 1 ms in each frame at 100 (2). It stands (3).
		// Runs of ten frames behind a picture mode, 1 ms more in each at 100 fps (4), and without (5).
		const uint32_t fps = how == 0 || how == 3 ? 1500 : how == 1 ? 300 : 100;
		double more = 0;
		const SRun r = x2_take(d, fps, how == 5 ? 400 : 20, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			if (how >= 4) {
				if (n % 40 == 10) a.picture_at(t - 1000);
				if (n % 40 >= 10 && n % 40 < 20) flags = FRF_PRECACHE;
				return 0.;
			}
			if (!e.paused && t > 5 * kSecond && t < 6 * kSecond) {
				e.pause(e.qpc + 100, true);
				a.pause_at((e.qpc - kQpc0) / 10 + 10, true);
			}
			if (e.paused && t > 17 * kSecond) {
				e.pause(e.qpc + 100, false);
				a.pause_at((e.qpc - kQpc0) / 10 + 10, false);
			}
			if (e.paused) flags = FRF_PAUSED;
			return 0.;
		}, [&](STake&, SEngine& e, uint32_t n, uint64_t t, SFrameRec& f) {
			if (how < 2 && t > 5 * kSecond && e.paused) more = double(f.qpc - e.paused_since) / 10000;
			if (how == 2 && e.paused) more += 1;
			if (how == 4 && n % 40 >= 10 && n % 40 < 20) more += 1;
			f.time_global += uint32_t(more);
		});
		const std::string what = "X2 pauses: whole milliseconds, " + num(how);
		if (how == 3 || how == 5) expect_no(r, "X2", VR_FINDING, what);
		else expect(r, "X2", VR_FINDING, "in the frames that are not compared dwTimeGlobal wins " + std::string(how < 2 ? "1199" : ""), what);
		if (how < 3) check(r.count("X2", VR_FINDING) == 1 || how == 2, what + ", no other line: " + r.all("X2"));
	}
}

// Frames that are left out, with a missing number in front of them and without.
static void test_x2_gaps()
{
	const std::wstring d = folder(L"x2_gaps");
	enum EWhat { SLOW, FAST_PAUSED, FAST, STAND, STAND_LITTLE, HONEST, WHATS };
	static const char* const kWhat[WHATS] = { "slow", "fast behind a pause", "fast", "both clocks stand", "both clocks stand for 20 ms", "honest" };
	for (int w = 0; w < WHATS; ++w) for (int missing = 0; missing < 2; ++missing) {
		// Behind a LOADTITLE and with the flag of the precache. The game's time has a tenth of its speed in 12 of 14 frames. Or it gets 0.1 s in a frame
		// behind a pause, or in the frame of the missing number, once in 50. Or both clocks stand in one of 200 frames, for 0.5 s or for 20 ms.
		const uint32_t every = w == SLOW || w == HONEST ? 14 : w == STAND || w == STAND_LITTLE ? 200 : 50;
		const SRun r = x2_take(d, 100, 60, [&](STake& a, SEngine& e, uint32_t, uint64_t t, uint32_t& flags) {
			// Missing numbers move the count on, so the time says where a frame is.
			const uint32_t k = (e.frame + 1 - (missing ? a.gaps : 0)) % every;
			if (w == FAST) a.load_us = 0;		// with the length of a load 0.1 s is right
			if (t < 2 * kSecond) return 0.;
			if (!k) {
				const SEvtLoadTitle title = { a.id(DK_TEXT, "st_loading_level") };
				a.ev_at(t - 100, EVT_LOADTITLE, title);
				if (missing) ++e.frame, ++a.gaps;
			}
			if (w == FAST_PAUSED && k < 2) {
				const uint64_t at = k ? (e.qpc - kQpc0) / 10 + 100 : t - 5;
				e.pause(kQpc0 + at * 10, !k);
				a.pause_at(at, !k);
			}
			if (k < (w == SLOW || w == HONEST ? 11u : 1u)) flags = FRF_PRECACHE | (e.paused ? FRF_PAUSED : 0);
			return 0.;
		}, [&](STake& a, SEngine& e, uint32_t, uint64_t t, SFrameRec& f) {
			const uint32_t k = (f.frame - (missing ? a.gaps : 0)) % every;
			if (t < 2 * kSecond) return;
			if (w == SLOW && k < 12) f.ftime_delta = float_word(e.ftime_delta *= 0.1f);
			if ((w == FAST_PAUSED && k == 1) || (w == FAST && k == 0)) f.ftime_delta = float_word(e.ftime_delta = 0.1f);
			if ((w == STAND || w == STAND_LITTLE) && !k) {
				const uint64_t by = w == STAND ? 5000000 : 200000;
				f.qpc += by;
				e.qpc = f.qpc;
				e.timer_start += by;
				e.global_start += by;
			}
		});
		const std::string what = std::string("X2 gaps: ") + kWhat[w] + (missing ? ", a number is missing" : "");
		if (w == HONEST) expect_no(r, "X2", VR_FINDING, what);
		if (w == SLOW) expect(r, "X2", VR_FINDING, "the frames that are not compared lose ", what);
		if (w == FAST_PAUSED || w == FAST) expect(r, "X2", VR_FINDING, "the frames that are not compared win ", what);
		if (w == STAND || w == STAND_LITTLE) expect(r, "X2", VR_FINDING, "in the frames that are not compared dwTimeGlobal loses ", what);
		if (w == SLOW || w >= STAND) expect_no_part(r, "X2", "the frames that are not compared win", what);
	}
	for (int how = 0; how < 4; ++how) {
		// From 2 s on each F has a LOADTITLE and the flag of the precache, and the game's time has a tenth of its speed. A number is missing in front of
		// each (0) or of each second one (1). In front of each, and each place takes 0.35 s (2). No number is missing, and the clocks are right (3).
		uint32_t k = 0, places = 0, behind = 0, all = 0;
		const SRun r = x2_take(d, 100, 60, [&](STake& a, SEngine& e, uint32_t, uint64_t t, uint32_t& flags) {
			a.load_us = how == 2 ? 340000 : 0;
			++all;
			if (t < 2 * kSecond) return 0.;
			const SEvtLoadTitle title = { a.id(DK_TEXT, "st_loading_level") };
			a.ev_at(t - 100, EVT_LOADTITLE, title);
			flags = FRF_PRECACHE;
			++behind;
			if (how != 3 && (how != 1 || ++k % 2)) ++e.frame, ++places;
			return 0.;
		}, [&](STake&, SEngine& e, uint32_t, uint64_t, SFrameRec& f) {
			if (behind && how != 3) f.ftime_delta = float_word(e.ftime_delta *= 0.1f);
		});
		const std::string what = "X2 gaps: a load in front of each frame, " + num(how);
		const std::string number = num(places) + " times the number of a frame in a level does not follow on the one before";
		if (how < 2) expect(r, "X2", VR_FINDING, number, what);
		else expect_no(r, "X2", VR_FINDING, what);
		if (how != 3) expect(r, "X2", VR_LISTED, "numbers of frames are missing " + num(places) + " times in a level, " + (how == 0 ? "5" : how == 1 ? "2" : "58."), what);
		else check(!r.has("X2", VR_LISTED, "numbers of frames"), what + ": " + r.all("X2"));
		if (how == 2) expect(r, "X2", VR_LISTED, " s in all, at most 29 times within 10 s", what);
		const std::string bare = num(behind) + " of " + num(all) + " frames in a level are not compared, and no pause, load or script player is the reason: " + num(behind) + " in the precache";
		if (how != 2) expect(r, "X2", VR_LISTED, bare, what);
		else check(!r.has("X2", VR_LISTED, "is the reason"), what + ": " + r.all("X2"));
	}
	for (int how = 0; how < 6; ++how) {
		// More than a tenth of the frames is left out: behind quickloads (0), in pauses (1), driven by a script (2), and behind new picture modes (3). One
		// picture mode is less than that (4). A quickload, and picture modes one behind the other (5).
		uint32_t places = 0;
		const SRun r = x2_take(d, 50, 40, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			const uint32_t k = n % 200;
			if (k == 100) {
				if (how == 0 || (how == 5 && !places)) a.quickload_at(t - 1000), e.frame += 10, ++places;
				if (how == 1) e.pause(e.qpc + 1000, true), a.pause_at((e.qpc - kQpc0) / 10 + 100, true);
				if (how == 3 || (how == 4 && n == 100)) a.picture_at(t - 1000);
			}
			if (how == 5 && places && k % 50 == 45) a.picture_at(t - 1000);
			if (how == 1 && k == 150) e.pause(e.qpc + 1000, false), a.pause_at((e.qpc - kQpc0) / 10 + 100, false);
			const bool in = k >= 100 && k < 150;
			if (e.paused) flags = FRF_PAUSED;
			else if (how == 2 && in) flags = FRF_TIMERS_DRIVEN | FRF_DRIVEN_BRANCH;
			else if ((how == 5 && places) || (how != 1 && how != 2 && in && (how != 4 || n < 200))) flags = FRF_PRECACHE;
			return 0.;
		});
		const std::string what = "X2 gaps: why frames are left out, " + num(how);
		expect_no(r, "X2", VR_FINDING, what);
		if (how == 3 || how == 5) expect(r, "X2", VR_LISTED, " frames in a level are not compared, and no pause, load or script player is the reason: ", what);
		else check(!r.has("X2", VR_LISTED, "is the reason"), what + ": " + r.all("X2"));
		if (how == 0) expect(r, "X2", VR_LISTED, "numbers of frames are missing " + num(places) + " times in a level, ", what);
	}
	for (int how = 0; how < 4; ++how) {
		// What the device timer can hold in front of a missing number. The timers stand for 90 of 100 ms, both records are between the two F, and the
		// F gets 0.1 s (0). They ran for 90 ms before a pause, and the F behind the missing number gets that (1). The hook was late by 60 ms in the
		// frame before (2). The game's time lacks 20 ms in the frame before a pause, and a quickload out of that pause follows (3).
		const SRun r = x2_take(d, how == 1 ? 10 : how == 3 ? 30 : 100, 20, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			const uint64_t at = (e.qpc - kQpc0) / 10;
			const auto turn = [&](uint64_t when, bool on) { e.pause(kQpc0 + when * 10, on), a.pause_at(when, on); };
			a.load_us = how == 0 ? 90000 : how == 3 ? 1400000 : 0;
			if (how == 0 && n == 550) a.quickload_at(at + 1000), ++e.frame, flags = FRF_PRECACHE, turn(at + 2000, true), turn(at + 92000, false);
			if (how == 1 && n == 55) turn(at + 90000, true);
			if (how == 1 && n == 56) a.quickload_at(t - 7000), ++e.frame, flags = FRF_PRECACHE, turn(t - 5000, false);
			if (how == 2 && n == 549) a.picture_at(t - 1000), flags = FRF_PRECACHE;
			if (how == 2 && n == 550) a.quickload_at(t - 1000), ++e.frame, flags = FRF_PRECACHE;
			if (how == 3 && n == 548) a.picture_at(t - 1000);
			if (how == 3 && n == 549) turn(at + 1000, true);
			if (how == 3 && n == 550) a.quickload_at(t - 1000), e.frame += 10, turn(t - 500, false);
			if (how == 3 && n >= 548 && n <= 550) flags = FRF_PRECACHE;
			if (e.paused) flags |= FRF_PAUSED;
			return 0.;
		}, [&](STake&, SEngine& e, uint32_t n, uint64_t, SFrameRec& f) {
			if (how == 0 && n == 551) f.ftime_delta = float_word(e.ftime_delta = 0.1f);
			if (how == 3 && n == 548) f.ftime_delta = float_word(e.ftime_delta -= 0.018f);
			if (how != 2 || n != 549) return;
			f.qpc += 600000;
			e.qpc = f.qpc;
		});
		const std::string what = "X2 gaps: what the timer holds, " + num(how);
		if (how == 0) expect(r, "X2", VR_FINDING, "the frames that are not compared win ", what);
		else expect_no_part(r, "X2", "not compared win", what);
		if (how == 2) expect(r, "X2", VR_FINDING, "the frames that are not compared lose 2", what);
		if (how == 3) expect_no(r, "X2", VR_FINDING, what);
	}
	for (uint32_t late : { 20u, 130u, 500u })
		for (int where = 0; where < 3; ++where) {
			// One hook is late: in the first F behind a new picture mode (0), in the fifth (1), and in the first behind a pause that another one follows (2).
			// The next frame gives the time back.
			const SRun r = x2_take(d, 100, 30, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
				const uint64_t at = (e.qpc - kQpc0) / 10 + 2000;
				const auto turn = [&](bool on) { e.pause(kQpc0 + at * 10, on), a.pause_at(at, on); };
				if (where < 2 && n == 1000) a.picture_at(t - 1000);
				if (where < 2 && n >= 1000 && n < 1030) flags = FRF_PRECACHE;
				if (where == 2 && (n == 990 || n == 1001)) turn(true);
				if (where == 2 && (n == 1000 || n == 1010)) turn(false);
				if (e.paused) flags = FRF_PAUSED;
				return 0.;
			}, [&](STake&, SEngine& e, uint32_t n, uint64_t, SFrameRec& f) {
				if (n != (where == 1 ? 1004u : 1000u)) return;
				f.qpc += late * 10000;
				e.qpc = f.qpc;
			});
			expect_no(r, "X2", VR_FINDING, "X2 gaps: one hook late by " + num(late) + " ms, " + num(uint64_t(where)));
		}
	for (uint32_t fps : { 60u, 200u }) {
		// The hook is late by 20 ms in a frame of the precache, and a pause begins in the next one, which gives the time back.
		const SRun r = x2_take(d, fps, 40, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			const uint64_t at = (e.qpc - kQpc0) / 10 + 500;
			const auto turn = [&](bool on) { e.pause(kQpc0 + at * 10, on), a.pause_at(at, on); };
			if (n == 300) a.quickload_at(t - 1000), e.frame += 10;
			if (n >= 300 && n < 335) flags = FRF_PRECACHE;
			if (n == 321) turn(true);
			if (n == 420) turn(false);
			if (e.paused) flags |= FRF_PAUSED;
			return 0.;
		}, [&](STake&, SEngine& e, uint32_t n, uint64_t, SFrameRec& f) {
			if (n != 320) return;
			f.qpc += 200000;
			e.qpc = f.qpc;
		});
		expect_no(r, "X2", VR_FINDING, "X2 gaps: a late hook in front of a pause, " + num(fps) + " fps");
	}
	for (uint32_t many : { 1u, 9u }) {
		// The hook is late by 20 ms in a frame of the precache, and a quickload follows at once: the frame that gives the time back has no F.
		uint32_t loads = 0, k = 0;
		const SRun r = x2_take(d, 100, 140, [&](STake& a, SEngine& e, uint32_t, uint64_t t, uint32_t& flags) {
			if (++k == 1100) k = 0, ++loads;
			if (!loads || loads > many) return 0.;
			if (k == 500) a.picture_at(t - 1000);
			if (k == 520) a.quickload_at(t - 1000), e.frame += 21;
			if (k >= 500 && k < 540) flags = FRF_PRECACHE;
			// The timers begin anew in the frames that are not here.
			if (k == 520) e.timer_start = kQpc0 + (t - 10000) * 10;
			return 0.;
		}, [&](STake&, SEngine& e, uint32_t, uint64_t, SFrameRec& f) {
			if (k != 519 || !loads || loads > many) return;
			f.qpc += 200000;
			e.qpc = f.qpc;
		});
		const std::string what = "X2 gaps: a late hook in front of a quickload, " + num(many);
		if (many == 1) expect_no(r, "X2", VR_FINDING, what);
		else expect(r, "X2", VR_FINDING, "at pauses and loads the clocks are off QPC by 1", what);
		expect_no_part(r, "X2", "not compared", what);
		expect(r, "X2", VR_LISTED, num(many) + " frames are off QPC; within a second a clock was up to ", what);
	}
	{
		// Runs of 51 frames that are left out, and dwTimeGlobal wins 0.8 ms in each. No window is off by enough, but the mean is.
		uint32_t runs = 0;
		const SRun r = x2_take(d, 100, 200, [&](STake& a, SEngine&, uint32_t n, uint64_t t, uint32_t& flags) {
			if (n % 54 == 0) a.picture_at(t - 1000);
			if (n % 54 < 50) flags = FRF_PRECACHE;
			return 0.;
		}, [&](STake&, SEngine&, uint32_t n, uint64_t, SFrameRec& f) {
			if (n % 54 == 25) ++runs;
			f.time_global += runs * 4 / 5;
		});
		expect(r, "X2", VR_FINDING, " ppm off QPC time over ", "X2 gaps: the rest of a run");
	}
}

// The hook is late in the first F behind a load or a pause, and the frame behind it gives the time back.
static void test_x2_late_first()
{
	const std::wstring d = folder(L"x2_late_first");
	enum EWhere { QUICK, LOAD, PAUSES, QUICK_PAUSE, WHERES };
	static const char* const kWhere[WHERES] = { "a quickload", "a load", "a pause, and the next one follows", "a quickload out of a pause" };
	enum EHow { LATE9, LATE12, LATE32, LATE45, GAME_ALONE, TWICE, GLOBAL_TWICE, FOUR_TIMES, HOWS };
	static const uint32_t kLate[HOWS] = { 9000, 12000, 31500, 45000, 20000, 20000, 20000, 30000 };
	for (int where = 0; where < WHERES; ++where)
		for (int how = 0; how < HOWS; ++how) {
			const SRun r = x2_take(d, 100, 60, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
				const uint32_t k = n % 1200;
				if (how != FOUR_TIMES && n > 1200) return 0.;
				const uint64_t at = (e.qpc - kQpc0) / 10 + 2000;
				const auto turn = [&](bool on) { e.pause(kQpc0 + at * 10, on), a.pause_at(at, on); };
				if (where >= PAUSES && k == 480) turn(true);
				if (where >= PAUSES && k == 500) turn(false);
				if (where == PAUSES && k == 501) turn(true);
				if (where == PAUSES && k == 510) turn(false);
				if (where != PAUSES && k == 500) {
					e.frame += 21;
					if (where == LOAD) a.kernel_at(t - 3000), a.load_steps_at(t - 1000, 9);
					else a.quickload_at(t - 1000);
				}
				if (where != PAUSES && k >= 500 && k < 551) flags = FRF_PRECACHE;
				if (e.paused) flags |= FRF_PAUSED;
				// Once more what the first one lost.
				return how == TWICE && k == (where == PAUSES ? 510u : 523u) ? 0.02 : 0.;
			}, [&](STake&, SEngine& e, uint32_t n, uint64_t, SFrameRec& f) {
				const uint32_t k = n % 1200, first = where == PAUSES ? 500 : 521;
				if (how == GLOBAL_TWICE && n >= first + 5) f.time_global += 20;		// once more, and dwTimeGlobal alone
				if (k != first || (how != FOUR_TIMES && n > 1200)) return;
				f.qpc += kLate[how] * 10;
				e.qpc = f.qpc;
				if (how == GAME_ALONE) e.global_start += kLate[how] * 10;		// dwTimeGlobal gets nothing back
			});
			const std::string what = std::string("X2 late first F: behind ") + kWhere[where] + ", " + num(how);
			// A frame behind a pause is known to have lost its time, so all of it may come back.
			if (how <= LATE32 || (how == LATE45 && where == PAUSES)) expect_no(r, "X2", VR_FINDING, what);
			else if (how == FOUR_TIMES) expect(r, "X2", VR_FINDING, "at pauses and loads the clocks are off QPC by 1", what);
			else expect(r, "X2", VR_FINDING, "not compared", what);
			if (how == LATE9) check(!r.has("X2", VR_LISTED, "are off QPC"), what + ": " + r.all("X2"));
			if (how == LATE12 || how == LATE32) expect(r, "X2", VR_LISTED, "1 frames are off QPC; within a second a clock was up to ", what);
		}
}

// Frames without a level, missing numbers, and what goes back into the sums.
static void test_x2_loads()
{
	const std::wstring d = folder(L"x2_loads");
	const std::string gone = " times a level goes away or is ready again, and no record of a load is there for it, first at ", steps = " frames without a level have physics steps, first at 00:00:0";
	for (int how = 0; how < 9; ++how) {
		// The level is away from 5 to 9 s. Behind a QUICKLOAD (0), a LOADTITLE and a SAVE_LOAD (1), a KERNEL that quits (2), one that starts (3), and a
		// real load (4). With physics steps (5). From 5 to 39 s behind the last LOADSTEP (6); the same with a KERNEL at 20 s (7) or beside a lost record (8).
		const uint64_t to = how >= 6 ? 39 : 9;
		bool was = false;
		STake a;
		a.begin();
		a.menu_steps = how == 5;
		SEngine e;
		play(a, e, 45 * kSecond, 60, [&](uint64_t t, SFrameRec& f, uint32_t&) {
			if (!f.qpc) return;
			const bool away = t > 5 * kSecond && t < to * kSecond;
			if (away) f.flags &= ~uint32_t(FRF_LEVEL_READY);
			const uint64_t at = a.t - 1000;
			const auto kernel = [&](uint8_t kind) { a.kernel_at(at, kind); };
			if (away && !was) {
				if (how == 0) a.quickload_at(at);
				if (how == 1) a.save_load("quick", nullptr);
				if (how >= 2) kernel(how == 2 ? KERNEL_QUIT : how == 3 ? KERNEL_START : KERNEL_DISCONNECT);
				if (how >= 6) a.load_steps.push_back({ a.frames.size(), at });
			}
			if (how == 7 && f.frame == 1200) kernel(KERNEL_DISCONNECT);
			if (how == 8 && f.frame == 1200) a.dropped = 1;
			if (!away && was) a.load_steps.push_back({ a.frames.size(), at });
			was = away;
		});
		a.finish();
		const SRun r = verify(write(d, L"away.srdm", a.bytes()));
		const std::string what = "X2 loads: away, " + num(how);
		if (how < 3) expect(r, "X2", VR_FINDING, "1" + gone + "00:00:05.0", what);
		else if (how == 5) expect(r, "X2", VR_FINDING, steps + "5.0", what);
		else if (how == 6) expect(r, "X2", VR_FINDING, "1 times no level is ready 30 s behind a load, first at 00:00:35.0", what);
		else expect_no(r, "X2", VR_FINDING, what);
	}
	{
		// A real load, and some seconds behind it a frame of the precache, a number that is missing and a level that comes back, without a record of their own.
		const SRun r = x2_take(d, 100, 20, [](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			if (n == 300) a.kernel_at(t - 1000);
			if (n == 310) for (int i = 0; i < 5; ++i) a.load_steps.push_back({ a.frames.size(), t - 1000 });
			if (n == 700) flags = FRF_PRECACHE;
			if (n == 900) a.load_us = 0, ++e.frame, flags = FRF_PRECACHE;
			if (n == 1100) a.kernel_at(t - 1000);
			return 0.;
		}, [](STake&, SEngine&, uint32_t n, uint64_t, SFrameRec& f) {
			if ((n >= 300 && n < 310) || (n >= 1100 && n < 1110)) f.flags &= ~uint32_t(FRF_LEVEL_READY);
		});
		expect(r, "X2", VR_FINDING, "2 times frames are marked as those of a load, and no record of a load is there for it, first at 00:00:07.", "X2 loads: precache long behind a load");
		expect(r, "X2", VR_FINDING, "1 times the number of a frame in a level does not follow", "X2 loads: a missing number long behind a load");
		expect(r, "X2", VR_FINDING, "1" + gone + "00:00:11.", "X2 loads: a level back long behind a load");
	}
	for (int how = 0; how < 9; ++how) {
		// The first F behind a quickload, 21 numbers are missing. dwTimeGlobal is right (0), 20 s ahead (1), 5 ms ahead each time (2); 20 s ahead behind a
		// LOADSTEP (3). In front of one a late hook that this frame gives back (4). A LOADSTEP and the right clock (5). There the load clock of the script
		// player puts it on the next multiple of its period: the take names that player (6), or not (7), and with 20 ms more each time (8).
		int64_t ahead = 0;
		const SRun r = x2_take(d, 100, 40, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			const uint32_t k = n % 300;
			if (k == 100) {
				flags = FRF_PRECACHE;
				if (n == 100 && (how == 6 || how == 8)) a.feature(0);
				if (how == 3 || how >= 5) a.load_steps_at(t - 1000, 1);
				else a.quickload_at(t - 1000);
				e.frame += 21;
				return how == 4 && n == 100 ? 0.008 : 0.;
			}
			return how == 4 && n == 99 ? -0.008 : 0.;
		}, [&](STake&, SEngine&, uint32_t n, uint64_t, SFrameRec& f) {
			if (n % 300 == 121) ahead += how == 1 || how == 3 ? 20000 : how == 2 ? 5 : 0;
			if (n % 300 == 121 && how >= 6) ahead = 131072 - int64_t(f.time_global + ahead) % 131072 + ahead + (how == 8 ? 20 : 0);
			f.time_global += uint32_t(ahead);
		});
		const std::string what = "X2 loads: missing numbers, " + num(how);
		if ((how >= 1 && how <= 3) || how == 8) expect(r, "X2", VR_FINDING, "in the frames that are not compared dwTimeGlobal wins ", what);
		else if (how == 7) expect(r, "X2", VR_FINDING, " times dwTimeGlobal jumps like the load clock of the script player, and the demo does not name that player, first at 00:00:0", what);
		else expect_no(r, "X2", VR_FINDING, what);
		if (how == 7) expect_no_part(r, "X2", "dwTimeGlobal wins", what);
	}
	// The load clock of the script player. It begins 'way' ms in front of a multiple of its period, and stands there until the load ends. A quickload (0), a
	// level change (1), or a load without a level in front (2). The hook is 'late' ms late in the first F behind it, and the next frame gives that back.
	const auto held_clock = [&](int real, uint32_t load, uint32_t way, uint32_t late, bool bit) {
		uint32_t shift = 0;
		bool done = false;
		return x2_take(d, 100, 20, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			if (n == 1 && bit) a.feature(0);
			if (real == 2 && n == 290) a.kernel_at(t - 1000);
			if (n != 300) return 0.;
			flags = FRF_PRECACHE;
			a.load_us = load * 1000;
			if (real) a.kernel_at(t - 1000, KERNEL_START), a.load_steps_at(t - 1000, 12), e.steps = uint32_t(-2), e.frame += 33;
			else a.quickload_at(t - 1000), e.frame += 10;
			return 0.;
		}, [&](STake&, SEngine& e, uint32_t n, uint64_t, SFrameRec& f) {
			const uint32_t held = 3 * 131072;
			if (real == 2 && n >= 290 && n < 300) f.flags &= ~uint32_t(FRF_LEVEL_READY);
			if (n >= 300 && !shift) shift = held - f.time_global;
			f.time_global += n < 300 ? held - way - 3080 : shift;
			if (n < 300 || done) return;
			done = true;
			f.qpc += late * 10000;
			e.qpc = f.qpc;
		});
	};
	for (int real = 0; real < 3; ++real)
		for (uint32_t load : { 1800u, 4500u })
			for (uint32_t way : { 5000u, 1410u, 410u })
				for (uint32_t late : { 0u, 15u })
					for (int bit = 0; bit < 2; ++bit) {
						// So it jumps, or it loses the rest of the load. The take names that player or not.
						const SRun r = held_clock(real, load, way, late, bit != 0);
						const std::string what = "X2 loads: the held clock, " + num(uint64_t(real)) + ", " + num(load) + " ms, " + num(way) + " ms in front, late by " + num(late) + ", "
							+ num(uint64_t(bit));
						if (bit) expect_no(r, "X2", VR_FINDING, what);
						else {
							expect(r, "X2", VR_FINDING, "1 times dwTimeGlobal jumps like the load clock of the script player, and the demo does not name that player", what);
							expect_no_part(r, "X2", "not compared", what);
						}
					}
	for (int real = 0; real < 2; ++real)
		for (uint32_t over : { 15u, 50u, 99u })
			for (uint32_t late : { 0u, 15u })
				for (int bit = 0; bit < 2; ++bit) {
					// The load ends a little behind the multiple: too little for the finding about that clock, and without the player it is a loss as any other.
					const SRun r = held_clock(real, 1800, 1810 - over, late, bit != 0);
					const std::string what = "X2 loads: the held clock, " + num(uint64_t(real)) + ", the load ends " + num(over) + " ms behind, late by " + num(late) + ", " + num(uint64_t(bit));
					if (bit) expect_no(r, "X2", VR_FINDING, what);
					else expect(r, "X2", VR_FINDING, over + late > 101 ? "1 times dwTimeGlobal jumps like the load clock" : "in the frames that are not compared dwTimeGlobal loses ", what);
				}
	for (uint32_t seconds : { 12u, 20u, 40u }) {
		// The hook is late by 15 ms in the first F behind a long load, and the next frame gives that back.
		const SRun r = x2_take(d, 100, 60, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			if (n != 300) return 0.;
			flags = FRF_PRECACHE;
			a.load_us = seconds * kSecond;
			a.kernel_at(t - 1000, KERNEL_START), a.load_steps_at(t - 1000, 12);
			e.steps = uint32_t(-2);
			e.frame += 33;
			return 0.;
		}, [&](STake&, SEngine& e, uint32_t n, uint64_t, SFrameRec& f) {
			if (n != 333) return;
			f.qpc += 150000;
			e.qpc = f.qpc;
		});
		const std::string what = "X2 loads: a late hook behind a long load, " + num(seconds) + " s";
		expect_no(r, "X2", VR_FINDING, what);
		expect(r, "X2", VR_LISTED, "1 frames are off QPC", what);
	}
	for (int how = 0; how < 2; ++how) {
		// Two real level changes: the level goes away for a second, 12 LOADSTEP, 33 numbers, and the world begins at 0. dwTimeGlobal is right (0) or gets 20 s (1).
		uint32_t ahead = 0;
		const SRun r = x2_take(d, 100, 40, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			if (n == 1) a.cvarsnap(0, { { "ph_frequency", "200.00000" }, { "ph_timefactor", "1." } });
			if (n == 1000 || n == 2000) a.kernel_at(t - 1000);
			if (n == 1100 || n == 2100) {
				a.kernel_at(t - 3000, KERNEL_START);
				a.load_steps_at(t - 1000, 12);
				e.steps = uint32_t(-2);
				flags = FRF_PRECACHE;
				if (how) ahead += 20000;
			}
			return 0.;
		}, [&](STake&, SEngine&, uint32_t n, uint64_t, SFrameRec& f) {
			if ((n >= 1000 && n < 1100) || (n >= 2000 && n < 2100)) f.flags &= ~uint32_t(FRF_LEVEL_READY);
			f.frame += n >= 2100 ? 66 : n >= 1100 ? 33 : 0;
			f.time_global += ahead;
		});
		const std::string what = "X2 loads: a level change, " + num(how);
		if (how) expect(r, "X2", VR_FINDING, "in the frames that are not compared dwTimeGlobal wins 39", what);
		else expect_no(r, "X2", VR_FINDING, what);
		if (!how) expect(r, "X2", VR_PASS, " timer events agree with QPC; not compared: 200 without a level, 2 in the precache, 3 others", what);
		check(!r.has("X2", VR_LISTED, "numbers of frames"), what + ", no level before it: " + r.all("X2"));
		expect_no_part(r, "X5", "behind loads", what);
		expect_no(r, "X5", VR_LISTED, what);
	}
	for (int menu = 0; menu < 2; ++menu) {
		// A start that fails: a KERNEL record, six LOADSTEP, and the player stays in the main menu for a minute. Without the flag of the menu it is a finding.
		const SRun r = x2_take(d, 60, 80, [&](STake& a, SEngine&, uint32_t n, uint64_t t, uint32_t& flags) {
			if (n == 300) a.kernel_at(t - 3000, KERNEL_START), a.load_steps_at(t - 1000, 6);
			if (n == 3900) a.kernel_at(t - 3000, KERNEL_START), a.load_steps_at(t - 1000, 6);
			if (menu && n < 3900) flags = FRF_MENU;
			return 0.;
		}, [](STake&, SEngine&, uint32_t n, uint64_t, SFrameRec& f) { if (n < 3900) f.flags &= ~uint32_t(FRF_LEVEL_READY); });
		const std::string what = "X2 loads: a start that fails, " + num(menu);
		if (menu) expect_no(r, "X2", VR_FINDING, what);
		else expect(r, "X2", VR_FINDING, "1 times no level is ready 30 s behind a load", what);
	}
	{
		// A quickload whose record has the time of the F in front of it. It is the reason for the F behind it and for no later one.
		const SRun r = x2_take(d, 100, 20, [](STake& a, SEngine& e, uint32_t n, uint64_t, uint32_t& flags) {
			if (n == 301) a.save_load("quick", nullptr), a.evt.back().t = (e.qpc - kQpc0) / 10;
			if (n == 301 || n == 700) flags = FRF_PRECACHE;
			return 0.;
		});
		expect(r, "X2", VR_FINDING, "1 times frames are marked as those of a load, and no record of a load is there for it, first at 00:00:07.", "X2 loads: a record with the time of the F, long ago");
	}
	for (int how = 0; how < 3; ++how) {
		// Both clocks lose 15 ms in the frame in which the level goes away (0), or is ready again (1), or behind that one (2). Nobody is harmed without a level.
		const SRun r = x2_take(d, 50, 20, [&](STake& a, SEngine&, uint32_t n, uint64_t t, uint32_t& flags) {
			if (n == 300) a.kernel_at(t - 1000);
			if (n == 350) a.load_steps_at(t - 1000, 5);
			if (n == 350 || n == 351) flags = FRF_PRECACHE;
			return n == 300u + how * 50 - (how == 2 ? 49 : 0) ? -0.015 : 0.;
		}, [](STake&, SEngine&, uint32_t n, uint64_t, SFrameRec& f) { if (n >= 300 && n < 350) f.flags &= ~uint32_t(FRF_LEVEL_READY); });
		const std::string what = "X2 loads: time lost at the border of a level, " + num(how);
		if (how == 2) expect(r, "X2", VR_FINDING, "the frames that are not compared lose 15 ms", what);
		else expect_no(r, "X2", VR_FINDING, what);
	}
	const std::wstring shipped = folder(L"x2_loads_shipped");
	write_text(shipped, L"limits.txt", "x2_mean_ratio 0.002\n");
	for (int hidden = 0; hidden < 2; ++hidden) {
		// Once in 11 s a compared frame loses 30 ms, one that is left out wins it back, and a compared one wins it once more. No window is above its limit,
		// the mean is. With one frame that is off by some seconds the mean would be right again (1).
		const SRun r = x2_take(d, 30, 200, [&](STake& a, SEngine&, uint32_t n, uint64_t t, uint32_t& flags) {
			const uint32_t k = n % 330;
			if (k == 102) {
				flags = FRF_PRECACHE;
				a.picture_at(t - 1000);
			}
			return k == 101 ? -0.030 : k == 102 || k == 106 ? 0.030 : 0.;
		}, [&](STake&, SEngine& e, uint32_t n, uint64_t, SFrameRec& f) {
			if (!hidden || n != 3000) return;
			f.qpc += 4000000;
			e.qpc = f.qpc;
			e.timer_start = e.qpc - 30;
			e.global_start += 4000000;
		}, nullptr, shipped.c_str());
		const std::string what = "X2 loads: time that is won twice, the mean, " + num(hidden);
		expect(r, "X2", VR_FINDING, "the mean frame time is ", what);
		if (!hidden) expect(r, "X2", VR_FINDING, "dwTimeGlobal is ", what);
		if (!hidden) check(r.count("X2", VR_FINDING) == 2, what + ", no other line: " + r.all("X2"));
	}
	{
		// The same with 60 ms, which is above x2_pair_us: the mean is that of all of it.
		const SRun r = x2_take(d, 15, 200, [](STake& a, SEngine&, uint32_t n, uint64_t t, uint32_t& flags) {
			const uint32_t k = n % 165;
			if (k == 102) {
				flags = FRF_PRECACHE;
				a.picture_at(t - 1000);
			}
			return k == 101 ? -0.030 - 0.030 : k == 102 ? 0.030 : k == 103 ? 0.030 : k == 106 ? 0.030 : k == 110 ? 0.030 : 0.;
		}, nullptr, nullptr, shipped.c_str());
		expect(r, "X2", VR_FINDING, "the mean frame time is 5", "X2 loads: time that is won twice, 60 ms");
	}
	{
		// A compared stretch loses 28 ms. Then frames without a level lose as much, and one behind them wins 28 ms: it takes what nobody misses.
		const SRun r = x2_take(d, 100, 20, [](STake& a, SEngine&, uint32_t n, uint64_t t, uint32_t&) {
			if (n == 505) a.kernel_at(t - 1000);
			if (n == 511) a.load_steps.push_back({ a.frames.size(), t - 1000 });
			return (n >= 501 && n < 504) || (n >= 506 && n < 509) ? -0.0094 : n == 511 ? 0.0282 : 0.;
		}, [](STake&, SEngine&, uint32_t n, uint64_t, SFrameRec& f) {
			if (n >= 505 && n < 511) f.flags &= ~uint32_t(FRF_LEVEL_READY);
		});
		expect(r, "X2", VR_FINDING, "the frame time is off QPC in 1 windows of 10 s, first at 00:00:00.0 by -28 ms", "X2 loads: what nobody misses is given back first");
		expect_no_part(r, "X2", "not compared win", "X2 loads: what nobody misses is given back first");
	}
	{
		// One frame of the precache behind driven clocks needs no record.
		const SRun r = x2_take(d, 100, 20, [](STake&, SEngine&, uint32_t n, uint64_t, uint32_t& flags) {
			if (n >= 500 && n < 600) flags = FRF_TIMERS_DRIVEN | FRF_DRIVEN_BRANCH;
			if (n == 600) flags = FRF_PRECACHE;
			return 0.;
		});
		expect_no(r, "X2", VR_FINDING, "X2 loads: the precache behind driven clocks");
	}
	{
		// A precache that a second record begins anew, and that one is lost.
		const SRun r = x2_take(d, 20, 20, [](STake& a, SEngine&, uint32_t n, uint64_t t, uint32_t& flags) {
			if (n == 100) a.picture_at(t - 1000);
			if (n == 112) a.dropped = 1;
			if (n >= 100 && n < 172) flags = FRF_PRECACHE;
			return 0.;
		});
		expect_no(r, "X2", VR_FINDING, "X2 loads: a precache with a lost record in it");
	}
}

// QPC of the frames against the times of the records and of the seals.
static void test_qpc_of_the_game()
{
	const std::wstring d = folder(L"qpc_game");
	for (double speed : { 1.5, 1.05, 0.95 })
		for (int how = 0; how < 3; ++how) {
			// QPC runs at another speed for the frames alone (0), for them and the records (1), for everything but the clocks of the seals (2).
			// The game goes on with it, so every frame agrees with its QPC.
			STake a;
			a.begin();
			if (how) {
				a.clocks.qpc_hooked = a.clocks.main_thread_only = true;
				a.clocks.real = [speed](uint64_t t) { return uint64_t(double(t) / speed); };
				if (speed < 1) a.clocks.real = [](uint64_t t) { return t; };		// the recorder's own look at QPC moves its time on
			}
			SEngine e;
			a.follow_hook = how != 0;
			const uint64_t until = 60 * kSecond;
			for (uint64_t t = 7000; t < until; t += 7000) {
				const uint64_t game = uint64_t(double(t) * speed), record = how && speed > 1 ? game : t;
				while (a.t + kSecond <= record) {
					a.t += kSecond;
					a.seal();
				}
				const uint64_t keep = a.t;
				a.t = record;
				a.frame(e.step(kQpc0 + game * 10, 0));
				a.t = keep;
			}
			a.finish();
			const SRun r = verify(write(d, L"game.srdm", a.bytes()));
			const std::string what = "QPC of the game x" + std::to_string(speed) + ", " + num(how);
			if (speed < 1) expect(r, "X2", VR_FINDING, "QPC of the frames is behind the time of their records in ", what);
			else if (!how) expect(r, "X2", VR_FINDING, "frames is ahead of the time of their records, by ", what);
			else {
				expect(r, "X1", VR_FINDING, "is before the time of the seal, by ", what);
				check(!r.has("X1", VR_PASS, ""), what + ": no pass of X1");
			}
		}
	for (double speed : { 1.05, 0.95 }) {
		// The records follow the wrong QPC, and the seals the right one.
		STake a;
		a.begin();
		SEngine e;
		for (uint64_t t = 7000; t < 60 * kSecond; t += 7000) {
			while (a.t + kSecond <= t) {
				a.t += kSecond;
				a.seal();
			}
			const uint64_t keep = a.t, game = uint64_t(double(t) * speed);
			a.t = game;
			a.frame(e.step(kQpc0 + game * 10, 0));
			a.t = keep;
		}
		a.finish();
		expect(verify(write(d, L"records.srdm", a.bytes())), "X2", VR_FINDING, "groups do not lie between the seals around them, by ", "QPC of the game, the records alone x" + std::to_string(speed));
	}
	{
		// Facts that waited: two in a window, for 60 ms. And a seal long behind its time: a recorder that did not run.
		STake a;
		a.begin();
		SEngine e;
		for (int i = 0; i < 2900; ++i) {
			const uint64_t t = (e.qpc - kQpc0) / 10 + (i % 1000 == 500 || i % 1000 == 700 ? 70000 : 10000);
			while (a.t + kSecond <= t) {
				a.t += kSecond;
				a.seal();
			}
			const uint64_t keep = a.t;
			a.t = t + (i % 1000 == 499 || i % 1000 == 699 ? 60000 : 0);		// the thread stood behind its look at QPC
			a.frame(e.step(kQpc0 + t * 10, 0));
			a.t = keep;
		}
		a.finish();
		const SRun r = verify(write(d, L"waited.srdm", a.bytes()));
		expect_no(r, "X2", VR_FINDING, "QPC of the game: facts that waited");
		expect_no(r, "X1", VR_FINDING, "QPC of the game: facts that waited, X1");
	}
}

// A clock that is 5 % too fast and as much too slow in turn, each for so many frames. When both together fit into a stretch, no time is won
// or lost behind them, and they may look like a hook that is late. Longer turns never do.
static void test_x2_turns()
{
	const std::wstring d = folder(L"x2_turns");
	std::string got;
	for (uint32_t frames : { 24u, 48u, 144u }) {
		STake a;
		a.begin();
		SEngine e;
		float before = 0;
		play(a, e, 21 * kSecond, 144, [&](uint64_t, SFrameRec& f, uint32_t&) {
			if (!f.qpc) return;
			float v;
			memcpy(&v, &f.measured, 4);
			v *= f.frame / frames % 2 ? 1.05f : 0.95f;
			memcpy(&f.measured, &v, 4);
			v = 0.1f * before + 0.9f * v;
			memcpy(&f.ftime_delta, &v, 4);
			before = v;
		});
		a.finish();
		got += verify(write(d, L"turns.srdm", a.bytes())).count("X2", VR_FINDING) ? "+" : "-";
	}
	check(got == "+++", "X2 a clock too fast and too slow in turn, for 24 to 144 frames: " + got);
}

// ---------------------------------------------------------------------------------------------
// X8
// ---------------------------------------------------------------------------------------------

static void test_x8()
{
	const std::wstring d = folder(L"x8");
	const std::wstring pol = folder(L"x8_policy");
	write_text(pol, L"cvars.txt", "ph_frequency 100\nph_iterations 18 24\nph_timefactor 1\n");
	const auto base = [](STake& a) {
		a.begin();
		a.cvarsnap(0, { { "ph_frequency", "100.00000" }, { "ph_iterations", "18" }, { "fov", "67.50000" },
			{ "time_factor", "1.00000" }, { "srm_pure", "0" } });
	};
	{
		STake a;
		base(a);
		a.t = 1500000;
		a.cmd("ph_iterations", "24", true, 2, 1);			// from a configuration file, nested
		a.t = 1510000;
		a.cvar("ph_iterations", "24");
		a.cvar("fov", "67.50000", true);				// the scan repeats a known value (another entry): no change
		a.t = 2500000;
		SEvtTimeFactor tf = { 2.0f };
		a.ev(EVT_TIMEFACTOR, tf);						// the game's own writer of time_factor
		a.t = 2510000;
		a.cvar("time_factor", "2.00000");
		a.run_to(4 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"pass.srdm", a.bytes()), pol.c_str());
		expect(r, "X8", VR_PASS, "2 changes, 2 of them after their command or writer", "X8 pass");
		expect_no(r, "X8", VR_FINDING, "X8 pass");
		expect_no(r, "X8", VR_LISTED, "X8 pass");
	}
	{
		STake a;
		a.begin();
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"none.srdm", a.bytes()), pol.c_str());
		expect(r, "X8", VR_UNKNOWN, "no variable records", "X8 unknown without records");
	}
	{
		STake a;
		base(a);
		a.t = 1200000;
		a.cvar("ph_frequency", "200.00000");				// in memory
		a.cvar("fov", "90.00000");						// not watched
		a.t = 1300000;
		a.cmd("ph_iterations", "10", false);				// a disabled command changes nothing
		a.t = 1400000;
		a.cvar("ph_iterations", "10");
		a.run_to(3 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"finding.srdm", a.bytes()), pol.c_str());
		expect(r, "X8", VR_FINDING, "ph_frequency changed to 200.00000 without a command at 00:00:01.2", "X8 finding");
		expect(r, "X8", VR_FINDING, "ph_iterations changed to 10 without a command", "X8 finding: a disabled command");
		expect(r, "X8", VR_LISTED, "1 other values changed without a command: fov", "X8 listed: fov");
		expect(r, "X8", VR_LISTED, "ph_frequency is 200.00000 at 00:00:01.2, outside the allowed values", "X8 listed value");
		expect_no(r, "X8", VR_PASS, "X8 finding");
	}
	{
		// Records were dropped between the two values: unknown, not a finding.
		STake a;
		base(a);
		a.t = 1100000;
		a.gap();
		a.t = 1200000;
		a.cvar("ph_frequency", "50.00000");
		a.run_to(3 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"gap.srdm", a.bytes()), pol.c_str());
		expect(r, "X8", VR_UNKNOWN, "1 value changes where records were dropped", "X8 unknown: dropped records");
		expect_no(r, "X8", VR_FINDING, "X8 gap");
	}
	{
		// A value outside the allowed ones at the take start, set by a command before it: listed only.
		STake a;
		a.begin();
		a.cvarsnap(0, { { "ph_frequency", "150.00000" } });
		a.t = 1000000;
		a.cmd("ph_frequency", "100");
		a.t = 1010000;
		a.cvar("ph_frequency", "100.00000");
		a.run_to(3 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"start.srdm", a.bytes()), pol.c_str());
		expect(r, "X8", VR_LISTED, "ph_frequency is 150.00000 at 00:00:00.0", "X8 listed at the start");
		expect(r, "X8", VR_PASS, "1 changes, 1 of them", "X8 pass beside the listed value");
		expect_no(r, "X8", VR_FINDING, "X8 start");
	}

	// srm_pure stands for the command of every variable, for its next change, as long as the scan needs. Here 4 commands: 60 frames.
	const auto switched = [&](const wchar_t* name, const std::function<void(STake&, SEngine&)>& what) {
		STake a;
		base(a);
		SEngine e;
		play(a, e, 1 * kSecond, 50);
		what(a, e);
		play(a, e, (e.qpc - kQpc0) / 10 / kSecond * kSecond + 2 * kSecond, 50);
		a.finish();
		return verify(write(d, name, a.bytes()), pol.c_str());
	};
	const auto now = [](const SEngine& e) { return (e.qpc - kQpc0) / 10; };
	const auto frames = [&](STake& a, SEngine& e, uint32_t n) { while (n--) play(a, e, now(e) + 20500, 50); };
	const auto at = [&](STake& a, const SEngine& e, const std::function<void()>& what) {		// at the time of the last frame
		const uint64_t keep = a.t;
		a.t = now(e);
		what();
		a.t = keep;
	};
	const auto value = [&](STake& a, SEngine& e, const char* name, const char* text) { at(a, e, [&] { a.cvar(name, text); }); };
	// The scan looks at srm_pure in every frame, behind the other watched commands (kWatch, SrmHooks.cpp).
	const auto command = [&](STake& a, SEngine& e, const char* name, const char* args, bool enabled = true) { at(a, e, [&] { a.cmd(name, args, enabled); }); };
	{
		const SRun r = switched(L"pure.srdm", [&](STake& a, SEngine& e) {
			command(a, e, "srm_pure", "1");
			value(a, e, "ph_iterations", "24");
			value(a, e, "srm_pure", "1");
			value(a, e, "fov", "70.00000");
			frames(a, e, 50);
			value(a, e, "ph_frequency", "50.00000");		// the 51st frame behind the switch, in another group
			command(a, e, "srm_pure", "0");
			value(a, e, "ph_iterations", "18");			// and back
			value(a, e, "srm_pure", "0");
		});
		expect(r, "X8", VR_PASS, "6 changes, 6 of them after their command or writer", "X8 srm_pure");
		expect_no(r, "X8", VR_FINDING, "X8 srm_pure");
		expect(r, "X8", VR_LISTED, "ph_frequency is 50.00000", "X8 srm_pure: the allowed values still count");
		check(r.count("X8", VR_LISTED) == 1, "X8 srm_pure: no other change is listed: " + r.all("X8"));
	}
	{
		const SRun r = switched(L"pure_twice.srdm", [&](STake& a, SEngine& e) {
			command(a, e, "srm_pure", "1");
			value(a, e, "ph_iterations", "24");
			value(a, e, "srm_pure", "1");
			frames(a, e, 5);
			value(a, e, "ph_iterations", "18");			// the second change has no command
		});
		expect(r, "X8", VR_FINDING, "ph_iterations changed to 18 without a command at 00:00:01.", "X8 srm_pure: the next change only");
	}
	{
		const SRun r = switched(L"pure_late.srdm", [&](STake& a, SEngine& e) {
			command(a, e, "srm_pure", "1");
			value(a, e, "srm_pure", "1");
			frames(a, e, 61);
			value(a, e, "ph_iterations", "24");
			frames(a, e, 600);
			command(a, e, "srm_pure", "0");
			value(a, e, "srm_pure", "0");
			frames(a, e, 600);
			value(a, e, "ph_frequency", "50.00000");
		});
		expect(r, "X8", VR_FINDING, "ph_iterations changed to 24 without a command", "X8 srm_pure: too many frames behind it");
		expect(r, "X8", VR_FINDING, "ph_frequency changed to 50.00000 without a command", "X8 srm_pure: far behind it");
	}
	{
		const SRun r = switched(L"pure_not.srdm", [&](STake& a, SEngine& e) {
			value(a, e, "srm_pure", "1");					// its value alone is no command
			value(a, e, "ph_iterations", "24");
			command(a, e, "srm_pure", "1", false);				// refused by the console
			value(a, e, "ph_frequency", "50.00000");
			command(a, e, "srm_pure", "");						// asked for its state
			value(a, e, "ph_iterations", "18");
		});
		check(r.has("X8", VR_FINDING, "ph_iterations changed to 24") && r.has("X8", VR_FINDING, "ph_frequency changed to 50") && r.has("X8", VR_FINDING, "ph_iterations changed to 18"),
			"X8 srm_pure: only an executed switch counts: " + r.all("X8"));
	}
	{
		const SRun r = switched(L"pure_before.srdm", [&](STake& a, SEngine& e) {
			value(a, e, "ph_iterations", "24");			// before the switch
			frames(a, e, 1);
			command(a, e, "srm_pure", "1");
			value(a, e, "srm_pure", "1");
		});
		expect(r, "X8", VR_FINDING, "ph_iterations changed to 24 without a command", "X8 srm_pure: a change before it");
	}
	// The window grows with the number of commands: 800 of them, 50 + 60 frames. The value stands behind frame n + 1.
	const auto many = [&](const wchar_t* name, uint32_t behind, bool lost) {
		STake a;
		a.begin();
		std::vector<std::pair<std::string, std::string>> all = { { "ph_iterations", "18" }, { "srm_pure", "0" } };
		while (all.size() < 800) all.push_back({ "var_" + num(all.size()), "0" });
		a.cvarsnap(0, all);
		SEngine e;
		play(a, e, 1 * kSecond, 50);
		command(a, e, "srm_pure", "1");
		if (lost) at(a, e, [&] { a.gap(); });
		value(a, e, "srm_pure", "1");
		frames(a, e, behind);
		value(a, e, "ph_iterations", "24");
		play(a, e, (e.qpc - kQpc0) / 10 / kSecond * kSecond + 2 * kSecond, 50);
		a.finish();
		return verify(write(d, name, a.bytes()), pol.c_str());
	};
	{
		const SRun r = many(L"many_61.srdm", 61, false);
		expect(r, "X8", VR_PASS, "2 changes, 2 of them", "X8 srm_pure: many commands, 61 frames");
		expect_no(r, "X8", VR_FINDING, "X8 srm_pure: many commands, 61 frames");
	}
	expect(many(L"many_110.srdm", 110, false), "X8", VR_PASS, "2 changes, 2 of them", "X8 srm_pure: the last frame of the window");
	expect(many(L"many_111.srdm", 111, false), "X8", VR_FINDING, "ph_iterations changed to 24 without a command", "X8 srm_pure: one frame behind it");
	{
		const SRun r = many(L"many_lost.srdm", 111, true);
		expect(r, "X8", VR_UNKNOWN, "1 value changes where records were dropped", "X8 srm_pure: a late change where records were lost");
		expect_no(r, "X8", VR_FINDING, "X8 srm_pure: a late change where records were lost");
	}
	{
		// The value was read again behind the switch: that was the look that the switch explains.
		const SRun r = switched(L"pure_seen.srdm", [&](STake& a, SEngine& e) {
			command(a, e, "srm_pure", "1");
			value(a, e, "srm_pure", "1");
			frames(a, e, 2);
			value(a, e, "ph_iterations", "18");
			frames(a, e, 2);
			value(a, e, "ph_iterations", "24");
		});
		expect(r, "X8", VR_FINDING, "ph_iterations changed to 24 without a command", "X8 srm_pure: looked at behind it, changed later");
	}
	{
		// Frames that are not kept any more: far more than any window behind the switch.
		const SRun r = switched(L"pure_far.srdm", [&](STake& a, SEngine& e) {
			command(a, e, "srm_pure", "1");
			value(a, e, "srm_pure", "1");
			play(a, e, now(e) + 40 * kSecond, 50);
			value(a, e, "ph_iterations", "24");
		});
		expect(r, "X8", VR_FINDING, "ph_iterations changed to 24 without a command", "X8 srm_pure: 2000 frames behind it");
	}
	// A typed srm_pure that switches nothing explains nothing.
	for (int how = 0; how < 9; ++how) {
		static const char* const what[] = { "it was 0 before", "it was 1 before, in the same frame as the command that switched", "the value comes late, in time",
			"the value comes behind the window", "its record was lost", "typed twice, both in one frame", "the change in front of the command that switches",
			"typed again behind the switch", "refused first, then switched" };
		const SRun r = switched((L"pure_nothing_" + std::to_wstring(how) + L".srdm").c_str(), [&](STake& a, SEngine& e) {
			switch (how) {
			case 0:
				command(a, e, "srm_pure", "0");
				value(a, e, "ph_iterations", "24");
				break;
			case 1:
				command(a, e, "srm_pure", "1");
				value(a, e, "srm_pure", "1");
				frames(a, e, 70);
				command(a, e, "srm_pure", "1");
				frames(a, e, 3);
				value(a, e, "ph_iterations", "24");
				break;
			case 2:
				command(a, e, "srm_pure", "1");
				frames(a, e, 2);
				value(a, e, "ph_iterations", "24");
				frames(a, e, 55);						// in the next group
				value(a, e, "srm_pure", "1");
				break;
			case 3:
				command(a, e, "srm_pure", "1");
				frames(a, e, 2);
				value(a, e, "ph_iterations", "24");
				frames(a, e, 62);
				value(a, e, "srm_pure", "1");
				break;
			case 4:
				command(a, e, "srm_pure", "1");
				value(a, e, "ph_iterations", "24");
				frames(a, e, 1);
				at(a, e, [&] { a.gap(); });
				break;
			case 5:
				command(a, e, "srm_pure", "1");
				command(a, e, "srm_pure", "1");
				value(a, e, "ph_iterations", "24");
				value(a, e, "srm_pure", "1");
				break;
			case 6:
				command(a, e, "srm_pure", "0");
				frames(a, e, 1);
				value(a, e, "ph_iterations", "24");
				frames(a, e, 1);
				command(a, e, "srm_pure", "1");
				value(a, e, "srm_pure", "1");
				break;
			case 7:
				command(a, e, "srm_pure", "1");
				value(a, e, "srm_pure", "1");
				frames(a, e, 2);
				command(a, e, "srm_pure", "1");
				frames(a, e, 20);
				value(a, e, "ph_iterations", "24");		// the round robin comes to it now
				break;
			case 8:
				command(a, e, "srm_pure", "1");
				frames(a, e, 10);
				command(a, e, "srm_pure", "1");
				value(a, e, "ph_iterations", "24");
				value(a, e, "srm_pure", "1");
				break;
			}
		});
		const std::string name = std::string("X8 srm_pure that switches nothing: ") + what[how];
		const bool finding = how == 0 || how == 1 || how == 3 || how == 6;
		if (finding) expect(r, "X8", VR_FINDING, "ph_iterations changed to 24 without a command", name);
		else expect_no(r, "X8", VR_FINDING, name);
		if (how == 4) expect(r, "X8", VR_UNKNOWN, "1 value changes where records were dropped", name);
		else expect_no(r, "X8", VR_UNKNOWN, name);
	}
	for (int how = 0; how < 3; ++how) {
		// The take ends right behind the change: closed, or cut there, or cut a frame later.
		STake a;
		base(a);
		SEngine e;
		play(a, e, 1 * kSecond, 50);
		command(a, e, "srm_pure", "1");
		value(a, e, "ph_iterations", "24");
		if (how == 2) frames(a, e, 1);
		a.seal();
		if (!how) a.finish();
		const SRun r = verify(write(d, (L"pure_cut_" + std::to_wstring(how) + L".srdm").c_str(), a.bytes()), pol.c_str());
		if (how == 1) {
			expect(r, "X8", VR_UNKNOWN, "1 value changes behind srm_pure, whose own value", "X8 srm_pure: cut behind the change");
			expect_no(r, "X8", VR_FINDING, "X8 srm_pure: cut behind the change");
		} else
			expect(r, "X8", VR_FINDING, "ph_iterations changed to 24 without a command", "X8 srm_pure: the end, no value");
	}
	for (int how = 0; how < 4; ++how) {
		// The command may stand in a block of events that cannot be read; one behind the change tells nothing about it.
		static const char* const what[] = { "in front of the change", "behind the change", "in front of the value before", "behind a change that waits" };
		STake a;
		base(a);
		const auto bad = [&] { a.put(make_block(BT_EVT, 0, a.seq(), a.t, 1, Bytes(10, 0xFF))); };
		a.run_to(2 * kSecond);
		if (how == 2) {
			bad();
			a.t += 1000;
			a.cvar("ph_iterations", "18");
			a.run_to(3 * kSecond);
		}
		if (how == 0) bad();
		a.t += 1000;
		if (how == 3) a.cmd("srm_pure", "1");
		a.cvar("ph_iterations", "24");
		a.run_to(4 * kSecond);
		if (how == 1 || how == 3) bad();
		a.run_to(6 * kSecond);
		a.finish();
		const SRun r = verify(write(d, (L"unread_" + std::to_wstring(how) + L".srdm").c_str(), a.bytes()), pol.c_str());
		const std::string name = std::string("X8 a block that cannot be read ") + what[how];
		if (how == 0 || how == 3) {
			expect(r, "X8", VR_UNKNOWN, "1 value changes where blocks cannot be read", name);
			expect_no(r, "X8", VR_FINDING, name);
		} else {
			expect(r, "X8", VR_FINDING, "ph_iterations changed to 24 without a command", name);
			expect_no(r, "X8", VR_UNKNOWN, name);
		}
	}
}

static void test_x8_order()
{
	const std::wstring d = folder(L"x8_order");
	const std::wstring pol = folder(L"x8_order_policy");
	write_text(pol, L"cvars.txt", "ph_iterations 18 24\n");
	for (int how = 0; how < 3; ++how) {
		static const char* const what[] = { "a command recorded behind the change, of the same time", "a command recorded in front of it, of the same time",
			"names in other cases and in any order" };
		STake a;
		a.begin();
		a.cvarsnap(0, { { "zz_last", "1" }, { "ph_iterations", "18" }, { "PH_iter", "1" }, { "aa_first", "1" }, { "ph_iterations_more", "1" }, { "srm_pure", "0" } });
		a.run_to(2 * kSecond);
		a.t += 1000;
		if (how == 2) {
			for (const char* name : { "AA_first", "ph_ITER", "PH_Iterations", "Ph_Iterations_More", "ZZ_LAST" }) {
				a.cmd(name, "24");
				a.cvar(name, "24");
			}
		} else {
			a.cmd("srm_pure", "1");					// this one switches nothing
			if (how == 1) a.cmd("srm_pure", "1");
			a.cvar("ph_iterations", "24");
			if (how == 0) a.cmd("srm_pure", "1");
			a.cvar("srm_pure", "1");
		}
		a.run_to(5 * kSecond);
		a.finish();
		const SRun r = verify(write(d, (L"order_" + std::to_wstring(how) + L".srdm").c_str(), a.bytes()), pol.c_str());
		const std::string name = std::string("X8 ") + what[how];
		if (how == 0) {
			expect(r, "X8", VR_FINDING, "ph_iterations changed to 24 without a command", name);
			continue;
		}
		expect_no(r, "X8", VR_FINDING, name);
		expect(r, "X8", VR_PASS, how == 1 ? "2 changes, 2 of them" : "5 changes, 5 of them", name);
	}
}

// Processor time of this program, so that a busy PC does not count.
static uint64_t processor_ms()
{
	FILETIME created, exited, kernel, user;
	if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return 0;
	const auto ms = [](const FILETIME& t) { return ((uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 10000; };
	return ms(kernel) + ms(user);
}

// Files of a few KB that ask X8 for as much work as they can.
static void test_x8_work()
{
	const std::wstring d = folder(L"x8_work");
	const uint32_t kN = 100000;
	const int kSeals = 1000;		// the check of a seal costs time too, and that must stay far below the limit
	for (int how = 0; how < 12; ++how) {
		static const char* const what[] = { "commands and changes in turn", "all commands, then all changes", "commands that all switch, then changes",
			"changes that wait, under many seals", "4000 variables, all records of the last", "4200 variables, all records of the last",
			"4000 variables, records of the time factor", "4000 variables, new ids of the last", "changes that wait, under many seals with a command of the same time",
			"more changes than can wait", "more commands than there is room for", "more frames than there is room for" };
		STake a;
		a.begin();
		std::vector<std::pair<std::string, std::string>> all = { { "srm_pure", "0" } };
		const size_t names = how == 4 || how == 6 || how == 7 ? 4000 : how == 5 ? 4200 : 0;
		if (how == 5) all.push_back({ "fov", "18" });				// the last name finds no place
		while (all.size() < names) all.push_back({ "a_long_name_of_a_variable_" + num(all.size()), "0" });
		all.push_back({ how == 5 ? "one_more" : "fov", "18" });
		for (size_t i = 0; i < all.size(); i += 1000)
			a.cvarsnap(0, std::vector<std::pair<std::string, std::string>>(all.begin() + i, all.begin() + (std::min)(all.size(), i + 1000)));
		a.t = kSecond;
		a.seal();
		const uint32_t pure = a.id(DK_COMMAND, "srm_pure"), fov = a.id(DK_COMMAND, "fov"), one = a.id(DK_TEXT, "1"), text[2] = { a.id(DK_TEXT, "18"), a.id(DK_TEXT, "24") },
			pures[2] = { a.id(DK_TEXT, "0"), one };
		uint8_t body[64];
		uint32_t changes = 0;
		const auto add = [&](uint8_t type, size_t n) {
			a.evt.push_back({ a.t, type, Bytes(body, body + n) });
			if (a.evt.size() >= 40000) a.flush();
		};
		const auto command = [&] {
			SEvtCmd c = {};
			c.name = pure;
			c.args = one;
			c.enabled = 1;
			++a.t;
			add(EVT_CMD, Encode(c, body, sizeof(body)));
		};
		const auto change = [&] {
			const SEvtCvar v = { fov, text[++changes & 1] };
			++a.t;
			add(EVT_CVAR, Encode(v, body, sizeof(body)));
		};
		if (how == 0) for (uint32_t i = 0; i < kN; ++i) { command(); change(); }
		if (how == 1 || how == 2) {
			for (uint32_t i = 0; i < kN; ++i) {
				command();
				const SEvtCvar v = { pure, pures[~i & 1] };
				if (how == 2) add(EVT_CVAR, Encode(v, body, sizeof(body)));
			}
			// All at one time, so that no change is the look before the next one.
			const uint64_t t = a.t + 1;
			for (uint32_t i = 0; i < kN; ++i) { change(); a.t = t; }
			++a.t;
			command();
		}
		if (how == 4) {
			command();
			for (uint32_t i = 0; i < kN; ++i) change();
		}
		if (how == 3 || how == 9) {
			// All at the time of the command: a change whose value before is younger than that does not wait.
			command();
			const uint64_t t = a.t;
			for (uint32_t i = 0; i < (how == 3 ? 10 : 11) * kN; ++i) { a.t = t - 1; change(); }
		}
		if (how == 5) {
			change();
			for (uint32_t i = 0; i < 4 * kN; ++i) {
				const SEvtCvar v = { a.id(DK_COMMAND, "one_more"), text[i & 1] };
				++a.t;
				add(EVT_CVAR, Encode(v, body, sizeof(body)));
			}
		}
		if (how == 6) {
			change();
			for (uint32_t i = 0; i < 10 * kN; ++i) {
				const SEvtTimeFactor v = { 1.f };
				++a.t;
				add(EVT_TIMEFACTOR, Encode(v, body, sizeof(body)));
			}
		}
		if (how == 7) {
			change();
			const std::string last = all[all.size() - 2].first;
			for (uint32_t i = 0; i < kN; ++i) {
				const SEvtCvar v = { a.id(DK_COMMAND, last, true), text[i & 1] };
				++a.t;
				add(EVT_CVAR, Encode(v, body, sizeof(body)));
				if (a.evt.size() >= 5000) a.flush();		// a new name for each does not go into a block of 40000
			}
		}
		if (how == 8) {
			command();
			const uint64_t t = a.t;
			for (uint32_t i = 0; i < 10 * kN; ++i) { a.t = t - 1; change(); }
			for (int i = 0; i < kSeals; ++i) { a.seal(); a.t = t - 1; command(); }
		}
		if (how == 10) {
			for (uint32_t i = 0; i < 11 * kN; ++i) command();
			change();
		}
		if (how == 11) {
			command();
			a.flush();
			SEngine e;
			for (uint32_t i = 0; i < 11 * kN; ++i) {
				++a.t;
				a.frame(e.step(kQpc0 + a.t * 10, 0));
				if (a.frames.size() >= 10000) a.flush();
			}
			change();
		}
		for (int i = 0; how == 3 && i < kSeals; ++i) { a.t += 20; a.seal(); }
		a.t += kSecond;
		a.seal();
		a.finish();
		const Bytes file = a.bytes();
		const std::wstring path = write(d, L"work.srdm", file);
		const uint64_t start = processor_ms();
		const SRun r = verify_once(path, 0, 0);
		const uint64_t ms = processor_ms() - start;
		printf("  X8, %s: %zu bytes, %llu ms\n", what[how], file.size(), ms);
		// Behind a command that found no room nobody knows whether that one explains a change.
		check((how == 10 ? r.has("X8", VR_UNKNOWN, "1 value changes behind commands that this program had no room for") : r.has("X8", VR_LISTED, "fov")) && ms < 3000, std::string("X8 work: ") + what[how] + " in " + num(ms) + " ms: " + r.all("X8").substr(0, 200));
		check(r.has("X8", VR_UNKNOWN, "too many commands, changes or frames behind srm_pure") == (how >= 9), std::string("X8 work, no room: ") + what[how] + ": " + r.all("X8").substr(0, 300));
		check(r.has("X8", VR_UNKNOWN, "more than 4096 commands") == (how == 5), std::string("X8 work, no room for a name: ") + what[how] + ": " + r.all("X8").substr(0, 300));
	}
}

// ---------------------------------------------------------------------------------------------
// X9
// ---------------------------------------------------------------------------------------------

static void test_x9()
{
	const std::wstring d = folder(L"x9");
	const SSha256 s1 = hash_of("save one"), s2 = hash_of("save two"), s3 = hash_of("save three");
	{
		STake a;
		a.begin();
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"none.srdm", a.bytes()));
		expect(r, "X9", VR_PASS, "no save was loaded in the take", "X9 pass without loads");
	}
	{
		// What could not be read is not said to be without a load. X12 is the same with the take before.
		STake a;
		a.begin(SHeadOptions(), 0, 1);
		a.run_to(2 * kSecond);
		a.put(make_block(BT_EVT, 0, a.seq(), a.t, 1, Bytes(10, 0xFF)));
		a.run_to(3 * kSecond);
		a.finish();
		SRun r = verify(write(d, L"bad_block.srdm", a.bytes()));
		expect(r, "X9", VR_UNKNOWN, "1 blocks cannot be read; whether a save was loaded is not known", "X9 a block that cannot be read");
		expect_no(r, "X9", VR_PASS, "X9 a block that cannot be read");
		expect(r, "X12", VR_FINDING, "names no take before it", "X12 with a HEAD");
		for (int how = 0; how < 4; ++how) {
			Bytes b = a.bytes();
			if (how == 3) b.resize(64 + 40 + 100);				// the file ends inside it
			if (how == 0) b[64 + 40 + 10] ^= 1;				// its payload
			if (how == 1) b[64 + 4] ^= 0x7F;					// its type
			if (how == 2) b.erase(b.begin() + 64, b.begin() + 64 + a.blocks[0].size());
			r = verify(write(d, (L"no_head_" + std::to_wstring(how) + L".srdm").c_str(), b));
			const std::string what = "no HEAD, " + num(how);
			expect_no(r, "X12", VR_FINDING, "X12 " + what);
			expect_no(r, "X12", VR_PASS, "X12 " + what);
			expect(r, "X12", VR_UNKNOWN, "no readable HEAD; which take it names before it is not known", "X12 " + what);
			expect(r, "X9", VR_UNKNOWN, "no seal; whether a save was loaded is not known", "X9 " + what);
			expect(r, "X18", VR_UNKNOWN, "no readable HEAD", "X18 " + what);
			check(r.report.find("Signatures  unknown: the file has no readable HEAD\n") != std::string::npos && r.report.find("TAS         unknown") != std::string::npos &&
				r.count("X9", VR_PASS) + r.count("X10", VR_PASS) + r.count("X11", VR_PASS) + r.count("X12", VR_PASS) + r.count("X16", VR_PASS) + r.count("X18", VR_PASS) == 0,
				what + ": " + r.report);
		}
	}
	{
		STake a;
		a.begin();
		a.run_to(2 * kSecond);
		const SRun r = verify(write(d, L"open.srdm.part", a.bytes()));
		expect(r, "X9", VR_PASS, "no save was loaded up to the last seal", "X9 of a file that is not closed");
	}
	for (int how = 0; how < 6; ++how) {
		// A load that no SAVE_LOAD names (takes from before that hook): not known. A new game and a save that the game
		// wrote are no load.
		STake a;
		a.begin();
		a.t = 500000;
		if (how == 2) {
			SEvtQuickLoad q = { a.id(DK_SAVE, "quick") };
			a.ev(EVT_QUICKLOAD, q);
		} else if (how == 3) {		// "load" on the same level leaves nothing but the opened file
			a.file("$game_saves$\\quick.sav", FC_SAVE, s1);
		} else if (how == 5) {
			a.save_written("quick", s1);
		} else {
			SEvtKernel k = { KERNEL_START, a.id(DK_TEXT, how == 0 ? "cnpptower/single/alife/load" : how == 1 ? "all/single/alife/new"
				: "cnpptower/single/alife"), 0 };
			a.ev(EVT_KERNEL, k);
		}
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"unnamed.srdm", a.bytes()));
		expect(r, "X9", how == 1 || how == 5 ? VR_PASS : VR_UNKNOWN, how == 1 || how == 5 ? "no save was loaded"
			: how == 3 ? "traces of a load that no record names, first at 00:00:00.5" : "(starts with a save: 1, saves read: 0)",
			"X9: a load without its record, " + num(how));
		check(r.count("X9", VR_PASS) + r.count("X9", VR_UNKNOWN) == 1, "X9: one line: " + r.all("X9"));
	}
	for (int how = 0; how < 3; ++how) {
		// The take of a build with the hooks of xrGame (MENU): the load dialog read the header of a save, nothing was loaded
		// (0). When records are lost (1), a SAVE_LOAD may be one of them; a start with a save (2) is a trace as before.
		STake a;
		a.begin();
		a.t = 300000;
		SEvtMenu on = { true };
		a.ev(EVT_MENU, on);
		a.t = 500000;
		a.file("$game_saves$\\quick.sav", FC_SAVE, s1);
		if (how == 1) a.gap();
		a.t = 600000;
		SEvtKernel k = { KERNEL_START, a.id(DK_TEXT, "quick/single/alife/load"), 0 };
		if (how == 2) a.ev(EVT_KERNEL, k);
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"dialog.srdm", a.bytes()));
		expect(r, "X9", how ? VR_UNKNOWN : VR_PASS, !how ? "no save was loaded" : how == 1
			? "traces of a load that no record names, first at 00:00:00.5 (starts with a save: 0, saves read: 1)"
			: "traces of a load that no record names, first at 00:00:00.6 (starts with a save: 1, saves read: 1)", "X9: a save that the load dialog read, " + num(how));
		check(r.count("X9", VR_PASS) + r.count("X9", VR_UNKNOWN) == 1, "X9 dialog: one line: " + r.all("X9"));
	}
	{
		STake a;
		a.begin();
		a.t = 500000;
		a.save_written("quick", s1);
		a.run_to(2 * kSecond);
		a.t = 2500000;
		a.save_load("quick", &s1);
		a.run_to(4 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"pass.srdm", a.bytes()));
		expect(r, "X9", VR_PASS, "1 loaded saves: 1 written in this take, 0 in 0 earlier", "X9 pass");
	}
	{
		STake a;
		a.begin();
		a.t = 500000;
		a.save_load("prepared", &s2);						// listed
		a.save_load("nohash", nullptr);						// unknown
		a.save_load("locked", &s3, HASH_UNREADABLE);		// unknown
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"outside.srdm", a.bytes()));
		expect(r, "X9", VR_LISTED, "save from outside the recording: prepared at 00:00:00.5", "X9 listed");
		expect(r, "X9", VR_UNKNOWN, "save nohash loaded at 00:00:00.5 without a hash", "X9 unknown: no reference");
		expect(r, "X9", VR_UNKNOWN, "save locked loaded", "X9 unknown: unreadable");
		expect_no(r, "X9", VR_FINDING, "X9 is never a finding");
	}
	{
		// Odd and honest: the save was written in the take before of the same process run. A take of another
		// process that wrote the same bytes does not count.
		const std::wstring links = folder(L"x9_links");
		uint8_t process[16];
		RandomBytes(process, 16);
		STake t0;
		t0.begin(SHeadOptions(), process, 0);
		t0.t = 500000;
		t0.save_written("quick", s1);
		t0.run_to(2 * kSecond);
		t0.finish();
		write(links, L"t0.srdm", t0.bytes());
		STake other;
		other.begin();
		other.t = 500000;
		other.save_written("quick2", s2);
		other.run_to(2 * kSecond);
		other.finish();
		write(links, L"other.srdm", other.bytes());
		STake t1;
		t1.begin(SHeadOptions(), process, 1);
		t1.t = 500000;
		t1.save_load("quick", &s1);
		t1.save_load("quick2", &s2);
		t1.run_to(2 * kSecond);
		t1.finish();
		const SRun r = verify(write(links, L"t1.srdm", t1.bytes()));
		expect(r, "X9", VR_LISTED, "save from outside the recording: quick2", "X9: another process's save is listed");
		check(!r.has("X9", VR_LISTED, "recording: quick at"), "X9: the take before's save is not listed: " + r.all("X9"));
		// Without the other process's save the take passes, naming the earlier take.
		STake t2;
		t2.begin(SHeadOptions(), process, 1);
		t2.t = 500000;
		t2.save_load("quick", &s1);
		t2.run_to(2 * kSecond);
		t2.finish();
		const SRun s = verify(write(links, L"t2.srdm", t2.bytes()));
		expect(s, "X9", VR_PASS, "1 loaded saves: 0 written in this take, 1 in 1 earlier takes", "X9 pass by the take before");
	}
	{
		// Review m0-w4-r1 finding 3: the recorder writes SAVE_LOAD with open reference 0 (the save hook does not know
		// the ledger's reference). X9 links it to the last OPEN of class 11 before it whose name ends in \<save>.sav.
		STake a;
		a.begin();
		const auto load0 = [&](const std::string& save) {
			SEvtSaveLoad l = { a.id(DK_SAVE, save), 0 };
			a.ev(EVT_SAVE_LOAD, l);
		};
		a.t = 300000;
		a.save_written("quick", s1);
		a.t = 500000;
		a.file("$app_data_root$\\savedgames\\quick.sav", FC_SAVE, s2);		// an older open of the same save
		a.t = 600000;
		a.file("$app_data_root$\\savedgames\\Quick.SAV", FC_SAVE, s1);		// the load's own open, case folded
		a.file("$app_data_root$\\savedgames\\myquick.sav", FC_SAVE, s3);	// another save whose name ends alike
		load0("quick");														// written in this take: pass
		a.t = 700000;
		a.file("$app_data_root$\\savedgames\\prepared.sav", FC_SAVE, s2);
		load0("prepared");													// from outside: listed
		a.t = 800000;
		load0("nowhere");													// no open: unknown
		a.t = 900000;
		load0("later");
		a.t = 950000;
		a.file("$app_data_root$\\savedgames\\later.sav", FC_SAVE, s3);		// after the load: no link
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"ref0.srdm", a.bytes()), 0, folder(L"x9_empty0").c_str());
		expect(r, "X9", VR_LISTED, "save from outside the recording: prepared at 00:00:00.7", "X9 ref 0: listed");
		expect(r, "X9", VR_UNKNOWN, "save nowhere loaded at 00:00:00.8 without a hash", "X9 ref 0: no open");
		expect(r, "X9", VR_UNKNOWN, "save later loaded at 00:00:00.9 without a hash", "X9 ref 0: open after the load");
		check(!r.has("X9", VR_LISTED, "quick"), "X9 ref 0: quick linked to its own open: " + r.all("X9"));
		check(!r.has("X9", VR_UNKNOWN, "save quick"), "X9 ref 0: quick has a hash: " + r.all("X9"));
	}
	enum { CHANGED, WRITTEN_BEFORE, WRITTEN_AFTER, OTHER_WRITTEN, WRITTEN_BETWEEN, KNOWN_CONTENT, WRITTEN_CHANGED, GONE, CASES };
	for (int by_ref = 0; by_ref < 2; ++by_ref)
		for (int how = 0; how < CASES; ++how) {
			// The file was not as the game had registered it: its hash counts, unless the game wrote that save between the OPEN and the HASH.
			STake a;
			a.begin();
			const std::string load = "$app_data_root$\\savedgames\\quick.sav", same = "$app_data_root$\\savedgames\\Quick.SAV";
			a.t = 300000;
			if (how == WRITTEN_BEFORE) a.file(same, FC_SAVE, s1, HASH_EXACT, OPF_WRITTEN);
			if (how == KNOWN_CONTENT) a.save_written("kept", s2);
			// What stands in the file that the game wrote is not what the game wrote.
			if (how == WRITTEN_CHANGED) a.file("$app_data_root$\\savedgames\\kept.sav", FC_SAVE, s2, HASH_CHANGED, OPF_WRITTEN);
			a.t = 500000;
			a.open_only(load, FC_SAVE, 0, 1000);
			SLedgerHash hh = {};
			hh.ref = a.open_ref - 1;
			hh.status = how == GONE ? HASH_UNREADABLE : HASH_CHANGED;
			hh.hash = s2;
			SEvtSaveLoad l = { a.id(DK_SAVE, "quick"), by_ref ? hh.ref : 0 };
			a.ev(EVT_SAVE_LOAD, l);
			a.t = 600000;
			if (how == WRITTEN_BETWEEN) a.file(same, FC_SAVE, s1, HASH_EXACT, OPF_WRITTEN);
			if (how == OTHER_WRITTEN) a.file("$app_data_root$\\savedgames\\quick2.sav", FC_SAVE, s1, HASH_EXACT, OPF_WRITTEN);
			a.t = 700000;
			a.rec(a.ledger, LEDGER_HASH, hh);
			a.t = 800000;
			if (how == WRITTEN_AFTER) a.file(same, FC_SAVE, s1, HASH_EXACT, OPF_WRITTEN);
			a.run_to(2 * kSecond);
			a.finish();
			const SRun r = verify(write(d, L"changed.srdm", a.bytes()), 0, folder(L"x9_empty_changed").c_str());
			const std::string what = "X9: a save that changed, case " + num(how) + (by_ref ? " by reference" : " by name");
			if (how == WRITTEN_BETWEEN || how == GONE) expect(r, "X9", VR_UNKNOWN, "save quick loaded at 00:00:00.5 without a hash", what);
			else if (how == KNOWN_CONTENT) expect(r, "X9", VR_PASS, "1 loaded saves: 1 written in this take", what);
			else expect(r, "X9", VR_LISTED, "save from outside the recording: quick at 00:00:00.5", what);
			check(r.count("X9", VR_UNKNOWN) + r.count("X9", VR_LISTED) + r.count("X9", VR_PASS) == 1, what + ", one line: " + r.all("X9"));
		}
	{
		// A save loaded before it was written in the same take is from outside.
		STake a;
		a.begin();
		a.t = 300000;
		a.save_load("quick", &s1);
		a.t = 600000;
		a.save_written("quick", s1);
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"order.srdm", a.bytes()), 0, folder(L"x9_empty").c_str());
		expect(r, "X9", VR_LISTED, "save from outside the recording: quick", "X9: loaded before written");
	}
	{
		// Review close-2026-12-15 A3: the link by name of loads without an open reference was a loop of loads times
		// opens (8192 x 8192 took 1.85 s, 65 536 x 65 536 about two minutes). 8192 loads, each after its own open of
		// another save, must link right and fast.
		STake a;
		a.begin();
		const uint32_t kN = 8192;
		for (uint32_t i = 0; i < kN; ++i) {
			if (i && i % 1024 == 0)
				a.run_to(a.t + kSecond);
			const std::string save = "s" + std::to_string(i);
			a.file("$app_data_root$\\savedgames\\" + save + ".sav", FC_SAVE, hash_of(save));
			SEvtSaveLoad l = { a.id(DK_SAVE, save), 0 };
			a.ev(EVT_SAVE_LOAD, l);
		}
		a.run_to(a.t + 2 * kSecond);
		a.finish();
		const std::wstring path = write(d, L"many.srdm", a.bytes());
		LARGE_INTEGER f, t0, t1;
		QueryPerformanceFrequency(&f);
		QueryPerformanceCounter(&t0);
		const SRun r = verify(path, 0, folder(L"x9_empty_many").c_str());
		QueryPerformanceCounter(&t1);
		const double ms = double(t1.QuadPart - t0.QuadPart) * 1000.0 / double(f.QuadPart);
		printf("  X9, 8192 loads by name, verified twice: %.0f ms\n", ms);
		expect(r, "X9", VR_LISTED, "8186 more saves from outside the recording", "X9: many loads linked");
		expect_no(r, "X9", VR_UNKNOWN, "X9: many loads all have a hash");
		check(ms < 1500.0, "X9: 8192 loads by name verified twice in " + std::to_string(int(ms)) + " ms");
	}
	{
		// Review close-2026-12-15-r2 R2-A3: the hash of a reference, the search of the written saves and the entry of a
		// reference were loops over all references and writes (2048 saves written and loaded: 0.8 s, growing with the
		// cube). 4096 saves written and loaded in this take, 2048 loaded that the take before wrote, 4096 other files
		// hashed in between (references that X9 does not follow), one save from outside.
		const std::wstring links = folder(L"x9_links_many");
		uint8_t process[16];
		RandomBytes(process, 16);
		const uint32_t kN = 4096, kE = 2048;
		STake t0;
		t0.begin(SHeadOptions(), process, 0);
		for (uint32_t i = 0; i < kE; ++i) {
			if (i && i % 512 == 0)
				t0.run_to(t0.t + kSecond);
			t0.save_written("e" + std::to_string(i), hash_of("e" + std::to_string(i)));
		}
		t0.run_to(t0.t + 2 * kSecond);
		t0.finish();
		write(links, L"t0.srdm", t0.bytes());
		STake a;
		a.begin(SHeadOptions(), process, 1);
		for (uint32_t i = 0; i < kN; ++i) {
			if (i && i % 512 == 0)
				a.run_to(a.t + kSecond);
			const std::string s = "s" + std::to_string(i);
			a.file("$game_config$\\f" + std::to_string(i) + ".ltx", FC_CONFIG, hash_of("f" + std::to_string(i)));
			a.save_written(s, hash_of(s));
		}
		a.run_to(a.t + kSecond);
		for (uint32_t i = 0; i < kN + kE; ++i) {
			if (i && i % 512 == 0)
				a.run_to(a.t + kSecond);
			const std::string s = i < kN ? "s" + std::to_string(i) : "e" + std::to_string(i - kN);
			const SSha256 h = hash_of(s);
			a.save_load(s, &h);
		}
		const SSha256 h = hash_of("prepared");
		a.save_load("prepared", &h);
		a.run_to(a.t + 2 * kSecond);
		a.finish();
		const std::wstring path = write(links, L"t1.srdm", a.bytes());
		LARGE_INTEGER f, t0q, t1q;
		QueryPerformanceFrequency(&f);
		QueryPerformanceCounter(&t0q);
		const SRun r = verify(path, 0, links.c_str());
		QueryPerformanceCounter(&t1q);
		const double ms = double(t1q.QuadPart - t0q.QuadPart) * 1000.0 / double(f.QuadPart);
		printf("  X9, 4096 saves written and 6144 loaded with references, verified twice: %.0f ms\n", ms);
		expect(r, "X9", VR_LISTED, "save from outside the recording: prepared", "X9 many: the one save from outside");
		check(!r.has("X9", VR_LISTED, "recording: s") && !r.has("X9", VR_LISTED, "recording: e"),
			"X9 many: every other save was written in this take or the one before: " + r.all("X9"));
		expect_no(r, "X9", VR_UNKNOWN, "X9 many: every load has a hash");
		check(ms < 1500.0, "X9: 4096 saves written and 6144 loaded verified twice in " + std::to_string(int(ms)) + " ms");
	}
}

// ---------------------------------------------------------------------------------------------
// X10
// ---------------------------------------------------------------------------------------------

static void test_x10()
{
	const std::wstring d = folder(L"x10");
	const std::wstring pol = folder(L"x10_policy");
	const SSha256 ta = hash_of("table a"), tb = hash_of("table b");
	// The archives line, computed here on its own: the table hashes sorted bytewise and joined.
	std::vector<std::string> tables = { std::string((const char*)ta.b, 32), std::string((const char*)tb.b, 32) };
	std::sort(tables.begin(), tables.end());
	const SSha256 id = hash_of(tables[0] + tables[1]);
	const SSha256 f1 = hash_of("system.ltx"), f2 = hash_of("weapons.ltx"), f3 = hash_of("_g.script");
	write_text(pol, L"files_test.txt", "archives " + hex(id.b, 32) + "\n1 " + hex(f1.b, 32) + " 1000 config\\system.ltx\n1 "
		+ hex(f2.b, 32) + " 1000 config\\weapons\\w_ak74.ltx\n3 " + hex(f3.b, 32) + " 1000 scripts\\_g.script\n9 "
		+ hex(hash_of("x").b, 32) + " 2048 textures\\ui\\ui_icons.dds\n");
	const auto base = [&](STake& a) {
		a.begin();
		// The larger table hash first, so that an unsorted join would differ.
		const bool b_first = memcmp(tb.b, ta.b, 32) > 0;
		a.archive(1, "gamedata.db0", b_first ? tb : ta);
		a.archive(0, "gamedata.db1", b_first ? ta : tb);
		a.file("config\\system.ltx", FC_CONFIG, f1, HASH_EXACT);
		a.file("config\\weapons\\w_ak74.ltx", FC_CONFIG, f2, HASH_REREAD);
		a.file("scripts\\_g.script", FC_SCRIPT, f3, HASH_CACHED);
		a.open_only("textures\\ui\\ui_icons.dds", FC_TEXTURE, OPF_HIDES_ARCHIVE, 2048);	// in the list by name
		a.open_only("textures\\act\\act_face.dds", FC_TEXTURE, 0, 512);					// named only
	};
	{
		STake a;
		base(a);
		// Odd and honest: the player's own user.ltx and a save are in no list.
		a.file("$app_data_root$\\user.ltx", FC_CONSOLE, hash_of("my binds"));
		a.file("$app_data_root$\\savedgames\\quick.sav", FC_SAVE, hash_of("my save"));
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"pass.srdm", a.bytes()), pol.c_str());
		expect(r, "X10", VR_PASS, "3 hashed files and 1 loose files over archive entries are in the file list", "X10 pass");
		expect_no(r, "X10", VR_FINDING, "X10 pass");
		expect_no(r, "X10", VR_UNKNOWN, "X10 pass");
	}
	{
		STake a;
		base(a);
		a.file("config\\weapons\\w_ak74.ltx", FC_CONFIG, hash_of("edited"), HASH_EXACT);
		a.file("config\\creatures\\actor.ltx", FC_CONFIG, hash_of("loose"), HASH_EXACT, OPF_HIDES_ARCHIVE);
		a.file("config\\locked.ltx", FC_CONFIG, SSha256(), HASH_UNREADABLE);
		a.file("scripts\\swapped.script", FC_SCRIPT, hash_of("y"), HASH_CHANGED);
		a.open_only("textures\\wpn\\wpn_ak74.dds", FC_TEXTURE, OPF_HIDES_ARCHIVE, 4096);
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"finding.srdm", a.bytes()), pol.c_str());
		expect(r, "X10", VR_FINDING, "unknown file config\\weapons\\w_ak74.ltx", "X10 finding: unknown hash");
		expect(r, "X10", VR_FINDING, "unknown loose file over an archive entry: config\\creatures\\actor.ltx", "X10 hiding");
		expect(r, "X10", VR_FINDING, "file config\\locked.ltx unreadable", "X10 finding: unreadable");
		expect(r, "X10", VR_FINDING, "file scripts\\swapped.script changed since open", "X10 finding: changed");
		expect(r, "X10", VR_FINDING, "over an archive entry: textures\\wpn\\wpn_ak74.dds", "X10 finding: loose texture");
		expect_no(r, "X10", VR_PASS, "X10 findings");
	}
	{
		// Review m0-w4-r1 finding 1 and close-2026-12-15 A1, A2: the recorder gives class 12 only to a .ltx below
		// $app_data_root$ and below no content folder, so the name tells nothing more. A class-12 file that hides an
		// archive entry or came from the start scan (which walks only the game's content folders) is looked up; the
		// player's own user.ltx is not, whether its name begins with $app_data_root$ or, with both roots one folder,
		// $fs_root$. The files left out are listed with their count.
		STake a;
		base(a);
		a.file("$app_data_root$\\user.ltx", FC_CONSOLE, hash_of("my binds"));
		a.file("$fs_root$\\user.ltx", FC_CONSOLE, hash_of("my binds"));
		a.file("$app_data_root$\\user.ltx", FC_CONSOLE, hash_of("my binds"));		// read twice: one file
		a.file("$app_data_root$\\gamedata\\config\\creatures\\actor.ltx", FC_CONSOLE, hash_of("loose"), HASH_EXACT,
			OPF_HIDES_ARCHIVE);
		a.file("$app_data_root$\\config\\weapons\\w_ak74.ltx", FC_CONSOLE, hash_of("edited"), HASH_EXACT, OPF_START_SCAN);
		a.file("$app_data_root$\\cfg\\mine.ltx", FC_CONSOLE, hash_of("mine"));
		a.file("$app_data_root$\\cfg\\more.ltx", FC_CONSOLE, hash_of("more"));
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"console.srdm", a.bytes()), pol.c_str());
		expect(r, "X10", VR_FINDING, "unknown loose file over an archive entry: $app_data_root$\\gamedata\\config\\creatures",
			"X10: class 12 over an archive entry");
		expect(r, "X10", VR_FINDING, "unknown file $app_data_root$\\config\\weapons\\w_ak74.ltx", "X10: class 12 of the start scan");
		check(!r.has("X10", VR_FINDING, "user.ltx"), "X10: user.ltx stays exempt: " + r.all("X10"));
		check(!r.has("X10", VR_FINDING, "mine.ltx"), "X10: a console file stays exempt: " + r.all("X10"));
		// Review close-2026-12-15-r2 R2-A1: one line per file, those in a subfolder first. Round 3 R3-A1: no count
		// line while every file is named, so "Listed" counts files.
		check(!r.has("X10", VR_LISTED, "console configuration files"), "X10: no count line for four files: " + r.all("X10"));
		expect(r, "X10", VR_LISTED, "not looked up: $app_data_root$\\cfg\\mine.ltx", "X10: mine.ltx listed");
		expect(r, "X10", VR_LISTED, "not looked up: $app_data_root$\\cfg\\more.ltx", "X10: more.ltx listed");
		expect(r, "X10", VR_LISTED, "not looked up: $app_data_root$\\user.ltx", "X10: user.ltx listed");
		expect(r, "X10", VR_LISTED, "not looked up: $fs_root$\\user.ltx", "X10: user.ltx of the game folder listed");
		check(r.count("X10", VR_LISTED) == 5, "X10: four names and the loose files: " + r.all("X10"));
		const std::string all = r.all("X10");
		check(all.find("cfg\\more.ltx") < all.find("$app_data_root$\\user.ltx"), "X10: subfolders first: " + all);
	}
	{
		// Review close-2026-12-15-r2 R2-A1: with "$level$ = false|false|$app_data_root$" an edited level.ltx below
		// <app data>\l01_escape\ is class 12 in a recorder before that fix. Behind three console files and below a
		// long folder name it must still be named: subfolders first, the end of a long name kept.
		STake a;
		base(a);
		a.file("$app_data_root$\\a.ltx", FC_CONSOLE, hash_of("a"));
		a.file("$app_data_root$\\b.ltx", FC_CONSOLE, hash_of("b"));
		a.file("$app_data_root$\\c.ltx", FC_CONSOLE, hash_of("c"));
		a.file("$app_data_root$\\l01_escape\\level.ltx", FC_CONSOLE, hash_of("edited level"));
		const std::string deep = "$app_data_root$\\" + std::string(200, 'x') + "\\l02_garbage\\level.ltx";
		a.file(deep.c_str(), FC_CONSOLE, hash_of("edited level 2"));
		// Round 3 R3-A2: a finding line keeps the end of a long name too.
		const std::string moved = "$app_data_root$\\" + std::string(200, 'y') + "\\l03_agroprom\\level.ltx";
		a.file(moved.c_str(), FC_CONFIG, hash_of("moved level"));
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"console_level.srdm", a.bytes()), pol.c_str());
		check(r.count("X10", VR_LISTED) == 6, "X10 level.ltx: five names and the loose files, no count line: " + r.all("X10"));
		expect(r, "X10", VR_FINDING, "unknown file ...yyyy", "X10 level.ltx: a finding line cuts a long name at its beginning");
		expect(r, "X10", VR_FINDING, "yyyy\\l03_agroprom\\level.ltx", "X10 level.ltx: a finding line keeps the end of a long name");
		expect(r, "X10", VR_LISTED, "not looked up: $app_data_root$\\l01_escape\\level.ltx", "X10 level.ltx: named");
		expect(r, "X10", VR_LISTED, "xxxx\\l02_garbage\\level.ltx", "X10 level.ltx: end of a long name kept");
		expect(r, "X10", VR_LISTED, "not looked up: $app_data_root$\\c.ltx", "X10 level.ltx: c.ltx still named");
		const std::string all = r.all("X10");
		check(all.find("l01_escape") < all.find("$app_data_root$\\a.ltx"), "X10 level.ltx: subfolders first: " + all);
	}
	{
		// More console files than lines: kMaxLines (8) names and a line with the number of the others (R3-A1).
		STake a;
		base(a);
		for (int i = 0; i < 11; ++i)
			a.file(("$app_data_root$\\cfg" + std::to_string(i) + ".ltx").c_str(), FC_CONSOLE, hash_of("c" + std::to_string(i)));
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"console_many.srdm", a.bytes()), pol.c_str());
		expect(r, "X10", VR_LISTED, "3 more console configuration files not looked up", "X10 many: the others counted");
		check(r.count("X10", VR_LISTED) == 10, "X10 many: the loose files, eight names and the count of the others: " + r.all("X10"));
		expect_no(r, "X10", VR_FINDING, "X10 many");
	}
	{
		// Review close-2026-12-15 A2: an honest install whose $app_data_root$ is the game folder; nothing edited.
		STake a;
		base(a);
		a.file("$fs_root$\\user.ltx", FC_CONSOLE, hash_of("my binds"));
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"console_root.srdm", a.bytes()), pol.c_str());
		expect_no(r, "X10", VR_FINDING, "X10: user.ltx in the game folder");
		expect(r, "X10", VR_PASS, "3 hashed files and 1 loose files", "X10: pass with user.ltx in the game folder");
		expect(r, "X10", VR_LISTED, "not looked up: $fs_root$\\user.ltx", "X10: listed");
		check(r.count("X10", VR_LISTED) == 2, "X10: one file, one listed line beside the loose files: " + r.all("X10"));
	}
	{
		// No list for these archives: unknown, but a changed file is still a finding.
		STake a;
		a.begin();
		a.archive(0, "gamedata.db0", hash_of("another game"));
		a.file("config\\system.ltx", FC_CONFIG, f1);
		a.file("scripts\\swapped.script", FC_SCRIPT, hash_of("y"), HASH_CHANGED);
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"nolist.srdm", a.bytes()), pol.c_str());
		expect(r, "X10", VR_UNKNOWN, "no file list for this game", "X10 unknown without a list");
		expect(r, "X10", VR_FINDING, "changed since open", "X10 finding without a list");
		expect(r, "X10", VR_LISTED, "the game ran with 2 loose gameplay files, 0 of them over archive entries (no file list)",
			"X10: the loose files without a list");
	}
	{
		// P35: the loose gameplay files, each name once, without saves, the player's own console files and files of the
		// archives; and the list by its name.
		STake a;
		base(a);
		a.file("config\\system.ltx", FC_CONFIG, f1, HASH_EXACT, OPF_START_SCAN);		// the same file again
		a.file("config\\weapons\\w_ak74.ltx", FC_CONFIG, f2, HASH_EXACT, OPF_HIDES_ARCHIVE);
		a.file("$app_data_root$\\user.ltx", FC_CONSOLE, hash_of("my binds"));
		a.file("$app_data_root$\\savedgames\\quick.sav", FC_SAVE, hash_of("my save"));
		a.next_archive = 1;
		a.file("config\\packed.ltx", FC_CONFIG, f1);
		a.next_archive = 0;
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"loose.srdm", a.bytes()), pol.c_str());
		const std::string name = "file list files_test " + hex(id.b, 4) + " with 4 entries";
		expect(r, "X10", VR_LISTED, "the game ran with 3 loose gameplay files, 1 of them over archive entries (" + name + ")", "X10: loose files");
		expect(r, "X10", VR_PASS, "are in the " + name, "X10 pass names the list");
	}
	{
		// P35, F.3: a save is "changed" in honest play when the game wrote it again before the writer read it, and
		// "unreadable" when the player deleted it.
		const auto saves = [&](const wchar_t* file, const std::function<void(const std::function<void(const std::string&, uint64_t, uint64_t,
			uint8_t, uint8_t)>&)>& fill) {
			STake a;
			base(a);
			fill([&](const std::string& name, uint64_t open, uint64_t hashed, uint8_t status, uint8_t flags) {
				a.t = open;
				a.open_only(name, FC_SAVE, flags, 1000);
				SLedgerHash hh = {};
				hh.ref = a.open_ref - 1;
				hh.status = status;
				hh.hash = hash_of(name);
				a.t = hashed;
				a.rec(a.ledger, LEDGER_HASH, hh);
			});
			std::stable_sort(a.ledger.begin(), a.ledger.end(), [](const SRec& x, const SRec& y) { return x.t < y.t; });
			// The dictionary comes first in a group and its times do not matter here.
			for (SRec& x : a.dict) x.t = 0;
			a.t = 0;
			a.run_to(2 * kSecond);
			a.finish();
			return verify(write(d, file, a.bytes()), pol.c_str());
		};
		const SRun r = saves(L"saves.srdm", [](const auto& put) {
			put("$game_saves$\\quick.sav", 100000, 500000, HASH_CHANGED, 0);
			put("$game_saves$\\Quick.SAV", 300000, 300000, HASH_EXACT, OPF_WRITTEN);
			put("$game_saves$\\gone.sav", 100000, 500000, HASH_UNREADABLE, 0);
		});
		expect(r, "X10", VR_UNKNOWN, "saves written again by the game before they were hashed: 1", "X10 unknown: save changed");
		expect(r, "X10", VR_UNKNOWN, "saves deleted or locked before they were hashed: 1", "X10 unknown: save gone");
		expect_no(r, "X10", VR_FINDING, "X10 saves");
		// No write of that save between the two records: before the open, after the hash, another save.
		const SRun c = saves(L"saves_changed.srdm", [](const auto& put) {
			put("$game_saves$\\quick.sav", 100000, 100000, HASH_EXACT, OPF_WRITTEN);
			put("$game_saves$\\quick.sav", 200000, 500000, HASH_CHANGED, 0);
			put("$game_saves$\\quick2.sav", 300000, 300000, HASH_EXACT, OPF_WRITTEN);
			put("$game_saves$\\quick.sav", 600000, 600000, HASH_EXACT, OPF_WRITTEN);
		});
		expect(c, "X10", VR_FINDING, "file $game_saves$\\quick.sav changed since open at 00:00:00.5", "X10 finding: a save that somebody changed");
		const SRun o = saves(L"saves_other.srdm", [](const auto& put) {
			put("$game_saves$\\quick.sav", 200000, 500000, HASH_CHANGED, 0);
			put("$game_saves$\\quick2.sav", 300000, 300000, HASH_EXACT, OPF_WRITTEN);
		});
		expect(o, "X10", VR_FINDING, "file $game_saves$\\quick.sav changed since open", "X10 finding: only another save was written");
	}
	{
		STake a;
		a.begin();
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"none.srdm", a.bytes()), pol.c_str());
		expect(r, "X10", VR_UNKNOWN, "no ledger records", "X10 unknown without a ledger");
	}
	{
		// P36a: two lists for the same archives (the mod's whole gamedata, and the game with the mod's own files). One list
		// is used, the one with the fewest files that it does not hold, so a file of the other list is still a finding.
		const std::wstring two = folder(L"x10_two");
		const SSha256 g1 = hash_of("system.ltx of the other"), g2 = hash_of("weapons.ltx of the other");
		const std::string head = "archives " + hex(id.b, 32) + "\n", icons = "9 " + hex(hash_of("x").b, 32)
			+ " 2048 $fs_root$\\gamedata\\textures\\ui\\ui_icons.dds\n";	// "policy make" names the root, the recorder has an empty one
		write_text(two, L"files_a.txt", head + "1 " + hex(g1.b, 32) + " 1000 config\\system.ltx\n1 " + hex(g2.b, 32)
			+ " 1000 config\\weapons\\w_ak74.ltx\n3 " + hex(f3.b, 32) + " 1000 scripts\\_g.script\n");
		write_text(two, L"files_b.txt", head + "1 " + hex(f1.b, 32) + " 1000 config\\system.ltx\n1 " + hex(f2.b, 32)
			+ " 1000 config\\weapons\\w_ak74.ltx\n3 " + hex(f3.b, 32) + " 1000 scripts\\_g.script\n" + icons);
		write_text(two, L"files_c.txt", "archives " + hex(g1.b, 32) + "\n" + icons);
		for (int other = 0; other < 3; ++other) {
			STake a;
			a.begin();
			a.archive(0, "gamedata.db0", ta);
			a.archive(1, "gamedata.db1", tb);
			a.file("config\\system.ltx", FC_CONFIG, other == 1 ? g1 : f1);
			a.file("config\\weapons\\w_ak74.ltx", FC_CONFIG, other ? g2 : f2, HASH_EXACT, OPF_HIDES_ARCHIVE);
			a.file("scripts\\_g.script", FC_SCRIPT, f3);
			if (other != 1)
				a.open_only("gamedata\\textures\\ui\\ui_icons.dds", FC_TEXTURE, OPF_HIDES_ARCHIVE, 2048);
			a.run_to(2 * kSecond);
			a.finish();
			const SRun r = verify(write(d, L"two_lists.srdm", a.bytes()), two.c_str());
			const std::string name = std::string("file list ") + (other == 1 ? "files_a " : "files_b ") + hex(id.b, 4)
				+ (other == 1 ? " with 3 entries" : " with 4 entries");
			expect(r, "X10", VR_LISTED, name, "X10 two lists: the one that fits, " + num(other));
			if (other == 2)
				expect(r, "X10", VR_FINDING, "unknown loose file over an archive entry: config\\weapons\\w_ak74.ltx", "X10 two lists: a mixture");
			else
				expect(r, "X10", VR_PASS, name, "X10 two lists: pass, " + num(other));
			check(r.count("X10", VR_FINDING) == (other == 2 ? 1 : 0), "X10 two lists: findings, " + num(other) + ": " + r.all("X10"));
		}
	}
	{
		// Review w3-p36a-laned-r1 M1: a loose file passes only when one line of the list holds its hash and its name. A
		// script emptied or overwritten with another listed file is a finding; an entry of an archive stays by its hash.
		// The archive's own entry of a file that the mod replaces stands beside the mod's line under the same name (m1).
		const std::wstring own = folder(L"x10_names");
		const SSha256 empty = hash_of("");
		write_text(own, L"files_a_list_with_a_name_that_is_much_too_long_for_one_line.txt", "archives " + hex(id.b, 32) + "\n1 "
			+ hex(f1.b, 32) + " 1000 $fs_root$\\gamedata\\config\\system.ltx\n1 "
			+ hex(f2.b, 32) + " 1000 $fs_root$\\gamedata\\config\\default_controls.ltx\n1 "
			+ hex(hash_of("the mod's").b, 32) + " 900 $fs_root$\\gamedata\\config\\default_controls.ltx\n3 "
			+ hex(empty.b, 32) + " 0 $fs_root$\\gamedata\\scripts\\gramofon.script\n3 "
			+ hex(empty.b, 32) + " 0 $fs_root$\\gamedata\\scripts\\sound_megafon.script\n3 "
			+ hex(f3.b, 32) + " 1000 $fs_root$\\gamedata\\scripts\\_g.script\n");
		const auto names = [&](const wchar_t* file, const std::function<void(STake&)>& fill) {
			STake a;
			a.begin();
			a.archive(0, "gamedata.db0", ta);
			a.archive(1, "gamedata.db1", tb);
			fill(a);
			a.run_to(2 * kSecond);
			a.finish();
			return verify(write(d, file, a.bytes()), own.c_str());
		};
		const SRun r = names(L"names_pass.srdm", [&](STake& a) {
			a.file("gamedata\\Config\\System.ltx", FC_CONFIG, f1);
			a.file("gamedata\\config\\default_controls.ltx", FC_CONFIG, hash_of("the mod's"), HASH_EXACT, OPF_HIDES_ARCHIVE);
			a.file("gamedata\\config\\default_controls.ltx", FC_CONFIG, f2, HASH_EXACT, OPF_HIDES_ARCHIVE);
			a.file("$fs_root$\\gamedata\\scripts\\sound_megafon.script", FC_SCRIPT, empty, HASH_EXACT, 0, 0);
			a.next_archive = 1;
			a.file("gamedata\\config\\default_controls.ltx", FC_CONFIG, f2);
			a.file("gamedata\\config\\another_name.ltx", FC_CONFIG, f3);
			a.next_archive = 0;
		});
		expect(r, "X10", VR_PASS, "6 hashed files and 0 loose files", "X10 names: pass");
		expect_no(r, "X10", VR_FINDING, "X10 names: pass");
		expect(r, "X10", VR_PASS, "in the file list files_a_list_with_a_name", "X10 names: a long list name");
		expect(r, "X10", VR_PASS, " " + hex(id.b, 4) + " with 6 entries", "X10 names: hash and count behind a long list name");
		expect(r, "X10", VR_LISTED, " with 6 entries)", "X10 names: the listed line holds all of it");
		const SRun x = names(L"names_finding.srdm", [&](STake& a) {
			a.file("gamedata\\config\\system.ltx", FC_CONFIG, f1);
			a.file("gamedata\\scripts\\x.script", FC_SCRIPT, empty, HASH_EXACT, 0, 0);
			a.file("gamedata\\scripts\\_g.script", FC_SCRIPT, f1, HASH_REREAD, OPF_HIDES_ARCHIVE);
			a.file("config\\default_controls.ltx", FC_CONFIG, f2);		// another path, not only another root
			a.file("gamedata\\scripts\\new.script", FC_SCRIPT, hash_of("new"));
		});
		expect(x, "X10", VR_FINDING, "file gamedata\\scripts\\x.script has the content of another file of the list", "X10 names: an emptied script");
		expect(x, "X10", VR_FINDING, "file gamedata\\scripts\\_g.script has the content of another file of the list", "X10 names: an overwritten script");
		expect(x, "X10", VR_FINDING, "file config\\default_controls.ltx has the content of another file of the list", "X10 names: another path");
		expect(x, "X10", VR_FINDING, "unknown file gamedata\\scripts\\new.script", "X10 names: content that no line has");
		check(x.count("X10", VR_FINDING) == 4 && !x.count("X10", VR_PASS), "X10 names: four findings: " + x.all("X10"));
	}
	{
		// The choice of the list looks at the names too: the same contents under exchanged names in the list that comes first.
		const std::wstring two = folder(L"x10_swapped");
		const std::string head = "archives " + hex(id.b, 32) + "\n";
		write_text(two, L"files_a.txt", head + "1 " + hex(f2.b, 32) + " 1000 config\\system.ltx\n1 " + hex(f1.b, 32) + " 1000 config\\weapons.ltx\n");
		write_text(two, L"files_b.txt", head + "1 " + hex(f1.b, 32) + " 1000 config\\system.ltx\n1 " + hex(f2.b, 32) + " 1000 config\\weapons.ltx\n");
		STake a;
		a.begin();
		a.archive(0, "gamedata.db0", ta);
		a.archive(1, "gamedata.db1", tb);
		a.file("config\\system.ltx", FC_CONFIG, f1);
		a.file("config\\weapons.ltx", FC_CONFIG, f2);
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"swapped.srdm", a.bytes()), two.c_str());
		expect(r, "X10", VR_PASS, "file list files_b ", "X10 swapped names: the list that fits by name");
	}
	{
		// Review w3-p36a-laned-r1 m2: the runner's own split table is listed by name, at the three places where the timer
		// looks (SpeedrunTimer.cpp); not when it hides an archive entry, and no other file of that name.
		STake a;
		base(a);
		a.file("gamedata\\speedrun\\timer.ltx", FC_CONFIG, hash_of("my splits"));
		a.file("gamedata\\speedrun\\timer.ltx", FC_CONFIG, hash_of("my splits, changed"));		// srm_timer_reload
		a.file("gamedata\\config\\speedrun\\Timer.ltx", FC_CONFIG, hash_of("my splits"), HASH_EXACT, OPF_START_SCAN);
		a.file("$fs_root$\\gamedata\\config\\timer.ltx", FC_CONFIG, hash_of("my splits"), HASH_EXACT, OPF_START_SCAN);
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"timer.srdm", a.bytes()), pol.c_str());
		expect_no(r, "X10", VR_FINDING, "X10 timer");
		expect(r, "X10", VR_PASS, "3 hashed files and 1 loose files", "X10 timer: not counted as looked up");
		expect(r, "X10", VR_LISTED, "not looked up: gamedata\\speedrun\\timer.ltx", "X10 timer: listed");
		expect(r, "X10", VR_LISTED, "not looked up: gamedata\\config\\speedrun\\Timer.ltx", "X10 timer: listed, below config");
		expect(r, "X10", VR_LISTED, "not looked up: $fs_root$\\gamedata\\config\\timer.ltx", "X10 timer: listed, in config");
		check(r.count("X10", VR_LISTED) == 4, "X10 timer: three names and the loose files: " + r.all("X10"));
		STake b;
		base(b);
		b.file("gamedata\\speedrun\\timer.ltx", FC_CONFIG, hash_of("my splits"), HASH_EXACT, OPF_HIDES_ARCHIVE);
		b.file("gamedata\\config\\weapons\\timer.ltx", FC_CONFIG, hash_of("my splits"));
		b.file("gamedata\\config\\timer.ltx", FC_CONFIG, SSha256(), HASH_UNREADABLE);
		b.next_archive = 1;
		b.file("gamedata\\config\\speedrun\\timer.ltx", FC_CONFIG, hash_of("my splits"));
		b.next_archive = 0;
		b.run_to(2 * kSecond);
		b.finish();
		const SRun x = verify(write(d, L"timer_finding.srdm", b.bytes()), pol.c_str());
		expect(x, "X10", VR_FINDING, "unknown loose file over an archive entry: gamedata\\speedrun\\timer.ltx", "X10 timer: over an archive entry");
		expect(x, "X10", VR_FINDING, "unknown file gamedata\\config\\weapons\\timer.ltx", "X10 timer: another folder");
		expect(x, "X10", VR_FINDING, "file gamedata\\config\\timer.ltx unreadable", "X10 timer: the status is judged");
		expect(x, "X10", VR_FINDING, "unknown file gamedata\\config\\speedrun\\timer.ltx", "X10 timer: in an archive");
	}
}

// ---------------------------------------------------------------------------------------------
// X16: gaps between seals together with frames and the file ledger (strategist stop 2; its plain cases: srm_verify_test)
// ---------------------------------------------------------------------------------------------

// Files that another program held before the recorder could read them, or until the demo ended.
static void test_x10_held()
{
	const std::wstring d = folder(L"x10_held"), pol = folder(L"x10_held_policy");
	const SSha256 table = hash_of("table"), good = hash_of("good");
	CSha256 id;
	id.Update(table.b, 32);
	write_text(pol, L"files_t.txt", "archives " + hex(id.Final().b, 32) + "\n1 " + hex(good.b, 32) + " 1000 $fs_root$\\gamedata\\config\\good.ltx\n");
	enum { FREE, OTHER, STILL, MANY, CASES };
	for (int how = 0; how < CASES; ++how) {
		STake a;
		a.begin();
		a.archive(0, "gamedata.db0", table);
		a.t = 5 * kSecond;
		a.held_ms = 4249;
		for (int i = 0; i < (how == MANY ? 10 : 1); ++i)
			a.file("gamedata\\config\\good.ltx", FC_CONFIG, how == OTHER ? hash_of("changed") : good, how == STILL ? HASH_STILL_HELD : HASH_HELD, OPF_HIDES_ARCHIVE);
		a.module("a.dll", 1, nullptr);
		a.t = 0;
		a.run_to(6 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"held.srdm", a.bytes()), pol.c_str());
		const std::string what = "X10 held, case " + num(how);
		expect(r, "X10", VR_LISTED, how == STILL ? "file gamedata\\config\\good.ltx was held by another program for 4.2 s and until the demo ended"
			: "file gamedata\\config\\good.ltx was held by another program for 4.2 s before it could be read", what);
		if (how == OTHER) expect(r, "X10", VR_FINDING, "unknown loose file over an archive entry: gamedata\\config\\good.ltx", what);
		else expect_no(r, "X10", VR_FINDING, what);
		if (how == STILL) expect(r, "X10", VR_UNKNOWN, "1 loose files without a hash, 1 of them over archive entries, first gamedata\\config\\good.ltx", what);
		else expect_no(r, "X10", VR_UNKNOWN, what);
		if (how == MANY) expect(r, "X10", VR_LISTED, "2 more files were held by another program", what);
		else check(!r.has("X10", VR_LISTED, "more files"), what + ": one line");
		expect_no(r, "File", VR_UNKNOWN, what + ": no lost record");
		check(!r.has("X11", VR_UNKNOWN, "lost records"), what + ": the list of the modules is whole");
	}
}

// Files of a hashed class whose HASH the take does not hold, and records that the recorder counts as lost.
static void test_x10_unhashed()
{
	const std::wstring d = folder(L"x10_unhashed"), pol = folder(L"x10_unhashed_policy");
	const SSha256 table = hash_of("table"), good = hash_of("good");
	CSha256 id;
	id.Update(table.b, 32);
	const std::string archives = "archives " + hex(id.Final().b, 32) + "\n1 " + hex(good.b, 32) + " 1000 $fs_root$\\gamedata\\config\\good.ltx\n";
	write_text(pol, L"files_t.txt", archives);
	for (int how = 0; how < 4; ++how) {
		STake a;
		a.begin();
		a.archive(0, "gamedata.db0", table);
		a.file("gamedata\\config\\good.ltx", FC_CONFIG, good, HASH_REREAD, OPF_HIDES_ARCHIVE | OPF_START_SCAN);
		a.open_only("gamedata\\textures\\one.dds", FC_TEXTURE, 0, 1000);		// a class that has no hash
		if (how & 1) {
			a.next_archive = 1;
			a.open_only("gamedata\\config\\packed.ltx", FC_CONFIG, OPF_START_SCAN, 1000);
			a.next_archive = 0;
		}
		if (how & 2) {
			a.t += 1000;
			a.open_only("gamedata\\config\\system.ltx", FC_CONFIG, OPF_HIDES_ARCHIVE | OPF_START_SCAN, 1000);
			a.open_only("gamedata\\config\\second.ltx", FC_CONFIG, OPF_START_SCAN, 1000);
		}
		a.run_to(5 * kSecond);
		a.dropped = how ? 3 : 0;
		if (how) a.gap();
		a.run_to(6 * kSecond);
		a.dropped = 0;
		a.run_to(7 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"take.srdm", a.bytes()), pol.c_str());
		static const char* const want[] = { "", "1 files of archives without a hash, first gamedata\\config\\packed.ltx",
			"2 loose files without a hash, 1 of them over archive entries, first gamedata\\config\\system.ltx",
			"2 loose files without a hash, 1 of them over archive entries, first gamedata\\config\\system.ltx; 1 files of archives without one" };
		std::string got;
		for (const SVerifyLine& l : r.lines)
			if (!strcmp(l.rule, "X10") && l.result == VR_UNKNOWN) got += l.text;
		check(got == want[how], "X10 files without a hash, case " + num(how) + ": " + got);
		// The list has no line for system.ltx, so no content would make it a known one.
		if (how & 2) expect(r, "X10", VR_FINDING, "unknown loose file over an archive entry: gamedata\\config\\system.ltx", "X10 files without a hash");
		else expect_no(r, "X10", VR_FINDING, "X10 files without a hash");
		if (how) expect(r, "File", VR_UNKNOWN, std::string("the recorder counts 3 records that it could not write, the first before 00:00:0") + (how & 2 ? "5.0" : "6.0"), "records that were lost");
		else expect_no(r, "File", VR_UNKNOWN, "no record was lost");
	}
	// A file over an archive entry whose name and size stand in no line of the list, behind saves and new files that have no HASH either.
	const std::string gun = "gamedata\\config\\weapons\\w_ak74.ltx";
	enum { OTHER_SIZE, RIGHT_SIZE, WITH_HASH, WRITTEN, SAVES_ONLY, PLAIN_LIST, CASES };
	write_text(pol, L"files_t.txt", archives + "1 " + hex(hash_of("gun").b, 32) + " 5000 $fs_root$\\" + gun + "\n");
	for (int how = 0; how < CASES; ++how) {
		STake a;
		a.begin();
		a.archive(0, "gamedata.db0", table);
		a.file("gamedata\\config\\good.ltx", FC_CONFIG, good, HASH_REREAD, OPF_HIDES_ARCHIVE | OPF_START_SCAN);
		for (int i = 0; i < 500; ++i) a.open_only("$game_saves$\\s" + num(i) + ".sav", FC_SAVE, 0, 7000000);
		if (how != SAVES_ONLY) {
			for (int i = 0; i < 3; ++i) a.open_only("gamedata\\config\\new" + num(i) + ".ltx", FC_CONFIG, OPF_START_SCAN, 1000);
			const uint8_t flags = OPF_HIDES_ARCHIVE | (how == WRITTEN ? OPF_WRITTEN : OPF_START_SCAN);
			if (how == WITH_HASH) a.file(gun, FC_CONFIG, hash_of("changed"), HASH_REREAD, flags, 5001);
			else a.open_only(gun, FC_CONFIG, flags, how == RIGHT_SIZE ? 5000 : 5001);
		}
		a.run_to(2 * kSecond);
		a.finish();
		const std::wstring none = folder(L"x10_unhashed_none");
		const SRun r = verify(write(d, L"hidden.srdm", a.bytes()), how == PLAIN_LIST ? none.c_str() : pol.c_str());
		if (how == OTHER_SIZE || how == WITH_HASH) expect(r, "X10", VR_FINDING, "unknown loose file over an archive entry: " + gun, "X10 file over an entry, case " + num(how));
		else expect_no(r, "X10", VR_FINDING, "X10 file over an entry, case " + num(how));
		check(r.count("X10", VR_FINDING) <= 1, "X10 file over an entry: one line: " + r.all("X10"));
		expect(r, "X10", VR_UNKNOWN, how == SAVES_ONLY ? std::string("500 saves without a hash, first $game_saves$\\s0.sav") : how == WITH_HASH
			? "3 loose files without a hash, first gamedata\\config\\new0.ltx; 500 saves without one"
			: "4 loose files without a hash, 1 of them over archive entries, first " + gun + "; 500 saves without one", "X10 file over an entry, case " + num(how));
	}
	// Two lists for the same archives: the one that holds the file by name and size is used.
	{
		const std::wstring two = folder(L"x10_unhashed_two");
		write_text(two, L"files_a.txt", archives);
		write_text(two, L"files_b.txt", archives + "1 " + hex(hash_of("gun").b, 32) + " 5000 $fs_root$\\" + gun + "\n");
		STake a;
		a.begin();
		a.archive(0, "gamedata.db0", table);
		a.file("gamedata\\config\\good.ltx", FC_CONFIG, good, HASH_REREAD, OPF_HIDES_ARCHIVE | OPF_START_SCAN);
		a.open_only(gun, FC_CONFIG, OPF_HIDES_ARCHIVE | OPF_START_SCAN, 5000);
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"two.srdm", a.bytes()), two.c_str());
		expect_no(r, "X10", VR_FINDING, "X10 two lists");
		expect(r, "X10", VR_UNKNOWN, "1 loose files without a hash, 1 of them over archive entries, first " + gun, "X10 two lists");
	}
}

static void test_x16()
{
	const std::wstring d = folder(L"x16");
	struct SLate { uint64_t open, hash; uint8_t status, cls, flags; };
	// Seals every second to 3 s, then one after 'gap'; frames at 50 per second, one of them 'frame' long at the gap's start.
	const auto take = [&](const wchar_t* name, uint64_t gap, uint64_t frame, const std::vector<SLate>& files, uint32_t seal_flags = 0,
		const wchar_t* policy = 0) {
		STake a;
		SEngine e;
		a.begin();
		const uint64_t end = 3 * kSecond + gap, last = end + 2 * kSecond;
		uint64_t next = 20000;
		for (uint64_t s = kSecond; s <= last; s += s == 3 * kSecond ? gap : kSecond) {
			for (; next <= s; next += next == 3 * kSecond && frame ? frame : 20000) {
				a.t = next;
				a.frame(e.step(kQpc0 + next * 10, 0));
			}
			a.t = s;
			if (s == 3 * kSecond || s == last) {
				// What was hashed before the gap comes before its first seal, the rest in the last group: a writer that waited
				// writes an OPEN and its HASH long after their times.
				for (const SLate& x : files) {
					if ((x.hash <= 3 * kSecond) != (s != last)) continue;
					a.t = x.open;
					a.open_only(x.cls == FC_SAVE ? "savedgames\\q.sav" : x.cls == FC_TEXTURE ? "textures\\a.dds" : "config\\late.ltx", x.cls, x.flags, 10);
					SLedgerHash h = {};
					h.ref = a.open_ref - 1;
					h.status = x.status;
					h.hash = hash_of("late");
					a.t = x.hash;
					a.rec(a.ledger, LEDGER_HASH, h);
				}
				std::stable_sort(a.ledger.begin(), a.ledger.end(), [](const SRec& x, const SRec& y) { return x.t < y.t; });
				for (SRec& x : a.dict) x.t = 0;
				a.t = s;
			}
			a.seal(s == end ? seal_flags : 0);
		}
		a.finish();
		return verify(write(d, name, a.bytes()), policy);
	};
	const uint64_t five = 5 * kSecond;
	SRun r = take(L"alone.srdm", five, 0, {});
	expect(r, "X16", VR_LISTED, "seal gap of 5.0 s at 00:00:03.0; the game went on, 250 frames in it", "X16: a gap alone is listed");
	expect_no(r, "X16", VR_FINDING, "X16: a gap alone");
	expect_no(r, "X16", VR_PASS, "X16: a gap alone");
	r = take(L"frame.srdm", five, 4900000, {});
	expect(r, "X16", VR_LISTED, "seal gap of 5.0 s at 00:00:03.0; one frame took 4.9 s of it", "X16: one long frame");
	expect_no(r, "X16", VR_FINDING, "X16: one long frame");
	// A file that was hashed late: opened in the gap, or at most 3 s before it. Big files and saves are always read again for
	// their hash, so a busy PC gives the same: listed, no finding.
	for (const uint8_t cls : { uint8_t(FC_CONFIG), uint8_t(FC_MODEL), uint8_t(FC_SAVE) })
	for (const uint8_t status : { uint8_t(HASH_REREAD), uint8_t(HASH_HELD) }) {
		r = take(L"late.srdm", five, 0, { { 4 * kSecond, 8500000, status, cls, 0 } });
		expect(r, "X16", VR_LISTED, std::string(cls == FC_SAVE ? "savedgames\\q.sav" : "config\\late.ltx")
			+ " hashed late across the seal gap of 5.0 s at 00:00:03.0", "X16 listed, class " + num(cls));
		expect(r, "X16", VR_LISTED, "seal gap of 5.0 s at 00:00:03.0; ", "X16: the gap itself is listed too");
		expect_no(r, "X16", VR_FINDING, "X16: hashed late is no finding");
	}
	// What the two other statuses say stands in X10, with a gap or without one.
	for (const uint8_t status : { uint8_t(HASH_CHANGED), uint8_t(HASH_UNREADABLE) }) {
		r = take(L"late_status.srdm", five, 0, { { 4 * kSecond, 8500000, status, FC_CONFIG, 0 } });
		expect(r, "X10", VR_FINDING, "config\\late.ltx", "X10 finding beside a gap, status " + num(status));
		check(!r.has("X16", VR_LISTED, "hashed late") && !r.has("X16", VR_FINDING, ""), "X16 leaves it to X10: " + r.all("X16"));
	}
	r = take(L"late_before.srdm", five, 0, { { 1, 8500000, HASH_REREAD, FC_SCRIPT, 0 }, { 8 * kSecond, 8500000, HASH_REREAD, FC_SCRIPT, 0 } });
	expect(r, "X16", VR_LISTED, "2 files hashed late across seal gaps, the first config\\late.ltx, gap of 5.0 s at 00:00:03.0",
		"X16 listed: opened 3 s before the gap and at its end");
	expect_no(r, "X16", VR_FINDING, "X16: two files hashed late");
	// Nothing to find: hashed in time or from the cache, opened after the gap, a class without hash, a save the game wrote.
	r = take(L"in_time.srdm", five, 0, { { 4 * kSecond, 4 * kSecond, HASH_EXACT, FC_CONFIG, 0 }, { 4 * kSecond, 8500000, HASH_CACHED, FC_MODEL, 0 },
		{ 8000001, 8500000, HASH_REREAD, FC_CONFIG, 0 }, { 4 * kSecond, 8500000, HASH_REREAD, FC_TEXTURE, 0 },
		{ 4 * kSecond, 8500000, HASH_REREAD, FC_SAVE, OPF_WRITTEN } });
	check(!r.has("X16", VR_LISTED, "hashed late"), "X16: no file that was read before the gap's end was hashed late: " + r.all("X16"));
	r = take(L"scan.srdm", five, 0, { { 4 * kSecond, 8500000, HASH_REREAD, FC_CONFIG, OPF_START_SCAN } });
	check(!r.has("X16", VR_LISTED, "hashed late"), "X16: the start scan is always read again: " + r.all("X16"));
	r = take(L"before.srdm", five, 0, { { 2 * kSecond, 2900000, HASH_REREAD, FC_CONFIG, 0 }, { 2 * kSecond, 2900000, HASH_REREAD, FC_SAVE, 0 } });
	check(!r.has("X16", VR_LISTED, "hashed late"), "X16: hashed before the gap: " + r.all("X16"));
	r = take(L"short.srdm", 3 * kSecond, 0, { { 4 * kSecond, 8 * kSecond, HASH_REREAD, FC_CONFIG, 0 } });
	expect(r, "X16", VR_PASS, "at most 3.0 s apart", "X16: without a gap a late hash is X10's matter");
	r = take(L"long.srdm", 31 * kSecond, 0, {});
	expect(r, "X16", VR_FINDING, "seal gap of 31.0 s at 00:00:03.0", "X16 finding: a gap above 30 s");
	r = take(L"long_late.srdm", 31 * kSecond, 0, { { 4 * kSecond, 34500000, HASH_REREAD, FC_CONFIG, 0 } });
	expect(r, "X16", VR_FINDING, "seal gap of 31.0 s at 00:00:03.0", "X16 finding: a gap above 30 s with a late hash");
	expect(r, "X16", VR_LISTED, "config\\late.ltx hashed late across the seal gap of 31.0 s", "X16: the late hash beside it");
	r = take(L"thirty.srdm", 30 * kSecond, 0, {});
	expect_no(r, "X16", VR_FINDING, "X16: exactly 30 s");
	r = take(L"loading.srdm", 31 * kSecond, 0, { { 4 * kSecond, 8500000, HASH_REREAD, FC_CONFIG, 0 } }, SEF_LOADING);
	expect(r, "X16", VR_PASS, "at most 31.0 s apart", "X16: a load passes");
	const std::wstring pol = folder(L"x16_policy");
	write_text(pol, L"limits.txt", "x16_reread_window_s 2\nx16_seal_gap_long_s 4\n");
	r = take(L"limits.srdm", five, 0, { { 500000, 8500000, HASH_REREAD, FC_CONFIG, 0 } }, 0, pol.c_str());
	expect(r, "X16", VR_FINDING, "seal gap of 5.0 s at 00:00:03.0", "X16: the long limit comes from the policy");
	check(!r.has("X16", VR_LISTED, "late.ltx"), "X16: the window comes from the policy: " + r.all("X16"));
}

// ---------------------------------------------------------------------------------------------
// X11
// ---------------------------------------------------------------------------------------------

static void test_x11()
{
	const std::wstring d = folder(L"x11");
	const std::wstring pol = folder(L"x11_policy");
	const SSha256 game = hash_of("xrGame.dll"), core = hash_of("xrCore.dll"), overlay = hash_of("overlay.dll");
	write_text(pol, L"modules.txt", "xrGame.dll\nxrCore.dll\nsteam_overlay.dll " + std::string(hex(overlay.b, 32)) + "\n");
	SRelease rel;
	rel.key = new_key();
	rel.root = new_key();
	const std::string builds = "root " + hex(rel.root.pub.xy, 64) + "\n";
	write_text(pol, L"builds.txt", builds);
	rel.modules = "sha256_xrGame.dll=" + hex(game.b, 32) + "\nsha256_xrCore.dll=" + hex(core.b, 32) + "\n";
	SHeadOptions o;
	o.release = &rel;
	{
		STake a;
		a.begin(o);
		a.module("xrGame.dll", 0, &game);
		a.module("XRCORE.DLL", 0, &core);					// the case of a name does not matter
		a.module("kernel32.dll", 1, nullptr);				// Windows' own
		a.module("steam_overlay.dll", 2, &overlay);		// known with its hash
		a.t = 1500000;
		a.module("xrGame.dll", 0, &game);					// the list again at a level load
		a.run_to(3 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"pass.srdm", a.bytes()), pol.c_str());
		expect(r, "X11", VR_PASS, "4 modules; 2 engine modules equal the certificate", "X11 pass");
		expect_no(r, "X11", VR_LISTED, "X11 pass");
		expect_no(r, "X11", VR_UNKNOWN, "X11 pass");
	}
	{
		STake a;
		a.begin(o);
		const SSha256 patched = hash_of("patched");
		a.module("xrGame.dll", 0, &patched);
		a.module("xrCore.dll", 0, &core);
		a.module("d3d9.dll", 0, &patched);					// a proxy in the game folder
		a.module("steam_overlay.dll", 2, &patched);		// the name is known, the hash is not
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"finding.srdm", a.bytes()), pol.c_str());
		expect(r, "X11", VR_FINDING, "engine module xrGame.dll differs from the certificate", "X11 finding");
		expect(r, "X11", VR_LISTED, "unknown module d3d9.dll (game folder)", "X11 listed: proxy");
		expect(r, "X11", VR_LISTED, "unknown module steam_overlay.dll (other path)", "X11 listed: other hash");
		expect_no(r, "X11", VR_PASS, "X11 finding");
	}
	{
		// A certificate that the root key did not sign, or not in this form: no module is compared, and none is told as different.
		const SSha256 proxy = hash_of("proxy");
		const std::string line = "sha256_OpenAL32.dll=" + std::string(hex(proxy.b, 32)) + "\n";
		const std::wstring no_root = folder(L"x11_no_root"), key_only = folder(L"x11_key_only");
		for (const std::wstring& p : { no_root, key_only })
			write_text(p, L"modules.txt", "xrGame.dll\nxrCore.dll\n");
		write_text(key_only, L"builds.txt", "release test " + hex(rel.key.pub.xy, 64) + "\n");
		SRelease behind = rel, digit = rel, twice = rel;
		behind.behind = line;
		digit.root = new_key();
		twice.modules += "sha256_XRGAME.DLL=" + std::string(hex(proxy.b, 32)) + "\n";
		const struct { const char* name; const SRelease* rel; std::wstring policy; const char* want; } bad[] = {
			{ "a line behind root_sig", &behind, pol, "the certificate is not signed by the root key: root_sig is not its last line" },
			{ "another root key", &digit, pol, "the certificate is not signed by the root key: the signature is wrong" },
			{ "two lines for one module", &twice, pol, "the certificate is not used: it has two lines for one module" },
			{ "no root key", &rel, no_root, "the certificate cannot be checked: builds.txt has no root key" },
			{ "no root key, but the release key", &rel, key_only, "the certificate cannot be checked: builds.txt has no root key" },
		};
		for (const auto& b : bad) {
			SHeadOptions bent;
			bent.release = b.rel;
			STake a;
			a.begin(bent);
			a.module("xrGame.dll", 0, &proxy);
			a.module("xrCore.dll", 0, &core);
			a.module("OpenAL32.dll", 0, &proxy);
			a.run_to(2 * kSecond);
			a.finish();
			const SRun r = verify(write(d, L"bent.srdm", a.bytes()), b.policy.c_str());
			expect(r, "X11", VR_UNKNOWN, b.want, std::string("X11 unknown: ") + b.name);
			expect(r, "X11", VR_UNKNOWN, "The engine modules were compared with nothing", std::string("X11 unknown: ") + b.name);
			expect_no(r, "X11", VR_FINDING, std::string("X11: ") + b.name);
			expect(r, "X11", VR_LISTED, "unknown module OpenAL32.dll (game folder)", std::string("X11 listed: ") + b.name);
			expect(r, "X11", VR_PASS, "0 engine modules equal", std::string("X11: ") + b.name);
		}
	}
	{
		// A developer take: no certificate. Its engine modules are known by name in modules.txt.
		STake a;
		a.begin();
		a.module("xrGame.dll", 0, &game);
		a.module("xrCore.dll", 0, &core);
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"dev.srdm", a.bytes()), pol.c_str());
		expect(r, "X11", VR_UNKNOWN, "developer build: no certificate", "X11 unknown in a developer take");
		expect_no(r, "X11", VR_LISTED, "X11 developer");
		expect_no(r, "X11", VR_FINDING, "X11 developer");
	}
	{
		STake a;
		a.begin();
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"none.srdm", a.bytes()), pol.c_str());
		expect(r, "X11", VR_UNKNOWN, "no module records", "X11 unknown without modules");
	}
	{
		// Files whose names the recorder writes in other letters: neither the certificate nor a line without a hash knows them, a hash does.
		// A name that is longer than those of the lists is listed as any other.
		STake a;
		a.begin(o);
		const SSha256 other = hash_of("other");
		a.module("xrGame.dll", 0, &game);
		a.module("xrGame.dll", 0, &other, true);
		a.module("steam_overlay.dll", 2, &overlay, true);
		a.module("api_ms_.dll", 1, nullptr, true);			// Windows' own
		a.module(std::string(80, 'n') + ".dll", 2, &other);
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"renamed.srdm", a.bytes()), pol.c_str());
		expect(r, "X11", VR_UNKNOWN, "2 modules whose files have other names than the recorder can write, first xrGame.dll", "X11 unknown: other names");
		expect(r, "X11", VR_LISTED, "unknown module xrGame.dll (game folder)", "X11: another name is no engine module");
		expect(r, "X11", VR_LISTED, "unknown module nnnnnnnn", "X11: a long name");
		check(r.count("X11", VR_LISTED) == 2, "X11 other names: a known hash is known: " + r.all("X11"));
		expect_no(r, "X11", VR_FINDING, "X11 other names");
	}
	for (int lost = 0; lost < 3; ++lost) {
		// Records that found no room, in a group with the list of the modules (1) and in another one (2).
		STake a;
		a.begin(o);
		a.module("xrGame.dll", 0, &game);
		a.module("xrCore.dll", 0, &core);
		a.dropped = lost == 1 ? 2 : 0;
		a.run_to(kSecond);
		a.dropped = lost == 2 ? 2 : 0;
		a.run_to(3 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"lost.srdm", a.bytes()), pol.c_str());
		if (lost == 1) expect(r, "X11", VR_UNKNOWN, "the recorder lost records in 1 groups with a list of the modules, first at 00:00:01.0", "X11 unknown: a lost module");
		else expect_no(r, "X11", VR_UNKNOWN, "X11: no module was lost, " + num(lost));
	}
	{
		// A name of modules.txt without a hash that the certificate does not name.
		const std::wstring pol2 = folder(L"x11_policy2");
		write_text(pol2, L"modules.txt", "xrGame.dll\nxrCore.dll\nxrGameSpy.dll\n");
		write_text(pol2, L"builds.txt", builds);
		STake a, b;
		a.begin(o);
		b.begin();
		for (STake* k : { &a, &b }) {
			k->module("xrGame.dll", 0, &game);
			k->module("xrCore.dll", 0, &core);
			k->module("XRGAMESPY.dll", 0, &overlay);
			k->run_to(2 * kSecond);
			k->finish();
		}
		const SRun r = verify(write(d, L"name.srdm", a.bytes()), pol2.c_str());
		expect(r, "X11", VR_LISTED, "module XRGAMESPY.dll (game folder) is known by its name alone, and the certificate does not name it", "X11 listed: a name alone");
		check(r.count("X11", VR_LISTED) == 1, "X11 a name alone: nothing else is listed: " + r.all("X11"));
		expect_no(verify(write(d, L"name_dev.srdm", b.bytes()), pol2.c_str()), "X11", VR_LISTED, "X11 a name alone in a developer take");
	}
}

// ---------------------------------------------------------------------------------------------
// X17
// ---------------------------------------------------------------------------------------------

static SInputItem item(uint32_t offset, int32_t data, uint32_t time, uint32_t seq)
{
	SInputItem i = { offset, data, time, seq };
	return i;
}

static void test_x17()
{
	const std::wstring d = folder(L"x17");
	{
		// Device records and what was delivered from them; holds need none; a masked key matches.
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 1 * kSecond, 60);
		a.t = 1100000;
		a.device(0, { item(0x11, 0x80, 1000, 1), item(255, 0x80, 1001, 2), item(255, 0, 1002, 3) });
		a.device(1, { item(0, 5, 1000, 1), item(4, -3, 1000, 2), item(12, 0x80, 1001, 3), item(8, 120, 1002, 4) });
		a.t = 1100010;
		a.delivered(0, 0x11);
		a.delivered(0, 255);
		a.delivered(1, 0x1E);								// the console closed between the two hooks: only the item is masked
		a.delivered(3, 0);
		a.delivered(6, 0, 5, -3);
		a.delivered(7, 0, 120, 0);
		a.t = 1120000;
		a.delivered(2, 0x11);								// holds
		a.delivered(5, 0);
		a.t = 1 * kSecond;
		play(a, e, 3 * kSecond, 60);
		a.finish();
		const SRun r = verify(write(d, L"pass.srdm", a.bytes()));
		expect(r, "X17", VR_PASS, "6 delivered input events, each with a device record", "X17 pass");
		expect_no(r, "X17", VR_FINDING, "X17 pass");
	}
	{
		STake a;
		a.begin();
		a.run_to(2 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"none.srdm", a.bytes()));
		expect(r, "X17", VR_UNKNOWN, "no frame or input records", "X17 unknown");
	}
	const auto injected = [](STake& a) {
		SEngine e;
		play(a, e, 1 * kSecond, 60);
		a.t = 1100000;
		a.device(0, { item(0x11, 0x80, 1000, 1) });
		a.t = 1100010;
		a.delivered(0, 0x11);
		a.delivered(0, 0x39);								// space, from nowhere
		a.delivered(1, 0x11);								// a release without its record
		a.t = 1 * kSecond;
		play(a, e, 2 * kSecond, 60);
		play(a, e, 3 * kSecond, 60, [](uint64_t t, SFrameRec&, uint32_t& flags) {
			if (t > 2500000) flags = FRF_TIMERS_DRIVEN | FRF_DRIVEN_BRANCH;
		});
	};
	{
		STake a;
		a.begin();
		injected(a);
		a.finish();
		const SRun r = verify(write(d, L"finding.srdm", a.bytes()));
		expect(r, "X17", VR_FINDING, "TAS-like facts without the TAS mark:", "X17 finding");
		expect(r, "X17", VR_FINDING, "2 input events without a device record (first at 00:00:01.1)", "X17 finding: input");
		expect(r, "X17", VR_FINDING, "frames with driven timers (first at 00:00:02.5", "X17 finding: driven frames");
	}
	{
		// The same with the feature bit: explained.
		STake a;
		a.begin();
		a.feature(1);
		injected(a);
		a.finish();
		const SRun r = verify(write(d, L"marked.srdm", a.bytes()));
		expect(r, "X17", VR_PASS, "TAS-like facts carry the TAS mark", "X17 pass with the mark");
		expect_no(r, "X17", VR_FINDING, "X17 marked");
	}
	{
		// A plug-in of the demo editor is no tool that plays: it explains nothing, and the report does not call it one.
		STake a;
		a.begin();
		a.feature(8);
		injected(a);
		a.finish();
		SRun r = verify(write(d, L"plugin.srdm", a.bytes()));
		expect(r, "X17", VR_FINDING, "TAS-like facts without the TAS mark:", "X17 finding with a plug-in");
		check(r.report.find("TAS         not built in; a plug-in of the demo editor was loaded\n") != std::string::npos, "the report names the plug-in: " + r.report);
		STake b;
		b.begin();
		b.feature(8);
		b.t = 900000;
		b.feature(1);
		b.run_to(2 * kSecond);
		b.finish();
		r = verify(write(d, L"plugin_tool.srdm", b.bytes()));
		check(r.report.find("TAS         used: lockstep (first at 00:00:00); a plug-in of the demo editor was loaded\n") != std::string::npos, "a tool and a plug-in: " + r.report);
	}
	{
		// Odd and honest: the device record was dropped (GAP in the group).
		STake a;
		a.begin();
		SEngine e;
		play(a, e, 1 * kSecond, 60);
		a.t = 1100000;
		a.gap();
		a.delivered(0, 0x11);
		a.t = 1 * kSecond;
		play(a, e, 3 * kSecond, 60);
		a.finish();
		const SRun r = verify(write(d, L"gap.srdm", a.bytes()));
		expect(r, "X17", VR_UNKNOWN, "1 input events in groups that lost records", "X17 unknown: dropped records");
		expect_no(r, "X17", VR_FINDING, "X17 gap");
	}
}

// ---------------------------------------------------------------------------------------------
// X18
// ---------------------------------------------------------------------------------------------

struct SSealedPlan
{
	uint32_t seconds = 12;
	uint8_t status = 0, version = kSealedVersion;
	bool open = true, open_again = false, stream = true, close = true, flush = true;
	std::string schema = "2";
	uint32_t snapshot = 0;				// the group of this second is one in front of a snapshot
	uint32_t torn = 0;					// the same, and the last bundle of that flush was never written
	uint32_t fill = 0;					// so many bytes of another stream in every group
	uint32_t late = 0;					// behind the bundle that is due then so many groups of other epochs come first
	uint32_t skip = ~0u;				// the bundle with this number is not in the file
	bool renumber = false;				// and the ones behind it take its number
	uint32_t lost = 0;					// lost records in the group of the bundle that is left out or cut
	uint32_t twice = ~0u;				// the bundle with this number stands there twice
	uint32_t more = 0;					// bundles of the last flush beyond those that are due
	uint32_t flood = 0;					// in front of the bundle that is due then, in the same cycle, so many groups that their size closed
	uint32_t tail = 0;					// more seconds, in which no bundle is written
	uint32_t cut = ~0u;					// this bundle has no second piece
	uint32_t odd = ~0u;					// this bundle has another size
	uint32_t fewer = 0;					// bundles that the last flush leaves out
	bool named = true;					// the TWIN of the last bundle names the number
	int wrong = 0;						// by so many
	const SRelease* release = nullptr;	// HEAD carries its certificate
};

static STake sealed_take(const SSealedPlan& p)
{
	STake a;
	SHeadOptions o;
	o.schema = p.schema;
	o.release = p.release;
	a.begin(o);
	uint32_t next = 0, shift = 0;
	uint64_t beat = 0;
	const auto bundle = [&](uint32_t size, uint32_t flush = 0) {
		const uint32_t n = next++;
		if (!p.stream) return;
		if (n == p.skip || n == p.cut) a.dropped += p.lost;
		if (n == p.skip) { shift = p.renumber; return; }
		a.bundle(n - shift, n == p.odd ? size + 4096 : size, flush, n == p.cut ? 1 : ~0u);
		if (n == p.twice) a.bundle(n - shift, size, flush);
	};
	const auto flush = [&](uint32_t fewer, bool whole = true) {
		const uint32_t n = SealedFlushBundles(beat) - fewer + (fewer ? 0 : p.more);
		for (uint32_t i = 0; i < n; ++i) bundle(kSealedFull);
		if (whole) bundle(kSealedSmall, p.named ? n + 1 + p.wrong : 0);
	};
	const auto due = [&] {
		const uint64_t k = a.t / kSealedBeatUs;
		if (k <= beat) return;
		beat = k;
		bundle(SealedBeatSize(k));
	};
	if (p.stream && p.open) a.sealed_open(p.status, p.version);
	if (p.open_again) a.sealed_open();
	if (p.status || p.version != kSealedVersion) { a.run_to(p.seconds * kSecond); a.finish(); return a; }
	for (uint32_t s = 1; s <= p.seconds; ++s) {
		a.t += 1020000;
		a.flood(p.fill);
		a.seal();
		for (uint32_t i = 0; i < p.late && a.t / kSealedBeatUs > beat; ++i) {		// one cycle: a level load, a new epoch
			a.t += i ? 1100000 : 100000;
			++a.epoch;
			a.seal();
		}
		for (uint32_t i = 0; i < p.flood && a.t / kSealedBeatUs > beat; ++i) {		// one cycle after a stall
			a.flood(5 << 20);
			a.t += 1200000;
			a.seal();
			if (i + 1 == p.flood) { a.t += 1180000; a.seal(); }		// the last one by time
		}
		due();
		if (s == p.snapshot || s == p.torn) { a.t += 300000; a.seal(); due(); flush(0, s != p.torn); a.seal(); }
	}
	if (p.flush) { a.t += 500000; due(); flush(p.fewer); }
	a.seal();
	for (uint32_t i = 0; i < p.tail; ++i) { a.t += 1020000; a.seal(); }
	if (p.close) a.finish();
	return a;
}

static void test_x18()
{
	const std::wstring d = folder(L"x18");
	int number = 0;
	const auto run = [&](const std::function<void(SSealedPlan&)>& change) {
		SSealedPlan p;
		change(p);
		return verify(write(d, L"take" + std::to_wstring(++number) + L".srdm", sealed_take(p).bytes()));
	};
	const auto passes = [&](const std::string& what, const std::string& part, const std::function<void(SSealedPlan&)>& change) {
		const SRun r = run(change);
		expect(r, "X18", VR_PASS, part, "X18 " + what);
		check(r.lines.size() && r.count("X18", VR_PASS) == 1 && !r.count("X18", VR_FINDING) && !r.count("X18", VR_UNKNOWN) && !r.count("X18", VR_LISTED), "X18 " + what + ": nothing else: " + r.all("X18"));
	};
	const auto one = [&](const std::string& what, int result, const std::string& part, const std::function<void(SSealedPlan&)>& change) {
		const SRun r = run(change);
		expect(r, "X18", result, part, "X18 " + what);
		expect_no(r, "X18", result == VR_FINDING ? VR_PASS : VR_FINDING, "X18 " + what);
	};

	// As the recorder writes it
	passes("a take of 12 s", "sealed part: 13 bundles, 3149824 bytes", [](SSealedPlan&) {});
	passes("a take of 1 s", "sealed part: 13 bundles", [](SSealedPlan& p) { p.seconds = 1; });
	passes("a long take", "sealed part: ", [](SSealedPlan& p) { p.seconds = 330; });
	passes("a snapshot in the first seconds", "sealed part: ", [](SSealedPlan& p) { p.snapshot = 3; });
	passes("a snapshot when a bundle is due", "sealed part: ", [](SSealedPlan& p) { p.snapshot = 4; });
	passes("a late cycle with three epochs", "sealed part: ", [](SSealedPlan& p) { p.late = 3; });
	passes("a late cycle after a stall", "sealed part: ", [](SSealedPlan& p) { p.flood = 2; });
	passes("a longer one", "sealed part: ", [](SSealedPlan& p) { p.flood = 4; });
	passes("a take that is not closed, with a bundle due in its last group", "sealed part: 0 bundles", [](SSealedPlan& p) { p.close = p.flush = false; p.seconds = 6; p.skip = 0; });
	passes("a take that is not closed", "sealed part: 2 bundles", [](SSealedPlan& p) { p.close = p.flush = false; });
	passes("a group without more room", "sealed part: 11 bundles", [](SSealedPlan& p) { p.fewer = 2; });
	// What a release never writes. A HEAD without a schema says nothing about its recorder.
	one("no schema", VR_UNKNOWN, "the HEAD names no schema", [](SSealedPlan& p) { p.schema = "none"; p.stream = false; });
	SRelease rel;
	rel.key = new_key();
	rel.root = new_key();
	for (const char* schema : { "1", "none" }) {
		one(std::string("a release without a sealed part, schema ") + schema, VR_FINDING, "a release always writes a sealed part",
			[&](SSealedPlan& p) { p.schema = schema; p.stream = false; p.release = &rel; });
	}
	passes("a release", "sealed part: ", [&](SSealedPlan& p) { p.release = &rel; });
	passes("schema 1", "schema 1: a recorder of that schema need not write a sealed part", [](SSealedPlan& p) { p.schema = "1"; p.stream = false; });

	// What is missing
	one("no stream", VR_FINDING, "sealed part missing: a recorder of schema 2 always writes one", [](SSealedPlan& p) { p.stream = false; });
	one("no stream in a take that is not closed", VR_FINDING, "sealed part missing", [](SSealedPlan& p) { p.stream = p.close = false; });
	one("no OPEN", VR_FINDING, "it does not begin with its first record", [](SSealedPlan& p) { p.open = false; });
	one("a second OPEN", VR_FINDING, "1 records that the recorder does not write", [](SSealedPlan& p) { p.open_again = true; });
	one("a bundle taken out", VR_FINDING, "1 gaps in the numbers of the bundles, first at 00:00:10.2", [](SSealedPlan& p) { p.skip = 0; });
	one("a bundle taken out, the others numbered anew", VR_FINDING, "1 bundles that are due every 5 s are not there, first at 00:00:05.1", [](SSealedPlan& p) { p.skip = 0; p.renumber = true; });
	one("a bundle taken out of a take with large groups", VR_FINDING, "1 bundles that are due every 5 s are not there, first at 00:00:05.1", [](SSealedPlan& p) { p.skip = 0; p.renumber = true; p.fill = 1 << 20; });
	one("a bundle taken out just before the end", VR_FINDING, "1 bundles that are due every 5 s are not there, first at 00:00:05.1", [](SSealedPlan& p) { p.skip = 0; p.renumber = true; p.seconds = 8; });
	one("a bundle that found no room", VR_UNKNOWN, "1 places without a bundle or a piece, where the recorder counted lost records", [](SSealedPlan& p) { p.skip = 0; p.lost = 1; });
	// Six beats have the size of the bundles of a flush. Behind the gap the first one of those may be the beat or not.
	one("a bundle that found no room, and the end", VR_UNKNOWN, "1 places without a bundle or a piece, where the recorder counted lost records, first at 00:00:07.6",
		[](SSealedPlan& p) { p.skip = 0; p.lost = 1; p.seconds = 7; });
	one("a bundle that found no room, and a snapshot", VR_UNKNOWN, "1 places without a bundle or a piece, where the recorder counted lost records, first at 00:00:06.4",
		[](SSealedPlan& p) { p.skip = 0; p.lost = 1; p.snapshot = 6; });
	one("the same, and a later flush that was cut off", VR_FINDING, "1 snapshots or ends without all their bundles, first at 00:00:08.7",
		[](SSealedPlan& p) { p.skip = 0; p.lost = 1; p.snapshot = 6; p.torn = 8; p.seconds = 9; });
	one("the same without a count", VR_FINDING, "1 gaps in the numbers of the bundles", [](SSealedPlan& p) { p.skip = 0; p.seconds = 7; });
	one("a bundle twice", VR_FINDING, "1 bundles whose number does not rise, first at 00:00:05.1", [](SSealedPlan& p) { p.twice = 0; });
	one("a flush cut off in the take", VR_FINDING, "1 snapshots or ends without all their bundles, first at 00:00:03.3", [](SSealedPlan& p) { p.snapshot = 3; p.skip = 12; p.renumber = true; });
	one("a flush cut off, and another one", VR_FINDING, "1 snapshots or ends without all their bundles, first at 00:00:03.3", [](SSealedPlan& p) { p.snapshot = 3; p.seconds = 4; p.skip = 12; p.renumber = true; });
	one("the last bundle of a copy found no room", VR_UNKNOWN, "1 places without a bundle or a piece, where the recorder counted lost records", [](SSealedPlan& p) { p.snapshot = 3; p.skip = 12; p.lost = 1; });
	one("a due bundle that found no room, and only the last one of the end", VR_UNKNOWN, "1 places without a bundle or a piece, where the recorder counted lost records",
		[](SSealedPlan& p) { p.seconds = 281; p.skip = 56; p.lost = 1; p.fewer = 1; });
	one("a flush cut off at the end of a take that is not closed", VR_FINDING, "1 snapshots or ends without all their bundles", [](SSealedPlan& p) { p.close = false; p.skip = 12; });
	one("the same where records were lost", VR_UNKNOWN, "where the recorder counted lost records", [](SSealedPlan& p) { p.close = false; p.skip = 12; p.lost = 1; });
	one("more bundles than are due", VR_FINDING, "1 snapshots or ends without all their bundles", [](SSealedPlan& p) { p.more = 1; p.named = false; });
	one("groups behind the last bundle", VR_FINDING, "the take is closed, and the last bundle is missing", [](SSealedPlan& p) { p.tail = 1; });
	one("a due bundle that found no room, the others numbered anew", VR_UNKNOWN, "1 bundles that are due every 5 s are not there, where the recorder counted lost records",
		[](SSealedPlan& p) { p.skip = 0; p.renumber = true; p.lost = 1; });
	one("a piece taken out", VR_FINDING, "1 bundles without all their pieces, first at 00:00:05.1", [](SSealedPlan& p) { p.cut = 0; });
	one("another size", VR_FINDING, "1 bundles of another size than their time gives, first at 00:00:05.1", [](SSealedPlan& p) { p.odd = 0; });
	one("another size in the flush", VR_FINDING, "1 bundles of another size than their time gives", [](SSealedPlan& p) { p.odd = 5; });
	one("no flush at the end", VR_FINDING, "the take is closed, and the last bundle is missing", [](SSealedPlan& p) { p.flush = false; });
	one("the last bundle taken out", VR_FINDING, "the take is closed, and the last bundle is missing", [](SSealedPlan& p) { p.skip = 12; });
	one("the last bundle found no room", VR_UNKNOWN, "no last bundle; the recorder counted 1 lost records there", [](SSealedPlan& p) { p.skip = 12; p.lost = 1; });
	one("a flush that names another number", VR_FINDING, "1 snapshots or ends without all their bundles", [](SSealedPlan& p) { p.fewer = 2; p.wrong = 2; });
	one("a short flush of an older recorder", VR_UNKNOWN, "the file does not name their number", [](SSealedPlan& p) { p.fewer = 2; p.named = false; });
	one("a stream that could not begin", VR_LISTED, "the recorder could not begin the sealed part (step 4); it is empty", [](SSealedPlan& p) { p.status = 4; });
	one("records behind such a beginning", VR_FINDING, "there are records behind that", [](SSealedPlan& p) { p.status = 4; p.open_again = true; });
	one("another version", VR_UNKNOWN, "sealed part of version 2", [](SSealedPlan& p) { p.version = 2; });
	{
		// Compressed blocks: told from their heads, and not unpacked. A record of a type of a later version is listed.
		STake a;
		SHeadOptions o;
		o.schema = "2";
		a.begin(o);
		a.sealed_open();
		a.flush();
		const Bytes zeros(500 << 10);
		CDeflater z;
		z.Init(6);
		Bytes packed(zeros.size());
		size_t n = 0;
		check(z.Compress(zeros.data(), zeros.size(), packed.data(), packed.size(), n), "X18 compressed");
		packed.resize(n);
		SBlockHeader h = {};
		h.type = BT_SEALED;
		h.version = 1;
		h.codec = 1;
		h.t_us = a.t;
		h.raw = uint32_t(zeros.size());
		h.stored = uint32_t(n);
		h.records = h.raw / 3;
		for (int i = 0; i < 2000; ++i) {
			h.seq = a.seq();
			Bytes b(40);
			EncodeBlockHeader(h, &b[0]);
			append(b, packed);
			fix_crc(b);
			a.put(b);
		}
		a.run_to(2 * kSecond);
		a.sealed.push_back({ { a.t, 77, Bytes(5) }, { a.t, SEALED_TWIN, Bytes(5) } });
		a.seal();
		a.finish();
		const ULONGLONG before = GetTickCount64();
		const SRun r = verify(write(d, L"packed.srdm", a.bytes()));
		check(GetTickCount64() - before < 5000, "X18 compressed blocks take no time: " + num(GetTickCount64() - before) + " ms");
		expect(r, "X18", VR_FINDING, "2000 compressed blocks, which the recorder does not write, first at 00:00:00.0", "X18 compressed blocks");
		expect_no(r, "X18", VR_PASS, "X18 compressed blocks");
		expect(r, "X18", VR_LISTED, "1 records of an unknown type in the sealed part", "X18 a record of a later version");
		expect(r, "X18", VR_FINDING, "1 records that the recorder does not write", "X18 a TWIN that cannot be read");
	}
	{
		// The last piece of a bundle names another one.
		STake a;
		SHeadOptions o;
		o.schema = "2";
		a.begin(o);
		a.sealed_open();
		a.run_to(1 * kSecond);
		a.bundle(0, kSealedFull, 0, kSealedFull / kSealedPiece - 1);
		a.bundle(9, kSealedFull);
		a.sealed[0].push_back(a.sealed[1].back());
		a.sealed.pop_back();
		a.seal();
		a.finish();
		const SRun r = verify(write(d, L"other_piece.srdm", a.bytes()));
		expect(r, "X18", VR_FINDING, "1 records that the recorder does not write", "X18 a piece of another bundle");
		expect(r, "X18", VR_FINDING, "1 bundles without all their pieces", "X18 a piece of another bundle");
	}
	{
		// The rule alone, when a SEAL could not be read a second time: 64 groups, and a bundle behind them.
		IRule* rule = MakeRuleX18();
		std::unique_ptr<STakeFacts> f(new STakeFacts());
		f->head_read = true;
		f->schema = 2;
		f->st.state = ST_CLOSED;
		f->bad_blocks = 1;
		SBlockHeader h = {};
		h.type = BT_SEALED;
		uint8_t body[200];
		SSealedOpen o = SSealedOpen();
		o.version = kSealedVersion;
		rule->Record(*f, h, 0, SEALED_OPEN, body, Encode(o, body, sizeof(body)));
		for (uint32_t g = 1; g <= 64; ++g) {
			SSealPayload s = {};
			s.t_us = g * kSecond;
			rule->Seal(*f, s);
		}
		SSealedTwin w = SSealedTwin();
		w.bundle = 3;
		rule->Record(*f, h, 64500000, SEALED_TWIN, body, Encode(w, body, sizeof(body)));
		SOut lines;
		CRuleOut out(lines);
		rule->Finish(*f, out);
		check(lines.lines.size() == 1 && lines.lines[0].result == VR_UNKNOWN && strstr(lines.lines[0].text, "a seal could not be read"), "X18 a seal that is not there for its last bundle");
		delete rule;
	}
	{
		STake a;
		SHeadOptions o;
		o.schema = "2";
		a.begin(o);
		a.dropped = 7;
		a.run_to(3 * kSecond);
		a.finish();
		const SRun r = verify(write(d, L"lost.srdm", a.bytes()));
		expect(r, "X18", VR_UNKNOWN, "sealed part missing; the recorder counted 7 lost records in the first group", "X18 the first record found no room");
		expect_no(r, "X18", VR_FINDING, "X18 the first record found no room");
	}
}

// ---------------------------------------------------------------------------------------------
// X3 to X7 and X14: a small world for the actor, the physics, the input chain and the game clock
// ---------------------------------------------------------------------------------------------

static SInputItem item(uint32_t offset, int32_t data, uint32_t time, uint32_t seq);

// One frame after the other, as the engine does it: FRAME (hook 3), the mouse and keyboard poll with its chain (hooks
// 11, 12, 13, 34), the physics of the frame, the ACTOR sample (hook 4), 30 world ticks a second and at the first one in
// 100 ms the weather, which is written when it changed, and again by the key group every 4 s. The members
// are the cheats and oddities of the tests; each is asked with the time in us.
struct SWorld
{
	SEngine e;
	// The physics (PHWorld.cpp FrameStep), in the arithmetic of the build.
	float ph_step = 0.01f, ph_factor = 1.0f, ph_rest = 0.004f;
	uint32_t ph_steps = 1000;
	std::function<uint32_t(uint64_t t)> extra_steps = [](uint64_t) { return 0u; };
	bool count_steps = true;
	// The actor.
	float pos[3] = { 10, 2, -5 }, vel[3] = { 0, 0, 0 };
	uint32_t wish = 0, real_state = 0, actor_flags = ACF_PRESENT | ACF_ALIVE | ACF_FIRST_PERSON;
	float yaw = 0.5f, pitch = 0.0f, speed = 6.0f;
	std::function<void(uint64_t t, SWorld&)> before_sample;
	bool actor = true;
	// The input: the counts of the mouse per frame, W held in [w_from, w_to).
	std::function<int(uint64_t t)> mouse_x = [](uint64_t t) { return int(t / 10000 % 7) - 3; };
	std::function<int(uint64_t t)> mouse_y = [](uint64_t t) { return int(t / 30000 % 5) - 2; };
	float scale_x = 0.002f, scale_y = 0.0015f;
	uint64_t w_from = 1500000, w_to = 4000000;
	bool w_down = false, input = true;
	std::function<void(uint64_t t, SInputLook& l, bool& device, bool& delivered, bool& level)> look_edit;
	// The game clock.
	bool weather = true;
	double game_ms = 36000000, factor = 10, clock_rate = 10;
	uint32_t weather_slot = ~0u, last_global = 0;
	bool streams = true;		// srm_demos_record_world
	uint32_t tick_slot = ~0u;
	bool tick = false;			// in the frame before
	SRec last_sky = {};	// the last weather record
	uint32_t seals = 0;
	uint64_t frame_count = 0;
	uint32_t fps = 100;
	uint32_t frame_flags = 0;
	uint64_t late = 0;			// the next weather record is written so much later (us)

	template <class T> void put(STake& a, uint8_t type, const T& v)
	{
		uint8_t body[64];
		const size_t n = Encode(v, body, sizeof(body));
		check(n > 0, "input encoded");
		SInputRec r = {};
		r.t = a.t;
		r.type = type;
		r.body = Bytes(body, body + n);
		a.input.push_back(r);
	}
	void level(STake& a, uint8_t kind, uint32_t dik, uint32_t action, int dx = 0, int dy = 0)
	{
		const SInputLevel l = { kind, dik, action, dx, dy };
		put(a, INPUT_LEVEL, l);
	}
	void physics(float dt, uint64_t t)
	{
		ph_steps += extra_steps(t);
		float rest = ph_rest + dt * ph_factor;
		if (!(rest < ph_step)) {
			const int n = int(floorf(rest / ph_step));
			rest -= n * ph_step;
			ph_steps += uint32_t(n);
			for (int i = 0; i < 3; ++i)
				pos[i] += vel[i] * (n * ph_step);
		}
		ph_rest = rest;
	}
	void poll(STake& a)
	{
		const uint64_t t = a.t;
		const int dx = mouse_x(t), dy = mouse_y(t);
		if (dx || dy) {
			SInputLook l = { dx, dy, scale_x, scale_y, yaw, pitch, 0, 0 };
			l.yaw1 = yaw + float(dx) * scale_x;
			l.pitch1 = pitch + float(dy) * scale_y;
			if (l.pitch1 > 1.5f) l.pitch1 = 1.5f;
			if (l.pitch1 < -1.5f) l.pitch1 = -1.5f;
			bool device = true, delivered = true, received = true;
			if (look_edit) look_edit(t, l, device, delivered, received);
			if (device) a.device(1, { item(0, l.dx, uint32_t(t / 1000), 1), item(4, l.dy, uint32_t(t / 1000), 1) });
			if (delivered) a.delivered(6, 0, l.dx, l.dy);
			if (received) level(a, 3, 0, 0, l.dx, l.dy);
			put(a, INPUT_LOOK, l);
			yaw = l.yaw1;
			pitch = l.pitch1;
		}
		const bool w = t >= w_from && t < w_to;
		if (w != w_down) {
			a.device(0, { item(0x11, w ? 0x80 : 0, uint32_t(t / 1000), 1) });
			a.delivered(w ? 0 : 1, 0x11);
			level(a, w ? 0 : 1, 0x11, 9);
			w_down = w;
		}
		if (w) {
			a.delivered(2, 0x11);
			level(a, 2, 0x11, 9);
		}
		wish = w ? 1u : 0u;
		vel[0] = w ? speed : 0;
	}
	void run(STake& a, uint64_t until)
	{
		while (true) {
			const uint64_t jitter = (frame_count * 7919 % 13) * (1000000 / fps) / 200;
			const uint64_t t = (e.qpc - kQpc0) / 10 + 1000000 / fps + jitter;
			if (t + 1000 > until) break;
			while (a.t + kSecond <= t) {
				a.t += kSecond;
				a.seal();
				if (++seals % 4 == 0) key(a);
			}
			const uint64_t keep = a.t;
			++frame_count;
			a.t = t;
			SFrameRec f = e.step(kQpc0 + t * 10, frame_flags | (tick ? FRF_WORLD_TICK : 0));
			tick = false;
			f.steps = count_steps ? ph_steps : 0;
			a.frame(f);
			a.t = t + 100;
			if (input) poll(a);
			physics(e.ftime_delta, t);
			a.t = t + 300;
			game_ms += clock_rate * double(uint32_t(f.time_global - last_global));
			last_global = f.time_global;
			if (before_sample) {
				const auto now = before_sample;		// it may take itself away
				now(a.t, *this);
			}
			if (actor) sample(a);
			if (streams && f.time_global * 30 / 1000 != tick_slot) {
				tick_slot = f.time_global * 30 / 1000;
				tick = true;
			}
			if (tick && weather && f.time_global / 100 != weather_slot) {
				weather_slot = f.time_global / 100;
				a.t += late;
				late = 0;
				sky(a);
			}
			a.t = keep;
		}
		a.run_to(until);
	}
	void sample(STake& a)
	{
		SActorRec r = {};
		for (int i = 0; i < 3; ++i) {
			r.word[AW_POSITION + i] = bits(pos[i]);
			r.word[AW_VELOCITY + i] = bits(vel[i]);
		}
		r.word[AW_YAW] = bits(yaw);
		r.word[AW_PITCH] = bits(pitch);
		r.word[AW_REAL_STATE] = real_state;
		r.word[AW_WISHFUL_STATE] = wish;
		r.word[AW_FLAGS] = actor_flags;
		a.actors.push_back({ a.t, r });
	}
	void sky(STake& a)
	{
		SEnvWeather w = {};
		w.cycle = a.id(DK_NAME, "default");
		w.game_time = float(fmod(game_ms, 86400000.0) / 1000);
		w.time_factor = float(factor);
		const size_t before = a.env.size();
		a.rec(a.env, ENV_WEATHER, w);
		if (a.env[before].body == last_sky.body) a.env.pop_back();		// the recorder drops an equal sample
		else last_sky = a.env.back();
	}
	// A key group: the last weather again, with its old values.
	void key(STake& a)
	{
		if (last_sky.body.empty()) return;
		SRec r = last_sky;
		if (r.t < a.t) r.t = a.t;
		a.env.push_back(r);
	}
	static uint32_t bits(float v)
	{
		uint32_t u;
		memcpy(&u, &v, 4);
		return u;
	}
};

// A take of 'seconds' in a world that 'setup' changed first. The variable records say 100 steps per second; a
// release build has no command ph_timefactor.
static SRun world(const std::wstring& dir, const std::wstring& name, uint64_t seconds, const std::function<void(STake&, SWorld&)>& setup,
	bool variables = true, const wchar_t* policy = 0)
{
	STake a;
	SWorld w;
	a.begin();
	if (variables) a.cvarsnap(0, { { "ph_frequency", "100.00000" }, { "ph_iterations", "18" } });
	if (setup) setup(a, w);
	w.run(a, seconds * kSecond);
	a.finish();
	return verify(write(dir, name, a.bytes()), policy);
}

// 'what' happens once, before the first sample at or after 'at' of an honest world of 6 s.
static SRun world_at(const std::wstring& dir, const std::wstring& name, uint64_t at, const std::function<void(STake&, SWorld&)>& what,
	const std::function<void(STake&, SWorld&)>& setup = nullptr)
{
	return world(dir, name, 6, [&](STake& a, SWorld& w) {
		if (setup) setup(a, w);
		w.before_sample = [&a, at, what](uint64_t t, SWorld& x) {
			if (t < at) return;
			x.before_sample = nullptr;
			what(a, x);
		};
	});
}

static void test_x3()
{
	const std::wstring d = folder(L"x3");
	{
		const SRun r = world(d, L"honest.srdm", 12, nullptr);
		expect(r, "X3", VR_PASS, "mouse looks follow the counts of the device", "X3 pass");
		for (int k : { VR_FINDING, VR_LISTED, VR_UNKNOWN }) expect_no(r, "X3", k, "X3 honest");
		// The same honest take is a pass case of the other rules of the world.
		for (const char* rule : { "X4", "X5", "X6", "X14" })
			for (int k : { VR_FINDING, VR_LISTED, VR_UNKNOWN }) expect_no(r, rule, k, "the honest world");
	}
	{
		const SRun r = world(d, L"none.srdm", 3, [](STake&, SWorld& w) { w.input = false; });
		expect(r, "X3", VR_UNKNOWN, "no mouse look records", "X3 unknown without looks");
	}
	for (int part = 0; part < 3; ++part) {
		// A turn without its device records, without the delivered move, without the received move.
		const SRun r = world(d, L"silent.srdm", 5, [&](STake&, SWorld& w) {
			w.look_edit = [part](uint64_t t, SInputLook&, bool& device, bool& delivered, bool& level) {
				if (t < 2500000 || t > 2600000) return;
				(part == 0 ? device : part == 1 ? delivered : level) = false;
			};
		});
		expect(r, "X3", VR_FINDING, "mouse looks without the same counts from the device, first at 00:00:02.5", "X3 finding: no " + num(part));
		expect_no(r, "X3", VR_PASS, "X3 chain");
	}
	{
		// Aim help: the view turns by more than the counts say, with the chain intact.
		const auto edit = [&](const wchar_t* name, const std::function<void(uint64_t, SInputLook&)>& f, bool climb = false) {
			return world(d, name, 5, [&](STake&, SWorld& w) {
				w.mouse_y = [](uint64_t t) { return t / 500000 % 2 ? 3 : -3; };
				w.look_edit = [f](uint64_t t, SInputLook& l, bool&, bool&, bool&) { f(t, l); };
				if (climb) w.real_state = 1u << 11;
			});
		};
		const SRun r = edit(L"turn.srdm", [](uint64_t t, SInputLook& l) { if (t > 3000000 && t < 3100000) l.yaw1 += 0.05f; });
		expect(r, "X3", VR_FINDING, "mouse looks turn by another angle than their counts, first at 00:00:03.0", "X3 finding: yaw");
		const SRun p = edit(L"turn_pitch.srdm", [](uint64_t t, SInputLook& l) {
			if (t > 3000000 && t < 3200000) l.pitch1 = l.pitch0 - float(l.dy) * l.scale_y;
		});
		expect(p, "X3", VR_FINDING, "turn by another angle", "X3 finding: pitch turns the other way");
		// Turns that stop short at many different angles are no limit.
		const SRun s = edit(L"turn_short.srdm", [](uint64_t t, SInputLook& l) {
			if (t > 2000000) l.pitch1 = l.pitch0 + float(l.dy) * l.scale_y * 0.6f;
		});
		expect(s, "X3", VR_FINDING, "turn by another angle", "X3 finding: pitch falls short everywhere");
		const auto stands = [](uint64_t t, SInputLook& l) { if (t > 3000000 && t < 3100000) l.yaw1 = l.yaw0; };
		expect(edit(L"turn_yaw.srdm", stands), "X3", VR_FINDING, "turn by another angle", "X3 finding: yaw stands although the mouse moves");
		// On a ladder the yaw has limits.
		expect(edit(L"ladder.srdm", stands, true), "X3", VR_PASS, "follow the counts", "X3: a ladder limits the yaw");
	}
	{
		// One move of the mouse turns the view twice, each time by its counts.
		const SRun r = world(d, L"twice.srdm", 5, [&](STake& a, SWorld& w) {
			w.look_edit = [&](uint64_t t, SInputLook& l, bool&, bool&, bool&) {
				if (t < 3000000 || t > 3010000) return;
				a.device(1, { item(0, l.dx, 1, 1), item(4, l.dy, 1, 1) });
				a.delivered(6, 0, l.dx, l.dy);
				w.level(a, 3, 0, 0, l.dx, l.dy);
				w.put(a, INPUT_LOOK, l);
				w.put(a, INPUT_LOOK, l);
				a.t += 20;		// the poll of the frame itself
			};
		});
		check(r.count("X3", VR_FINDING) == 1 && r.all("X3").find("X3/2: 1 of ") != std::string::npos,
			"X3 finding: one move, two turns: " + r.all("X3"));
	}
	{
		// Odd and honest: the view at its upper and lower pitch limit, and a yaw of many turns.
		const SRun r = world(d, L"limit.srdm", 10, [](STake&, SWorld& w) {
			w.yaw = 500.0f;
			w.mouse_y = [](uint64_t t) { return t < 4000000 ? 9 : t < 8000000 ? -15 : 3; };
		});
		expect(r, "X3", VR_PASS, "follow the counts", "X3: limits are no finding");
		expect_no(r, "X3", VR_FINDING, "X3 limits");
	}
	{
		// The same with a policy that accepts one such angle: the second one is a finding.
		const std::wstring one = folder(L"x3_one");
		write_text(one, L"limits.txt", "x3_pitch_limits 1\n");
		const SRun r = world(d, L"limit_one.srdm", 10, [](STake&, SWorld& w) {
			w.mouse_y = [](uint64_t t) { return t < 4000000 ? 9 : t < 8000000 ? -15 : 3; };
		}, true, one.c_str());
		expect(r, "X3", VR_FINDING, "turn by another angle", "X3: the number of limits comes from the policy");
	}
	{
		// Recoil writes the view angles between the looks: listed.
		const SRun r = world_at(d, L"writer.srdm", 2000000, [](STake&, SWorld& w) { w.pitch += 0.01f; });
		expect(r, "X3", VR_LISTED, "other writer of the view angles in 1 frames, first at 00:00:02.0, last at 00:00:02.0", "X3 listed");
		expect_no(r, "X3", VR_FINDING, "X3 recoil");
	}
	{
		// A focus change, and dropped records: unknown. With the TAS mark: explained.
		const auto silent = [](SWorld& w) {
			w.look_edit = [](uint64_t t, SInputLook&, bool& device, bool&, bool&) { if (t > 2500000 && t < 2600000) device = false; };
		};
		const SRun r = world_at(d, L"focus.srdm", 2900000, [](STake& a, SWorld&) { SEvtFocus off = { false }; a.ev(EVT_FOCUS, off); },
			[&](STake&, SWorld& w) { silent(w); });
		expect(r, "X3", VR_UNKNOWN, "mouse looks at focus changes", "X3 unknown: focus");
		expect_no(r, "X3", VR_FINDING, "X3 focus");
		const SRun g = world_at(d, L"gap.srdm", 2500000, [](STake& a, SWorld&) { a.gap(); }, [&](STake&, SWorld& w) { silent(w); });
		expect(g, "X3", VR_UNKNOWN, "where records were dropped", "X3 unknown: gap");
		expect_no(g, "X3", VR_FINDING, "X3 gap");
		const SRun m = world(d, L"marked.srdm", 5, [&](STake& a, SWorld& w) {
			silent(w);
			a.feature(4);
		});
		expect(m, "X3", VR_PASS, "in a take with the TAS mark", "X3 marked");
		expect_no(m, "X3", VR_FINDING, "X3 marked");
	}
}

static void test_x4()
{
	const std::wstring d = folder(L"x4");
	const char* const kChain = "each with the one before it";
	{
		expect(world(d, L"honest.srdm", 6, nullptr), "X4", VR_PASS, kChain, "X4 pass");
		const SRun n = world(d, L"none.srdm", 3, [](STake&, SWorld& w) { w.input = false; });
		expect(n, "X4", VR_UNKNOWN, "no input events", "X4 unknown without input");
	}
	{
		// Direct calls into the level: a press, a hold, a button, a wheel turn.
		const SRun p = world_at(d, L"press.srdm", 5000000, [](STake& a, SWorld& w) { w.level(a, 0, 0x39, 4); });
		expect(p, "X4", VR_FINDING, "1 received input events that were not delivered, 0 delivered ones without a device record, first at 00:00:05.0",
			"X4 finding: a press from nowhere");
		const SRun h = world_at(d, L"hold.srdm", 5000000, [](STake& a, SWorld& w) { w.level(a, 2, 0x11, 9); });
		expect(h, "X4", VR_FINDING, "1 received input events", "X4 finding: a hold from nowhere");
		const SRun b = world_at(d, L"button.srdm", 5000000, [](STake& a, SWorld& w) { w.level(a, 0, 0x200, 33); });
		expect(b, "X4", VR_FINDING, "1 received input events", "X4 finding: a button from nowhere");
		const SRun w = world_at(d, L"wheel.srdm", 5000000, [](STake& a, SWorld& x) { x.level(a, 4, 0, 0, 120); });
		expect(w, "X4", VR_FINDING, "1 received input events", "X4 finding: a wheel turn from nowhere");
	}
	{
		// Injected before the dispatch: delivered, no device record. And a key that is held although it went up.
		const SRun p = world_at(d, L"injected.srdm", 5000000, [](STake& a, SWorld& w) {
			a.delivered(0, 0x39);
			w.level(a, 0, 0x39, 4);
		});
		expect(p, "X4", VR_FINDING, "0 received input events that were not delivered, 1 delivered ones", "X4 finding: injected press");
		const SRun h = world_at(d, L"held.srdm", 5000000, [](STake& a, SWorld& w) {
			for (int i = 0; i < 5; ++i) {
				a.delivered(2, 0x11);
				w.level(a, 2, 0x11, 9);
			}
		});
		expect(h, "X4", VR_FINDING, "1 delivered ones without a device record", "X4 finding: held, but the device says up; once");
		const SRun m = world_at(d, L"marked.srdm", 5000000, [](STake& a, SWorld&) { a.delivered(0, 0x39); },
			[](STake& a, SWorld&) { a.feature(4); });
		expect(m, "X4", VR_PASS, "in a take with the TAS mark", "X4 marked");
		expect_no(m, "X4", VR_FINDING, "X4 marked");
	}
	{
		// Buttons and the wheel with their whole chain.
		const SRun r = world_at(d, L"buttons.srdm", 5000000, [](STake& a, SWorld& w) {
			a.device(1, { item(13, 0x80, 1, 1), item(8, 120, 1, 2) });
			a.delivered(3, 1);
			w.level(a, 0, 0x200, 33);
			a.delivered(5, 1);
			w.level(a, 2, 0x200, 33);
			a.delivered(7, 0, 120);
			w.level(a, 4, 0, 0, 120);
		});
		expect(r, "X4", VR_PASS, kChain, "X4 pass: buttons and wheel");
	}
	{
		// Odd and honest. The menu closes and the level presses the held keys again: the press comes without a
		// delivered one, the MENU record just behind it.
		const auto menu = [](STake& a) { SEvtMenu off = { false }; a.ev(EVT_MENU, off); };
		const SRun r = world_at(d, L"activate.srdm", 5000000, [&](STake& a, SWorld& w) {
			w.level(a, 0, 0x2A, 7);
			a.t += 50;
			menu(a);
		});
		expect(r, "X4", VR_PASS, kChain, "X4: a press at a change of the receiver");
		// The same with the MENU record in the next group.
		const SRun l = world_at(d, L"activate_late.srdm", 4990000, [&](STake& a, SWorld& w) {
			w.level(a, 0, 0x2A, 7);
			w.before_sample = [&a, menu](uint64_t t, SWorld& x) {
				if (t < 5010000) return;
				x.before_sample = nullptr;
				menu(a);
			};
		});
		expect(l, "X4", VR_PASS, kChain, "X4: the change of the receiver in the next group");
		// A press of a key that the device shows held.
		const SRun h = world_at(d, L"again.srdm", 3000000, [](STake& a, SWorld& w) { w.level(a, 0, 0x11, 9); });
		expect(h, "X4", VR_PASS, kChain, "X4: a press of a held key");
		// The engine releases the held keys when the receiver goes.
		const SRun u = world_at(d, L"release.srdm", 5000000, [](STake& a, SWorld& w) { w.level(a, 1, 0x1E, 11); });
		expect(u, "X4", VR_PASS, kChain, "X4: a release by itself");
		// A masked key: the console was on top and closed.
		const SRun k = world_at(d, L"masked.srdm", 5000000, [](STake& a, SWorld& w) {
			a.device(0, { item(255, 0x80, 1, 1) });
			a.delivered(0, 255);
			w.level(a, 0, 0x2A, 7);
		});
		expect(k, "X4", VR_PASS, kChain, "X4: the console closed");
		// A tutorial of the game stands in front of the level and passes its keys on (CUISequencer): the recorder masks a key that the level is not the
		// first to get, so a held one is delivered as a masked key in every frame and received as itself.
		const SRun t = world_at(d, L"tutorial.srdm", 5000000, [](STake& a, SWorld& w) {
			a.device(0, { item(255, 0x80, 1, 1) });
			a.delivered(0, 255);
			w.level(a, 0, 0x1F, 10);
			for (int i = 0; i < 3; ++i) {
				a.delivered(2, 255);
				a.delivered(2, 255);
				w.level(a, 2, 0x1F, 10);
				w.level(a, 2, 0x20, 12);
			}
		});
		expect(t, "X4", VR_PASS, kChain, "X4: keys held in a tutorial");
		expect_no(t, "X4", VR_FINDING, "X4 tutorial");
		// A masked one of long ago explains nothing.
		const SRun o = world_at(d, L"tutorial_over.srdm", 5000000, [](STake& a, SWorld& w) {
			a.delivered(2, 255);
			w.before_sample = [&a](uint64_t at, SWorld& x) {
				if (at < 5500000) return;
				x.before_sample = nullptr;
				x.level(a, 2, 0x1F, 10);
			};
		});
		expect(o, "X4", VR_FINDING, "1 received input events", "X4 finding: a hold long after a masked one");
	}
	{
		const SRun g = world_at(d, L"gap.srdm", 5000000, [](STake& a, SWorld& w) { a.gap(); w.level(a, 2, 0x11, 9); });
		expect(g, "X4", VR_UNKNOWN, "1 input events at focus changes or where records were dropped", "X4 unknown: gap");
		expect_no(g, "X4", VR_FINDING, "X4 gap");
		const SRun f = world_at(d, L"focus.srdm", 5000000, [](STake& a, SWorld&) {
			SEvtFocus on = { true };
			a.ev(EVT_FOCUS, on);
			a.delivered(0, 0x39);
		});
		expect(f, "X4", VR_UNKNOWN, "1 input events at focus changes", "X4 unknown: focus");
		expect_no(f, "X4", VR_FINDING, "X4 focus");
	}
	{
		// The wishful state goes forward without a key: a script, or a write into memory.
		const SRun r = world_at(d, L"state.srdm", 5500000, [](STake&, SWorld& w) { w.wish = 1; });
		expect(r, "X4", VR_LISTED, "movement state goes on without a key in 1 samples, first at 00:00:05.5", "X4 listed");
		expect_no(r, "X4", VR_FINDING, "X4 state");
	}
}

// 72 frames of a real take (w1-p17-r2, Cordon, R2, about 520 fps): QPC since the frame before, the bits of the measured
// value and of fTimeDelta, and the advance of dwTimeGlobal.
struct SRealFrame { uint32_t d_qpc, measured, ftime_delta, d_global; };
static const uint32_t kRealFirstDelta = 0x3ad52eb3;
static const SRealFrame kReal[] = {
	{ 17499, 0x3ae5598c, 0x3ae3bba9, 2 }, { 19616, 0x3b008c82, 0x3afe2947, 2 }, { 18130, 0x3aeda22f, 0x3aef494b, 2 },
	{ 16701, 0x3adae3e7, 0x3adcee0b, 2 }, { 22111, 0x3b10e66d, 0x3b0d74e2, 2 }, { 17739, 0x3ae87eda, 0x3aed898b, 2 },
	{ 16284, 0x3ad56cae, 0x3ad7d5f7, 1 }, { 16317, 0x3ad5dec4, 0x3ad61116, 2 }, { 21655, 0x3b0de962, 0x3b0a6c7f, 2 },
	{ 19522, 0x3affda40, 0x3b00f9dc, 2 }, { 18385, 0x3af0f678, 0x3af2a964, 2 }, { 16351, 0x3ad64d7f, 0x3ad9237c, 1 },
	{ 16819, 0x3adc6922, 0x3adc155e, 2 }, { 17086, 0x3adfefbf, 0x3adf8d1b, 2 }, { 16534, 0x3ad8b38b, 0x3ad962e6, 2 },
	{ 16262, 0x3ad51f82, 0x3ad58ca5, 1 }, { 17240, 0x3ae1f47c, 0x3ae0b6e6, 2 }, { 17821, 0x3ae991ff, 0x3ae8af49, 2 },
	{ 22550, 0x3b13c6f2, 0x3b10a237, 2 }, { 23796, 0x3b1bf310, 0x3b1ad160, 2 }, { 23707, 0x3b1b5c11, 0x3b1b4e32, 3 },
	{ 16302, 0x3ad5a914, 0x3adf5b02, 1 }, { 15908, 0x3ad07bae, 0x3ad1f86a, 2 }, { 16577, 0x3ad9472f, 0x3ad88c1b, 2 },
	{ 18770, 0x3af60250, 0x3af31017, 1 }, { 23255, 0x3b186262, 0x3b154c8c, 3 }, { 27591, 0x3b34d057, 0x3b31a98f, 3 },
	{ 23210, 0x3b181a3e, 0x3b1aa893, 2 }, { 15714, 0x3acded5e, 0x3ad84425, 1 }, { 15742, 0x3ace58be, 0x3acf56ae, 2 },
	{ 25319, 0x3b25eae1, 0x3b1fb153, 3 }, { 19559, 0x3b002e8f, 0x3b03553c, 1 }, { 16586, 0x3ad96207, 0x3adde945, 2 },
	{ 18865, 0x3af74470, 0x3af4bb51, 2 }, { 17172, 0x3ae11051, 0x3ae307d1, 2 }, { 15375, 0x3ac98295, 0x3acc0fe7, 1 },
	{ 15223, 0x3ac7848e, 0x3ac7f8e4, 2 }, { 15043, 0x3ac52894, 0x3ac5709c, 1 }, { 14958, 0x3ac40b5d, 0x3ac42f16, 2 },
	{ 16593, 0x3ad97628, 0x3ad75573, 1 }, { 20032, 0x3b034671, 0x3b00ea12, 2 }, { 15054, 0x3ac54d7d, 0x3acb5af4, 2 },
	{ 15713, 0x3acded5e, 0x3acdab86, 2 }, { 22500, 0x3b13730f, 0x3b0efcee, 2 }, { 17753, 0x3ae8add4, 0x3aee023a, 2 },
	{ 16782, 0x3adbf3b1, 0x3addc1f2, 1 }, { 16467, 0x3ad7d2ba, 0x3ad86aa6, 2 }, { 16308, 0x3ad5bd36, 0x3ad601c1, 2 },
	{ 20594, 0x3b06f3a5, 0x3b04282b, 2 }, { 30595, 0x3b487e89, 0x3b41a918, 3 }, { 23633, 0x3b1ae198, 0x3b1ec258, 2 },
	{ 23185, 0x3b17f04c, 0x3b189ee7, 2 }, { 22548, 0x3b13c397, 0x3b143feb, 3 }, { 22138, 0x3b111567, 0x3b116674, 2 },
	{ 21555, 0x3b0d3fef, 0x3b0daa2f, 2 }, { 17982, 0x3aebb194, 0x3af0750f, 2 }, { 20635, 0x3b07386e, 0x3b05b8a3, 2 },
	{ 21168, 0x3b0ab855, 0x3b0a385c, 2 }, { 17681, 0x3ae7bc3c, 0x3aec34ae, 2 }, { 20928, 0x3b0925ae, 0x3b073e25, 2 },
	{ 17639, 0x3ae72bf4, 0x3aeb1a63, 2 }, { 20373, 0x3b05828b, 0x3b03ea02, 2 }, { 20827, 0x3b087c3b, 0x3b080735, 2 },
	{ 19521, 0x3affd6e5, 0x3b00bb06, 2 }, { 17012, 0x3adefacd, 0x3ae26d86, 1 }, { 16575, 0x3ad93d1e, 0x3ada285b, 2 },
	{ 20249, 0x3b04b0d4, 0x3b02545d, 2 }, { 17359, 0x3ae38723, 0x3ae6d74b, 2 }, { 22073, 0x3b10a4fe, 0x3b0db8dc, 2 },
	{ 17184, 0x3ae13895, 0x3ae70b18, 2 }, { 17091, 0x3ae00086, 0x3ae0b4c8, 1 }, { 18630, 0x3af42932, 0x3af23727, 2 },
};

// The real frames 'rounds' times over, with the physics replayed over them. Only within a round is the filter chain
// that of the game.
static STake real_chain(int rounds)
{
	STake a;
	a.begin();
	a.cvarsnap(0, { { "ph_frequency", "100.00000" }, { "ph_timefactor", "1." } });
	SWorld w;
	SFrameRec f = {};
	f.qpc = kQpc0 + 1000;
	f.ftime_delta = f.measured = kRealFirstDelta;
	f.flags = FRF_ACTIVE | FRF_LEVEL_READY | FRF_RENDERED;
	f.frame = 1;
	f.steps = w.ph_steps;
	a.frame_base.steps = w.ph_steps;
	a.t = 100;
	a.frame(f);
	for (int round = 0; round < rounds; ++round)
		for (const SRealFrame& r : kReal) {
			w.physics(BitsFloat(f.ftime_delta), 0);
			f.qpc += r.d_qpc;
			f.measured = r.measured;
			f.ftime_delta = r.ftime_delta;
			f.time_global += r.d_global;
			++f.frame;
			f.steps = w.ph_steps;
			a.t = (f.qpc - kQpc0) / 10;
			a.frame(f);
		}
	a.t = 2 * kSecond;
	a.seal();
	a.finish();
	return a;
}

static void test_x5()
{
	const std::wstring d = folder(L"x5");
	const auto no_line = [](const SRun& r, const std::string& part, const std::string& what) {
		check(!r.has("X5", VR_LISTED, part) && !r.has("X5", VR_FINDING, part), what + ": no line '" + part + "', got " + r.all("X5"));
	};
	for (uint32_t fps : { 9u, 30u, 60u, 144u, 900u }) {
		const SRun r = world(d, L"honest.srdm", 30, [&](STake&, SWorld& w) { w.fps = fps; w.actor = w.weather = w.input = false; });
		expect(r, "X5", VR_PASS, "fit ph_frequency and ph_timefactor, but for 0 frames with extra steps, 0 more than their time gives", "X5 pass at " + num(fps));
		expect_no(r, "X5", VR_FINDING, "X5 pass at " + num(fps));
	}
	{
		// Frames of very different length: the steps of a record belong to the frame before it.
		const SRun r = world(d, L"uneven.srdm", 30, [](STake&, SWorld& w) {
			w.before_sample = [](uint64_t, SWorld& x) { x.fps = x.frame_count % 3 ? 200 : 25; };
		});
		expect(r, "X5", VR_PASS, "fit ph_frequency and ph_timefactor, but for 0 frames with extra steps, 0 more than their time gives", "X5 pass with uneven frames");
	}
	{
		const SRun n = world(d, L"nosteps.srdm", 3, [](STake&, SWorld& w) { w.count_steps = false; });
		expect(n, "X5", VR_UNKNOWN, "the frames count no physics steps", "X5 unknown: no capture");
		const SRun f = world(d, L"lockstep.srdm", 3, [](STake&, SWorld& w) { w.frame_flags = FRF_DRIVEN_BRANCH; });
		expect(f, "X5", VR_UNKNOWN, "none with known variables outside loads and lockstep", "X5 unknown: lockstep");
		const SRun v = world(d, L"novariables.srdm", 3, nullptr, false);
		expect(v, "X5", VR_UNKNOWN, "none with known variables", "X5 unknown: no variables");
		STake b;
		b.begin();
		b.run_to(2 * kSecond);
		b.finish();
		expect(verify(write(d, L"noframes.srdm", b.bytes())), "X5", VR_UNKNOWN, "no frame records", "X5 unknown: no frames");
	}
	{
		// fixed_step or phTimefactor written in memory while the records say 100 and 1.
		const auto cheat = [&](const wchar_t* name, float step, float factor, uint32_t fps, int mark) {
			return world(d, name, 30, [&](STake& a, SWorld& w) {
				w.ph_step = step;
				w.ph_factor = factor;
				w.fps = fps;
				if (mark >= 0) a.feature(uint8_t(mark));
			});
		};
		const SRun t = cheat(L"factor.srdm", 0.01f, 1.05f, 100, -1);
		expect(t, "X5", VR_FINDING, "in 3 windows of 10 s, first at 00:00:00.0 (105 per cent of the steps)", "X5 finding: time factor 1.05");
		const SRun s = cheat(L"slow.srdm", 0.01f, 0.98f, 300, -1);
		expect(s, "X5", VR_FINDING, "(98 per cent of the steps)", "X5 finding: time factor 0.98");
		const SRun f = cheat(L"frequency.srdm", 0.005f, 1, 60, -1);
		expect(f, "X5", VR_FINDING, "(200 per cent of the steps)", "X5 finding: 200 steps per second");
		const SRun m = cheat(L"marked.srdm", 0.01f, 1.05f, 100, 5);
		expect(m, "X5", VR_PASS, "the TAS mark names tools that step the world", "X5 marked");
		expect_no(m, "X5", VR_FINDING, "X5 marked");
		const SRun r = cheat(L"marked_replayer.srdm", 0.01f, 1.05f, 100, 0);
		expect(r, "X5", VR_FINDING, "do not fit", "X5: the replayer explains no step size");
	}
	{
		// Odd and honest: a command changes the factor, and the world follows from that frame on.
		const SRun c = world(d, L"command.srdm", 30, [](STake& a, SWorld& w) {
			w.before_sample = [&a](uint64_t t, SWorld& x) {
				if (t < 12000000) return;
				x.before_sample = nullptr;
				x.ph_factor = 0.5f;
				a.cmd("ph_timefactor", "0.5");
				a.t += 5;
				a.cvar("ph_timefactor", "0.5");
			};
		});
		expect(c, "X5", VR_PASS, "fit ph_frequency", "X5: a recorded change of the factor");
		expect_no(c, "X5", VR_FINDING, "X5 command");
		// Two crouches a second, each with a box activation of 11 steps.
		const SRun b = world(d, L"crouch.srdm", 30, [](STake&, SWorld& w) {
			w.extra_steps = [](uint64_t t) { return t / 500000 != (t + 10000) / 500000 ? 11u : 0u; };
		});
		expect(b, "X5", VR_PASS, "frames with extra steps", "X5: box activations");
		check(!b.has("X5", VR_PASS, "but for 0 frames with extra steps"), "X5: the extra steps are counted: " + b.all("X5"));
		expect_no(b, "X5", VR_LISTED, "X5: box activations");
		for (uint32_t more : { 2u, 3u }) {
			// Two steps more in one of five frames, which is 0.4 of what the time gives, and three in one of three frames, which is 1.0. Neither is above the
			// share of such frames that a window may have.
			const SRun s = world(d, L"more_steps.srdm", 30, [&](STake&, SWorld& w) {
				w.fps = 100;
				w.extra_steps = [more](uint64_t t) { return t / 10000 % (more == 2 ? 5 : 3) == 0 ? more : 0u; };
			});
			const std::string what = "X5: many extra steps, " + num(more);
			expect_no(s, "X5", VR_FINDING, what);
			expect(s, "X5", VR_PASS, more == 2 ? " frames with extra steps, 11" : " frames with extra steps, 29", what);
			if (more == 2) expect_no(s, "X5", VR_LISTED, what);
			else expect(s, "X5", VR_LISTED, "extra physics steps in 3 windows of 10 s, up to ", what);
		}
		// The share of such frames comes from the policy.
		const std::wstring strict = folder(L"x5_share");
		write_text(strict, L"limits.txt", "x5_extra_share 0.01\n");
		const SRun s = world(d, L"crouch_strict.srdm", 30, [](STake&, SWorld& w) {
			w.extra_steps = [](uint64_t t) { return t / 500000 != (t + 10000) / 500000 ? 11u : 0u; };
		}, true, strict.c_str());
		expect(s, "X5", VR_FINDING, "in 3 windows of 10 s", "X5 finding: more extra steps than the policy accepts");
	}
	for (int how = 0; how < 33; ++how) {
		// Behind a quickload 21 numbers are missing, once in 5 s. The frames that are not there made no steps of their own (0), 40 (1), 120 in each place (2),
		// in two of them (3), and 700 in one (4). Behind a real load the world begins at 0, and there are 120 in it each time (5).
		// The numbers follow on, with 120 (6). 25 in each of ten frames of the precache behind the first two (7). 300 in the second frame, where the engine
		// activates the boxes of a load (8), and 700 there once (9). 65 that the time and 0.2 s cover (10), and 85 (11). 120 with driven clocks (12), in a take
		// that names a tool which steps the world (13), and behind a frame without a level and without a LOADSTEP (14). The counter goes back (15).
		// A real load, and quickloads without steps of their own behind it (16). The world stands for 40 frames of
		// the precache, and three behind them have 30 each (17). In the second frame 4 and 8 bodies whose boxes find no free place, 150 steps each (18, 19).
		// 40 and 30 behind each of nine quickloads (20) and 30 behind each (21). A new epoch without a record, with 100 in front of its first F (22), beside a lost
		// record (23), and with the record of a quickload for the first one only (24). Two quickloads within a second, both with their record (25).
		// The game is paused in the first five frames behind the quickload, and the boxes make 600 steps in the first one that is not (26). The same one
		// frame later (27). 40 steps in each of the paused frames (28). An epoch with a LOADSTEP and no other record (29), and with a KERNEL that quits (30).
		// 600 steps in the second frame, and the pause begins there (31). 65 steps there, which the time and 0.2 s cover (32).
		int places = 0;
		uint32_t since = 1000;
		const SRun r = x2_take(d, 50, 28, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			// The steps are compared with the time, so each place is as long as a frame.
			if (n == 1) a.load_us = 0, a.cvarsnap(0, { { "ph_frequency", "100.00000" }, { "ph_iterations", "18" }, { "ph_timefactor", "1." } });
			const uint32_t k = uint32_t(t / ((how == 20 || how == 21 ? 3 : 5) * kSecond));
			if (n == 1 && how == 13) a.feature(5);
			if (how == 25 && since == 10) {
				a.quickload_at(t - 1000);
				flags = FRF_PRECACHE;
			}
			const bool pausing = how >= 26 && how <= 28;
			if (int(k) == places) {
				if (pausing && ++since < 20) {
					flags = FRF_PRECACHE | (since < 5 ? FRF_PAUSED : 0);
					if (since == 5) e.pause((e.qpc + 1000), false), a.pause_at((e.qpc - kQpc0) / 10 + 100, false);
					if (since <= 5) e.steps -= 2;
					if (since == (how == 26 ? 6u : 7u) && how != 28) e.steps += 600;
					if (how == 28 && since >= 1 && since <= 5) e.steps += 40;
					return 0.;
				}
				if (pausing) return 0.;
				if (how == 31 && since < 19) flags = FRF_PRECACHE;
				if (how == 31 && since == 0) e.steps += 600;
				if (++since < 20 && ((how >= 7 && how <= 9) || how == 20)) flags = FRF_PRECACHE;
				if (how == 17 && since < 50) flags = FRF_PRECACHE, e.steps += since <= 40 ? uint32_t(-2) : since <= 43 ? 30 : 0;
				if (how == 20 && since == 4) e.steps += 30;
				if (how == 7 && since >= 2 && since < 12) e.steps += 25;
				if (since == 1 && (how == 8 || (how == 9 && k == 2))) e.steps += how == 8 ? 300 : 700;
				if (since == 1 && how == 32) e.steps += 65;
				if (since == 1 && (how == 18 || how == 19)) e.steps += how == 18 ? 600 : 1200;
				return 0.;
			}
			places = int(k);
			since = 0;
			if (how == 29 || how == 30) {
				if (how == 29) a.load_steps_at(t - 1000, 1), e.steps = 0;
				else {
					const SEvtKernel quit = { KERNEL_QUIT, 0, 0 };
					a.ev_at(t - 1000, EVT_KERNEL, quit);
				}
				a.epoch_at(t - 1000);
				return 0.;
			}
			if (how >= 22 && how <= 24) {
				if (how == 24 && k == 1) a.quickload_at(t - 1000);
				else a.epoch_at(t - 1000);
				if (how == 23) a.dropped = 1;
				e.steps += how == 22 ? 100 : 60;
				if (how == 24 && k == 1) flags = FRF_PRECACHE;
				return 0.;
			}
			flags = how == 12 ? FRF_PRECACHE | FRF_DRIVEN_BRANCH : FRF_PRECACHE;
			if (how != 6) e.frame += 21;
			if (how == 5 || (how == 16 && k == 1)) {
				a.kernel_at(t - 3000);
				a.load_steps_at(t - 1000, 1);
				e.steps = 0;
			} else a.quickload_at(t - 1000);
			e.steps += how == 1 ? 40 : how == 2 || how == 5 || how == 6 || (how >= 12 && how <= 14) || (how == 3 && k < 3) ? 120 : how == 4 && k == 2 ? 700 : how == 10 ? 65 : how == 11 ? 85 : how == 20 ? 40 : how == 21 ? 30 : 0;
			if (how == 15) e.steps -= 100;
			if (pausing) {
				e.pause(e.qpc + 1000, true);
				a.pause_at((e.qpc - kQpc0) / 10 + 100, true);
				flags |= FRF_PAUSED;
			}
			return 0.;
		}, [&](STake&, SEngine&, uint32_t, uint64_t t, SFrameRec& f) {
			if (how == 14 && t % (5 * kSecond) > 4900000) f.flags &= ~uint32_t(FRF_LEVEL_READY);
		});
		const std::string what = "X5: missing frames, " + num(how), in = "behind loads or missing frames in ", part = " places are more physics steps than their time allows, up to ";
		const std::string second = "the second frame behind ", none = " times an epoch begins, and no record of a load is there for it, first at 00:00:", all = " places behind loads or missing frames have ";
		if (how == 2 || (how >= 5 && how <= 7) || how == 11 || how == 17 || how == 27) expect(r, "X5", VR_FINDING, in + "5" + part, what);
		else if (how == 4) expect(r, "X5", VR_FINDING, in + "1" + part + "6", what);
		else if (how == 3 || how == 13) expect_no_part(r, "X5", part, what);
		else no_line(r, part, what);
		if (how == 3) expect(r, "X5", VR_LISTED, in + "2" + part, what);
		if (how == 13) expect(r, "X5", VR_LISTED, in + "5" + part, what);
		if (how == 8 || how == 18 || how == 19 || how == 26 || how == 28 || how == 31)
			expect(r, "X5", VR_LISTED, second + "5 loads has more physics steps than its time allows, up to " + (how == 8 ? "2" : how == 19 ? "11" : how == 28 ? "18" : "5"), what);
		else if (how == 9) expect(r, "X5", VR_LISTED, second + "1 loads has more physics steps than its time allows, up to 6", what);
		else no_line(r, second, what);
		if (how == 20) expect(r, "X5", VR_LISTED, "9" + all + "6", what);
		// The world stands and has too many steps then: the time in which it stood does not pay for them.
		if (how == 17) expect(r, "X5", VR_LISTED, "5" + all + "4", what);
		if (how == 8 || how == 9 || how == 18 || how == 19 || how == 26 || how == 28 || how == 31) no_line(r, all, what);
		if (how == 22 || how == 30) expect(r, "X5", VR_LISTED, "5" + none + "05.0", what);
		else if (how == 24) expect(r, "X5", VR_LISTED, "4" + none + "10.0", what);
		else no_line(r, none, what);
		if (how < 2 || how == 12 || (how >= 14 && how <= 16) || how == 21 || how == 23 || how == 25 || how == 29 || how == 32) expect_no(r, "X5", VR_LISTED, what);
	}
	for (uint32_t more : { 0u, 1u }) {
		// One frame of the precache in each three, with a step more in each. No place is above its bound.
		const SRun r = x2_take(d, 50, 28, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			if (n == 1) a.cvarsnap(0, { { "ph_frequency", "100.00000" }, { "ph_iterations", "18" }, { "ph_timefactor", "1." } });
			if (n < 60 || n % 3) return 0.;
			a.picture_at(t - 1000);
			flags = FRF_PRECACHE;
			e.steps += more;
			return 0.;
		});
		const std::string what = "X5: a step more in each load, " + num(more);
		expect_no(r, "X5", VR_FINDING, what);
		if (more) expect(r, "X5", VR_LISTED, " places behind loads or missing frames have 38", what);
		else expect_no(r, "X5", VR_LISTED, what);
	}
	{
		// Five steps more behind a new picture mode, and a long frame without steps of its own in the same place. It does not pay for them.
		const SRun r = x2_take(d, 50, 28, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			if (n == 1) a.cvarsnap(0, { { "ph_frequency", "100.00000" }, { "ph_iterations", "18" }, { "ph_timefactor", "1." } });
			if (n < 60 || n % 6 > 2) return 0.;
			if (n % 6 == 0) a.picture_at(t - 1000), e.steps += 5;
			flags = FRF_PRECACHE;
			return 0.;
		}, [](STake&, SEngine& e, uint32_t n, uint64_t, SFrameRec& f) {
			if (n >= 60 && n % 6 == 1) f.ftime_delta = float_word(e.ftime_delta = 0.1f);
		});
		expect(r, "X5", VR_LISTED, " places behind loads or missing frames have ", "X5: a long frame behind extra steps");
	}
	for (uint32_t phase = 0; phase < 3; ++phase) {
		// The same without steps of their own, and one of three frames is long. Its steps stand in the frame behind it, which is short.
		const SRun r = world(d, L"uneven_loads.srdm", 30, [&](STake&, SWorld& w) {
			w.before_sample = [phase](uint64_t, SWorld& x) {
				x.fps = x.frame_count % 3 ? 200 : 25;
				x.frame_flags = x.frame_count > 60 && x.frame_count % 3 == phase ? FRF_PRECACHE : 0;
			};
		});
		expect_no(r, "X5", VR_FINDING, "X5: loads and uneven frames, " + num(phase));
		expect_no(r, "X5", VR_LISTED, "X5: loads and uneven frames, " + num(phase));
	}
	{
		// The last window has ten frames that are compared, and the boxes of one crouch in them: too few for a share.
		bool crouched = false;
		const SRun r = x2_take(d, 50, 12, [&](STake& a, SEngine& e, uint32_t n, uint64_t t, uint32_t& flags) {
			if (n == 1) a.cvarsnap(0, { { "ph_frequency", "100.00000" }, { "ph_iterations", "18" }, { "ph_timefactor", "1." } });
			if (t > 10200000) flags = FRF_PRECACHE;
			if (t > 10100000 && !crouched) e.steps += 40, crouched = true;
			return 0.;
		});
		check(crouched, "X5: a short window");
		expect_no(r, "X5", VR_LISTED, "X5: a short window");
	}
	{
		// The float chain of the game, for X5 and for X2 with no failing frame allowed.
		const SRun r = verify(write(d, L"real.srdm", real_chain(10).bytes()));
		expect(r, "X5", VR_PASS, "720 frames fit ph_frequency and ph_timefactor, but for 0 frames", "X5: the chain of the game");
		const std::wstring strict = folder(L"x5_strict");
		write_text(strict, L"limits.txt", "x2_window_share 0\n");
		const SRun x2 = verify(write(d, L"real_x2.srdm", real_chain(1).bytes()), strict.c_str());
		expect(x2, "X2", VR_PASS, "72 of 73 frames", "X2: the chain of the game");
	}
}

static void test_x6_x7()
{
	const std::wstring d = folder(L"x6");
	const char* const kMoves = " single steps from one actor sample to the next fit the velocity in the file, within 30 cm and what one physics step and a change of the velocity add; longer ways are not added up";
	for (uint32_t fps : { 9u, 25u, 60u, 144u, 600u }) {
		// Walks, stops at once, falls and lands.
		const SRun r = world(d, L"honest.srdm", 12, [&](STake&, SWorld& w) {
			w.fps = fps;
			w.w_to = 9000000;
			w.before_sample = [](uint64_t t, SWorld& x) {
				x.vel[1] = t > 5000000 && t < 7000000 ? -9.81f * float(t - 5000000) * 1e-6f : 0;
			};
		});
		expect(r, "X6", VR_PASS, kMoves, "X6 pass at " + num(fps));
		expect_no(r, "X6", VR_FINDING, "X6 pass at " + num(fps));
	}
	{
		// Very fast at many frames per second: the physics moves him by whole steps, in one frame of six.
		const SRun r = world(d, L"fast.srdm", 8, [](STake&, SWorld& w) { w.fps = 600; w.speed = 45; });
		expect(r, "X6", VR_PASS, kMoves, "X6 pass at 45 m/s");
		// 20 steps per second, as ph_frequency says: one step moves him by 2.25 m.
		for (bool named : { true, false }) {
			const SRun s = world(d, L"fast20.srdm", 8, [named](STake& a, SWorld& w) {
				a.cvarsnap(0, { { named ? "ph_frequency" : "ph_iterations", "20.00000" } });
				w.ph_step = 0.05f;
				w.fps = 600;
				w.speed = 45;
			}, false);
			expect(s, "X6", named ? VR_PASS : VR_FINDING, named ? kMoves : "position step of 2.", "X6: the step of ph_frequency, named " + num(named));
		}
	}
	{
		const SRun n = world(d, L"none.srdm", 3, [](STake&, SWorld& w) { w.actor = false; });
		expect(n, "X6", VR_UNKNOWN, "no actor records", "X6 unknown");
		expect(n, "X7", VR_UNKNOWN, "no actor records", "X7 unknown");
		const SRun c = world(d, L"car.srdm", 3, [](STake&, SWorld& w) { w.actor_flags |= ACF_IN_HOLDER; });
		expect(c, "X6", VR_UNKNOWN, "no two of them to compare", "X6 unknown: in a vehicle");
	}
	// The position is written at 5 s, 'metres' away.
	const auto jump = [&](const wchar_t* name, float metres, const std::function<void(STake&)>& mark = nullptr, int feature = -1) {
		return world_at(d, name, 5000000, [&](STake& a, SWorld& w) {
			w.pos[2] += metres;
			if (mark) mark(a);
		}, [&](STake& a, SWorld&) { if (feature >= 0) a.feature(uint8_t(feature)); });
	};
	{
		const SRun r = jump(L"jump.srdm", 4);
		expect(r, "X6", VR_FINDING, "position step of 4.0 m, 4.0 m away from what the velocity gives, at 00:00:05.0", "X6 finding");
		check(r.count("X6", VR_FINDING) == 1, "X6: one step, one line: " + r.all("X6"));
		expect(jump(L"jump_small.srdm", 0.35f), "X6", VR_FINDING, "position step of 0.", "X6 finding: above 0.3 m");
		expect(jump(L"jump_less.srdm", 0.25f), "X6", VR_PASS, kMoves, "X6: 0.25 m");
		// He stands still while his velocity is that of a fast fall: the step is nothing, the difference is not.
		const SRun h = world(d, L"held.srdm", 8, [](STake&, SWorld& w) {
			w.fps = 25;
			w.speed = 0;
			w.before_sample = [](uint64_t t, SWorld& x) {
				const bool held = t > 5000000 && t < 5500000;
				if (held) x.pos[1] = 2;
				x.vel[1] = held ? -87.5f : 0;
			};
		});
		expect(h, "X6", VR_FINDING, "position step of 0.0 m, 3.", "X6: held in a fall");
		expect(h, "X6", VR_FINDING, " m away from what the velocity gives, at 00:00:05.", "X6: held in a fall");
		const SRun m = jump(L"jump_marked.srdm", 4, nullptr, 6);
		expect(m, "X6", VR_PASS, "the TAS mark names tools that move the actor", "X6 marked");
		expect_no(m, "X6", VR_FINDING, "X6 marked");
		expect(jump(L"jump_replayer.srdm", 4, nullptr, 0), "X6", VR_FINDING, "position step of 4.0 m", "X6: the replayer explains no step");
	}
	{
		// Flying through the level: many steps, four lines and a count.
		const SRun r = world(d, L"fly.srdm", 8, [&](STake&, SWorld& w) {
			w.before_sample = [](uint64_t t, SWorld& x) { if (t > 5000000 && t < 5200000) x.pos[2] += 1; };
		});
		expect(r, "X6", VR_FINDING, "more position steps", "X6 finding: count");
		check(r.count("X6", VR_FINDING) == 5, "X6: four lines and the count: " + r.all("X6"));
	}
	{
		// The same step with its record: a teleport, a quick load. Dropped records.
		const SRun t = jump(L"teleport.srdm", 4, [](STake& a) { SEvtTeleport e = { { 10, 2, -1 } }; a.ev(EVT_TELEPORT, e); });
		expect(t, "X6", VR_PASS, kMoves, "X6: a teleport with its record");
		const SRun q = jump(L"quickload.srdm", 4, [](STake& a) { SEvtQuickLoad e = { a.id(DK_SAVE, "quick") }; a.ev(EVT_QUICKLOAD, e); });
		expect(q, "X6", VR_PASS, kMoves, "X6: a quick load");
		expect(jump(L"gap.srdm", 4, [](STake& a) { a.gap(); }), "X6", VR_PASS, kMoves, "X6: dropped records");
		// Leaving a vehicle puts the actor beside it.
		const SRun c = world_at(d, L"leave.srdm", 5000000, [](STake&, SWorld& w) {
			w.actor_flags &= ~uint32_t(ACF_IN_HOLDER);
			w.pos[0] += 2;
		}, [](STake&, SWorld& w) { w.actor_flags |= ACF_IN_HOLDER; });
		expect(c, "X6", VR_PASS, kMoves, "X6: out of a vehicle");
	}
	{
		// X7: a run at 6 m/s, and a jump of 1.2 m with the state word of the game.
		const SRun r = world(d, L"stats.srdm", 8, [&](STake&, SWorld& w) {
			w.before_sample = [](uint64_t t, SWorld& x) {
				const bool air = t > 5000000 && t < 5700000;
				x.real_state = air ? 1u << 7 : 0;
				x.pos[1] = air ? 2 + 1.2f * (1 - fabsf(float(t) - 5350000) / 350000) : 2;
				x.vel[1] = air ? 8.0f : 0;
			};
		});
		expect(r, "X7", VR_LISTED, "highest speed 8.0 m/s at 00:00:05.0, over ground 6.0 m/s at 00:00:01.5, acceleration ", "X7 speeds");
		expect(r, "X7", VR_LISTED, ", jump 1.2 m at 00:00:05.", "X7 jump");
		check(r.count("X7", VR_LISTED) == 1, "X7: one line: " + r.all("X7"));
		for (int k : { VR_FINDING, VR_UNKNOWN, VR_PASS }) expect_no(r, "X7", k, "X7 is listed only");
	}
}

// One frame of an honest world that takes 'ms' (review w2-p35-laned-r2, finding 1). The frames that sample the weather are
// asked from the time 'from' on. SPIKE: the time is lost before the frame reads the clock, its sample is ahead. DIP: it is lost
// behind the server's update, which the next frame takes over: the sample of that one is behind, by 'less' ms less than the
// frame was long, the one after it right.
enum EHitch { SPIKE, DIP };
static void hitch(SWorld& w, uint64_t from, double ms, EHitch mode, std::function<void(SWorld&)> then = nullptr, double less = 0)
{
	w.before_sample = [from, ms, mode, then, less](uint64_t t, SWorld& x) {
		if (t < from || x.last_global / 100 == x.weather_slot) return;
		const double off = x.clock_rate * (ms - less);
		if (mode == SPIKE) {
			x.game_ms += off;
			x.late = uint64_t(ms - 5) * 1000;
		}
		x.e.qpc += uint64_t(ms - 10) * 10000;
		x.before_sample = [off, mode, then](uint64_t, SWorld& y) {
			y.game_ms -= off;
			y.before_sample = nullptr;
			if (mode == DIP)
				y.before_sample = [off, then](uint64_t, SWorld& z) {
					z.game_ms += off;
					z.before_sample = nullptr;
					if (then) then(z);
				};
			else if (then)
				then(y);
		};
	};
}

// 'what' happens 'frames' frames later.
static void later(SWorld& w, int frames, const std::function<void(SWorld&)>& what)
{
	if (!frames) return what(w);
	w.before_sample = [frames, what](uint64_t, SWorld& x) {
		x.before_sample = nullptr;
		later(x, frames - 1, what);
	};
}

// A long frame whose late sample a key group repeats, 'frames' frames behind it (review w2-p35-laned-r3, finding 1). With
// 'less' 0 the late sample equals the one before it: the recorder drops it, and the copy is one of the sample before.
static void hitch_copied(SWorld& w, STake& a, uint64_t from, double ms, double less, int frames, uint64_t again = 0)
{
	hitch(w, from, ms, DIP, [&a, ms, less, frames, again](SWorld& x) {
		later(x, frames - 1, [&a, ms, less, frames, again](SWorld& y) {
			y.key(a);
			if (again) hitch_copied(y, a, again, ms, less, frames);
		});
	}, less);
}

static void test_x14()
{
	const std::wstring d = folder(L"x14");
	const char* const kRate = "samples of the game time run at the factor they name";
	const auto named = [](STake& a, float factor) {
		SEvtTimeFactor tf = { factor };
		a.ev(EVT_TIMEFACTOR, tf);
	};
	// 'what' happens once, before the first sample at or after 'at'.
	const auto at = [](SWorld& w, uint64_t from, const std::function<void(SWorld&)>& what) {
		w.before_sample = [from, what](uint64_t t, SWorld& x) {
			if (t < from) return;
			x.before_sample = nullptr;
			what(x);
		};
	};
	{
		// Over midnight. The clock and the factor beside it agree from the first record on.
		const SRun r = world(d, L"honest.srdm", 40, [&](STake& a, SWorld& w) {
			w.game_ms = 86300000;
			w.input = w.actor = false;
			named(a, 10);
		});
		expect(r, "X14", VR_PASS, kRate, "X14 pass");
		for (int k : { VR_FINDING, VR_LISTED, VR_UNKNOWN }) expect_no(r, "X14", k, "X14 honest");
	}
	{
		// The key "time_accel" (numpad *): the factor goes to 1000 and back, and the game time with it, as in the first takes
		// with WEATHER (P19b, cnpp).
		const SRun r = world(d, L"accel.srdm", 60, [&](STake& a, SWorld& w) {
			w.input = w.actor = false;
			named(a, 10);
			at(w, 20 * kSecond, [&](SWorld& x) {
				x.factor = x.clock_rate = 1000;
				named(a, 1000);
				at(x, 40 * kSecond, [&](SWorld& y) {
					y.factor = y.clock_rate = 10;
					named(a, 10);
				});
			});
		});
		expect_no(r, "X14", VR_FINDING, "X14: time acceleration is no finding");
		expect(r, "X14", VR_PASS, kRate, "X14: time acceleration");
		expect(r, "X14", VR_LISTED, "time factor 1000.0 at 00:00:20.", "X14: time acceleration is listed");
		expect(r, "X14", VR_LISTED, ", named by the TIMEFACTOR record at 00:00:20.", "X14: with its record");
		check(r.count("X14", VR_LISTED) == 1, "X14: one line for the factor: " + r.all("X14"));
	}
	{
		// A save made behind that key: no record names the factor, and it stands in the first WEATHER of the level.
		const SRun r = world(d, L"accel_save.srdm", 30, [&](STake& a, SWorld& w) {
			w.factor = w.clock_rate = 1000;
			named(a, 10);		// something set another one before
		});
		expect_no(r, "X14", VR_FINDING, "X14: a factor from the save is no finding");
		expect(r, "X14", VR_LISTED, "named by the start of the level at 00:00:00.", "X14: a factor from the save is listed");
		const SRun s = world(d, L"accel_state.srdm", 30, [&](STake& a, SWorld& w) {
			w.factor = w.clock_rate = 1000;
			SEvtState st = {};
			st.time_factor = 1000;
			a.ev(EVT_STATE, st);
		});
		expect_no(s, "X14", VR_FINDING, "X14: a factor of STATE is no finding");
		expect(s, "X14", VR_LISTED, "named by the STATE record at 00:00:00.", "X14: a factor of STATE is listed");
	}
	{
		const SRun n = world(d, L"none.srdm", 3, [](STake&, SWorld& w) { w.weather = false; });
		expect(n, "X14", VR_UNKNOWN, "no weather records", "X14 unknown");
		const SRun g = world(d, L"one.srdm", 1, [](STake& a, SWorld& w) { w.sky(a); w.weather = false; });
		expect(g, "X14", VR_UNKNOWN, "weather records: 1, not enough", "X14 unknown: one sample");
	}
	{
		// The clock changes its rate at 70 s, with and without another factor beside it.
		const auto rate = [&](const wchar_t* name, double r, double factor = 10, bool record = false) {
			return world(d, name, 140, [&, r, factor, record](STake& a, SWorld& w) {
				w.input = w.actor = false;
				named(a, 10);
				at(w, 70 * kSecond, [&a, named, r, factor, record](SWorld& x) {
					x.clock_rate = r;
					x.factor = factor;
					if (record) named(a, float(factor));
				});
			});
		};
		expect(rate(L"fast.srdm", 12), "X14", VR_FINDING, "game time runs at factor 11.7 where the take names 10.0, from 00:01:00.", "X14 finding: fast");
		expect(rate(L"slow.srdm", 9), "X14", VR_FINDING, " where the take names 10.0, from 00:01:00.", "X14 finding: slow");
		expect(rate(L"stands.srdm", 0), "X14", VR_FINDING, "game time does not follow its factor: ", "X14 finding: the clock stands");
		expect(rate(L"far.srdm", 1000), "X14", VR_FINDING, "game time does not follow its factor", "X14 finding: far too fast");
		// "time_factor_single", a script or a cheat that leaves the clock where it was: only the factor moves.
		const SRun b = rate(L"both.srdm", 30, 30, true);
		expect_no(b, "X14", VR_FINDING, "X14: clock and factor");
		expect(b, "X14", VR_LISTED, "time factor 30.0 at 00:01:10.", "X14: clock and factor, listed");
		expect(rate(L"factor.srdm", 10, 30, true), "X14", VR_FINDING, "game time runs at factor 10.0 where the take names 30.0, from 00:01:10.",
			"X14 finding: the factor without the clock");
		const SRun u = rate(L"unnamed.srdm", 30, 30);
		expect(u, "X14", VR_FINDING, "game time factor 30.0 at 00:01:10.", "X14 finding: a factor that no record sets");
		// From the first record on another rate than the factor.
		const SRun c = world(d, L"constant.srdm", 40, [&](STake& a, SWorld& w) { w.clock_rate = 12; named(a, 10); });
		expect(c, "X14", VR_FINDING, "game time runs at factor 12.0 where the take names 10.0, from 00:00:00.", "X14 finding: another rate from the start");
		// Ten seconds at double speed at the begin of a stretch, and in the rest of a stretch that a level end cuts off.
		for (uint64_t from : { 62, 125 }) {
			const SRun s = world(d, L"burst.srdm", 140, [&](STake& a, SWorld& w) {
				w.input = w.actor = false;
				named(a, 10);
				at(w, from * kSecond, [&at, from](SWorld& x) {
					x.clock_rate = 20;
					at(x, (from + 10) * kSecond, [](SWorld& y) { y.clock_rate = 10; });
				});
			});
			expect(s, "X14", VR_FINDING, from == 62 ? "from 00:01:00." : "from 00:02:00.", "X14 finding: ten fast seconds");
			expect(s, "X14", VR_FINDING, "(stretches: 1)", "X14: the stretches beside them are right");
		}
	}
	{
		// One long frame and the sample beside it. The cases of the review, and every time of a group in steps of 70 ms.
		struct SCase { uint64_t seconds, at; double ms; EHitch mode; uint64_t again; };
		std::vector<SCase> cases = {
			{ 40, 0, 1030, DIP, 0 }, { 40, 0, 600, DIP, 0 }, { 40, 0, 500, DIP, 0 }, { 40, 0, 1030, SPIKE, 0 }, { 40, 0, 600, SPIKE, 0 },
			{ 140, 62 * kSecond, 800, SPIKE, 0 }, { 140, 62 * kSecond, 800, DIP, 0 }, { 140, 30 * kSecond, 800, SPIKE, 0 },
			{ 140, 60300000, 600, SPIKE, 0 }, { 60, 20 * kSecond, 1300, SPIKE, 0 }, { 60, 20 * kSecond, 1300, SPIKE, 25 * kSecond },
			{ 60, 20 * kSecond, 1300, DIP, 25 * kSecond },
		};
		for (uint64_t k = 0; k < 14; ++k)
			cases.push_back({ 8, 4 * kSecond + k * 70000, 900, k % 2 ? DIP : SPIKE, 0 });
		for (const SCase& c : cases) {
			const SRun r = world(d, L"hitch.srdm", c.seconds, [&](STake&, SWorld& w) {
				w.input = w.actor = false;
				hitch(w, c.at, c.ms, c.mode, !c.again ? std::function<void(SWorld&)>()
					: [c](SWorld& x) { hitch(x, c.again, c.ms, c.mode); });
			});
			const std::string what = "X14: a frame of " + num(int(c.ms)) + " ms at " + num(int(c.at / 1000)) + (c.mode == SPIKE ? " ahead" : " behind");
			expect(r, "X14", VR_PASS, kRate, what);
			for (int k : { VR_FINDING, VR_LISTED, VR_UNKNOWN }) expect_no(r, "X14", k, what);
		}
	}
	{
		// 4 per cent too fast or too slow, and two of the first samples beside a long frame, though not off. What that frame
		// leaves open would hide the rate, so they are not used (x14_frame_ms).
		for (double rate : { 10.4, 9.6 }) {
			const SRun r = world(d, L"hitch_rate.srdm", 63, [rate](STake&, SWorld& w) {
				w.input = w.actor = false;
				w.clock_rate = rate;
				hitch(w, 300000, 900, DIP, nullptr, 900);
			});
			expect(r, "X14", VR_FINDING, rate > 10 ? "game time runs at factor 10.4 where the take names 10.0, from 00:00:00."
				: "game time runs at factor 9.6 where the take names 10.0, from 00:00:00.", "X14 finding: another rate, with a long frame");
		}
	}
	{
		// The copy that a key group writes of a sample beside a long frame.
		struct SCase { double ms; int frames; uint64_t again; };
		for (const SCase& c : { SCase{ 1000, 3, 0 }, SCase{ 1200, 3, 0 }, SCase{ 1400, 1, 0 }, SCase{ 1400, 3, 0 }, SCase{ 2000, 3, 0 },
			SCase{ 1400, 3, 26 * kSecond }, SCase{ 1400, 5, 0 }, SCase{ 1400, 7, 0 }, SCase{ 1400, 10, 0 }, SCase{ 2000, 5, 0 },
			SCase{ 2000, 10, 0 }, SCase{ 1400, 7, 26 * kSecond } }) {
			for (double less : { 0, 130 }) {
				const SRun r = world(d, L"copy.srdm", 60, [&c, less](STake& a, SWorld& w) {
					w.input = w.actor = false;
					hitch_copied(w, a, 20 * kSecond, c.ms, less, c.frames, c.again);
				});
				const std::string what = "X14: a copy " + num(c.frames) + " frames behind a frame of " + num(int(c.ms)) + " ms"
					+ (c.again ? ", twice" : "") + (less ? "" : ", equal");
				expect(r, "X14", VR_PASS, kRate, what);
				for (int k : { VR_FINDING, VR_LISTED, VR_UNKNOWN }) expect_no(r, "X14", k, what);
			}
		}
	}
	{
		// srm_demos_record_world 0 within the take: no tick and no sample any more, and a copy of the last one every 4 s. A world
		// tick within the same 100 ms as the last sample proves nothing.
		const SRun r = world(d, L"off.srdm", 60, [&at](STake&, SWorld& w) {
			w.input = w.actor = false;
			w.before_sample = [&at](uint64_t t, SWorld& x) {
				if (t < 20 * kSecond || x.last_global % 100 < 60 || x.last_global % 100 > 75) return;
				x.before_sample = nullptr;
				at(x, t + 15000, [](SWorld& y) { y.streams = false; });
			};
		});
		expect(r, "X14", VR_PASS, kRate, "X14: the world streams go off");
		for (int k : { VR_FINDING, VR_LISTED, VR_UNKNOWN }) expect_no(r, "X14", k, "X14: the world streams go off");
	}
	for (double ms : { 300, 1400 }) {
		// The same behind a long frame whose late sample the recorder dropped. The other ticks of its 100 ms sample nothing.
		for (int frames : { 1, 3, 5, 7 }) {
			const SRun r = world(d, L"off_hitch.srdm", 60, [ms, frames](STake&, SWorld& w) {
				w.input = w.actor = false;
				hitch(w, 20 * kSecond, ms, DIP, [frames](SWorld& x) {
					later(x, frames - 1, [](SWorld& y) { y.streams = false; });
				});
			});
			const std::string what = "X14: the world streams go off " + num(frames) + " frames behind a frame of " + num(int(ms)) + " ms";
			expect(r, "X14", VR_PASS, kRate, what);
			for (int k : { VR_FINDING, VR_LISTED, VR_UNKNOWN }) expect_no(r, "X14", k, what);
		}
	}
	{
		// The clock is set beside a long frame and stands from then on: that sample is not used, its confirmed copies are.
		const SRun r = world(d, L"stands_hitch.srdm", 60, [&at](STake&, SWorld& w) {
			w.input = w.actor = false;
			at(w, 20 * kSecond, [](SWorld& x) {
				x.e.qpc += 1390 * 10000;
				x.game_ms += 5000;
				x.weather_slot = x.last_global / 100;		// the long frame is sampled behind it
				x.clock_rate = 0;
			});
		});
		expect(r, "X14", VR_FINDING, "game time does not follow its factor: ", "X14 finding: the clock stands behind a long frame");
	}
	for (uint32_t flag : { uint32_t(FRF_PRECACHE), uint32_t(FRF_DRIVEN_BRANCH | FRF_TIMERS_DRIVEN), uint32_t(FRF_CONSTANT_FPS), 0u }) {
		// The first frames of a level: the game time jumps by 26 s, by 12 s and back by 38 s before it runs, as in the first
		// takes with WEATHER. The same in frames that nothing marks is a finding.
		const SRun r = world(d, L"precache.srdm", 20, [flag](STake&, SWorld& w) {
			w.input = w.actor = false;
			w.before_sample = [flag](uint64_t t, SWorld& x) {
				const uint64_t slot = t / 200000;
				x.frame_flags = t < 1100000 ? flag : 0;
				if (slot >= 1 && slot <= 3 && t % 200000 < 10500) x.game_ms += slot == 1 ? 26000 : slot == 2 ? 12000 : -38000;
			};
		});
		if (flag) {
			expect(r, "X14", VR_PASS, kRate, "X14: the frames behind a load are exempt");
			for (int k : { VR_FINDING, VR_LISTED }) expect_no(r, "X14", k, "X14: behind a load");
		} else
			expect(r, "X14", VR_FINDING, "game time does not follow its factor: ", "X14: the same without a flag is a finding");
	}
	for (bool flagged : { true, false }) {
		// rs_constant_fps 1 at 100 fps: dwTimeGlobal counts 20 ms per frame, the game clock follows the real timer.
		const SRun r = world(d, L"constant_fps.srdm", 60, [flagged](STake&, SWorld& w) {
			w.input = w.actor = false;
			w.before_sample = [flagged](uint64_t t, SWorld& x) {
				const bool on = t > 20 * kSecond && t < 40 * kSecond;
				x.frame_flags = on && flagged ? FRF_CONSTANT_FPS : 0;
				x.clock_rate = on ? 5 : 10;		// 10 x real time, over a dwTimeGlobal that runs twice as fast
			};
		});
		if (flagged) {
			expect_no(r, "X14", VR_FINDING, "X14: constant fps is exempt");
			expect(r, "X14", VR_PASS, kRate, "X14: constant fps, the rest passes");
		} else
			expect(r, "X14", VR_FINDING, "game time runs at factor ", "X14: the same without the flag is a finding");
	}
	{
		// The clock is set once: listed.
		const auto set = [&](const wchar_t* name, const wchar_t* policy) {
			return world(d, name, 20, [](STake&, SWorld& w) {
				w.before_sample = [](uint64_t t, SWorld& x) {
					if (t > 8000000 && x.game_ms < 50000000) x.game_ms += 20000000;
				};
			}, true, policy);
		};
		const SRun r = set(L"set.srdm", 0);
		expect(r, "X14", VR_LISTED, "the game clock was set: 1, first at 00:00:08.", "X14 listed");
		expect(r, "X14", VR_PASS, kRate, "X14: the rest passes");
		expect_no(r, "X14", VR_FINDING, "X14 set");
		const std::wstring strict = folder(L"x14_strict");
		write_text(strict, L"limits.txt", "x14_jumps 1\n");
		expect(set(L"set_strict.srdm", strict.c_str()), "X14", VR_FINDING, "1 jumps", "X14: the number of jumps comes from the policy");
	}
}

// Hostile records (E.12): what a crafted take that is signed by its own key can hand to the rules of the world. Bodies
// that decode, with extreme values and times that jump, must neither crash nor hang a rule, and the lines stay few.
static void test_hostile()
{
	uint64_t seed = 12345;
	const auto rnd = [&](uint32_t n) {
		seed = seed * 6364136223846793005ull + 1442695040888963407ull;
		return uint32_t((seed >> 33) % n);
	};
	const uint32_t kOdd[] = { 0, 1, 2, 0x7F7FFFFF, 0xFF7FFFFF, 0x3F800000, 0xBF800000, 0x80000000, 0x7FFFFFFF, 0xFFFFFFFF, 255, 256, 0x100,
		0x47C35000 };
	const auto word = [&] { return rnd(3) ? kOdd[rnd(sizeof(kOdd) / 4)] : rnd(0x7FFFFFFF); };
	const auto real = [&] {
		const uint32_t w = word();
		return BitsFinite(w) ? BitsFloat(w) : 0.f;
	};
	IRule* (*const make[])() = { MakeRuleX03, MakeRuleX04, MakeRuleX05, MakeRuleX06, MakeRuleX07, MakeRuleX14 };
	for (auto m : make) {
		IRule* rule = m();
		STakeFacts* f = new STakeFacts();
		CPolicy policy;
		f->policy = &policy;
		uint64_t t = 0;
		uint32_t seq = 1;
		size_t sent = 0;
		for (int group = 0; group < 60; ++group) {
			for (uint8_t type : { BT_EVT, BT_INPUT, BT_FRAME, BT_ACTOR, BT_ENV }) {
				if (!(rule->Streams() >> type & 1)) continue;
				SBlockHeader h = {};
				h.type = type;
				h.seq = seq++;
				h.epoch = uint32_t(group / 20);
				h.flags = rnd(20) ? 0 : BF_GAP;
				uint64_t at = t;
				SFrameAnchor frame = {};
				SActorRec actor = {};
				SInputBase input = {};
				uint8_t body[256];
				for (int k = 0; k < 400; ++k) {
					at += rnd(4) ? rnd(3000) : rnd(50) ? 0 : uint64_t(word()) << rnd(20);
					uint8_t record = 0;
					size_t n = 0;
					if (type == BT_EVT) {
						const uint8_t kinds[] = { EVT_MENU, EVT_FOCUS, EVT_TIMEFACTOR, EVT_QUICKLOAD };
						record = kinds[rnd(4)];
						const SEvtTimeFactor tf = { real() };
						const SEvtQuickLoad q = { 1 };
						const SEvtMenu on = { true };
						n = record == EVT_TIMEFACTOR ? Encode(tf, body, sizeof(body)) : record == EVT_QUICKLOAD ? Encode(q, body, sizeof(body))
							: Encode(on, body, sizeof(body));
					} else if (type == BT_FRAME) {
						SFrameRec r = {};
						r.qpc = word();
						r.flags = rnd(4) ? FRF_LEVEL_READY : word();
						r.time_global = word();
						r.ftime_delta = word();
						r.frame = rnd(4) ? frame.frame + 1 : word();
						r.steps = word();
						record = k ? FRAME_F : FRAME_ANCHOR;
						n = k ? Encode(r, frame, body, sizeof(body)) : Encode(frame, body, sizeof(body));
						if (k) Advance(frame, r);
					} else if (type == BT_ACTOR) {
						SActorRec a = {};
						for (int i = 0; i < kActorWords; ++i) a.word[i] = i < 8 ? SWorld::bits(real()) : word();
						for (int i = 0; i < 3; ++i) a.word[i] = SWorld::bits(float(rnd(200000)) - 100000.f);
						a.word[AW_FLAGS] = rnd(4) ? uint32_t(ACF_PRESENT | ACF_ALIVE) : word();
						record = ACTOR_A;
						n = Encode(a, actor, body, sizeof(body));
						if (n) actor = a;
					} else if (type == BT_ENV) {
						SEnvWeather w = {};
						w.cycle = 1;
						w.game_time = float(rnd(86401));
						w.time_factor = rnd(2) ? 100000.f : float(rnd(100));
						record = ENV_WEATHER;
						n = Encode(w, body, sizeof(body));
					} else {
						record = uint8_t(1 + rnd(4));
						const SInputItem items[2] = { item(word(), int32_t(word()), word(), word()), item(rnd(16), int32_t(word()), 0, 0) };
						const SInputDevice dev = { uint8_t(rnd(2)), uint8_t(rnd(4)), 2, items };
						const SInputDelivered d = { uint8_t(rnd(8)), word(), int32_t(word()), int32_t(word()) };
						const SInputLevel l = { uint8_t(rnd(5)), word(), word(), int32_t(word()), int32_t(word()) };
						const SInputLook look = { int32_t(word()), int32_t(word()), real(), real(), real(), real(), real(), real() };
						n = record == INPUT_DEVICE ? Encode(dev, input, body, sizeof(body)) : record == INPUT_DELIVERED ? Encode(d, body, sizeof(body))
							: record == INPUT_LEVEL ? Encode(l, body, sizeof(body)) : Encode(look, body, sizeof(body));
						if (record == INPUT_DEVICE && n) Advance(input, dev);
					}
					if (!n) continue;
					++sent;
					rule->Record(*f, h, at, record, body, rnd(50) ? n : rnd(uint32_t(n)));
				}
			}
			t += kSecond;
			SSealPayload s = {};
			s.t_us = t;
			rule->Seal(*f, s);
		}
		SOut sink;
		CRuleOut out(sink);
		check(rule->Finish(*f, out), "a hostile take is judged to the end");
		check(sent > 5000 && out.Count() > 0 && out.Count() <= 8, "few lines: " + num(out.Count()) + " after " + num(sent) + " records");
		delete rule;
		delete f;
	}
}

// Review w2-p35-laned-r1 finding 4: the angles of a LOOK are any float. A group full of looks whose angles lie 1e6 rad apart
// cost X3 159 000 rounds of a loop per angle, over a minute in all.
static void test_hostile_angles()
{
	IRule* rule = MakeRuleX03();
	STakeFacts* f = new STakeFacts();
	CPolicy policy;
	f->policy = &policy;
	SBlockHeader h = {};
	h.type = BT_INPUT;
	h.seq = 1;
	uint8_t body[128];
	const ULONGLONG start = GetTickCount64();
	for (uint32_t i = 0; i < 1u << 17; ++i) {
		const float angle = i & 1 ? 499999.0f : -499999.0f;
		const SInputLook l = { 1, 1, 0.002f, 0.002f, angle, -angle, -angle, angle };
		const size_t n = Encode(l, body, sizeof(body));
		rule->Record(*f, h, i * 7, INPUT_LOOK, body, n);
	}
	SSealPayload s = {};
	rule->Seal(*f, s);
	SOut sink;
	CRuleOut out(sink);
	check(rule->Finish(*f, out) && out.Count() > 0, "X3 judges looks with far angles");
	const ULONGLONG ms = GetTickCount64() - start;
	printf("  X3, 131072 looks with angles 1e6 rad apart: %llu ms\n", ms);
	check(ms < 2000, "X3: a full group of looks with far angles in " + num(ms) + " ms");
	delete rule;
	delete f;
}

// ---------------------------------------------------------------------------------------------
// Review m0-w4-r1 finding 5: one memory budget for the arrays of a whole VerifyFile
// ---------------------------------------------------------------------------------------------

// ---------------------------------------------------------------------------------------------
// The work of the rules
// ---------------------------------------------------------------------------------------------

// n records in blocks of the recorder's size. 'make' writes the body of record i, gives its length and may change the type and the
// time between two records.
struct SBulk { uint8_t type; bool first; uint64_t dt; uint8_t body[8192]; };		// first: of its block
static void bulk(STake& a, uint8_t stream, uint32_t n, uint8_t type, const std::function<size_t(uint32_t i, SBulk& r)>& make)
{
	static Bytes raw(kSplitRaw + 16384);
	SBulk r = {};
	for (uint32_t i = 0; i < n;) {
		CRecordWriter w;
		w.Begin(raw.data(), raw.size(), a.t);
		const uint64_t start = a.t;
		for (; i < n && w.Size() < kSplitRaw; ++i) {
			r.type = type;
			r.dt = 0;
			r.first = !w.Size();
			const size_t size = make(i, r);
			a.t += r.dt;
			if (!w.Put(a.t, r.type, r.body, size)) check(false, "record put");
		}
		a.put(make_block(stream, 0, a.seq(), start, w.Count(), Bytes(raw.begin(), raw.begin() + w.Size())));
	}
}
// Every block of frames begins with its anchor.
static void bulk_frames(STake& a, uint32_t n, uint32_t flags = FRF_LEVEL_READY, uint32_t ticks = 10)
{
	a.flush();
	SFrameAnchor& b = a.frame_base;
	bulk(a, BT_FRAME, n, FRAME_F, [&](uint32_t, SBulk& r) {
		if (r.first) {
			r.type = FRAME_ANCHOR;
			return Encode(b, r.body, sizeof(r.body));
		}
		SFrameRec f = {};
		f.qpc = b.qpc + ticks;
		f.frame = b.frame + 1;
		f.flags = flags;
		f.time_global = b.time_global;
		f.steps = b.steps;
		r.dt = 1;
		const size_t size = Encode(f, b, r.body, sizeof(r.body));
		Advance(b, f);
		return size;
	});
}

// An order of n numbers for which the C runtime's qsort needs n x n steps (M. D. McIlroy, "A Killer Adversary for Quicksort").
static std::vector<uint32_t> worst_order(uint32_t n)
{
	static std::vector<uint32_t> value;
	static uint32_t solid, candidate, gas;
	value.assign(n, n);
	solid = candidate = 0;
	gas = n;
	std::vector<uint32_t> at(n);
	for (uint32_t i = 0; i < n; ++i) at[i] = i;
	qsort(at.data(), n, sizeof(uint32_t), [](const void* pa, const void* pb) {
		const uint32_t x = *static_cast<const uint32_t*>(pa), y = *static_cast<const uint32_t*>(pb);
		if (value[x] == gas && value[y] == gas)
			value[x == candidate ? x : y] = solid++;
		if (value[x] == gas) candidate = x;
		else if (value[y] == gas) candidate = y;
		return value[x] < value[y] ? -1 : value[x] > value[y] ? 1 : 0;
	});
	return value;
}

static uint64_t g_work_ms = 0;		// of all files of test_rule_work
static uint32_t g_work_cancelled = 0;	// how many of them were cancelled as well

// Equal records in millions, which take next to no place in the file and as much memory of the rules as they can get.
static void fill_budget(STake& a)
{
	const uint32_t kM = 1u << 20;
	const uint32_t file = a.id(DK_FILE, "$game_saves$\\one.sav"), pure = a.id(DK_COMMAND, "srm_pure"), arg = a.id(DK_TEXT, "1");
	a.flush();
	bulk(a, BT_LEDGER, kM, LEDGER_OPEN, [&](uint32_t, SBulk& r) { SLedgerOpen o = {}; o.ref = 5000000; o.file = file; o.cls = FC_CONFIG; return Encode(o, r.body, sizeof(r.body)); });
	bulk(a, BT_LEDGER, kM, LEDGER_HASH, [&](uint32_t, SBulk& r) { SLedgerHash h = {}; h.ref = 5000000; h.status = HASH_REREAD; return Encode(h, r.body, sizeof(r.body)); });
	bulk(a, BT_EVT, kM, EVT_TIMER, [&](uint32_t, SBulk& r) { SEvtTimer e = {}; e.kind = TIMER_FINISH; e.tf.state = TFS_FINISHED; e.tf.zero_qpc = 1; return Encode(e, r.body, sizeof(r.body)); });
	bulk(a, BT_EVT, kM, EVT_PAUSE, [&](uint32_t i, SBulk& r) { const SEvtPause p = { (i & 1) == 0, true, false, 0 }; return Encode(p, r.body, sizeof(r.body)); });
	bulk(a, BT_INPUT, kM, INPUT_LOOK, [](uint32_t, SBulk& r) { SInputLook l = {}; return Encode(l, r.body, sizeof(r.body)); });
	bulk(a, BT_EVT, kM, EVT_FOCUS, [](uint32_t, SBulk& r) { const SEvtFocus f = { true }; return Encode(f, r.body, sizeof(r.body)); });
	bulk(a, BT_EVT, kM, EVT_CMD, [&](uint32_t, SBulk& r) { SEvtCmd c = {}; c.name = pure; c.args = arg; c.enabled = true; return Encode(c, r.body, sizeof(r.body)); });
}

// The demo editor waits for a check that it cancels, on the thread of the game.
static void check_cancel(const std::wstring& path, const wchar_t* policy, const std::string& what)
{
	static volatile long cancel;
	static volatile uint64_t cancelled_at;
	cancel = 0;
	const HANDLE timer = CreateThread(0, 0, [](void*) -> DWORD { Sleep(100); cancelled_at = GetTickCount64(); cancel = 1; return 0; }, 0, 0, 0);
	SOut out;
	const SVerifyOptions o = { policy, 0, &cancel, 0 };
	const int result = VerifyFile(path.c_str(), o, out);
	const uint64_t end = GetTickCount64();
	WaitForSingleObject(timer, INFINITE);
	CloseHandle(timer);
	const uint64_t waited = end > cancelled_at ? end - cancelled_at : 0;
	if (waited > 100) printf("    cancelled: ends after %llu ms\n", waited);
	check(result == 2 && out.report.empty(), what + " cancelled: no report");
	check(waited < 1000, what + " cancelled: ends after " + num(waited) + " ms");
}

static SRun work(STake& a, const char* rule, const std::string& what, const wchar_t* policy = 0, uint64_t limit = 6000)
{
	a.t += kSecond;
	a.seal();
	a.finish();
	const Bytes file = a.bytes();
	const std::wstring path = write(folder(L"rule_work"), L"work.srdm", file);
	const uint64_t start = processor_ms();
	const SRun r = verify_once(path, policy, 0);
	const uint64_t ms = processor_ms() - start;
	g_work_ms += ms;
	printf("  %s, %s: %zu bytes, %llu ms\n", rule, what.c_str(), file.size(), ms);
	check(r.result == 0, std::string(rule) + " work: read to the end: " + what);
	check(ms < limit, std::string(rule) + " work: " + what + " in " + num(ms) + " ms: " + r.all(rule).substr(0, 300));
	if (ms > 400) {
		check_cancel(path, policy, std::string(rule) + " work: " + what);
		++g_work_cancelled;
	}
	const size_t memory = g_verify_memory;
	for (size_t mib : { 2, 24 }) {
		g_verify_memory = mib << 20;
		const uint64_t from = processor_ms();
		const SRun less = verify_once(path, policy, 0);
		const uint64_t took = processor_ms() - from;
		check(took < limit, std::string(rule) + " work: " + what + " with " + num(mib) + " MiB in " + num(took) + " ms");
		check_less(r, less, std::string(rule) + " work: " + what + " with " + num(mib) + " MiB");
	}
	g_verify_memory = memory;
	return r;
}

// For every rule the small file that gives it the most to do. X8 has a test of its own.
static void test_rule_work()
{
	const uint32_t kM = 1000000;
	uint32_t n = 0;
	const auto begin = [&](STake& a) {
		a.begin();
		a.t = kSecond;
		a.seal();
	};
	{
		STake a;
		begin(a);
		for (int i = 0; i < 1000; ++i) {
			const SEvtSleepGap g = { 5 };
			if (i & 1) a.ev(EVT_SLEEPGAP, g);
			a.t += kSecond / 100;
			a.seal();
		}
		check(work(a, "X1", "a sleep in front of every second seal").count("X1", VR_FINDING) == 0, "X1 work: no finding");
	}
	{
		STake a;
		begin(a);
		const uint64_t t = a.t;
		bulk(a, BT_EVT, kM, EVT_PAUSE, [&](uint32_t i, SBulk& r) {
			const SEvtPause p = { (i & 1) == 0, true, false, 0 };
			return Encode(p, r.body, sizeof(r.body));
		});
		bulk(a, BT_EVT, kM, EVT_TIMER, [&](uint32_t, SBulk& r) {
			SEvtTimer e = {};
			e.kind = TIMER_FINISH;
			e.tf.state = TFS_FINISHED;
			e.tf.zero_qpc = 1;
			return Encode(e, r.body, sizeof(r.body));
		});
		a.t = t;
		bulk_frames(a, 2 * kM);
		work(a, "X2", "pauses, timer events and frames");
	}
	{
		STake a;
		begin(a);
		bulk_frames(a, 3 * kM, FRF_LEVEL_READY, 1000);
		check(work(a, "X2", "frames that all fail").has("X2", VR_FINDING, "(1000 of 1000 frames)"), "X2 work: every frame counts");
	}
	const auto actor = [](uint32_t i) {
		SActorRec v = {};
		v.word[AW_FLAGS] = ACF_PRESENT | ACF_ALIVE;
		v.word[AW_WISHFUL_STATE] = i & 1;
		return v;
	};
	{
		STake a;
		begin(a);
		const uint64_t t = a.t;
		bulk(a, BT_EVT, 65536, EVT_FOCUS, [](uint32_t, SBulk& r) { const SEvtFocus f = { true }; r.dt = 1; return Encode(f, r.body, sizeof(r.body)); });
		a.t = t;
		bulk(a, BT_INPUT, 2 * kM, INPUT_LOOK, [](uint32_t i, SBulk& r) {
			const SInputLook l = { 1, 1, 1.f, 1.f, 0.f, 0.f, 0.f, float(i % 100) / 1000 };
			return Encode(l, r.body, sizeof(r.body));
		});
		a.t = t;
		SActorRec base = {};
		bulk(a, BT_ACTOR, 65536, ACTOR_A, [&](uint32_t i, SBulk& r) {
			const SActorRec v = actor(i);
			if (r.first) base = SActorRec();
			const size_t size = Encode(v, base, r.body, sizeof(r.body));
			base = v;
			return size;
		});
		const SRun r = work(a, "X3", "focus records and looks");
		check(r.has("X3", VR_FINDING, "mouse looks turn by another angle"), "X3 work: " + r.all("X3"));
	}
	{
		STake a;
		begin(a);
		bulk(a, BT_INPUT, 6 * kM, INPUT_DELIVERED, [](uint32_t, SBulk& r) {
			const SInputDelivered d = { 0, kMaskedKey, 0, 0 };
			return Encode(d, r.body, sizeof(r.body));
		});
		work(a, "X4", "masked keys that no device gave");
	}
	{
		// Presses that no delivered event explains wait for a second; every seal takes one of them.
		STake a;
		begin(a);
		bulk(a, BT_INPUT, 131000, INPUT_LEVEL, [](uint32_t, SBulk& r) {
			const SInputLevel l = { 0, 30, 9, 0, 0 };
			r.dt = 7;
			return Encode(l, r.body, sizeof(r.body));
		});
		for (int i = 0; i < 1000; ++i) { a.t += 7; a.seal(); }
		work(a, "X4", "presses that wait under many seals");
	}
	{
		STake a;
		begin(a);
		const uint32_t name = a.id(DK_COMMAND, "fov"), text = a.id(DK_TEXT, "18");
		std::vector<SCvarItem> items(1500, SCvarItem{ name, text });
		const SEvtCvarSnap s = { 0, uint32_t(items.size()), items.data() };
		a.flush();
		bulk(a, BT_EVT, 20000, EVT_CVARSNAP, [&](uint32_t, SBulk& r) { return Encode(s, r.body, sizeof(r.body)); });
		work(a, "X5", "30 000 000 values in snapshots");
	}
	// A watched value that is another in every item, with the policy of the repository; two texts of one number, and two words.
	for (const auto& v : { std::array<const char*, 3>{ "ph_frequency", "100.", "100.0" }, std::array<const char*, 3>{ "g_god", "off", "OFF" },
		std::array<const char*, 3>{ "ph_frequency", "100", "101.5" } }) {
		STake a;
		begin(a);
		const uint32_t name = a.id(DK_COMMAND, v[0]), one = a.id(DK_TEXT, v[1]), two = a.id(DK_TEXT, v[2]);
		std::vector<SCvarItem> items;
		for (int i = 0; i < 1500; ++i) items.push_back(SCvarItem{ name, i & 1 ? one : two });
		const SEvtCvarSnap s = { 0, uint32_t(items.size()), items.data() };
		a.flush();
		bulk(a, BT_EVT, 7000, EVT_CVARSNAP, [&](uint32_t, SBulk& r) { return Encode(s, r.body, sizeof(r.body)); });
		const SRun r = work(a, "X8", std::string("10 500 000 changes of ") + v[0] + " to " + v[1] + " and " + v[2], L"tools\\srm_demo_verify\\policy");
		check(r.has("X8", VR_FINDING, "10499991 more watched values changed without a command"), "X8 work: " + r.all("X8").substr(0, 900));
	}
	{
		STake a;
		begin(a);
		const uint64_t t = a.t;
		bulk(a, BT_EVT, 65536, EVT_TELEPORT, [](uint32_t, SBulk& r) { const SEvtTeleport e = {}; r.dt = 1; return Encode(e, r.body, sizeof(r.body)); });
		a.t = t;
		bulk_frames(a, 131072);
		a.t = t;
		bulk(a, BT_ACTOR, 4 * kM, ACTOR_A, [&](uint32_t, SBulk& r) { return Encode(actor(0), r.first ? SActorRec() : actor(0), r.body, sizeof(r.body)); });
		work(a, "X6", "teleports, frames and actor samples");
	}
	{
		STake a;
		begin(a);
		bulk(a, BT_ACTOR, 8 * kM, ACTOR_A, [&](uint32_t, SBulk& r) { return Encode(actor(0), r.first ? SActorRec() : actor(0), r.body, sizeof(r.body)); });
		work(a, "X7", "actor samples");
	}
	{
		STake a;
		begin(a);
		const SEvtKernel k = { KERNEL_START, a.id(DK_TEXT, std::string(260, 'a')), 0 };
		a.flush();
		bulk(a, BT_EVT, 6 * kM, EVT_KERNEL, [&](uint32_t, SBulk& r) { return Encode(k, r.body, sizeof(r.body)); });
		work(a, "X9", "starts with a long text");
	}
	{
		// Saves by hash and by name, in the order that is the worst for a sort that looks at a few places only.
		STake a;
		begin(a);
		n = 60000;
		const std::vector<uint32_t> order = worst_order(n);
		const uint32_t file = a.id(DK_FILE, "$game_saves$\\one.sav"), save = a.id(DK_SAVE, "one");
		a.flush();
		bulk(a, BT_LEDGER, 2 * n, LEDGER_OPEN, [&](uint32_t i, SBulk& r) {
			SLedgerOpen o = {};
			o.ref = i / 2 + 1;
			o.file = file;
			o.cls = FC_SAVE;
			o.flags = OPF_WRITTEN;
			if (!(i & 1)) return Encode(o, r.body, sizeof(r.body));
			SLedgerHash h = {};
			h.ref = o.ref;
			for (int b = 0; b < 4; ++b) h.hash.b[b] = uint8_t(order[i / 2] >> (24 - 8 * b));
			r.type = LEDGER_HASH;
			return Encode(h, r.body, sizeof(r.body));
		});
		bulk(a, BT_EVT, n, EVT_SAVE_WRITTEN, [&](uint32_t i, SBulk& r) { const SEvtSaveWritten w = { save, 1, 1, i + 1 }; return Encode(w, r.body, sizeof(r.body)); });
		bulk(a, BT_EVT, n, EVT_SAVE_LOAD, [&](uint32_t i, SBulk& r) { const SEvtSaveLoad l = { save, i + 1 }; return Encode(l, r.body, sizeof(r.body)); });
		const SRun r = work(a, "X9", "60 000 saves in a bad order");
		check(r.has("X9", VR_PASS, "60000 loaded saves"), "X9 work: " + r.all("X9"));
	}
	for (const bool fill : { false, true }) {
		// 65 536 loads of a save that nobody wrote, and as many writes of another one; then the memory is used up before the end.
		STake a;
		begin(a);
		n = 65536;
		const uint32_t file = a.id(DK_FILE, "$game_saves$\\one.sav"), save = a.id(DK_SAVE, "one");
		const SSha256 mine = hash_of("mine"), other = hash_of("other");
		a.flush();
		bulk(a, BT_LEDGER, 2 * (n + 1), LEDGER_OPEN, [&](uint32_t i, SBulk& r) {
			SLedgerOpen o = {};
			o.ref = i / 2 + 1;
			o.file = file;
			o.cls = FC_SAVE;
			o.flags = i / 2 < n ? OPF_WRITTEN : 0;
			if (!(i & 1)) return Encode(o, r.body, sizeof(r.body));
			SLedgerHash h = {};
			h.ref = o.ref;
			h.status = HASH_REREAD;
			h.hash = i / 2 < n ? mine : other;
			r.type = LEDGER_HASH;
			return Encode(h, r.body, sizeof(r.body));
		});
		bulk(a, BT_EVT, n, EVT_SAVE_WRITTEN, [&](uint32_t i, SBulk& r) { const SEvtSaveWritten w = { save, 1, 1, i + 1 }; return Encode(w, r.body, sizeof(r.body)); });
		bulk(a, BT_EVT, n, EVT_SAVE_LOAD, [&](uint32_t, SBulk& r) { const SEvtSaveLoad l = { save, n + 1 }; return Encode(l, r.body, sizeof(r.body)); });
		if (fill) fill_budget(a);
		const SRun r = work(a, "X9", fill ? "65 536 loads and writes, and no memory for the lists" : "65 536 loads and writes");
		if (fill)
			check(r.has("X9", VR_UNKNOWN, "too many ledger records; some were not followed, and 65536 loaded saves are not judged for that") && !r.count("X9", VR_LISTED) && !r.count("X9", VR_PASS),
				"X9 work: " + r.all("X9").substr(0, 900));
		else
			check(r.has("X9", VR_LISTED, "65530 more saves from outside the recording"), "X9 work: " + r.all("X9").substr(0, 900));
	}
	{
		// The list of the references may have room when its order has none.
		STake a;
		begin(a);
		const uint32_t file = a.id(DK_FILE, "$game_saves$\\one.sav");
		a.flush();
		bulk(a, BT_LEDGER, 1u << 20, LEDGER_OPEN, [&](uint32_t i, SBulk& r) {
			SLedgerOpen o = {};
			o.ref = i + 1;
			o.file = file;
			o.cls = FC_SAVE;
			o.flags = OPF_WRITTEN;
			return Encode(o, r.body, sizeof(r.body));
		});
		bulk(a, BT_LEDGER, 1u << 20, LEDGER_HASH, [&](uint32_t, SBulk& r) { SLedgerHash h = {}; h.ref = 1; return Encode(h, r.body, sizeof(r.body)); });
		work(a, "X9", "one reference again and again");
	}
	// The lists of X10: 4000 archives, a policy with 25 000 names and one content under 2000 of them.
	const std::wstring pol = folder(L"rule_work_policy");
	const auto archives = [&](STake& a, uint32_t count) {
		CSha256 id;
		SSha256 h = {};
		bulk(a, BT_LEDGER, count, LEDGER_ARCHIVE, [&](uint32_t i, SBulk& r) {
			SLedgerArchive x = {};
			x.index = i;
			x.name = 1;
			x.size = 1;
			for (int b = 0; b < 4; ++b) h.b[b] = uint8_t(i >> (24 - 8 * b));
			x.table_hash = h;
			id.Update(h.b, 32);
			return Encode(x, r.body, sizeof(r.body));
		});
		return id.Final();
	};
	SSha256 many = hash_of("many names");
	{
		STake a;
		begin(a);
		const uint32_t file = a.id(DK_FILE, "gamedata\\textures\\not_there.dds"), config = a.id(DK_FILE, "gamedata\\config\\not_there.ltx");
		a.flush();
		const SSha256 id = archives(a, 4000);
		std::string list = "archives " + hex(id.b, 32) + "\n";
		for (int i = 0; i < 25000; ++i) list += "9 " + hex(hash_of(num(i)).b, 32) + " 1000 $fs_root$\\gamedata\\textures\\a_" + num(10000 + i) + ".dds\n";
		for (int i = 0; i < 2000; ++i) list += "1 " + hex(many.b, 32) + " 1000 $fs_root$\\gamedata\\config\\nothere" + num(1000 + i) + ".ltx\n";
		write_text(pol, L"files_work.txt", list);
		bulk(a, BT_LEDGER, 2 * kM, LEDGER_ARCHIVE, [&](uint32_t, SBulk& r) {
			SLedgerArchive x = {};
			x.index = 3999;
			x.name = 1;
			return Encode(x, r.body, sizeof(r.body));
		});
		bulk(a, BT_LEDGER, 500000, LEDGER_OPEN, [&](uint32_t i, SBulk& r) {
			SLedgerOpen o = {};
			o.ref = i + 1;
			o.file = file;
			o.cls = FC_TEXTURE;
			o.flags = OPF_HIDES_ARCHIVE;
			o.size = 1000;
			return Encode(o, r.body, sizeof(r.body));
		});
		bulk(a, BT_LEDGER, 500000, LEDGER_OPEN, [&](uint32_t i, SBulk& r) {
			SLedgerOpen o = {};
			o.ref = 500001 + i / 2;
			o.file = config;
			o.cls = FC_CONFIG;
			if (!(i & 1)) return Encode(o, r.body, sizeof(r.body));
			SLedgerHash h = {};
			h.ref = o.ref;
			h.hash = many;
			r.type = LEDGER_HASH;
			return Encode(h, r.body, sizeof(r.body));
		});
		const SRun r = work(a, "X10", "archives, loose files and one content of many names", pol.c_str());
		check(r.has("X10", VR_FINDING, "749992 more files") && r.has("X10", VR_FINDING, "unknown loose file over an archive entry") == false
			&& r.has("X10", VR_FINDING, "has the content of another file of the list"), "X10 work: " + r.all("X10").substr(0, 1500));
	}
	{
		STake a;
		begin(a);
		n = 50000;
		const std::vector<uint32_t> order = worst_order(n);
		std::vector<uint32_t> names;
		for (int i = 0; i < 60000; ++i) {
			names.push_back(a.id(DK_FILE, "$game_saves$\\" + std::string(230, 'a') + num(100000 + (i * 7919) % 60000) + ".sav"));
			if (a.dict.size() >= 1000) a.flush();
		}
		a.flush();
		bulk(a, BT_LEDGER, n, LEDGER_OPEN, [&](uint32_t i, SBulk& r) {
			SLedgerOpen o = {};
			o.ref = order[i] + 1;
			o.file = names[i % names.size()];
			o.cls = FC_SAVE;
			o.flags = OPF_WRITTEN;
			return Encode(o, r.body, sizeof(r.body));
		});
		bulk(a, BT_LEDGER, 900000, LEDGER_OPEN, [&](uint32_t i, SBulk& r) {
			SLedgerOpen o = {};
			o.ref = n + 1 + i;
			o.file = names[i % names.size()];
			o.cls = FC_SAVE;
			o.flags = OPF_WRITTEN;
			return Encode(o, r.body, sizeof(r.body));
		});
		work(a, "X10", "saves with long names, in a bad order");
	}
	{
		STake a;
		begin(a);
		const SSha256 zero = {};
		std::string last;
		for (int i = 0; i < 4000; ++i) a.module(last = "a_module_with_a_long_name_that_is_nearly_the_same_to_" + num(10000 + i) + ".dll", 2, &zero);
		const uint32_t id = a.id(DK_MODULE, last);
		a.flush();
		bulk(a, BT_LEDGER, kM, LEDGER_MODULE, [&](uint32_t, SBulk& r) {
			SLedgerModule m = {};
			m.name = id;
			m.where = 2;
			m.has_hash = true;
			return Encode(m, r.body, sizeof(r.body));
		});
		const SRun r = work(a, "X11", "4000 modules, all records of the last");
		check(r.has("X11", VR_LISTED, "3992 more unknown modules") && r.has("X11", VR_PASS, "4000 modules"), "X11 work: " + r.all("X11"));
	}
	{
		// The other files of the folder: takes of the same process with many seals.
		const std::wstring d = folder(L"rule_work_links");
		uint8_t process[16] = { 7 };
		Bytes file;
		for (int k = 0; k < 40; ++k) {
			STake a;
			a.begin(SHeadOptions(), process, uint32_t(k));
			for (int i = 0; i < 40; ++i) { a.t += kSecond; a.seal(); }
			a.finish();
			write(d, L"take" + std::to_wstring(k) + L".srdm", a.bytes());
		}
		const uint64_t start = processor_ms();
		const SRun r = verify_once(d + L"\\take39.srdm", 0, 0);
		const uint64_t ms = processor_ms() - start;
		g_work_ms += ms;
		printf("  X12, 39 other takes: %llu ms\n", ms);
		check(r.result == 0 && ms < 6000, "X12 work: " + num(ms) + " ms: " + r.all("X12"));
	}
	{
		STake a;
		begin(a);
		const uint64_t t = a.t;
		bulk(a, BT_EVT, 4 * kM, EVT_TIMEFACTOR, [](uint32_t i, SBulk& r) { const SEvtTimeFactor f = { float(1 << (i % 24)) * (1 + (i % 5)) }; return Encode(f, r.body, sizeof(r.body)); });
		a.t = t;
		bulk_frames(a, 131072);
		a.t = t;
		bulk(a, BT_ENV, kM, ENV_WEATHER, [](uint32_t i, SBulk& r) {
			SEnvWeather w = {};
			w.time_factor = float(i % 7 + 1);
			return Encode(w, r.body, sizeof(r.body));
		});
		work(a, "X14", "time factors and weather");
	}
	{
		STake a;
		begin(a);
		n = 50000;
		const std::vector<uint32_t> order = worst_order(n);
		const uint32_t file = a.id(DK_FILE, "gamedata\\config\\one.ltx");
		a.flush();
		bulk(a, BT_LEDGER, 2 * n, LEDGER_OPEN, [&](uint32_t i, SBulk& r) {
			SLedgerOpen o = {};
			o.ref = order[i / 2] + 1;
			o.file = file;
			o.cls = FC_CONFIG;
			if (!(i & 1)) return Encode(o, r.body, sizeof(r.body));
			SLedgerHash h = {};
			h.ref = o.ref;
			h.status = HASH_REREAD;
			r.type = LEDGER_HASH;
			return Encode(h, r.body, sizeof(r.body));
		});
		a.t += 10 * kSecond;
		const SRun r = work(a, "X16", "files hashed late, in a bad order");
		check(r.has("X16", VR_LISTED, "50000 files hashed late"), "X16 work: " + r.all("X16"));
	}
	{
		STake a;
		begin(a);
		bulk(a, BT_INPUT, 8, INPUT_DEVICE, [](uint32_t, SBulk& r) {
			SInputItem items[64] = {};
			for (SInputItem& x : items) x.offset = 31;
			const SInputDevice d = { 0, 0, 64, items };
			const SInputBase base = {};
			return Encode(d, base, r.body, sizeof(r.body));
		});
		bulk(a, BT_INPUT, 6 * kM, INPUT_DELIVERED, [](uint32_t, SBulk& r) {
			const SInputDelivered d = { 0, 30, 0, 0 };
			return Encode(d, r.body, sizeof(r.body));
		});
		const SRun r = work(a, "X17", "device items that fit none of the events");
		check(r.has("X17", VR_FINDING, "6000000 input events without a device record"), "X17 work: " + r.all("X17"));
	}
	{
		SHeadOptions o;
		o.schema = "2";
		STake a;
		a.begin(o);
		a.sealed_open();
		a.t = kSecond;
		a.seal();
		bulk(a, BT_SEALED, 200000, SEALED_TWIN, [&](uint32_t i, SBulk& r) {
			SSealedTwin w = SSealedTwin();
			w.bundle = i;
			return Encode(w, r.body, sizeof(r.body));
		});
		for (int i = 0; i < 1000; ++i) { a.t += 10; a.seal(); }
		const SRun r = work(a, "X18", "bundles without pieces, and many seals");
		check(r.has("X18", VR_FINDING, "200000 bundles without all their pieces"), "X18 work: " + r.all("X18"));
	}
	{
		// Every record costs, also one that no rule knows.
		STake a;
		begin(a);
		bulk(a, BT_EVT, 30 * kM, 200, [](uint32_t, SBulk&) { return size_t(0); });
		work(a, "all", "30 000 000 empty records");
	}
	printf("  all of them: %llu ms\n", g_work_ms);
	check(g_work_cancelled > 0, "no file of the work was long enough to cancel");
	check(g_work_ms < 60000, "the worst small files together: " + num(g_work_ms) + " ms");
}

// A take is read up to so many records and seals. What lies behind is not known, and nothing is said about it.
static void test_limits()
{
	const std::wstring d = folder(L"limits");
	const uint64_t records = g_verify_records;
	const uint32_t seals = g_verify_seals;
	STake a;
	SHeadOptions o;
	o.schema = "2";
	uint8_t process[16] = { 9 };
	a.begin(o, process, 0);
	a.sealed_open();
	const SSha256 save = hash_of("a save");
	for (int i = 1; i <= 8; ++i) {
		a.t = i * kSecond;
		SEvtUse use = { 1 };
		for (int k = 0; k < 10; ++k) a.ev(EVT_USE, use);
		if (i == 5) a.bundle(0, SealedBeatSize(1));
		if (i == 7) a.save_load("one", &save);
		if (i == 7) a.file("gamedata\\config\\one.ltx", FC_CONFIG, save, HASH_UNREADABLE);
		a.seal();
	}
	a.finish();
	const std::wstring path = write(d, L"take0.srdm", a.bytes());
	const auto whole = [&](const SRun& r, const char* name) {
		expect_no(r, "File", VR_UNKNOWN, name);
		expect(r, "X10", VR_FINDING, "one.ltx unreadable", name);
		expect(r, "X9", VR_LISTED, "save from outside the recording", name);
		check(r.report.find("File        consistent, closed\n") == 0, std::string(name) + ": " + r.report);
	};
	const auto cut = [&](const SRun& r, const char* at, const char* name) {
		expect(r, "File", VR_UNKNOWN, std::string("not read behind here: ") + at + ". This program reads ", name);
		check(r.count("File", VR_UNKNOWN) == 1, std::string(name) + ": told once");
		check(r.report.find(std::string("File        consistent up to ") + at + "; not read behind that\n") == 0, std::string(name) + ": " + r.report);
		check(r.report.find("Not read    what lies behind the limit of this program, at " + std::string(at)) != std::string::npos || !strcmp(at, "00:00:00.0"), std::string(name) + ": " + r.report);
		for (const SVerifyLine& l : r.lines)
			check(l.result != VR_FINDING, std::string(name) + ": no finding: " + l.rule + " " + l.text);
		expect_no(r, "X9", VR_LISTED, name);
		check(r.report.find("last seal") == std::string::npos, std::string(name) + ": the seal in front of the limit is not the last one: " + r.report);
	};
	whole(verify(path), "without a limit in the way");
	g_verify_seals = 8;
	whole(verify(path), "as many seals as are read");
	g_verify_seals = 7;
	expect(verify(path), "File", VR_UNKNOWN, "not read behind here: 00:00:07.0", "one seal more");
	g_verify_seals = 6;
	SRun r = verify(path);
	cut(r, "00:00:06.0", "seals");
	expect(r, "X9", VR_PASS, "no save was loaded up to 00:00:06.0; not read behind that", "seals");
	expect(r, "X18", VR_PASS, "1 bundles", "seals: no last bundle is missing");
	expect(r, "X16", VR_PASS, "6 seals", "seals");
	g_verify_seals = seals;
	// 40 bytes of events in each second, which count for 20, OPEN of the sealed part, two records of a bundle and the bundle's other pieces.
	g_verify_records = 85;
	r = verify(path);
	cut(r, "00:00:04.0", "records");
	expect(r, "X9", VR_PASS, "no save was loaded up to 00:00:04.0; not read behind that", "records");
	g_verify_records = 5;
	r = verify(path);
	cut(r, "00:00:00.0", "the first group is too much");
	expect(r, "X9", VR_UNKNOWN, "no seal", "the first group is too much");
	g_verify_records = records;

	// The next take of the process. The one before it is read up to the limit too.
	STake b;
	b.begin(SHeadOptions(), process, 1);
	b.save_load("one", &save);
	b.run_to(2 * kSecond);
	b.finish();
	const std::wstring next = write(d, L"take1.srdm", b.bytes());
	expect_no(verify(next), "X9", VR_UNKNOWN, "a take before");
	g_verify_records = 20;
	r = verify(next);
	expect(r, "X9", VR_UNKNOWN, "1 earlier takes of the process are longer than this program reads", "a take before that is too long");
	g_verify_records = records;

	// The tools of a take that is not read to its end, and X12 beside such a take: the limit is told, and nothing about the file.
	{
		const std::wstring e = folder(L"limits_links");
		uint8_t other[16] = { 10 };
		STake one, two;
		SHeadOptions lockstep;
		lockstep.flavour = "00000001";
		one.begin(lockstep, other, 0);
		for (int i = 1; i <= 8; ++i) {
			one.t = i * kSecond;
			if (i == 7) one.feature(1);
			one.seal();
		}
		one.finish();
		const std::wstring first = write(e, L"take0.srdm", one.bytes());
		SHeadOptions behind;
		memcpy(behind.prev.take_id, one.p.take_id, 16);
		behind.prev.chain = one.chain.Head();
		behind.qpc = kQpc0 + 100 * kFreq;
		two.begin(behind, other, 1);
		two.run_to(2 * kSecond);
		two.finish();
		const std::wstring second = write(e, L"take1.srdm", two.bytes());
		check(verify(first).report.find("TAS         used: lockstep (first at 00:00:07)") != std::string::npos, "tools behind the limit: read whole");
		expect(verify(second), "X12", VR_PASS, "links agree with 1 other files", "the take before: read whole");
		g_verify_seals = 6;
		r = verify(first);
		cut(r, "00:00:06.0", "tools behind the limit");
		check(r.report.find("TAS         built in, not used up to 00:00:06.0; not read behind that\n") != std::string::npos, "tools behind the limit: " + r.report);
		r = verify(second);
		expect(r, "X12", VR_UNKNOWN, "the take before, take0.srdm, is longer than this program reads", "the take before that is too long");
		check(r.count("X12", VR_UNKNOWN) == 1 && !r.count("X12", VR_FINDING) && !r.count("X12", VR_PASS), "the take before that is too long: " + r.all("X12"));
		g_verify_seals = seals;
	}

	// A header that names more records than its block has room for does not use up the limit.
	g_verify_records = 1000;
	STake e;
	e.begin();
	e.t = kSecond;
	e.seal();
	e.t = 2 * kSecond;
	e.put(make_block(BT_EVT, 0, e.seq(), e.t, 0xFFFFFFFFu, Bytes(3)));
	e.seal();
	e.finish();
	expect_no(verify(write(folder(L"limits_header"), L"many.srdm", e.bytes())), "File", VR_UNKNOWN, "a header that names too many records");
	g_verify_records = records;

	// The limit counts what the block headers say: no more is read.
	STake c;
	c.begin();
	c.t = kSecond;
	const SEvtFocus f = { true };
	uint8_t body[16];
	Bytes raw(1000);
	CRecordWriter w;
	w.Begin(raw.data(), raw.size(), c.t);
	for (int i = 0; i < 10; ++i) w.Put(c.t, EVT_FOCUS, body, Encode(f, body, sizeof(body)));
	raw.resize(w.Size());
	c.put(make_block(BT_EVT, 0, c.seq(), c.t, 9, raw));
	c.seal();
	c.finish();
	r = verify(write(folder(L"limits_header"), L"header.srdm", c.bytes()));
	check(r.report.find("Not read    1 blocks cannot be read") != std::string::npos, "a header that names fewer records: " + r.report);
}

static void test_budget()
{
	// The array: no growth beyond the budget, and its memory comes back when it goes.
	VerifyBudgetBegin(4096);
	{
		CVerifyArray<uint64_t> a;
		uint64_t n = 0;
		while (a.Push(n, 1u << 24))
			++n;
		check(n > 0 && n * 8 <= 4096, "array within 4096 bytes: " + num(n) + " items");
		check(VerifyBudget().used <= 4096 && VerifyBudget().peak <= 4096, "used within the budget: " + num(VerifyBudget().used));
		CRuleBytes b;
		check(!b.Add("x", 1, 1u << 20), "the bytes of a dictionary count too");
	}
	check(VerifyBudget().used == 0, "memory given back: " + num(VerifyBudget().used));
	VerifyBudgetEnd();
	{
		CVerifyArray<uint64_t> a;
		for (uint32_t i = 0; i < 10000; ++i) a.Push(i);
		check(a.Count() == 10000, "no budget outside VerifyFile");
	}
	// VerifyFile puts every array of the rules under the budget: a crafted file cannot make it allocate more, and a
	// take that needs more gets unknown lines, never a crash.
	const std::wstring d = folder(L"budget");
	STake a;
	a.begin();
	a.run_to(600 * kSecond);
	a.finish();
	const std::wstring path = write(d, L"long.srdm", a.bytes());
	const size_t old = g_verify_memory;
	for (size_t limit : { size_t(1) << 20, size_t(64) << 10, size_t(8) << 10 }) {
		g_verify_memory = limit;
		SOut out;
		SVerifyOptions o = { 0, 0, 0, 0 };
		const int result = VerifyFile(path.c_str(), o, out);
		check(result == 0 || result == 1, "VerifyFile under a budget of " + num(limit) + " returns: " + num(result));
		check(VerifyBudget().peak > 0 && VerifyBudget().peak <= limit,
			"peak " + num(VerifyBudget().peak) + " within the budget " + num(limit));
		printf("  budget %u: peak %u, result %d\n", unsigned(limit), unsigned(VerifyBudget().peak), result);
	}
	// A take with something of everything, under every budget: less is known, and nothing else is found.
	{
		const std::wstring e = folder(L"budget_all");
		uint8_t process[16] = { 11 };
		const SSha256 h0 = hash_of("save 0"), h1 = hash_of("save 1");
		STake before;
		before.begin(SHeadOptions(), process, 0);
		for (int i = 0; i < 200; ++i) before.file("$game_saves$\\b" + num(i) + ".sav", FC_SAVE, i ? hash_of(num(i)) : h0, HASH_EXACT, OPF_WRITTEN);
		before.run_to(2 * kSecond);
		before.finish();
		write(e, L"take0.srdm", before.bytes());
		STake b;
		b.begin(SHeadOptions(), process, 1);
		const SSha256 table = hash_of("table");
		b.archive(0, "gamedata.db0", table);
		CSha256 id;
		id.Update(table.b, 32);
		const std::wstring pol = folder(L"budget_policy");
		std::string list = "archives " + hex(id.Final().b, 32) + "\n";
		b.cvarsnap(0, { { "srm_pure", "0" }, { "ph_frequency", "100" }, { "ph_timefactor", "1" }, { "fov", "67.5" } });
		for (int i = 0; i < 300; ++i) {
			const std::string name = "gamedata\\config\\file_" + num(1000 + i) + ".ltx";
			b.file(name, FC_CONFIG, hash_of(name), HASH_REREAD, OPF_START_SCAN);
			list += "1 " + hex(hash_of(name).b, 32) + " 1000 $fs_root$\\" + name + "\n";
			b.module("module_" + num(i) + ".dll", 1, 0);
		}
		write_text(pol, L"files_t.txt", list);
		write_text(pol, L"cvars.txt", "ph_frequency 100 101\nfov 67.5 90\n");
		for (int i = 0; i < 200; ++i) {
			// A save that the game reads, and writes again before the recorder has hashed it.
			SLedgerHash changed = {};
			changed.ref = b.open_ref;
			changed.status = HASH_CHANGED;
			b.open_only("$game_saves$\\one.sav", FC_SAVE, 0, 1000);
			b.t += 1000;
			b.file("$game_saves$\\one.sav", FC_SAVE, h1, HASH_EXACT, OPF_WRITTEN);
			b.t += 1000;
			b.rec(b.ledger, LEDGER_HASH, changed);
			b.save_load("b0", &h0);
			const SEvtFocus focus = { (i & 1) != 0 };
			b.ev(EVT_FOCUS, focus);
			const SEvtPause on = { true, true, false, 0 }, off = { false, true, false, 0 };
			b.ev(EVT_PAUSE, on);
			b.ev(EVT_PAUSE, off);
			b.cmd("ph_frequency", i & 1 ? "101" : "100");
			b.t += 1000;
			b.cvar("ph_frequency", i & 1 ? "101" : "100", true);
			b.cmd("fov", i & 1 ? "90" : "67.5");
			b.cvar("fov", i & 1 ? "90" : "67.5", true);
			b.t += kSecond / 2;
			b.seal();
		}
		b.finish();
		const std::wstring one = write(e, L"take1.srdm", b.bytes());
		g_verify_memory = old;
		const SRun all = verify_once(one, pol.c_str(), 0);
		check(all.has("X9", VR_PASS, "200 loaded saves: 0 written in this take, 200 in 1 earlier takes") && all.has("X10", VR_PASS, "300 hashed files") && all.has("X8", VR_PASS, "398 of them after"), "a take with everything: " + all.all(0));
		check(all.count("X10", VR_FINDING) == 0 && all.count("X8", VR_FINDING) == 0 && !all.has("X9", VR_LISTED, "outside"), "a take with everything: " + all.all(0));
		for (size_t limit = 4096; limit < size_t(4) << 20; limit += limit / 40) {
			g_verify_memory = limit;
			check_less(all, verify_once(one, pol.c_str(), 0), "a take with everything under " + num(limit) + " bytes");
		}
	}
	// Takes with findings, and one whose looks find room in some groups only: what is gone is told, and nothing new is listed.
	const auto budgets = [&](const wchar_t* name, const Bytes& file, const char* rule, int kind, const std::string& part) {
		const wchar_t* const shipped = L"tools\\srm_demo_verify\\policy";
		const std::wstring p = write(d, name, file);
		g_verify_memory = old;
		const SRun all = verify_once(p, shipped, 0);
		expect(all, rule, kind, part, "budgets");
		for (size_t limit = 4096; limit < size_t(8) << 20; limit += limit / 60) {
			g_verify_memory = limit;
			check_less(all, verify_once(p, shipped, 0), std::string(rule) + " " + part + " under " + num(limit) + " bytes");
		}
	};
	{
		STake b;
		b.begin();
		b.cvarsnap(0, { { "ph_frequency", "100" }, { "ph_iterations", "18" }, { "srm_pure", "0" }, { "fov", "67.5" } });
		b.run_to(2 * kSecond);
		b.cvar("ph_frequency", "500");
		b.run_to(4 * kSecond);
		b.finish();
		budgets(L"finding_x8.srdm", b.bytes(), "X8", VR_FINDING, "ph_frequency changed to 500 without a command at 00:00:02.0");
	}
	{
		STake b;
		SWorld w;
		b.begin();
		b.cvarsnap(0, { { "ph_frequency", "100.00000" }, { "ph_iterations", "18" } });
		w.before_sample = [](uint64_t t, SWorld& x) { if (t > 5000000 && t < 5200000) x.pos[2] += 1; };
		w.run(b, 8 * kSecond);
		b.cvar("ph_frequency", "500");
		b.run_to(9 * kSecond);
		b.file("gamedata\\config\\one.ltx", FC_CONFIG, hash_of("x"), HASH_UNREADABLE);
		b.run_to(10 * kSecond);
		b.finish();
		budgets(L"finding_steps.srdm", b.bytes(), "X6", VR_FINDING, "position step of 1.");
	}
	{
		STake b;
		SWorld w;
		b.begin();
		w.actor = false;
		w.fps = 1000;
		w.before_sample = [](uint64_t t, SWorld& x) { x.fps = t / kSecond % 2 ? 50 : 1000; };
		b.cvarsnap(0, { { "ph_frequency", "100" }, { "ph_iterations", "18" } });
		w.run(b, 6 * kSecond);
		b.finish();
		budgets(L"looks.srdm", b.bytes(), "X3", VR_PASS, "mouse looks follow the counts of the device");
	}
	g_verify_memory = old;
	// The name of a variable has room, but the text of its value has none: 20 steps a second, which nobody can know then.
	for (bool flood : { false, true }) {
		STake b;
		SWorld w;
		b.begin();
		b.id(DK_COMMAND, "ph_frequency");
		for (uint32_t i = 0; flood && i < 240000; ++i) {
			std::string s = num(i);
			s.resize(80, 'a');
			b.id(DK_TEXT, s, true);
			if (b.dict.size() >= 2000) b.flush();
		}
		b.cvarsnap(0, { { "ph_frequency", "20.00000" } });
		w.ph_step = 0.05f;
		w.fps = 600;
		w.speed = 45;
		w.run(b, 8 * kSecond);
		b.finish();
		const SRun r = verify_once(write(d, L"step20.srdm", b.bytes()), 0, 0);
		expect(r, "X6", VR_PASS, "single steps from one actor sample to the next fit the velocity", "the text of ph_frequency, without room " + num(flood));
		expect_no(r, "X6", VR_FINDING, "the text of ph_frequency, without room " + num(flood));
		check(r.has("X6", VR_UNKNOWN, "more names than this program keeps") == flood, "the text of ph_frequency: " + r.all("X6"));
	}
	// The memory is used up, then comes a group with more blocks than any before: the report is still made.
	{
		STake b;
		b.begin();
		b.t = kSecond;
		b.seal();
		fill_budget(b);
		b.t += kSecond;
		b.seal();
		for (int i = 0; i < 5000; ++i) { const SEvtFocus f = { true }; b.ev(EVT_FOCUS, f); b.flush(); }
		b.t += kSecond;
		b.seal();
		b.finish();
		g_verify_memory = size_t(8) << 20;
		const SRun r = verify_once(write(d, L"blocks.srdm", b.bytes()), 0, 0);
		check(r.result == 0 && r.report.find("File        consistent, closed\n") == 0, "many blocks behind a full budget: " + r.report.substr(0, 300));
	}
	// More names than a rule keeps: what stands behind them is not looked at, and that is told.
	{
		STake b;
		b.begin();
		b.cvar("fov", "67.5");
		b.flush();
		for (uint32_t i = 0; i < 240000; ++i) {
			std::string s = num(i);
			s.resize(80, 'a');
			b.id(DK_TEXT, s, true);
			if (b.dict.size() >= 2000) b.flush();
		}
		b.t = kSecond;
		b.seal();
		b.cvar("ph_frequency", "100.");
		b.t += kSecond;
		b.seal();
		b.cvar("ph_frequency", "500.");
		b.t += kSecond;
		b.seal();
		b.finish();
		g_verify_memory = old;
		const SRun r = verify_once(write(d, L"names.srdm", b.bytes()), L"tools\\srm_demo_verify\\policy", 0);
		for (const char* rule : { "X5", "X6", "X8", "X9" })
			expect(r, rule, VR_UNKNOWN, "more names than this program keeps; records with the others were not looked at", "too many names");
		check(!r.has("X8", VR_LISTED, "is ? at"), "too many names: " + r.all("X8"));
	}
	g_verify_memory = old;
	SOut out;
	SVerifyOptions o = { 0, 0, 0, 0 };
	check(VerifyFile(path.c_str(), o, out) == 0, "the default budget is enough for ten minutes");
	printf("  default budget: peak %u bytes for a take of ten minutes\n", unsigned(VerifyBudget().peak));
}

// ---------------------------------------------------------------------------------------------
// Review m0-w4-r1 finding 4: the shipped policy names no OpenAL module without its hash
// ---------------------------------------------------------------------------------------------

static void test_policy_modules()
{
	FILE* f = 0;
	for (const char* p : { "tools/srm_demo_verify/policy/modules.txt", "../../tools/srm_demo_verify/policy/modules.txt" })
		if (!f) fopen_s(&f, p, "rb");
	check(f != 0, "policy/modules.txt found (run from the root of the repository)");
	if (!f) return;
	char line[512];
	int lines = 0;
	while (fgets(line, sizeof(line), f)) {
		std::string s(line);
		while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
		if (s.empty() || s[0] == '#') continue;
		++lines;
		const size_t blank = s.find(' ');
		std::string name = s.substr(0, blank);
		std::transform(name.begin(), name.end(), name.begin(), [](char c) { return char(tolower((unsigned char)c)); });
		// F.2 hashes *oal.dll because a proxy DLL takes its place: a line without a hash would accept any.
		const bool oal = name.size() >= 7 && name.compare(name.size() - 7, 7, "oal.dll") == 0;
		const bool proxy = oal || name == "openal32.dll" || name == "d3d9.dll" || name == "dinput8.dll";
		check(!proxy || blank != std::string::npos, "modules.txt: " + name + " has a hash");
	}
	fclose(f);
	check(lines > 0, "modules.txt has lines");
}

// ---------------------------------------------------------------------------------------------

static void remove_tree(const std::wstring& dir)
{
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE) {
		do {
			const std::wstring n = fd.cFileName;
			if (n == L"." || n == L"..") continue;
			const std::wstring p = dir + L"\\" + n;
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(p);
			else DeleteFileW(p.c_str());
		} while (FindNextFileW(h, &fd));
		FindClose(h);
	}
	RemoveDirectoryW(dir.c_str());
}

int wmain()
{
#ifdef SRM_TEST_X87_24
	unsigned int cw = 0;
	_controlfp_s(&cw, _PC_24, _MCW_PC);
#endif
	wchar_t tmp[MAX_PATH];
	GetTempPathW(MAX_PATH, tmp);
	g_root = std::wstring(tmp) + L"srm_verify_rules_test_" + std::to_wstring(GetCurrentProcessId());
	CreateDirectoryW(g_root.c_str(), 0);

	test_x1();
	test_x2();
	test_x2_stretch();
	test_x2_speeds();
	test_x2_global_speeds();
	test_x2_shaped();
	test_x2_windows();
	test_x2_game_time();
	test_x2_outside();
	test_x2_anchor();
	test_x2_late_long();
	test_x2_left();
	test_x2_marks();
	test_x2_left_clocks();
	test_x2_pauses();
	test_x2_gaps();
	test_x2_late_first();
	test_x2_loads();
	test_qpc_of_the_game();
	test_x2_turns();
	test_x3();
	test_x4();
	test_x5();
	test_x6_x7();
	test_x8();
	test_x9();
	test_x10();
	test_x10_held();
	test_x10_unhashed();
	test_x16();
	test_x11();
	test_x14();
	test_x17();
	test_x18();
	test_hostile();
	test_x8_order();
	test_x8_work();
	test_rule_work();
	test_limits();
	test_hostile_angles();
	test_budget();
	test_policy_modules();

	if (!GetEnvironmentVariableW(L"SRM_KEEP", 0, 0)) remove_tree(g_root);
	printf("%d checks, %d failed\n", g_checks, g_failed);
	printf(g_failed ? "FAILED\n" : "all ok\n");
	return g_failed ? 1 : 0;
}
