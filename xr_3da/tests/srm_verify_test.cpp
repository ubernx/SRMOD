// Standalone test of the verifier library tools/srm_demo_verify/rules (not part of any vcxproj): the report text of
// F.8 for closed, cut, altered, developer and release-signed takes, linked takes and snapshot prefixes; rules X12 and
// X16 with their pass, unknown, finding and listed cases; the policy reader; the same report at 24 and 53 bits; no
// banned word (R4) in any report or in any file of the tool. From Git Bash at the root of the repository:
//
//   D=../srm_demo/format; C=../srm_demo/crypto; R=../../tools/srm_demo_verify/rules
//   F="$R/SrmVerify.cpp $R/SrmReport.cpp $R/SrmPolicy.cpp $R/SrmRuleTable.cpp $R/SrmRuleX01.cpp $R/SrmRuleX02.cpp
//      $R/SrmRuleX08.cpp $R/SrmRuleX09.cpp $R/SrmRuleX10.cpp $R/SrmRuleX11.cpp $R/SrmRuleX12.cpp $R/SrmRuleX16.cpp
//      $R/SrmRuleX17.cpp $R/SrmRuleX03.cpp $R/SrmRuleX04.cpp $R/SrmRuleX05.cpp $R/SrmRuleX06.cpp $R/SrmRuleX07.cpp
//      $R/SrmRuleX14.cpp $R/SrmRuleX18.cpp $D/SrmSealed.cpp $D/SrmRecordsWorld.cpp $D/SrmStructure.cpp $D/SrmContainer.cpp $D/SrmDeflate.cpp $D/SrmCodec.cpp $D/SrmRecords.cpp $D/SrmIndex.cpp
//      $C/SrmSha256.cpp $C/SrmCryptoCng.cpp $C/SrmSeal.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_verify_test /O2 /MD $F ../../libraries/Release/srm_zlib.lib"
//   intermediate/srm_tests_bin/srm_verify_test/srm_verify_test.exe [--keep <folder>]
//
// With --keep the test also writes a few takes into the folder, for a look with srm_demo_verify.exe.
#include <float.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <algorithm>
#include <functional>
#include <string>
#include <vector>

#include "srm_demo/format/SrmIndex.h"
#include "srm_demo/format/SrmSealed.h"
#include "srm_demo/format/SrmStructure.h"
#include "../../tools/srm_demo_verify/rules/SrmRule.h"

using namespace srmd;
typedef std::vector<uint8_t> Bytes;

static int g_failed = 0, g_checks = 0;

static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_failed <= 60)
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

static const uint64_t kSecond = 1000000;
static const char* const kClosing = "This report lists facts found in the file. It does not decide whether a run is valid.\n";

// ---------------------------------------------------------------------------------------------
// Keys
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

// ---------------------------------------------------------------------------------------------
// A small recorder: HEAD with the tags the verifier reads, EVT records, seals, INDEX, END, snapshots
// ---------------------------------------------------------------------------------------------

static void fix_crc(Bytes& b) { set32(&b[36], BlockCrc(&b[0], b.data() + 40, b.size() - 40)); }

static Bytes make_block(uint8_t type, uint8_t flags, uint32_t seq, uint32_t epoch, uint64_t t, uint32_t records, const Bytes& raw)
{
	SBlockHeader h = {};
	h.type = type;
	h.version = 1;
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

struct SRelease			// what makes a release take
{
	SPrivateKey key;		// signs tag 15
	const SPrivateKey* root;	// signs the certificate; NULL: no root_sig line
	std::string build_id;
	bool foreign_signature;	// tag 15 by another key than the certificate names
	std::string front, behind;	// more lines in front of root_sig, and behind it
	bool digit;				// one digit changes after the root key has signed
};

struct SHeadOptions
{
	int flavour;			// -1: no flavour key
	bool prev;				// tag 5
	SHeadPrev prev_value;
	uint64_t qpc;			// tag 6
	const SRelease* release;
	SHeadOptions() : flavour(0), prev(true), prev_value(), qpc(1000000), release(0) {}
};

struct STake
{
	SPrologue p;
	Bytes prologue;
	std::vector<Bytes> blocks;
	Bytes trailer;
	SPrivateKey key;
	CChain chain;
	uint32_t seals, since;
	uint64_t t;
	std::vector<std::pair<uint64_t, Bytes>> evt;	// records of the open group: time, framed later
	std::vector<uint8_t> evt_types;
	uint64_t features;
	SSha256 final_chain;

	STake() : p(), key(), seals(0), since(0), t(0), features(0), final_chain() {}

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

	void begin(const SHeadOptions& o, const uint8_t* process = 0, uint32_t ordinal = 0, const uint8_t* take_id = 0)
	{
		if (take_id) memcpy(p.take_id, take_id, 16);
		else RandomBytes(p.take_id, 16);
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
		w.Text(HT_SCHEMA, "schema=1\n", 9);
		std::string build = "branch=test\ncommit=unknown\nconfig=Release\n";
		if (o.flavour >= 0) {
			char f[32];
			sprintf_s(f, "flavour=%08x\n", unsigned(o.flavour));
			build += f;
		}
		w.Text(HT_BUILD, build.c_str(), build.size());
		w.Bin(HT_KEY0, key.pub.xy, 64);
		uint8_t tmp[128];
		if (o.prev) {
			const size_t n = Encode(o.prev_value, tmp, sizeof(tmp));
			w.Bin(HT_PREV, tmp, n);
		}
		SHeadClock c = {};
		c.qpc = o.qpc;
		c.qpc_frequency = 10000000;
		const size_t cn = Encode(c, tmp, sizeof(tmp));
		w.Bin(HT_CLOCK, tmp, cn);
		if (o.release) {
			std::string cert = "release_key=" + hex(o.release->key.pub.xy, 64) + "\nbuild_id=" + o.release->build_id
				+ "\nflavour=00000001\n" + o.release->front;
			if (o.release->root) {
				const SSignature s = sign(*o.release->root, PurposeHash("srdm1/release", SSpan{ cert.data(), cert.size() }));
				cert += "root_sig=" + hex(s.rs, 64) + "\n";
			}
			cert += o.release->behind;
			if (o.release->digit)
				cert[cert.find("flavour=") + 8] = '1';
			w.Bin(HT_CERTIFICATE, cert.c_str(), cert.size());		// Text would refuse a line that is there twice
			const uint8_t zero[64] = {};
			w.Bin(HT_SIGNATURE, zero, 64);
		}
		check(w.Ok(), "HEAD written");
		if (o.release) {
			const SPrivateKey other = new_key();
			const SSignature s = sign(o.release->foreign_signature ? other : o.release->key,
				TakeDigest(prologue.data(), buf, w.Size()));
			memcpy(buf + w.Size() - 64, s.rs, 64);
		}
		put(make_block(BT_HEAD, 0, 0, 0, 0, 0, Bytes(buf, buf + w.Size())));
	}

	template <class T> void record(uint8_t type, const T& v)
	{
		uint8_t body[512];
		const size_t n = Encode(v, body, sizeof(body));
		check(n > 0 || type == EVT_DEATH, "record encoded");
		evt.push_back(std::make_pair(t, Bytes(body, body + n)));
		evt_types.push_back(type);
	}
	void feature(uint8_t bit, uint8_t flags = 0)
	{
		SEvtFeature f = {};
		f.bit = bit;
		f.flags = flags;
		record(EVT_FEATURE, f);
		features |= uint64_t(1) << bit;
	}
	// The blocks of the open group: EVT when it has records, and a FRAME of filler.
	void flush(uint8_t evt_flags = 0)
	{
		if (!evt.empty()) {
			Bytes raw(64 * 1024);
			CRecordWriter w;
			w.Begin(raw.data(), raw.size(), evt[0].first);
			for (size_t i = 0; i < evt.size(); ++i)
				check(w.Put(evt[i].first, evt_types[i], evt[i].second.data(), evt[i].second.size()), "record put");
			raw.resize(w.Size());
			put(make_block(BT_EVT, evt_flags, seq(), 0, evt[0].first, w.Count(), raw));
			evt.clear();
			evt_types.clear();
		}
		const std::string filler = "frame of block " + num(seq()) + std::string(80, 'f');
		Bytes raw(256);
		CRecordWriter w;
		w.Begin(raw.data(), raw.size(), t);
		check(w.Put(t, 200, filler.data(), filler.size()), "filler put");		// a record of a later version
		raw.resize(w.Size());
		put(make_block(BT_FRAME, 0, seq(), 0, t, 1, raw));
	}
	void seal(uint32_t flags = 0, uint8_t evt_flags = 0)
	{
		flush(evt_flags);
		const SPrivateKey next = new_key();
		SSealPayload s = {};
		s.index = seals;
		s.blocks = since;
		s.chain = chain.Head();
		s.t_us = t;
		for (int i = 0; i < 8; ++i) s.clock[i] = t + i;
		s.flags = flags;
		s.next_key = next.pub;
		s.seq = seq();
		uint8_t pay[kSealSize];
		Encode(s, pay, sizeof(pay));
		s.sig = sign(key, SealDigest(p.take_id, pay));
		Encode(s, pay, sizeof(pay));
		SBlockHeader h = {};
		h.type = BT_SEAL;
		h.version = 1;
		h.seq = seq();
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
	// n groups of one second.
	void run(int n)
	{
		for (int i = 0; i < n; ++i) {
			t += kSecond;
			seal();
		}
	}
	void finish(uint8_t reason = 1, const uint8_t* next_take = 0)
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
		const Bytes ib = make_block(BT_INDEX, 0, seq(), 0, t, 0, index);
		put(ib);
		SEndPayload e = {};
		e.reason = reason;
		e.seq = seq();
		e.t_us = t;
		e.seals = seals;
		e.raw_bytes = raw;
		e.features = features;
		if (next_take) memcpy(e.next_take, next_take, 16);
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
		h.t_us = t;
		h.stored = h.raw = kEndSize;
		Bytes b(40);
		EncodeBlockHeader(h, &b[0]);
		b.insert(b.end(), pay, pay + kEndSize);
		fix_crc(b);
		put(b);
		final_chain = chain.Head();
		trailer.resize(16);
		EncodeTrailer(at, &trailer[0]);
	}
	// A snapshot as D.6 makes it: the file up to now, closed with reason 7 by the key the last seal announced. The
	// running take goes on with that key.
	Bytes snapshot() const
	{
		STake copy = *this;
		copy.finish(7);
		return copy.bytes();
	}
	SHeadPrev link() const
	{
		SHeadPrev v = {};
		memcpy(v.take_id, p.take_id, 16);
		v.chain = final_chain;
		return v;
	}
};

// ---------------------------------------------------------------------------------------------
// Files and the verifier
// ---------------------------------------------------------------------------------------------

static std::wstring g_root;		// folder of this run's files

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
	int reports = 0;
	void Line(const SVerifyLine& l) override { lines.push_back(l); }
	void Report(const char* text) override
	{
		report = text;
		++reports;
	}
};

