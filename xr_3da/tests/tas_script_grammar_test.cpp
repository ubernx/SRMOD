// Standalone test of the shared script grammar, xr_3da/TASScriptGrammar.h.
//
// For every file of the corpus tools/tas_tests/corpus (the list is read from
// tools/tas_tests/grammar_golden.txt) it parses and compiles the file with the header and
// compares the dump with the golden dump the game recorded from the replayer. Then it checks
// the float and zone formatting, FirstDifferentCell and the classification of tokens.
// Exit code 0 and a last line "all ok" mean pass.
//
//   cmd //c "xr_3da\\tests\\build_test.bat tas_script_grammar_test" && intermediate/tas_tests_bin/tas_script_grammar_test.exe

#include "../TASScriptGrammar.h"
#include "core/TasEdRunCheck.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace
{
	int g_failures = 0;

	void fail(const std::string& text)
	{
		++g_failures;
		std::printf("FAIL %s\n", text.c_str());
	}

	void check(bool condition, const std::string& text)
	{
		if (!condition)
			fail(text);
	}

	bool read_file(const std::string& path, std::string& out)
	{
		std::ifstream input(path.c_str(), std::ios::binary);
		if (!input.is_open())
			return false;
		std::ostringstream buffer;
		buffer << input.rdbuf();
		out = buffer.str();
		return true;
	}

	unsigned float_bits(float value)
	{
		unsigned bits;
		std::memcpy(&bits, &value, sizeof(bits));
		return bits;
	}

	float bits_float(unsigned bits)
	{
		float value;
		std::memcpy(&value, &bits, sizeof(value));
		return value;
	}

	std::vector<std::string> split_lines(const std::string& text)
	{
		std::vector<std::string> lines;
		std::string::size_type begin = 0;
		while (begin < text.size()) {
			std::string::size_type end = text.find('\n', begin);
			if (end == std::string::npos)
				end = text.size();
			else
				++end;
			lines.push_back(text.substr(begin, end - begin));
			begin = end;
		}
		return lines;
	}

	std::vector<std::string> split_words(const std::string& line)
	{
		std::vector<std::string> words;
		std::istringstream stream(line);
		std::string word;
		while (stream >> word)
			words.push_back(word);
		return words;
	}

	// A zone line of a dump: "zone <index> <17 words>" or "start_zone 1 <17 words>". The first
	// eight words (centre, extents, yaw, pitch) must be identical; the nine axis words may
	// differ by 1e-6, because this test is compiled with other float settings than the engine.
	bool zone_lines_match(const std::string& a, const std::string& b)
	{
		const std::vector<std::string> wa = split_words(a);
		const std::vector<std::string> wb = split_words(b);
		if (wa.size() != 19 || wb.size() != 19)
			return false;
		for (int i = 0; i < 10; ++i) {
			if (wa[i] != wb[i])
				return false;
		}
		for (int i = 10; i < 19; ++i) {
			const float fa = bits_float((unsigned)std::strtoul(wa[i].c_str(), 0, 16));
			const float fb = bits_float((unsigned)std::strtoul(wb[i].c_str(), 0, 16));
			if (!(std::fabs(fa - fb) <= 1e-6f))
				return false;
		}
		return true;
	}

	bool is_zone_line(const std::string& line)
	{
		return line.compare(0, 5, "zone ") == 0 || line.compare(0, 13, "start_zone 1 ") == 0;
	}

	// The first line in which a dump differs from its golden file (1-based), or 0.
	int compare_dump(const std::string& produced, const std::string& golden)
	{
		const std::vector<std::string> a = split_lines(produced);
		const std::vector<std::string> b = split_lines(golden);
		const size_t count = a.size() > b.size() ? a.size() : b.size();
		for (size_t i = 0; i < count; ++i) {
			if (i >= a.size() || i >= b.size())
				return (int)i + 1;
			if (a[i] == b[i])
				continue;
			if (is_zone_line(a[i]) && is_zone_line(b[i]) && zone_lines_match(a[i], b[i]))
				continue;
			return (int)i + 1;
		}
		return 0;
	}

	std::string lower(const std::string& value)
	{
		std::string result = value;
		for (size_t i = 0; i < result.size(); ++i)
			result[i] = (char)std::tolower((unsigned char)result[i]);
		return result;
	}

	// The corpus as the replayer's reload sees it: the accepted files in file order (byte
	// order of the lower-case names), compiled once each in that order with a cache and an
	// include stack, as CTASReplayer::ReloadScripts and CompileSource do.
	struct SCorpus : public tasg::IRunResolver
	{
		std::vector<std::string> names;				// accepted files, file order
		std::vector<tasg::SParsedFile> files;
		std::vector<bool> attempted;
		std::vector<bool> success;
		std::vector<tasg::SProgram> compiled;
		std::vector<int> stack;

		int Find(const std::string& name) const
		{
			const std::string key = lower(name);
			for (size_t i = 0; i < names.size(); ++i) {
				if (names[i] == key)
					return (int)i;
			}
			return -1;
		}

		bool CompileSource(int index, tasg::SProgram& out)
		{
			if (attempted[index]) {
				if (success[index])
					out = compiled[index];
				return success[index];
			}
			for (size_t i = 0; i < stack.size(); ++i) {
				if (stack[i] == index) {
					attempted[index] = true;
					success[index] = false;
					return false;
				}
			}
			stack.push_back(index);
			tasg::SProgram program;
			tasg::CompileTokens(files[index].event_source, names[index] + ".ltx", this, program, 0, 0, 0);
			stack.pop_back();
			attempted[index] = true;
			success[index] = true;
			compiled[index] = program;
			out = program;
			return true;
		}

		virtual tasg::EResolveResult Resolve(const std::string& target_name, const std::string& owner_name, tasg::SProgram& out_nested)
		{
			(void)owner_name;
			const int index = Find(target_name);
			if (index < 0)
				return tasg::eNotFound;
			if (files[index].header.type != tasg::eScriptExtended)
				return tasg::eNotExtended;
			CompileSource(index, out_nested);
			return tasg::eResolved;
		}
	};

	std::string find_corpus_dir(const char* argv0)
	{
		std::vector<std::string> candidates;
		std::string exe = argv0 ? argv0 : "";
		const std::string::size_type slash = exe.find_last_of("/\\");
		if (slash != std::string::npos)
			candidates.push_back(exe.substr(0, slash + 1) + "../../tools/tas_tests/corpus");
		candidates.push_back("../../tools/tas_tests/corpus");
		candidates.push_back("tools/tas_tests/corpus");
		for (size_t i = 0; i < candidates.size(); ++i) {
			std::string probe;
			if (read_file(candidates[i] + "/../grammar_golden.txt", probe))
				return candidates[i];
		}
		return std::string();
	}

	std::vector<std::string> corpus_names(const std::string& corpus_dir)
	{
		std::vector<std::string> names;
		std::string text;
		read_file(corpus_dir + "/../grammar_golden.txt", text);
		const std::vector<std::string> lines = split_lines(text);
		const std::string prefix = "tas_replayer_dump ";
		for (size_t i = 0; i < lines.size(); ++i) {
			if (lines[i].compare(0, prefix.size(), prefix) != 0)
				continue;
			std::string name = lines[i].substr(prefix.size());
			while (!name.empty() && (name[name.size() - 1] == '\r' || name[name.size() - 1] == '\n' || name[name.size() - 1] == ' '))
				name.erase(name.size() - 1);
			names.push_back(name);
		}
		return names;
	}

	void test_corpus(const std::string& corpus_dir)
	{
		std::vector<std::string> all = corpus_names(corpus_dir);
		check(all.size() >= 26, "the corpus list has every file");

		// file order: byte order of "<name>.ltx", as the locator lists the folder
		std::map<std::string, std::string> ordered;
		for (size_t i = 0; i < all.size(); ++i)
			ordered[all[i] + ".ltx"] = all[i];

		std::map<std::string, tasg::SParsedFile> parsed;
		SCorpus corpus;
		for (std::map<std::string, std::string>::const_iterator it = ordered.begin(); it != ordered.end(); ++it) {
			std::string bytes;
			if (!read_file(corpus_dir + "/" + it->first, bytes)) {
				fail("cannot read " + it->first);
				continue;
			}
			tasg::SParsedFile file;
			tasg::ParseScriptText(bytes, it->second, file);
			parsed[it->second] = file;
			if (file.accepted) {
				corpus.names.push_back(it->second);
				corpus.files.push_back(file);
			}
		}
		corpus.attempted.assign(corpus.names.size(), false);
		corpus.success.assign(corpus.names.size(), false);
		corpus.compiled.resize(corpus.names.size());
		for (size_t i = 0; i < corpus.names.size(); ++i) {
			tasg::SProgram program;
			corpus.CompileSource((int)i, program);
		}

		for (std::map<std::string, std::string>::const_iterator it = ordered.begin(); it != ordered.end(); ++it) {
			const std::string& name = it->second;
			const tasg::SParsedFile& file = parsed[name];
			tasg::SProgram program;
			if (file.accepted)
				corpus.CompileSource(corpus.Find(name), program);
			const std::string dump = tasg::FormatDump(it->first, file, file.accepted ? &program : 0);
			std::string golden;
			if (!read_file(corpus_dir + "/golden/" + name + ".txt", golden)) {
				fail("no golden dump for " + name);
				continue;
			}
			const int line = compare_dump(dump, golden);
			if (line) {
				char text[64];
				std::snprintf(text, sizeof(text), ": first different line %d", line);
				fail("dump " + name + text);
			}
		}
	}

	void test_float_shortest()
	{
		const float values[] = { 0.1f, -44.f, 327.039f, 1e-7f, 16777216.f, bits_float(1u), 30.f, 2.5f, 0.f, -0.f, 1e-5f, 9.99e8f, 1e9f, 1e20f };
		for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
			const std::string text = tasg::FormatFloatShortest(values[i]);
			const float back = (float)std::strtod(text.c_str(), 0);
			check(float_bits(back) == float_bits(values[i]), "FormatFloatShortest round trip of " + text);
		}
		check(tasg::FormatFloatShortest(0.1f) == "0.1", "FormatFloatShortest(0.1f) is 0.1");
		check(tasg::FormatFloatShortest(-44.f) == "-44", "FormatFloatShortest(-44) is -44");
		check(tasg::FormatFloatShortest(30.f) == "30", "FormatFloatShortest(30) is 30");
		check(tasg::FormatFloatShortest(327.039f) == "327.039", "FormatFloatShortest(327.039f) is 327.039");
		check(tasg::FormatFloatShortest(2.5f) == "2.5", "FormatFloatShortest(2.5) is 2.5");
		check(tasg::FormatFloatShortest(16777216.f) == "16777216", "FormatFloatShortest(16777216) is 16777216");
		check(tasg::FormatFloatShortest(1e-7f) == "1e-07", "FormatFloatShortest(1e-7f) is 1e-07");
		check(tasg::FormatFloatShortest(0.f) == "0", "FormatFloatShortest(0) is 0");
		check(tasg::FormatFloatShortest(-0.f) == "-0", "FormatFloatShortest(-0) is -0");
		tasg::SZone zone = tasg::SZone();
		zone.center.x = 324.f; zone.center.y = 6.f; zone.center.z = -161.75f;
		zone.extents.x = 2.f; zone.extents.y = 3.f; zone.extents.z = 0.f;
		zone.yaw_deg = 44.f; zone.pitch_deg = 90.f;
		check(tasg::FormatZoneText(zone) == "zone(324, 6, -161.75 | 2, 3, 0, 44, 90)", "FormatZoneText in fixed notation: " + tasg::FormatZoneText(zone));
	}

	void test_zone_round_trip(const std::string& corpus_dir)
	{
		std::string bytes;
		read_file(corpus_dir + "/tasc_zones.ltx", bytes);
		tasg::SParsedFile file;
		tasg::ParseScriptText(bytes, "tasc_zones", file);
		tasg::SProgram program;
		tasg::CompileTokens(file.event_source, "tasc_zones.ltx", 0, program, 0, 0, 0);
		check(program.zones.size() == 5, "tasc_zones has five zones");
		for (size_t i = 0; i < program.zones.size(); ++i) {
			const tasg::SZone& z = program.zones[i];
			const std::string text = tasg::FormatZoneText(z);
			tasg::SZone back;
			check(tasg::ParseZoneText(text, back), "ParseZoneText reads " + text);
			const float a[8] = { z.center.x, z.center.y, z.center.z, z.extents.x, z.extents.y, z.extents.z, z.yaw_deg, z.pitch_deg };
			const float b[8] = { back.center.x, back.center.y, back.center.z, back.extents.x, back.extents.y, back.extents.z, back.yaw_deg, back.pitch_deg };
			for (int k = 0; k < 8; ++k)
				check(float_bits(a[k]) == float_bits(b[k]), "zone round trip of " + text);
			std::string inner = text.substr(5, text.size() - 6);
			check(tasg::ParseZoneText(inner, back) && float_bits(back.center.x) == float_bits(z.center.x), "ParseZoneText without the wrapper: " + inner);
		}
	}

	void test_first_different_cell()
	{
		tasg::SProgram a;
		tasg::CompileTokens("waitMS(1);zone(1,2,3|1,1,1,0,0);tas_strafebot 1;+forward", "a", 0, a, 0, 0, 0);
		tasg::SProgram b = a;
		check(tasg::FirstDifferentCell(a, b) == -1, "FirstDifferentCell of equal programs is -1");
		b.zones[0].center.y = 2.5f;
		check(tasg::FirstDifferentCell(a, b) == 1, "FirstDifferentCell finds a zone geometry change");
		b = a;
		b.console_commands[0] = "tas_strafebot 0";
		check(tasg::FirstDifferentCell(a, b) == 2, "FirstDifferentCell finds a console text change");
		b = a;
		b.cells[3].value = 0.f;
		check(tasg::FirstDifferentCell(a, b) == 3, "FirstDifferentCell finds a value change");
		b = a;
		b.cells.pop_back();
		check(tasg::FirstDifferentCell(a, b) == 3, "FirstDifferentCell of a prefix is the shorter size");
		check(tasg::FirstDifferentCell(b, a) == 3, "FirstDifferentCell of a prefix, other order");
	}

	struct SKindCase
	{
		const char* token;
		tasg::ETokenKind kind;
		int opcode;
	};

	void test_classify()
	{
		const SKindCase cases[] = {
			{ "+crouch", tasg::eTokHold, 1 }, { "-moveleft", tasg::eTokHold, 2 }, { "+moveright", tasg::eTokHold, 3 },
			{ "+forward", tasg::eTokHold, 4 }, { "+back", tasg::eTokHold, 5 }, { "+walk", tasg::eTokHold, 6 },
			{ "+left", tasg::eTokHold, 7 }, { "+right", tasg::eTokHold, 8 }, { "+up", tasg::eTokHold, 9 },
			{ "+down", tasg::eTokHold, 10 }, { "+leanleft", tasg::eTokHold, 11 }, { "+leanright", tasg::eTokHold, 12 },
			{ "+fire", tasg::eTokHold, 13 }, { "+zoom", tasg::eTokHold, 14 }, { "+jump", tasg::eTokHold, 15 },
			{ "-autosprint", tasg::eTokHold, 16 }, { "+trail", tasg::eTokConsole, 300 }, { "-trail", tasg::eTokConsole, 300 },
			{ "inventory", tasg::eTokPulse, 100 }, { "medkit", tasg::eTokPulse, 101 }, { "bandage", tasg::eTokPulse, 102 },
			{ "sprint", tasg::eTokPulse, 103 }, { "drop", tasg::eTokPulse, 104 }, { "quicksave", tasg::eTokPulse, 105 },
			{ "quickload", tasg::eTokPulse, 106 }, { "jump", tasg::eTokPulse, 107 }, { "knife", tasg::eTokPulse, 108 },
			{ "pistol", tasg::eTokPulse, 109 }, { "rifle", tasg::eTokPulse, 110 }, { "nade", tasg::eTokPulse, 111 },
			{ "binoc", tasg::eTokPulse, 112 }, { "bolt", tasg::eTokPulse, 113 }, { "reload", tasg::eTokPulse, 114 },
			{ "type", tasg::eTokPulse, 115 }, { "launcher", tasg::eTokPulse, 116 }, { "use", tasg::eTokPulse, 117 },
			{ "pause", tasg::eTokPulse, 118 }, { "escape", tasg::eTokPulse, 119 }, { "firemode", tasg::eTokPulse, 120 },
			{ "timeaccel", tasg::eTokPulse, 121 }, { "timedeccel", tasg::eTokPulse, 122 }, { "mouse1click", tasg::eTokPulse, 123 },
			{ "mouse2click", tasg::eTokPulse, 124 },
			{ "waitPH(4)", tasg::eTokWait, 200 }, { "waitMS(5)", tasg::eTokWait, 201 }, { "yawspeed(1)", tasg::eTokFunction, 202 },
			{ "pitchspeed(1)", tasg::eTokFunction, 203 }, { "yaw(1)", tasg::eTokFunction, 204 }, { "pitch(1)", tasg::eTokFunction, 205 },
			{ "cursorX(1)", tasg::eTokFunction, 206 }, { "cursorY(1)", tasg::eTokFunction, 207 }, { "loadingStage(2.5)", tasg::eTokWait, 208 },
			{ "airborne()", tasg::eTokWait, 209 }, { "ground(x)", tasg::eTokWait, 210 }, { "zone(1,2,3|1,1,1,0,0)", tasg::eTokWait, 211 }, { "levelchange(1)", tasg::eTokWait, 231 },
			{ "run(\"a.ltx\")", tasg::eTokInclude, 0 }, { "tas_strafebot 1", tasg::eTokConsole, 300 },
			{ "+bogus", tasg::eTokDropped, 0 }, { "yaw(x)", tasg::eTokDropped, 0 }, { "name(args)", tasg::eTokConsole, 300 },
			{ "airborne", tasg::eTokConsole, 300 },
		};
		for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
			const tasg::STokenInfo info = tasg::Classify(cases[i].token);
			check(info.kind == cases[i].kind && info.opcode == cases[i].opcode, std::string("Classify ") + cases[i].token);
		}
		const tasg::STokenInfo run = tasg::Classify("run(\"Tasc_A.ltx\")");
		check(run.name == "Tasc_A", "Classify run() names the target without quotes and .ltx");
		const tasg::STokenInfo bogus = tasg::Classify("+bogus");
		check(bogus.diagnostic == "unknown toggle token '+bogus'", "Classify +bogus diagnostic: " + bogus.diagnostic);
		const tasg::STokenInfo hold = tasg::Classify("- Forward");
		check(!hold.hold_on && hold.name == "forward", "Classify - Forward");
		const tasg::STokenInfo stage = tasg::Classify("loadingStage(2.5)");
		check(float_bits(stage.value) == float_bits(3.f), "Classify loadingStage value as compiled");
		const tasg::STokenInfo zone = tasg::Classify("zone(1,2,3|1,1,1,0,0)");
		check(zone.has_zone && zone.zone.center.z == 3.f, "Classify zone has the zone");
	}

	void test_token_map()
	{
		tasg::SProgram program;
		std::vector<int> cell_token;
		std::vector<tasg::STokenInfo> tokens;
		std::vector<tasg::SDiagnostic> diagnostics;
		tasg::CompileTokens("waitMS(1);;+bogus;zone(1,2,3|1,1,1,0,0);jump", "x.ltx", 0, program, &cell_token, &tokens, &diagnostics);
		check(tokens.size() == 4, "four top-level tokens");
		check(cell_token.size() == 3 && cell_token[0] == 0 && cell_token[1] == 2 && cell_token[2] == 3, "cell to token map");
		check(diagnostics.size() == 1 && diagnostics[0].token == 1 && diagnostics[0].text == "unknown toggle token '+bogus' in 'x.ltx'",
			"diagnostic of +bogus");
	}

	// The autostart key of [script_stats] (spec R10) and the script_type text the library's reject reasons use.
	void test_autostart_key()
	{
		struct SCase { const char* line; bool autostart; };
		const SCase cases[] = {
			{ "", true }, { "autostart = on", true }, { "autostart = off", false }, { "AUTOSTART = OFF", false },
			{ "autostart = 0", false }, { "autostart = 1", true }, { "autostart = false", false }, { "autostart = true", true },
			{ "autostart = \"off\"", false }, { "autostart = off // comment", false }, { "autostart = no", true },
			{ "autostart = off ; note", true }, { "autostart = off\nautostart = maybe", true }, { "autostart = on\nautostart = off", false },
		};
		for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
			const std::string bytes = std::string("[script_stats]\nscript_type = default\n") + cases[i].line + "\n[script_event]\nwaitMS(1)\n";
			tasg::SParsedFile file;
			tasg::ParseScriptText(bytes, "t", file);
			check(file.accepted && file.header.autostart == cases[i].autostart, std::string("autostart of '") + cases[i].line + "'");
		}
		tasg::SParsedFile file;
		tasg::ParseScriptText("[script_stats]\nscript_type = default\nautostart = off\n", "t", file);
		tasg::ParseScriptText("[script_stats]\nlevel_name = x\n", "t", file);
		check(!file.accepted && file.header.autostart && !file.has_script_type && file.script_type_text.empty(), "a second parse resets autostart and script_type");
		tasg::ParseScriptText("[script_stats]\nscript_type = Level ; note\n", "t", file);
		check(!file.accepted && file.has_script_type && file.script_type_text == "level ; note", "script_type_text keeps the unknown type");
		const tasg::SParsedFile empty;
		check(empty.header.autostart && !empty.has_script_type, "a default SParsedFile has autostart on and no script_type");
		std::printf("test_autostart_key: %u cases\n", (unsigned)(sizeof(cases) / sizeof(cases[0])));
	}

	// level_name_text keeps the level name as written (quotes stripped); header.level_name and level_key are the normalised key.
	void test_level_name_text()
	{
		tasg::SParsedFile file;
		tasg::ParseScriptText("[script_stats]\nscript_type = level\nlevel_name = l01_escape\nstart_zone = zone(1,2,3|1,1,1,0,0)\n[script_event]\nwaitMS(1)\n", "t", file);
		check(file.accepted && file.level_name_text == "l01_escape", "level_name_text is l01_escape as written");
		check(file.header.level_name == "l01escape" && file.header.level_key == "l01escape", "level_name and level_key are the normalised key");
		tasg::ParseScriptText("[script_stats]\nscript_type = default\nlevel_name = \"L05_Bar\"\n", "t", file);
		check(file.accepted && file.level_name_text == "L05_Bar" && file.header.level_key == "l05bar", "quoted level_name keeps its case");
		tasg::ParseScriptText("[script_stats]\nscript_type = default\n", "t", file);
		check(file.accepted && file.level_name_text.empty(), "a second parse resets level_name_text");
		const tasg::SParsedFile empty;
		check(empty.level_name_text.empty(), "a default SParsedFile has no level_name_text");
		std::printf("test_level_name_text: ran\n");
	}

	// [editor] keys (plan 2026-12-03-tas-loot-live-vs-true, W2): every key = value line kept in order, keys lower case, values
	// trimmed and whole; absent keys read empty; malformed lines (no '=') skipped; other sections untouched by them.
	void test_editor_keys()
	{
		tasg::SParsedFile file;
		const std::string text = "[script_stats]\r\nscript_type = level_hardreload\r\nlevel_name = l10_radar\r\nstart_zone = zone(1,2,3|1,1,1,0,0)\r\n"
			"[script_event]\r\nwaitMS(1)\r\n[editor]\r\nverified_hash = 1884E390\r\nStart_World = 1 0FCF2BC9 1557B78D 1 0\r\n"
			"start_obj_0 =  rad_stalker_dead 12345678 -  \r\nstart_env = tas_strafebot=1 ui_aspect=1.3333 // not a comment\r\n"
			"start_actor =\r\nrun_hash = ABCDEF01\r\nno equals sign here\r\n; start_world = 9\r\nstart_world = 1 00000000 00000000 0 0\r\n";
		tasg::ParseScriptText(text, "t", file);
		check(file.accepted && file.event_source == "waitMS(1)", "[editor] keys leave the script parsed as before");
		check(tasg::EditorValue(file, "start_world") == "1 0FCF2BC9 1557B78D 1 0", "start_world parsed (key lower case, first value wins)");
		check(tasg::EditorValue(file, "START_WORLD") == "1 0FCF2BC9 1557B78D 1 0", "EditorValue compares the key lower case");
		check(tasg::EditorValue(file, "start_obj_0") == "rad_stalker_dead 12345678 -", "start_obj_0 trimmed");
		check(tasg::EditorValue(file, "start_env") == "tas_strafebot=1 ui_aspect=1.3333 // not a comment", "a value is kept whole, no comment strip");
		check(tasg::EditorValue(file, "start_actor").empty(), "an empty value reads empty");
		check(tasg::EditorValue(file, "run_hash") == "ABCDEF01", "an unknown key (run_*) stays readable");
		check(tasg::EditorValue(file, "verified_hash") == "1884E390", "verified_hash parsed");
		check(tasg::EditorValue(file, "start_hash").empty(), "an absent key reads empty");
		check(file.editor_values.size() == 8, "eight key lines kept (the line without '=' skipped, the ';' line has '=')");
		bool comment_key = false;
		for (size_t i = 0; i < file.editor_values.size(); ++i)
			comment_key = comment_key || file.editor_values[i].first == "; start_world";
		check(comment_key, "a ';' line with '=' is a key as in the editor's document");
		// Absent: no [editor] section.
		tasg::ParseScriptText("[script_stats]\nscript_type = default\n[script_event]\nwaitMS(1)\n", "t", file);
		check(file.accepted && file.editor_values.empty() && tasg::EditorValue(file, "start_world").empty(), "a second parse without [editor] has no keys");
		// [editor] keys do not reach [script_stats] and the reverse.
		tasg::ParseScriptText("[editor]\nscript_type = level\nlevel_name = x\n[script_stats]\nscript_type = default\nstart_world = 1\n", "t", file);
		check(file.accepted && file.header.type == tasg::eScriptDefault && file.level_name_text.empty(), "[editor] keys are not header keys");
		check(tasg::EditorValue(file, "start_world").empty() && tasg::EditorValue(file, "script_type") == "level", "header keys are not [editor] keys");
		// Malformed lines only.
		tasg::ParseScriptText("[script_stats]\nscript_type = default\n[editor]\nstart_world\n=\n", "t", file);
		check(file.editor_values.size() == 1 && file.editor_values[0].first.empty() && file.editor_values[0].second.empty(),
			"a line without '=' is skipped; '=' alone gives an empty key and value");
		const tasg::SParsedFile empty;
		check(empty.editor_values.empty(), "a default SParsedFile has no [editor] keys");
		std::printf("test_editor_keys: ran\n");
	}

	// The run check (plan 2026-12-03-tas-loot-live-vs-true, R; xrGame/tas_editor/core/TasEdRunCheck.h): the engine reads
	// run_hash, run_extra and run_blocks from [editor] and turns them and its own records into the lines.
	void test_run_check_keys()
	{
		using namespace tased;
		tasg::SParsedFile file;
		const std::string text = "[script_stats]\r\nscript_type = level_hardreload\r\nlevel_name = l10_radar\r\nstart_zone = zone(1,2,3|1,1,1,0,0)\r\n"
			"[script_event]\r\nwaitMS(1)\r\n[editor]\r\nRUN_HASH = DC35C5E3 1719 825C764C C381A96A 1343\r\n"
			"run_extra = 11.4660 31 2 01234567 540950A3\r\nrun_blocks = 100 11111111 22222222\r\n";
		tasg::ParseScriptText(text, "t", file);
		check(file.accepted && file.event_source == "waitMS(1)", "run keys leave the script parsed as before");
		const std::string h = tasg::EditorValue(file, "run_hash"), e = tasg::EditorValue(file, "run_extra"), b = tasg::EditorValue(file, "run_blocks");
		check(h == "DC35C5E3 1719 825C764C C381A96A 1343" && e == "11.4660 31 2 01234567 540950A3" && b == "100 11111111 22222222", "run keys read (key lower case)");
		SRunStored stored;
		SRunResult r;
		check(RunPrepare("radmain2", h, e, b, 0x825C764Cu, stored, r), "keys of the script's tokens arm the check");
		check(stored.hash.hash == 0xDC35C5E3u && stored.hash.records == 1719 && stored.hash.unvouched == 1343 && stored.extra.items == 31
			&& stored.extra.belt == 2 && stored.extra.bag == 0x540950A3u && stored.has_blocks && stored.blocks.prefix.size() == 2, "stored values parsed");
		// Not armed: absent, malformed, other tokens.
		check(!RunPrepare("radmain2", "", e, b, 0x825C764Cu, stored, r) && r.verdict == eRunNoKeys
			&& r.line == "run check: 'radmain2' has no stored editor path (open and Save it in the editor)" && !r.red, "no keys line");
		check(!RunPrepare("radmain2", "DC35C5E3 1719", e, b, 0x825C764Cu, stored, r)
			&& r.line == "run check: 'radmain2' has a malformed stored editor path (open and Save it in the editor)", "malformed run_hash");
		check(!RunPrepare("radmain2", h, "", b, 0x825C764Cu, stored, r) && r.verdict == eRunNoKeys, "run_extra is required");
		check(!RunPrepare("radmain2", h, e, "100 XYZ", 0x825C764Cu, stored, r) && r.verdict == eRunNoKeys, "malformed run_blocks");
		check(!RunPrepare("radmain2", h, e, b, 0x12345678u, stored, r) && r.verdict == eRunNotChecked
			&& r.line == "run check: not checked, stored keys belong to another script text", "other tokens");
		check(RunPrepare("radmain2", h, e, "", 0x825C764Cu, stored, r) && !stored.has_blocks, "run_blocks may be absent");
		std::vector<std::string> names;
		names.push_back("radmain.ltx"); names.push_back("radmain2.ltx");
		RunNotCheckedMatched(names, r);
		check(r.verdict == eRunNotChecked && r.line == "run check: not checked, 2 level scripts matched (radmain.ltx radmain2.ltx)", "two matched scripts");
		RunNotFinished("radmain2", false, 812, r);
		check(r.line == "run check 'radmain2': not checked, the program stopped before its end (record 812)" && !r.red, "stopped before the end");
		RunNotFinished("radmain2", true, 5, r);
		check(r.line == "run check 'radmain2': not checked, a load came while the program ran (record 5)", "load in the program");
		// The running hash: the prefix after every block equals the one-shot hash of that many lines.
		CRunHasher all, part;
		all.Begin(3);
		for (int i = 0; i < 7; ++i) { char line[32]; std::snprintf(line, sizeof(line), "%d 0 0 rec", i); all.Add(line); }
		part.Begin(0);
		for (int i = 0; i < 6; ++i) { char line[32]; std::snprintf(line, sizeof(line), "%d 0 0 rec", i); part.Add(line); }
		check(all.records == 7 && all.prefix.size() == 2 && all.prefix[1] == part.hash && part.prefix.empty(), "block prefix = hash of the first 2 * block lines");
		// The compare.
		RunPrepare("radmain2", h, e, b, 0x825C764Cu, stored, r);
		std::vector<unsigned> prefix;
		prefix.push_back(0x11111111u); prefix.push_back(0x22222222u);
		SRunExtra run = stored.extra;
		SRunHit nohit;
		RunCompare("radmain2", stored, 1719, 0xDC35C5E3u, prefix, true, run, nohit, r);
		check(r.verdict == eRunEqual && r.line == "run check 'radmain2': equal to the editor's path" && !r.red && r.hud.empty(), "equal line");
		run.weight = 11.4665f;
		RunCompare("radmain2", stored, 1719, 0xDC35C5E3u, prefix, true, run, nohit, r);
		check(r.verdict == eRunEqual, "weight within 1e-3 is equal");
		run.weight = 11.1660f;
		RunCompare("radmain2", stored, 1719, 0xDC35C5E3u, prefix, true, run, nohit, r);
		check(r.verdict == eRunDiffersInventory && r.red && r.line == "! run check 'radmain2': DIFFERS (inventory: weight 11.1660, editor 11.4660)"
			&& r.hud == "run check 'radmain2': DIFFERS (inventory: weight 11.1660, editor 11.4660)", "inventory line names the weight");
		run = stored.extra; run.belt = 3;
		RunCompare("radmain2", stored, 1719, 0xDC35C5E3u, prefix, true, run, nohit, r);
		check(r.line == "! run check 'radmain2': DIFFERS (inventory: belt 3, editor 2)", "inventory line names the belt");
		run = stored.extra; run.bag = 0x1u;
		RunCompare("radmain2", stored, 1719, 0xDC35C5E3u, prefix, true, run, nohit, r);
		check(r.line == "! run check 'radmain2': DIFFERS (inventory: bag 00000001, editor 540950A3)", "inventory line names the bag");
		run = stored.extra; run.items = 30; run.inv_hash = 0x2u;
		RunCompare("radmain2", stored, 1719, 0xDC35C5E3u, prefix, true, run, nohit, r);
		check(r.line == "! run check 'radmain2': DIFFERS (inventory: items 30, editor 31)", "the first field in E1's order");
		run = stored.extra;
		// Path: the first differing block, the tail after the last block, a short run; and without blocks.
		std::vector<unsigned> p2 = prefix; p2[1] = 0x33333333u;
		RunCompare("radmain2", stored, 1719, 0xABCDEF01u, p2, true, run, nohit, r);
		check(r.verdict == eRunDiffersPath && r.line == "! run check 'radmain2': DIFFERS (path) in ticks 100-199", "block 2 differs");
		RunCompare("radmain2", stored, 1719, 0xABCDEF01u, prefix, true, run, nohit, r);
		check(r.line == "! run check 'radmain2': DIFFERS (path) in ticks 200-1718", "after the last stored block: the rest");
		std::vector<unsigned> p1(1, 0x11111111u);
		RunCompare("radmain2", stored, 150, 0xABCDEF01u, p1, true, run, nohit, r);
		check(r.line == "! run check 'radmain2': DIFFERS (path) in ticks 100-199", "a run that ended inside block 2");
		RunCompare("radmain2", stored, 1720, 0xDC35C5E3u, prefix, true, run, nohit, r);
		check(r.verdict == eRunDiffersPath, "another record count differs even with the same hash");
		SRunStored plain = stored;
		plain.has_blocks = false;
		RunCompare("radmain2", plain, 1719, 0xABCDEF01u, p2, true, run, nohit, r);
		check(r.line == "! run check 'radmain2': DIFFERS (path)" && r.hud == "run check 'radmain2': DIFFERS (path)", "the core path line without blocks");
		// Hit attribution.
		SRunHit hit;
		hit.has = true; hit.who = "rad_killer_sniper"; hit.tick = 1342;
		RunCompare("radmain2", plain, 1719, 0xABCDEF01u, p2, true, run, hit, r);
		check(r.line == "! run check 'radmain2': DIFFERS (path) (first hit by rad_killer_sniper at tick 1342; prediction not vouched from 1343)", "hit and unvouched");
		plain.hash.unvouched = -1;
		RunCompare("radmain2", plain, 1719, 0xABCDEF01u, p2, true, run, hit, r);
		check(r.line == "! run check 'radmain2': DIFFERS (path) (first hit by rad_killer_sniper at tick 1342)", "hit without an unvouching notice");
		RunCompare("radmain2", plain, 1719, 0xDC35C5E3u, prefix, true, run, hit, r);
		check(r.verdict == eRunEqual && r.line == "run check 'radmain2': equal to the editor's path", "a hit adds nothing to the equal line");
		RunCompare("radmain2", plain, 1719, 0xDC35C5E3u, prefix, false, run, nohit, r);
		check(r.verdict == eRunDiffersInventory, "no inventory reading is a difference");
		// The verdict (S8 gate row 5): a program still running past the stored finish differs, whatever ends it; the
		// hasher stops at the finish, so records = 1719 and the prefix is that of [0, finish).
		RunVerdict("radmain2", stored, false, false, true, 1719, 0xABCDEF01u, p2, true, run, nohit, r);
		check(r.verdict == eRunDiffersPath && r.line == "! run check 'radmain2': DIFFERS (path) in ticks 100-199", "past the finish, unfinished: block");
		RunVerdict("radmain2", stored, false, false, true, 1719, 0xDC35C5E3u, prefix, true, run, nohit, r);
		check(r.verdict == eRunDiffersPath && r.line == "! run check 'radmain2': DIFFERS (path) in ticks 200-1719", "past the finish with an equal prefix still differs");
		RunVerdict("radmain2", stored, false, true, true, 1719, 0xABCDEF01u, p2, true, run, nohit, r);
		check(r.verdict == eRunDiffersPath, "a load after the finish record still differs");
		RunVerdict("radmain2", stored, true, false, true, 1719, 0xDC35C5E3u, prefix, true, run, nohit, r);
		check(r.verdict == eRunDiffersPath, "a finish after the stored finish differs");
		hit.has = true; hit.who = "rad_entrance_stalker_monolith3"; hit.tick = 1117;
		SRunStored withu = stored; withu.hash.unvouched = 1343;
		RunVerdict("radmain2", withu, false, false, true, 1719, 0xABCDEF01u, p2, true, run, hit, r);
		check(r.line == "! run check 'radmain2': DIFFERS (path) in ticks 100-199 (first hit by rad_entrance_stalker_monolith3 at tick 1117; prediction not vouched from 1343)"
			&& r.hud == "run check 'radmain2': DIFFERS (path) in ticks 100-199", "past the finish with the hit suffix");
		RunVerdict("radmain2", stored, false, false, false, 812, 0xABCDEF01u, p1, true, run, nohit, r);
		check(r.verdict == eRunNotChecked && r.line == "run check 'radmain2': not checked, the program stopped before its end (record 812)", "a stop before the finish");
		RunVerdict("radmain2", stored, true, true, false, 5, 0xABCDEF01u, p1, true, run, nohit, r);
		check(r.verdict == eRunNotChecked && r.line == "run check 'radmain2': not checked, a load came while the program ran (record 5)", "a load before the finish");
		RunVerdict("radmain2", stored, true, false, false, 1719, 0xDC35C5E3u, prefix, true, run, nohit, r);
		check(r.verdict == eRunEqual, "the finish at the stored finish compares");
		// Review 1, finding 1: an appended default script. The program is the level script's cells [0, level_cells) and
		// the default script's cells after them; RunLevelCellsDone says when the level script's own cells are done.
		check(RunLevelCellsDone(5, 5, 8, false), "level cells done: ip 5, level 5, total 8");
		check(!RunLevelCellsDone(5, 5, 8, true), "level cells done: a pending wait holds the verdict");
		check(!RunLevelCellsDone(4, 5, 8, false), "level cells done: ip 4 is still a level cell");
		check(RunLevelCellsDone(6, 5, 8, false), "level cells done: ip 6 is inside the default cells");
		check(!RunLevelCellsDone(8, 5, 8, false), "level cells done: the program's end belongs to Stop");
		check(!RunLevelCellsDone(0, 8, 8, false) && !RunLevelCellsDone(5, 8, 8, false) && !RunLevelCellsDone(8, 8, 8, false),
			"level cells done: a level script alone never takes the verdict there");
		// The calls RunCheckAtLevelEnd makes (FinishRunCheck(true, false): finished, no load, not over, records [0, finish)).
		RunVerdict("radmain2", stored, true, false, false, 1719, 0xDC35C5E3u, prefix, true, run, nohit, r);
		check(r.verdict == eRunEqual && r.line == "run check 'radmain2': equal to the editor's path" && !r.red && r.hud.empty(),
			"level cells done with a default script appended: equal");
		SRunStored raised = stored; raised.extra.items = stored.extra.items + 1;
		RunVerdict("radmain2", raised, true, false, false, 1719, 0xDC35C5E3u, prefix, true, run, nohit, r);
		check(r.verdict == eRunDiffersInventory && r.red && r.line == "! run check 'radmain2': DIFFERS (inventory: items 31, editor 32)"
			&& r.hud == "run check 'radmain2': DIFFERS (inventory: items 31, editor 32)", "level cells done with a default script appended: inventory differs");
		// Review 1, finding 2: a Save whose prediction has no finish writes start_world and an empty run_hash.
		const std::string no_finish = "run check 'radmain2': not checked, the stored prediction has no finish (the editor's prediction stops before the program's end, for example at a level changer)";
		check(RunNoFinish("radmain2", "", "2 l10_radar 825C764C C381A96A 49", r) && r.verdict == eRunNotChecked && r.line == no_finish && !r.red && r.hud.empty(),
			"no finish: start_world stored, run_hash empty");
		check(!RunNoFinish("radmain2", "", "", r), "no finish: without start_world it is not this case");
		check(!RunPrepare("radmain2", "", e, b, 0x825C764Cu, stored, r) && r.verdict == eRunNoKeys
			&& r.line == "run check: 'radmain2' has no stored editor path (open and Save it in the editor)", "no finish: then the no keys line is unchanged");
		check(!RunNoFinish("radmain2", h, "2 l10_radar 825C764C C381A96A 49", r), "no finish: a full run_hash is checked");
		std::printf("test_run_check_keys: ran\n");
	}

	// script_type level_hardreload and level_reload (plan 2026-11-27-tas-level-reload-types, 1.1): a level script with a reload.
	void test_reload_types()
	{
		struct SCase { const char* type; bool accepted; int type_value; int reload; };
		const SCase cases[] = {
			{ "level", true, tasg::eScriptLevel, tasg::eReloadNone },
			{ "level_hardreload", true, tasg::eScriptLevel, tasg::eReloadHard },
			{ "level_reload", true, tasg::eScriptLevel, tasg::eReloadSoft },
			{ "Level_HardReload", true, tasg::eScriptLevel, tasg::eReloadHard },
			{ "LEVEL_RELOAD", true, tasg::eScriptLevel, tasg::eReloadSoft },
			{ "default", true, tasg::eScriptDefault, tasg::eReloadNone },
			{ "extended", true, tasg::eScriptExtended, tasg::eReloadNone },
			{ "level_hard_reload", false, tasg::eScriptInvalid, tasg::eReloadNone },
			{ "hardreload", false, tasg::eScriptInvalid, tasg::eReloadNone },
		};
		for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
			const std::string bytes = std::string("[script_stats]\nscript_type = ") + cases[i].type
				+ "\nlevel_name = l02_garbage\nstart_zone = zone(1,2,3|1,1,1,0,0)\n[script_event]\nwaitMS(1)\n";
			tasg::SParsedFile file;
			tasg::ParseScriptText(bytes, "t", file);
			check(file.accepted == cases[i].accepted && (int)file.header.type == cases[i].type_value && (int)file.header.reload == cases[i].reload,
				std::string("reload type of '") + cases[i].type + "'");
		}
		tasg::SParsedFile file;
		tasg::ParseScriptText("[script_stats]\nscript_type = level_hardreload\nlevel_name = l02_garbage\n", "t", file);
		check(!file.accepted && file.header.type == tasg::eScriptLevel && file.reject_reason == "is missing a valid start_zone=zone(...) definition",
			"level_hardreload without start_zone is rejected with the level reason");
		tasg::ParseScriptText("[script_stats]\nscript_type = level_reload\nstart_zone = zone(1,2,3|1,1,1,0,0)\n", "t", file);
		check(!file.accepted && file.reject_reason == "is missing level_name=", "level_reload without level_name is rejected with the level reason");
		tasg::ParseScriptText("[script_stats]\nscript_type = level_reload\nlevel_name = x\nstart_zone = zone(1,2,3|1,1,1,0,0)\n", "t", file);
		check(file.accepted && file.header.reload == tasg::eReloadSoft && file.script_type_text == "level_reload", "script_type_text keeps level_reload");
		tasg::ParseScriptText("[script_stats]\nscript_type = default\n", "t", file);
		check(file.accepted && file.header.reload == tasg::eReloadNone, "a second parse resets reload");
		const tasg::SParsedFile empty;
		check(empty.header.reload == tasg::eReloadNone, "a default SParsedFile has no reload");
		tasg::ParseScriptText("[script_stats]\nscript_type = level_hardreload\nlevel_name = x\nstart_zone = zone(1,2,3|1,1,1,0,0)\n", "t", file);
		check(tasg::FormatDump("t.ltx", file, 0).find("type level\r\nreload hard\r\n") != std::string::npos, "dump of level_hardreload has reload hard");
		tasg::ParseScriptText("[script_stats]\nscript_type = level_reload\nlevel_name = x\nstart_zone = zone(1,2,3|1,1,1,0,0)\n", "t", file);
		check(tasg::FormatDump("t.ltx", file, 0).find("type level\r\nreload soft\r\n") != std::string::npos, "dump of level_reload has reload soft");
		tasg::ParseScriptText("[script_stats]\nscript_type = level\nlevel_name = x\nstart_zone = zone(1,2,3|1,1,1,0,0)\n", "t", file);
		check(tasg::FormatDump("t.ltx", file, 0).find("reload ") == std::string::npos, "dump of a plain level script has no reload line");
		std::printf("test_reload_types: %u cases\n", (unsigned)(sizeof(cases) / sizeof(cases[0])));
	}

	// The first word of a console cell, cut as CConsole::ExecuteCommand cuts its line: a space, a tab
	// and a line end separate, separators before the name are skipped, the case stays.
	void test_console_command_name()
	{
		struct SCase { const char* cell; const char* name; };
		const SCase cases[] = {
			{ "tas_strafebot 1", "tas_strafebot" }, { "tas_strafebot\t1", "tas_strafebot" }, { "tas_strafebot\n1", "tas_strafebot" },
			{ "\t tas_strafebot_side\t\t2", "tas_strafebot_side" }, { "  hud_crosshair", "hud_crosshair" }, { "Tas_Lockstep 2", "Tas_Lockstep" },
			{ "+trail", "+trail" }, { "", "" }, { " \t\n", "" }, { "name\rx 1", "name\rx" },
		};
		for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
			check(tasg::ConsoleCommandName(cases[i].cell) == cases[i].name, std::string("console command name of '") + cases[i].cell + "'");
		check(tasg::ConsoleCommandName(std::string("a\0b c", 5)) == "a", "a NUL ends the console command name");
		std::printf("test_console_command_name: %u cases\n", (unsigned)(sizeof(cases) / sizeof(cases[0])));
		// quickhardload is a plain console token: one console cell, text unchanged, never a quickload or quicksave trigger.
		const char* hard[] = { "quickhardload", "quickhardload radarraw" };
		for (int k = 0; k < 2; ++k) {
			tasg::SProgram program;
			tasg::CompileTokens(hard[k], "hard", 0, program, 0, 0, 0);
			const bool one = program.cells.size() == 1 && program.cells[0].opcode == tasg::opConsoleCommand
				&& program.console_commands.size() == 1 && program.console_commands[0] == hard[k]
				&& program.cells[0].opcode != tasg::opTriggerQuickload && program.cells[0].opcode != tasg::opTriggerQuicksave;
			check(one, std::string("'") + hard[k] + "' compiles to one console cell");
		}
	}

	void test_default_initialisers()
	{
		const tasg::SParsedFile file;
		check(!file.accepted && !file.has_stats_section && file.header.type == tasg::eScriptInvalid && !file.header.has_start_zone
			&& file.header.start_zone.extents.x == 0.f, "a default SParsedFile is a rejected, empty file");
		const tasg::STokenInfo info;
		check(info.kind == tasg::eTokConsole && info.opcode == 0 && !info.hold_on && info.value == 0.f && !info.has_zone
			&& info.zone.center.x == 0.f, "a default STokenInfo is empty");
		std::vector<std::string> parts;
		tasg::SplitPipeTokens(" a | b ", parts);
		check(parts.size() == 2 && parts[0] == "a" && parts[1] == "b", "public SplitPipeTokens");
		tasg::SVec3 v;
		check(tasg::ParseVector3("1, 2, 3", v) && v.z == 3.f, "public ParseVector3");
	}

	bool same_token(const tasg::STokenInfo& a, const tasg::STokenInfo& b)
	{
		return a.kind == b.kind && a.opcode == b.opcode && float_bits(a.value) == float_bits(b.value) && a.has_lift == b.has_lift
			&& a.lift.cmp == b.lift.cmp && float_bits(a.lift.value) == float_bits(b.lift.value)
			&& a.lift.key == b.lift.key && a.lift.opposite == b.lift.opposite && a.lift.count == b.lift.count
			&& float_bits(a.lift.up) == float_bits(b.lift.up) && float_bits(a.lift.down) == float_bits(b.lift.down)
			&& a.lift.lead == b.lift.lead && a.lift.extra == b.lift.extra
			&& float_bits(a.lift.target) == float_bits(b.lift.target) && float_bits(a.lift.floor) == float_bits(b.lift.floor)
			&& float_bits(a.lift.cap) == float_bits(b.lift.cap) && float_bits(a.lift.final_y) == float_bits(b.lift.final_y)
			&& a.lift.has_floor == b.lift.has_floor && a.lift.has_cap == b.lift.has_cap && a.lift.has_final == b.lift.has_final
			&& a.lift.has_start == b.lift.has_start && float_bits(a.lift.start_y) == float_bits(b.lift.start_y)
			&& a.lift.has_ceiling == b.lift.has_ceiling && float_bits(a.lift.ceiling) == float_bits(b.lift.ceiling)
			&& a.lift.has_lead == b.lift.has_lead && a.lift.has_lazy == b.lift.has_lazy && a.lift.turn_key == b.lift.turn_key;
	}

	// One token, compiled alone: its cells as "(opcode, value)" pairs.
	std::string cells_of(const std::string& text)
	{
		tasg::SProgram program;
		tasg::CompileTokens(text, "x.ltx", 0, program, 0, 0, 0);
		std::string out;
		char buffer[64];
		for (size_t i = 0; i < program.cells.size(); ++i) {
			std::snprintf(buffer, sizeof(buffer), "(%d, %s)", program.cells[i].opcode, tasg::FormatFloatShortest(program.cells[i].value).c_str());
			out += buffer;
		}
		return out;
	}

	void check_lift_round_trip(const char* text)
	{
		const tasg::STokenInfo info = tasg::Classify(text);
		check(info.has_lift && tasg::FormatLiftText(info) == text, std::string("FormatLiftText(Classify(t)) == t for ") + text
			+ ": " + tasg::FormatLiftText(info));
		check(same_token(tasg::Classify(tasg::FormatLiftText(info)), info), std::string("Classify(FormatLiftText(i)) == i for ") + text);
	}

	// levelchange(n) (design 2026-11-24-tas-levelchange-gate, 5.1): a wait with one cell (231, 0 or 1).
	void test_levelchange_tokens()
	{
		const tasg::STokenInfo yes = tasg::Classify("levelchange(1)");
		check(yes.kind == tasg::eTokWait && yes.opcode == tasg::opWaitLevelChange && yes.opcode == 231 && yes.value == 1.f,
			"Classify levelchange(1)");
		const tasg::STokenInfo no = tasg::Classify("levelchange(0)");
		check(no.kind == tasg::eTokWait && no.opcode == 231 && no.value == 0.f, "Classify levelchange(0)");
		const tasg::STokenInfo empty = tasg::Classify("levelchange()");
		check(empty.kind == tasg::eTokWait && empty.opcode == 231 && empty.value == 1.f, "levelchange() answers Yes");
		const char* bad[] = { "2", "-1", "0.5", "yes", "1,0" };
		for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
			const tasg::STokenInfo info = tasg::Classify(std::string("levelchange(") + bad[i] + ")");
			check(info.kind == tasg::eTokDropped && info.diagnostic == std::string("invalid levelchange() argument '") + bad[i] + "'",
				std::string("levelchange(") + bad[i] + ") is dropped: " + info.diagnostic);
		}
		check(cells_of("levelchange(0)") == "(231, 0)", "levelchange(0) cells: " + cells_of("levelchange(0)"));
		check(cells_of("levelchange(1)") == "(231, 1)", "levelchange(1) cells: " + cells_of("levelchange(1)"));
		tasg::SProgram program;
		tasg::CompileTokens("+back;levelchange(0);-back;", "x.ltx", 0, program, 0, 0, 0);
		check(program.cells.size() == 3 && program.cells[1].opcode == 231, "round trip keeps levelchange between +back and -back");
		std::vector<std::string> tokens;
		tasg::SplitTokens("+back;levelchange(0);-back;", tokens);
		std::string joined;
		for (size_t i = 0; i < tokens.size(); ++i)
			joined += tokens[i] + ";";
		check(joined == "+back;levelchange(0);-back;", "the text +back;levelchange(0);-back; is kept: " + joined);
	}

	// liftexit() (design 2026-11-21-tas-elevator, 4.2, 9): a wait with one cell (224, 0).
	void test_lift_exit()
	{
		const tasg::STokenInfo info = tasg::Classify("liftexit()");
		check(info.kind == tasg::eTokWait && info.opcode == tasg::opWaitLiftExit && info.opcode == 224 && info.has_lift
			&& info.value == 0.f && info.name == "liftexit", "Classify liftexit()");
		const tasg::STokenInfo mixed = tasg::Classify("LiftExit()");
		check(same_token(mixed, info) && mixed.name == "liftexit", "Classify LiftExit() as liftexit()");
		const tasg::STokenInfo argument = tasg::Classify("liftexit(1)");
		check(argument.kind == tasg::eTokDropped && argument.diagnostic == "invalid liftexit() argument '1'",
			"liftexit(1) is dropped: " + argument.diagnostic);
		check(cells_of("liftexit()") == "(224, 0)", "liftexit() cells: " + cells_of("liftexit()"));
		check(cells_of("LiftExit()") == "(224, 0)", "LiftExit() cells: " + cells_of("LiftExit()"));
		check(cells_of("liftexit(1)") == "", "liftexit(1) has no cell");
		check_lift_round_trip("liftexit()");
		check(tasg::FormatLiftText(mixed) == "liftexit()", "LiftExit() is written as liftexit()");
		const tasg::STokenInfo plain;
		check(!plain.has_lift && plain.lift.key == 0 && plain.lift.cmp.empty() && plain.lift.value == 0.f && !plain.lift.has_floor,
			"a default STokenInfo has no lift");
	}

	std::string cell_text(int opcode, float value)
	{
		char buffer[64];
		std::snprintf(buffer, sizeof(buffer), "(%d, %s)", opcode, tasg::FormatFloatShortest(value).c_str());
		return buffer;
	}

	// velH and velV (design 2026-11-21-tas-elevator, 5): four operators, a bare number is >=, a strict
	// operator compiles to the neighbouring float (2^-126 next to 0: the bits 0x00800000 or 0x80800000,
	// never FLT_MIN, which is -FLT_MAX in engine sources).
	float float_of_bits(uint32_t bits)
	{
		float value;
		std::memcpy(&value, &bits, sizeof(value));
		return value;
	}

	uint32_t bits_of_float(float value)
	{
		uint32_t bits;
		std::memcpy(&bits, &value, sizeof(bits));
		return bits;
	}

	void check_dropped(const char* name, const char* args);

	void test_speed_gates()
	{
		const float min_normal = float_of_bits(0x00800000u);
		const float minus_min_normal = float_of_bits(0x80800000u);
		struct SCase { const char* text; int opcode; float value; const char* cmp; float written; };
		const SCase cases[] = {
			{ "velH(>=5)", 212, 5.f, ">=", 5.f },
			{ "velH(<=5)", 213, 5.f, "<=", 5.f },
			{ "velV(>=-2)", 214, -2.f, ">=", -2.f },
			{ "velV(<=-16)", 215, -16.f, "<=", -16.f },
			{ "velH(5)", 212, 5.f, ">=", 5.f },
			{ "velh(>=5)", 212, 5.f, ">=", 5.f },
			{ "VELV( <= -16 )", 215, -16.f, "<=", -16.f },
			{ "velH(>5)", 212, nextafterf(5.f, INFINITY), ">", 5.f },
			{ "velH(<5)", 213, nextafterf(5.f, -INFINITY), "<", 5.f },
			{ "velV(>-2)", 214, nextafterf(-2.f, INFINITY), ">", -2.f },
			{ "velV(<-16)", 215, nextafterf(-16.f, -INFINITY), "<", -16.f },
			{ "velH(>0)", 212, min_normal, ">", 0.f },
			{ "velV(>0)", 214, min_normal, ">", 0.f },
			{ "velV(<0)", 215, minus_min_normal, "<", 0.f },
			{ "velV(<-0)", 215, minus_min_normal, "<", -0.f },
			{ "velH(<1e-19)", 213, nextafterf(1e-19f, -INFINITY), "<", 1e-19f },
		};
		for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
			const SCase& c = cases[i];
			const tasg::STokenInfo info = tasg::Classify(c.text);
			check(info.kind == tasg::eTokWait && info.opcode == c.opcode && info.has_lift && float_bits(info.value) == float_bits(c.value)
				&& info.lift.cmp == c.cmp && float_bits(info.lift.value) == float_bits(c.written), std::string("Classify ") + c.text);
			check(cells_of(c.text) == cell_text(c.opcode, c.value), std::string("cells of ") + c.text + ": " + cells_of(c.text));
		}
		check(bits_of_float(tasg::Classify("velH(>0)").value) == 0x00800000u, "velH(>0) stores the bits 00800000");
		check(bits_of_float(tasg::Classify("velV(>0)").value) == 0x00800000u, "velV(>0) stores the bits 00800000");
		check(bits_of_float(tasg::Classify("velV(<0)").value) == 0x80800000u, "velV(<0) stores the bits 80800000");
		check(bits_of_float(tasg::Classify("velV(<-0)").value) == 0x80800000u, "velV(<-0) stores the bits 80800000");
		check_dropped("velH", "<0");
		check_dropped("velH", "<-0");
		check(tasg::Classify("velH(<=0)").kind == tasg::eTokWait && tasg::Classify("velH(<=0)").opcode == 213, "velH(<=0) stays valid");
		check(tasg::Classify("velV(<0)").kind == tasg::eTokWait, "velV(<0) stays valid");
		check(tasg::Classify("velH(<1e-19)").value > 0.f, "velH(<1e-19) keeps a threshold above 0");
		check(tasg::Classify("velH(5)").name == "velh" && tasg::Classify("velV(5)").name == "velv", "velH and velV names");
		const tasg::STokenInfo negative = tasg::Classify("velH(-1)");
		check(negative.kind == tasg::eTokDropped && negative.diagnostic == "invalid velH() argument '-1'", "velH(-1): " + negative.diagnostic);
		const tasg::STokenInfo empty = tasg::Classify("velV()");
		check(empty.kind == tasg::eTokDropped && empty.diagnostic == "invalid velV() argument ''", "velV(): " + empty.diagnostic);
		const char* const dropped[] = { "velH(>=)", "velH(=5)", "velH(>=x)", "velV(<<1)", "velH(>=-0.5)" };
		for (size_t i = 0; i < sizeof(dropped) / sizeof(dropped[0]); ++i)
			check(tasg::Classify(dropped[i]).kind == tasg::eTokDropped && cells_of(dropped[i]).empty(), std::string("dropped: ") + dropped[i]);
		const char* const canonical[] = { "velH(>=5)", "velH(>5)", "velH(<1e-19)", "velV(<=-16)", "velV(>=-2)", "velH(<=0)" };
		for (size_t i = 0; i < sizeof(canonical) / sizeof(canonical[0]); ++i)
			check_lift_round_trip(canonical[i]);
		check(tasg::FormatLiftText(tasg::Classify("velH(5)")) == "velH(>=5)", "velH(5) is written as velH(>=5)");
		check(tasg::FormatLiftText(tasg::Classify("VELV( <= -16 )")) == "velV(<=-16)", "VELV( <= -16 ) is written as velV(<=-16)");
	}

	void check_cells(const char* text, const std::string& expected)
	{
		const std::string cells = cells_of(text);
		check(cells == expected, std::string("cells of ") + text + ": " + cells);
	}

	void check_dropped(const char* name, const char* args)
	{
		const std::string text = std::string(name) + "(" + args + ")";
		const tasg::STokenInfo info = tasg::Classify(text);
		const std::string diagnostic = std::string("invalid ") + name + "() argument '" + args + "'";
		check(info.kind == tasg::eTokDropped && info.diagnostic == diagnostic && cells_of(text.c_str()).empty(),
			"dropped: " + text + ": " + info.diagnostic);
	}

	// liftprimer (design 2026-11-21-tas-elevator, 6.1, 6.2): crouch and the key, the lead gate, the key
	// release, the window gate, optional extra ticks, the jump, airborne, vy <= -0.05, the opposite key.
	void test_lift_primer()
	{
		const tasg::STokenInfo info = tasg::Classify("liftprimer(forward, back)");
		check(info.kind == tasg::eTokWait && info.opcode == tasg::opLiftPrimer && info.opcode == 225 && info.has_lift
			&& info.name == "liftprimer" && info.lift.key == 1 && info.lift.opposite == 2 && info.lift.lead == 0 && info.lift.extra == 0,
			"Classify liftprimer(forward, back)");
		check_cells("liftprimer(forward, back)", "(1, 1)(4, 1)(228, 0)(4, 0)(216, 2)(107, 0)(209, 0)(215, -0.05)(5, 1)");
		const std::string lead_extra = "(1, 1)(4, 1)(228, 16)(4, 0)(216, 2)(200, 2)(107, 0)(209, 0)(215, -0.05)(5, 1)";
		check_cells("liftprimer(forward, back, extra=2, lead=16)", lead_extra);
		check_cells("liftprimer(forward, back, lead=16, extra=2)", lead_extra);
		check_cells("liftprimer(moveleft, back+moveright)", "(1, 1)(2, 1)(228, 0)(2, 0)(216, 10)(107, 0)(209, 0)(215, -0.05)(5, 1)(3, 1)");
		check_cells("LiftPrimer( MoveLeft , MoveRight+Back )", "(1, 1)(2, 1)(228, 0)(2, 0)(216, 10)(107, 0)(209, 0)(215, -0.05)(5, 1)(3, 1)");
		check_cells("liftprimer(back+forward, moveleft)", "(1, 1)(4, 1)(5, 1)(228, 0)(4, 0)(5, 0)(216, 4)(107, 0)(209, 0)(215, -0.05)(2, 1)");
		const tasg::STokenInfo opposite_same = tasg::Classify("liftprimer(forward, forward)");
		check(opposite_same.kind == tasg::eTokWait && opposite_same.lift.key == 1 && opposite_same.lift.opposite == 1,
			"liftprimer(forward, forward) compiles (ruling 11.17)");
		const char* const dropped[] = {
			"forward, back, lead=-1", "forward, back, lead=1.5", "forward, back, lead=101", "forward, back, extra=101",
			"forward, back, foo=1", "forward, back, lead=1, lead=2", "forward, back, back", "forward, foo", "forward, back+back",
			"forward", "", "forward, back, lead=", "forward, back, lead=x",
		};
		for (size_t i = 0; i < sizeof(dropped) / sizeof(dropped[0]); ++i)
			check_dropped("liftprimer", dropped[i]);
		const tasg::STokenInfo limit = tasg::Classify("liftprimer(forward, back, lead=100, extra=0)");
		check(limit.kind == tasg::eTokWait && limit.lift.lead == 100 && limit.lift.extra == 0, "lead=100 and extra=0 are accepted");
		const char* const canonical[] = {
			"liftprimer(forward, back)", "liftprimer(forward, back, lead=16)", "liftprimer(forward, back, extra=2)",
			"liftprimer(forward, back, lead=16, extra=2)", "liftprimer(moveleft, back+moveright)",
		};
		for (size_t i = 0; i < sizeof(canonical) / sizeof(canonical[0]); ++i)
			check_lift_round_trip(canonical[i]);
		check(tasg::FormatLiftText(tasg::Classify("LiftPrimer( Forward , Back , extra=2 , lead=16 )")) == "liftprimer(forward, back, lead=16, extra=2)",
			"LiftPrimer( Forward , Back , extra=2 , lead=16 ) is written as liftprimer(forward, back, lead=16, extra=2)");
		check(tasg::FormatLiftText(tasg::Classify("liftprimer(forward, moveright+back, lead=0)")) == "liftprimer(forward, back+moveright)",
			"keys in canonical order, lead=0 left out");
	}

	// liftprimer start=<y> (ruling S-61): (229, y) in place of (215, -0.05); without start= the cells are unchanged.
	void test_lift_primer_start()
	{
		const tasg::STokenInfo info = tasg::Classify("liftprimer(forward, back, start=0.5)");
		check(info.kind == tasg::eTokWait && info.opcode == tasg::opLiftPrimer && info.lift.has_start && info.lift.start_y == 0.5f,
			"Classify liftprimer(forward, back, start=0.5)");
		check(tasg::opWaitStartHeight == 229, "opWaitStartHeight is 229");
		const tasg::STokenInfo plain = tasg::Classify("liftprimer(forward, back)");
		check(!plain.lift.has_start && plain.lift.start_y == 0.f, "liftprimer(forward, back) has no start");
		check_cells("liftprimer(forward, back, start=0.5)", "(1, 1)(4, 1)(228, 0)(4, 0)(216, 2)(107, 0)(209, 0)(229, 0.5)(5, 1)");
		check_cells("liftprimer(forward, back)", "(1, 1)(4, 1)(228, 0)(4, 0)(216, 2)(107, 0)(209, 0)(215, -0.05)(5, 1)");
		const std::string all = "(1, 1)(4, 1)(228, 16)(4, 0)(216, 2)(200, 2)(107, 0)(209, 0)(229, -12.25)(5, 1)";
		check_cells("liftprimer(forward, back, lead=16, extra=2, start=-12.25)", all);
		check_cells("liftprimer(forward, back, start=-12.25, extra=2, lead=16)", all);
		check_cells("liftprimer(forward, back, extra=2, start=-12.25, lead=16)", all);
		const char* const dropped[] = {
			"forward, back, start=", "forward, back, start=x", "forward, back, start=nan", "forward, back, start=1, start=2",
			"forward, back, start", "forward, back, lead=1, extra=1, start=1, start=2",
		};
		for (size_t i = 0; i < sizeof(dropped) / sizeof(dropped[0]); ++i)
			check_dropped("liftprimer", dropped[i]);
		check_lift_round_trip("liftprimer(forward, back, start=0.5)");
		check_lift_round_trip("liftprimer(moveleft, back+moveright, lead=16, extra=2, start=-12.25)");
		check(tasg::FormatLiftText(tasg::Classify("liftprimer(forward, back, start=0.5, lead=3)")) == "liftprimer(forward, back, lead=3, start=0.5)",
			"liftprimer(forward, back, start=0.5, lead=3) is written as liftprimer(forward, back, lead=3, start=0.5)");
	}

	// The chain warning (ruling S-63): a diagnostic of CompileTokens only; cells and tokens as without diagnostics.
	void check_chain_warnings(const char* text, const std::vector<std::string>& expected, size_t diagnostics)
	{
		tasg::SProgram with, without;
		std::vector<int> cells_with, cells_without;
		std::vector<tasg::STokenInfo> tokens_with, tokens_without;
		std::vector<tasg::SDiagnostic> found;
		tasg::CompileTokens(text, "x.ltx", 0, with, &cells_with, &tokens_with, &found);
		tasg::CompileTokens(text, "x.ltx", 0, without, &cells_without, &tokens_without, 0);
		std::vector<std::string> warnings;
		for (size_t i = 0; i < found.size(); ++i) {
			if (found[i].text.compare(0, 9, "warning: ") == 0)
				warnings.push_back(found[i].text);
		}
		check(found.size() == diagnostics, std::string("diagnostics of ") + text);
		check(warnings == expected, std::string("warnings of ") + text + (warnings.empty() ? std::string(": none") : ": " + warnings[0]));
		bool same = with.cells.size() == without.cells.size() && cells_with == cells_without && tokens_with.size() == tokens_without.size();
		for (size_t i = 0; same && i < with.cells.size(); ++i)
			same = with.cells[i].opcode == without.cells[i].opcode && float_bits(with.cells[i].value) == float_bits(without.cells[i].value);
		for (size_t i = 0; same && i < tokens_with.size(); ++i)
			same = same_token(tokens_with[i], tokens_without[i]) && tokens_with[i].diagnostic == tokens_without[i].diagnostic;
		check(same, std::string("the warning changes no cell and no token: ") + text);
	}

	void test_lift_chain_warning()
	{
		const std::string warning = "warning: 'liftaccel(back, 5, cap=1.5)' is not chained to 'liftaccel(back, 3)': a token stands between them, "
			"so 'liftaccel(back, 3)' does not keep below cap=1.5 in 'x.ltx'";
		const std::vector<std::string> one(1, warning), none;
		check_chain_warnings("liftaccel(back, 3);velH(>=0);liftaccel(back, 5, cap=1.5)", one, 1);
		check_chain_warnings("liftaccel(back, 3);liftbounce(back, 501, 0, 0);liftaccel(back, 5, cap=1.5)", one, 2);
		check_chain_warnings(" liftaccel(back, 3) ; velV(<=0); waitPH(3) ;  liftaccel(back, 5, cap=1.5) ", one, 1);
		check_chain_warnings("liftaccel(back, 3);liftaccel(back, 5, cap=1.5)", none, 0);
		check_chain_warnings("liftaccel(back, 3);velH(>=0);liftaccel(back, 5, cap=0)", none, 0);
		check_chain_warnings("liftaccel(back, 3);velH(>=0);liftaccel(forward, 5, cap=1.5)", none, 0);
		check_chain_warnings("liftaccel(back, 3, cap=1);velH(>=0);liftaccel(back, 5, cap=1.5)", none, 0);
		check_chain_warnings("liftaccel(back, 3, cap=1.5);velH(>=0);liftaccel(back, 5, cap=1.5)", none, 0);
		check_chain_warnings("liftaccel(back, 3);liftprimer(forward, back);liftaccel(back, 5, cap=1.5)", none, 0);
		check_chain_warnings("liftaccel(back, 3);liftbounce(back, 6, 0.02, 0.01);liftaccel(back, 5, cap=1.5)", none, 0);
		check_chain_warnings("liftaccel(back, 3);liftexit();liftaccel(back, 5, cap=1.5)", none, 0);
		const std::string above = "warning: 'liftaccel(back, 5, cap=1.5)' is not chained to 'liftaccel(back, 3, cap=2)': a token stands between them, "
			"so 'liftaccel(back, 3, cap=2)' does not keep below cap=1.5 in 'x.ltx'";
		check_chain_warnings("liftaccel(back, 3, cap=2);velH(>=0);liftaccel(back, 5, cap=1.5)", std::vector<std::string>(1, above), 1);
	}

	// liftbounce (design 2026-11-21-tas-elevator, 7.1): the base, the key, then per iteration the rise
	// gate, the release, the fall gate and the key again; the offsets are k*up and k*down in float.
	void test_lift_bounce()
	{
		const tasg::STokenInfo info = tasg::Classify("liftbounce(back, 1, 0.005, 0)");
		check(info.kind == tasg::eTokWait && info.opcode == tasg::opLiftBounce && info.opcode == 226 && info.has_lift
			&& info.name == "liftbounce" && info.lift.key == 2 && info.lift.count == 1 && info.lift.up == 0.005f && info.lift.down == 0.f,
			"Classify liftbounce(back, 1, 0.005, 0)");
		check_cells("liftbounce(back, 1, 0.005, 0)", "(217, 0)(5, 1)(218, 0.005)(5, 0)(219, 0)(5, 1)");
		std::string expected = "(217, 0)(5, 1)";
		for (int k = 1; k <= 3; ++k)
			expected += cell_text(218, (float)k * 0.02f) + "(5, 0)" + cell_text(219, (float)k * 0.01f) + "(5, 1)";
		check_cells("liftbounce(back, 3, 0.02, 0.01)", expected);
		check_cells("LiftBounce( Back+MoveRight , 1 , 0 , 0 )", "(217, 0)(5, 1)(3, 1)(218, 0)(5, 0)(3, 0)(219, 0)(5, 1)(3, 1)");
		tasg::SProgram program;
		tasg::CompileTokens("liftbounce(back, 500, 0, 0)", "x.ltx", 0, program, 0, 0, 0);
		check(program.cells.size() == 2 + 4 * 500, "liftbounce(back, 500, 0, 0) has 2002 cells");
		const char* const dropped[] = {
			"back, 0, 0.02, 0.01", "back, 501, 0.02, 0.01", "back, 1.5, 0.02, 0.01", "back, 3, -0.02, 0.01", "back, 3, 0.02, -0.01",
			"foo, 3, 0.02, 0.01", "back, 3, 0.02", "back, 3, 0.02, 0.01, 1", "back+back, 3, 0.02, 0.01", "back, x, 0, 0",
		};
		for (size_t i = 0; i < sizeof(dropped) / sizeof(dropped[0]); ++i)
			check_dropped("liftbounce", dropped[i]);
		check_lift_round_trip("liftbounce(back, 1, 0.005, 0)");
		check_lift_round_trip("liftbounce(back, 3, 0.02, 0.01)");
		check(tasg::FormatLiftText(tasg::Classify("LIFTBOUNCE( Back , 3 , 0.020 , 1e-2 )")) == "liftbounce(back, 3, 0.02, 0.01)",
			"LIFTBOUNCE( Back , 3 , 0.020 , 1e-2 ) is written as liftbounce(back, 3, 0.02, 0.01)");
	}

	// liftaccel (design 2026-11-21-tas-elevator, 7.3): (220, mask) (221, floor)? (222, cap)? (227, final)? (223, target);
	// the chain rule and the cap of a chain look at the next token at compile time.
	void test_lift_accel()
	{
		const tasg::STokenInfo info = tasg::Classify("liftaccel(back, 11.635)");
		check(info.kind == tasg::eTokWait && info.opcode == tasg::opWaitLiftAccel && info.opcode == 223 && info.has_lift
			&& info.name == "liftaccel" && info.lift.key == 2 && info.lift.target == 11.635f && info.value == 11.635f
			&& !info.lift.has_floor && !info.lift.has_cap && !info.lift.has_final, "Classify liftaccel(back, 11.635)");
		const tasg::STokenInfo named = tasg::Classify("liftaccel(back, 11.635, floor=0.62, cap=16, final=20)");
		check(named.kind == tasg::eTokWait && named.opcode == 223 && named.lift.has_floor && named.lift.floor == 0.62f
			&& named.lift.has_cap && named.lift.cap == 16.f && named.lift.has_final && named.lift.final_y == 20.f && named.value == 11.635f,
			"Classify liftaccel(back, 11.635, floor=0.62, cap=16, final=20)");
		check(same_token(tasg::Classify("LiftAccel( Back , 11.635 , final=20 , Cap=16 , floor=0.62 )"), named), "named arguments in any order");

		check_cells("liftaccel(back, 11.635)", "(220, 2)(223, 11.635)");
		check_cells("liftaccel(back, 11.635, floor=0.62)", "(220, 2)(221, 0.62)(223, 11.635)");
		check_cells("liftaccel(back, 11.635, cap=16)", "(220, 2)(222, 16)(223, 11.635)");
		check_cells("liftaccel(back, 11.635, final=20)", "(220, 2)(227, 20)(223, 11.635)");
		check_cells("liftaccel(back, 11.635, floor=0.62, cap=16, final=20)", "(220, 2)(221, 0.62)(222, 16)(227, 20)(223, 11.635)");
		check_cells("liftaccel(back, 11.635, final=20, cap=16, floor=0.62)", "(220, 2)(221, 0.62)(222, 16)(227, 20)(223, 11.635)");
		check_cells("liftaccel(moveleft+forward, -17.5, cap=0)", "(220, 5)(222, 0)(223, -17.5)");

		const char* const dropped[] = {
			"back, 3, foo=1", "back, 3, cap=1, cap=2", "back, 3, floor=1, floor=1", "back, 3, cap=", "back, 3, cap=x", "back, 3, final=",
			"back, 3, 4", "foo, 3", "back+back, 3", "back, 3, cap=-1", "back", "", "back, x", "back, cap=1", "back, 3, =1",
		};
		for (size_t i = 0; i < sizeof(dropped) / sizeof(dropped[0]); ++i)
			check_dropped("liftaccel", dropped[i]);

		// The chain rule: an earlier stage plans for the last target of a row of consecutive tokens with the same key set.
		check_cells("liftaccel(back, 3);liftaccel(back, 11)", "(220, 2)(227, 11)(223, 3)(220, 2)(223, 11)");
		check_cells("liftaccel(back, 3);liftaccel(back, 7);liftaccel(back, 11)",
			"(220, 2)(227, 11)(223, 3)(220, 2)(227, 11)(223, 7)(220, 2)(223, 11)");
		const std::string console = cells_of("liftaccel(back, 3);g_god 1;liftaccel(back, 11)");
		check(console.compare(0, 17, "(220, 2)(223, 3)(") == 0 && console.find("(227,") == std::string::npos,
			"a console token between: no cell 227: " + console);
		check_cells("liftaccel(back, 3);liftaccel(back, x);liftaccel(back, 11, cap=6)", "(220, 2)(223, 3)(220, 2)(222, 6)(223, 11)");
		check_cells("liftaccel(back, 3);liftaccel(forward, 11)", "(220, 2)(223, 3)(220, 1)(223, 11)");
		check_cells("liftaccel(back+moveright, 3);liftaccel(moveright+back, 11)", "(220, 10)(227, 11)(223, 3)(220, 10)(223, 11)");
		check_cells("liftaccel(back, 3);liftaccel(back, 7, final=20)", "(220, 2)(227, 20)(223, 3)(220, 2)(227, 20)(223, 7)");
		check_cells("liftaccel(back, 3);liftaccel(back, 7, final=7);liftaccel(back, 11)",
			"(220, 2)(227, 7)(223, 3)(220, 2)(227, 7)(223, 7)(220, 2)(223, 11)");
		check_cells("liftaccel(back, 3, final=5);liftaccel(back, 11)", "(220, 2)(227, 5)(223, 3)(220, 2)(223, 11)");
		check_cells("liftaccel(back, 3);waitPH(1);liftaccel(back, 11)", "(220, 2)(223, 3)(200, 1)(220, 2)(223, 11)");
		// The value passed on is the planning height of the next token: the larger of its final and its target.
		check_cells("liftaccel(back, 3);liftaccel(back, 11, final=5)", "(220, 2)(227, 11)(223, 3)(220, 2)(227, 5)(223, 11)");
		check_cells("liftaccel(back, 3);liftaccel(back, 11, final=20)", "(220, 2)(227, 20)(223, 3)(220, 2)(227, 20)(223, 11)");
		{
			tasg::SProgram a, b;
			tasg::CompileTokens("liftaccel(back, 3);liftaccel(back, 11)", "a", 0, a, 0, 0, 0);
			tasg::CompileTokens("liftaccel(back, 3);liftaccel(back, 12)", "b", 0, b, 0, 0, 0);
			check(tasg::FirstDifferentCell(a, b) == 1, "a changed later target changes cell 1 (227 of the first token)");
			tasg::SProgram c, d;
			tasg::CompileTokens("liftaccel(back, 3);liftaccel(back, 11, cap=6)", "c", 0, c, 0, 0, 0);
			tasg::CompileTokens("liftaccel(back, 3);liftaccel(back, 11, cap=7)", "d", 0, d, 0, 0, 0);
			check(tasg::FirstDifferentCell(c, d) == 1, "a changed later cap changes cell 1 (222 of the first token)");
		}
		// The cap of a chain: the smallest of the own cap and the caps of the later stages; final= does not stop it.
		check_cells("liftaccel(back, 3);liftaccel(back, 11, cap=6)", "(220, 2)(222, 6)(227, 11)(223, 3)(220, 2)(222, 6)(223, 11)");
		check_cells("liftaccel(back, 3, cap=4);liftaccel(back, 11, cap=6)", "(220, 2)(222, 4)(227, 11)(223, 3)(220, 2)(222, 6)(223, 11)");
		check_cells("liftaccel(back, 3, cap=9);liftaccel(back, 11, cap=6)", "(220, 2)(222, 6)(227, 11)(223, 3)(220, 2)(222, 6)(223, 11)");
		check_cells("liftaccel(back, 3, final=5);liftaccel(back, 11, cap=6)", "(220, 2)(222, 6)(227, 5)(223, 3)(220, 2)(222, 6)(223, 11)");
		check_cells("liftaccel(back, 3);liftaccel(back, 7);liftaccel(back, 11, cap=6)",
			"(220, 2)(222, 6)(227, 11)(223, 3)(220, 2)(222, 6)(227, 11)(223, 7)(220, 2)(222, 6)(223, 11)");

		// Cells carry their token's ordinal; the tokens keep the values as written.
		tasg::SProgram program;
		std::vector<int> cell_token;
		std::vector<tasg::STokenInfo> tokens;
		tasg::CompileTokens("liftaccel(back, 3);liftaccel(back, 11, cap=6)", "x.ltx", 0, program, &cell_token, &tokens, 0);
		bool ordinals = cell_token.size() == 7 && tokens.size() == 2;
		for (size_t i = 0; ordinals && i < cell_token.size(); ++i)
			ordinals = cell_token[i] == (i < 4 ? 0 : 1);
		check(ordinals, "liftaccel cells carry the token's ordinal");
		check(tokens.size() == 2 && !tokens[0].lift.has_cap && !tokens[0].lift.has_final && tokens[1].lift.has_cap,
			"the chain values are not written into the tokens");

		const char* const canonical[] = {
			"liftaccel(back, 11.635)", "liftaccel(back, 11.635, floor=0.62)", "liftaccel(back, 11.635, cap=16)",
			"liftaccel(back, 11.635, final=20)", "liftaccel(back, 11.635, floor=0.62, cap=16, final=20)",
			"liftaccel(forward+moveleft, -17.5, cap=0, final=-12)", "liftaccel(back+moveright, 3, floor=-0.5)",
		};
		for (size_t i = 0; i < sizeof(canonical) / sizeof(canonical[0]); ++i)
			check_lift_round_trip(canonical[i]);
		check(tasg::FormatLiftText(tasg::Classify("LiftAccel( Back , 11.635 , final=20 , floor=0.62 )")) == "liftaccel(back, 11.635, floor=0.62, final=20)",
			"LiftAccel( Back , 11.635 , final=20 , floor=0.62 ) is written as liftaccel(back, 11.635, floor=0.62, final=20)");
		check(tasg::FormatLiftText(tasg::Classify("liftaccel(back, 11.635, floor=0.62, cap=16, final=20)")) == "liftaccel(back, 11.635, floor=0.62, cap=16, final=20)",
			"FormatLiftText of the spec's example");
	}

	// ceiling=<y> of liftaccel and liftbounce (rulings S-69, S-71, S-73, S-74): cell (230, ceiling) right before (223, target)
	// and right after (217, 0); named arguments in any order; ceiling last in the canonical text.
	void test_lift_ceiling()
	{
		const tasg::STokenInfo info = tasg::Classify("liftaccel(back, 3, ceiling=1)");
		check(tasg::opLiftCeiling == 230 && info.kind == tasg::eTokWait && info.opcode == 223 && info.lift.has_ceiling && info.lift.ceiling == 1.f
			&& !info.lift.has_floor, "Classify liftaccel(back, 3, ceiling=1)");
		check(!tasg::Classify("liftaccel(back, 3)").lift.has_ceiling, "liftaccel(back, 3) has no ceiling");
		check_cells("liftaccel(back, 3, ceiling=1)", "(220, 2)(230, 1)(223, 3)");
		check_cells("liftaccel(back, 3, floor=0.5, cap=6, final=11, ceiling=1)", "(220, 2)(221, 0.5)(222, 6)(227, 11)(230, 1)(223, 3)");
		check_cells("liftaccel(back, 3, ceiling=1, final=11, cap=6, floor=0.5)", "(220, 2)(221, 0.5)(222, 6)(227, 11)(230, 1)(223, 3)");
		check_cells("liftaccel(back, 3, ceiling=1.2)", "(220, 2)(230, 1.2)(223, 3)");
		check(same_token(tasg::Classify("LiftAccel(Back, 3, Ceiling=1, Floor=0.5)"), tasg::Classify("liftaccel(back, 3, floor=0.5, ceiling=1)")),
			"LiftAccel(Back, 3, Ceiling=1, Floor=0.5) is accepted, named arguments in any order");
		check(tasg::Classify("liftaccel(back, 3, ceiling=1, floor=1)").kind == tasg::eTokWait, "a floor equal to the ceiling is accepted");
		check(tasg::Classify("liftaccel(back, 3, ceiling=1, floor=0.5, cap=6, final=11)").kind == tasg::eTokWait, "six arguments are accepted");

		const tasg::STokenInfo bounce = tasg::Classify("liftbounce(back, 2, 0.02, 0.01, ceiling=0.95)");
		check(bounce.kind == tasg::eTokWait && bounce.opcode == 226 && bounce.lift.has_ceiling && bounce.lift.ceiling == 0.95f && bounce.lift.count == 2,
			"Classify liftbounce(back, 2, 0.02, 0.01, ceiling=0.95)");
		std::string expected = "(217, 0)(230, 0.95)(5, 1)";
		std::string plain = "(217, 0)(5, 1)";
		for (int k = 1; k <= 2; ++k) {
			const std::string iteration = cell_text(218, (float)k * 0.02f) + "(5, 0)" + cell_text(219, (float)k * 0.01f) + "(5, 1)";
			expected += iteration;
			plain += iteration;
		}
		check_cells("liftbounce(back, 2, 0.02, 0.01, ceiling=0.95)", expected);
		check_cells("liftbounce(back, 2, 0.02, 0.01)", plain);
		check_cells("LiftBounce(Back, 2, 0.02, 0.01, Ceiling=0.95)", expected);

		// A target above the ceiling is accepted (ruling S-69).
		check(tasg::Classify("liftaccel(back, 3, ceiling=1)").kind == tasg::eTokWait && tasg::Classify("liftaccel(back, 0.5, ceiling=1)").kind == tasg::eTokWait,
			"a target above or below the ceiling is accepted");

		const char* const accel_dropped[] = {
			"back, 3, ceiling=", "back, 3, ceiling=x", "back, 3, ceiling=nan", "back, 3, ceiling=1, ceiling=2", "back, 3, floor=1.5, ceiling=1",
			"back, 3, ceiling=1, floor=1.5", "back, 3, floor=0.5, cap=6, final=11, ceiling=1, foo=2",
		};
		for (size_t i = 0; i < sizeof(accel_dropped) / sizeof(accel_dropped[0]); ++i)
			check_dropped("liftaccel", accel_dropped[i]);
		const char* const bounce_dropped[] = {
			"back, 3, 0, 0, ceiling=", "back, 3, 0, 0, ceiling=x", "back, 3, 0, 0, ceiling=nan", "back, 3, 0, 0, ceiling=1, ceiling=2",
			"back, 3, 0, 0, 0.9", "back, 3, 0, 0, cap=1", "back, 3, 0, ceiling=1",
		};
		for (size_t i = 0; i < sizeof(bounce_dropped) / sizeof(bounce_dropped[0]); ++i)
			check_dropped("liftbounce", bounce_dropped[i]);

		check_lift_round_trip("liftaccel(back, 11.635, floor=0.62, cap=16, final=20, ceiling=0.9)");
		check_lift_round_trip("liftaccel(back, 3, ceiling=1)");
		check_lift_round_trip("liftbounce(back, 10, 0.02, 0.01, ceiling=0.95)");
		check(tasg::FormatLiftText(tasg::Classify("liftaccel(back, 3, ceiling=1, floor=0.5)")) == "liftaccel(back, 3, floor=0.5, ceiling=1)",
			"liftaccel(back, 3, ceiling=1, floor=0.5) is written as liftaccel(back, 3, floor=0.5, ceiling=1)");

		// The chain (ruling S-74): the planning height and the cap reach back, a ceiling never does.
		check_cells("liftaccel(back, 1.5, ceiling=0.5);liftaccel(back, 2.6, cap=4)",
			"(220, 2)(222, 4)(227, 2.6)(230, 0.5)(223, 1.5)(220, 2)(222, 4)(223, 2.6)");
		check_cells("liftaccel(back, 1.5);liftaccel(back, 2.6, ceiling=0.5)", "(220, 2)(227, 2.6)(223, 1.5)(220, 2)(230, 0.5)(223, 2.6)");
	}

	// Cells of a lift token carry the token's ordinal (design 3.3).
	void test_lift_ordinals()
	{
		tasg::SProgram program;
		std::vector<int> cell_token;
		std::vector<tasg::STokenInfo> tokens;
		tasg::CompileTokens("waitPH(1);liftprimer(forward, back);liftbounce(back, 1, 0, 0);waitPH(2)", "x.ltx", 0, program, &cell_token, &tokens, 0);
		bool ok = program.cells.size() == 1 + 9 + 6 + 1 && cell_token.size() == program.cells.size() && tokens.size() == 4;
		for (size_t i = 0; ok && i < cell_token.size(); ++i) {
			const int expected = i < 1 ? 0 : i < 10 ? 1 : i < 16 ? 2 : 3;
			ok = cell_token[i] == expected && program.cells[i].opcode != 225 && program.cells[i].opcode != 226;
		}
		check(ok, "lift token cells carry the token's ordinal; 225 and 226 are never cells");
	}

	// The elevator optimizations (design 2026-12-04-tas-elevator-optimizations, 5, 6, 8): liftprimerfast, liftturn and
	// liftaccel lazyheight=. Opcodes 232 (token id only), 233 to 237.
	void test_lift_opt()
	{
		check(tasg::opLiftPrimerFast == 232 && tasg::opWaitFastRelease == 233 && tasg::opLiftFastLead == 234 && tasg::opWaitLiftTurn == 235
			&& tasg::opLiftTurnKey == 236 && tasg::opLiftLazy == 237, "the opcodes 232 to 237");

		// liftprimerfast: as liftprimer, with (234, lead) only when lead= is written and (233, key | opposite << 4).
		const tasg::STokenInfo fast = tasg::Classify("liftprimerfast(back, forward)");
		check(fast.kind == tasg::eTokWait && fast.opcode == tasg::opLiftPrimerFast && fast.has_lift && fast.name == "liftprimerfast"
			&& fast.lift.key == 2 && fast.lift.opposite == 1 && !fast.lift.has_lead && !fast.lift.has_start, "Classify liftprimerfast(back, forward)");
		check_cells("liftprimerfast(back, forward)", "(1, 1)(5, 1)(233, 18)(5, 0)(216, 1)(107, 0)(209, 0)(215, -0.05)(4, 1)");
		const tasg::STokenInfo full = tasg::Classify("liftprimerfast(back, forward, lead=5, extra=2, start=1.3)");
		check(full.kind == tasg::eTokWait && full.opcode == 232 && full.lift.has_lead && full.lift.lead == 5 && full.lift.extra == 2
			&& full.lift.has_start && full.lift.start_y == 1.3f, "Classify liftprimerfast(back, forward, lead=5, extra=2, start=1.3)");
		check_cells("liftprimerfast(back, forward, lead=5, extra=2, start=1.3)",
			"(1, 1)(5, 1)(234, 5)(233, 18)(5, 0)(216, 1)(200, 2)(107, 0)(209, 0)(229, 1.3)(4, 1)");
		check_cells("liftprimerfast(back, forward, lead=0)", "(1, 1)(5, 1)(234, 0)(233, 18)(5, 0)(216, 1)(107, 0)(209, 0)(215, -0.05)(4, 1)");
		check_cells("LiftPrimerFast(Back, Forward)", "(1, 1)(5, 1)(233, 18)(5, 0)(216, 1)(107, 0)(209, 0)(215, -0.05)(4, 1)");
		check(same_token(tasg::Classify("LiftPrimerFast( Back , Forward )"), fast) && tasg::Classify("LiftPrimerFast(Back, Forward)").name == "liftprimerfast",
			"LiftPrimerFast(...) in mixed case classifies");
		check(!tasg::Classify("liftprimer(forward, back)").lift.has_lead, "liftprimer without lead= has no lead");
		check_lift_round_trip("liftprimerfast(back, forward)");
		check_lift_round_trip("liftprimerfast(back, forward, lead=5, extra=2, start=1.3)");
		check_lift_round_trip("liftprimerfast(back, forward, lead=0)");
		check_lift_round_trip("liftprimerfast(back+moveright, forward, extra=3)");
		check(tasg::FormatLiftText(tasg::Classify("liftprimerfast(back, forward, start=1.3, extra=2, lead=5)"))
			== "liftprimerfast(back, forward, lead=5, extra=2, start=1.3)", "liftprimerfast is written in liftprimer's order");
		check(tasg::FormatLiftText(tasg::Classify("liftprimer(forward, back, lead=0)")) == "liftprimer(forward, back)",
			"liftprimer keeps writing no lead=0");
		const char* const fast_dropped[] = { "back", "", "back, forward, lead=101", "back, forward, lead=1, lead=2", "back, foo", "back, forward, x" };
		for (size_t i = 0; i < sizeof(fast_dropped) / sizeof(fast_dropped[0]); ++i)
			check_dropped("liftprimerfast", fast_dropped[i]);

		// liftturn: (236, key) when key= is written, then (235, yaw).
		const tasg::STokenInfo turn = tasg::Classify("liftturn(6.74)");
		check(turn.kind == tasg::eTokWait && turn.opcode == tasg::opWaitLiftTurn && turn.has_lift && turn.name == "liftturn"
			&& turn.lift.target == 6.74f && turn.lift.turn_key == 0, "Classify liftturn(6.74)");
		check_cells("liftturn(6.74)", "(235, 6.74)");
		const tasg::STokenInfo turn_key = tasg::Classify("liftturn(-173.604, key=back+moveleft)");
		check(turn_key.kind == tasg::eTokWait && turn_key.opcode == 235 && turn_key.lift.target == -173.604f && turn_key.lift.turn_key == 6,
			"Classify liftturn(-173.604, key=back+moveleft)");
		check_cells("liftturn(-173.604, key=back+moveleft)", "(236, 6)(235, -173.604)");
		check_cells("LiftTurn(-173.604, Key=moveleft+back)", "(236, 6)(235, -173.604)");
		check_lift_round_trip("liftturn(6.74)");
		check_lift_round_trip("liftturn(-173.604, key=back+moveleft)");
		check_lift_round_trip("liftturn(400)");
		check(tasg::FormatLiftText(tasg::Classify("LiftTurn( 6.740 , key = moveleft+back )")) == "liftturn(6.74, key=back+moveleft)",
			"LiftTurn( 6.740 , key = moveleft+back ) is written as liftturn(6.74, key=back+moveleft)");
		const char* const turn_dropped[] = { "", "x", "5, key=up", "5, foo=1", "nan", "inf", "5, key=back, key=back", "5, 6", "5, key=", "key=back" };
		for (size_t i = 0; i < sizeof(turn_dropped) / sizeof(turn_dropped[0]); ++i)
			check_dropped("liftturn", turn_dropped[i]);

		// liftaccel lazyheight=: (237, 1) right before (223, y); the lazy height is the target of the chain rule.
		const tasg::STokenInfo lazy = tasg::Classify("liftaccel(back, lazyheight=55.13, floor=35)");
		check(lazy.kind == tasg::eTokWait && lazy.opcode == 223 && lazy.has_lift && lazy.lift.has_lazy && lazy.lift.target == 55.13f
			&& lazy.value == 55.13f && lazy.lift.has_floor && lazy.lift.floor == 35.f, "Classify liftaccel(back, lazyheight=55.13, floor=35)");
		check(!tasg::Classify("liftaccel(back, 55.13)").lift.has_lazy, "liftaccel(back, 55.13) is not lazy");
		check_cells("liftaccel(back, lazyheight=55.13, floor=35)", "(220, 2)(221, 35)(237, 1)(223, 55.13)");
		check_cells("liftaccel(back, floor=35, lazyheight=55.13)", "(220, 2)(221, 35)(237, 1)(223, 55.13)");
		check_cells("liftaccel(back, lazyheight=3, floor=0.5, cap=6, final=11, ceiling=1)", "(220, 2)(221, 0.5)(222, 6)(227, 11)(230, 1)(237, 1)(223, 3)");
		check_cells("LiftAccel(Back, LazyHeight=3)", "(220, 2)(237, 1)(223, 3)");
		check_cells("liftaccel(back, lazyheight=30);liftaccel(back, 55)", "(220, 2)(227, 55)(237, 1)(223, 30)(220, 2)(223, 55)");
		check_cells("liftaccel(back, 30);liftaccel(back, lazyheight=55, cap=4)", "(220, 2)(222, 4)(227, 55)(223, 30)(220, 2)(222, 4)(237, 1)(223, 55)");
		check_cells("liftaccel(back, 30);liftturn(5);liftaccel(back, 55)", "(220, 2)(223, 30)(235, 5)(220, 2)(223, 55)");
		check_lift_round_trip("liftaccel(back, lazyheight=55.13, floor=35)");
		check_lift_round_trip("liftaccel(back, lazyheight=3, floor=0.5, cap=6, final=11, ceiling=1)");
		check_lift_round_trip("liftaccel(forward+moveleft, lazyheight=-17.5)");
		check(tasg::FormatLiftText(tasg::Classify("liftaccel(back, ceiling=1, lazyheight=3, floor=0.5)")) == "liftaccel(back, lazyheight=3, floor=0.5, ceiling=1)",
			"a lazy liftaccel is written with lazyheight= in place of the target");
		const char* const lazy_dropped[] = {
			"back, 10, lazyheight=12", "back, floor=1", "back, lazyheight=1, lazyheight=2", "back, lazyheight=", "back, lazyheight=nan",
			"back, lazyheight=x", "back, lazyheight=3, 10", "back, lazyheight=3, floor=1.5, ceiling=1",
		};
		for (size_t i = 0; i < sizeof(lazy_dropped) / sizeof(lazy_dropped[0]); ++i)
			check_dropped("liftaccel", lazy_dropped[i]);

		// The new forms are compiled lift tokens (the chain warning looks past them).
		check(tasg::detail::is_lift_token(fast) && tasg::detail::is_lift_token(turn) && tasg::detail::is_lift_token(lazy), "the new forms are lift tokens");
	}
}

int main(int argc, char** argv)
{
	const std::string corpus_dir = find_corpus_dir(argc > 0 ? argv[0] : 0);
	if (corpus_dir.empty()) {
		std::printf("FAIL cannot find tools/tas_tests/corpus\n");
		return 1;
	}
	test_corpus(corpus_dir);
	test_float_shortest();
	test_zone_round_trip(corpus_dir);
	test_first_different_cell();
	test_classify();
	test_token_map();
	test_autostart_key();
	test_level_name_text();
	test_reload_types();
	test_editor_keys();
	test_run_check_keys();
	test_console_command_name();
	test_default_initialisers();
	test_lift_exit();
	test_levelchange_tokens();
	test_speed_gates();
	test_lift_primer();
	test_lift_primer_start();
	test_lift_chain_warning();
	test_lift_bounce();
	test_lift_accel();
	test_lift_ceiling();
	test_lift_ordinals();
	test_lift_opt();
	if (g_failures) {
		std::printf("%d failures\n", g_failures);
		return 1;
	}
	std::printf("all ok\n");
	return 0;
}
