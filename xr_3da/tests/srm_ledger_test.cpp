// Standalone unit test of the file ledger: srm_demo/rec/SrmLedgerClass and SrmArchive (not part of any vcxproj).
// Classes and copy limits, the archive reader against archives made here with a copy of the engine's own LZHUF
// encoder and scrambler, hostile tables, the open hook through the real ring and blob path, the encoder with a fake
// disk (the hash statuses, repeat count, saves, archive tables, modules, configuration hash), and what the hook
// costs a load of 6000 opens. From Git Bash at the root of the repository, plain and with the arithmetic of the game:
//
//   D=../srm_demo; F="$D/rec/SrmLedgerClass.cpp $D/rec/SrmArchive.cpp $D/rec/SrmRing.cpp $D/rec/SrmWriter.cpp"
//   F="$F $D/rec/SrmSanitise.cpp $D/rec/SrmTakeFiles.cpp $D/rec/SrmTakeMachine.cpp $D/format/SrmContainer.cpp"
//   F="$F $D/format/SrmCodec.cpp $D/format/SrmRecords.cpp $D/format/SrmIndex.cpp $D/format/SrmDeflate.cpp"
//   F="$F $D/crypto/SrmSha256.cpp $D/crypto/SrmCryptoCng.cpp $D/crypto/SrmSeal.cpp ../../libraries/Release/srm_zlib.lib"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_ledger_test /O2 /MD $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//
//   srm_ledger_test.exe                 all checks and the cost of the hook
//   srm_ledger_test.exe <game folder>   also reads the real archives of that folder (gamedata.db*)
#include "srm_demo/rec/SrmLedgerClass.h"

#if defined(_WINDOWS_) || defined(_WINDEF_)
#error a header of srm_demo/rec includes a Windows header
#endif

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <float.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace srmd;

static int g_fail = 0, g_checks = 0;
static int g_try = 0, g_try_failed = -1;	// the try that runs (in_time) and its failures; -1: none runs

static void check(bool ok, const std::string& what)
{
	++g_checks;
	if (ok) return;
	if (g_try_failed >= 0) { if (++g_try_failed < 80) printf("try %d: %s\n", g_try, what.c_str()); }
	else if (++g_fail < 80) printf("FAIL: %s\n", what.c_str());
}

// For a part with a limit of real time, which other programs can take from it: the encoder reads the clock of the PC itself. The part
// runs in front of programs of the normal priority, and one run within the limits is enough. The failures of the
// first four are only printed, those of the fifth one count.
static void in_time(const std::function<void()>& part)
{
	const int before = g_checks;
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
	bool good = false;
	for (int i = 0; i < 4 && !good; ++i)
	{
		g_checks = before;
		g_try = i + 1;
		g_try_failed = 0;
		part();
		good = !g_try_failed;
		g_try_failed = -1;
	}
	if (!good)
	{
		g_checks = before;
		part();
	}
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
}

static void eq(uint64_t got, uint64_t want, const std::string& what)
{
	check(got == want, what + ": " + std::to_string(got) + ", expected " + std::to_string(want));
}

static std::vector<uint8_t> bytes_of(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }

static std::vector<uint8_t> random_bytes(std::mt19937& r, size_t n)
{
	std::vector<uint8_t> v(n);
	for (auto& b : v) b = (uint8_t)r();
	return v;
}

// ---------------------------------------------------------------------------------------------
// The engine's LZHUF encoder and the scrambler's encoding direction, copied from xrCore/lzhuf.cpp and
// xr_3da/trivial_encryptor.h for this test only (the recorder only decodes)
// ---------------------------------------------------------------------------------------------

namespace lz {
enum { N = 4096, F = 60, THRESHOLD = 2, NIL = N, N_CHAR = 256 - THRESHOLD + F, T = N_CHAR * 2 - 1, R = T - 1, MAX_FREQ = 0x4000 };
static uint8_t text_buf[N + F];
static int match_position, match_length, lson[N + 1], rson[N + 257], dad[N + 1];
static unsigned freq[T + 1];
static int prnt[T + N_CHAR + 1];
static int son[T];
static const uint8_t p_len[64] = {
	0x03, 0x04, 0x04, 0x04, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x06, 0x06, 0x06, 0x06,
	0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07,
	0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07,
	0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08 };
static const uint8_t p_code[64] = {
	0x00, 0x20, 0x30, 0x40, 0x50, 0x58, 0x60, 0x68, 0x70, 0x78, 0x80, 0x88, 0x90, 0x94, 0x98, 0x9C,
	0xA0, 0xA4, 0xA8, 0xAC, 0xB0, 0xB4, 0xB8, 0xBC, 0xC0, 0xC2, 0xC4, 0xC6, 0xC8, 0xCA, 0xCC, 0xCE,
	0xD0, 0xD2, 0xD4, 0xD6, 0xD8, 0xDA, 0xDC, 0xDE, 0xE0, 0xE2, 0xE4, 0xE6, 0xE8, 0xEA, 0xEC, 0xEE,
	0xF0, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF };
static const uint8_t* in_p; static const uint8_t* in_end;
static std::vector<uint8_t> outv;
static unsigned putbuf, putlen;
static int getb() { return in_p == in_end ? EOF : *in_p++; }
static void putb(int c) { outv.push_back((uint8_t)(c & 0xFF)); }
static void PutCode(int l, unsigned c)
{
	putbuf |= c >> putlen;
	if ((putlen += l) >= 8) {
		putb(putbuf >> 8);
		if ((putlen -= 8) >= 8) { putb(putbuf); putlen -= 8; putbuf = c << (l - putlen); }
		else putbuf <<= 8;
	}
}
static void PutFlush() { if (putlen) putb(putbuf >> 8); }
static void InitTree() { for (int i = N + 1; i <= N + 256; i++) rson[i] = NIL; for (int i = 0; i < N; i++) dad[i] = NIL; }
static void InsertNode(int r)
{
	int i, p, cmp = 1; uint8_t* key = &text_buf[r]; unsigned c;
	p = N + 1 + key[0]; rson[r] = lson[r] = NIL; match_length = 0;
	for (;;) {
		if (cmp >= 0) { if (rson[p] != NIL) p = rson[p]; else { rson[p] = r; dad[r] = p; return; } }
		else { if (lson[p] != NIL) p = lson[p]; else { lson[p] = r; dad[r] = p; return; } }
		for (i = 1; i < F; i++) if ((cmp = key[i] - text_buf[p + i]) != 0) break;
		if (i > THRESHOLD) {
			if (i > match_length) { match_position = ((r - p) & (N - 1)) - 1; if ((match_length = i) >= F) break; }
			if (i == match_length) { if ((c = ((r - p) & (N - 1)) - 1) < (unsigned)match_position) match_position = (int)c; }
		}
	}
	dad[r] = dad[p]; lson[r] = lson[p]; rson[r] = rson[p]; dad[lson[p]] = r; dad[rson[p]] = r;
	if (rson[dad[p]] == p) rson[dad[p]] = r; else lson[dad[p]] = r;
	dad[p] = NIL;
}
static void DeleteNode(int p)
{
	int q;
	if (dad[p] == NIL) return;
	if (rson[p] == NIL) q = lson[p];
	else if (lson[p] == NIL) q = rson[p];
	else {
		q = lson[p];
		if (rson[q] != NIL) {
			do { q = rson[q]; } while (rson[q] != NIL);
			rson[dad[q]] = lson[q]; dad[lson[q]] = dad[q]; lson[q] = lson[p]; dad[lson[p]] = q;
		}
		rson[q] = rson[p]; dad[rson[p]] = q;
	}
	dad[q] = dad[p];
	if (rson[dad[p]] == p) rson[dad[p]] = q; else lson[dad[p]] = q;
	dad[p] = NIL;
}
static void StartHuff()
{
	int i, j;
	for (i = 0; i < N_CHAR; i++) { freq[i] = 1; son[i] = i + T; prnt[i + T] = i; }
	i = 0; j = N_CHAR;
	while (j <= R) { freq[j] = freq[i] + freq[i + 1]; son[j] = i; prnt[i] = prnt[i + 1] = j; i += 2; j++; }
	freq[T] = 0xffff; prnt[R] = 0;
}
static void reconst()
{
	int i, j, k; unsigned f, l;
	j = 0;
	for (i = 0; i < T; i++) if (son[i] >= T) { freq[j] = (freq[i] + 1) / 2; son[j] = son[i]; j++; }
	for (i = 0, j = N_CHAR; j < T; i += 2, j++) {
		k = i + 1; f = freq[j] = freq[i] + freq[k];
		for (k = j - 1; f < freq[k]; k--) {}
		k++; l = (unsigned)(j - k) * sizeof(unsigned);
		memmove(&freq[k + 1], &freq[k], l); freq[k] = f; memmove(&son[k + 1], &son[k], l); son[k] = i;
	}
	for (i = 0; i < T; i++) { if ((k = son[i]) >= T) prnt[k] = i; else prnt[k] = prnt[k + 1] = i; }
}
static void update(int c)
{
	int i, j, k, l;
	if (freq[R] == MAX_FREQ) reconst();
	c = prnt[c + T];
	do {
		k = (int)++freq[c];
		if ((unsigned)k > freq[l = c + 1]) {
			while ((unsigned)k > freq[++l]) {}
			l--; freq[c] = freq[l]; freq[l] = (unsigned)k;
			i = son[c]; prnt[i] = l; if (i < T) prnt[i + 1] = l;
			j = son[l]; son[l] = i; prnt[j] = c; if (j < T) prnt[j + 1] = c; son[c] = j; c = l;
		}
	} while ((c = prnt[c]) != 0);
}
static void EncodeChar(unsigned c)
{
	unsigned i = 0; int j = 0, k = prnt[c + T];
	do { i >>= 1; if (k & 1) i += 0x8000; j++; k = prnt[k]; } while (k != R);
	PutCode(j, i); update((int)c);
}
static void EncodePosition(unsigned c)
{
	unsigned i = c >> 6;
	PutCode(p_len[i], (unsigned)p_code[i] << 8);
	PutCode(6, (c & 0x3f) << 10);
}
static std::vector<uint8_t> Encode(const std::vector<uint8_t>& src)
{
	int i, c, len, r, s, last_match_length;
	in_p = src.data(); in_end = src.data() + src.size(); outv.clear(); putbuf = putlen = 0;
	const uint32_t textsize = (uint32_t)src.size();
	putb(textsize & 0xff); putb((textsize >> 8) & 0xff); putb((textsize >> 16) & 0xff); putb((textsize >> 24) & 0xff);
	if (!textsize) return outv;
	StartHuff(); InitTree();
	s = 0; r = N - F;
	for (i = s; i < r; i++) text_buf[i] = 0x20;
	for (len = 0; len < F && (c = getb()) != EOF; len++) text_buf[r + len] = (uint8_t)c;
	for (i = 1; i <= F; i++) InsertNode(r - i);
	InsertNode(r);
	do {
		if (match_length > len) match_length = len;
		if (match_length <= THRESHOLD) { match_length = 1; EncodeChar(text_buf[r]); }
		else { EncodeChar((unsigned)(255 - THRESHOLD + match_length)); EncodePosition((unsigned)match_position); }
		last_match_length = match_length;
		for (i = 0; i < last_match_length && (c = getb()) != EOF; i++) {
			DeleteNode(s); text_buf[s] = (uint8_t)c;
			if (s < F - 1) text_buf[s + N] = (uint8_t)c;
			s = (s + 1) & (N - 1); r = (r + 1) & (N - 1); InsertNode(r);
		}
		while (i++ < last_match_length) { DeleteNode(s); s = (s + 1) & (N - 1); r = (r + 1) & (N - 1); if (--len) InsertNode(r); }
	} while (len > 0);
	PutFlush();
	return outv;
}
}	// namespace lz

static void scramble(std::vector<uint8_t>& v)
{
	uint8_t alphabet[256];
	for (int i = 0; i < 256; ++i) alphabet[i] = (uint8_t)i;
	uint32_t seed = 6011979;
	auto next = [&](uint32_t range) { seed = 0x08088405u * seed + 1; return (uint32_t)((uint64_t)seed * range >> 32); };
	for (int i = 0; i < 1024; ++i) {
		uint32_t j = next(256), k = next(256);
		while (j == k) k = next(256);
		std::swap(alphabet[j], alphabet[k]);
	}
	seed = 24031979;
	for (auto& b : v) b = (uint8_t)(alphabet[b] ^ (uint8_t)(next(256) & 0xff));
}

// ---------------------------------------------------------------------------------------------
// Archives made here
// ---------------------------------------------------------------------------------------------

struct SMadeEntry { std::string name; std::vector<uint8_t> real; bool compressed; };

static void put32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back((uint8_t)(x >> (8 * i))); }

// The stand-in for LZO of the fake disk: the real bytes XOR 0xA5, then 8 bytes, so the stored size differs.
static std::vector<uint8_t> fake_compress(const std::vector<uint8_t>& real)
{
	std::vector<uint8_t> s(real);
	for (auto& b : s) b ^= 0xA5;
	s.insert(s.end(), 8, 0x11);
	return s;
}

// Chunk 0 with the data, then chunk 1 with the table, as xrCompress writes them (protected layout).
static std::vector<uint8_t> make_archive(const std::vector<SMadeEntry>& entries, bool compress_table, std::vector<uint8_t>* table_out = nullptr)
{
	std::vector<uint8_t> data, table;
	for (const SMadeEntry& e : entries) {
		const std::vector<uint8_t> stored = e.compressed ? fake_compress(e.real) : e.real;
		const uint32_t ptr = 8 + (uint32_t)data.size();
		data.insert(data.end(), stored.begin(), stored.end());
		const uint16_t n = (uint16_t)(16 + e.name.size());
		table.push_back((uint8_t)n);
		table.push_back((uint8_t)(n >> 8));
		put32(table, (uint32_t)e.real.size());
		put32(table, (uint32_t)stored.size());
		put32(table, 0x12345678);
		table.insert(table.end(), e.name.begin(), e.name.end());
		put32(table, ptr);
	}
	std::vector<uint8_t> file;
	put32(file, 0);
	put32(file, (uint32_t)data.size());
	file.insert(file.end(), data.begin(), data.end());
	std::vector<uint8_t> chunk = table;
	if (compress_table) {
		chunk = lz::Encode(table);
		scramble(chunk);
	}
	put32(file, compress_table ? 1u | 0x80000000u : 1u);
	put32(file, (uint32_t)chunk.size());
	file.insert(file.end(), chunk.begin(), chunk.end());
	if (table_out) *table_out = chunk;
	return file;
}

struct SMemSource : IArchiveSource
{
	const std::vector<uint8_t>& v;
	explicit SMemSource(const std::vector<uint8_t>& b) : v(b) {}
	uint64_t Size() override { return v.size(); }
	bool ReadAt(uint64_t offset, void* p, uint32_t n) override
	{
		if (offset > v.size() || n > v.size() - offset) return false;
		memcpy(p, v.data() + offset, n);
		return true;
	}
};


// ---------------------------------------------------------------------------------------------
// Classes
// ---------------------------------------------------------------------------------------------

