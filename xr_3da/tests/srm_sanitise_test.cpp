// Standalone unit test of srm_demo/rec/SrmSanitise (not part of any vcxproj). From Git Bash at the root of the
// repository, plain and with the arithmetic of the game:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_sanitise_test ../srm_demo/rec/SrmSanitise.cpp ../srm_demo/format/SrmCodec.cpp"
//   ... and the same line with /O2 /arch:SSE /fp:fast /DSRM_TEST_X87_24
#include "srm_demo/rec/SrmSanitise.h"
#include "srm_demo/format/SrmRecords.h"

#include <float.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

using namespace srmd;

static int g_fail = 0, g_checks = 0;

static void check(bool ok, const std::string& what)
{
	++g_checks;
	if (ok) return;
	printf("FAIL: %s\n", what.c_str());
	++g_fail;
}

static void is(const std::string& got, const std::string& want, const std::string& what)
{
	check(got == want, what + ": [" + got + "], expected [" + want + "]");
}

static SPrivacyNames names(const char* user, const char* pc, const char* data = "C:\\Users\\Marek\\Documents\\STALKER-SHOC\\",
	const char* root = "D:\\Games\\S.T.A.L.K.E.R")
{
	SPrivacyNames n = SPrivacyNames();
	strcpy_s(n.user, user);
	strcpy_s(n.computer, pc);
	strcpy_s(n.app_data_root, data);
	strcpy_s(n.fs_root, root);
	return n;
}

static std::string kind(const SPrivacyNames& n, uint8_t k, const std::string& s)
{
	char out[kMaxTextBytes + 8];
	memset(out, '#', sizeof(out));
	size_t written = 777;
	// The input ends exactly where its block ends, so that the address sanitizer sees a read behind it.
	std::vector<char> in(s.begin(), s.end());
	if (!TreatByKind(n, k, in.data(), in.size(), out, written)) return "<refused>";
	check(written <= kMaxTextBytes && out[kMaxTextBytes] == '#', "no byte behind the buffer");
	return std::string(out, written);
}

static std::string text(const SPrivacyNames& n, const std::string& s) { return kind(n, DK_TEXT, s); }
static std::string file(const SPrivacyNames& n, const std::string& s) { return kind(n, DK_FILE, s); }

static void test_names()
{
	// Accounts that are words of the game: no asset name changes.
	const char* const users[] = { "stalker", "a", "bar", "ak74", "Level" };
	const struct { uint8_t kind; const char* s; } assets[] = {
		{ DK_VISUAL, "actors\\stalker\\stalker_bandit_1.ogf" }, { DK_VISUAL, "a" }, { DK_SECTION, "stalker" },
		{ DK_SECTION, "wpn_ak74" }, { DK_TEXTURE, "ui\\ui_bar" }, { DK_TEXTURE, "act\\act_stalker" }, { DK_FONT, "ui_font_letterica_16" },
		{ DK_SOUND, "weapons\\ak74_shot" }, { DK_PARTICLE, "anomaly2\\electra2_blast" }, { DK_LEVEL, "l05_bar" },
		{ DK_NAME, "default" }, { DK_COMMAND, "srm_demos_record" }, { DK_COMMAND, "+trail" }, { DK_MODULE, "XR_3DA.exe" }, { DK_LEVEL, "bar" },
	};
	for (const char* u : users)
		for (const auto& a : assets) is(kind(names(u, "stalker"), a.kind, a.s), a.s, std::string("asset name, account ") + u);

	const SPrivacyNames n = names("marek", "PC");
	for (uint8_t k = DK_VISUAL; k <= DK_MODULE; ++k)
	{
		is(kind(n, k, "marek"), "marek", "a name is never changed");
		// Those that stand in records of evidence get another name, so that no record is lost.
		const bool other = k == DK_SECTION || k == DK_LEVEL || k == DK_NAME || k == DK_MODULE;
		is(kind(n, k, ""), "<refused>", "no name");
		const struct { const char *bad, *plain; } bads[] = { { "..\\x", "._\\x" }, { "a\\..\\b", "a\\._\\b" }, { "a..b", "a._b" }, { "a...b", "a._.b" }, { "c:\\x", "c_\\x" }, { "\\x", "_x" }, { "/x", "_x" },
			{ "a:b", "a_b" }, { "$user$x", "_user_x" }, { "a\tb", "a_b" }, { "a%b", "a_b" }, { "a\"b", "a_b" }, { "\xE0", "_" }, { "hook(1).dll", "hook_1_.dll" } };
		for (const auto& b : bads)
			is(kind(n, k, b.bad), other ? b.plain : "<refused>", std::string("name ") + b.bad);
		is(kind(n, k, "a+b"), k == DK_COMMAND ? "a+b" : other ? "a_b" : "<refused>", "a plus only in a command");
		is(kind(n, k, "A-Z/a.b\\0 9_"), "A-Z/a.b\\0 9_", "every allowed character");
		is(kind(n, k, std::string(128, 'x')), std::string(128, 'x'), "128 bytes");
		is(kind(n, k, std::string(129, 'x')), other ? std::string(97, 'x') + "_-129-_" + std::string(24, 'x') : "<refused>", "129 bytes");
		is(kind(n, k, std::string(300, 'x') + ").dll"), other ? std::string(97, 'x') + "_-305-_" + std::string(19, 'x') + "_.dll" : "<refused>", "a long one keeps its end");
		is(kind(n, k, std::string("a\0b", 3)), other ? "a_b" : "<refused>", "a NUL in a name");
	}
	is(kind(n, 0, "x"), "<refused>", "kind 0");
	is(kind(n, DK_SAVE + 1, "x"), "<refused>", "an unknown kind");
}

// Whatever comes in: what comes out is a name.
static void test_plain_names()
{
	uint32_t seed = 5;
	auto next = [&](uint32_t k) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % k; };
	for (int i = 0; i < 100000; ++i)
	{
		std::string in;
		for (uint32_t k = 1 + next(i % 5 ? 8 : 400); k; --k) in += next(3) ? "ab.\\/-_+#"[next(10)] : char(next(256));
		const uint8_t k = uint8_t(DK_VISUAL + next(10));
		char out[kMaxNameBytes + 8];
		memset(out, '#', sizeof(out));
		const size_t n = PlainName(k, in.data(), in.size(), out);
		if (n > kMaxNameBytes || out[kMaxNameBytes] != '#' || !DictNameOk(k, out, n)) { check(false, "no name comes out of [" + in + "]: [" + std::string(out, n) + "]"); break; }
		if (DictNameOk(k, in.data(), in.size()) && std::string(out, n) != in) { check(false, "a name is changed: [" + in + "]"); break; }
	}
}

