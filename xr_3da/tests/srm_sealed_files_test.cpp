// Standalone unit test of srm_demo/format/SrmSealedFiles (not part of any vcxproj). From Git Bash at the root of the
// repository, plain and with the arithmetic of the game:
//
//   D=../srm_demo; F="$D/format/SrmSealedFiles.cpp $D/format/SrmCodec.cpp $D/rec/SrmArchive.cpp $D/crypto/SrmSha256.cpp $D/crypto/SrmCryptoCng.cpp"
//   F="$F $D/crypto/SrmSeal.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_sealed_files_test /O2 $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//
// Every body there and back, cut at every length, with every byte changed, and random bytes. Decoded pointers must stay in the
// input: the input lies at the end of a block of memory of exactly its size.
#include "srm_demo/format/SrmSealedFiles.h"
#include "srm_demo/format/SrmSealed.h"

#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <functional>
#include <string>
#include <vector>

using namespace srmd;
typedef std::vector<uint8_t> Bytes;

static int g_fail = 0, g_checks = 0;
static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_fail < 60) printf("FAIL: %s\n", what.c_str());
	return ok;
}
static void eq(uint64_t got, uint64_t want, const std::string& what)
{
	check(got == want, what + ": " + std::to_string(got) + ", expected " + std::to_string(want));
}
static uint32_t g_seed = 12345;
static uint32_t rnd() { g_seed = g_seed * 1664525u + 1013904223u; return g_seed >> 8; }
static SSha256 hash_of(const char* s) { return Sha256(s, strlen(s)); }
static bool same(const SSha256& a, const SSha256& b) { return !memcmp(a.b, b.b, 32); }

// Reads every byte that a decoded body points at. 'in' is the whole input.
static bool inside(const Bytes& in, const void* p, size_t n)
{
	const uint8_t* const q = (const uint8_t*)p;
	return !n || (q >= in.data() && q + n <= in.data() + in.size());
}

template <class T> static bool points(const Bytes&, const T&) { return true; }
static bool points(const Bytes& in, const SSealedTable& v) { return v.flags & STF_LEFT_OUT ? !v.bytes : inside(in, v.bytes, v.size); }
static bool points(const Bytes& in, const SSealedExtents& v)
{
	return v.count && v.count <= kSealedMaxExtents && inside(in, v.bad, 5 * (size_t)v.bad_count) && inside(in, v.digests, 8 * (size_t)v.count);
}
static bool points(const Bytes& in, const SSealedLoose& v) { return v.name_n <= kSealedMaxName && inside(in, v.name, v.name_n); }
static bool points(const Bytes& in, const SSealedLooseText& v)
{
	return v.name_n <= kSealedMaxName && inside(in, v.name, v.name_n) && inside(in, v.text, v.text_n);
}

template <class T> static void hostile(const char* what, const Bytes& good)
{
	const T zero = T();
	for (size_t n = 0; n < good.size(); ++n)
	{
		const Bytes cut(good.begin(), good.begin() + n);
		T v;
		memset(&v, 0xCC, sizeof(v));
		check(!Decode(cut.data(), cut.size(), v), std::string(what) + " cut at " + std::to_string(n));
		check(!memcmp(&v, &zero, sizeof(v)), std::string(what) + ": zero after a failure");
		if (n > 200 && n + 200 < good.size()) n += 97;
	}
	Bytes longer = good;
	longer.push_back(7);
	T v;
	check(Decode(longer.data(), longer.size(), v), std::string(what) + ": a later version is longer");
	for (int i = 0; i < 20000; ++i)
	{
		Bytes b = good;
		if (i & 1)
			for (uint8_t& c : b) c = uint8_t(rnd());
		else
			for (uint32_t k = rnd() % 4 + 1; k; --k) b[rnd() % (b.size() < 64 ? b.size() : 64)] = uint8_t(rnd() % 3 ? rnd() : 0xFF);
		if (Decode(b.data(), b.size(), v)) check(points(b, v), std::string(what) + ": points outside");
	}
}

template <class T> static Bytes body(const char* what, const T& v, size_t want, size_t cap = 1 << 16)
{
	Bytes b(cap);
	const size_t n = Encode(v, b.data(), b.size());
	eq(n, want, std::string(what) + ": size");
	b.resize(n);
	Bytes small(n ? n - 1 : 0);
	check(!Encode(v, small.data(), small.size()), std::string(what) + ": no room");
	return b;
}