struct SRun
{
	int result;
	std::string report;
	std::vector<SVerifyLine> lines;
	int reports;
	std::string line(const char* rule, int result_kind) const
	{
		for (const SVerifyLine& l : lines)
			if (strcmp(l.rule, rule) == 0 && l.result == result_kind) return l.text;
		return "<none>";
	}
	std::string all() const
	{
		std::string s;
		for (const SVerifyLine& l : lines) s += std::string(l.rule) + "/" + num(l.result) + ": " + l.text + " | ";
		return s;
	}
};

static const char* const kBanned[] = { "clean", "legit", "verified", "intact", "cheat", "cheater" };

static bool has_banned(std::string s)
{
	std::transform(s.begin(), s.end(), s.begin(), [](char c) { return char(tolower((unsigned char)c)); });
	for (const char* w : kBanned)
		if (s.find(w) != std::string::npos) return true;
	return false;
}

// The report and the lines of the rules this test is about (X12, X16) only: the takes here carry no frames, ledger
// or variables, about which the other rules rightly say "unknown". Those rules have srm_verify_rules_test.
static std::string own_rules_only(const std::string& report)
{
	static const char* const kKinds[] = { "Findings    ", "Listed      ", "Unknown     " };
	std::string out, line;
	size_t at = 0;
	while (at < report.size()) {
		size_t nl = report.find('\n', at);
		if (nl == std::string::npos) nl = report.size();
		line = report.substr(at, nl - at);
		at = nl + 1;
		for (const char* k : kKinds) {
			if (line.compare(0, strlen(k), k) != 0) continue;
			const size_t items = line.find('X', strlen(k));	// behind the count, which may have two digits
			std::string kept;
			int count = 0;
			if (items != std::string::npos) {
				std::string rest = line.substr(items);
				size_t from = 0;
				while (from <= rest.size()) {
					// Items are split at "; X<digit>": a text may hold "; " itself.
					size_t sep = from;
					do sep = rest.find("; X", sep + 1);
					while (sep != std::string::npos && !(sep + 3 < rest.size() && isdigit((unsigned char)rest[sep + 3])));
					if (sep == std::string::npos) sep = rest.size();
					const std::string item = rest.substr(from, sep - from);
					if (item.compare(0, 4, "X12 ") == 0 || item.compare(0, 4, "X16 ") == 0) {
						kept += (count ? "; " : "") + item;
						++count;
					}
					from = sep + 2;
				}
			}
			line = std::string(k) + num(count) + (count ? "   " + kept : "");
		}
		out += line + "\n";
	}
	return out;
}

static unsigned precision()
{
	unsigned int cw = 0;
	_controlfp_s(&cw, 0, 0);
	return cw & _MCW_PC;
}

static SRun verify_once(const std::wstring& path, const wchar_t* policy, const wchar_t* links, volatile long* cancel = 0)
{
	SOut out;
	volatile long percent = -1;
	SVerifyOptions o = { policy, links, cancel, &percent };
	SRun r;
	r.result = VerifyFile(path.c_str(), o, out);
	r.report = out.report;
	r.lines = out.lines;
	r.reports = out.reports;
	if (r.result == 0) check(percent == 100, "percent ends at 100");
	return r;
}