// A file whose name everybody has: only the folders are treated.
static void test_known_files()
{
	const auto known = [](const SPrivacyNames& n, const std::string& s) { char out[kMaxTextBytes]; return std::string(out, TreatKnownPath(n, s.data(), s.size(), out, sizeof(out))); };
	const SPrivacyNames n = names("pripyat", "config");
	is(known(n, "gamedata\\config\\gulag_pripyat.script"), "gamedata\\config\\gulag_pripyat.script", "a known name");
	is(file(n, "gamedata\\config\\gulag_pripyat.script"), "gamedata\\%pc%\\gulag_%user%.script", "the same of any file");
	is(known(n, "D:\\Games\\S.T.A.L.K.E.R\\gamedata\\config\\a.ltx"), "$fs_root$\\gamedata\\config\\a.ltx", "below the folder of the game");
	is(known(n, "C:\\Users\\pripyat\\private\\a.ltx"), "a.ltx", "folders outside of it stay out");
}

static void test_text()
{
	const SPrivacyNames n = names("Marek", "HOME-PC");
	const struct { const char* s; uint32_t changed; } counted[] = { { "", 0 }, { "a = b, runnery", 0 }, { "a runner, (runner) home-pc", 3 }, { "%user%", 0 },
		{ "x = E:\\secret\\my.ltx, runner", 2 }, { "E:\\runner\\runner.ltx F:\\z\\b.ltx", 2 }, { "e:\\", 1 } };
	for (const auto& c : counted) {
		char out[2048];
		uint32_t changed = 99;
		TreatText(names("runner", "home-pc"), c.s, strlen(c.s), out, sizeof(out), &changed);
		check(changed == c.changed, std::string("places that change: ") + c.s + ": " + std::to_string(changed));
	}
	is(text(n, ""), "", "empty");
	is(text(n, "marek"), "%user%", "the whole text");
	is(text(n, "MAREK_quicksave"), "%user%_quicksave", "a save name with the account");
	is(kind(n, DK_SAVE, "marek_quicksave"), "%user%_quicksave", "kind save name");
	is(kind(n, DK_SAVE, "before the jump 3"), "before the jump 3", "a save name as typed");
	is(text(n, "mareky xmarek marek7 7marek"), "mareky xmarek marek7 7marek", "no whole token");
	is(text(n, "a marek, (marek) home-pc/home-pcs"), "a %user%, (%user%) %pc%/home-pcs", "several tokens");
	is(text(n, "marekmarek marek\xE0"), "marekmarek marek\xE0", "a Russian letter is a letter");
	is(text(names("al", "xy"), "al xy"), "al xy", "names of 2 characters are left alone");
	is(text(names("bob", "bob"), "bob"), "%user%", "both names equal");
	is(text(names("user", "app"), "user app %user%"), "%user% %pc% %%user%%", "the result is not treated again");
	is(text(names("\xC8\xE2\xE0\xED", ""), "\xE8\xE2\xE0\xED: \xC8\xC2\xC0\xCD\xE0"), "%user%: \xC8\xC2\xC0\xCD\xE0", "Russian capitals");
	is(text(names("john smith", ""), "by John Smith."), "by %user%.", "an account with a space");
	is(text(names("", ""), "marek"), "marek", "no names known");

	is(text(n, "load C:\\Users\\Marek\\Documents\\STALKER-SHOC\\savedgames\\marek_a.sav now"),
		"load $app_data_root$\\savedgames\\%user%_a.sav now", "a path below the data folder");
	is(text(n, "d:/games/s.t.a.l.k.e.r/bin/x.exe"), "$fs_root$\\bin/x.exe", "slashes and capitals do not matter");
	is(text(n, "-ltx \"C:\\Users\\Other Man\\my user.ltx\" -x"), "-ltx \"my user.ltx\" -x", "a path in quotes");
	is(text(n, "cfg_load E:\\secret folder\\sub\\my.ltx"), "cfg_load my.ltx", "a path with a space");
	is(text(n, "E:\\x y\\a.ltx F:\\z\\b.ltx"), "a.ltx b.ltx", "two paths");
	is(text(n, "\\\\server\\share\\x.ltx"), "x.ltx", "a network path");
	is(text(n, "D:\\\\other\\\\x.ltx"), "x.ltx", "separators written twice");
	is(text(n, "(E:\\a\\b.ltx|rest)"), "(b.ltx|rest)", "an end that cannot be part of a path");
	is(text(names("john smith", ""), "C:\\Users\\John Smith"), "%user%", "the home folder of an account with a space");
	is(text(names("john smith", ""), "C:\\Users\\John Smith is here"), "%user% is here", "and a text behind it");
	is(text(names("", "", "C:\\My Data", ""), "C:\\My Data"), "$app_data_root$", "the folder itself");
	is(text(names("", "", "C:\\My Data", ""), "C:\\My Data2\\x"), "x", "a folder that only starts like it");
	is(text(n, "http://example.org/a ratio 4:3 x:y"), "http://example.org/a ratio 4:3 x:y", "no paths");
	is(text(n, "C:\\Users\\marek\\"), "%user%", "a folder with a separator at its end");
	is(text(n, "E:\\"), "E:", "a drive alone");

	is(text(n, std::string(260, 'x')), std::string(260, 'x'), "260 bytes");
	is(text(n, std::string(261, 'x')), std::string(257, 'x') + "...", "261 bytes");
	is(text(n, std::string(5000, 'x')), std::string(257, 'x') + "...", "5000 bytes");
	std::string many;
	for (int i = 0; i < 100; ++i) many += "pc1 ";
	is(text(names("", "pc1"), many).substr(0, 10), "%pc% %pc% ", "a text that grows");
	check(text(names("", "pc1"), many).size() == 260, "a text that grows is cut");
}