static void bodies()
{
	SSealedTable t = { 3, STF_COMPRESSED, 5, (const uint8_t*)"table" }, t2;
	Bytes b = body("TABLE", t, kSealedTableHead + 5);
	check(Decode(b.data(), b.size(), t2) && t2.archive == 3 && t2.flags == STF_COMPRESSED && t2.size == 5 && !memcmp(t2.bytes, "table", 5), "TABLE");
	hostile<SSealedTable>("TABLE", b);
	t.flags = STF_LEFT_OUT;
	t.size = kSealedMaxTable + 1;
	b = body("TABLE left out", t, kSealedTableHead);
	check(Decode(b.data(), b.size(), t2) && !t2.bytes && t2.size == t.size, "TABLE left out");
	t.flags = 0;
	b.resize(100);
	check(!Encode(t, b.data(), b.size()), "TABLE too large");

	uint8_t digests[8 * 300];
	for (size_t i = 0; i < sizeof(digests); ++i) digests[i] = uint8_t(rnd());
	SExtentBad bad[2] = { { 4, EXT_OUTSIDE }, { 299, EXT_TOO_LARGE } };
	b.resize(kSealedExtentsMax);
	size_t n = Encode(2, 4096, 300, bad, 2, digests, b.data(), b.size());
	eq(n, kSealedExtentsHead + 10 + 2400, "EXTENTS: size");
	b.resize(n);
	SSealedExtents e;
	check(Decode(b.data(), b.size(), e) && e.archive == 2 && e.first == 4096 && e.count == 300 && e.bad_count == 2, "EXTENTS");
	check(e.Bad(0).at == 4 && e.Bad(0).status == EXT_OUTSIDE && e.Bad(1).at == 299 && !memcmp(e.Digest(17), digests + 136, 8), "EXTENTS: parts");
	hostile<SSealedExtents>("EXTENTS", b);
	uint8_t out[4000];
	bad[1].at = 4;
	check(!Encode(2, 0, 300, bad, 2, digests, out, sizeof(out)), "EXTENTS: not rising");
	bad[1].at = 300;
	check(!Encode(2, 0, 300, bad, 2, digests, out, sizeof(out)), "EXTENTS: behind the end");
	check(!Encode(2, 0, 0, nullptr, 0, digests, out, sizeof(out)), "EXTENTS: none");

	const SSealedArchive a = { 7, ARC_OK, 5000000000ull, hash_of("root"), 20, 3, 133000000000000000ull, 1234, 77, SRF_LOCKED };
	SSealedArchive a2;
	b = body("ARCHIVE", a, kSealedArchiveSize);
	check(Decode(b.data(), b.size(), a2) && a2.archive == 7 && a2.size == a.size && same(a2.root, a.root) && a2.extents == 20 && a2.unreadable == 3 &&
		a2.hashed_at == a.hashed_at && a2.ms == 1234 && a2.rows == 77 && a2.flags == SRF_LOCKED, "ARCHIVE");
	hostile<SSealedArchive>("ARCHIVE", b);

	const SSealedLoose l = { LOS_OK, LOF_TEXT | LOF_HIDES, 3, 77, hash_of("loose"), 134000000000000000ull, "gamedata\\scripts\\a.script", 25 };
	SSealedLoose l2;
	b = body("LOOSE", l, 53 + 25);
	check(Decode(b.data(), b.size(), l2) && l2.flags == l.flags && l2.cls == 3 && l2.size == 77 && same(l2.hash, l.hash) && l2.hashed_at == l.hashed_at && l2.name_n == 25 &&
		!memcmp(l2.name, l.name, 25), "LOOSE");
	hostile<SSealedLoose>("LOOSE", b);

	const SSealedLooseText x = { "a.ltx", 5, "[a]\r\nb = 1\r\n", 12, 3 };
	SSealedLooseText x2;
	b = body("LOOSETEXT", x, kSealedLooseTextHead + 5 + 12);
	check(Decode(b.data(), b.size(), x2) && x2.text_n == 12 && !memcmp(x2.text, x.text, 12) && x2.name_n == 5 && x2.changed == 3, "LOOSETEXT");
	hostile<SSealedLooseText>("LOOSETEXT", b);

	const SSealedProbe p = { 9, 1, 3ull << 20, kProbeBlock, hash_of("probe"), SRF_LOCKED };
	SSealedProbe p2;
	b = body("PROBE", p, kSealedProbeSize);
	check(Decode(b.data(), b.size(), p2) && p2.number == 9 && p2.archive == 1 && p2.offset == p.offset && p2.size == p.size && same(p2.hash, p.hash) && p2.flags == SRF_LOCKED, "PROBE");
	hostile<SSealedProbe>("PROBE", b);

	const SSealedScan s = { SCAN_RUNS, 1, SCW_ENCODER | SCW_DISK, 1, 77777, 2, 11, 300, 20642, 6000000000ull, 7000000000ull, 5, 6, 8, 9, 10 };
	SSealedScan s2;
	b = body("SCAN", s, kSealedScanSize);
	check(Decode(b.data(), b.size(), s2) && s2.state == SCAN_RUNS && s2.slowed == 1 && s2.waits == (SCW_ENCODER | SCW_DISK) && s2.trickles == 1 && s2.steps == 77777 && s2.archives_done == 2 && s2.archives == 11 && s2.extents_done == 300 &&
		s2.extents == 20642 && s2.bytes_done == s.bytes_done && s2.bytes == s.bytes && s2.loose_done == 5 && s2.loose == 6 && s2.waiting == 8 && s2.looked == 9 && s2.queued == 10, "SCAN");
	hostile<SSealedScan>("SCAN", b);
}