// Runs the verifier at 24 and at 53 bits of x87 precision: the same report, and the precision of the caller is kept.
static SRun verify(const std::wstring& path, const wchar_t* policy = 0, const wchar_t* links = 0)
{
	const unsigned before = precision();
	unsigned int unused = 0;
	_controlfp_s(&unused, _PC_24, _MCW_PC);
	const SRun a = verify_once(path, policy, links);
	check(precision() == (_PC_24 & _MCW_PC), "the caller's 24 bits are restored");
	_controlfp_s(&unused, _PC_53, _MCW_PC);
	const SRun b = verify_once(path, policy, links);
	check(precision() == (_PC_53 & _MCW_PC), "the caller's 53 bits are restored");
	_controlfp_s(&unused, before, _MCW_PC);
	check(a.result == b.result && a.report == b.report && a.lines.size() == b.lines.size(), "the same report at 24 and 53 bits");
	check(!has_banned(a.report), "no banned word in the report: " + a.report);
	for (const SVerifyLine& l : a.lines) check(!has_banned(l.text), std::string("no banned word in a line: ") + l.text);
	check(a.reports == 1, "Report is called once");
	if (a.result == 0) {
		size_t n = 0;
		RuleTable(n);
		check(a.lines.size() >= n, "every rule gives at least one line");
	}
	SRun own = a;
	if (own.result == 0) own.report = own_rules_only(own.report);
	own.lines.clear();
	for (const SVerifyLine& l : a.lines)
		if (strcmp(l.rule, "X12") == 0 || strcmp(l.rule, "X16") == 0) own.lines.push_back(l);
	return own;
}

static std::string report(const std::string& file, const std::string& sig, const std::string& tas,
	const std::string& findings = "0", const std::string& listed = "0", const std::string& unknown = "0", const std::string& seen = "")
{
	return "File        " + file + "\nSignatures  " + sig + "\nTAS         " + tas + "\nFindings    " + findings
		+ "\nListed      " + listed + "\nUnknown     " + unknown + "\n"
		+ (seen.empty() ? "" : "Not read    what lies behind the last good seal, at " + seen + ". The rules know nothing of it.\n") + kClosing;
}
static const char* const kDev = "developer build: anyone can rebuild this file";

static bool same_report(const SRun& r, const std::string& want, const std::string& what)
{
	return check(r.result == 0 && r.report == want, what + ":\n--- got (" + num(r.result) + ")\n" + r.report + "--- want\n" + want
		+ "--- lines: " + r.all());
}

// ---------------------------------------------------------------------------------------------
// The report lines File, Signatures, TAS
// ---------------------------------------------------------------------------------------------

static void test_file_line()
{
	const std::wstring d = folder(L"file");
	STake a;
	a.begin(SHeadOptions());
	a.run(5);
	a.finish();
	SRun r = verify(write(d, L"closed.srdm", a.bytes()));
	same_report(r, report("consistent, closed", kDev, "not built in"), "a closed developer take");
	check(r.line("X12", VR_PASS) == "take 0 of its process; no other file of it in the links folder", "X12 pass alone: " + r.all());
	check(r.line("X16", VR_PASS) == "5 seals, at most 1.0 s apart outside loads and gaps", "X16 pass: " + r.all());
	check(r.lines.size() == 2, "one line per rule here");

	// Cut: a group whose seal never came, 0.4 s after the last seal.
	STake b;
	b.begin(SHeadOptions());
	b.run(5);
	b.t += 400000;
	b.flush();
	r = verify(write(d, L"cut.srdm.part", b.bytes()));
	same_report(r, report("not closed: ends at 00:00:05.4, last seal 0.4 s earlier", kDev, "not built in", "0", "0", "0", "00:00:05.0"), "a cut take");

	// No seal at all.
	STake c;
	c.begin(SHeadOptions());
	c.t = 300000;
	c.flush();
	r = verify(write(d, L"noseal.srdm.part", c.bytes()));
	same_report(r, report("not closed: ends at 00:00:00.3, no seal", kDev, "not built in", "0", "0",
		"1   X16 no seal in the file"), "a take without a seal");

	// Altered: one byte of the FRAME block of the third group.
	STake e;
	e.begin(SHeadOptions());
	e.run(5);
	e.finish();
	Bytes f = e.bytes();
	const size_t block = 5;		// HEAD, FRAME SEAL, FRAME SEAL, FRAME ...
	f[e.offset(block) + 50] ^= 1;
	r = verify(write(d, L"altered.srdm", f));
	same_report(r, report("altered at block 5 (offset " + num(e.offset(block)) + ")", kDev, "not built in", "0", "0", "0", "00:00:02.0"), "an altered take");
	check(r.line("X16", VR_PASS) == "2 seals, at most 1.0 s apart outside loads and gaps", "X16 uses the seals before: " + r.all());

	// Hours past 99 and the time format.
	char t[32];
	FormatDemoTime(uint64_t(100) * 3600 * kSecond + 61 * kSecond + 999999, true, t, sizeof(t));
	check(strcmp(t, "100:01:01.9") == 0, std::string("time format: ") + t);
	FormatDemoTime(130 * kSecond + 999999, false, t, sizeof(t));
	check(strcmp(t, "00:02:10") == 0, std::string("time format without tenths: ") + t);
	FormatSeconds(600000, t, sizeof(t));
	check(strcmp(t, "0.6") == 0, std::string("seconds: ") + t);
}

// A sealed stream (block 0x33) between the others: the same report, closed, cut in the middle of a bundle and altered.
static void test_sealed()
{
	const std::wstring d = folder(L"sealed");
	STake a;
	a.begin(SHeadOptions());
	size_t bundle = 0;
	for (int i = 0; i < 12; ++i) {
		a.t += kSecond;
		if (i == 0 || i % 5 == 4) {
			Bytes raw(300 * 1024), noise(kSealedPiece);
			RandomBytes(noise.data(), noise.size());
			CRecordWriter w;
			w.Begin(raw.data(), raw.size(), a.t);
			if (!i) w.Put(a.t, SEALED_OPEN, noise.data(), kSealedOpenSize);
			else {
				w.Put(a.t, SEALED_TWIN, noise.data(), 65);
				for (int k = 0; k < 4; ++k) w.Put(a.t, SEALED_PART, noise.data(), noise.size());
			}
			raw.resize(w.Size());
			a.flush();
			bundle = a.blocks.size();
			// What the recorder writes is stored; the small one here would be deflated by make_block.
			SBlockHeader h = {};
			h.type = BT_SEALED;
			h.version = 1;
			h.seq = a.seq();
			h.t_us = a.t;
			h.records = w.Count();
			h.raw = h.stored = uint32_t(raw.size());
			Bytes b(40);
			EncodeBlockHeader(h, &b[0]);
			append(b, raw);
			fix_crc(b);
			a.put(b);
		}
		a.seal();
	}
	const size_t in_bundle = a.offset(bundle) + a.blocks[bundle].size() / 2;
	const Bytes copy = a.snapshot();
	a.finish();
	const std::string closed = report("consistent, closed", kDev, "not built in");
	same_report(verify(write(d, L"closed.srdm", a.bytes())), closed, "a take with a sealed stream");
	same_report(verify(write(d, L"copy.srdm", copy)), verify(write(d, L"copy2.srdm", copy)).report, "its snapshot");
	check(verify(write(d, L"copy.srdm", copy)).report.find("File        consistent") == 0, "its snapshot is consistent");
	Bytes cut = a.bytes();
	cut.resize(in_bundle);
	const std::string torn = verify(write(d, L"cut.srdm", cut)).report;
	check(torn == report("not closed: ends at 00:00:10.0, last seal 1.0 s earlier", kDev, "not built in", "0", "0", "0", "00:00:09.0"), "cut in the middle of a bundle: " + torn);
	Bytes altered = a.bytes();
	altered[in_bundle] ^= 1;
	const std::string changed = verify(write(d, L"altered.srdm", altered)).report;
	check(changed.find("File        altered at block " + num(bundle) + " ") == 0, "one bit of a bundle: " + changed);
}