static void test_classes()
{
	const char* root = "c:\\users\\public\\documents\\stalker-shoc\\";
	struct { const char* name; uint8_t cls; } cases[] = {
		{ "d:\\game\\gamedata\\config\\system.ltx", FC_CONFIG },
		{ "d:\\game\\gamedata\\config\\ui\\ui_mm_main.xml", FC_XML },
		{ "d:\\game\\gamedata\\scripts\\_g.script", FC_SCRIPT },
		{ "d:\\game\\gamedata\\spawns\\all.spawn", FC_SPAWN },
		{ "d:\\game\\gamedata\\game.graph", FC_SPAWN },
		{ "d:\\game\\gamedata\\levels\\l01_escape\\level.ai", FC_SPAWN },
		{ "d:\\game\\gamedata\\levels\\l01_escape\\level.gct", FC_SPAWN },
		{ "d:\\game\\gamedata\\levels\\l01_escape\\level.cform", FC_CFORM },
		{ "d:\\game\\gamedata\\levels\\l01_escape\\level", FC_GEOMETRY },
		{ "d:\\game\\gamedata\\levels\\l01_escape\\level.geom", FC_GEOMETRY },
		{ "d:\\game\\gamedata\\levels\\l01_escape\\level.ltx", FC_CONFIG },
		{ "d:\\game\\gamedata\\levels\\l01_escape\\level.snd_static", FC_GEOMETRY },
		{ "d:\\game\\gamedata\\meshes\\actors\\stalker_hero\\stalker_hero_1.ogf", FC_MODEL },
		{ "d:\\game\\gamedata\\meshes\\actors\\stalker_animation.omf", FC_MODEL },
		{ "d:\\game\\gamedata\\anims\\camera_effects\\hit_back.anm", FC_MODEL },
		{ "d:\\game\\gamedata\\shaders.xr", FC_SHADER },
		{ "d:\\game\\gamedata\\shaders\\r2\\deffer_base.ps", FC_SHADER },
		{ "d:\\game\\gamedata\\shaders\\r1\\effects_sun.s", FC_SHADER },
		{ "d:\\game\\gamedata\\shaders\\r2\\common.h", FC_SHADER },
		{ "d:\\game\\gamedata\\gamemtl.xr", FC_CONFIG },
		{ "d:\\game\\gamedata\\textures\\act\\act_stalker.dds", FC_TEXTURE },
		{ "d:\\game\\gamedata\\textures\\act\\act_stalker.thm", FC_TEXTURE },
		{ "d:\\game\\gamedata\\sounds\\ambient\\wind.ogg", FC_SOUND },
		{ "c:\\users\\public\\documents\\stalker-shoc\\savedgames\\a.sav", FC_SAVE },
		{ "c:\\users\\public\\documents\\stalker-shoc\\user.ltx", FC_CONSOLE },
		{ "C:\\Users\\Public\\Documents\\STALKER-SHOC\\my.LTX", FC_CONSOLE },
		{ "d:\\game\\fsgame.ltx", FC_CONFIG },
		{ "d:\\game\\gamedata\\config\\misc\\a.txt", FC_OTHER },
		{ "d:\\game\\gamedata\\noext", FC_OTHER },
		{ "", FC_OTHER },
	};
	for (auto& c : cases)
		eq(LedgerClass(c.name, strlen(c.name), root, strlen(root), nullptr), c.cls, std::string("class of ") + c.name);
	eq(LedgerClass("c:\\x\\user.ltx", 13, "", 0, nullptr), FC_CONFIG, "no app data root: a configuration");
	// Review m0-w4-r1 finding 1: with $app_data_root$ = $fs_root$ (one line in fsgame.ltx) the game's own loose
	// configuration lies below the root of the player's files; below $game_data$ it stays a configuration.
	{
		const char* game = "c:\\games\\stalker\\";
		const char* data = "c:\\games\\stalker\\gamedata\\";
		SLedgerContent content;
		memset(&content, 0, sizeof(content));
		LedgerContentAdd(content, data);
		const char* w = "c:\\games\\stalker\\gamedata\\config\\weapons\\w_ak74.ltx";
		eq(LedgerClass(w, strlen(w), game, strlen(game), &content), FC_CONFIG, "root = game folder: weapon config");
		const char* upper = "C:\\Games\\Stalker\\GameData\\a.LTX";
		eq(LedgerClass(upper, strlen(upper), game, strlen(game), &content), FC_CONFIG, "root = game folder: case folded");
		const char* user = "c:\\games\\stalker\\user.ltx";
		eq(LedgerClass(user, strlen(user), game, strlen(game), &content), FC_CONSOLE, "root = game folder: user.ltx");
		const char* pub = "c:\\users\\public\\documents\\stalker-shoc\\";
		eq(LedgerClass(w, strlen(w), pub, strlen(pub), &content), FC_CONFIG, "vanilla roots: weapon config");
		const char* pub_user = "c:\\users\\public\\documents\\stalker-shoc\\user.ltx";
		eq(LedgerClass(pub_user, strlen(pub_user), pub, strlen(pub), &content), FC_CONSOLE, "vanilla roots: user.ltx");
		// The hook passes both roots.
		SLedgerHook h;
		memset(&h, 0, sizeof(h));
		strcpy_s(h.app_data_root, game);
		h.root_n = strlen(game);
		LedgerContentAdd(h.content, data);
		eq(LedgerClass(w, strlen(w), h.app_data_root, h.root_n, &h.content), FC_CONFIG, "hook roots");
	}
	// Review close-2026-12-15 A1: the root of any content alias may be $app_data_root$. With
	// "$game_config$ = true|false|$app_data_root$|config\" the game reads system.ltx and every weapon from
	// <app data>\config\ while $game_data$ stays in the game folder: those files are configuration, not the console's.
	{
		const char* pub = "c:\\users\\public\\documents\\stalker-shoc\\";
		SLedgerContent content;
		memset(&content, 0, sizeof(content));
		LedgerContentAdd(content, "d:\\game\\gamedata\\");
		LedgerContentAdd(content, "c:\\users\\public\\documents\\stalker-shoc\\config\\");
		LedgerContentAdd(content, "d:\\game\\gamedata\\levels\\");
		const char* w = "c:\\users\\public\\documents\\stalker-shoc\\config\\weapons\\w_ak74.ltx";
		eq(LedgerClass(w, strlen(w), pub, strlen(pub), &content), FC_CONFIG, "$game_config$ below app data: weapon config");
		const char* sys = "C:\\Users\\Public\\Documents\\STALKER-SHOC\\Config\\system.ltx";
		eq(LedgerClass(sys, strlen(sys), pub, strlen(pub), &content), FC_CONFIG, "$game_config$ below app data: system.ltx");
		const char* user = "c:\\users\\public\\documents\\stalker-shoc\\user.ltx";
		eq(LedgerClass(user, strlen(user), pub, strlen(pub), &content), FC_CONSOLE, "$game_config$ below app data: user.ltx");
		// A folder beside it whose name begins alike is not below it.
		const char* other = "c:\\users\\public\\documents\\stalker-shoc\\config2\\mine.ltx";
		eq(LedgerClass(other, strlen(other), pub, strlen(pub), &content), FC_CONSOLE, "a folder named alike");
		// The aliases the recorder reads: every $game_*$ content alias, never $game_saves$ (saves are class 11 and
		// the player's .ltx beside them stays the console's).
		bool config = false, levels = false, textures = false, data = false, saves = false;
		size_t count = 0;
		for (const char* const* a = kLedgerContentAliases; *a; ++a, ++count) {
			config = config || !strcmp(*a, "$game_config$");
			levels = levels || !strcmp(*a, "$game_levels$");
			textures = textures || !strcmp(*a, "$game_textures$");
			data = data || !strcmp(*a, "$game_data$");
			saves = saves || !strcmp(*a, "$game_saves$");
		}
		check(config && levels && textures && data && !saves, "content aliases");
		check(count <= kLedgerContentMax, "content aliases fit");
		// Paths that do not fit, empty ones and a full list are skipped.
		SLedgerContent full;
		memset(&full, 0, sizeof(full));
		LedgerContentAdd(full, "");
		LedgerContentAdd(full, nullptr);
		std::string longer(600, 'a');
		LedgerContentAdd(full, longer.c_str());
		eq(full.count, size_t(0), "empty and long content paths skipped");
		for (size_t i = 0; i < kLedgerContentMax + 3; ++i)
			LedgerContentAdd(full, ("d:\\f" + std::to_string(i) + "\\").c_str());
		eq(full.count, kLedgerContentMax, "content list full");
	}
	// Review close-2026-12-15-r2 R2-A1: the engine reads level.ltx through $level$, whose root is whatever line 14 of
	// fsgame.ltx names. With "$level$ = false|false|$app_data_root$" and the level folders copied there, the game
	// reads <app data>\l01_escape\level.ltx, which can name Lua for the level's script process: a configuration.
	{
		struct SAlias { const char* alias; const char* path; const char* root; };
		struct SFake
		{
			std::vector<SAlias> table;
			std::vector<std::string> roots_asked;
			static void Fn(const char* alias, bool root, char* out, size_t cap, void* user)
			{
				SFake& f = *static_cast<SFake*>(user);
				if (root)
					f.roots_asked.push_back(alias);
				for (const SAlias& a : f.table)
					if (!strcmp(a.alias, alias)) {
						strcpy_s(out, cap, root ? a.root : a.path);
						return;
					}
				out[0] = 0;
			}
		};
		const char* pub = "c:\\users\\public\\documents\\stalker-shoc\\";
		const char* saves = "c:\\users\\public\\documents\\stalker-shoc\\savedgames\\";
		const auto layout = [&](const char* level_root) {
			SFake f;
			f.table = {
				{ "$app_data_root$", pub, "c:\\users\\public\\documents\\" },
				{ "$game_saves$", saves, pub },
				{ "$game_data$", "c:\\games\\stalker\\gamedata\\", "c:\\games\\stalker\\" },
				{ "$game_config$", "c:\\games\\stalker\\gamedata\\config\\", "c:\\games\\stalker\\gamedata\\" },
				{ "$game_levels$", "c:\\games\\stalker\\gamedata\\levels\\", "c:\\games\\stalker\\gamedata\\" },
				{ "$game_textures$", "c:\\games\\stalker\\gamedata\\textures\\", "c:\\games\\stalker\\gamedata\\" },
				// Before Level_Set the path is the root; afterwards root + level name. The ledger wants the root.
				{ "$level$", level_root, level_root },
			};
			return f;
		};
		const auto class_of = [&](SFake& f, const char* name) {
			SLedgerContent content;
			memset(&content, 0, sizeof(content));
			LedgerContentFill(content, &SFake::Fn, &f);
			return LedgerClass(name, strlen(name), pub, strlen(pub), &content);
		};
		{
			SFake f = layout("c:\\games\\stalker\\gamedata\\levels\\");
			eq(class_of(f, "c:\\games\\stalker\\gamedata\\levels\\l01_escape\\level.ltx"), FC_CONFIG, "shipped $level$: level.ltx");
			eq(class_of(f, "c:\\users\\public\\documents\\stalker-shoc\\user.ltx"), FC_CONSOLE, "shipped $level$: user.ltx");
		}
		{
			SFake f = layout(pub);
			eq(class_of(f, "c:\\users\\public\\documents\\stalker-shoc\\l01_escape\\level.ltx"), FC_CONFIG,
				"$level$ below app data: level.ltx");
			// The root of $level$ is $app_data_root$ itself, so user.ltx lies below a content folder too: class 1, and
			// X10 looks it up and gives a finding. That fails towards the finding, as any content folder at or above
			// $app_data_root$ does.
			eq(class_of(f, "c:\\users\\public\\documents\\stalker-shoc\\user.ltx"), FC_CONFIG, "$level$ = app data: user.ltx");
		}
		{
			SFake f = layout(saves);
			eq(class_of(f, "c:\\users\\public\\documents\\stalker-shoc\\savedgames\\l01_escape\\level.ltx"), FC_CONFIG,
				"$level$ below the saves: level.ltx");
			eq(class_of(f, "c:\\users\\public\\documents\\stalker-shoc\\user.ltx"), FC_CONSOLE, "$level$ below the saves: user.ltx");
		}
		{
			// A literal root without its last backslash: FS_Path::_set joins root and level name as they stand.
			SFake f = layout("c:\\users\\public\\documents\\stalker-shoc\\lv");
			eq(class_of(f, "c:\\users\\public\\documents\\stalker-shoc\\lvl01_escape\\level.ltx"), FC_CONFIG,
				"$level$ root without a backslash: level.ltx");
		}
		// Every alias through which the engine reads a .ltx (searched in the engine: r_open and update_path with
		// $game_data$, $game_config$, $game_textures$, $level$; $app_data_root$ is the console's own) is a content
		// folder: by its path, or for $level$ by its root.
		SFake f = layout(pub);
		SLedgerContent content;
		memset(&content, 0, sizeof(content));
		LedgerContentFill(content, &SFake::Fn, &f);
		const auto by_path = [](const char* alias) {
			for (const char* const* a = kLedgerContentAliases; *a; ++a)
				if (!strcmp(*a, alias))
					return true;
			return false;
		};
		const auto by_root = [&](const char* alias) {
			return std::find(f.roots_asked.begin(), f.roots_asked.end(), std::string(alias)) != f.roots_asked.end();
		};
		check(by_path("$game_data$") && by_path("$game_config$") && by_path("$game_textures$") && by_root("$level$")
			&& !strcmp(kLedgerLevelAlias, "$level$"), "every alias the engine reads a .ltx through is a content folder");
		size_t aliases = 0;
		for (const char* const* a = kLedgerContentAliases; *a; ++a)
			++aliases;
		check(aliases + 1 <= kLedgerContentMax, "content aliases and the root of $level$ fit");
	}
	const bool hashed[13] = { false, true, true, true, true, true, false, true, false, false, false, true, true };
	for (uint8_t c = 0; c <= FC_CONSOLE; ++c) {
		eq(LedgerHashed(c), hashed[c], "hashed class " + std::to_string(c));
		const uint32_t limit = (c == FC_CONFIG || c == FC_XML || c == FC_SCRIPT || c == FC_CONSOLE) ? 1u << 20 : hashed[c] ? 256u << 10 : 0;
		eq(LedgerCopyLimit(c), limit, "copy limit of class " + std::to_string(c));
	}
	check(LedgerModuleWantsHash("xrGame.dll", 10, 0), "game folder module hashed");
	check(!LedgerModuleWantsHash("kernel32.dll", 12, 1), "system module not hashed");
	check(LedgerModuleWantsHash("D3D9.dll", 8, 1), "d3d9 hashed");
	check(LedgerModuleWantsHash("dinput8.dll", 11, 2), "dinput8 hashed");
	check(LedgerModuleWantsHash("wrap_oal.dll", 12, 1), "*oal hashed");
	check(!LedgerModuleWantsHash("oal.dl", 6, 1), "no match");
	check(LedgerModuleWantsHash("overlay.dll", 11, 2), "a module of another path hashed");
}

// ---------------------------------------------------------------------------------------------
// Archive reader
// ---------------------------------------------------------------------------------------------