static void probe_places()
{
	const uint64_t mb = kProbeBlock, sizes[4] = { 2 * mb, 0, mb + 1, 3 };
	uint32_t archive, size;
	uint64_t offset;
	const struct { uint32_t archive; uint64_t offset; uint32_t size; } want[5] = { { 0, 0, kProbeBlock }, { 0, mb, kProbeBlock }, { 2, 0, kProbeBlock },
		{ 2, mb, 1 }, { 3, 0, 3 } };
	for (uint64_t i = 0; i < 15; ++i)
		check(ProbePlace(i, sizes, 4, archive, offset, size) && archive == want[i % 5].archive && offset == want[i % 5].offset && size == want[i % 5].size,
			"place of block " + std::to_string(i));
	check(ProbePlace(~0ull, sizes, 4, archive, offset, size), "the largest value");
	check(!ProbePlace(5, sizes + 1, 1, archive, offset, size) && !ProbePlace(5, sizes, 0, archive, offset, size), "no bytes");
}

static void lines()
{
	SMountHead h = SMountHead();
	h.now = ~0ull;
	h.process_start = 5;
	h.config_known = true;
	h.config = hash_of("fsgame");
	h.archives = 1; h.aliases = 2; h.loose = 3; h.other = 4; h.looked_at = 0xFFFFFFFFu;
	h.looked_from = 21; h.part = 22; h.more = true; h.missing = 23; h.folder_known = h.folder_same = true; h.usn_known = true; h.usn = 24;
	h.mount = 25; h.rest = 26; h.rest_known = true; h.rest_hash = hash_of("rest");
	SMountArchive a = SMountArchive();
	a.index = 1; a.name = "gamedata\t.db0"; a.name_n = 13; a.size = 680148109; a.table_known = true; a.table = hash_of("t"); a.writer_at_mount = true;
	a.disk.known = true; a.disk.written = 10; a.disk.changed = 11; a.same_known = true; a.same = true;
	a.disk.usn_known = true; a.disk.usn = 25; a.noticed = 26;
	SMountAlias s = { "$game_data$", "gamedata\\", 11, 9, 3 };
	SMountLoose l = SMountLoose();
	l.name = "x\ny"; l.name_n = 3; l.cls = 1; l.size = 9; l.mtime = 12; l.disk.known = true; l.disk.size = 13; l.disk.written = 14; l.disk.changed = 15;
	l.disk.usn_known = true; l.disk.usn = 16; l.disk.folders_known = true; l.disk.folders = 17; l.disk.elsewhere_known = true; l.disk.elsewhere = true;
	l.disk.first_known = l.disk.writer_known = l.disk.writer = l.used = true;
	CMountLines out;
	AddLine(out, h);
	AddLine(out, a);
	AddLine(out, s);
	AddLine(out, l);
	out.Field("later"); out.Number(1); out.End();
	h.config_known = false; h.kind = MNT_END; h.folder_known = h.usn_known = h.rest_known = false; h.rest = 0; h.behind = true;
	a.table_known = false; a.disk = SDiskFacts(); a.same_known = false;
	l.disk = SDiskFacts();
	l.used = false;
	AddLine(out, h);
	AddLine(out, a);
	AddLine(out, l);
	h.kind = MNT_LATER;
	AddLine(out, h);
	check(out.Ok(), "lines");
	const std::string text(out.Text(), out.Size());
	check(text.find("loose\tx?y\t1\t9\t12\t13\t14\t15\t16\t17\t1\t0\t1\t1\n") != std::string::npos, "a line as text");

	CMountReader r(text.data(), text.size());
	SMountLine v;
	check(r.Next(v) && v.kind == ML_HEAD && v.head.kind == MNT_START && v.head.now == ~0ull && v.head.process_start == 5 && v.head.config_known && same(v.head.config, h.config)
		&& v.head.archives == 1 && v.head.aliases == 2 && v.head.loose == 3 && v.head.other == 4 && v.head.looked_at == 0xFFFFFFFFu && v.head.looked_from == 21 && v.head.part == 22 && v.head.more && v.head.missing == 23 && v.head.folder_known &&
		v.head.folder_same && v.head.usn_known && v.head.usn == 24 && !v.head.behind && v.head.mount == 25 && v.head.rest == 26 && v.head.rest_known && same(v.head.rest_hash, h.rest_hash), "mount start");
	check(r.Next(v) && v.kind == ML_ARCHIVE && v.archive.index == 1 && std::string(v.archive.name, v.archive.name_n) == "gamedata?.db0" && v.archive.size == a.size
		&& v.archive.table_known && same(v.archive.table, a.table) && v.archive.writer_at_mount && v.archive.disk.known && v.archive.disk.written == 10 &&
		v.archive.disk.changed == 11 && v.archive.same_known && v.archive.same && v.archive.disk.usn_known && v.archive.disk.usn == 25 && v.archive.noticed == 26, "archive");
	check(r.Next(v) && v.kind == ML_ALIAS && v.alias.flags == 3 && std::string(v.alias.path, v.alias.path_n) == "gamedata\\", "alias");
	check(r.Next(v) && v.kind == ML_LOOSE && v.loose.cls == 1 && v.loose.size == 9 && v.loose.mtime == 12 && v.loose.disk.size == 13 && v.loose.disk.written == 14
		&& v.loose.disk.changed == 15 && v.loose.disk.usn == 16 && v.loose.disk.folders == 17 && v.loose.disk.elsewhere && v.loose.disk.first_known &&
		!v.loose.disk.first && v.loose.disk.writer_known && v.loose.disk.writer, "loose");
	check(r.Next(v) && v.kind == ML_UNKNOWN, "a later kind of line");
	check(r.Next(v) && v.head.kind == MNT_END && !v.head.config_known && !v.head.folder_known && !v.head.usn_known && v.head.behind && !v.head.rest && !v.head.rest_known, "mount end");
	check(r.Next(v) && !v.archive.table_known && !v.archive.disk.known && !v.archive.same_known, "unknown values of an archive");
	check(r.Next(v) && !v.loose.disk.known && !v.loose.disk.usn_known && !v.loose.disk.folders_known && !v.loose.disk.elsewhere_known && !v.loose.disk.first_known && !v.loose.disk.writer_known,
		"unknown values of a loose file");
	check(r.Next(v) && v.head.kind == MNT_LATER, "mount later");
	check(!r.Next(v) && !r.Bad(), "the end");

	CLooseRest rest;
	rest.Add("a\\b", 3, 0x01020304u, 5);
	rest.Add("c", 1, 6, 0xFFFFFFFFu);
	check(same(rest.Final(), Sha256("a\\b\0\4\3\2\1\5\0\0\0c\0\6\0\0\0\xFF\xFF\xFF\xFF", 22)), "the hash of the files without lines");

	const char* const wrong[] = { "loose\ta\t1\t2\n", "loose\ta\t256\t1\t1\t1\t1\t1\n", "loose\ta\t1\t4294967296\t1\t1\t1\t1\n", "loose\ta\t\t1\t1\t1\t1\t1\n",
		"loose\ta\t1\t1\t1\t-\t1\t1\n", "mount\tmiddle\t1\t1\t-\t1\t1\t1\t1\t1\n", "mount\tend\t18446744073709551616\t1\t-\t1\t1\t1\t1\t1\n",
		"mount\tend\t1\t1\tabc\t1\t1\t1\t1\t1\n", "alias\ta\tx\tb\n", "archive" };
	for (const char* w : wrong)
	{
		CMountReader q(w, strlen(w));
		check(!q.Next(v) && q.Bad() && v.kind == ML_UNKNOWN, std::string("wrong line ") + w);
	}
	for (int i = 0; i < 40000; ++i)
	{
		Bytes b(text.begin(), text.end());
		for (uint32_t k = rnd() % 6; k; --k) b[rnd() % b.size()] = uint8_t("\t\n-09af\xFF"[rnd() % 8]);
		b.resize(rnd() % (b.size() + 1));
		CMountReader q((const char*)b.data(), b.size());
		int n = 0;
		while (q.Next(v))
		{
			++n;
			if (v.kind == ML_ARCHIVE) check(inside(b, v.archive.name, v.archive.name_n), "archive name outside");
			if (v.kind == ML_ALIAS) check(inside(b, v.alias.name, v.alias.name_n) && inside(b, v.alias.path, v.alias.path_n), "alias outside");
			if (v.kind == ML_LOOSE) check(inside(b, v.loose.name, v.loose.name_n), "loose name outside");
		}
		check(n < 2000, "it ends");
	}
}