static void test_unreadable()
{
	const std::wstring d = folder(L"unreadable");
	SRun r = verify_once(d + L"\\missing.srdm", 0, 0);
	check(r.result == 1 && r.report == "File        cannot be read\n" && r.lines.empty(), "a missing file: " + r.report);
	r = verify_once(write(d, L"text.srdm", Bytes(200, 'x')), 0, 0);
	check(r.result == 1 && r.report == "File        not a demo: no .srdm prologue\n", "not a demo: " + r.report);
	r = verify_once(write(d, L"empty.srdm", Bytes()), 0, 0);
	check(r.result == 1, "an empty file");

	STake a;
	a.begin(SHeadOptions());
	a.run(3);
	a.finish();
	volatile long cancel = 1;
	r = verify_once(write(d, L"a.srdm", a.bytes()), 0, 0, &cancel);
	check(r.result == 2 && r.reports == 0, "cancelled: 2 and no report");
}

static void test_signatures()
{
	const std::wstring d = folder(L"sig");
	const SPrivateKey root = new_key(), other_root = new_key();
	SRelease rel;
	rel.key = new_key();
	rel.root = &root;
	rel.build_id = "SRMOD-TT 2026.12";
	rel.foreign_signature = rel.digit = false;

	auto take = [&](const SRelease* r, int flavour) {
		SHeadOptions o;
		o.release = r;
		o.flavour = flavour;
		STake t;
		t.begin(o);
		t.run(2);
		t.finish();
		return t.bytes();
	};
	const std::wstring file = write(d, L"release.srdm", take(&rel, 1));

	const std::string by_root = ", root key " + hex(root.pub.xy, 8);
	const std::wstring listed = folder(L"sig\\listed");
	write_text(listed, L"builds.txt", "root " + hex(root.pub.xy, 64) + "\n# a comment\n\nrelease \"SRMOD-TT 2026.12\" " + hex(rel.key.pub.xy, 64) + "\n");
	SRun r = verify(file, listed.c_str());
	same_report(r, report("consistent, closed", "valid, release \"SRMOD-TT 2026.12\" (TAS-capable build)" + by_root, "built in, not used"),
		"a listed release key");

	const std::wstring revoked = folder(L"sig\\revoked");
	write_text(revoked, L"builds.txt", "release SRMOD-TT 2026.12 " + hex(rel.key.pub.xy, 64) + " revoked\r\n"
		"root " + hex(root.pub.xy, 64) + "\n");
	r = verify(file, revoked.c_str());
	same_report(r, report("consistent, closed", "release key revoked", "built in, not used"), "a revoked release key");

	for (const char* word : { " revoked", " Revoked" }) {
		// Taken back by a line that is added; and with a word that no list knows: the report says that there is such a line.
		const std::wstring added = folder(L"sig\\added");
		const std::string key = "release test " + hex(rel.key.pub.xy, 64);
		write_text(added, L"builds.txt", "root " + hex(root.pub.xy, 64) + "\n" + key + "\n" + key + word + "\n" + key + "\n");
		r = verify(file, added.c_str());
		const bool good = word[1] == 'r';
		check(r.report.find(good ? "Signatures  release key revoked\n" : "Signatures  valid, release \"test\" (TAS-capable build)" + by_root + "\n") != std::string::npos, "a line that is added: " + r.report);
		check((r.report.find("Not read    1 lines of builds.txt have another form") != std::string::npos) == !good, "a line of builds.txt that cannot be read: " + r.report);
	}

	for (const char* order : { "-r", "r-", "rr", "r-r", "--r" }) {
		// The key has several lines, and one or two of them take it back: first, last, twice.
		const std::wstring lines = folder(L"sig\\lines");
		std::string text = "root " + hex(root.pub.xy, 64) + "\n";
		for (const char* c = order; *c; ++c) text += "release test " + hex(rel.key.pub.xy, 64) + (*c == 'r' ? " revoked\n" : "\n");
		write_text(lines, L"builds.txt", text);
		same_report(verify(file, lines.c_str()), report("consistent, closed", "release key revoked", "built in, not used"), std::string("lines of one key: ") + order);
	}

	const std::wstring rooted = folder(L"sig\\root");
	write_text(rooted, L"builds.txt", "root " + hex(other_root.pub.xy, 64) + "\nroot " + hex(root.pub.xy, 64) + "\n");
	r = verify(file, rooted.c_str());
	same_report(r, report("consistent, closed", "valid, release \"SRMOD-TT 2026.12\" (TAS-capable build)" + by_root, "built in, not used"),
		"a release key that a root key certified");

	const std::wstring wrong_root = folder(L"sig\\wrongroot");
	write_text(wrong_root, L"builds.txt", "root " + hex(other_root.pub.xy, 64) + "\n");
	r = verify(file, wrong_root.c_str());
	const std::string wrong_text = "the certificate is not signed by the root key: the signature is wrong";
	const std::string last_text = "the certificate is not signed by the root key: root_sig is not its last line, or not whole";
	const std::string no_root_text = "the certificate cannot be checked: builds.txt has no root key";
	same_report(r, report("consistent, closed", wrong_text, "built in, not used"), "certified by another root");
	r = verify(file, 0);
	same_report(r, report("consistent, closed", no_root_text, "built in, not used"), "no policy");

	// A release line says what the name of a key is, and nothing about the certificate.
	const std::wstring only = folder(L"sig\\only");
	write_text(only, L"builds.txt", "release SRMOD-TT 2026.12 " + hex(rel.key.pub.xy, 64) + "\n");
	same_report(verify(file, only.c_str()), report("consistent, closed", no_root_text, "built in, not used"), "a release line and no root key");
	std::string module = "sha256_a.dll=" + std::string(64, '0') + "\n", again = "sha256_A.DLL=" + std::string(64, '1') + "\n";
	struct { const char* name; std::string want; std::function<void(SRelease&)> change; } const bad[] = {
		{ "a line behind root_sig", last_text, [&](SRelease& x) { x.behind = module; } },
		{ "a second root_sig behind it", last_text, [](SRelease& x) { x.behind = "root_sig=" + std::string(128, '0') + "\n"; } },
		{ "a second root_sig in front of it", last_text, [](SRelease& x) { x.front = "root_sig=" + std::string(128, '0') + "\n"; } },
		{ "a changed digit", wrong_text, [](SRelease& x) { x.digit = true; } },
		{ "no line", "the certificate is not signed by the root key: it has no line root_sig", [](SRelease& x) { x.root = nullptr; } },
		{ "another root key", wrong_text, [&](SRelease& x) { x.root = &other_root; } },
		{ "two lines for one module", "the certificate is not used: it has two lines for one module", [&](SRelease& x) { x.front = module + again; } },
	};
	for (const auto& b : bad) {
		SRelease x = rel;
		b.change(x);
		const std::wstring bent = write(d, L"bent.srdm", take(&x, 1));
		const std::wstring one = folder(L"sig\\one");
		write_text(one, L"builds.txt", "root " + hex(root.pub.xy, 64) + "\n");
		same_report(verify(bent, one.c_str()), report("consistent, closed", b.want, "built in, not used"), std::string(b.name) + ", a root key");
		same_report(verify(bent, listed.c_str()), report("consistent, closed", b.want, "built in, not used"), std::string(b.name) + ", a root key and a release line");
		same_report(verify(bent, only.c_str()), report("consistent, closed", no_root_text, "built in, not used"), std::string(b.name) + ", no root key");
		same_report(verify(bent, revoked.c_str()), report("consistent, closed", "release key revoked", "built in, not used"), std::string(b.name) + ", revoked");
	}
	SRelease fine = rel;
	fine.front = module;
	same_report(verify(write(d, L"fine.srdm", take(&fine, 1)), rooted.c_str()), report("consistent, closed", "valid, release \"SRMOD-TT 2026.12\" (TAS-capable build)" + by_root,
		"built in, not used"), "one line for a module");

	// A public build: no TAS mark in the Signatures line.
	r = verify(write(d, L"public.srdm", take(&rel, 0)), rooted.c_str());
	same_report(r, report("consistent, closed", "valid, release \"SRMOD-TT 2026.12\"" + by_root, "not built in"), "a public release");

	SRelease forged = rel;
	forged.foreign_signature = true;
	r = verify(write(d, L"forged.srdm", take(&forged, 1)), listed.c_str());
	same_report(r, report("consistent, closed", "invalid", "built in, not used"), "a release signature by another key");
}

