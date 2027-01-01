// Unit test of the raw level-change autosave rule (core/TasEdSaveEntry.h; design 2026-12-05-tas-editor-entry-credit, S1, T6).
// Build: xr_3da\tests\build_test.bat tas_save_entry_test, run intermediate/tas_tests_bin/tas_save_entry_test.exe
// The fixtures are the values tools/sav_probe.py reads from the saves of the design's table (actor graph vertex, o_Position
// and o_Angle bits, the bytes of the actor's client data around the binder's weather level).
#include "core/TasEdSaveEntry.h"
#include <cstdio>
#include <cstring>
#include <vector>

using namespace tased;

namespace
{
	int g_failures = 0;

	void check(bool ok, const char* name)
	{
		std::printf("%s: %s\n", ok ? "ok" : "FAIL", name);
		if (!ok)
			++g_failures;
	}

	float bits(unsigned u)
	{
		float f;
		std::memcpy(&f, &u, 4);
		return f;
	}

	// The little-endian hex of a float as the probe prints it ("e3140e44").
	unsigned le(const char* hex)
	{
		unsigned v = 0;
		for (int i = 3; i >= 0; --i)
		{
			unsigned b = 0;
			for (int k = 0; k < 2; ++k)
			{
				const char c = hex[i * 2 + k];
				b = b * 16 + unsigned(c >= 'a' ? c - 'a' + 10 : c - '0');
			}
			v = v * 256 + b;
		}
		return v;
	}

	SSaveEntryPoint point(unsigned short gid, const char* x, const char* y, const char* z, const char* p, const char* h, const char* b)
	{
		SSaveEntryPoint r;
		r.gid = gid;
		r.pos[0] = bits(le(x)); r.pos[1] = bits(le(y)); r.pos[2] = bits(le(z));
		r.angle[0] = bits(le(p)); r.angle[1] = bits(le(h)); r.angle[2] = bits(le(b));
		return r;
	}

	std::vector<unsigned char> from_hex(const char* hex)
	{
		std::vector<unsigned char> out;
		for (size_t i = 0; hex[i] && hex[i + 1]; i += 2)
		{
			unsigned b = 0;
			for (int k = 0; k < 2; ++k)
			{
				const char c = hex[i + k];
				b = b * 16 + unsigned(c >= 'a' ? c - 'a' + 10 : c - '0');
			}
			out.push_back((unsigned char)b);
		}
		return out;
	}

	bool binder(const std::vector<unsigned char>& data, char (&out)[64])
	{
		return SaveEntryBinderLevel(data.empty() ? 0 : &data.front(), (unsigned)data.size(), out);
	}

	// One save of the table: the actor, the changers of the object chunk whose destination is near it, the client data slice.
	bool rule(const SSaveEntryPoint& actor, const SSaveEntryPoint* changers, int count, const char* client_hex, const char* save_level)
	{
		bool on = false;
		for (int i = 0; i < count; ++i)
			on = on || SaveEntryOnDestination(changers[i], actor);
		char level[64];
		const std::vector<unsigned char> data = from_hex(client_hex);
		binder(data, level);
		return SaveEntryIsLevelChange(on, level, save_level);
	}
}