// A path below the game folders keeps its folders. Another path directly behind it must not be taken for a part of it.
static void test_joined()
{
	const SPrivacyNames n = names("marek", "home-pc");
	const std::string game = "D:\\Games\\S.T.A.L.K.E.R\\a.ltx", data = "C:\\Users\\Marek\\Documents\\STALKER-SHOC\\a.ltx";
	const std::string other = "C:\\Users\\Mareky Kowal\\private\\b.ltx", net = "\\\\server\\Mareky Kowal\\b.ltx";
	is(text(n, game + "," + other), "$fs_root$\\a.ltx,b.ltx", "two paths with a comma between them");
	is(text(n, data + ";" + net + ";" + game), "$app_data_root$\\a.ltx;b.ltx;$fs_root$\\a.ltx", "three paths");
	is(text(n, "\"" + game + ",C:\\Users\\Mareky Kowal\" x"), "\"$fs_root$\\a.ltx,Mareky Kowal\" x", "two paths in one pair of quotes");
	is(text(n, "\"D:\\Games\\S.T.A.L.K.E.R\\a b,c.ltx\" x"), "\"$fs_root$\\a b,c.ltx\" x", "a comma in a name");
	for (int c = 1; c < 128; ++c)
	{
		if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) continue;
		const std::string mid(1, (char)c), what = "character " + std::to_string(c);
		const bool separator = c == '\\' || c == '/';
		is(text(n, game + mid + other), separator ? "b.ltx" : "$fs_root$\\a.ltx" + mid + "b.ltx", what);
		is(text(n, "x=\"" + game + mid + other + "\""), separator ? "x=\"b.ltx\"" : "x=\"$fs_root$\\a.ltx" + mid + "b.ltx\"", what + " in quotes");
		is(file(n, game + mid + other), "b.ltx", what + " in a file name");
	}
}

// Two backslashes are the beginning of a network path or a separator written twice. No folder name may come out.
static void test_doubled()
{
	const SPrivacyNames n = names("marek", "home-pc");
	const std::string game = "D:\\Games\\S.T.A.L.K.E.R\\", net = "\\\\server\\Mareky Kowal\\b.ltx";
	is(text(n, "\"C:\\Users\\Mareky I.\\\\sub\\a.ltx\""), "\"a.ltx\"", "a folder with a point at its end, in quotes");
	is(text(n, "C:\\\\Users\\\\Mareky I.\\\\privat (neu)\\\\b_\\\\c.ltx"), "c.ltx", "all separators twice");
	for (const char* end : { ")", "]", ".", "_", "-", "!", "'", "I.", " (neu)", " -" })
	{
		const std::string folder = std::string("Mareky") + end;
		is(text(n, "x=C:\\" + folder + "\\\\a.ltx;" + game + "c.ltx"), "x=a.ltx;$fs_root$\\c.ltx", "outside, " + folder);
		is(text(n, "x=\"C:\\" + folder + "\\\\a.ltx\" y"), "x=\"a.ltx\" y", "outside in quotes, " + folder);
		// Paths that begin with a game folder and are treated as outside all the same.
		is(text(n, game + "..\\" + folder + "\\\\a.ltx"), "a.ltx", "left again, " + folder);
		is(text(n, game + "x/C:\\" + folder + "\\\\a.ltx"), "a.ltx", "with a drive in it, " + folder);
	}
	is(text(n, game + "a.ltx;" + net), "$fs_root$\\a.ltx;b.ltx", "a network path behind a game path");
	is(text(n, "\\\\?\\" + game + "a.ltx;" + net), "$fs_root$\\a.ltx;b.ltx", "the same with the long prefix");
	is(text(n, "\\\\?\\C:\\\\Mareky I.\\\\a.ltx"), "a.ltx", "the long prefix outside");
	is(text(n, "C:\\x\\a.ltx;\\\\?\\C:\\[Mareky]\\b.ltx"), "a.ltx;b.ltx", "the long prefix behind a path outside");

	// Lists of paths whose folders all hold the same word.
	uint32_t seed = 4711;
	auto next = [&](uint32_t k) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % k; };
	const std::string starts[] = { game, "\\\\?\\" + game, "C:\\", "C:\\\\", "\\\\?\\C:\\", "\\\\server\\", game + "..\\", "c:/" };
	const char* const folders[] = { "Mareky", "Mareky I.", "Mareky (neu)", "Mareky_", "Mareky-", "[Mareky]", "a Mareky b" };
	const char* const separators[] = { "\\", "\\\\", "/" };
	const char* const joints[] = { ";", ",", "=", ")", " ", ", " };
	int leaks = 0;
	std::string first;
	for (int round = 0; round < 100000; ++round)
	{
		const bool quoted = next(2) != 0;
		std::string s;
		for (uint32_t p = 1 + next(3); p; --p)
		{
			const uint32_t start = next(8);
			s += starts[start];
			// Folder names below the game folder are the game's own and come out.
			if (start > 1)
				for (uint32_t f = 1 + next(3); f; --f) s += std::string(folders[next(7)]) + separators[next(3)];
			s += "a.ltx";
			if (p > 1) s += joints[next(6)];
		}
		if (quoted) s = "\"" + s + "\"";
		const std::string got = text(n, s);
		if (got.find("Mareky") == std::string::npos) continue;
		if (!leaks++) first = s + " gives " + got;
	}
	check(!leaks, "a folder name comes out of " + std::to_string(leaks) + " random texts: " + first);
}