static void test_tas_line()
{
	const std::wstring d = folder(L"tas");
	SHeadOptions o;
	o.flavour = 1;
	STake a;
	a.begin(o);
	a.run(3);
	a.finish();
	SRun r = verify(write(d, L"built_in.srdm", a.bytes()));
	same_report(r, report("consistent, closed", kDev, "built in, not used"), "TAS built in, not used");

	STake b;
	b.begin(o);
	b.run(130);
	b.feature(0);
	b.feature(1);
	b.run(3);
	b.finish();
	r = verify(write(d, L"used.srdm", b.bytes()));
	same_report(r, report("consistent, closed", kDev, "used: replayer, lockstep (first at 00:02:10)"), "TAS used, as in F.8");

	STake c;
	o.flavour = 5;
	c.begin(o);
	c.feature(3, 1);
	c.feature(12);
	c.run(2);
	c.finish();
	r = verify(write(d, L"before.srdm", c.bytes()));
	same_report(r, report("consistent, closed", kDev, "used: editor session, bit 12 (set before this take)"),
		"features set before the take");

	// A feature only in END, and one in a tail that no seal covers.
	STake e;
	o.flavour = 0;
	e.begin(o);
	e.run(2);
	e.features = uint64_t(1) << 6;
	e.finish();
	r = verify(write(d, L"end_only.srdm", e.bytes()));
	same_report(r, report("consistent, closed", kDev, "used: savestate"), "a feature bit of END");

	STake loaded;
	loaded.begin(o);
	loaded.feature(8, 1);
	loaded.run(2);
	loaded.finish();
	r = verify(write(d, L"plugin.srdm", loaded.bytes()));
	same_report(r, report("consistent, closed", kDev, "not built in; a plug-in of the demo editor was loaded"), "a plug-in of the demo editor");

	STake f;
	f.begin(o);
	f.run(2);
	f.t += 100000;
	f.feature(2);
	f.flush();
	r = verify(write(d, L"tail.srdm.part", f.bytes()));
	same_report(r, report("not closed: ends at 00:00:02.1, last seal 0.1 s earlier", kDev, "not built in", "0", "0", "0", "00:00:02.0"),
		"a feature in the unsealed tail is not used");

	// The tools are built in, and the file does not go to its end: "not used" holds for what was read alone.
	STake h;
	o.flavour = 1;
	h.begin(o);
	h.run(2);
	h.t += 100000;
	h.flush();
	r = verify(write(d, L"tail_built_in.srdm.part", h.bytes()));
	same_report(r, report("not closed: ends at 00:00:02.1, last seal 0.1 s earlier", kDev, "built in, not used up to the last seal", "0", "0", "0",
		"00:00:02.0"), "not used, up to the last seal");
	STake n;
	n.begin(o);
	n.t = 300000;
	n.flush();
	r = verify(write(d, L"no_seal_built_in.srdm.part", n.bytes()));
	same_report(r, report("not closed: ends at 00:00:00.3, no seal", kDev, "built in; no seal, so whether it was used is not known", "0", "0",
		"1   X16 no seal in the file"), "built in, no seal");
	// A block that a good seal covers and that holds no records: somebody who signs with his own keys can write it.
	STake k;
	k.begin(o);
	k.run(1);
	k.put(make_block(BT_EVT, 0, k.seq(), 0, k.t, 1, Bytes(10, 0xFF)));
	k.run(1);
	k.finish();
	r = verify(write(d, L"bad_block.srdm", k.bytes()));
	check(r.report.find("TAS         built in; not used, as far as the file can be read\n") != std::string::npos &&
		r.report.find("Not read    1 blocks cannot be read. The rules know nothing of what stands in them.\n") != std::string::npos, "a block that cannot be read: " + r.report);

	STake g;
	o.flavour = -1;
	g.begin(o);
	g.run(2);
	g.finish();
	r = verify(write(d, L"no_flavour.srdm", g.bytes()));
	same_report(r, report("consistent, closed", kDev, "unknown: the file names no build flavour"), "no flavour");
}

// ---------------------------------------------------------------------------------------------
// X16
// ---------------------------------------------------------------------------------------------

