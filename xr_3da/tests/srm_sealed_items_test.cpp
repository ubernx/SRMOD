// Standalone unit test of srm_demo/format/SrmSealedItems (not part of any vcxproj). From Git Bash at the root of the
// repository, plain and with the arithmetic of the game:
//
//   F="../srm_demo/format/SrmSealedItems.cpp ../srm_demo/format/SrmCodec.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_sealed_items_test /O2 $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//
// Every body there and back, cut at every length, with noise in every byte, and the bytes themselves where a reader of
// another program depends on them.
#include "srm_demo/format/SrmSealedItems.h"

#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
static std::string str(const SSealedField& f) { return std::string(f.s ? f.s : "", f.n); }
static SSealedField field(const char* s) { const SSealedField f = { s, strlen(s) }; return f; }

// A copy that ends at the end of its memory block, so that a read behind it is found by a debug heap or a page.
struct SExact
{
	uint8_t* p;
	size_t n;
	SExact(const void* from, size_t count) : p((uint8_t*)malloc(count ? count : 1)), n(count) { memcpy(p, from, count); }
	~SExact() { free(p); }
	SExact(const SExact&) = delete;
	SExact& operator=(const SExact&) = delete;
};

static std::string lines(const void* p, size_t n, bool* bad = nullptr, size_t cap = 8)
{
	CSealedLines r((const uint8_t*)p, n);
	SSealedField f[8];
	size_t count;
	std::string out;
	while (r.Next(f, cap, count))
	{
		for (size_t i = 0; i < count; ++i) out += "[" + str(f[i]) + "]";
		out += ";";
	}
	check(!count, "no fields without a line");
	if (bad) *bad = r.Bad();
	return out;
}

static void test_text()
{
	char out[256];
	CSealedText t(out, sizeof(out));
	t.Field("one");
	t.Field("a\tb\r\nc\x01\x7F\xC0");
	t.Field((const char*)nullptr);
	t.Number(0);
	t.Number(18446744073709551615ull);
	t.EndLine();
	t.EndLine();
	t.Pair("key", "x=y\n");
	t.Pair("number", 42);
	t.Pair("none", (const char*)nullptr);
	const std::string want = "one\ta?b??c??\xC0\t\t0\t18446744073709551615\n\nkey=x=y?\nnumber=42\nnone=\n";
	check(t.Ok() && std::string(out, t.Size()) == want, "the text: " + std::string(out, t.Size()));
	bool bad = true;
	const std::string got = lines(out, t.Size(), &bad);
	check(!bad && got == "[one][a?b??c??\xC0][][0][18446744073709551615];[];[key=x=y?];[number=42];[none=];", "and back: " + got);
	check(lines(out, t.Size(), nullptr, 2) == "[one][a?b??c??\xC0];[];[key=x=y?];[number=42];[none=];", "fields over the room are left out");
	check(lines("", 0, &bad).empty() && !bad, "nothing");
	check(lines("ab\ncd", 5, &bad) == "[ab];" && bad, "a line without its end");
	check(lines("\0a\0\n", 4, &bad) == "[" + std::string("\0a\0", 3) + "];" && !bad, "zeros are bytes like others");

	SSealedField k, v;
	check(SealedPair(field("a=b=c"), k, v) && str(k) == "a" && str(v) == "b=c", "a pair");
	check(SealedPair(field("="), k, v) && !k.n && !v.n, "an empty pair");
	check(!SealedPair(field("abc"), k, v) && !k.s && !v.s && !SealedPair(SSealedField(), k, v), "no pair");

	// A line that does not fit goes whole, and the ones that fit come.
	for (size_t cap = 0; cap <= 12; ++cap)
	{
		std::vector<char> room(cap + 1, '#');
		CSealedText s(room.data(), cap);
		s.Field("abc");
		s.Number(12);
		s.EndLine();				// 7 bytes
		s.Pair("k", "v");			// 4 bytes
		s.Pair("0123456789012", "v");
		const std::string is(room.data(), s.Size());
		check(!s.Ok() && is == (cap >= 11 ? "abc\t12\nk=v\n" : cap >= 7 ? "abc\t12\n" : cap >= 4 ? "k=v\n" : "") && room[cap] == '#',
			"a room of " + std::to_string(cap) + ": " + is);
	}
}