static void test_archive()
{
	std::mt19937 r(7);
	// LZHUF round trips through the copied encoder: empty is refused, text with long matches, random bytes,
	// one byte, sizes around the 4 KiB window and the 60-byte lookahead.
	for (size_t n : { (size_t)1, (size_t)2, (size_t)59, (size_t)60, (size_t)61, (size_t)4095, (size_t)4096, (size_t)4097, (size_t)70000, (size_t)300000 }) {
		for (int kind = 0; kind < 2; ++kind) {
			std::vector<uint8_t> src(n);
			for (size_t i = 0; i < n; ++i) src[i] = kind ? (uint8_t)r() : (uint8_t)("config\\weapons\\w_ak74.ltx "[i % 27] + (i / 1000) % 3);
			const std::vector<uint8_t> code = lz::Encode(src);
			uint8_t* out = nullptr;
			size_t out_n = 0;
			const bool ok = LzhufDecode(code.data(), code.size(), &out, &out_n);
			check(ok && out_n == n && !memcmp(out, src.data(), n), "LZHUF round trip " + std::to_string(n) + (kind ? " random" : " text"));
			free(out);
			// Cut streams are refused (a few bytes from the end the decoder may still have what it needs).
			if (code.size() > 40) {
				const bool cut = LzhufDecode(code.data(), code.size() / 2, &out, &out_n);
				check(!cut && !out, "LZHUF cut in half refused, " + std::to_string(n));
				free(out);
			}
			check(!LzhufDecode(code.data(), code.size(), &out, &out_n, n - 1) && !out, "LZHUF over the cap refused");
			// As the engine does it: a cut stream goes on, and the last match is written whole.
			bool ran_out = true;
			check(LzhufDecode(code.data(), code.size(), &out, &out_n, n, nullptr, &ran_out) && !ran_out && out_n == n && !memcmp(out, src.data(), n), "LZHUF as the engine");
			free(out);
			if (n < 4095)
				continue;
			size_t longest = 0;
			for (uint32_t less = 1; less < 120; ++less) {
				std::vector<uint8_t> claims = code;
				const uint32_t size = (uint32_t)n - less;
				memcpy(&claims[0], &size, 4);
				check(LzhufDecode(claims.data(), claims.size(), &out, &out_n, n, nullptr, &ran_out) && !ran_out && out_n >= size && out_n < size + 60 && out_n <= n &&
					!memcmp(out, src.data(), out_n), "LZHUF that claims less");
				if (out_n - size > longest) longest = out_n - size;
				free(out);
			}
			check(kind || longest > 20, "the last match is whole");
			check(LzhufDecode(code.data(), code.size() / 2, &out, &out_n, n, nullptr, &ran_out) && ran_out && out_n >= n && !memcmp(out, src.data(), n / 4), "half an LZHUF stream as the engine");
			free(out);
		}
	}
	{
		uint8_t z[4] = {};
		uint8_t* out = nullptr;
		size_t out_n = 0;
		check(!LzhufDecode(z, 4, &out, &out_n), "LZHUF empty refused");
		// Archives above 4 GiB: the engine keeps 32 bits of a place, so its walk finds a table in front of 4 GiB and none behind.
		struct SHuge : IArchiveSource
		{
			std::map<uint64_t, std::pair<uint32_t, uint32_t>> heads;
			uint64_t Size() override { return (4ull << 30) + (100u << 20); }
			bool ReadAt(uint64_t offset, void* p, uint32_t n) override
			{
				memset(p, 0, n);
				const auto h = heads.find(offset);
				if (h != heads.end()) { memcpy(p, &h->second.first, 4); memcpy((uint8_t*)p + 4, &h->second.second, 4); }
				return offset <= Size() && n <= Size() - offset;
			}
		} huge;
		STableChunk chunk;
		bool part = false;
		huge.heads[0] = { 0, 200u << 20 };
		huge.heads[(200u << 20) + 8] = { 1, 1000 };
		check(ArchiveFindTable(huge, chunk, &part) && chunk.offset == (200u << 20) + 16 && chunk.size == 1000 && !part, "an archive above 4 GiB: its table");
		huge.heads.clear();
		huge.heads[0] = { 0, 0x7FFFFFF8 };
		huge.heads[0x80000000u] = { 0, 0x7FFFFFF8 };
		huge.heads[0x100000000ull] = { 1, 1000 };
		check(!ArchiveFindTable(huge, chunk, &part), "a table behind 4 GiB is none for the engine");
		check(ArchiveFindTable(huge, chunk) && chunk.offset == 0x100000008ull, "but it is there");
		check(!LzhufDecode(z, 3, &out, &out_n), "LZHUF shorter than its size refused");
	}
	// Scrambler.
	{
		std::vector<uint8_t> v = random_bytes(r, 5000), w = v;
		scramble(w);
		check(w != v, "scrambled");
		ArchiveUnscramble(w.data(), w.size());
		check(w == v, "unscrambled");
	}

	// An archive with a compressed and scrambled table.
	std::vector<SMadeEntry> entries = {
		{ "config\\system.ltx", bytes_of("[section]\nkey = value\n"), false },
		{ "config\\weapons\\w_ak74.ltx", random_bytes(r, 3000), true },
		{ "Scripts\\_G.script", bytes_of("function f() end"), false },
		{ "spawns\\all.spawn", random_bytes(r, 400000), false },
	};
	std::vector<uint8_t> chunk;
	const std::vector<uint8_t> file = make_archive(entries, true, &chunk);
	SMemSource src(file);
	STableChunk c;
	check(ArchiveFindTable(src, c) && c.compressed && c.size == chunk.size(), "table chunk found");
	CArchiveTable t;
	check(t.Read(src), "table read");
	eq(t.Count(), 4, "entries");
	check(!memcmp(t.TableHash().b, Sha256(chunk.data(), chunk.size()).b, 32), "table hash is over the stored chunk");
	uint32_t ptr = 8;
	for (const SMadeEntry& e : entries) {
		const CArchiveTable::SItem* it = t.Find(ArchiveNameKey(e.name.data(), e.name.size()));
		std::string low = e.name;
		for (auto& ch : low) ch = (char)tolower((unsigned char)ch);
		const CArchiveTable::SItem* it_low = t.Find(ArchiveNameKey(low.data(), low.size()));
		check(it && it == it_low, "found by name in any case: " + e.name);
		const uint32_t stored = (uint32_t)(e.compressed ? e.real.size() + 8 : e.real.size());
		check(it && it->ptr == ptr && it->size_real == e.real.size() && it->size_compressed == stored, "entry values of " + e.name);
		ptr += stored;
	}
	check(!t.Find(ArchiveNameKey("config\\nothere.ltx", 18)), "unknown name");
	// Uncompressed table.
	{
		std::vector<uint8_t> plain_chunk;
		const std::vector<uint8_t> plain = make_archive(entries, false, &plain_chunk);
		SMemSource s2(plain);
		CArchiveTable t2;
		check(t2.Read(s2) && t2.Count() == 4, "plain table read");
		check(!memcmp(t2.TableHash().b, Sha256(plain_chunk.data(), plain_chunk.size()).b, 32), "plain table hash");
	}
	// Hostile: every cut of the file, flipped bytes, random files and random tables. Nothing may crash; a cut
	// inside the table chunk must be refused.
	for (size_t cut = 0; cut < file.size(); cut += (cut < 64 || cut + 64 > file.size()) ? 1 : 997) {
		std::vector<uint8_t> f(file.begin(), file.begin() + cut);
		SMemSource s(f);
		CArchiveTable x;
		check(!x.Read(s), "cut at " + std::to_string(cut) + " refused");
	}
	int good_after_flip = 0;
	for (int i = 0; i < 3000; ++i) {
		std::vector<uint8_t> f = file;
		const size_t at = f.size() - chunk.size() - 8 + r() % (chunk.size() + 8);
		f[at] ^= (uint8_t)(1 + r() % 255);
		SMemSource s(f);
		CArchiveTable x;
		if (x.Read(s)) {
			++good_after_flip;
			check(x.Count() <= 1000, "a flipped table gives a sane count");
		}
	}
	printf("  flipped tables that still parse: %d of 3000\n", good_after_flip);
	for (int i = 0; i < 2000; ++i) {
		std::vector<uint8_t> v = random_bytes(r, r() % 2000);
		uint8_t* out = nullptr;
		size_t out_n = 0;
		if (LzhufDecode(v.data(), v.size(), &out, &out_n, 1 << 16))
			check(out_n <= (1u << 16), "random LZHUF within the cap");
		free(out);
		const int n = ArchiveParseTable(v.data(), v.size(), nullptr, nullptr);
		check(n >= -1, "random table");
		SMemSource s(v);
		CArchiveTable x;
		x.Read(s);
	}
	// Entry rules of the engine: a name of 260 bytes or more, a record shorter than 16 bytes.
	{
		std::vector<uint8_t> tb = { 15, 0 };
		tb.insert(tb.end(), 15, 0);
		eq((uint64_t)(int64_t)ArchiveParseTable(tb.data(), tb.size(), nullptr, nullptr), (uint64_t)(int64_t)-1, "record shorter than 16");
		std::vector<uint8_t> tl = { (16 + 260) & 0xFF, (16 + 260) >> 8 };
		tl.insert(tl.end(), 16 + 260, 'a');
		eq((uint64_t)(int64_t)ArchiveParseTable(tl.data(), tl.size(), nullptr, nullptr), (uint64_t)(int64_t)-1, "name of 260 bytes");
		std::vector<uint8_t> ok = { (16 + 259) & 0xFF, (16 + 259) >> 8 };
		ok.insert(ok.end(), 16 + 259, 'a');
		eq(ArchiveParseTable(ok.data(), ok.size(), nullptr, nullptr), 1, "name of 259 bytes");
	}
}

// The archives of a real game folder, read only: every table decodes and has entries; system.ltx is in one of them.
static void test_real_archives(const char* folder)
{
	WIN32_FIND_DATAA fd;
	const std::string pattern = std::string(folder) + "\\*.db*";
	HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) {
		printf("  no archives in %s\n", folder);
		return;
	}
	int archives = 0;
	uint32_t entries = 0;
	bool system_ltx = false;
	LARGE_INTEGER f, a, b;
	QueryPerformanceFrequency(&f);
	double ms = 0;
	do {
		const std::string path = std::string(folder) + "\\" + fd.cFileName;
		FILE* fp = nullptr;
		if (fopen_s(&fp, path.c_str(), "rb") || !fp) continue;
		struct SFile : IArchiveSource
		{
			FILE* fp; uint64_t size;
			uint64_t Size() override { return size; }
			bool ReadAt(uint64_t o, void* p, uint32_t n) override { return !_fseeki64(fp, (int64_t)o, SEEK_SET) && fread(p, 1, n, fp) == n; }
		} s;
		s.fp = fp;
		_fseeki64(fp, 0, SEEK_END);
		s.size = (uint64_t)_ftelli64(fp);
		CArchiveTable t;
		QueryPerformanceCounter(&a);
		const bool ok = t.Read(s);
		QueryPerformanceCounter(&b);
		ms += (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)f.QuadPart;
		fclose(fp);
		check(ok && t.Count() > 0, "real archive " + path);
		++archives;
		entries += t.Count();
		system_ltx = system_ltx || t.Find(ArchiveNameKey("config\\system.ltx", 17));
	} while (FindNextFileA(h, &fd));
	FindClose(h);
	check(system_ltx, "config\\system.ltx is in an archive");
	printf("  real archives: %d, %u entries, tables read in %.1f ms\n", archives, entries, ms);
}

// ---------------------------------------------------------------------------------------------
// The fake disk and modules
// ---------------------------------------------------------------------------------------------

struct CFakeIo : ILedgerIo
{
	struct SFile { std::vector<uint8_t> bytes; uint32_t mtime; };
	std::vector<std::string> archives;
	std::map<std::string, SFile> files;
	std::map<std::string, uint64_t> long_files;		// files that are not kept in memory: their length
	std::vector<SLedgerModuleInfo> modules;
	std::vector<std::vector<uint8_t>> module_bytes;
	std::string in_pieces;		// the file that is read in pieces
	bool piece_open = false;	// its handle
	uint64_t hashed = 0;		// bytes of it
	std::vector<std::string> in_order;		// the file of every piece
	std::map<std::string, int> held;		// how often each held file was asked for; it is there, and nobody can open it
	int slow_us = 0;			// the same without giving the processor away
	int slow_ms = 0;			// how long the opening of a file takes
	int hash_files = 0, read_ats = 0, decompress = 0, module_hashes = 0;
	uint32_t max_read = 0;		// the largest ReadAt

	bool Archive(uint32_t i, char* path, size_t cap) override
	{
		if (i >= archives.size()) return false;
		strncpy_s(path, cap, archives[i].c_str(), _TRUNCATE);
		return true;
	}
	bool Stat(const char* path, uint64_t& size, uint32_t& mtime) override
	{
		auto it = files.find(path);
		if (it == files.end()) return false;
		size = it->second.bytes.size();
		mtime = it->second.mtime;
		return true;
	}
	bool ReadAt(const char* path, uint64_t offset, void* p, uint32_t n) override
	{
		++read_ats;
		max_read = std::max(max_read, n);
		if (Held(path)) return false;
		auto it = files.find(path);
		if (it == files.end() || offset > it->second.bytes.size() || n > it->second.bytes.size() - offset) return false;
		memcpy(p, it->second.bytes.data() + offset, n);
		return true;
	}
	EHashFile Whole(const char* path, uint64_t most, uint64_t& size, uint32_t& mtime, SSha256& out)
	{
		auto it = files.find(path);
		auto l = long_files.find(path);
		if (it == files.end() && l == long_files.end()) return HF_FAILED;
		size = it == files.end() ? l->second : it->second.bytes.size();
		mtime = it == files.end() ? 1000 : it->second.mtime;
		if (size > most) return HF_MORE;
		out = it == files.end() ? SSha256() : Sha256(it->second.bytes.data(), it->second.bytes.size());
		return HF_DONE;
	}
	EHashFile HashFile(const char* path, uint32_t most, uint64_t& size, uint32_t& mtime, SSha256& out) override
	{
		++hash_files;
		if (slow_ms) Sleep(slow_ms);
		if (slow_us) for (const auto t = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - t < std::chrono::microseconds(slow_us);) {}
		if (Held(path)) return HF_FAILED;
		return Whole(path, most, size, mtime, out);
	}
	EHashFile HashPiece(const char* path, bool first, uint32_t most, uint64_t& size, uint32_t& mtime, SSha256& out) override
	{
		check(first || in_pieces == path, "a long file goes on with its own pieces");
		if (first) hashed = 0;
		in_pieces = path;
		in_order.push_back(path);
		if (Held(path)) { piece_open = false; return HF_FAILED; }
		const EHashFile r = Whole(path, hashed + most, size, mtime, out);
		if (r == HF_MORE) hashed += most;
		piece_open = r == HF_MORE;
		return r;
	}
	void HashPieceEnd() override { piece_open = false; }
	bool Held(const char* path) { auto it = held.find(path); if (it == held.end()) return false; ++it->second; return true; }
	bool Gone(const char* path) override { return !files.count(path) && !long_files.count(path); }
	bool Decompress(const void* in, uint32_t n, void* out, uint32_t out_n) override
	{
		++decompress;
		if (n != out_n + 8) return false;
		for (uint32_t i = 0; i < out_n; ++i) ((uint8_t*)out)[i] = ((const uint8_t*)in)[i] ^ 0xA5;
		return true;
	}
	bool cut = false;			// there are more modules than the list has
	uint32_t Modules(bool& whole) override { whole = !cut; return (uint32_t)modules.size(); }
	bool Module(uint32_t i, SLedgerModuleInfo& out) override
	{
		if (i >= modules.size()) return false;
		out = modules[i];
		return true;
	}
	bool HashModule(uint32_t i, SSha256& out) override
	{
		++module_hashes;
		if (i >= module_bytes.size()) return false;
		out = Sha256(module_bytes[i].data(), module_bytes[i].size());
		return true;
	}
	void module(const char* name, uint8_t where, const std::string& content)
	{
		SLedgerModuleInfo m;
		memset(&m, 0, sizeof(m));
		strcpy_s(m.name, name);
		m.where = where;
		m.size = (uint32_t)content.size();
		m.link_time = 0x5F000000u + (uint32_t)modules.size();
		m.mtime = 1600000000;
		m.version[0] = 1;
		m.version[3] = 4;
		modules.push_back(m);
		module_bytes.push_back(bytes_of(content));
	}
};