static void test_x16()
{
	const std::wstring d = folder(L"x16");
	auto gap_take = [&](uint32_t seal_flags, int excuse) {
		STake t;
		t.begin(SHeadOptions());
		t.run(3);
		t.t += 5 * kSecond;
		if (excuse == 1) {
			SEvtGap g = { 7 };
			t.record(EVT_GAP, g);
		} else if (excuse == 2) {
			SEvtSleepGap s = { 4 * kSecond };
			t.record(EVT_SLEEPGAP, s);
		} else if (excuse == 3 || excuse == 4) {
			SEvtTimeFactor tf = { 1.0f };
			t.record(EVT_TIMEFACTOR, tf);
		}
		t.seal(seal_flags, excuse == 4 ? BF_GAP : 0);
		t.run(2);
		t.finish();
		return t.bytes();
	};
	SRun r = verify(write(d, L"gap.srdm", gap_take(0, 0)));
	same_report(r, report("consistent, closed", kDev, "not built in", "0", "1   X16 seal gap of 5.0 s at 00:00:03.0; one frame took 5.0 s of it"),
		"one seal gap is listed");
	check(r.lines.size() == 2 && r.lines[1].t_us == 3 * kSecond && r.lines[1].result == VR_LISTED, "the line's time");

	r = verify(write(d, L"loading.srdm", gap_take(SEF_LOADING, 0)));
	check(r.line("X16", VR_PASS) == "6 seals, at most 5.0 s apart outside loads and gaps", "a gap in a load: " + r.all());
	r = verify(write(d, L"gaprec.srdm", gap_take(0, 1)));
	check(r.line("X16", VR_PASS) != "<none>", "a gap with a GAP record: " + r.all());
	r = verify(write(d, L"sleep.srdm", gap_take(0, 2)));
	check(r.line("X16", VR_PASS) != "<none>", "a gap with a SLEEPGAP record: " + r.all());
	r = verify(write(d, L"other.srdm", gap_take(0, 3)));
	check(r.line("X16", VR_LISTED).find("seal gap of 5.0 s at 00:00:03.0; ") == 0, "another record excuses nothing: " + r.all());
	r = verify(write(d, L"flag.srdm", gap_take(0, 4)));
	check(r.line("X16", VR_PASS) != "<none>", "a block flagged GAP: " + r.all());

	// The seal after a load: the gap before the next seal touches the load.
	{
		STake t;
		t.begin(SHeadOptions());
		t.run(1);
		t.t += kSecond;
		t.seal(SEF_LOADING);
		t.t += 4 * kSecond;
		t.seal();
		t.finish();
		r = verify(write(d, L"afterload.srdm", t.bytes()));
		check(r.line("X16", VR_PASS) != "<none>", "the first seal after a load: " + r.all());
	}

	// Two gaps, the longest named; the first seal is measured from the take start.
	{
		STake t;
		t.begin(SHeadOptions());
		t.t = 4 * kSecond;
		t.seal();
		t.run(2);
		t.t += 9 * kSecond + 500000;
		t.seal();
		t.finish();
		r = verify(write(d, L"two.srdm", t.bytes()));
		check(r.line("X16", VR_LISTED).find("2 seal gaps above 3.0 s, the longest 9.5 s at 00:00:06.0; ") == 0, "two gaps: " + r.all());
		check(r.report.find("Findings    0") != std::string::npos && r.report.find("Listed      1   X16 2 seal gaps") != std::string::npos,
			"two gaps in the report: " + r.report);
	}

	// A gap of exactly the limit is none; the limit comes from limits.txt.
	{
		STake t;
		t.begin(SHeadOptions());
		t.run(1);
		t.t += 3 * kSecond;
		t.seal();
		t.finish();
		r = verify(write(d, L"limit.srdm", t.bytes()));
		check(r.line("X16", VR_PASS) == "2 seals, at most 3.0 s apart outside loads and gaps", "3.0 s is no gap: " + r.all());
	}
	const std::wstring lim = folder(L"x16\\limits");
	write_text(lim, L"limits.txt", "x16_seal_gap_s 6\nx16_seal_gap_s bad\n");
	r = verify(d + L"\\gap.srdm", lim.c_str());
	check(r.line("X16", VR_PASS) != "<none>", "a limit of 6 s: " + r.all());
	write_text(lim, L"limits.txt", "x16_seal_gap_s 4.5\n");
	r = verify(d + L"\\gap.srdm", lim.c_str());
	check(r.line("X16", VR_LISTED).find("seal gap of 5.0 s at 00:00:03.0; ") == 0, "a limit of 4.5 s: " + r.all());
	write_text(lim, L"limits.txt", "x16_seal_gap_long_s 4.5\n");
	r = verify(d + L"\\gap.srdm", lim.c_str());
	check(r.line("X16", VR_FINDING) == "seal gap of 5.0 s at 00:00:03.0", "a long limit of 4.5 s: " + r.all());
}

// ---------------------------------------------------------------------------------------------
// X12
// ---------------------------------------------------------------------------------------------

struct SLine2	// two takes of one process, take 1 started in the frame take 0 ended
{
	STake t0, t1;
	explicit SLine2(bool close0 = true)
	{
		SHeadOptions o0;
		o0.qpc = 1000;
		t0.begin(o0);
		t0.run(2);
		uint8_t next[16];
		RandomBytes(next, 16);
		SHeadOptions o1;
		o1.qpc = 5000;
		if (close0) {
			t0.finish(3, next);
			o1.prev_value = t0.link();
		} else {
			memcpy(o1.prev_value.take_id, t0.p.take_id, 16);
		}
		t1.begin(o1, t0.p.process_id, 1, close0 ? next : 0);
		t1.run(2);
		t1.finish();
	}
};