static void test_files()
{
	const SPrivacyNames n = names("marek", "home-pc");
	is(file(n, "D:\\Games\\S.T.A.L.K.E.R\\gamedata\\config\\system.ltx"), "$fs_root$\\gamedata\\config\\system.ltx", "a game file");
	is(file(n, "c:\\users\\marek\\documents\\stalker-shoc\\user.ltx"), "$app_data_root$\\user.ltx", "a data file");
	is(file(n, "c:\\users\\marek\\documents\\stalker-shoc\\logs\\xray_marek.log"), "$app_data_root$\\logs\\xray_%user%.log", "the account in the rest");
	is(file(n, "C:\\Users\\marek\\Desktop\\my mods\\a.ltx"), "a.ltx", "outside");
	is(file(n, "\\\\?\\D:\\Games\\S.T.A.L.K.E.R\\a.ltx"), "$fs_root$\\a.ltx", "a path with the long prefix");
	is(file(n, "D:\\Games\\S.T.A.L.K.E.R\\..\\..\\Users\\x\\a.ltx"), "a.ltx", "a path that leaves the folder again");
	is(file(n, "D:\\Games\\S.T.A.L.K.E.R2\\a.ltx"), "a.ltx", "a neighbour of the folder");
	is(file(n, "config\\system.ltx"), "config\\system.ltx", "a relative path");
	is(file(n, "config\\marek.ltx"), "config\\%user%.ltx", "the account in a relative path");
	is(file(names("app", "root"), "$app_data_root$\\app.ltx"), "$app_data_root$\\%user%.ltx", "an alias in front is kept");
	is(file(names("app", "root"), "D:\\Games\\S.T.A.L.K.E.R\\a.ltx"), "$fs_root$\\a.ltx", "the alias itself is not treated");
	// The data folder inside the game folder: the longer one counts.
	is(file(names("", "", "D:\\g\\data", "D:\\g"), "D:\\g\\data\\x"), "$app_data_root$\\x", "the inner of two folders");
	is(file(names("", "", "D:\\g", "D:\\g\\game"), "D:\\g\\game\\x"), "$fs_root$\\x", "the inner of two folders, the other way");
	is(file(names("", "", "C:\\", ""), "C:\\Users\\marek\\x"), "x", "a whole drive is no folder of the game");
	is(file(names("", "", "", ""), "C:\\Users\\marek\\x"), "x", "no folders known");
	std::string deep = "config";
	for (int i = 0; i < 60; ++i) deep += "\\folder";
	deep += "\\last.ltx";
	const std::string cut = file(n, deep);
	check(cut.size() == 260 && cut.substr(0, 3) == "..." && cut.substr(260 - 9) == "\\last.ltx", "a long path keeps its end");
}

static void test_commands()
{
	for (const char* s : { "cdkey", "CDKEY", "sv_password", "Password", "key", "srm_demos_keys_reset", "mykey2", "mm_net_srv_name", "MM_NET_PLAYER_NAME" })
		check(SecretCommand(s, strlen(s)), std::string("secret: ") + s);
	for (const char* s : { "", "ke", "srm_demos_record", "g_god", "passwor", "k ey", "mm_net_srv_nam", "mm_net_srv_gamemode", "name" })
		check(!SecretCommand(s, strlen(s)), std::string("not secret: ") + s);
	check(kMaskedKey == 255, "the code of a masked key");	// the encoder of INPUT uses it (P07)
}

static std::string line(const SPrivacyNames& n, const std::string& s, size_t cap = 2048)
{
	std::vector<char> out(cap + 1, '#');
	const size_t size = TreatConsoleLine(n, s.data(), s.size(), out.data(), cap);
	check(size <= cap && out[cap] == '#', "the length of a console line");
	return std::string(out.data(), size);
}

static void test_console()
{
	const SPrivacyNames n = names("runner", "home-pc");
	is(line(n, "g_god on"), "g_god on", "a plain line");
	is(line(n, ""), "", "nothing");
	is(line(n, "unbindall"), "unbindall", "a word");
	is(line(n, "  hud_fov 0.55 "), "  hud_fov 0.55 ", "blanks stay");
	is(line(n, "cdkey 1234-5678-abcd"), "cdkey ***", "a secret command");
	is(line(n, "CDKEY 1234 5678"), "CDKEY ***", "in capitals");
	is(line(n, " sv_password x"), " sv_password ***", "behind a blank");
	is(line(n, "cdkey"), "cdkey", "a secret command without a value");
	is(line(n, "bind_console quicksave kF5"), "bind_console quicksave kF5", "a bind");
	is(line(n, "bind_console cdkey 1234 5678 kF5"), "bind_console cdkey *** kF5", "a secret command in a bind");
	is(line(n, "bind_console sv_password kSECRET "), "bind_console sv_password *** ", "a bind whose key has no name");
	is(line(n, "bind_console bind_console cdkey 1234 kF1 kF2"), "bind_console bind_console cdkey *** kF2", "a bind in a bind");
	is(line(n, "bind_console cdkey"), "bind_console cdkey", "a bind that is too short");
	is(line(n, "bind_console "), "bind_console ", "an empty bind");
	is(line(n, "bind_console  kF1"), "bind_console  kF1", "a bind of nothing");
	is(line(n, "Bind_Console CdKey x kF1"), "Bind_Console CdKey *** kF1", "capitals in a bind");
	is(line(n, "bind_console start client(1.2.3.4/psw=se cret/name=x) kF9"), "bind_console start client(%address%/psw=***/name=x) kF9", "a password in a list");
	is(line(n, "bind_console start client(some.host/psw=se)cret) kF9"), "bind_console start client(%address%/psw=***) kF9", "a password with a bracket");
	is(line(n, "start server(l01/single/PSW=abc) client(localhost/psw=def)"), "start server(l01/single/PSW=***/psw=***)", "two passwords: too much is left out");
	is(line(n, "x psw="), "x psw=***", "an empty password");
	is(line(n, "bind_console start client(localhost/cdkey=geheim/name=x) kNUMPAD5"), "bind_console start client(localhost/cdkey=***/name=x) kNUMPAD5", "a CD key in a list");
	is(line(n, "start client(localhost/CDKey=ab)c d) -x"), "start client(localhost/CDKey=***) -x", "a CD key with a bracket");
	is(line(n, "start client(localhost/psw=a/cdkey=b)"), "start client(localhost/psw=***/cdkey=***)", "a password and a CD key");
	is(line(n, "x psw=abc"), "x psw=***", "a password at the end");
	is(line(n, "start server(all/single/alife/new) client(localhost)"), "start server(all/single/alife/new) client(localhost)", "a game on this PC");
	is(line(n, "a 192.168.0.1, 255.255.255.255:5445"), "a %address%, %address%:5445", "addresses");
	is(line(n, "a 1.2.3 1.2.3.256 1.2.3.4.5 x1.2.3.4 1.2.3.4x 0001.2.3.4 0.5,0.25"), "a 1.2.3 1.2.3.256 1.2.3.4.5 x1.2.3.4 1.2.3.4x 0001.2.3.4 0.5,0.25", "numbers that are none");
	is(line(n, "bind_console cfg_load C:\\Users\\Runner\\my.ltx kF2"), "bind_console cfg_load my.ltx kF2", "a path");
	is(line(n, "name Runner"), "name %user%", "the account");
	is(line(n, "g_god on", 5), "g_...", "a small room");
	// The name of an earlier PC, which SPrivacyNames does not have.
	is(line(n, "mm_net_srv_name OLDPC7"), "mm_net_srv_name ***", "the name of a server");
	is(line(n, "bind_console mm_net_player_name John Doe kF3"), "bind_console mm_net_player_name *** kF3", "the name of a player in a bind");
	// No word that stands behind a secret name or a password comes out, whatever is around it.
	uint32_t seed = 99;
	auto next = [&](uint32_t k) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % k; };
	const char* const parts[] = { " ", "bind_console ", "\t", "x", "(", ")", "kF1", "/", "client(", "server(", "1.2.3.4", "psw", "runner", "=" };
	for (int i = 0; i < 40000; ++i)
	{
		std::string head, tail;
		for (uint32_t k = next(5); k; --k) head += "bind_console ";
		for (uint32_t k = next(6); k; --k) tail += parts[next(sizeof(parts) / sizeof(*parts))];
		const bool bind = !head.empty();
		const std::string secret = head + "cdkey qwertz" + tail + (bind ? " kF3" : ""), password = head + "a " + tail + (i & 1 ? "psw=qwertz" : "cdkey=qwertz") + (bind ? " kF3" : "");
		if (line(n, secret).find("qwertz") != std::string::npos) { check(false, "a secret comes out of [" + secret + "]"); break; }
		if (line(n, password).find("qwertz") != std::string::npos) { check(false, "a password comes out of [" + password + "]"); break; }
	}
	const std::string long_line = "a " + std::string(5000, 'x');
	check(line(n, long_line).size() == 2048, "a line over the room for one");
}