static void test_pure()
{
	char out[256];
	CSealedText t(out, sizeof(out));
	SSealedPure p = { field("name_of_a_row"), field("0"), field("1"), SPL_HELPER | SPL_FLOAT, true }, q;
	PutPure(t, p);
	p = SSealedPure{ field("a fact"), field("1000"), field(""), SPL_FACT, false };
	PutPure(t, p);
	check(std::string(out, t.Size()) == "name_of_a_row\t0\t1\t3\t1\na fact\t1000\t\t8\t0\n", "the lines of PURE");
	CSealedLines r((const uint8_t*)out, t.Size());
	SSealedField f[6];
	size_t n;
	check(r.Next(f, 6, n) && Decode(f, n, q) && str(q.name) == "name_of_a_row" && str(q.effective) == "0" && str(q.user) == "1" && q.flags == 3 && q.active, "a row");
	check(!Decode(f, 4, q) && !q.name.s && !q.active, "a field is missing");
	check(r.Next(f, 6, n) && Decode(f, n, q) && q.flags == SPL_FACT && !q.active && !q.user.n, "a fact");
	f[5] = field("later");
	check(Decode(f, 6, q), "a later field is ignored");
	for (const char* wrong : { "", "x", "-1", "4294967296", "1 ", "99999999999999999999999" })
	{
		f[3] = field(wrong);
		check(!Decode(f, 5, q), std::string("flags: ") + wrong);
	}
	f[3] = field("4294967295");
	check(Decode(f, 5, q) && q.flags == 0xFFFFFFFFu, "the largest flags");
	f[4] = field("2");
	check(!Decode(f, 5, q), "active is 0 or 1");
}

static void test_config()
{
	const char dump[] = "a\0k\0v\0a\0l\0\0b\0\0";		// and the 0 of the literal: section b is empty
	std::string got;
	SSealedField s, k, v;
	{
		CSealedConfig r((const uint8_t*)dump, sizeof(dump));
		while (r.Next(s, k, v)) got += str(s) + "." + str(k) + "=" + str(v) + ";";
		check(got == "a.k=v;a.l=;b.=;" && !r.Bad() && !s.s && !k.s && !v.s, "the dump: " + got);
	}
	for (size_t n = 0; n < sizeof(dump); ++n)
	{
		const SExact cut(dump, n);
		CSealedConfig r(cut.p, n);
		int count = 0;
		while (r.Next(s, k, v)) ++count;
		check(count == (n >= 11) + (n >= 6) && r.Bad() == (n != 0 && n != 6 && n != 11), "cut at " + std::to_string(n));
		check(!r.Next(s, k, v), "and it stays at its end");
	}
}