static void test_x12()
{
	SRun r;
	{
		const std::wstring d = folder(L"x12_line");
		SLine2 l;
		write(d, L"t0.srdm", l.t0.bytes());
		const std::wstring p1 = write(d, L"t1.srdm", l.t1.bytes());
		r = verify(p1);
		same_report(r, report("consistent, closed", kDev, "not built in"), "take 1 behind take 0");
		check(r.line("X12", VR_PASS) == "links agree with 1 other files of its process", "X12 backward: " + r.all());
		r = verify(d + L"\\t0.srdm");
		check(r.line("X12", VR_PASS) == "links agree with 1 other files of its process", "X12 forward: " + r.all());

		// The same file through --links from another folder, and take 1 alone.
		const std::wstring alone = folder(L"x12_alone");
		const std::wstring a1 = write(alone, L"t1.srdm", l.t1.bytes());
		r = verify(a1);
		check(r.line("X12", VR_UNKNOWN) == "the take before (ordinal 0) is not among the files in the links folder",
			"take 1 alone: " + r.all());
		check(r.report.find("Unknown     1   X12 the take before (ordinal 0)") != std::string::npos, "unknown in the report");
		r = verify(a1, 0, d.c_str());
		check(r.line("X12", VR_PASS) == "links agree with 2 other files of its process", "X12 with --links (take 0 and the copy of "
			"take 1 in the other folder): " + r.all());
		r = verify(a1, 0, (g_root + L"\\no_such_folder").c_str());
		check(r.line("X12", VR_UNKNOWN) == "the links folder cannot be read", "a missing links folder: " + r.all());
	}
	{
		// The take before ended without END: tag 5 has a zero chain.
		const std::wstring d = folder(L"x12_open");
		SLine2 l(false);
		write(d, L"t0.srdm.part", l.t0.bytes());
		r = verify(write(d, L"t1.srdm", l.t1.bytes()));
		check(r.line("X12", VR_PASS) == "links agree with 1 other files of its process", "an unfinished take before: " + r.all());
	}
	{
		// The take before names a chain head that is not its own.
		const std::wstring d = folder(L"x12_chain");
		SLine2 l;
		SHeadOptions o;
		o.qpc = 5000;
		o.prev_value = l.t0.link();
		o.prev_value.chain.b[5] ^= 1;
		STake t;
		t.begin(o, l.t0.p.process_id, 1);
		t.run(1);
		t.finish();
		write(d, L"t0.srdm", l.t0.bytes());
		r = verify(write(d, L"t1.srdm", t.bytes()));
		check(r.line("X12", VR_FINDING) == "the take before, t0.srdm, ends with another chain head than this take names",
			"a wrong chain head: " + r.all());
		check(r.report.find("Findings    1   X12 the take before, t0.srdm") != std::string::npos, "finding in the report");
		// And seen from take 0: the next take names it with another chain head.
		r = verify(d + L"\\t0.srdm");
		check(r.line("X12", VR_FINDING) == "t1.srdm names this take before it, with another chain head", "seen forward: " + r.all());
	}
	{
		// Zero chain for a take before that is closed; a wrong ordinal; a later start; another process.
		const std::wstring d = folder(L"x12_wrong");
		SLine2 l;
		write(d, L"t0.srdm", l.t0.bytes());
		SHeadOptions o;
		o.qpc = 5000;
		memcpy(o.prev_value.take_id, l.t0.p.take_id, 16);
		STake t;
		t.begin(o, l.t0.p.process_id, 1);
		t.run(1);
		t.finish();
		r = verify(write(d, L"zero.srdm", t.bytes()));
		check(r.line("X12", VR_FINDING) == "names the take before, t0.srdm, as ended without END, but it is closed",
			"zero chain for a closed take: " + r.all());

		o.prev_value = l.t0.link();
		STake u;
		u.begin(o, l.t0.p.process_id, 2);
		u.run(1);
		u.finish();
		r = verify(write(d, L"ordinal.srdm", u.bytes()));
		check(r.line("X12", VR_FINDING) == "the take before, t0.srdm, has ordinal 0, not 1", "a wrong ordinal: " + r.all());

		o.qpc = 500;
		STake v;
		v.begin(o, l.t0.p.process_id, 1);
		v.run(1);
		v.finish();
		r = verify(write(d, L"early.srdm", v.bytes()));
		check(r.line("X12", VR_FINDING) == "the take before, t0.srdm, starts later than this take", "QPC not rising: " + r.all());

		o.qpc = 5000;
		STake w;
		w.begin(o, 0, 1);		// another process names t0
		w.run(1);
		w.finish();
		r = verify(write(d, L"foreign.srdm", w.bytes()));
		check(r.line("X12", VR_FINDING) == "the take before, t0.srdm, belongs to another process", "another process: " + r.all());
	}
	{
		// Ordinal and tag 5 without the other file.
		const std::wstring d = folder(L"x12_self");
		SHeadOptions o;
		STake a;
		a.begin(o, 0, 3);		// ordinal 3 with an all-zero tag 5
		a.run(1);
		a.finish();
		r = verify(write(d, L"noprev.srdm", a.bytes()));
		check(r.line("X12", VR_FINDING) == "take 3 of its process names no take before it", "no take before: " + r.all());
		o.prev = false;
		STake b;
		b.begin(o, 0, 2);
		b.run(1);
		b.finish();
		r = verify(write(d, L"notag.srdm", b.bytes()));
		check(r.line("X12", VR_FINDING) == "take 2 of its process names no take before it", "no tag 5: " + r.all());
		o.prev = true;
		RandomBytes(o.prev_value.take_id, 16);
		STake c;
		c.begin(o, 0, 0);
		c.run(1);
		c.finish();
		r = verify(write(d, L"first.srdm", c.bytes()));
		check(r.line("X12", VR_FINDING) == "the first take of its process names a take before it", "take 0 with a take before: "
			+ r.all());
	}
	{
		// Two takes with one ordinal in one process.
		const std::wstring d = folder(L"x12_twice");
		uint8_t process[16];
		RandomBytes(process, 16);
		STake a, b;
		a.begin(SHeadOptions(), process, 0);
		a.run(1);
		a.finish();
		b.begin(SHeadOptions(), process, 0);
		b.run(1);
		b.finish();
		write(d, L"b.srdm", b.bytes());
		r = verify(write(d, L"a.srdm", a.bytes()));
		check(r.line("X12", VR_FINDING) == "b.srdm is take 0 of this process too, with another take id", "two takes 0: " + r.all());
	}
	{
		// END names a next take that names another take before it.
		const std::wstring d = folder(L"x12_next");
		SLine2 l;
		write(d, L"t0.srdm", l.t0.bytes());
		// Take 1 with the take id END names, but a random take before.
		SHeadOptions o;
		o.qpc = 5000;
		RandomBytes(o.prev_value.take_id, 16);
		STake t;
		t.begin(o, l.t0.p.process_id, 1, l.t1.p.take_id);
		t.run(1);
		t.finish();
		write(d, L"t1.srdm", t.bytes());
		r = verify(d + L"\\t0.srdm");
		check(r.line("X12", VR_FINDING) == "END names t1.srdm as the next take, but it does not name this take before it",
			"END's next take: " + r.all());
	}
}

static void test_snapshots()
{
	const std::wstring d = folder(L"snap");
	STake base;
	base.begin(SHeadOptions());
	STake live = base;
	live.run(2);
	const Bytes snap = live.snapshot();
	live.run(2);
	live.finish();
	const std::wstring s = write(d, L"snap.srdm", snap);
	const std::wstring o = write(d, L"orig.srdm", live.bytes());
	SRun r = verify(s);
	same_report(r, report("consistent, closed", kDev, "not built in", "0", "1   X12 snapshot of a running take; prefix of orig.srdm"),
		"a snapshot beside its original");
	r = verify(o);
	same_report(r, report("consistent, closed", kDev, "not built in", "0", "1   X12 snap.srdm is a snapshot of this take, up to seal 1"),
		"the original beside its snapshot");

	// A copy of the original is no news; a file that claims the take id with other content is.
	write(d, L"copy.srdm", live.bytes());
	r = verify(o);
	check(r.line("X12", VR_LISTED) != "<none>" && r.line("X12", VR_FINDING) == "<none>", "a copy: " + r.all());

	// A snapshot beside a cut copy of its original that holds fewer seals: no prefix to report, the two agree.
	{
		const std::wstring c = folder(L"snap_cut");
		const Bytes all = live.bytes();
		const Bytes cut(all.begin(), all.begin() + live.offset(3));	// HEAD, FRAME, SEAL 0
		const std::wstring sc = write(c, L"snap.srdm", snap);
		write(c, L"orig.srdm.part", cut);
		r = verify(sc);
		check(r.line("X12", VR_LISTED) == "<none>" && r.line("X12", VR_PASS) == "links agree with 1 other files of its process",
			"a snapshot beside a shorter copy: " + r.all());
	}

	// The take before exists as a snapshot too, and the snapshot comes first in the folder: the full file is the one compared.
	{
		const std::wstring c = folder(L"snap_before");
		STake t0;
		SHeadOptions o0;
		o0.qpc = 1000;
		t0.begin(o0);
		t0.run(2);
		const Bytes early = t0.snapshot();
		t0.run(1);
		t0.finish(1);
		SHeadOptions o1;
		o1.qpc = 5000;
		o1.prev_value = t0.link();
		STake t1;
		t1.begin(o1, t0.p.process_id, 1);
		t1.run(1);
		t1.finish();
		write(c, L"a_snapshot.srdm", early);
		write(c, L"t0.srdm", t0.bytes());
		r = verify(write(c, L"t1.srdm", t1.bytes()));
		check(r.line("X12", VR_PASS) == "links agree with 1 other files of its process", "the take before and its snapshot: "
			+ r.all());
	}

	const std::wstring e = folder(L"snap_forged");
	STake other = base;		// same prologue and key 0, other groups
	SEvtTimeFactor tf = { 2.0f };
	other.record(EVT_TIMEFACTOR, tf);
	other.run(2);
	other.finish();
	write(e, L"orig.srdm", live.bytes());
	r = verify(write(e, L"forged.srdm", other.bytes()));
	check(r.line("X12", VR_FINDING) == "orig.srdm has the same take id and differs at seal 0", "a forged take with the same id: "
		+ r.all());

	// A file with this take id from another process that has no seal yet: no seal differs, the process does (review
	// m0-w3-r1, 11).
	{
		const std::wstring c = folder(L"snap_other_process");
		STake t;
		uint8_t process[16];
		memcpy(process, live.p.process_id, 16);
		process[0] ^= 1;
		t.begin(SHeadOptions(), process, live.p.ordinal, live.p.take_id);
		t.run(1);
		t.finish();
		const Bytes all = t.bytes();
		write(c, L"other.srdm.part", Bytes(all.begin(), all.begin() + t.offset(1)));
		r = verify(write(c, L"orig.srdm", live.bytes()));
		check(r.line("X12", VR_FINDING) == "other.srdm.part has the same take id, but another process or ordinal",
			"same take id, other process, no seal: " + r.all());
	}
}