static std::string command(const SPrivacyNames& n, const std::string& s, size_t cap = 2048)
{
	std::vector<char> out(cap + 1, '#');
	const size_t size = TreatCommandLine(n, s.data(), s.size(), out.data(), cap);
	check(size <= cap && out[cap] == '#', "the length of a command line");
	return std::string(out.data(), size);
}

// The command line of the program: a path in it hides no switch.
static void test_command_line()
{
	const SPrivacyNames n = names("runner", "home-pc");
	is(command(n, "\"c:\\games\\monkey\\bin\\xr_3da.exe\" -nointro -tas_test -load quick"), "\"xr_3da.exe\" -nointro -tas_test -load quick", "'key' in the path, quoted");
	is(command(n, "c:\\games\\hockey\\bin\\xr_3da.exe -nointro -tas_test"), "xr_3da.exe -nointro -tas_test", "'key' in the path, without quotes");
	is(command(n, "\"c:\\users\\mickey\\my games\\xr_3da.exe\" -x"), "\"xr_3da.exe\" -x", "a blank in quotes");
	is(command(n, "c:\\my games\\bin\\xr_3da.exe -nointro -a"), "xr_3da.exe -nointro -a", "a blank in the path");
	is(command(n, "d:\\games\\s.t.a.l.k.e.r\\bin\\xr_3da.exe -tas_test -a=x/b"), "$fs_root$\\bin\\xr_3da.exe -tas_test -a=x/b", "below the folder of the game");
	is(command(n, "d:\\games\\s.t.a.l.k.e.r\\bin\\xr_3da.exe -tas_test -a=../b"), "$fs_root$\\bin\\xr_3da.exe -tas_test -a=../b", "and a step up behind it");
	is(command(n, "c:\\g\\xr_3da.exe -tas_test -ptfirst -ptlast=a/b"), "xr_3da.exe -tas_test -ptfirst -ptlast=a/b", "a slash far behind the path");
	is(command(n, "xr_3da.exe c:\\a -ltx foo b/c"), "xr_3da.exe a -ltx foo b/c", "a path in front of a switch");
	is(command(n, "xr_3da.exe c:\\a x-ltx foo b/c"), "xr_3da.exe %dash%\\c", "a switch inside a word");
	is(command(n, "xr_3da.exe c:\\a-ltx foo b/c"), "xr_3da.exe %dash%\\c", "a switch at the end of a path");
	is(command(n, "xr_3da.exe \"c:\\a -ltx foo\\b\" -y"), "xr_3da.exe \"a -ltx foo\\b\" -y", "a switch in quotes");
	is(command(n, "xr_3da.exe -ltx c:\\users\\runner\\x\\my.ltx -y"), "xr_3da.exe -ltx my.ltx -y", "a path behind a switch");
	is(command(names("anna-m b", "home-pc"), "c:\\users\\anna-m b\\g\\xr_3da.exe -y"), "%dash%\\xr_3da.exe -y", "an account with a blank and a dash");
	is(command(n, "xr_3da.exe -start server(all/single) client(10.1.2.3/psw=abc/cdkey=def/name=runner) -x"),
		"xr_3da.exe -start server(all/single) client(%address%/psw=***/cdkey=***/name=%user%) -x", "secrets and an address");
	is(command(n, "xr_3da.exe -a psw=x -ltx foo a/b"), "xr_3da.exe -a psw=*** -ltx foo a/b", "a password ends in front of a switch");
	is(command(n, "xr_3da.exe -start client(host -ltx foo/b)"), "xr_3da.exe -start client(%address% -ltx foo/b)", "a host too");
	// A part that is left out and holds a '-' leaves a mark: the engine would find a switch there.
	SPrivacyNames g = n;
	strcpy_s(g.fs_root, "d:\\g -ltx evil.ltx x\\");
	is(command(g, "\"d:\\g -ltx evil.ltx x\\bin\\xr_3da.exe\" -nointro"), "\"$fs_root$%dash%\\bin\\xr_3da.exe\" -nointro", "a switch in the folder of the game");
	is(command(n, "\"c:\\x-ltx evil.ltx x\\bin\\xr_3da.exe\" -nointro"), "\"%dash%\\xr_3da.exe\" -nointro", "a switch in another folder");
	is(command(n, "xr_3da.exe psw=a-ltx b/x"), "xr_3da.exe psw=***%dash%/x", "in a password");
	is(command(n, "xr_3da.exe client(a-ltx b/x"), "xr_3da.exe client(%address%%dash%/x", "in an address");
	is(command(n, "xr_3da.exe c:\\client(a-ltx b/x.exe -y"), "xr_3da.exe %dash%\\x.exe -y", "in an address in a folder");
	is(command(names("a-ltx b", "home-pc"), "xr_3da.exe a-ltx b, home-pc"), "xr_3da.exe %user%%dash%, %pc%%dash%", "in a name");
	is(command(names("dash", "home-pc"), "xr_3da.exe psw=a-b/dash"), "xr_3da.exe psw=***%dash%/%user%", "an account like the mark");
	is(command(n, "\"c:\\a - b\\c-\\xr_3da.exe\" psw=a - b/"), "\"xr_3da.exe\" psw=***/", "no switch begins there");
	is(text(n, "c:\\x-ltx\\a.exe"), "a.exe", "no mark in another text");
	// Folders outside of the game stay out, with a blank and a '-' in them too.
	is(command(n, "xr_3da.exe -ltx c:\\users\\john-paul smith\\private\\user.ltx -x"), "xr_3da.exe -ltx %dash%\\user.ltx -x", "a '-' in a folder");
	is(command(n, "xr_3da.exe -ltx \"c:\\users\\j smith\\firm - secret\\user.ltx\""), "xr_3da.exe -ltx \"user.ltx\"", "a '-' between blanks in a folder");
	is(command(n, "xr_3da.exe -ltx c:\\users\\j smith\\firm - secret\\user.ltx -x"), "xr_3da.exe -ltx user.ltx -x", "without quotes too");

	// Whatever comes in: a '-' in front of a letter is still there, or there is a mark.
	g = names("ann-x", "a -pc");
	strcpy_s(g.fs_root, "d:\\g -a\\");
	const char* const parts[] = { " ", " ", "\"", "c:\\", "d:\\g -a\\", "\\", "/", "x", "-s", " -s", "-", "psw=", "client(", ")", "ann-x", "a -pc", "1.2.3.4", "\\\\", "..", "\t" };
	uint32_t seed = 7;
	auto next = [&](uint32_t k) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % k; };
	for (int i = 0; i < 200000; ++i)
	{
		std::string in;
		for (uint32_t k = next(16); k; --k) in += parts[next(sizeof(parts) / sizeof(*parts))];
		const std::string out = command(g, in);
		int before = 0, after = 0;
		for (size_t k = 0; k + 1 < in.size(); ++k) before += in[k] == '-' && in[k + 1] >= 'a' && in[k + 1] <= 'z';
		for (char c : out) after += c == '-';
		if (before > after && out.find("%dash%") == std::string::npos) { check(false, "a '-' is gone without a mark: [" + in + "] [" + out + "]"); break; }
	}
	is(command(n, ""), "", "nothing");
	is(command(n, "xr_3da.exe -tas_test", 10), "xr_3da....", "a small room");
}