static void test_params()
{
	const SSealedParam in[2] = { { field("walk"), 0x3F800000u, 0x7FC00000u, 0xFFFFFFFFu, 7, 0x1122334455667788ull }, { field("jump"), 1, 2, 3, 0, 0 } };
	const SSealedGear gear[2] = { { 5, field("outfit_a") }, { 0, field("") } };
	uint8_t body[8192];
	const size_t n = EncodeParams(in, 2, gear, body, sizeof(body));
	check(n == 2 + 2 * (1 + 4 + 24) + 2 * 10 + 8, "the length: " + std::to_string(n));
	check(!memcmp(body, "\2\0\4walk\0\0\x80\x3F\0\0\xC0\x7F\xFF\xFF\xFF\xFF\7\0\0\0\x88\x77\x66\x55\x44\x33\x22\x11\4jump", 36), "the bytes of a value");
	SSealedParam out[4];
	SSealedGear g[2];
	size_t count = 9;
	body[n] = 0xEE;		// a later version has more
	check(DecodeParams(body, n + 1, out, 4, count, g) && count == 2 && str(out[0].name) == "walk" && out[0].last == 0x3F800000u && out[0].smallest == 0x7FC00000u
		&& out[0].largest == 0xFFFFFFFFu && out[0].changes == 7 && out[0].first_us == 0x1122334455667788ull && str(out[1].name) == "jump" && out[1].largest == 3
		&& g[0].t_us == 5 && str(g[0].text) == "outfit_a" && !g[1].text.n, "and back");
	check(!DecodeParams(body, n, out, 1, count, g) && !count && !g[0].t_us, "more values than room");
	for (size_t cut = 0; cut < n; ++cut)
	{
		const SExact part(body, cut);
		check(!DecodeParams(part.p, cut, out, 4, count, g) && !count && !EncodeParams(in, 2, gear, body + 4096, cut), "cut at " + std::to_string(cut));
	}
	body[2] = 0;
	check(!DecodeParams(body, n, out, 4, count, g), "a name of 0 characters");
	const std::string long_name(kSealedParamName + 1, 'x'), long_text(kSealedGearText + 1, 'y');
	SSealedParam one = in[0];
	one.name = field(long_name.c_str());
	check(!EncodeParams(&one, 1, gear, body, sizeof(body)), "a name over 63 characters");
	--one.name.n;
	SSealedGear wide[2] = { { 1, field(long_text.c_str()) }, gear[1] };
	check(!EncodeParams(&one, 1, wide, body, sizeof(body)), "a text over 1024 characters");
	--wide[0].text.n;
	const size_t most = EncodeParams(&one, 1, wide, body, sizeof(body));
	check(most && DecodeParams(body, most, out, 4, count, g) && out[0].name.n == kSealedParamName && g[0].text.n == kSealedGearText, "the longest texts");
	check(EncodeParams(nullptr, 0, gear, body, sizeof(body)) == 30 && DecodeParams(body, 30, nullptr, 0, count, g) && !count, "no value at all");
	check(!EncodeParams(in, kSealedMaxParams + 1, gear, body, sizeof(body)), "too many values");
	body[0] = body[1] = 0xFF;
	std::vector<SSealedParam> many(70000);
	check(!DecodeParams(body, sizeof(body), many.data(), many.size(), count, g), "a count over the limit");
}

static void test_binary()
{
	SSealedEnd e = { SEK_TAKE_END, 2, 0x01020304, 13 }, e2;
	uint8_t body[256];
	check(Encode(e, body, sizeof(body)) == kSealedEndSize && !memcmp(body, "\2\0\0\0\2\0\0\0\4\3\2\1\x0D\0\0\0", 16) && Decode(body, 40, e2) && !memcmp(&e, &e2, sizeof(e)), "END");
	check(Decode(body, 12, e2) && e2.waiting == e.waiting && !e2.flush, "END of an older recorder");
	check(!Decode(body, 11, e2) && !e2.kind && !Encode(e, body, 11), "a short END");

	SSealedWitness w, w2;
	uint8_t* const raw = (uint8_t*)&w;
	for (size_t i = 0; i < sizeof(w); ++i) raw[i] = (uint8_t)(i + 1);
	const size_t n = Encode(w, body, sizeof(body));
	check(n == kSealedWitnessSize && Decode(body, n + 9, w2), "WITNESS");
	check(!memcmp(&w, &w2, 92) && !memcmp(w.chain, w2.chain, 32) && w2.seal == w.seal, "and back");
	check(!memcmp(body, &w.t_us, 8) && !memcmp(body + 8, &w.time_global, 4) && !memcmp(body + 16, w.position, 12) && !memcmp(body + 28, w.velocity, 12)
		&& !memcmp(body + 60, &w.seal, 4) && !memcmp(body + 64, w.chain, 32), "the places of its fields");
	for (size_t cut = 0; cut < n; ++cut)
	{
		const SExact part(body, cut);
		check(!Decode(part.p, cut, w2) && !w2.t_us && !w2.seal && !Encode(w, body + 128, cut), "WITNESS cut at " + std::to_string(cut));
	}
}