static void add_row(Bytes& t, const std::string& name, uint32_t ptr, uint32_t stored, uint32_t real)
{
	const uint32_t n = 16 + (uint32_t)name.size(), head[3] = { real, stored, 0 };
	t.push_back(uint8_t(n));
	t.push_back(uint8_t(n >> 8));
	t.insert(t.end(), (const uint8_t*)head, (const uint8_t*)head + 12);
	t.insert(t.end(), name.begin(), name.end());
	t.insert(t.end(), (const uint8_t*)&ptr, (const uint8_t*)&ptr + 4);
}

// Rows that the multiplications and shifts of a common hash function put into one slot.
static uint32_t inverse(uint32_t a) { uint32_t x = a; for (int i = 0; i < 5; ++i) x *= 2 - a * x; return x; }
static void colliding()
{
	Bytes t;
	const uint32_t inv = inverse(0xC2B2AE3Du), n = 220000;
	for (uint32_t i = 0; i < n; ++i)
	{
		const uint32_t ptr = 8 + i;
		uint32_t h = ptr * 0x9E3779B1u;
		h = (h ^ (h >> 15) ^ 1) * 0x85EBCA77u;
		add_row(t, "", ptr, 1, (12345u * inv) ^ (h ^ (h >> 13)));
	}
	CExtentTable x;
	const clock_t start = clock();
	check(x.Read(t.data(), t.size(), false) && x.Count() == n, "colliding rows");
	const double seconds = double(clock() - start) / CLOCKS_PER_SEC;
	printf("a table of %u colliding rows: %.2f s\n", n, seconds);
	check(seconds < 3, "colliding rows");
}