// Whatever comes in: the names do not come out as a token, the length holds, and nothing is read outside.
static void test_random()
{
	uint32_t seed = 12345;
	auto next = [&](uint32_t n) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % n; };
	const char* const parts[] = { "marek", "MAREK", "home-pc", "C:\\", "c:/", "\\\\", "\\", "/", " ", "\"", "..", "x", "$", "%", ":", "Users",
		"C:\\Users\\Runner\\Documents\\STALKER-SHOC", "D:\\Games\\S.T.A.L.K.E.R", "\xE0", "7", "-", ".", "\n", "secretdir" };
	const SPrivacyNames n = names("marek", "home-pc", "C:\\Users\\Runner\\Documents\\STALKER-SHOC\\");
	auto word = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (unsigned char)c >= 0x80; };
	for (int i = 0; i < 60000; ++i)
	{
		std::string in;
		for (uint32_t k = next(14); k; --k) in += parts[next(sizeof(parts) / sizeof(*parts))];
		const std::string out = i % 3 == 1 ? text(n, in) : i % 3 ? command(n, in) : file(n, in);
		for (const char* name : { "marek", "home-pc" })
		{
			std::string low = out;
			for (char& c : low) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
			for (size_t at = low.find(name); at != std::string::npos; at = low.find(name, at + 1))
			{
				const size_t end = at + strlen(name);
				const bool whole = (!at || !word(low[at - 1])) && (end == low.size() || !word(low[end]));
				if (whole) check(false, "a name is left in [" + out + "] from [" + in + "]");
			}
		}
	}
	++g_checks;
}