// ---------------------------------------------------------------------------------------------
// Reading the records of a group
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
		CRecordReader rr;
		rr.Begin(b.payload, b.size, b.t_us);
		uint64_t t;
		uint8_t type;
		const uint8_t* body;
		size_t n;
		while (rr.Next(t, type, body, n)) {
			SRec x;
			x.block = b.type;
			x.t = t;
			x.type = type;
			x.body.assign(body, body + n);
			recs.push_back(x);
		}
		check(!rr.Bad(), "a block that reads");
	}
	return recs;
}

static std::string text(const CGroupOut& out, uint32_t id)
{
	const char* s;
	uint32_t n;
	return out.Text(id, s, n) ? std::string(s, n) : std::string("<none>");
}

// All ledger records of a take, by type, with the dictionary of its CGroupOut.
struct SLedger
{
	std::vector<SLedgerOpen> opens;
	std::vector<std::string> open_names;
	std::vector<SLedgerHash> hashes;
	std::vector<SLedgerArchive> archives;
	std::vector<std::string> archive_names;
	std::vector<SLedgerModule> modules;
	std::vector<std::string> module_names;
	std::vector<SLedgerConfig> configs;
	std::vector<SLedgerRepeat> repeats;
	std::vector<SEvtSaveWritten> saves;
	std::vector<std::string> save_names;
	std::vector<std::pair<int, uint32_t>> order;	// record type, reference: OPEN before its HASH
	int bad = 0;

	const SLedgerOpen* open(uint32_t ref) const { for (auto& o : opens) if (o.ref == ref) return &o; return nullptr; }
	const SLedgerHash* hash(uint32_t ref) const { for (auto& h : hashes) if (h.ref == ref) return &h; return nullptr; }
	uint32_t repeat(uint32_t ref) const { uint32_t n = 0; for (auto& x : repeats) if (x.ref == ref) n += x.count; return n; }
	int opens_of(const std::string& name) const { int n = 0; for (auto& s : open_names) if (s == name) ++n; return n; }
};

static void read_ledger(CGroupOut& out, SLedger& L)
{
	for (const SRec& x : collect(out)) {
		if (x.block == BT_EVT && x.type == EVT_SAVE_WRITTEN) {
			SEvtSaveWritten e;
			if (Decode(x.body.data(), x.body.size(), e)) { L.saves.push_back(e); L.save_names.push_back(text(out, e.save)); }
			else ++L.bad;
			continue;
		}
		if (x.block != BT_LEDGER) continue;
		switch (x.type) {
		case LEDGER_OPEN: { SLedgerOpen v; if (Decode(x.body.data(), x.body.size(), v)) { L.opens.push_back(v); L.open_names.push_back(text(out, v.file)); L.order.push_back({ 1, v.ref }); } else ++L.bad; break; }
		case LEDGER_HASH: { SLedgerHash v; if (Decode(x.body.data(), x.body.size(), v)) { L.hashes.push_back(v); L.order.push_back({ 2, v.ref }); } else ++L.bad; break; }
		case LEDGER_ARCHIVE: { SLedgerArchive v; if (Decode(x.body.data(), x.body.size(), v)) { L.archives.push_back(v); L.archive_names.push_back(text(out, v.name)); } else ++L.bad; break; }
		case LEDGER_MODULE: { SLedgerModule v; if (Decode(x.body.data(), x.body.size(), v)) { L.modules.push_back(v); L.module_names.push_back(text(out, v.name)); } else ++L.bad; break; }
		case LEDGER_CONFIG: { SLedgerConfig v; if (Decode(x.body.data(), x.body.size(), v)) L.configs.push_back(v); else ++L.bad; break; }
		case LEDGER_REPEAT: { SLedgerRepeat v; if (Decode(x.body.data(), x.body.size(), v)) { L.repeats.push_back(v); L.order.push_back({ 6, v.ref }); } else ++L.bad; break; }
		default: ++L.bad;
		}
	}
}

// One take of the encoder. The group is one long one (10^12 us); read() closes it and opens the next.
static std::string g_user, g_computer;		// of the next SEnv
struct SEnv
{
	CFakeIo& io;
	CGroupOut out;
	CLedgerEncoder enc;
	SLedger L;
	uint64_t now = 0;
	uint32_t ref = 0, blob = 0;
	explicit SEnv(CFakeIo& fake, CLedgerEncoder* shared = nullptr) : io(fake), enc(fake), m_enc(shared ? shared : &enc)
	{
		SPrivacyNames names = SPrivacyNames();
		strcpy_s(names.user, "marek");
		strcpy_s(names.fs_root, "d:\\game\\");
		if (!g_user.empty()) strcpy_s(names.user, g_user.c_str());
		strcpy_s(names.computer, g_computer.c_str());
		check(out.TakeStart(names, 0, 10000000), "TakeStart");
		m_enc->TakeStart(out);
		out.Open(0);
		out.Now(1000000000000ull);
		m_enc->Key(0, out);
	}
	CLedgerEncoder& e() { return *m_enc; }
	// The fact of an open; 'bytes' non-null: its copy follows as blob pieces of 'piece' bytes.
	uint32_t open(const std::string& name, uint32_t vfs, uint32_t ptr, uint32_t size_real, uint32_t size_compressed, uint32_t modif,
	              const std::vector<uint8_t>* bytes, uint8_t flags = 0, uint32_t piece = kBlobPiece, bool send = true)
	{
		std::vector<uint8_t> f(sizeof(SLedgerFactOpen) + name.size());
		SLedgerFactOpen o;
		o.ref = ++ref;
		o.blob = bytes ? ++blob : 0;
		o.vfs = vfs;
		o.ptr = ptr;
		o.size_real = size_real;
		o.size_compressed = size_compressed;
		o.modif = modif;
		o.cls = LedgerClass(name.data(), name.size(), "c:\\appdata\\", 11, nullptr);
		o.flags = flags;
		o.len[0] = (uint16_t)name.size();
		memcpy(f.data(), &o, sizeof(o));
		memcpy(f.data() + sizeof(o), name.data(), name.size());
		now += 1000;
		e().Fact(LF_OPEN, now, f.data(), (uint32_t)f.size(), out);
		if (bytes && send) pieces(o.blob, *bytes, piece);
		return o.ref;
	}
	void pieces(uint32_t id, const std::vector<uint8_t>& bytes, uint32_t piece)
	{
		size_t at = 0;
		do {
			const size_t n = std::min((size_t)piece, bytes.size() - at);
			e().Blob(id, bytes.data() + at, (uint32_t)n, at + n == bytes.size(), out);
			at += n;
		} while (at < bytes.size());
	}
	void idle(uint64_t dt = 1000) { now += dt; e().Idle(now, out); }
	void after_seal() { e().AfterSeal(now, out); }
	void end() { e().TakeEnd(out); read(); }
	void read() { read_ledger(out, L); out.Open(0); out.Now(1000000000000ull); }
private:
	CLedgerEncoder* m_enc;
};

static void add_file(CFakeIo& io, const std::string& path, const std::vector<uint8_t>& bytes, uint32_t mtime)
{
	io.files[path] = CFakeIo::SFile{ bytes, mtime };
}

static bool same(const SSha256& a, const std::vector<uint8_t>& bytes) { return !memcmp(a.b, Sha256(bytes.data(), bytes.size()).b, 32); }

// ---------------------------------------------------------------------------------------------
// The encoder
// ---------------------------------------------------------------------------------------------

static void test_statuses()
{
	std::mt19937 r(11);
	CFakeIo io;
	const std::string sys = "d:\\game\\gamedata\\config\\system.ltx";
	const std::vector<uint8_t> sys_bytes = random_bytes(r, 5000);
	const std::string big = "d:\\game\\gamedata\\config\\big.ltx";
	const std::vector<uint8_t> big_bytes = random_bytes(r, 600000);			// three pieces
	const std::string model = "d:\\game\\gamedata\\meshes\\a.ogf";
	const std::vector<uint8_t> model_bytes = random_bytes(r, 300000);		// over 256 KiB: re-read
	const std::string changed = "d:\\game\\gamedata\\spawns\\all.spawn";
	const std::string gone = "d:\\game\\gamedata\\levels\\l01\\level.cform";
	const std::string tex = "d:\\game\\gamedata\\textures\\a.dds";
	add_file(io, model, model_bytes, 1000);
	add_file(io, changed, random_bytes(r, 2000), 1000);
	add_file(io, big, big_bytes, 1000);

	// The archive: one plain and one compressed entry.
	std::vector<SMadeEntry> entries = {
		{ "config\\inarchive.ltx", random_bytes(r, 1500), false },
		{ "meshes\\packed.ogf", random_bytes(r, 400000), true },
		{ "config\\system.ltx", random_bytes(r, 100), false },
	};
	const std::string arch = "d:\\game\\gamedata.db0";
	add_file(io, arch, make_archive(entries, true), 5000);
	io.archives.push_back(arch);
	io.module("XR_3DA.exe", 0, "exe bytes");
	io.module("kernel32.dll", 1, "kernel");
	io.module("d3d9.dll", 1, "d3d9 bytes");

	CLedgerEncoder shared(io);
	uint32_t r_sys, r_big, r_model, r_changed, r_gone, r_tex, r_arch1, r_arch2, r_stream;
	{
		SEnv env(io, &shared);
		r_sys = env.open(sys, kLedgerNoArchive, 0, 5000, 5000, 1000, &sys_bytes);
		r_big = env.open(big, kLedgerNoArchive, 0, 600000, 600000, 1000, &big_bytes);
		r_model = env.open(model, kLedgerNoArchive, 0, 300000, 300000, 1000, nullptr);
		r_changed = env.open(changed, kLedgerNoArchive, 0, 1999, 1999, 1000, nullptr);	// the disk has 2000 bytes now
		r_gone = env.open(gone, kLedgerNoArchive, 0, 10, 10, 1000, nullptr);
		r_tex = env.open(tex, kLedgerNoArchive, 0, 10, 10, 1000, nullptr);
		// vfs 3 is the engine's index of gamedata.db0; the entry's place tells.
		r_arch1 = env.open("d:\\game\\gamedata\\config\\inarchive.ltx", 3, 8, 1500, 1500, 0, nullptr, OPF_STREAM);
		r_arch2 = env.open("d:\\game\\gamedata\\meshes\\packed.ogf", 3, 8 + 1500, 400000, 400008, 0, nullptr);
		r_stream = env.open("d:\\game\\gamedata\\meshes\\other.ogf", 7, 100, 10, 10, 0, nullptr, OPF_STREAM);
		eq(env.e().Queued(), 6, "six re-reads queued");
		env.e().SetBudget(1);
		env.idle();
		eq(env.e().Queued(), 5, "one file per Idle at the smallest budget");
		env.end();
		const SLedger& L = env.L;
		eq(L.bad, 0, "records that do not decode");
		eq(L.archives.size(), 2, "ARCHIVE records: the listed one and a placeholder for vfs 7");
		if (L.archives.size() == 2) {
			eq(L.archives[0].index, 0, "archive index");
			eq(L.archives[0].size, io.files[arch].bytes.size(), "archive size");
			check(L.archive_names[0] == "$fs_root$\\gamedata.db0", "archive name: " + L.archive_names[0]);
			check(L.archive_names[1] == "?vfs7", "placeholder name: " + L.archive_names[1]);
			check(L.archives[1].table_hash.b[0] == 0 && L.archives[1].size == 0, "placeholder has no table");
		}
		eq(L.modules.size(), 3, "MODULE records");
		if (L.modules.size() == 3) {
			check(L.modules[0].has_hash && same(L.modules[0].hash, bytes_of("exe bytes")), "game folder module hashed");
			check(!L.modules[1].has_hash, "system module not hashed");
			check(L.modules[2].has_hash && L.module_names[2] == "d3d9.dll", "d3d9 hashed");
			eq(L.modules[1].where, 1, "where");
			eq(L.modules[0].version[3], 4, "version");
		}
		const SLedgerHash* h;
		h = L.hash(r_sys);
		check(h && h->status == HASH_EXACT && same(h->hash, sys_bytes), "exact: one piece");
		h = L.hash(r_big);
		check(h && h->status == HASH_EXACT && same(h->hash, big_bytes), "exact: three pieces");
		h = L.hash(r_model);
		check(h && h->status == HASH_REREAD && same(h->hash, model_bytes), "re-read: over the copy limit");
		h = L.hash(r_changed);
		check(h && h->status == HASH_CHANGED, "changed since open: size differs");
		h = L.hash(r_gone);
		check(h && h->status == HASH_UNREADABLE, "unreadable: file missing");
		check(!L.hash(r_tex), "a texture is named only");
		h = L.hash(r_arch1);
		check(h && h->status == HASH_REREAD && same(h->hash, entries[0].real), "re-read archive entry (stream)");
		h = L.hash(r_arch2);
		check(h && h->status == HASH_REREAD && same(h->hash, entries[1].real), "re-read compressed archive entry");
		h = L.hash(r_stream);
		check(h && h->status == HASH_UNREADABLE, "entry of an unknown archive: unreadable");
		const SLedgerOpen* o = L.open(r_arch2);
		check(o && o->archive == 1 && o->offset == 1508 && o->stored == 400008 && o->cls == FC_MODEL, "OPEN of an archive entry");
		o = L.open(r_stream);
		check(o && o->archive == 2, "OPEN of an unknown archive points to the placeholder");
		o = L.open(r_arch1);
		check(o && (o->flags & OPF_STREAM), "stream flag kept");
		o = L.open(r_sys);
		check(o && (o->flags & OPF_HIDES_ARCHIVE) && o->archive == 0, "a loose file that hides an archive entry");
		check(L.open_names.size() && L.open_names[0] == "$fs_root$\\gamedata\\config\\system.ltx", "file name treated: " + (L.open_names.size() ? L.open_names[0] : std::string()));
		o = L.open(r_model);
		check(o && !(o->flags & OPF_HIDES_ARCHIVE), "a loose file that hides nothing");
		// Every HASH after its OPEN.
		for (size_t i = 0; i < L.order.size(); ++i)
			if (L.order[i].first == 2) {
				bool seen = false;
				for (size_t k = 0; k < i; ++k) seen = seen || (L.order[k].first == 1 && L.order[k].second == L.order[i].second);
				check(seen, "HASH after its OPEN, ref " + std::to_string(L.order[i].second));
			}
		eq(io.decompress, 1, "one decompression");
	}
	// A second take of the same process: the archive entries come from the cache; modules are not hashed again.
	{
		const int module_hashes = io.module_hashes, read_ats = io.read_ats;
		SEnv env(io, &shared);
		const uint32_t a = env.open("d:\\game\\gamedata\\meshes\\packed.ogf", 3, 8 + 1500, 400000, 400008, 0, nullptr);
		env.end();
		const SLedgerHash* h = env.L.hash(a);
		check(h && h->status == HASH_CACHED && same(h->hash, entries[1].real), "as cached");
		eq(io.module_hashes, module_hashes, "module hashes kept for the process");
		eq(io.read_ats, read_ats, "no read for a cached entry, no table read for an unchanged archive");
		eq(env.L.archives.size(), 2, "ARCHIVE records again at the next take");
	}
	// The archive changed on disk between the takes: its table is read again and the cache does not apply.
	{
		std::vector<SMadeEntry> e2 = entries;
		e2[1].real[0] ^= 1;
		add_file(io, arch, make_archive(e2, true), 6000);
		SEnv env(io, &shared);
		const uint32_t a = env.open("d:\\game\\gamedata\\meshes\\packed.ogf", 3, 8 + 1500, 400000, 400008, 0, nullptr);
		env.end();
		const SLedgerHash* h = env.L.hash(a);
		check(h && h->status == HASH_REREAD && same(h->hash, e2[1].real), "changed archive: re-read, not cached");
	}
}