// Noise in every decoder: nothing reads behind the end (SExact) and everything ends.
static void test_noise()
{
	uint32_t seed = 1;
	auto next = [&] { seed = seed * 1103515245u + 12345u; return seed >> 16; };
	size_t taken = 0;
	for (int round = 0; round < 20000; ++round)
	{
		Bytes b(next() % 200);
		for (uint8_t& c : b) { static const uint8_t usual[] = { 0, 1, 2, '\t', '\n', '=', '0', 'a' }; c = next() % 4 ? usual[next() % 8] : (uint8_t)next(); }
		const SExact x(b.data(), b.size());
		SSealedField f[5], s, k, v;
		size_t count, sum = 0;
		CSealedLines l(x.p, x.n);
		while (l.Next(f, 5, count))
		{
			SSealedPure p;
			Decode(f, count, p);
			for (size_t i = 0; i < count; ++i) { sum += f[i].n; taken += SealedPair(f[i], k, v); }
		}
		CSealedConfig c(x.p, x.n);
		size_t dump = 0;
		while (c.Next(s, k, v)) dump += s.n + k.n + v.n + 3;
		SSealedParam out[8];
		SSealedGear g[2];
		if (DecodeParams(x.p, x.n, out, 8, count, g)) { ++taken; for (size_t i = 0; i < count; ++i) sum += out[i].name.n > 0; }
		SSealedEnd e;
		SSealedWitness w;
		taken += Decode(x.p, x.n, e) + Decode(x.p, x.n, w);
		if (sum > x.n * 2 || dump > x.n) { check(false, "noise " + std::to_string(round)); return; }
	}
	check(taken > 0, "noise");
}

// A file that a script took: there and back, cut at every length, and what no body may hold.
static void test_script_file()
{
	SSealedScriptFile v = {}, out;
	const std::string name = "hidden.lua", text = "speed = 9\r\n";
	v.how = SFH_OPEN;
	v.flags = SFF_READ | SFF_CUT;
	v.size = 0x01020304;
	for (int i = 0; i < 32; ++i) v.hash.b[i] = (unsigned char)(i + 1);
	v.name.s = name.data(); v.name.n = name.size();
	v.text.s = text.data(); v.text.n = text.size();
	Bytes body(200);
	const size_t n = Encode(v, body.data(), body.size());
	check(n == kSealedScriptFileHead + name.size() + text.size() && body[0] == 3 && body[1] == 3 && body[2] == name.size() && body[4] == 4 && body[7] == 1 && body[8] == 1 && body[40] == 'h', "the bytes");
	check(Decode(body.data(), n, out) && out.how == v.how && out.flags == v.flags && out.size == v.size && !memcmp(out.hash.b, v.hash.b, 32) && std::string(out.name.s, out.name.n) == name &&
		std::string(out.text.s, out.text.n) == text, "there and back");
	for (size_t cut = 0; cut < n; ++cut) {
		const Bytes part(body.begin(), body.begin() + cut);
		check(Decode(part.data(), cut, out) == (cut >= kSealedScriptFileHead + name.size()), "cut at " + std::to_string(cut));
		check(!Encode(v, body.data() + 100, cut < 100 ? cut : 0), "no room");
	}
	Encode(v, body.data(), body.size());
	for (int how : { 0, 4, 255 }) { Bytes bad = body; bad[0] = (uint8_t)how; check(!Decode(bad.data(), n, out) && !out.name.n, "an unknown way"); }
	v.how = 0; check(!Encode(v, body.data(), body.size()), "no way");
	v.how = SFH_DOFILE; v.name.n = 0; check(!Encode(v, body.data(), body.size()), "no name");
	Bytes large(kSealedScriptFileText + 1000, 'x');
	v.name.n = name.size(); v.text.s = (const char*)large.data(); v.text.n = kSealedScriptFileText + 1;
	Bytes to(large.size());
	check(!Encode(v, to.data(), to.size()), "too long a text");
	v.text.n = kSealedScriptFileText;
	const size_t whole = Encode(v, to.data(), to.size());
	check(whole && Decode(to.data(), whole, out) && !Decode(to.data(), whole + 1, out), "the longest text, and one byte more");
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	setvbuf(stdout, nullptr, _IONBF, 0);
#define RUN(test) printf("%s\n", #test); test()
	RUN(test_text);
	RUN(test_pure);
	RUN(test_config);
	RUN(test_params);
	RUN(test_binary);
	RUN(test_noise);
	RUN(test_script_file);
	if (g_fail) printf("FAILED: %d of %d checks\n", g_fail, g_checks);
	else printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