// The open part: the arguments of a command, and what every text of the dictionary loses.
static void test_open_part()
{
	const SPrivacyNames n = names("runner", "home-pc");
	const auto args = [&](const char* name, const std::string& s) {
		char room[2048];
		return std::string(room, TreatArguments(name, strlen(name), s.data(), s.size(), room, sizeof(room)));
	};
	const auto dict = [&](const std::string& s) {
		char room[kMaxTextBytes];
		size_t length = 0;
		return TreatByKind(n, DK_TEXT, s.data(), s.size(), room, length) ? std::string(room, length) : std::string("refused");
	};
	is(args("start", "server(all/single) client(10.1.2.3/psw=abc/cdkey=def/name=runner)"), "server(all/single) client(%address%/psw=***/cdkey=***/name=runner)", "a connection");
	is(args("start", "client(localhost/PSW = abc/CdKey =d e f/x)"), "client(localhost/PSW =***/CdKey =***/x)", "blanks and capitals");
	is(args("cdkey", "1234-5678"), "***", "a secret command");
	is(args("bind_console", "cdkey 1234 kF9"), "cdkey *** kF9", "a secret command in a bind");
	is(args("bind_console", "start client(a.b/psw=x) kF9"), "start client(%address%/psw=***) kF9", "a password in a bind");
	is(args("srm_pure", "1"), "1", "nothing to hide");

	// What the player typed need not be a line that the engine takes.
	is(args("bind_console", "cdkey ABCD-1234"), "cdkey ***", "a bind without its key");
	is(args("bind_console", "kF9 cdkey ABCD-1234"), "kF9 cdkey ***", "the key in front");
	is(args("bind", "cdkey ABCD-1234"), "cdkey ***", "another command for a bind");
	is(args("Bind_Sec", "cdkey ABCD 1234 mouse1"), "cdkey *** mouse1", "a key of the mouse");
	is(args("bind_console", "cdkey kABCD"), "cdkey ***", "one word is the secret, not the key");
	is(args("bind_console", "cdkey ABCD kEFGH-1234"), "cdkey ***", "no name of a key");
	is(args("bind_console", "cdkey"), "cdkey", "nothing behind it");
	is(args("bind_console", "bind_console \"cdkey ABCD\" kF1 kF2 "), "bind_console \"cdkey *** kF2", "a bind in a bind, in quotes");
	is(args("bind_console", "start client(host/psw=ge heim)"), "start client(%address%/psw=***)", "a password with a blank and no key");
	is(args("bind_console", "start client(host/cdkey=ge heim) kF9"), "start client(%address%/cdkey=***) kF9", "a CD key with a blank in a list");
	is(args("bind_console", "start client(host/x key) cdkey 1 kF9"), "start client(%address%/x key) *** kF9", "a secret word behind a host");
	is(args("bind_console", "password= x kF9"), "password= *** kF9", "a secret word with '='");
	is(args("bind_console", "password=x kF9"), "password=*** kF9", "its value behind the '='");
	is(args("bind_console", "password= kF9"), "password= ***", "one word is the secret there too");
	is(args("bind_console", "start client(h/psw=x/name=monkey) kF9"), "start client(%address%/psw=***/name=monkey) kF9", "a name is no command");
	is(args("bind_console", "=cdkey 1234 kF9"), "=cdkey *** kF9", "a secret command behind a '='");
	is(args("bind_console", "cdkey= K123456789ABCDEF"), "cdkey=***", "one word behind a CD key with '='");
	is(args("bind_console", "psw =  kitty123 "), "psw =***", "one word behind a password");
	is(args("bind_console", "cdkey= 1234 kF9"), "cdkey=*** kF9", "two words behind it");
	is(args("bind_console", "start client(h/psw=a)b key=c) kF9"), "start client(%address%/psw=*** kF9", "a secret word inside a password");
	is(args("bind_console", "quicksave kF5"), "quicksave kF5", "a bind");
	is(args("bind", "forward kW"), "forward kW", "a bind of a movement");
	is(args("srm_pure", ""), "", "no arguments");
	is(args("say", std::string(3000, 'x')).substr(0, 5), "xxxxx", "a long line");
	is(dict("localhost/name=runner/psw=abc/port=1"), "localhost/name=%user%/psw=***/port=1", "the options of a kernel command");
	is(dict("Psw =a"), "Psw =***", "a password alone");
	is(dict("psw abc, cdkeys = 5"), "psw abc, cdkeys = 5", "other words");
	is(dict("10.1.2.3"), "10.1.2.3", "a text of the picture keeps its numbers");

	// The two texts of "start", as the KERNEL record has them.
	const auto server = [&](const std::string& s) {
		char room[2048];
		return std::string(room, TreatServer(s.data(), s.size(), room, sizeof(room)));
	};
	const auto client = [&](const std::string& s) {
		char room[2048];
		return std::string(room, TreatClient(s.data(), s.size(), room, sizeof(room)));
	};
	is(server("l02_garbage/single/alife/new"), "l02_garbage/single/alife/new", "a server");
	is(server("my key 1/single/alife/load"), "my key 1/single/alife/load", "a save is no command");
	is(server("mp_pool/deathmatch/hname=OLDPC7/maxplayers=32/estime=9:0"), "mp_pool/deathmatch/hname=***/maxplayers=32/estime=9:0", "the name of a server");
	is(args("start", "server(mp_pool/deathmatch/hname=OLDPC7/maxplayers=32/estime=9:0) client(localhost/name=John Doe)"),
		"server(mp_pool/deathmatch/hname=***/maxplayers=32/estime=9:0) client(localhost/name=John Doe)", "the line of the menu for multiplayer");
	is(server("mp/dm/psw=ab)c/ip=10.1.2.3"), "mp/dm/psw=***/ip=%address%", "a server with a password");
	is(client("localhost"), "localhost", "this PC");
	is(client(""), "", "no client");
	is(client("10.1.2.3/psw=abc"), "%address%/psw=***", "an address");
	is(client("some.host/name=x/cdkey=a)b"), "%address%/name=x/cdkey=***", "the name of a host");

	// A text of the picture; the console shows what was typed, also in its log.
	const auto drawn = [&](bool console, const std::string& s) {
		char room[2048];
		return std::string(room, TreatDrawn(n, console, s.data(), s.size(), room, sizeof(room)));
	};
	is(drawn(true, ">>> psw=abc|"), ">>> psw=***", "a password in the line that is typed");
	is(drawn(true, ">>> cdkey 1234-5678|"), ">>> cdkey ***", "a secret command in it");
	is(drawn(true, ">>> bind cdkey 1234|"), ">>> bind cdkey ***", "a secret command in a bind");
	is(drawn(true, ">>> cdkey=1234-5678|"), ">>> cdkey=***", "its key behind a '='");
	is(drawn(true, "cdkey=1234-5678"), "cdkey=***", "the same in the log");
	is(drawn(true, ">>> cdkey=1234 5678|"), ">>> cdkey=***", "with a blank");
	is(drawn(true, ">>> my_password=a b|"), ">>> my_password=***", "another name with '='");
	is(drawn(true, ">>> =cdkey 1234|"), ">>> =cdkey ***", "a '=' in front");
	is(drawn(true, "x=1/key=ab/y=2 c"), "x=1/key=***", "a name in a list");
	is(drawn(true, "psw=abc/cdkey=def"), "psw=***/cdkey=***", "two of them alone");
	is(drawn(true, "psw=monkey"), "psw=***", "a password with 'key' in it");
	is(drawn(true, "client(localhost/psw=abc/name=monkey)"), "client(localhost/psw=***/name=monkey)", "a name with 'key' in it");
	is(drawn(true, ">>> client(localhost/psw=abc/name=monkey|"), ">>> client(localhost/psw=***/name=monkey|", "the same while it is typed");
	is(drawn(true, ">>> bind_console password= x kF9|"), ">>> bind_console password= ***", "such a name in a bind");
	is(drawn(true, ">>> bind_console start client(host/psw=my kitty"), ">>> bind_console start client(%address%/psw=***", "a password with a blank in a bind");
	is(drawn(true, ">>> bind_console cdkey 1234 k567"), ">>> bind_console cdkey ***", "a CD key with a blank in a bind");
	is(drawn(true, ">>> bind_console start client(host/psw=a b) kF9|"), ">>> bind_console start client(%address%/psw=***) kF9|", "a list that is closed");
	is(drawn(true, "Unknown command:  psw=abc"), "Unknown command:  psw=***", "a line of the log");
	is(drawn(true, "Unknown command:  my_password=a"), "Unknown command:  my_password=***", "another name there");
	is(drawn(true, "Unknown command:  cdkey=1234-5678"), "Unknown command:  cdkey=***", "a CD key there");
	is(drawn(true, "Unknown command:  quicksav"), "Unknown command:  quicksav", "nothing to hide there");
	is(drawn(true, ">>> psw=abc/password=x|"), ">>> psw=***/password=***", "a password in front of another name");
	is(drawn(true, ">>> cdkey= 1234/5678|"), ">>> cdkey=***", "a '/' in a value outside of a list");
	is(drawn(true, ">>> cdkey=1234)5678|"), ">>> cdkey=***", "a ')' in it");
	is(drawn(true, ">>> cdkey=12/34 /name =q|"), ">>> cdkey=***/name =q|", "the next part ends it");
	is(drawn(true, ">>> server(x) psw=a)b|"), ">>> server(x) psw=***", "behind a list");
	is(drawn(true, ">>> cdkey=1234) 5|"), ">>> cdkey=***", "a ')' and a blank outside of a list");
	is(drawn(true, ">>> cdkey=12/=x|"), ">>> cdkey=***", "a '/' without a name");
	is(drawn(true, ">>> server(x) psw=a/b|"), ">>> server(x) psw=***", "a '/' behind a list");
	is(drawn(true, ">>> bind_console start client(h/psw=a) b key c) kF9|"), ">>> bind_console start client(%address%/psw=***", "the list ends behind a secret word");
	is(drawn(true, ">>> x=1/psw=ab/key c|"), ">>> x=1/psw=***", "a secret word that is a part of a password");
	is(drawn(true, ">>> bind_console start client(h/psw=a)b key=c) kF9|"), ">>> bind_console start client(%address%/psw=***", "the same in a bind");
	is(drawn(true, ">>> start client(localhost/psw=my)pass|"), ">>> start client(localhost/psw=***", "a ')' in a list that is typed");
	is(drawn(true, ">>> start client(localhost/psw=my)pass)|"), ">>> start client(localhost/psw=***)|", "and its end");
	is(drawn(true, "cdkey 1234-5678"), "cdkey ***", "the command in the log");
	is(drawn(true, "mm_net_srv_name OLDPC7"), "mm_net_srv_name ***", "the value of the name of a server: the console does not draw the '- ' in front");
	is(drawn(true, ">>> mm_net_srv_name OLDP|"), ">>> mm_net_srv_name ***", "while it is typed");
	is(drawn(true, "mm_net_player_name   (John Doe  ) --- string with up to 64 characters"), "mm_net_player_name ***", "the list of the commands");
	is(drawn(true, "fov 67.5"), "fov 67.5", "another value");
	is(drawn(true, ">>> start server(mp_pool/deathmatch/hname=OLDPC7/maxplayers=32) client(localhost)|"), ">>> start server(mp_pool/deathmatch/hname=***/maxplayers=32) client(localhost)|", "the name of a server in a start");
	is(drawn(true, "start server(x/single) client(1.2.3.4/psw=a)"), "start server(x/single) client(%address%/psw=***)", "a start");
	is(drawn(true, ">>> load C:\\geheim\\runner.sav|"), ">>> load %user%.sav|", "a path");
	is(drawn(true, ">>> |"), ">>> |", "an empty line");
	is(drawn(true, ">>>"), ">>>", "the prompt alone");
	is(drawn(false, "cdkey 1234 10.1.2.3"), "cdkey 1234 10.1.2.3", "another text");
	is(drawn(false, "psw=a runner"), "psw=***", "a password in another text");

	// "//server/folder" and mixtures of the separators
	is(dict("load //nas/share/runner/x.srdm"), "load x.srdm", "a server with slashes");
	is(dict("\"//nas/my share/a b.txt\" 1"), "\"a b.txt\" 1", "in quotes");
	is(dict("/\\nas-1/share\\x.txt"), "x.txt", "mixed separators");
	is(dict("//?/UNC/nas/share/x.txt"), "x.txt", "a long path of a server");
	is(dict("file://nas/share/x.txt"), "file:x.txt", "a file as an address");
	is(dict("http://example.com/a/b"), "http://example.com/a/b", "an address of the web");
	is(dict("a = 1 // a comment/x"), "a = 1 // a comment/x", "a comment");
	is(dict("//comment"), "//comment", "a comment without a blank");
	is(dict("a//b/c"), "a//b/c", "two separators inside a path");
	is(dict("//nas@8443/dav/geheim/x.srdm"), "x.srdm", "a server with a port");
	is(dict("//nas@SSL@443/DavWWWRoot/geheim/x.srdm"), "x.srdm", "a server of the web");
	is(dict("//nas$/share/geheim/x.srdm"), "x.srdm", "another character in the name of a server");
	is(dict("//nas,(b)=c;'~/share/geheim/x.srdm"), "x.srdm", "any character in the name of a server");
	is(dict("//nas//share/geheim/x.srdm"), "x.srdm", "two separators behind the server");
	is(dict("//nas/\\/share/geheim/x.srdm"), "x.srdm", "more of them");
	is(dict("//nas// b"), "//nas// b", "no name behind them");
	is(dict("//nas//"), "//nas//", "nothing behind them");
	is(dict("https://a@b//c/d"), "https://a@b//c/d", "an address of the web with more in it");
	char room[kMaxTextBytes];
	size_t length = 0;
	const std::string f = "//nas/share/folder/x.ltx";
	check(TreatByKind(n, DK_FILE, f.data(), f.size(), room, length) && std::string(room, length) == "x.ltx", "a file name: " + std::string(room, length));
	const SPrivacyNames share = names("runner", "home-pc", "\\\\nas\\stalker");
	is(text(share, "//nas/stalker/savedgames/a.sav"), "$app_data_root$\\savedgames/a.sav", "below a game folder on a server");
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	test_names();
	test_plain_names();
	test_known_files();
	test_text();
	test_joined();
	test_doubled();
	test_files();
	test_commands();
	test_console();
	test_command_line();
	test_open_part();
	test_random();
	if (g_fail) printf("FAILED: %d of %d checks\n", g_fail, g_checks);
	else printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