// Review m0-w4-r1 finding 2: a stored entry larger than the piece buffer (Pripyat's level.cform is 45.8 MB) is hashed
// in pieces, never read whole; the hash is the same.
static void test_big_entry()
{
	std::mt19937 r(23);
	CFakeIo io;
	std::vector<SMadeEntry> entries = {
		{ "levels\\l11\\level.cform", random_bytes(r, (3u << 20) + 12345), false },
		{ "meshes\\small.ogf", random_bytes(r, 2000), true },
	};
	const std::string arch = "d:\\game\\gamedata.db0";
	add_file(io, arch, make_archive(entries, true), 5000);
	io.archives.push_back(arch);
	SEnv env(io);
	const uint32_t big = env.open("d:\\game\\gamedata\\levels\\l11\\level.cform", 3, 8, (3u << 20) + 12345, (3u << 20) + 12345, 0,
		nullptr, OPF_STREAM);
	const uint32_t small = env.open("d:\\game\\gamedata\\meshes\\small.ogf", 3, 8 + (3u << 20) + 12345, 2000, 2008, 0, nullptr);
	io.max_read = 0;
	env.end();
	const SLedgerHash* h = env.L.hash(big);
	check(h && h->status == HASH_REREAD && same(h->hash, entries[0].real), "large stored entry: same hash");
	check(io.max_read <= (1u << 20), "large stored entry read in pieces of at most 1 MiB, largest " + std::to_string(io.max_read));
	h = env.L.hash(small);
	check(h && h->status == HASH_REREAD && same(h->hash, entries[1].real), "compressed entry: same hash");
}

// Two archives of the game hold gamemtl.xr with the same place and sizes (gamedata.db0 and the patch gamedata.dba), and
// it is the first file that a process opens from an archive. The engine's index must not go to the wrong one of them.
static void test_alike_entries()
{
	std::mt19937 r(29);
	CFakeIo io;
	std::vector<SMadeEntry> first = {
		{ "gamemtl.xr", random_bytes(r, 3000), false },
		{ "config\\system.ltx", random_bytes(r, 700), false },
		{ "config\\only_first.ltx", random_bytes(r, 900), false },
	};
	std::vector<SMadeEntry> patch = {
		{ "gamemtl.xr", random_bytes(r, 3000), false },
		{ "config\\system.ltx", random_bytes(r, 750), false },
	};
	const std::string db0 = "d:\\game\\gamedata.db0", dba = "d:\\game\\gamedata.dba", dir = "d:\\game\\gamedata\\";
	add_file(io, db0, make_archive(first, true), 5000);
	add_file(io, dba, make_archive(patch, true), 5000);
	io.archives = { db0, dba };
	SEnv env(io);
	// The entry both hold, twice, before and after another entry tells which archive the engine's index 10 is.
	const uint32_t shared = env.open(dir + "gamemtl.xr", 10, 8, 3000, 3000, 0, nullptr, OPF_STREAM);
	env.idle();
	const uint32_t system = env.open(dir + "config\\system.ltx", 10, 8 + 3000, 750, 750, 0, nullptr, OPF_STREAM);
	env.idle();
	const uint32_t other = env.open(dir + "config\\only_first.ltx", 0, 8 + 3000 + 700, 900, 900, 0, nullptr, OPF_STREAM);
	env.open(dir + "gamemtl.xr", 10, 8, 3000, 3000, 0, nullptr, OPF_STREAM);
	env.end();
	const SLedger& L = env.L;
	eq(L.archives.size(), 2, "alike entries: the two archives and no placeholder");
	const SLedgerOpen* o = L.open(shared);
	const SLedgerHash* h = L.hash(shared);
	check(o && o->archive == 2 && h && h->status == HASH_REREAD && same(h->hash, patch[0].real),
		"alike entries: the later archive's entry, as in the engine's file table");
	o = L.open(system);
	h = L.hash(system);
	check(o && o->archive == 2 && h && h->status == HASH_REREAD && same(h->hash, patch[1].real), "alike entries: the patch keeps its index");
	o = L.open(other);
	h = L.hash(other);
	check(o && o->archive == 1 && h && h->status == HASH_REREAD && same(h->hash, first[2].real), "alike entries: the first archive keeps its own");
	eq(L.opens_of(L.open_names.empty() ? std::string() : L.open_names[0]), 1, "alike entries: the second open is a repeat");
}

// Many loose files that take long to open, as beside a virus scanner that sees them for the first time, and long ones: no call of
// the encoder may last much longer than kRereadMs, because the writer has a seal to write every second.
static void test_slow_files()
{
	std::mt19937 r(31);
	const auto ms = [](const std::function<void()>& what) { const ULONGLONG t = GetTickCount64(); what(); return (int)(GetTickCount64() - t); };
	const std::string dir = "d:\\game\\gamedata\\config\\names\\";
	const std::vector<uint8_t> small = random_bytes(r, 26);
	CFakeIo io;
	in_time([&] {
		SEnv env(io);
		io.slow_ms = 0;
		const int before = io.hash_files;
		for (int i = 0; i < 600; ++i) {
			const std::string name = dir + std::to_string(i) + ".ltx";
			add_file(io, name, small, 1000);
			env.open(name, kLedgerNoArchive, 0, 26, 26, 1000, nullptr, OPF_START_SCAN);
		}
		eq(io.hash_files, before, "slow files: an open hashes nothing");
		io.slow_ms = 5;
		int longest = 0, calls = 0;
		while (env.e().Queued() && ++calls < 1000)
			longest = std::max(longest, ms([&] { env.idle(); }));
		check(longest >= CLedgerEncoder::kRereadMs && longest < 3 * CLedgerEncoder::kRereadMs, "slow files: one Idle takes " + std::to_string(longest) + " ms");
		env.end();
		int right = 0;
		for (const SLedgerHash& h : env.L.hashes) right += h.status == HASH_REREAD && same(h.hash, small);
		eq(right, 600, "slow files: every one is hashed in the end");
		eq(env.out.TakeLost(), 0, "slow files: nothing is lost");
	});
	in_time([&] {
		// The take ends in the middle: what is left has no HASH, and that is counted.
		SEnv env(io);
		for (int i = 0; i < 600; ++i)
			env.open(dir + std::to_string(i) + ".ltx", kLedgerNoArchive, 0, 26, 26, 1000, nullptr, OPF_START_SCAN);
		const int t = ms([&] { env.end(); });
		check(t < 2 * CLedgerEncoder::kRereadEndMs, "slow files: the end takes " + std::to_string(t) + " ms");
		check(env.L.hashes.size() > 0 && env.L.hashes.size() < 600, "slow files: some are left at the end: " + std::to_string(env.L.hashes.size()));
		eq(env.out.TakeLost(), 600 - env.L.hashes.size(), "slow files: the ones without a HASH are counted as lost");
		eq(env.e().Queued(), 0, "slow files: nothing waits behind the end");
	});
	io.slow_ms = 0;
	{
		// A long file is read in pieces, and what comes in between does not disturb it.
		const std::vector<uint8_t> big = random_bytes(r, 3 * CLedgerEncoder::kFilePiece + 5);
		add_file(io, dir + "big.ltx", big, 1000);
		SEnv env(io);
		env.e().SetBudget(1);
		const uint32_t a = env.open(dir + "big.ltx", kLedgerNoArchive, 0, (uint32_t)big.size(), (uint32_t)big.size(), 1000, nullptr);
		const uint32_t b = env.open(dir + "1.ltx", kLedgerNoArchive, 0, 26, 26, 1000, nullptr);
		for (int i = 0; i < 3; ++i) {
			env.idle();
			eq(env.e().Queued(), 1, "long file: not done yet, and the other is");
			env.open(dir + std::to_string(10 + i) + ".dds", kLedgerNoArchive, 0, 26, 26, 1000, nullptr);
		}
		env.idle();
		eq(env.e().Queued(), 0, "long file: done with the fourth piece");
		env.end();
		const SLedgerHash* h = env.L.hash(a);
		check(h && h->status == HASH_REREAD && same(h->hash, big), "long file: its hash");
		h = env.L.hash(b);
		check(h && h->status == HASH_REREAD && same(h->hash, small), "long file: the next one");
	}
	const auto scan = [&](SEnv& env, const std::string& name, uint32_t size) { return env.open(name, kLedgerNoArchive, 0, size, size, 1000, nullptr, OPF_START_SCAN); };
	in_time([&] {
		// Files that are far too long, and many long ones, in front of small ones: none of them holds up the others.
		SEnv env(io);
		io.long_files[dir + "huge.ltx"] = 1ull << 40;
		const uint32_t huge = scan(env, dir + "huge.ltx", 0);
		std::vector<uint32_t> longs, refs;
		for (int i = 0; i < 20; ++i) {
			const std::string name = dir + "long" + std::to_string(i) + ".ltx";
			const uint32_t size = (uint32_t)CLedgerEncoder::kMaxReread - i * CLedgerEncoder::kFilePiece;
			io.long_files[name] = size;
			longs.push_back(scan(env, name, size));
		}
		for (int i = 0; i < 300; ++i) refs.push_back(scan(env, dir + std::to_string(i) + ".ltx", 26));
		for (int i = 0; i < 2; ++i) env.idle();
		env.read();
		int right = 0;
		for (uint32_t ref : refs) right += env.L.hash(ref) != nullptr;
		eq(right, 300, "long files in front: the small ones have their hash after two calls");
		check(env.L.hash(huge) && env.L.hash(huge)->status == HASH_UNREADABLE, "a file above the limit is unreadable, and at once");
		eq(env.e().Queued(), 20, "long files: they wait");
		// The game opens one more. It goes first when the one that was begun is done; then the shortest.
		io.long_files[dir + "game.ogf"] = 200u << 20;
		const uint32_t game = env.open(dir + "game.ogf", kLedgerNoArchive, 0, 200u << 20, 200u << 20, 1000, nullptr);
		const auto until = [&](uint32_t ref) { int n = 0; for (; n < 2000 && !env.L.hash(ref); ++n) { env.idle(); env.read(); } return n; };
		check(until(longs[19]) < 14 && !env.L.hash(game), "long files: the one that was begun is read to its end");
		check(until(game) == 25 && !env.L.hash(longs[18]), "long files: then the one that the game opened");
		until(longs[0]);
		for (int i = 0; i < 20; ++i)
			for (int k = i + 1; k < 20; ++k)
				check(env.L.hash(longs[i]) && env.L.hash(longs[k]) && env.L.hash(longs[k])->status == HASH_REREAD, "long files: all are read");
		eq(env.e().Queued(), 0, "long files: nothing waits any more");
		env.end();
		eq(env.out.TakeLost(), 0, "long files: nothing is lost");
	});
	in_time([&] {
		// The take ends while a long file of the start scan is read: that of the game goes first, and the other begins again.
		SEnv env(io);
		const std::vector<uint8_t> bytes = random_bytes(r, 2 * CLedgerEncoder::kFilePiece + 5);
		add_file(io, dir + "begun.ltx", bytes, 1000);
		add_file(io, dir + "opened.ogf", bytes, 1000);
		const uint32_t a = scan(env, dir + "begun.ltx", (uint32_t)bytes.size());
		env.idle();
		const uint32_t b = env.open(dir + "opened.ogf", kLedgerNoArchive, 0, (uint32_t)bytes.size(), (uint32_t)bytes.size(), 1000, nullptr);
		io.in_order.clear();
		env.end();
		check(io.in_order.size() == 6 && io.in_order[0] == dir + "opened.ogf" && io.in_order[2] == io.in_order[0] && io.in_order[3] == dir + "begun.ltx",
			"the end of a take: the long file of the game is read first: " + std::to_string(io.in_order.size()));
		for (uint32_t ref : { a, b })
			check(env.L.hash(ref) && env.L.hash(ref)->status == HASH_REREAD && same(env.L.hash(ref)->hash, bytes), "the end of a take: both long files have their hash");
	});
	in_time([&] {
		// The take ends beside many new files: what the game opened and what hides an entry of an archive has its hash.
		const std::vector<SMadeEntry> entries = { { "config\\known.ltx", random_bytes(r, 700), false } };
		io.archives = { "d:\\game\\gamedata.db0" };
		add_file(io, io.archives[0], make_archive(entries, true), 5000);
		SEnv env(io);
		for (int i = 0; i < 600; ++i) scan(env, dir + std::to_string(i) + ".ltx", 26);
		const std::string known = "d:\\game\\gamedata\\config\\known.ltx", save = "c:\\users\\me\\saves\\one.sav";
		add_file(io, known, small, 1000);
		add_file(io, save, small, 1000);
		const uint32_t a = scan(env, known, 26);
		const uint32_t b = env.open(save, kLedgerNoArchive, 0, 26, 26, 1000, nullptr);
		io.slow_ms = 5;
		env.end();
		io.slow_ms = 0;
		io.archives.clear();
		check(env.L.open(a) && (env.L.open(a)->flags & OPF_HIDES_ARCHIVE), "the end of a take: the file hides an entry");
		check(env.L.hash(a) && env.L.hash(a)->status == HASH_REREAD, "the end of a take: a file over an entry goes before new files");
		check(env.L.hash(b) && env.L.hash(b)->status == HASH_REREAD, "the end of a take: a save that the game read goes before new files");
		check(env.L.hashes.size() < 600, "the end of a take: others are left");
	});
	in_time([&] {
		// The game opens many files of several MiB behind the start scan: each list has its share of a call and of the end of a take.
		const std::vector<uint8_t> seven(7u << 20, 0);
		std::vector<SMadeEntry> entries;
		for (int i = 0; i < 300; ++i) entries.push_back({ "config\\known" + std::to_string(i) + ".ltx", random_bytes(r, 70), false });
		entries.push_back({ "meshes\\known.ogf", random_bytes(r, 70), false });
		io.archives = { "d:\\game\\gamedata.db0" };
		add_file(io, io.archives[0], make_archive(entries, true), 5000);
		for (int i = 0; i < 300; ++i) add_file(io, "d:\\game\\gamedata\\" + entries[i].name, small, 1000);
		const auto fill = [&](SEnv& env, std::vector<uint32_t>& known, uint32_t& other, int saves) {
			for (int i = 0; i < 300; ++i) known.push_back(scan(env, "d:\\game\\gamedata\\" + entries[i].name, 26));
			other = scan(env, dir + "1.ltx", 26);
			for (int i = 0; i < saves; ++i) {
				const std::string name = "c:\\users\\me\\saves\\s" + std::to_string(i) + ".sav";
				io.long_files[name] = 7u << 20;
				env.open(name, kLedgerNoArchive, 0, 7u << 20, 7u << 20, 1000, nullptr);
			}
		};
		const auto hashed = [](SEnv& env, const std::vector<uint32_t>& refs) { size_t n = 0; for (uint32_t ref : refs) n += env.L.hash(ref) != nullptr; return n; };
		{
			SEnv env(io);
			std::vector<uint32_t> known;
			uint32_t other = 0;
			fill(env, known, other, 40);
			for (int i = 0; i < 30; ++i) env.idle();
			env.read();
			eq(hashed(env, known), 300, "files of the game in front: the files over archive entries have their hash after 30 calls");
			check(env.L.hash(other) != nullptr, "files of the game in front: a new file has its hash too");
			check(env.L.hashes.size() >= 300 + 1 + 30, "files of the game in front: one of these at least in every call: " + std::to_string(env.L.hashes.size()));
			env.end();
		}
		{
			// Every opening is slow, and the take ends at once.
			SEnv env(io);
			std::vector<uint32_t> known;
			uint32_t other = 0;
			fill(env, known, other, 3000);
			io.slow_ms = 7;
			env.end();
			io.slow_ms = 0;
			// How many depends on what else the PC does.
			check(hashed(env, known) > 0, "the end of a take: files over archive entries have a part of the time");
			check(env.L.hashes.size() > hashed(env, known), "the end of a take: so have those of the game");
			check(env.L.hashes.size() < 3000, "the end of a take: some are left: " + std::to_string(env.L.hashes.size()));
		}
		{
			// Long files: those of the game and those over archive entries in turn, before the other ones, even when these are shorter.
			SEnv env(io);
			const uint32_t size = 3u * CLedgerEncoder::kFilePiece;
			io.long_files["d:\\game\\gamedata\\meshes\\known.ogf"] = size;
			io.long_files[dir + "other.ogf"] = size - CLedgerEncoder::kFilePiece;
			const uint32_t other = scan(env, dir + "other.ogf", size - CLedgerEncoder::kFilePiece);
			const uint32_t known = scan(env, "d:\\game\\gamedata\\meshes\\known.ogf", size);
			std::vector<uint32_t> game;
			for (int i = 0; i < 4; ++i) {
				io.long_files[dir + "game" + std::to_string(i) + ".ogf"] = size;
				game.push_back(env.open(dir + "game" + std::to_string(i) + ".ogf", kLedgerNoArchive, 0, size, size, 1000, nullptr));
			}
			for (int n = 0; n < 200 && !env.L.hash(known); ++n) { env.idle(); env.read(); }
			check(env.L.hash(known) && hashed(env, game) == 1 && !env.L.hash(other), "long files: the one over an archive entry is the second, not the last: " + std::to_string(hashed(env, game)));
			for (int n = 0; n < 200 && !env.L.hash(other); ++n) { env.idle(); env.read(); }
			eq(hashed(env, game), 4, "long files: a new one of the start scan is the last");
			env.end();
		}
		io.archives.clear();
	});
	{
		// More than the queue takes: counted at once, not hashed at once.
		const int before = io.hash_files;
		SEnv env(io);
		for (int i = 0; i < CLedgerEncoder::kMaxQueue + 3; ++i)
			env.open(dir + "x" + std::to_string(i) + ".ltx", kLedgerNoArchive, 0, 26, 26, 1000, nullptr, OPF_START_SCAN);
		eq(io.hash_files, before, "full queue: nothing is hashed in an open");
		eq(env.e().Queued(), CLedgerEncoder::kMaxQueue, "full queue");
		eq(env.out.TakeLost(), 3, "full queue: counted");
		const std::string save = "c:\\users\\me\\saves\\one.sav";
		const uint32_t b = env.open(save, kLedgerNoArchive, 0, 26, 26, 1000, nullptr);
		env.idle();
		env.read();
		check(env.L.hash(b) && env.L.hash(b)->status == HASH_REREAD, "full queue: a save that the game read has its own place, and goes first");
	}
}