// ---------------------------------------------------------------------------------------------
// Policy reader and the banned words in the tool's files
// ---------------------------------------------------------------------------------------------

static void test_policy()
{
	int64_t v = 0;
	check(PolicyMicro("3", v) && v == 3000000, "3");
	check(PolicyMicro("0.3", v) && v == 300000, "0.3");
	check(PolicyMicro("-12.000001", v) && v == -12000001, "-12.000001");
	check(PolicyMicro("+7", v) && v == 7000000, "+7");
	check(!PolicyMicro("0.0000001", v), "seven decimals");
	check(!PolicyMicro("1e3", v) && !PolicyMicro("", v) && !PolicyMicro(".5", v) && !PolicyMicro("5.", v), "malformed numbers");
	check(!PolicyMicro("99999999999999", v), "too large");

	const std::wstring d = folder(L"policy");
	const SPrivateKey k = new_key();
	const std::string key = hex(k.pub.xy, 64);
	write_text(d, L"builds.txt", "root " + key + "\nroot 00\nrelease  a  b\t\"c\"  " + key + "\nrelease \"q\" " + key
		+ " revoked\nrelease " + key + "\nnonsense\n" + std::string(2000, 'x') + "\n");
	write_text(d, L"cvars.txt", "# the watch list\n  # indented\nph_frequency 100 50\nalone\n");
	write_text(d, L"modules.txt", "d3d9.dll\nx.dll " + hex(k.d, 32) + "\ny.dll zz\n");
	write_text(d, L"limits.txt", "a 1\na 2\nb x\n");
	const std::string archives = hex(k.d, 32);
	write_text(d, L"files_one.txt", "archives " + archives + "\n1 " + hex(k.d, 32) + " 120 config\\system file.ltx\n9 xx 1 x\n");
	write_text(d, L"files_two.txt", "# not first\narchives zz\n");
	CPolicy p;
	check(p.Load(d.c_str()), "policy loads");
	check(p.Roots() == 1 && p.Releases() == 2, "roots and releases: " + num(p.Roots()) + " " + num(p.Releases()));
	if (p.Releases() == 2) {
		check(std::string(p.Release(0).name) == "a  b \"c\"" && !p.Release(0).revoked, std::string("name with blanks: [")
			+ p.Release(0).name + "]");
		check(std::string(p.Release(1).name) == "q" && p.Release(1).revoked, "quoted and revoked");
	}
	check(p.Cvars() == 1 && p.Cvar(0).values == 2 && std::string(p.Cvar(0).value[1]) == "50", "cvars");
	check(p.Modules() == 2 && !p.Module(0).has_hash && p.Module(1).has_hash, "modules");
	check(p.LimitMicro("a", 0) == 2000000 && p.LimitMicro("b", 5) == 5 && p.LimitMicro("c", 7) == 7, "limits");
	check(p.BadLines() == 7, "bad lines counted: " + num(p.BadLines()));
	CPolicyFileList list;
	SSha256 h;
	memcpy(h.b, k.d, 32);
	check(p.FindFileList(h, list) && list.Count() == 1 && list.BadLines() == 1, "a file list by its archives line");
	if (list.Count() == 1)
		check(list.At(0).cls == 1 && list.At(0).size == 120 && std::string(list.At(0).name) == "config\\system file.ltx",
			"file entry");
	h.b[0] ^= 1;
	check(!p.FindFileList(h, list), "no list for other archives");

	CPolicy none;
	check(none.Load(0) && none.Releases() == 0 && none.LimitMicro("x", 9) == 9, "no policy folder");
	CPolicy missing;
	check(missing.Load((d + L"\\nothing").c_str()) && missing.Roots() == 0, "a missing policy folder");

	// A folder of 200 to 259 characters is read (review m0-w3-r1, 10).
	std::wstring longer = d + L"\\";
	longer += std::wstring(240 - longer.size(), L'p');
	check(CreateDirectoryW(longer.c_str(), 0) || GetLastError() == ERROR_ALREADY_EXISTS, "a long folder");
	write_text(longer, L"builds.txt", "root " + key + "\n");
	CPolicy deep;
	check(deep.Load(longer.c_str()) && deep.Roots() == 1, "a policy folder of 240 characters");
}

static void scan_banned(const std::wstring& dir, int& files)
{
	WIN32_FIND_DATAW fd;
	const HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return;
	do {
		const std::wstring name = fd.cFileName;
		if (name == L"." || name == L"..") continue;
		const std::wstring path = dir + L"\\" + name;
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
			scan_banned(path, files);
			continue;
		}
		FILE* f = 0;
		if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) continue;
		std::string text;
		char buf[4096];
		size_t n;
		while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
		fclose(f);
		++files;
		std::string ascii;
		for (wchar_t c : name) ascii += c < 128 ? char(c) : '?';
		check(!has_banned(text), "a banned word in tools/srm_demo_verify/.../" + ascii);
	} while (FindNextFileW(h, &fd));
	FindClose(h);
}

static void test_banned_in_tool()
{
	// From the test program upwards to the folder that holds tools\srm_demo_verify.
	wchar_t exe[MAX_PATH];
	GetModuleFileNameW(0, exe, MAX_PATH);
	std::wstring dir = exe;
	for (int up = 0; up < 8; ++up) {
		const size_t slash = dir.find_last_of(L"\\/");
		if (slash == std::wstring::npos) break;
		dir.resize(slash);
		const std::wstring tool = dir + L"\\tools\\srm_demo_verify";
		if (GetFileAttributesW(tool.c_str()) != INVALID_FILE_ATTRIBUTES) {
			int files = 0;
			scan_banned(tool, files);
			check(files >= 14, "the tool's files were read: " + num(files));
			return;
		}
	}
	check(false, "tools\\srm_demo_verify not found above the test program");
}

static void remove_tree(const std::wstring& dir)
{
	WIN32_FIND_DATAW fd;
	const HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE) {
		do {
			const std::wstring name = fd.cFileName;
			if (name == L"." || name == L"..") continue;
			const std::wstring path = dir + L"\\" + name;
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(path);
			else DeleteFileW(path.c_str());
		} while (FindNextFileW(h, &fd));
		FindClose(h);
	}
	RemoveDirectoryW(dir.c_str());
}

int wmain(int argc, wchar_t** argv)
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	wchar_t tmp[MAX_PATH];
	GetTempPathW(MAX_PATH, tmp);
	g_root = std::wstring(tmp) + L"srm_verify_test_" + std::to_wstring(GetCurrentProcessId());
	const bool keep = argc == 3 && wcscmp(argv[1], L"--keep") == 0;
	if (keep) g_root = argv[2];
	CreateDirectoryW(g_root.c_str(), 0);

	test_policy();
	test_file_line();
	test_sealed();
	test_unreadable();
	test_signatures();
	test_tas_line();
	test_x16();
	test_x12();
	test_snapshots();
	test_banned_in_tool();

	if (!keep) remove_tree(g_root);
	printf("%d checks, %d failed\n%s\n", g_checks, g_failed, g_failed ? "FAILED" : "all ok");
	return g_failed ? 1 : 0;
}