int main()
{
	// The actor's client data around the binder level, as the saves hold it (24 bytes before the name, 6 after).
	const char* const radarstart_cd	= "3f05004d61726b6564204f6e6500280000000000000000006c30375f6d696c697461727900a02c10000094";
	const char* const tas_radmain_cd	= "3fff004d61726b6564204f6e6500280000000000000000006c31305f726164617200b05310000100";
	const char* const preradarpos_cd	= "3f05004d61726b6564204f6e6500280000000000000000006c30375f6d696c697461727900305705000094";
	const char* const milstart_cd		= "3f05004d61726b6564204f6e6500280000000000000000006c30355f62617200c0090e000094";
	const char* const sarcstart_cd		= "3fff004d61726b6564204f6e6500280000000000000000006c31325f7374616e63696100d0043f000094";

	// Binder level reading.
	{
		char level[64];
		check(binder(from_hex(radarstart_cd), level) && !std::strcmp(level, "l07_military"), "radarstart binder level l07_military");
		check(binder(from_hex(tas_radmain_cd), level) && !std::strcmp(level, "l10_radar"), "tas_radmain binder level l10_radar (psy flag 1)");
		check(binder(from_hex(milstart_cd), level) && !std::strcmp(level, "l05_bar"), "milstart binder level l05_bar");
		check(binder(from_hex(sarcstart_cd), level) && !std::strcmp(level, "l12_stancia"), "sarcstart binder level l12_stancia");
		// A letter after the digits (l12u_sarcofag), a match whose flag byte is > 1 skipped, the next one taken.
		check(binder(from_hex("6c3132755f736172636f66616700000000000001"), level) && !std::strcmp(level, "l12u_sarcofag"), "l12u_ level with a letter");
		check(binder(from_hex("6c30315f6100" "00000000" "07" "6c30325f6200" "00000000" "00"), level) && !std::strcmp(level, "l02_b"), "a match with flag byte 7 is skipped");
		// Python's finditer goes on after a rejected match: a name inside it is not found.
		check(!binder(from_hex("6c30315f6c30325f6100" "00000000" "07"), level) && level[0] == 0, "no match inside a rejected one");
		// Cut off: the u32 and the flag byte must be inside the data.
		check(!binder(from_hex("6c30375f6d696c69746172790000000000"), level), "flag byte outside the data");
		check(!binder(from_hex("6c30375f00" "00000000" "00"), level), "an empty name after _ does not match");
		check(!binder(from_hex("6c3037785f61"), level), "no terminating zero");
		check(!binder(std::vector<unsigned char>(), level), "empty data");
		check(!SaveEntryBinderLevel(0, 10, level), "null data");
	}

	// Destinations: bit for bit.
	{
		const SSaveEntryPoint a = point(1868, "e3140e44", "08e255c2", "c157ccc3", "970d993c", "ef30b5be", "4945423d");
		SSaveEntryPoint c = a;
		check(SaveEntryOnDestination(c, a), "same destination");
		c.gid = 1867;
		check(!SaveEntryOnDestination(c, a), "other graph vertex");
		c = a;
		c.pos[1] = bits(le("09e255c2"));
		check(!SaveEntryOnDestination(c, a), "position one ulp off");
		c = a;
		c.angle[2] = bits(le("4a45423d"));
		check(!SaveEntryOnDestination(c, a), "angle off");
		const SSaveEntryPoint z = point(1, "00000000", "00000000", "00000000", "00000000", "00000000", "00000000");
		SSaveEntryPoint nz = z;
		nz.angle[2] = bits(0x80000000u);
		check(!SaveEntryOnDestination(nz, z), "-0 and +0 differ");
	}

	// T6: the design's table.
	{
		const SSaveEntryPoint radar_actor = point(1868, "e3140e44", "08e255c2", "c157ccc3", "970d993c", "ef30b5be", "4945423d");
		const SSaveEntryPoint exit_to_radar_01 = radar_actor;
		const SSaveEntryPoint mil_actor = point(1546, "0c4aa7c3", "3815ccc1", "7b0a3442", "00000000", "85b832bf", "00000080");
		const SSaveEntryPoint exit_to_military_01 = mil_actor;
		const SSaveEntryPoint sarc_actor = point(2403, "97c9e4c1", "005a6e3e", "ce8c3a42", "00000000", "4f49cd3f", "00000080");
		const SSaveEntryPoint exit_to_sarcofag_01 = sarc_actor;
		const SSaveEntryPoint pre_actor = point(1808, "ad599b42", "d79f45c1", "db9ccf43", "00000000", "85b832bf", "00000080");
		const SSaveEntryPoint changers[] = { exit_to_military_01, exit_to_radar_01, exit_to_sarcofag_01 };
		const int n = 3;
		// garstart (Cordon -> Garbage): synthetic numbers, binder l01_escape on l02_garbage.
		const SSaveEntryPoint gar_actor = point(400, "0000c842", "00002041", "00004843", "00000000", "0000803f", "00000080");
		const SSaveEntryPoint gar_changers[] = { gar_actor };
		const char* const garstart_cd = "00" "6c30315f65736361706500" "11223344" "00" "94";
		// llt_d (a live save at the Radar arrival point) and barplate (an ordinary save): the binder holds the own level.
		const char* const llt_d_cd = "00" "6c31305f726164617200" "11223344" "00" "94";
		const char* const barplate_cd = "00" "6c30355f62617200" "11223344" "00" "94";
		const SSaveEntryPoint bar_actor = point(1500, "0000a0c1", "0000c0c0", "00004842", "00000000", "0000003f", "00000080");

		check(rule(radar_actor, changers, n, radarstart_cd, "l10_radar"), "radarstart is a raw level-change autosave");
		check(rule(mil_actor, changers, n, milstart_cd, "l07_military"), "milstart is a raw level-change autosave");
		check(rule(sarc_actor, changers, n, sarcstart_cd, "l12u_sarcofag"), "sarcstart is a raw level-change autosave");
		check(rule(gar_actor, gar_changers, 1, garstart_cd, "l02_garbage"), "garstart is a raw level-change autosave");
		check(!rule(radar_actor, changers, n, tas_radmain_cd, "l10_radar"), "tas_radmain (dead, holds the credit) is not");
		check(!rule(radar_actor, changers, n, llt_d_cd, "l10_radar"), "llt_d (live at the arrival point) is not");
		check(!rule(pre_actor, changers, n, preradarpos_cd, "l07_military"), "llt_preradarpos (ordinary save) is not");
		check(!rule(bar_actor, changers, n, barplate_cd, "l05_bar"), "barplate (ordinary save) is not");
		// The stale binder level alone is not enough (no changer destination), nor the destination alone.
		check(!rule(pre_actor, changers, n, radarstart_cd, "l10_radar"), "stale binder level without a changer destination");
		check(!SaveEntryIsLevelChange(true, "", "l10_radar"), "unreadable binder level");
		check(!SaveEntryIsLevelChange(true, "l07_military", ""), "unknown save level");
		check(!SaveEntryIsLevelChange(true, 0, "l10_radar"), "null binder level");
		check(SaveEntryIsLevelChange(true, "L07_Military", "l10_radar"), "keys compare case-free");
		check(!SaveEntryIsLevelChange(true, "L10_Radar", "l10_radar"), "same level in another case");
	}

	std::printf(g_failures ? "%d FAILED\n" : "all passed\n", g_failures);
	return g_failures ? 1 : 0;
}