// Files that another program holds are asked for again with later calls. Only one that stays held is "unreadable".
static void test_held_files()
{
	std::mt19937 r(33);
	const std::string dir = "d:\\game\\gamedata\\config\\";
	const std::vector<uint8_t> small = random_bytes(r, 26), big = random_bytes(r, CLedgerEncoder::kFilePiece + 5);
	const uint64_t kSecond = 1000000;
	const std::vector<SMadeEntry> entries = { { "config\\in.ltx", random_bytes(r, 700), false }, { "config\\packed.ltx", random_bytes(r, 900), true } };
	std::vector<uint8_t> table;
	const std::string archive = "d:\\game\\gamedata.db0";
	const auto seconds = [&](SEnv& env, double s) { for (int i = 0; i < int(s * 5); ++i) env.idle(kSecond / 5); env.read(); };
	for (int free : { 1, 5, 20, 100 }) {
		CFakeIo io;
		io.archives = { archive };
		add_file(io, archive, make_archive(entries, true, &table), 5000);
		add_file(io, dir + "a.ltx", small, 1000);
		add_file(io, dir + "big.ltx", big, 1000);
		add_file(io, dir + "b.ltx", small, 1000);
		SEnv env(io);
		env.idle();
		// The archive is held behind the reading of its table.
		for (const std::string& name : { archive, dir + "a.ltx", dir + "big.ltx" }) io.held[name] = 0;
		const std::string what = "held for " + std::to_string(free) + " s: ";
		const uint32_t a = env.open(dir + "a.ltx", kLedgerNoArchive, 0, 26, 26, 1000, nullptr);
		const uint32_t c = env.open(dir + "big.ltx", kLedgerNoArchive, 0, (uint32_t)big.size(), (uint32_t)big.size(), 1000, nullptr);
		const uint32_t in = env.open("d:\\game\\gamedata\\config\\in.ltx", 0, 8, 700, 700, 5000, nullptr);
		const uint32_t offset = 8 + 700, packed = env.open("d:\\game\\gamedata\\config\\packed.ltx", 0, offset, 900, 908, 5000, nullptr);
		const uint32_t gone = env.open(dir + "gone.ltx", kLedgerNoArchive, 0, 26, 26, 1000, nullptr);
		const uint32_t b = env.open(dir + "b.ltx", kLedgerNoArchive, 0, 26, 26, 1000, nullptr);
		env.idle();
		env.read();
		check(env.L.hash(b) && env.L.hash(b)->status == HASH_REREAD, what + "another file does not wait");
		check(env.L.hash(gone) && env.L.hash(gone)->status == HASH_UNREADABLE, what + "a file that is gone is told at once");
		check(env.L.open(packed) && env.L.open(packed)->archive == 1, what + "the compressed entry is one of the archive");
		check(!env.L.hash(a) && !env.L.hash(c) && !env.L.hash(in) && !env.L.hash(packed), what + "nothing is told yet");
		eq(env.e().Queued(), 4, what + "they wait");
		seconds(env, free < 30 ? free - 0.1 : 30);
		check(!env.L.hash(a) && !env.L.hash(c) && !env.L.hash(in) && !env.L.hash(packed), what + "nothing is told while they are held");
		const int tries = io.held[dir + "a.ltx"];
		check(tries == (free == 1 ? 1 : free == 5 ? 3 : 5), what + "asked for " + std::to_string(tries) + " times");
		if (free < 30) io.held.clear();
		seconds(env, free < 30 ? free + 2 : 3);
		for (uint32_t ref : { a, c, in, packed }) {
			const SLedgerHash* const h = env.L.hash(ref);
			check(h && h->status == (free < 30 ? HASH_HELD : HASH_UNREADABLE), what + "what is told of file " + std::to_string(ref));
			if (!h || free >= 30) continue;
			check(same(h->hash, ref == c ? big : ref == a ? small : entries[ref == packed].real), what + "its hash");
			// It is asked for 1, 3, 7, 15 and 31 s behind the first time.
			const uint32_t s = free == 1 ? 1 : free == 5 ? 7 : 31;
			check(h->held_ms >= s * 1000 && h->held_ms < s * 1000 + 1300, what + "how long: " + std::to_string(h->held_ms) + " ms");
		}
		if (free >= 30) check(io.held[dir + "a.ltx"] == 6 && io.held[archive] == 12, what + "asked for 6 times in all");
		eq(env.e().Queued(), 0, what + "nothing waits any more");
		env.end();
		eq(env.out.TakeLost(), 0, what + "nothing is lost");
		eq(env.L.hashes.size(), 6, what + "one HASH for each");
	}
	in_time([&] {
		// The file goes away while it waits; and the take ends while others wait: held to the end, and free when the end asks for it.
		CFakeIo io;
		for (const char* name : { "a.ltx", "b.ltx", "c.ltx" }) { add_file(io, dir + name, small, 1000); io.held[dir + name] = 0; }
		SEnv env(io);
		uint32_t ref[3];
		for (int i = 0; i < 3; ++i) ref[i] = env.open(dir + char('a' + i) + ".ltx", kLedgerNoArchive, 0, 26, 26, 1000, nullptr);
		env.idle();
		io.files.erase(dir + "a.ltx");
		seconds(env, 1.4);
		check(env.L.hash(ref[0]) && env.L.hash(ref[0])->status == HASH_UNREADABLE && !env.L.hash(ref[1]), "held and deleted: told when it is asked for again");
		io.held.erase(dir + "c.ltx");
		const ULONGLONG from = GetTickCount64();
		env.end();
		check(GetTickCount64() - from < 300, "held at the end: no long waiting");
		check(env.L.hash(ref[2]) && env.L.hash(ref[2])->status == HASH_HELD && same(env.L.hash(ref[2])->hash, small), "held at the end: the free one has its hash");
		check(env.L.hash(ref[1]) && env.L.hash(ref[1])->status == HASH_STILL_HELD && env.L.hash(ref[1])->held_ms >= 1000, "held at the end: the other one is told as held");
		eq(env.out.TakeLost(), 0, "held at the end: nothing is counted as lost, because a count does not say of what");
		eq(env.e().Queued(), 0, "held at the end: nothing waits behind it");
	});
	in_time([&] {
		// 2000 held files, each of which costs a tenth of a millisecond, beside files that are free.
		CFakeIo io;
		SEnv env(io);
		for (int i = 0; i < 2000; ++i) {
			const std::string name = dir + "h" + std::to_string(i) + ".ltx";
			add_file(io, name, small, 1000);
			io.held[name] = 0;
			env.open(name, kLedgerNoArchive, 0, 26, 26, 1000, nullptr, OPF_START_SCAN);
		}
		io.slow_us = 100;
		int longest = 0, calls = 0;
		while (env.e().Queued() && ++calls < 5000) {
			const ULONGLONG t = GetTickCount64();
			env.idle(kSecond / 5);
			longest = std::max(longest, (int)(GetTickCount64() - t));
		}
		io.slow_us = 0;
		env.end();
		check(longest < 2 * CLedgerEncoder::kRereadMs, "2000 held files: one call takes " + std::to_string(longest) + " ms");
		printf("2000 held files: at most %d ms in one call, all told after %d calls\n", longest, calls);
		int told = 0, often = 0;
		for (const SLedgerHash& h : env.L.hashes) told += h.status == HASH_UNREADABLE;
		for (const auto& h : io.held) often += h.second == 1 + CLedgerEncoder::kHeldTries;
		eq(told, 2000, "2000 held files: all are told in the end");
		eq(often, 2000, "2000 held files: each was asked for as often");
		eq(env.out.TakeLost(), 0, "2000 held files: nothing is lost");
	});
}

// The handle of a long file is closed whenever nobody will ask for the rest of it.
static void test_long_handle()
{
	const std::string dir = "d:\\game\\gamedata\\config\\";
	CFakeIo io;
	io.long_files[dir + "long.ltx"] = 200u << 20;
	const auto open = [&](SEnv& env, const char* name, uint32_t size) { return env.open(dir + name, kLedgerNoArchive, 0, size, size, 1000, nullptr); };
	{
		SEnv env(io);
		open(env, "long.ltx", 200u << 20);
		env.idle();
		check(io.piece_open, "long handle: it is open between two pieces");
		// The end comes to no more than a part of it.
		io.long_files[dir + "long.ltx"] = 1ull << 50;
		env.end();
		check(!io.piece_open, "long handle: closed at the end of the take");
	}
	{
		// It has grown above the limit since the first look.
		io.long_files[dir + "long.ltx"] = 200u << 20;
		SEnv env(io);
		const uint32_t ref = open(env, "long.ltx", 200u << 20);
		env.idle();
		io.long_files[dir + "long.ltx"] = 1ull << 40;
		env.idle();
		env.read();
		check(env.L.hash(ref) && env.L.hash(ref)->status == HASH_UNREADABLE && !io.piece_open, "long handle: closed when the file is too long");
	}
	{
		// A take that never got its end.
		io.long_files[dir + "long.ltx"] = 200u << 20;
		CLedgerEncoder shared(io);
		SEnv env(io, &shared);
		open(env, "long.ltx", 200u << 20);
		env.idle();
		check(io.piece_open, "long handle: open again");
		SEnv other(io, &shared);
		check(!io.piece_open, "long handle: closed at the start of the next take");
	}
	{
		// A take whose file cannot be written any more: the writer asks for nothing but Wipe.
		SEnv env(io);
		const uint32_t ref = open(env, "long.ltx", 200u << 20);
		env.idle();
		check(io.piece_open, "long handle: open once more");
		env.e().Wipe();
		check(!io.piece_open, "long handle: closed when the take is given up");
		for (int i = 0; i < 100 && !env.L.hash(ref); ++i) { env.idle(); env.read(); }
		check(env.L.hash(ref) && env.L.hash(ref)->status == HASH_REREAD, "long handle: whoever goes on behind it begins the file again");
	}
}

// Whatever the account and the PC are called: a name that an archive has, or one of the split tables, stands as it is.
static void test_names_as_they_are()
{
	std::mt19937 r(5);
	const std::string game = "d:\\game\\gamedata\\";
	const std::vector<uint8_t> small = random_bytes(r, 26);
	const std::vector<SMadeEntry> entries = { { "scripts\\gulag_pripyat.script", random_bytes(r, 70), false }, { "config\\default_controls.ltx", random_bytes(r, 80), false } };
	const struct { std::string name; bool archive; } files[] = { { "scripts\\gulag_pripyat.script", false }, { "config\\default_controls.ltx", true }, { "speedrun\\timer.ltx", false }, { "config\\speedrun\\timer.ltx", false },
		{ "config\\timer.ltx", false } };
	CFakeIo io;
	io.archives = { "d:\\game\\gamedata.db0" };
	add_file(io, io.archives[0], make_archive(entries, true), 5000);
	for (const char* user : { "speedrun", "pripyat", "timer" })
	{
		g_user = user;
		g_computer = "config";
		SEnv env(io);
		g_user = g_computer = "";
		for (const auto& f : files)
			env.open(game + f.name, f.archive ? 0 : kLedgerNoArchive, f.archive ? 8 + 70 : 0, f.archive ? 80 : 26, f.archive ? 80 : 26, f.archive ? 0 : 1000, nullptr, OPF_START_SCAN);
		env.open(game + "config\\my_" + user + ".ltx", kLedgerNoArchive, 0, 26, 26, 1000, nullptr);
		env.open(std::string("c:\\users\\") + user + "\\mods\\speedrun\\timer.ltx", kLedgerNoArchive, 0, 26, 26, 1000, nullptr);
		env.end();
		const std::string who = std::string("account ") + user + ": ";
		check(env.L.open_names.size() == 7, who + "all opens");
		if (env.L.open_names.size() != 7) continue;
		for (size_t i = 0; i < 5; ++i) check(env.L.open_names[i] == "$fs_root$\\gamedata\\" + files[i].name, who + env.L.open_names[i]);
		check(env.L.open_names[5] == "$fs_root$\\gamedata\\%pc%\\my_%user%.ltx", who + "a file of the player: " + env.L.open_names[5]);
		check(env.L.open_names[6] == (std::string(user) == "timer" ? "%user%.ltx" : "timer.ltx"), who + "a file outside: " + env.L.open_names[6]);
	}
}