static void extents()
{
	Bytes t;
	add_row(t, "config\\", 0, 0, 0);
	add_row(t, "a", 8, 10, 10);
	add_row(t, "b", 18, 10, 20);
	add_row(t, "c", 8, 10, 10);		// the place of a
	add_row(t, "d", 8, 10, 11);		// the same place, but unpacked in another way
	add_row(t, "e", 12, 10, 10);	// into two others
	add_row(t, "f", 0, 0, 5);
	CExtentTable x;
	check(x.Read(t.data(), t.size(), false), "a table");
	eq(x.Rows(), 7, "rows");
	eq(x.Count(), 5, "extents");
	const uint32_t of[7] = { kNoExtent, 0, 1, 0, 2, 3, 4 };
	for (uint32_t i = 0; i < 7; ++i) eq(x.ExtentOf(i), of[i], "extent of row " + std::to_string(i));
	check(x.At(1).ptr == 18 && x.At(1).stored == 10 && x.At(1).real == 20 && x.Row(2).name[0] == 'b', "an extent");
	check(!x.Damaged(), "a good table is not damaged");
	check(x.Read(t.data(), t.size() - 1, false) && x.Damaged() && x.Rows() == 6 && x.Count() == 4 && x.ExtentOf(3) == 0, "a table that is cut in its last row");
	check(!x.Read(t.data(), 5, false) && !x.Rows() && !x.Count(), "a table without a whole row");
	check(!x.Read(t.data(), 0, false), "no table");
	check(!x.Read(t.data(), t.size(), true), "not compressed");

	// What the engine reads over: a name that is too long for its buffer, and what stands behind a zero in a name.
	for (size_t length : { 260, 300, 1008, 5000 })
	{
		Bytes odd;
		add_row(odd, "a", 8, 10, 10);
		add_row(odd, std::string(length, 'n'), 18, 10, 10);
		add_row(odd, std::string("b\0more", 6), 28, 10, 10);
		const std::string what = "a name of " + std::to_string(length);
		check(x.Read(odd.data(), odd.size(), false) && x.Damaged() && x.Rows() == 3 && x.Count() == 3, what + ": the rows behind it");
		check(x.Rows() == 3 && x.At(2).ptr == 28 && x.Row(1).name_n == length && x.Row(2).name_n == 1 && x.Row(2).name[0] == 'b', what + ": the names");
	}
	Bytes zero;
	add_row(zero, std::string("b\0more", 6), 28, 10, 10);
	check(x.Read(zero.data(), zero.size(), false) && !x.Damaged() && x.Row(0).name_n == 1, "a zero in a name is its end");
	zero.insert(zero.end(), 2 + 15, 0);
	zero[zero.size() - 17] = 15;
	check(x.Read(zero.data(), zero.size(), false) && x.Damaged() && x.Rows() == 1, "a row of less than 16 bytes is the end");

	Bytes many;
	for (uint32_t i = 0; i < 50000; ++i) add_row(many, "n", i % 30000, 1, 1);
	check(x.Read(many.data(), many.size(), false) && x.Rows() == 50000 && x.Count() == 30000 && x.ExtentOf(30001) == 1, "many rows");
	// The largest tables, in several orders: equal places, falling, rising, and in turn from both ends.
	for (int kind = 0; kind < 4; ++kind)
	{
		many.clear();
		const uint32_t n = 233000;
		for (uint32_t i = 0; i < n; ++i)
			add_row(many, "", kind == 0 ? 8 : kind == 1 ? n - i : kind == 2 ? i : i & 1 ? i : n * 2 - i, 1, kind == 0 ? i ^ 0x5A5A : 1);
		const clock_t start = clock();
		check(x.Read(many.data(), many.size(), false) && x.Rows() == n && x.Count() == n, "a large table " + std::to_string(kind));
		const double seconds = double(clock() - start) / CLOCKS_PER_SEC;
		printf("a table of %u rows, kind %d: %.2f s\n", n, kind, seconds);
		check(seconds < 3, "a large table takes " + std::to_string(seconds) + " s");
	}
	colliding();
	for (int i = 0; i < 3000; ++i)
	{
		Bytes b = t;
		for (uint32_t k = rnd() % 5 + 1; k; --k) b[rnd() % b.size()] = uint8_t(rnd());
		if (x.Read(b.data(), b.size(), (i & 1) != 0))
			for (uint32_t k = 0; k < x.Rows(); ++k) check(x.ExtentOf(k) == kNoExtent || x.ExtentOf(k) < x.Count(), "extent index");
	}

	// The formula of the root, by hand.
	Bytes m;
	const char head[] = "srdm-v1/archive";
	m.insert(m.end(), head, head + 15);
	const uint64_t size = 0x0102030405ull;
	const uint32_t n = 2;
	const SSha256 table = hash_of("table"), d0 = hash_of("0"), d1 = hash_of("1");
	m.insert(m.end(), (const uint8_t*)&size, (const uint8_t*)&size + 8);
	m.insert(m.end(), table.b, table.b + 32);
	m.insert(m.end(), (const uint8_t*)&n, (const uint8_t*)&n + 4);
	m.insert(m.end(), d0.b, d0.b + 32);
	m.insert(m.end(), d1.b, d1.b + 32);
	CArchiveRoot root;
	root.Begin(size, table, 2);
	root.Add(d0);
	root.Add(d1);
	check(same(root.Final(), Sha256(m.data(), m.size())), "the root of an archive");
}

int main()
{
#ifdef SRM_TEST_X87_24
	unsigned control;
	_controlfp_s(&control, _PC_24, _MCW_PC);
#endif
	bodies();
	probe_places();
	lines();
	extents();
	printf("%d checks, %d failed\n", g_checks, g_fail);
	return g_fail ? 1 : 0;
}