// A module whose name the dictionary does not take is written with another one, and no record is lost.
static void test_module_names()
{
	CFakeIo io;
	const std::string tall(200, 'h');
	const char* const plain[] = { "hook_1_.dll", "libstdc__-6.dll", "a._b.dll", "____.dll", "", "ok.dll" };
	io.module("hook(1).dll", 0, "one");
	io.module("libstdc++-6.dll", 2, "two");
	io.module("a..b.dll", 2, "three");
	io.module("\xF5\xF3\xEA\x3F.dll", 2, "four");
	io.module((tall + ".dll").c_str(), 2, "five");
	io.module("ok.dll", 0, "six");
	SEnv env(io);
	env.idle();
	env.read();
	eq(env.out.TakeLost(), 0, "module names: no record is lost");
	eq(env.out.TakeRefused(), 5, "module names: the changed ones are counted");
	check(env.L.modules.size() == 6, "module names: all of them: " + std::to_string(env.L.modules.size()));
	if (env.L.modules.size() != 6) return;
	for (int i = 0; i < 6; ++i)
	{
		const std::string want = i == 4 ? std::string(97, 'h') + "_-204-_" + std::string(20, 'h') + ".dll" : plain[i];
		check(env.L.module_names[i] == want && env.L.modules[i].renamed == (i != 5), "module names: " + env.L.module_names[i]);
	}
	check(env.L.modules[0].has_hash && same(env.L.modules[0].hash, bytes_of("one")), "module names: the hash is there as ever");
}

// Two modules that differ in nothing but the folder: whoever makes one chooses all the rest.
static void test_modules_alike()
{
	CFakeIo io;
	io.module("overlay.dll", 2, "same");
	io.module("overlay.dll", 2, "same");
	io.modules[1].link_time = io.modules[0].link_time;
	io.modules[1].path.b[31] = 1;
	SEnv env(io);
	env.idle();
	env.read();
	eq(env.L.modules.size(), 2, "modules alike: both are written");
	// A third one later, in the folder of the game.
	io.module("overlay.dll", 0, "same");
	io.modules[2].link_time = io.modules[0].link_time;
	env.idle(61000000);
	env.after_seal();
	env.read();
	check(env.L.modules.size() == 3 && env.L.modules[2].where == 0 && env.L.modules[2].has_hash, "modules alike: the third one, and no other again: " + std::to_string(env.L.modules.size()));
	eq(env.out.TakeLost(), 0, "modules alike: nothing is lost");
}

// A module that is unloaded while the list is made has no file any more. It stands in the take already, or its name alone is told.
static void test_modules_gone()
{
	CFakeIo io;
	io.module("game.dll", 0, "one");
	io.module("wsock32.dll", 1, "two");
	io.module("late.dll", 1, "three");
	for (int i = 0; i < 3; ++i) io.modules[i].path.b[0] = (uint8_t)(i + 1);
	const SLedgerModuleInfo late = io.modules[2];
	io.modules.pop_back();
	SEnv env(io);
	env.idle();
	io.modules.push_back(late);
	for (SLedgerModuleInfo& m : io.modules) {
		m.gone = true;
		m.size = 4096;
		m.link_time = m.mtime = 0;
	}
	io.module_bytes.clear();
	env.enc.Epoch(1, env.out);
	env.idle();
	env.end();
	env.read();
	check(env.L.modules.size() == 3 && env.L.module_names[2] == "late.dll" && env.L.modules[2].where == 1 && !env.L.modules[2].has_hash,
		"modules gone: only the one that the take does not have: " + std::to_string(env.L.modules.size()));
	eq(env.out.TakeLost(), 0, "modules gone: nothing is lost");
	// The next take does not know them.
	SEnv other(io, &env.enc);
	other.idle();
	other.end();
	other.read();
	eq(other.L.modules.size(), 3, "modules gone: the next take has all of them");
}

// Modules without room in the list are lost records, once for a list and not every minute.
static void test_modules_cut()
{
	CFakeIo io;
	io.module("xrCore.dll", 0, "core");
	io.cut = true;
	SEnv env(io);
	env.idle();
	for (int i = 0; i < 3; ++i) { env.idle(61000000); env.after_seal(); }
	env.read();
	check(env.L.modules.size() == 1, "modules cut: what is there is written once");
	eq(env.out.TakeLost(), 1, "modules cut: and it is told");
}

static void test_repeats()
{
	std::mt19937 r(12);
	CFakeIo io;
	const std::string cd = "d:\\game\\gamedata\\config\\misc\\stalker_custom_data.ltx";
	const std::vector<uint8_t> bytes = random_bytes(r, 800);
	const std::string model = "d:\\game\\gamedata\\meshes\\a.ogf";
	add_file(io, model, random_bytes(r, 300000), 77);
	SEnv env(io);
	const uint32_t first = env.open(cd, kLedgerNoArchive, 0, 800, 800, 50, &bytes);
	for (int i = 0; i < 2244; ++i)
		env.open(cd, kLedgerNoArchive, 0, 800, 800, 50, &bytes);
	// A swapped file between two opens: same size and time, other bytes.
	std::vector<uint8_t> swapped = bytes;
	swapped[5] ^= 0xFF;
	const uint32_t second = env.open(cd, kLedgerNoArchive, 0, 800, 800, 50, &swapped);
	env.open(cd, kLedgerNoArchive, 0, 800, 800, 50, &swapped);
	// A re-read class: hashed once per size and time.
	const uint32_t m1 = env.open(model, kLedgerNoArchive, 0, 300000, 300000, 77, nullptr);
	for (int i = 0; i < 9; ++i)
		env.open(model, kLedgerNoArchive, 0, 300000, 300000, 77, nullptr);
	// A start scan entry of a file already open adds nothing; a scan entry of a new file is an OPEN.
	env.open(cd, kLedgerNoArchive, 0, 800, 800, 50, nullptr, OPF_START_SCAN);
	const uint32_t scan = env.open("d:\\game\\gamedata\\config\\scanned.ltx", kLedgerNoArchive, 0, 10, 10, 9, nullptr, OPF_START_SCAN);
	add_file(io, "d:\\game\\gamedata\\config\\scanned.ltx", random_bytes(r, 10), 9);
	env.idle(1);			// the first count is older than a second by now
	env.read();
	eq(env.L.opens_of("$fs_root$\\gamedata\\config\\misc\\stalker_custom_data.ltx"), 2, "two OPEN: the first, and the swapped bytes");
	eq(env.L.repeat(first), 2244, "REPEAT of the first");
	eq(env.L.repeat(second), 1, "REPEAT of the swapped");
	check(env.L.repeats.size() == 3, "one REPEAT per file: " + std::to_string(env.L.repeats.size()));
	eq(env.L.repeat(m1), 9, "REPEAT of the re-read file");
	eq(env.io.hash_files, 2, "the re-read file and the scanned file hashed once each");
	check(env.L.open(scan) && (env.L.open(scan)->flags & OPF_START_SCAN), "scan entry OPEN with its flag");
	check(env.L.hash(scan) && env.L.hash(scan)->status == HASH_REREAD, "scan entry re-read");
	// A count waits about a second for its REPEAT.
	env.open(cd, kLedgerNoArchive, 0, 800, 800, 50, &swapped);
	const size_t before = env.L.repeats.size();
	env.idle(500000);
	env.read();
	eq(env.L.repeats.size(), before, "no REPEAT half a second after the count");
	env.idle(600000);
	env.read();
	eq(env.L.repeats.size(), before + 1, "REPEAT a second after the count");
	eq(env.L.repeat(second), 2, "REPEAT of the swapped, both");
	// Changed time: a new OPEN.
	const uint32_t later = env.open(cd, kLedgerNoArchive, 0, 800, 800, 54, &bytes);
	env.open(cd, kLedgerNoArchive, 0, 800, 800, 54, &bytes);
	env.end();
	check(env.L.open(later) != nullptr, "new time: new OPEN");
	eq(env.L.repeat(later), 1, "REPEAT at the take end");
	eq(env.L.bad, 0, "records that decode");
	// REPEAT after its OPEN.
	for (size_t i = 0; i < env.L.order.size(); ++i)
		if (env.L.order[i].first == 6) {
			bool seen = false;
			for (size_t k = 0; k < i; ++k) seen = seen || (env.L.order[k].first == 1 && env.L.order[k].second == env.L.order[i].second);
			check(seen, "REPEAT after its OPEN");
		}
}

static void test_copies_lost()
{
	std::mt19937 r(13);
	CFakeIo io;
	const std::string a = "d:\\game\\gamedata\\config\\a.ltx", b = "d:\\game\\gamedata\\config\\b.ltx", c = "d:\\game\\gamedata\\config\\c.ltx";
	const std::vector<uint8_t> ab = random_bytes(r, 600000), bb = random_bytes(r, 100), cb = random_bytes(r, 100);
	add_file(io, a, ab, 1);
	add_file(io, b, bb, 1);
	add_file(io, c, cb, 1);
	SEnv env(io);
	// a: the first piece came, then the blob path was full: LF_ABORT.
	const uint32_t ra = env.open(a, kLedgerNoArchive, 0, 600000, 600000, 1, &ab, 0, kBlobPiece, false);
	env.e().Blob(env.blob, ab.data(), kBlobPiece, false, env.out);
	SLedgerFactAbort abort = { env.blob };
	env.e().Fact(LF_ABORT, env.now, &abort, sizeof(abort), env.out);
	env.e().Blob(env.blob, ab.data() + kBlobPiece, kBlobPiece, false, env.out);	// late piece: ignored
	// b: the abort was lost too; after 2 s it is re-read.
	const uint32_t rb = env.open(b, kLedgerNoArchive, 0, 100, 100, 1, &bb, 0, kBlobPiece, false);
	// c: a piece for nobody, and more bytes than the file has.
	env.e().Blob(999999, cb.data(), 100, true, env.out);
	const uint32_t rc = env.open(c, kLedgerNoArchive, 0, 50, 50, 1, &cb, 0, kBlobPiece, false);
	env.e().Blob(env.blob, cb.data(), 100, true, env.out);
	eq(env.e().Waiting(), 1, "b still waits");
	env.idle(1000000);
	eq(env.e().Waiting(), 1, "b waits up to 2 s");
	env.idle(1500000);
	eq(env.e().Waiting(), 0, "b given up");
	env.end();
	const SLedgerHash* h = env.L.hash(ra);
	check(h && h->status == HASH_REREAD && same(h->hash, ab), "aborted copy: re-read");
	h = env.L.hash(rb);
	check(h && h->status == HASH_REREAD, "copy without its pieces: re-read");
	h = env.L.hash(rc);
	check(h && h->status == HASH_CHANGED, "too many bytes: re-read, and the disk has another size");
	eq(env.L.hashes.size(), 3, "three HASH");
	// The take end finishes copies that still wait.
	SEnv e2(io);
	const uint32_t rd = e2.open(b, kLedgerNoArchive, 0, 100, 100, 1, &bb, 0, kBlobPiece, false);
	e2.end();
	check(e2.L.hash(rd) && e2.L.hash(rd)->status == HASH_REREAD, "waiting copy finished at the take end");
	// More than kHashers files in pieces at the same time: the rest are re-read.
	SEnv e3(io);
	std::vector<uint32_t> refs;
	std::vector<uint32_t> blobs;
	for (int i = 0; i < CLedgerEncoder::kHashers + 2; ++i) {
		refs.push_back(e3.open(a, kLedgerNoArchive, 0, 600000, 600000, 1 + i, &ab, 0, kBlobPiece, false));
		blobs.push_back(e3.blob);
	}
	for (uint32_t id : blobs) e3.e().Blob(id, ab.data(), kBlobPiece, false, e3.out);
	for (int part = 1; part < 3; ++part)
		for (uint32_t id : blobs) {
			const size_t at = (size_t)part * kBlobPiece, n = std::min((size_t)kBlobPiece, ab.size() - at);
			e3.e().Blob(id, ab.data() + at, (uint32_t)n, part == 2, e3.out);
		}
	e3.end();
	int exact = 0, changed = 0;
	for (uint32_t x : refs) {
		const SLedgerHash* hh = e3.L.hash(x);
		if (hh && hh->status == HASH_EXACT && same(hh->hash, ab)) ++exact;
		if (hh && hh->status == HASH_CHANGED) ++changed;		// other mtime than the disk
	}
	eq(exact, CLedgerEncoder::kHashers, "exact as many as there are hashers");
	eq(changed, 2, "the others re-read");
}

static void test_save_config()
{
	std::mt19937 r(14);
	CFakeIo io;
	SEnv env(io);
	const std::string name = "c:\\appdata\\savedgames\\run1.sav";
	const std::vector<uint8_t> stored = random_bytes(r, 700000);
	const uint32_t raw = 2500000;
	std::vector<uint8_t> f(sizeof(SLedgerFactSave) + name.size());
	SLedgerFactSave s;
	s.ref = ++env.ref;
	s.blob = ++env.blob;
	s.stored = (uint32_t)stored.size();
	s.raw = raw;
	s.len[0] = (uint16_t)name.size();
	memcpy(f.data(), &s, sizeof(s));
	memcpy(f.data() + sizeof(s), name.data(), name.size());
	env.e().Fact(LF_SAVE, 5000, f.data(), (uint32_t)f.size(), env.out);
	const uint8_t head[4] = { raw & 0xFF, (raw >> 8) & 0xFF, (raw >> 16) & 0xFF, raw >> 24 };
	env.e().Blob(s.blob, head, 4, false, env.out);
	env.pieces(s.blob, stored, kBlobPiece);
	std::vector<uint8_t> file(head, head + 4);
	file.insert(file.end(), stored.begin(), stored.end());

	// The configuration: run 1 complete, run 2 misses a piece, run 3 complete with an empty last piece.
	auto cfg = [&](uint32_t run, uint32_t seq, bool last, const std::string& bytes) {
		std::vector<uint8_t> v(sizeof(SLedgerFactConfig) + bytes.size());
		SLedgerFactConfig c = { run, seq, last ? 1u : 0u, 0 };
		memcpy(v.data(), &c, sizeof(c));
		memcpy(v.data() + sizeof(c), bytes.data(), bytes.size());
		env.e().Fact(LF_CONFIG, 6000, v.data(), (uint32_t)v.size(), env.out);
	};
	struct SSink : ISrmConfigSink
	{
		std::string calls;
		void ConfigPiece(bool first, const void* bytes, uint32_t n, uint64_t) override { calls += (first ? "<" : "+") + std::to_string(n) + (n ? *(const char*)bytes : '-'); }
		void ConfigEnd(const SSha256* hash) override { calls += hash ? ">" : "!"; if (hash) last = *hash; }
		SSha256 last;
	} sink;
	env.e().SetConfigSink(&sink);
	cfg(1, 0, false, std::string("actor\0health\0" "1\0", 15));
	cfg(1, 1, true, std::string("weapon\0ammo\0" "5\0", 14));
	cfg(2, 0, false, "x");
	cfg(2, 2, true, "y");
	cfg(3, 0, false, "abc");
	cfg(3, 1, true, "");
	env.end();
	eq(env.L.saves.size(), 1, "EVT SAVE_WRITTEN");
	if (env.L.saves.size()) {
		eq(env.L.saves[0].open_ref, s.ref, "save open reference");
		eq(env.L.saves[0].raw, raw, "save raw");
		eq(env.L.saves[0].stored, stored.size(), "save stored");
		check(env.L.save_names[0] == "$app_data_root$\\savedgames\\run1.sav" || env.L.save_names[0].find("run1.sav") != std::string::npos,
		      "save name: " + env.L.save_names[0]);
	}
	const SLedgerOpen* o = env.L.open(s.ref);
	check(o && o->cls == FC_SAVE && (o->flags & OPF_WRITTEN) && o->size == file.size() && o->archive == 0, "save OPEN");
	const SLedgerHash* h = env.L.hash(s.ref);
	check(h && h->status == HASH_EXACT && same(h->hash, file), "save hashed as the file on disk");
	eq(env.L.configs.size(), 2, "two complete runs of the configuration");
	check(sink.calls == "<15a+14w><1x!<3a+0->" && same(sink.last, bytes_of("abc")), "the sink gets every piece: " + sink.calls);
	if (env.L.configs.size() == 2) {
		const std::string run1 = std::string("actor\0health\0" "1\0", 15) + std::string("weapon\0ammo\0" "5\0", 14);
		check(same(env.L.configs[0].hash, bytes_of(run1)), "configuration hash over the pieces");
		check(same(env.L.configs[1].hash, bytes_of("abc")), "configuration hash of run 3");
	}
}

static void test_modules_later()
{
	CFakeIo io;
	io.module("xrCore.dll", 0, "core");
	SEnv env(io);
	env.idle();
	env.read();
	eq(env.L.modules.size(), 1, "module list at the take start");
	io.module("overlay.dll", 2, "overlay");
	env.idle(30000000);
	env.read();
	eq(env.L.modules.size(), 1, "no new check before 60 s");
	env.idle(31000000);
	env.read();
	eq(env.L.modules.size(), 1, "the check does not run in the cycle before a seal (D.3)");
	env.after_seal();
	env.read();
	eq(env.L.modules.size(), 2, "the new module after 60 s, behind a seal");
	if (env.L.modules.size() == 2) check(env.L.module_names[1] == "overlay.dll" && env.L.modules[1].has_hash, "new module written alone");
	env.e().Epoch(1, env.out);
	env.idle();
	env.after_seal();
	env.end();
	eq(env.L.modules.size(), 4, "the whole list again after an epoch");
}

// ---------------------------------------------------------------------------------------------
// The hook through the real ring and blob path, then into the encoder
// ---------------------------------------------------------------------------------------------

static bool ring_push(uint16_t type, uint64_t qpc, const void* a, uint32_t na, const void* b, uint32_t nb)
{
	return RingPush(type, qpc, a, na, b, nb);
}

// Everything in the ring and the blob path goes to the encoder, as the writer's cycle does it.
static void pump(SEnv& env)
{
	const uint64_t limit = BlobHead();
	SRingBatch batch;
	RingSwap(batch);
	SRingRecord rec;
	const uint8_t* p;
	while (RingNext(batch, rec, p)) {
		if (rec.type >= RT_LEDGER && rec.type < RT_LEDGER + 256)
			env.e().Fact(rec.type, env.now += 10, p, rec.len, env.out);
	}
	uint32_t ref, n;
	const uint8_t* bytes;
	bool last;
	while (BlobFront(limit, ref, bytes, n, last)) {
		env.e().Blob(ref, bytes, n, last, env.out);
		BlobPop();
	}
}

static void test_hook()
{
	std::mt19937 r(15);
	SLedgerHook h;
	memset(&h, 0, sizeof(h));
	h.push = ring_push;
	strcpy_s(h.app_data_root, "c:\\appdata\\");
	h.root_n = strlen(h.app_data_root);
	// Without the ring nothing goes in.
	const std::vector<uint8_t> small = random_bytes(r, 3000);
	eq(LedgerOpen(h, 1, "d:\\game\\gamedata\\config\\a.ltx", kLedgerNoArchive, 0, 3000, 3000, 0, small.data(), 3000, 0), 0, "no ring: refused");

	check(RingOpen(nullptr), "RingOpen");
	CFakeIo io;
	SEnv env(io);
	const std::vector<uint8_t> big = random_bytes(r, 900000), model = random_bytes(r, 200000), texture = random_bytes(r, 50000);
	std::vector<uint8_t> save_bytes = random_bytes(r, 300000);
	h.ref = 0;
	const uint32_t r1 = LedgerOpen(h, RingStamp(), "d:\\game\\gamedata\\config\\a.ltx", kLedgerNoArchive, 0, 3000, 3000, 0, small.data(), 3000, 0);
	const uint32_t r2 = LedgerOpen(h, RingStamp(), "d:\\game\\gamedata\\config\\big.ltx", kLedgerNoArchive, 0, 900000, 900000, 0, big.data(), 900000, 0);
	const uint32_t r3 = LedgerOpen(h, RingStamp(), "d:\\game\\gamedata\\meshes\\m.ogf", kLedgerNoArchive, 0, 200000, 200000, 0, model.data(), 200000, 0);
	const uint32_t r4 = LedgerOpen(h, RingStamp(), "d:\\game\\gamedata\\textures\\t.dds", kLedgerNoArchive, 0, 50000, 50000, 0, texture.data(), 50000, 0);
	const uint32_t r5 = LedgerOpen(h, RingStamp(), "d:\\game\\gamedata\\levels\\l01\\level.spawn", kLedgerNoArchive, 0, 10, 10, 0, nullptr, 0, OPF_STREAM);
	const uint32_t r6 = LedgerSave(h, RingStamp(), "c:\\appdata\\savedgames\\s.sav", save_bytes.data(), (uint32_t)save_bytes.size(), 999);
	const uint32_t r7 = LedgerOpen(h, RingStamp(), "c:\\appdata\\user.ltx", kLedgerNoArchive, 0, 1500000, 1500000, 0, big.data(), 1500000 > big.size() ? (uint32_t)big.size() : 0, 0);
	check(r1 == 1 && r2 == 2 && r3 == 3 && r4 == 4 && r5 == 5 && r6 == 6 && r7 == 7, "references rise from 1");
	add_file(io, "d:\\game\\gamedata\\levels\\l01\\level.spawn", random_bytes(r, 10), 0);
	pump(env);
	env.end();
	const SLedger& L = env.L;
	check(L.hash(r1) && L.hash(r1)->status == HASH_EXACT && same(L.hash(r1)->hash, small), "hook: config copied, exact");
	check(L.hash(r2) && L.hash(r2)->status == HASH_EXACT && same(L.hash(r2)->hash, big), "hook: 900 KB config in pieces, exact");
	check(L.hash(r3) && L.hash(r3)->status == HASH_EXACT && same(L.hash(r3)->hash, model), "hook: model of 200 KB copied");
	check(!L.hash(r4) && L.open(r4) && L.open(r4)->cls == FC_TEXTURE, "hook: texture named only");
	check(L.open(r5) && (L.open(r5)->flags & OPF_STREAM) && L.hash(r5) && L.hash(r5)->status == HASH_REREAD, "hook: stream re-read");
	std::vector<uint8_t> save_file = { 999 & 0xFF, 999 >> 8, 0, 0 };
	save_file.insert(save_file.end(), save_bytes.begin(), save_bytes.end());
	check(L.hash(r6) && L.hash(r6)->status == HASH_EXACT && same(L.hash(r6)->hash, save_file), "hook: save copied with its size word");
	check(L.open(r7) && L.open(r7)->cls == FC_CONSOLE, "hook: console configuration class");
	eq(BlobRefused(), 0, "nothing refused");

	// A full blob path: the file is refused, LF_ABORT follows, the OPEN still comes and the hash is a re-read.
	{
		const std::vector<uint8_t> filler(kBlobPiece, 1);
		uint32_t pushed = 0;
		for (uint32_t piece : { (uint32_t)kBlobPiece, 1024u, 0u })
			while (BlobPush(0x7FFFFFFF, filler.data(), piece, false)) ++pushed;
		check(pushed > 0, "blob path filled");
		SEnv e2(io);
		add_file(io, "d:\\game\\gamedata\\config\\full.ltx", small, 0);
		const uint32_t rf = LedgerOpen(h, RingStamp(), "d:\\game\\gamedata\\config\\full.ltx", kLedgerNoArchive, 0, 3000, 3000, 0, small.data(), 3000, 0);
		check(rf != 0, "open with a full blob path still recorded");
		pump(e2);
		e2.end();
		check(e2.L.hash(rf) && e2.L.hash(rf)->status == HASH_REREAD && same(e2.L.hash(rf)->hash, small), "full blob path: re-read");
	}
	RingClose();
}

// ---------------------------------------------------------------------------------------------
// The cost of the hook in a load of 6000 opens (S4: Cordon full load 5917 opens, 2908 of them configuration with 4.9 MB,
// 2245 of one file; 120 scripts with 1.5 MB; 151 models with 53.6 MB; 742 textures; 1699 sounds)
// ---------------------------------------------------------------------------------------------

static volatile long g_stop = 0;

static DWORD WINAPI drain_thread(void*)
{
	// The writer empties ring and blob path every few milliseconds.
	while (!g_stop) {
		const uint64_t limit = BlobHead();
		SRingBatch batch;
		RingSwap(batch);
		SRingRecord rec;
		const uint8_t* p;
		while (RingNext(batch, rec, p)) {}
		uint32_t ref, n;
		const uint8_t* bytes;
		bool last;
		while (BlobFront(limit, ref, bytes, n, last)) BlobPop();
		Sleep(5);
	}
	return 0;
}

static void test_cost()
{
	struct SKind { const char* folder; const char* ext; int count; uint32_t size; };
	const SKind kinds[] = {
		{ "config\\misc\\", ".ltx", 2245, 900 },		// stalker_custom_data.ltx
		{ "config\\", ".ltx", 663, 4300 },
		{ "scripts\\", ".script", 120, 12500 },
		{ "meshes\\", ".ogf", 151, 355000 },			// most of them over 256 KiB: not copied
		{ "textures\\", ".dds", 742, 275000 },
		{ "sounds\\", ".ogg", 1699, 42000 },
		{ "levels\\l01_escape\\", ".spawn", 11, 100000 },
		{ "", ".txt", 369, 17000 },
	};
	std::mt19937 r(16);
	// The bytes of each open lie somewhere in 256 MiB, as the game's readers do: cold for the cache.
	const size_t pool = 256u << 20;
	uint8_t* data = (uint8_t*)VirtualAlloc(nullptr, pool, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
	check(data != nullptr, "memory for the cost");
	if (!data) return;
	for (size_t i = 0; i < pool; i += 4096) data[i] = (uint8_t)r();
	struct SOne { std::string name; uint32_t size; size_t at; };
	std::vector<SOne> opens;
	for (const SKind& k : kinds)
		for (int i = 0; i < k.count; ++i) {
			SOne o;
			o.name = std::string("d:\\games\\s.t.a.l.k.e.r\\gamedata\\") + k.folder + (k.count == 2245 ? std::string("stalker_custom_data") : "file_" + std::to_string(i)) + k.ext;
			o.size = k.size / 2 + (uint32_t)(r() % k.size);
			o.at = (size_t)(((uint64_t)r() << 12) % (pool - o.size));
			if (k.count == 2245) {		// one file: the same bytes at every open
				o.size = 900;
				o.at = 0;
			}
			opens.push_back(o);
		}
	std::shuffle(opens.begin(), opens.end(), r);
	SLedgerHook h;
	memset(&h, 0, sizeof(h));
	h.push = ring_push;
	strcpy_s(h.app_data_root, "c:\\appdata\\");
	h.root_n = strlen(h.app_data_root);
	LARGE_INTEGER f;
	QueryPerformanceFrequency(&f);
	auto us_since = [&](const LARGE_INTEGER& a) { LARGE_INTEGER b; QueryPerformanceCounter(&b); return (double)(b.QuadPart - a.QuadPart) * 1e6 / (double)f.QuadPart; };

	// 1. The hook beside a thread that empties ring and blob path every 5 ms, as the writer does.
	in_time([&] {
		h.ref = 0;
		check(RingOpen(nullptr), "RingOpen for the cost");
		const uint32_t refused_before = BlobRefused();
		g_stop = 0;
		HANDLE th = CreateThread(nullptr, 0, drain_thread, nullptr, 0, nullptr);
		SetThreadPriority(th, THREAD_PRIORITY_TIME_CRITICAL);
		std::vector<double> us;
		us.reserve(opens.size());
		uint64_t copied = 0;
		for (const SOne& o : opens) {
			LARGE_INTEGER a;
			QueryPerformanceCounter(&a);
			LedgerOpen(h, (uint64_t)a.QuadPart, o.name.c_str(), kLedgerNoArchive, 0, o.size, o.size, 0, data + o.at, o.size, 0);
			us.push_back(us_since(a));
			const uint8_t cls = LedgerClass(o.name.c_str(), o.name.size(), h.app_data_root, h.root_n, &h.content);
			if (o.size <= LedgerCopyLimit(cls)) copied += o.size;
		}
		g_stop = 1;
		WaitForSingleObject(th, INFINITE);
		CloseHandle(th);
		std::vector<double> sorted = us;
		std::sort(sorted.begin(), sorted.end());
		double sum = 0;
		for (double x : us) sum += x;
		printf("  hook, %u opens, %.1f MB copied: total %.2f ms, mean %.2f us, p50 %.2f, p99 %.2f, max %.1f us; files refused %u\n",
		       (unsigned)us.size(), copied / 1e6, sum / 1000.0, sum / us.size(), sorted[sorted.size() / 2], sorted[sorted.size() * 99 / 100],
		       sorted.back(), BlobRefused() - refused_before);
		eq(us.size(), 6000, "6000 opens");
		check(sum / 1000.0 < 50.0, "the hook costs a load of 6000 opens less than 50 ms in all");
		eq(BlobRefused() - refused_before, 0, "no file refused with a writer that keeps up");
		RingClose();
	});

	// 2. The writer's side of the same load: the encoder hashes the copies and counts the repeats (re-reads of the
	// files over the limit are disk work and not part of this number).
	check(RingOpen(nullptr), "RingOpen for the writer's cost");
	CFakeIo io;
	SEnv env(io);
	double writer_us = 0;
	h.ref = 0;
	for (size_t i = 0; i < opens.size(); ++i) {
		const SOne& o = opens[i];
		LedgerOpen(h, RingStamp(), o.name.c_str(), kLedgerNoArchive, 0, o.size, o.size, 0, data + o.at, o.size, 0);
		if (i % 200 == 199 || i + 1 == opens.size()) {
			LARGE_INTEGER a;
			QueryPerformanceCounter(&a);
			pump(env);
			writer_us += us_since(a);
		}
	}
	env.end();
	printf("  writer, the same load: %.1f ms; %u OPEN, %u HASH exact, %u REPEAT\n", writer_us / 1000.0, (unsigned)env.L.opens.size(),
	       (unsigned)std::count_if(env.L.hashes.begin(), env.L.hashes.end(), [](const SLedgerHash& x) { return x.status == HASH_EXACT; }),
	       (unsigned)env.L.repeats.size());
	check(env.L.opens.size() < 6000 - 2000, "the repeat count removes the opens of stalker_custom_data.ltx");
	RingClose();
	VirtualFree(data, 0, MEM_RELEASE);
}

int main(int argc, char** argv)
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
	printf("x87 at 24 bits\n");
#endif
	test_classes();
	test_archive();
	if (argc > 1)
		test_real_archives(argv[1]);
	test_statuses();
	test_big_entry();
	test_alike_entries();
	test_slow_files();
	test_long_handle();
	test_held_files();
	test_names_as_they_are();
	test_module_names();
	test_modules_alike();
	test_modules_cut();
	test_modules_gone();
	test_repeats();
	test_copies_lost();
	test_save_config();
	test_modules_later();
	test_hook();
	test_cost();
	if (g_fail) {
		printf("%d of %d checks failed\n", g_fail, g_checks);
		return 1;
	}
	printf("all ok, %d checks\n", g_checks);
	return 0;
}
