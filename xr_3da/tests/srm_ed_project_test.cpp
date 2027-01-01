// Standalone test of the demo editor's project file, presets, undo and path edits (xrGame/srm_demo/ed/SrmEdProject,
// SrmEdPathEdit). From Git Bash at the root of the repository:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_ed_project_test ../xrGame/srm_demo/ed/SrmEdProject.cpp ../xrGame/srm_demo/ed/SrmEdCamera.cpp ../xrGame/srm_demo/ed/SrmEdPathEdit.cpp"
//   intermediate/srm_tests_bin/srm_ed_project_test/srm_ed_project_test.exe
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24".

#include <stdio.h>
#include <float.h>
#include <algorithm>
#include "xrGame/srm_ui/SrmUiGeometry.inl"
#include "xrGame/srm_ui/SrmSpeedMap.inl"
#include "xrGame/srm_ui/SrmCamPath.inl"
#include "srm_ed_fake_model.h"
#include "xrGame/srm_demo/ed/SrmEdProject.h"
#include "xrGame/srm_demo/ed/SrmEdCamera.h"
#include "xrGame/srm_demo/ed/SrmEdPathEdit.h"

using namespace srmd::ed;
using namespace srmui;

static int g_fail = 0;
#define CHECK(cond) check((cond), #cond, __LINE__)
static void check(bool ok, const char* what, int line) { if (!ok && ++g_fail <= 40) printf("  FAIL line %d: %s\n", line, what); }

static const int64_t kSecond = 1000000;
static unsigned g_seed = 12345;
static int Random(int n) { g_seed = g_seed * 1103515245u + 12345u; return (int)((g_seed >> 12) % (unsigned)n); }
static float RandomFloat(float lo, float hi) { return lo + (hi - lo) * (float)Random(65536) / 65535.f; }

static SCamPose Pose(float x, float y, float z, float yaw, float pitch = 0, float roll = 0, float fov = 90)
{
	const float pos[3] = { x, y, z };
	SCamPose p;
	EdPoseFromAngles(pos, yaw, pitch, roll, fov, p);
	return p;
}
static std::string Text(const SEdProject& p) { std::string s; CHECK(EdProjectWrite(p, s)); return s; }
static bool Same(const SEdProject& a, const SEdProject& b) { return Text(a) == Text(b); }

// Seven keys a second apart from 100 s on, the last one selected.
static void SevenKeys(SEdProject& p, SEdSelection& sel)
{
	p = EdProjectDefault(); sel = SEdSelection();
	for (int i = 0; i < 7; ++i) CHECK(EdKeySet(p, sel, (100 + i) * kSecond, Pose((float)i * 2, 2 + (float)(i % 3), (float)(i * i) * 0.5f, (float)i * 30), 90, eCamAll));
}
static SCamShot& First(SEdProject& p) { return p.shots[0]; }         // not kept: edits move the shots
static void Keys(SEdSelection& sel, int shot, std::initializer_list<int> keys) { sel.kind = eSelKeys; sel.shot = shot; sel.keys.assign(keys); }

static SEdProject FullProject()
{
	SEdProject p;
	SEdSelection sel;
	SevenKeys(p, sel);
	for (int i = 0; i < 16; ++i) p.take_id[i] = (uint8_t)(i * 17 + 3);
	strcpy_s(p.take_name, "\xEF\xF0\xEE\xE1\xE5\xE3 01 = x");        // Cyrillic, spaces and an equals sign
	p.hud_groups = 0xFFFFFFFF; p.hud_model = false;
	SEdPick target = {};
	target.kind = ePickPuppet; target.ordinal = 2; strcpy_s(target.name, "actors\\novice\\green_stalker_1");
	Keys(sel, 0, { 2, 3 });
	CHECK(EdKeyLook(p, sel, &target) && EdKeyField(p, sel, eFieldLookY, 0.7f));
	strcpy_s(p.shots[0].path.level, "l01_escape");
	for (int kind = 1; kind < eShotCount; ++kind)
	{
		SCamShot s = {};
		sprintf_s(s.name, "s-%d", kind);
		s.kind = kind; s.t_in = kind * 20 * kSecond + 1; s.t_out = s.t_in + kSecond / 3; s.t_first = kind == eShotFreeze ? 12345 : 0;
		s.view = EdThirdView(); s.view.yaw = -12.345678f; s.view.chase = kind == eShotFollow;
		s.path = kind == eShotFreeze ? p.shots[0].path : CamDefaultPath();
		p.shots.push_back(s);
	}
	for (int i = 0; i < 3; ++i) { const SSpeedKey k = { i * kSecond * 7 + 1, 0.1f + (float)i }; p.speed.push_back(k); }
	SEdBookmark b = { "start", 5 * kSecond }; p.bookmarks.push_back(b);
	const SEdBookmark unnamed = { "", 1 }; p.bookmarks.push_back(unnamed);
	SEdRange r = { "r1", 12 * kSecond, 14 * kSecond, "2160p60", eViewFollow }; p.ranges.push_back(r);
	p.cam[2].set = true; p.cam[2].pos[0] = 0.1f; p.cam[2].yaw = 400.25f; p.cam[2].fov = 37.5f;
	return p;
}

static void test_project_round_trip()
{
	const SEdProject p = FullProject();
	const std::string text = Text(p);
	SEdProject q = EdProjectDefault();
	SCamFileError e;
	CHECK(EdProjectParse(text.data(), text.size(), q, e));
	if (e.line) printf("  line %d: %s\n", e.line, e.text);
	CHECK(Text(q) == text && e.line == 0);
	CHECK(!memcmp(q.take_id, p.take_id, 16) && !strcmp(q.take_name, p.take_name) && q.hud_groups == p.hud_groups && !q.hud_model);
	CHECK(q.shots.size() == 5 && q.speed.size() == 3 && q.bookmarks.size() == 2 && q.ranges.size() == 1 && q.cam[2].set && !q.cam[0].set);
	CHECK(q.ranges[0].fallback_view == eViewFollow && !strcmp(q.ranges[0].preset, "2160p60") && q.cam[2].yaw == 400.25f);
	CHECK(q.shots[0].path.key[3].look_ordinal == 2 && !strcmp(q.shots[0].path.key[3].look_name, "actors\\novice\\green_stalker_1"));
	for (size_t i = 0; i < p.shots.size(); ++i)
		CHECK(q.shots[i].kind == p.shots[i].kind && q.shots[i].t_in == p.shots[i].t_in && q.shots[i].t_out == p.shots[i].t_out && q.shots[i].t_first == p.shots[i].t_first &&
			!memcmp(&q.shots[i].view.yaw, &p.shots[i].view.yaw, 5 * sizeof(float)) && q.shots[i].view.chase == p.shots[i].view.chase && q.shots[i].path.key.size() == p.shots[i].path.key.size());

	std::string crlf;                                            // saved by a text editor
	for (size_t i = 0; i < text.size(); ++i) { if (text[i] == '\n') crlf += '\r'; crlf += text[i]; }
	crlf.insert(crlf.find('\n') + 1, "# a comment\r\n\r\n");
	CHECK(EdProjectParse(crlf.data(), crlf.size(), q, e) && Text(q) == text);

	const SEdProject empty = EdProjectDefault();
	CHECK(empty.hud_groups & (1u << 10));
	SEdProject hidden = empty;
	hidden.hud_groups &= ~(1u << 10);
	const std::string without_cursor = Text(hidden);
	CHECK(EdProjectParse(without_cursor.data(), without_cursor.size(), q, e) && q.hud_groups == hidden.hud_groups);
	const std::string small = Text(empty);
	q.hud_model = false;
	CHECK(EdProjectParse(small.data(), small.size(), q, e) && q.shots.empty() && q.hud_groups == kEdHudFirstPerson && q.hud_model && !strcmp(q.preset, "1080p60"));
}

static void Refused(std::string text, const char* from, const char* to, int line)
{
	const size_t at = text.find(from);
	CHECK(at != std::string::npos);
	if (at == std::string::npos) return;
	text.replace(at, strlen(from), to);
	SEdProject p = EdProjectDefault();
	strcpy_s(p.take_name, "untouched");
	SCamFileError e = { -1, "" };
	const bool ok = EdProjectParse(text.data(), text.size(), p, e);
	if (ok || e.line <= 0 || !e.text[0] || (line && e.line != line)) { printf("  \"%s\" to \"%s\": line %d %s\n", from, to, e.line, e.text); CHECK(false); }
	CHECK(!strcmp(p.take_name, "untouched") && p.shots.empty());
}

static void test_damaged_projects()
{
	const std::string text = Text(FullProject());
	Refused(text, "srproj 1", "srproj 2", 1);
	Refused(text, "srproj 1", "srcam 1", 1);
	Refused(text, "take 03", "take 0g", 2);
	Refused(text, "take 03", "take 0303", 2);
	Refused(text, "hud groups=4294967295", "hud groups=4294967296", 4);
	Refused(text, "model=0", "model=2", 4);
	Refused(text, "model=0", "model=0 model=0", 4);
	Refused(text, "model=0", "model=0 x=1", 4);
	Refused(text, "preset 1080p60", "preset ..\\x", 0);
	Refused(text, "preset 1080p60", "preset 1080p60\npreset 1080p60", 6);
	Refused(text, "preset 1080p60", "exec 1080p60", 5);
	Refused(text, "cam n=3", "cam n=5", 6);
	Refused(text, "cam n=3", "cam n=3 pos=0,0,0 dir=0,0 roll=0 fov=90\ncam n=3", 7);
	Refused(text, "fov=37.5", "fov=nan", 6);
	Refused(text, "fov=37.5", "fov=1e39", 6);
	Refused(text, "fov=37.5", "fov=0.5", 0);
	Refused(text, "speed t=7000001", "speed t=1", 8);
	Refused(text, "v=0.1", "v=0.01", 0);
	Refused(text, "bookmark t=1 ", "bookmark t=-1 ", 0);
	Refused(text, "name=start", "name=St", 0);
	Refused(text, "view=follow", "view=top", 12);
	Refused(text, "in=12000000", "in=15000000", 0);
	Refused(text, "shot kind=path", "shot kind=line", 13);
	Refused(text, "srcam 1", "srcam 9", 14);
	Refused(text, "key t=2000000", "key t=500000", 21);          // an error inside a path has the line of the project file
	Refused(text, "lag=0.15", "lag=-1", 0);
	Refused(text, "lag=0.15", "lag=0.15,", 0);
	Refused(text, "\ntake_name ", "\ntake_name \x01", 3);
	Refused(text, "end\nend\n", "end\n", 0);
	Refused(text, "end\nend\n", "end\nend\nhud groups=1 model=1\n", 0);

	// Cut anywhere: never accepted, never a crash.
	SCamFileError e;
	for (size_t n = 0; n + 1 < text.size(); n += 1 + (size_t)Random(7))
	{
		SEdProject p = {};
		const std::string cut = text.substr(0, n);
		CHECK(!EdProjectParse(cut.data(), cut.size(), p, e));
	}
	CHECK(!EdProjectParse(0, 0, *new SEdProject(), e));

	// Damaged anywhere: refused, or a project that can be written and used.
	int accepted = 0;
	const char letters[] = "0123456789.,=- \n\r#eandxk\xFF";
	for (int round = 0; round < 6000; ++round)
	{
		std::string bad = text;
		for (int i = 0, n = 1 + Random(3); i < n; ++i)
		{
			const size_t at = (size_t)Random((int)bad.size());
			if (Random(3) == 0) bad.erase(at, 1 + (size_t)Random(12)); else bad[at] = letters[Random((int)sizeof(letters) - 1)];
		}
		SEdProject p = {};
		if (!EdProjectParse(bad.data(), bad.size(), p, e)) { CHECK(e.line > 0 && e.text[0]); continue; }
		++accepted;
		std::string again;
		CHECK(EdProjectValid(p) && EdProjectWrite(p, again));
	}
	printf("  %d of 6000 damaged files were still valid\n", accepted);
	CHECK(accepted > 0 && accepted < 5000);
}

// A project of many keys as text, small keys and short lines: what a hostile file would be.
static std::string ManyKeys(int shots, int keys, int more_in_the_last)
{
	std::string text = Text(EdProjectDefault());
	text.resize(text.size() - 4);                                // without "end"
	for (int i = 0; i < shots; ++i)
	{
		text += "shot kind=path name=a in=0 out=99000000 first=60000000 dir=0,0 distance=1 height=1 lag=0 chase=0\nsrcam 1\nanchor 0,2,0 0\ncurve smooth\nease_ends 0\n";
		char line[64];
		for (int k = 0, n = keys + (i + 1 == shots ? more_in_the_last : 0); k < n; ++k) { sprintf_s(line, "key t=%d mask=R roll=0\n", k * 1000); text += line; }
		text += "end\n";
	}
	return text + "end\n";
}
static void test_key_limit()
{
	SEdProject p = EdProjectDefault(); SCamFileError e;
	const struct { int shots, keys, more; bool ok; } files[] = { { 256, 100, 0, false }, { 256, 2200, 0, false }, { 256, 32, 0, true }, { 256, 32, 1, false }, { 2, 4096, 0, true } };
	for (int i = 0; i < 5; ++i)
	{
		const std::string text = ManyKeys(files[i].shots, files[i].keys, files[i].more);
		p = EdProjectDefault(); strcpy_s(p.take_name, "untouched");
		const bool ok = EdProjectParse(text.data(), text.size(), p, e);
		CHECK(ok == files[i].ok);
		// The error is found at the shot that passes the limit, not after the whole file was read.
		if (!ok) CHECK(!strcmp(p.take_name, "untouched") && strstr(e.text, "too many") && e.line > 0 && e.line < (kEdMaxKeys + 8192 / files[i].keys * 7 + 20) * 1.1);
	}
	CHECK(EdKeyCount(p) == (size_t)kEdMaxKeys && EdProjectValid(p));
	const SEdProject full = p;
	p.shots.push_back(p.shots[0]); p.shots.back().path.key.resize(1);
	const char* why = 0; std::string out;
	CHECK(!EdProjectValid(p, &why) && *why && !EdProjectWrite(p, out));

	// Every edit that would add a key is refused; overwriting one and taking one away are not.
	p = full;
	SEdSelection sel = SEdSelection(), nothing = SEdSelection();
	SEdActor nobody = {};
	std::string one;
	Keys(sel, 0, { 0 });
	CHECK(EdKeysCopy(p, sel, one));
	CHECK(!EdKeySet(p, nothing, 500 * kSecond, Pose(0, 0, 0, 0), 90, eCamAll) && !EdKeySet(p, sel, 90 * kSecond, Pose(0, 0, 0, 0), 90, eCamAll));
	CHECK(!EdKeysPaste(p, nothing, one, 500 * kSecond) && !EdKeysPaste(p, sel, one, 90 * kSecond));
	SCamPath path = CamDefaultPath(); path.key.push_back(CamDefaultKey());
	CHECK(!EdPathInsert(p, sel, path, 0, eLoadInPlace, nobody) && p.shots.size() == 2 && EdKeyCount(p) == (size_t)kEdMaxKeys);
	sel.kind = eSelShot; std::string shot;
	CHECK(EdKeysCopy(p, sel, shot) && !EdKeysPaste(p, sel, shot, 0) && p.shots.size() == 2);
	Keys(sel, 0, { 0 });
	CHECK(EdKeySet(p, sel, 60 * kSecond, Pose(1, 0, 0, 0), 90, eCamAll) && EdKeysPaste(p, sel, one, 60 * kSecond) && EdKeyCount(p) == (size_t)kEdMaxKeys);
	Keys(sel, 0, { 7 });
	CHECK(EdKeysDelete(p, sel) && EdKeySet(p, sel, 90 * kSecond, Pose(0, 0, 0, 0), 90, eCamAll) && EdProjectValid(p));

	// A shot with room of its own is held by the limit of the project too: shots of 4096, 4095 and 1 keys.
	p = full;
	p.shots[1].path.key.resize(kCamMaxKeys - 1);
	p.shots.push_back(p.shots[0]); p.shots.back().path.key.resize(1);
	CHECK(EdKeyCount(p) == (size_t)kEdMaxKeys && EdProjectValid(p));
	Keys(sel, 2, { 0 });
	CHECK(!EdKeySet(p, sel, 61 * kSecond, Pose(1, 0, 0, 0), 90, eCamAll) && !EdKeysPaste(p, sel, one, 61 * kSecond));
	CHECK(p.shots[2].path.key.size() == 1 && EdKeyCount(p) == (size_t)kEdMaxKeys && EdProjectValid(p));
	CHECK(EdKeySet(p, sel, 60 * kSecond, Pose(1, 0, 0, 0), 90, eCamAll) && p.shots[2].path.key.size() == 1);      // overwriting is no new key
	p.shots[1].path.key.pop_back();
	Keys(sel, 2, { 0 });
	CHECK(EdKeySet(p, sel, 61 * kSecond, Pose(1, 0, 0, 0), 90, eCamAll) && p.shots[2].path.key.size() == 2 && EdProjectValid(p));
	p.shots[1].path.key.pop_back();
	Keys(sel, 2, { 0 });
	CHECK(EdKeysPaste(p, sel, one, 62 * kSecond) && p.shots[2].path.key.size() == 3 && EdProjectValid(p));
}

static void test_writer_refuses()
{
	std::string out = "kept";
	SEdProject p = FullProject();
	p.ranges[0].t_out = 0;                       CHECK(!EdProjectWrite(p, out));
	p = FullProject(); p.bookmarks[0].name[0] = ' '; CHECK(!EdProjectWrite(p, out));
	p = FullProject(); memset(p.take_name, 'a', sizeof(p.take_name)); CHECK(!EdProjectWrite(p, out));      // no zero
	p = FullProject(); p.shots[0].path.key[0].t_us = 1; CHECK(!EdProjectWrite(p, out));
	p = FullProject(); const uint32_t nan = 0x7FC00000; memcpy(&p.shots[1].view.yaw, &nan, 4); CHECK(!EdProjectWrite(p, out));
	p = FullProject(); std::swap(p.speed[0], p.speed[1]); const char* why = 0; CHECK(!EdProjectValid(p, &why) && why && *why);
	// Review close-2026-12-15 C3: two ranges of one name ("Render all", the dialog's changes and the output files go
	// by the name).
	p = FullProject(); p.ranges.push_back(p.ranges[0]); p.ranges[1].t_in += kSecond; p.ranges[1].t_out += kSecond;
	why = 0; CHECK(!EdProjectValid(p, &why) && why && *why); CHECK(!EdProjectWrite(p, out));
	strcpy_s(p.ranges[1].name, "r2"); CHECK(EdProjectValid(p) && EdProjectWrite(p, out));
	{
		std::string twice = out;
		const size_t at = twice.find("name=r2");
		CHECK(at != std::string::npos);
		if (at != std::string::npos) twice.replace(at, 7, "name=r1");
		SEdProject q = EdProjectDefault();
		SCamFileError e = { -1, "" };
		CHECK(!EdProjectParse(twice.data(), twice.size(), q, e) && e.text[0]);
	}
	out = "kept";
	char name[12];
	EdNameReduce("..\\PB Agro\"prom", name, sizeof(name));
	CHECK(!strcmp(name, "___pb_agro_"));
}

static void test_render_params()
{
	SEdRenderParams r;
	const char* why;
	int count = 0;
	for (const char* name; (name = EdPresetBuiltIn(count, r)) != 0; ++count) CHECK(*name && EdRenderParamsValid(r, &why) && !*why);
	CHECK(count == 5);
	EdPresetBuiltIn(0, r);
	CHECK(r.width == 1920 && r.height == 1080 && r.fps_num == 60 && r.fps_den == 1 && r.qp == 20 && r.gop_ms == 2000 && r.shutter_deg == 180 && r.audio_kbps == 192 && r.mark_tas == 1);
	const SEdRenderParams good = r;
	struct { int SEdRenderParams::* value; int bad, best; } const cases[] = {
		{ &SEdRenderParams::width, 1922, 1080 }, { &SEdRenderParams::width, 316, 320 }, { &SEdRenderParams::width, 4100, 4096 }, { &SEdRenderParams::height, 1081, 240 },
		{ &SEdRenderParams::fps_num, 0, 24 }, { &SEdRenderParams::fps_num, 241, 240 }, { &SEdRenderParams::fps_den, 0, 1 }, { &SEdRenderParams::qp, 13, 14 }, { &SEdRenderParams::qp, 41, 40 },
		{ &SEdRenderParams::gop_ms, 499, 10000 }, { &SEdRenderParams::bitrate_kbps, 0, 500 }, { &SEdRenderParams::audio_rate, 22050, 44100 }, { &SEdRenderParams::audio_kbps, 320, 96 },
		{ &SEdRenderParams::fast_subframes, 16, 32 }, { &SEdRenderParams::subframes, 3, 64 }, { &SEdRenderParams::subframes, 128, 1 }, { &SEdRenderParams::shutter_deg, 361, 0 }, { &SEdRenderParams::supersample, 3, 2 },
		{ &SEdRenderParams::output, 4, 1 }, { &SEdRenderParams::codec, -1, 1 }, { &SEdRenderParams::jitter, 2, 1 }, { &SEdRenderParams::audio, 3, 2 } };
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
	{
		r = good; r.*cases[i].value = cases[i].bad;  CHECK(!EdRenderParamsValid(r, &why) && *why);
		r = good; r.*cases[i].value = cases[i].best; CHECK(EdRenderParamsValid(r, &why));
	}
	r = good; r.codec = eCodecHevc; r.encoder = eEncoderSoftware; CHECK(!EdRenderParamsValid(r, &why)); r.encoder = eEncoderHardware; CHECK(EdRenderParamsValid(r, &why));
	r = good; r.output = eOutPng; CHECK(!EdRenderParamsValid(r, &why)); r.audio = eAudioWav; r.width = 7680; r.height = 4320; CHECK(EdRenderParamsValid(r, &why));
	r.height = 4322; CHECK(!EdRenderParamsValid(r, &why));
	r = good; r.fps_num = 24000; r.fps_den = 1001; r.width = 1080; r.height = 1920; CHECK(EdRenderParamsValid(r, &why));
	// The gamma of a film: the built-in presets keep the recorded one; "as set now" stands behind the older choices.
	CHECK(good.gamma == eGammaRecorded && eGammaRecorded == 0 && eGammaNeutral == 1 && eGammaCurrent == 2);
	r = good; r.gamma = eGammaCurrent; CHECK(EdRenderParamsValid(r, &why)); r.gamma = eGammaCount; CHECK(!EdRenderParamsValid(r, &why));
	std::string file;
	r = good; r.gamma = eGammaCurrent;
	SEdRenderParams got = good;
	CHECK(EdPresetWrite(r, "mine", file) && file.find("gamma current\n") != std::string::npos);
	CHECK(EdPresetParse(file.data(), file.size(), "mine", got) && got.gamma == eGammaCurrent);
}

static void test_preset_file()
{
	std::string file;
	SEdRenderParams r, got;
	for (int i = 0; i < 5; ++i) { const char* name = EdPresetBuiltIn(i, r); CHECK(EdPresetWrite(r, name, file)); }
	char names[8][32];
	CHECK(EdPresetNames(file.data(), file.size(), names, 8) == 5 && !strcmp(names[0], "1080p60") && !strcmp(names[4], "image_sequence"));
	CHECK(EdPresetNames(file.data(), file.size(), names, 2) == 2);
	CHECK(EdPresetFault(file.data(), file.size()) == 0);
	{
		std::string bad = file;
		const size_t at = bad.find("width", bad.find("preset 1440p60"));
		bad.replace(at, 6, "width x");
		int line = 1;
		for (size_t i = 0; i < at; ++i) line += bad[i] == '\n';
		std::string why;
		CHECK(EdPresetFault(bad.data(), bad.size(), &why) == line && why == "this line is wrong" && EdPresetFault("x", 1) == 1);
		bad = file;                                              // a value out of range is told with its preset, not with "end" alone
		bad.replace(bad.find("fps_num 60", bad.find("preset 1440p60")), 10, "fps_num 0");
		CHECK(EdPresetFault(bad.data(), bad.size(), &why) > line && why.find("'1440p60'") != std::string::npos && why.find("missing") == std::string::npos);
		bad.erase(bad.find("fps_num 0"), 10);
		CHECK(EdPresetFault(bad.data(), bad.size(), &why) > line && why.find("'1440p60'") != std::string::npos && why.find("missing") != std::string::npos);
		bad = file + std::string(kEdMaxPresetFile, '\n');
		CHECK(EdPresetFault(bad.data(), bad.size(), &why) == 1 && why.find("256 KiB") != std::string::npos);
	}
	for (int i = 0; i < 5; ++i) { const char* name = EdPresetBuiltIn(i, r); CHECK(EdPresetParse(file.data(), file.size(), name, got) && !memcmp(&got, &r, sizeof(r))); }
	CHECK(!EdPresetParse(file.data(), file.size(), "none", got));
	EdPresetBuiltIn(1, r);                                       // replaced in its place, the others stay
	r.qp = 33; r.audio = eAudioOff; r.mark_tas = 0;
	CHECK(EdPresetWrite(r, "1440p60", file) && EdPresetParse(file.data(), file.size(), "1440p60", got) && got.qp == 33 && got.mark_tas == 0);
	CHECK(EdPresetNames(file.data(), file.size(), names, 8) == 5 && !strcmp(names[1], "1440p60") && !strcmp(names[2], "2160p60"));
	const std::string before = file;
	CHECK(!EdPresetWrite(r, "My preset", file) && !EdPresetWrite(r, "", file) && file == before);
	r.qp = 99; CHECK(!EdPresetWrite(r, "x", file) && file == before);
	r.qp = 20;
	std::string other = "[section]\nx = 1\n";
	CHECK(!EdPresetWrite(r, "x", other) && other == "[section]\nx = 1\n" && EdPresetNames(other.data(), other.size(), names, 8) == -1);

	const struct { const char* from; const char* to; } bad[] = { { "srpreset 1", "srpreset 2" }, { "qp 20", "qp 200" }, { "qp 20", "qp 20\nqp 20" }, { "qp 20\n", "" }, { "qp 20", "exec 20" },
		{ "codec h264", "codec x" }, { "music on", "music 1" }, { "qp 20", "qp 20 20" }, { "preset 1440p60", "preset 1080p60" }, { "end\npreset", "preset" }, { "preset 1080p60", "preset ../a" } };
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
	{
		std::string t = before;
		const size_t at = t.find(bad[i].from);
		CHECK(at != std::string::npos);
		t.replace(at, strlen(bad[i].from), bad[i].to);
		got.width = -5;
		CHECK(!EdPresetParse(t.data(), t.size(), "2160p60", got) && got.width == -5);
	}
	for (size_t n = 0; n < before.size(); n += 5) { const std::string cut = before.substr(0, n); EdPresetNames(cut.data(), cut.size(), names, 8); }
}

static void test_undo()
{
	CEdUndo undo;
	SEdProject p = EdProjectDefault();
	CHECK(!undo.Undo(p) && !undo.Redo(p));
	std::vector<std::string> states(1, Text(p));
	for (int i = 0; i < 250; ++i)
	{
		undo.Push(p);
		const SEdBookmark b = { "b", i * kSecond };
		p.bookmarks.push_back(b);
		states.push_back(Text(p));
	}
	CHECK(undo.UndoCount() == 200);
	int at = 250;
	while (undo.Undo(p)) { --at; CHECK(Text(p) == states[(size_t)at]); }
	CHECK(at == 50 && undo.RedoCount() == 200);
	for (int i = 0; i < 10; ++i) { CHECK(undo.Redo(p)); ++at; CHECK(Text(p) == states[(size_t)at]); }
	undo.Push(p); p.bookmarks.clear();                           // an edit ends the way forward
	CHECK(!undo.Redo(p) && undo.Undo(p) && Text(p) == states[(size_t)at]);
	undo.Clear();
	CHECK(!undo.Undo(p) && !undo.Redo(p) && undo.Bytes() == 0);

	// Large projects: fewer steps, never more than the limit in bytes.
	SCamFileError e;
	const std::string large = ManyKeys(256, 32, 0);
	CHECK(EdProjectParse(large.data(), large.size(), p, e));
	p.bookmarks.assign(1, SEdBookmark()); p.bookmarks[0].t_us = -1;
	for (int i = 0; i < 200; ++i) { undo.Push(p); p.bookmarks[0].t_us = i; CHECK(undo.Bytes() <= kEdUndoBytes); }
	const size_t steps = undo.UndoCount();
	printf("  %u steps of the largest project in %u MB\n", (unsigned)steps, (unsigned)(undo.Bytes() >> 20));
	CHECK(steps >= 25 && steps < 200 && undo.Bytes() > kEdUndoBytes / 2);
	size_t back = 0;
	for (int64_t t = 198; undo.Undo(p); --t, ++back) CHECK(p.bookmarks[0].t_us == t && undo.Bytes() <= kEdUndoBytes);
	CHECK(back == steps);
	for (back = 0; undo.Redo(p); ++back) {}
	CHECK(back == steps && p.bookmarks[0].t_us == 199);
	// Undo back to a small project: the large ones that could be redone count too.
	// Lists of the large one L and a small one S: L S and n - 1 L's, all undone but S and L. The next undo puts the large present
	// state into the redo list and takes S out: now the oldest of the redo list has to go.
	undo.Clear();
	undo.Push(p);
	const size_t n = kEdUndoBytes / undo.Bytes();
	undo.Push(EdProjectDefault());
	for (size_t i = 1; i < n; ++i) undo.Push(p);
	CHECK(undo.UndoCount() == n + 1);
	for (size_t i = 1; i < n; ++i) CHECK(undo.Undo(p));
	CHECK(undo.Undo(p) && p.shots.empty() && undo.Bytes() <= kEdUndoBytes && undo.RedoCount() == n - 1 && undo.UndoCount() == 1);
	while (undo.Redo(p)) CHECK(undo.Bytes() <= kEdUndoBytes);
	// The newest step stays, however large it is.
	p.shots.resize(1); p.shots[0].path.key.resize(kEdUndoBytes / sizeof(SCamKey) + 10);
	undo.Push(p); p.shots.clear();
	CHECK(undo.UndoCount() == 1 && undo.Undo(p) && p.shots.size() == 1 && !undo.Undo(p));
	// So does the nearest step forward.
	undo.Clear();
	undo.Push(EdProjectDefault());
	CHECK(undo.Undo(p) && p.shots.empty() && undo.RedoCount() == 1 && undo.Redo(p) && p.shots.size() == 1 && p.shots[0].path.key.size() == kEdUndoBytes / sizeof(SCamKey) + 10);
	undo.Clear();
}

static void test_set_keys()
{
	SEdProject p; SEdSelection sel;
	SevenKeys(p, sel);
	CHECK(p.shots.size() == 1 && p.shots[0].path.key.size() == 7 && sel.kind == eSelKeys && sel.keys.size() == 1 && sel.keys[0] == 6);
	CHECK(!strcmp(p.shots[0].name, "shot1") && p.shots[0].t_in == 100 * kSecond && p.shots[0].t_first == 100 * kSecond && p.shots[0].t_out == 106 * kSecond);

	// Before the first key: the path begins earlier, the other keys keep their demo time.
	CHECK(EdKeySet(p, sel, 98 * kSecond, Pose(-5, 2, 0, 350), 70, eCamAll));
	CHECK(First(p).t_first == 98 * kSecond && First(p).t_in == 98 * kSecond && First(p).path.key[0].t_us == 0 && First(p).path.key[1].t_us == 2 * kSecond && sel.keys[0] == 0 && First(p).path.key[0].fov == 70);
	CHECK(fabsf(First(p).path.key[0].yaw - First(p).path.key[1].yaw) < 180);
	// On a key: overwritten, only the channels asked for.
	CHECK(EdKeySet(p, sel, 100 * kSecond + 300, Pose(77, 2, 0, 5), 50, eCamPos) && First(p).path.key.size() == 8 && First(p).path.key[1].pos[0] == 77 && First(p).path.key[1].fov == 90 && sel.keys[0] == 1);
	// Without a selection the shot under the playhead takes it; where there is none a new shot begins.
	sel = SEdSelection();
	CHECK(EdKeySet(p, sel, 103500 * 1000LL, Pose(0, 0, 0, 0), 90, eCamAll) && p.shots.size() == 1 && p.shots[0].path.key.size() == 9);
	sel = SEdSelection();
	CHECK(EdKeySet(p, sel, 300 * kSecond, Pose(1, 2, 3, 40), 90, eCamPos) && p.shots.size() == 2 && sel.shot == 1 && !strcmp(p.shots[1].name, "shot2"));
	CHECK(p.shots[1].path.anchor.yaw == 40 && p.shots[1].t_in == p.shots[1].t_out);
	CHECK(!EdKeySet(p, sel, -1, Pose(0, 0, 0, 0), 90, eCamAll) && !EdKeySet(p, sel, 1, Pose(0, 0, 0, 0), 90, 0) && !EdKeySet(p, sel, 1, Pose(1e9f, 0, 0, 0), 90, eCamAll));
	// A view that shows nothing (menu, loading, gap) sets no key.
	SCamPose nothing = Pose(0, 0, 0, 0); nothing.mask = 0;
	const SEdProject before = p;
	CHECK(!EdKeySet(p, sel, 300 * kSecond, nothing, 90, eCamAll) && Same(p, before));
	sel = SEdSelection(); CHECK(!EdKeySet(p, sel, 900 * kSecond, nothing, 90, eCamAll) && Same(p, before));
	CHECK(EdProjectValid(p));
}

static void test_nudge_and_delete()
{
	SEdProject p; SEdSelection sel;
	SevenKeys(p, sel);
	Keys(sel, 0, { 2, 3, 5 });
	CHECK(EdKeysNudge(p, sel, 300000) && First(p).path.key[2].t_us == 2300000 && First(p).path.key[3].t_us == 3300000 && First(p).path.key[5].t_us == 5300000);
	CHECK(EdKeysNudge(p, sel, 5 * kSecond));                     // the group stops when its first key meets a neighbour
	CHECK(First(p).path.key[3].t_us == 4 * kSecond - kCamKeyGap && First(p).path.key[2].t_us == First(p).path.key[3].t_us - kSecond && First(p).path.key[5].t_us == 6 * kSecond - kCamKeyGap);
	CHECK(!EdKeysNudge(p, sel, kSecond));
	CHECK(EdKeysNudge(p, sel, -100 * kSecond) && First(p).path.key[2].t_us == 1 * kSecond + kCamKeyGap);

	SevenKeys(p, sel);
	Keys(sel, 0, { 0 });                                         // the shot's begin goes with its first key
	CHECK(EdKeysNudge(p, sel, -kSecond) && First(p).t_first == 99 * kSecond && First(p).t_in == 99 * kSecond && First(p).t_out == 106 * kSecond && First(p).path.key[1].t_us == 2 * kSecond);
	First(p).t_in = 101 * kSecond;                                      // trimmed: it stays
	CHECK(EdKeysNudge(p, sel, 200000) && First(p).t_in == 101 * kSecond && First(p).t_first == 99200 * 1000LL);
	Keys(sel, 0, { 6 });
	CHECK(EdKeysNudge(p, sel, kSecond) && First(p).t_out == 107 * kSecond);
	First(p).t_out = 104 * kSecond;                              // the trimmed end stays too, to both sides
	CHECK(EdKeysNudge(p, sel, -200000) && First(p).t_out == 104 * kSecond && EdKeysNudge(p, sel, 200000) && First(p).t_out == 104 * kSecond);
	First(p).t_out = 107 * kSecond;
	Keys(sel, 0, { 0, 1, 2, 3, 4, 5, 6 });                       // all of them: the shot moves
	CHECK(EdKeysNudge(p, sel, kSecond) && First(p).t_in == 102 * kSecond && First(p).t_out == 108 * kSecond);
	sel.kind = eSelShot;
	CHECK(EdKeysNudge(p, sel, -1000 * kSecond) && First(p).t_first == 0 && EdProjectValid(p) && !EdKeysNudge(p, sel, -1));

	SevenKeys(p, sel);
	Keys(sel, 0, { 0, 6 });
	CHECK(EdKeysDelete(p, sel) && First(p).path.key.size() == 5 && First(p).t_first == 101 * kSecond && First(p).t_in == 101 * kSecond && First(p).t_out == 105 * kSecond && sel.kind == eSelShot && sel.shot == 0);
	CHECK(EdKeysDelete(p, sel) && p.shots.empty() && sel.kind == eSelNone && !EdKeysDelete(p, sel));
	SevenKeys(p, sel);
	Keys(sel, 0, { 0, 1, 2, 3, 4, 5, 6 });
	CHECK(EdKeysDelete(p, sel) && p.shots.size() == 1 && p.shots[0].path.key.empty() && EdProjectValid(p));
	CHECK(EdKeySet(p, sel, 200 * kSecond, Pose(0, 0, 0, 0), 90, eCamAll) && p.shots.size() == 1 && p.shots[0].t_first == 200 * kSecond && p.shots[0].path.key[0].t_us == 0);

	p = FullProject();                                           // speed keys, bookmarks, ranges
	sel = SEdSelection(); sel.kind = eSelSpeed; sel.index = 1;
	CHECK(EdKeysNudge(p, sel, 100 * kSecond) && p.speed[1].t_us == p.speed[2].t_us - kCamKeyGap && EdKeysDelete(p, sel) && p.speed.size() == 2 && sel.kind == eSelNone);
	sel.kind = eSelBookmark; sel.index = 0;
	CHECK(EdKeysNudge(p, sel, -100 * kSecond) && p.bookmarks[0].t_us == 0 && !EdKeysNudge(p, sel, -1) && EdKeysDelete(p, sel) && p.bookmarks.size() == 1);
	sel.kind = eSelRange; sel.index = 1; CHECK(!EdKeysDelete(p, sel)); sel.index = 0; CHECK(EdKeysDelete(p, sel) && p.ranges.empty());
}

static void test_fields_and_tools()
{
	SEdProject p; SEdSelection sel;
	SevenKeys(p, sel);
	const float delta[3] = { 1, 0.5f, -2 };
	Keys(sel, 0, { 1, 4 });
	const float was = First(p).path.key[4].pos[2];
	CHECK(EdKeyMove(p, sel, delta) && First(p).path.key[1].pos[0] == 3 && First(p).path.key[4].pos[2] == was - 2 && First(p).path.key[2].pos[0] == 4);
	const float none[3] = { 0, 0, 0 }; CHECK(!EdKeyMove(p, sel, none));
	CHECK(EdKeyField(p, sel, eFieldFov, 40) && First(p).path.key[4].fov == 40 && !EdKeyField(p, sel, eFieldFov, 171) && First(p).path.key[4].fov == 40);
	CHECK(EdKeyField(p, sel, eFieldRoll, 720) && First(p).path.key[1].roll == 720 && EdKeyField(p, sel, eFieldCurve, eCurveLinear) && First(p).path.curve == eCurveLinear);
	CHECK(!EdKeyField(p, sel, eFieldCurve, 2) && !EdKeyField(p, sel, eFieldCount, 0) && EdKeyField(p, sel, eFieldEaseEnds, 1) && First(p).path.ease_ends);
	CHECK(EdKeyChannels(p, sel, eCamPos | eCamFov) && First(p).path.key[1].mask == (eCamPos | eCamFov) && !EdKeyChannels(p, sel, 0) && !EdKeyChannels(p, sel, 16));
	SEdPick pick = {}; pick.kind = ePickPoint; pick.point[0] = 9;
	CHECK(EdKeyLook(p, sel, &pick) && First(p).path.key[4].look_kind == eLookPoint && First(p).path.key[4].look_point[0] == 9 && First(p).path.key[4].look_weight == 1 && (First(p).path.key[4].mask & eCamDir));
	CHECK(EdKeyLook(p, sel, 0) && First(p).path.key[4].look_kind == eLookNone);
	pick.kind = ePickNothing; CHECK(!EdKeyLook(p, sel, &pick));
	pick.kind = ePickPuppet; strcpy_s(pick.name, "two words"); CHECK(!EdKeyLook(p, sel, &pick) && First(p).path.key[4].look_kind == eLookNone);
	Keys(sel, 0, { 4, 1 }); CHECK(!EdKeyMove(p, sel, delta));    // not ascending
	Keys(sel, 0, { 7 }); CHECK(!EdKeyMove(p, sel, delta) && !EdKeysDelete(p, sel));

	SevenKeys(p, sel);
	sel.kind = eSelShot;
	float arg[4] = { 12, 0, 0, 0 };
	CHECK(EdPathTool(p, sel, eToolScale, arg) && First(p).path.key[6].t_us == 12 * kSecond && First(p).path.key[1].t_us == 2 * kSecond && First(p).t_out == 112 * kSecond);
	arg[0] = -0.5f; CHECK(EdPathTool(p, sel, eToolShift, arg) && First(p).t_first == 99500 * 1000LL && First(p).t_in == 99500 * 1000LL);
	CHECK(EdPathTool(p, sel, eToolEvenSpeed, arg));
	CCamPath c;
	CHECK(c.Build(First(p).path));
	for (int i = 1; i < 7; ++i) CHECK(fabsf(c.DistanceAt(First(p).path.key[i].t_us) / c.Length() - (float)First(p).path.key[i].t_us / (12.f * kSecond)) < 0.002f);
	const float last_x = First(p).path.key[6].pos[0], first_x = First(p).path.key[0].pos[0];
	CHECK(EdPathTool(p, sel, eToolReverse, arg) && First(p).path.key[0].pos[0] == last_x && First(p).path.key[6].pos[0] == first_x && First(p).path.key[0].t_us == 0);

	// Move here: the first key comes to the camera, the rest keeps its shape.
	const SCamKey a0 = First(p).path.key[0], a3 = First(p).path.key[3];
	const float here[4] = { 100, 5, -50, a0.yaw + 90 };
	CHECK(EdPathTool(p, sel, eToolMoveHere, here));
	const SCamKey b0 = First(p).path.key[0], b3 = First(p).path.key[3];
	CHECK(fabsf(b0.pos[0] - 100) < 1e-4f && fabsf(b0.pos[1] - 5) < 1e-4f && fabsf(b0.pos[2] + 50) < 1e-4f && fabsf(b0.yaw - a0.yaw - 90) < 1e-3f);
	CHECK(fabsf((b3.pos[0] - b0.pos[0]) - (a3.pos[2] - a0.pos[2])) < 1e-3f && fabsf((b3.pos[2] - b0.pos[2]) + (a3.pos[0] - a0.pos[0])) < 1e-3f && fabsf((b3.yaw - b0.yaw) - (a3.yaw - a0.yaw)) < 1e-3f);
	Keys(sel, 0, { 3 });
	const float turn[4] = { 45, 0, 0, 0 };
	CHECK(EdPathTool(p, sel, eToolRotate, turn) && fabsf(First(p).path.key[3].pos[0] - b3.pos[0]) < 1e-4f && fabsf(First(p).path.key[3].yaw - b3.yaw - 45) < 1e-3f);
	CHECK(!EdPathTool(p, sel, eToolCount, turn));
	SEdSelection nothing; nothing = SEdSelection();
	CHECK(!EdPathTool(p, nothing, eToolReverse, turn) && EdProjectValid(p));
}

static void test_clipboard()
{
	SEdProject p; SEdSelection sel;
	SevenKeys(p, sel);
	std::string clip;
	Keys(sel, 0, { 1, 2, 4 });
	CHECK(EdKeysCopy(p, sel, clip) && clip.compare(0, 5, "srcam") == 0);
	CHECK(EdKeysPaste(p, sel, clip, 110 * kSecond));             // into the selected shot, behind its end
	CHECK(First(p).path.key.size() == 10 && First(p).t_out == 113 * kSecond && sel.kind == eSelKeys && sel.keys.size() == 3 && sel.keys[0] == 7 && First(p).path.key[9].pos[0] == 8 && First(p).path.key[9].t_us == 13 * kSecond);
	CHECK(EdKeysPaste(p, sel, clip, 110 * kSecond) && First(p).path.key.size() == 10);    // the same place: they replace each other
	CHECK(EdKeysPaste(p, sel, clip, 99 * kSecond) && First(p).t_first == 99 * kSecond && First(p).t_in == 99 * kSecond && sel.keys[0] == 0 && EdProjectValid(p));
	sel = SEdSelection();
	CHECK(EdKeysPaste(p, sel, clip, 500 * kSecond) && p.shots.size() == 2 && p.shots[1].t_in == 500 * kSecond && p.shots[1].t_out == 503 * kSecond && sel.keys.size() == 3);

	sel.kind = eSelShot; sel.shot = 0;
	CHECK(EdKeysCopy(p, sel, clip) && clip.compare(0, 6, "srproj") == 0 && EdKeysPaste(p, sel, clip, 700 * kSecond) && p.shots.size() == 3);
	CHECK(p.shots[2].t_in == 700 * kSecond && p.shots[2].t_out - p.shots[2].t_in == p.shots[0].t_out - p.shots[0].t_in && !strcmp(p.shots[2].name, "shot1_2") && sel.shot == 2);
	const SEdProject before = p;
	CHECK(!EdKeysPaste(p, sel, "nonsense", 0) && !EdKeysPaste(p, sel, "", 0) && !EdKeysPaste(p, sel, clip, -1) && Same(p, before));
	sel = SEdSelection(); CHECK(!EdKeysCopy(p, sel, clip));
}

static void Yaws(const SEdProject& p, std::initializer_list<float> wanted, int line)
{
	const std::vector<SCamKey>& key = p.shots[0].path.key;
	bool ok = key.size() == wanted.size();
	for (size_t i = 0; ok && i < key.size(); ++i) ok = fabsf(key[i].yaw - wanted.begin()[i]) < 1e-3f;
	if (ok) return;
	printf("  yaw:"); for (size_t i = 0; i < key.size(); ++i) printf(" %g", key[i].yaw); printf("\n");
	check(false, "yaw of the keys", line);
}
// Pasted keys take the shorter way, as T does; a turn that was typed stays.
static void test_paste_turns()
{
	SEdProject p, round = EdProjectDefault(); SEdSelection sel = SEdSelection();
	std::string clip;
	for (int i = 0; i < 5; ++i) CHECK(EdKeySet(round, sel, (100 + i) * kSecond, Pose((float)i, 0, 0, (float)(i * 90 % 360)), 90, eCamAll));
	Yaws(round, { 0, 90, 180, 270, 360 }, __LINE__);
	const auto paste = [&](std::initializer_list<int> from, int64_t t_us) { p = round; Keys(sel, 0, from); CHECK(EdKeysCopy(p, sel, clip)); Keys(sel, 0, { 0 }); CHECK(EdKeysPaste(p, sel, clip, t_us) && EdProjectValid(p)); };
	paste({ 4 }, 100500 * 1000LL);          Yaws(p, { 0, 0, 90, 180, 270, 360 }, __LINE__);
	paste({ 0 }, 103500 * 1000LL);          Yaws(p, { 0, 90, 180, 270, 360, 360 }, __LINE__);
	paste({ 0, 1 }, 110 * kSecond);         Yaws(p, { 0, 90, 180, 270, 360, 360, 450 }, __LINE__);
	paste({ 3, 4 }, 98 * kSecond);          Yaws(p, { -90, 0, 0, 90, 180, 270, 360 }, __LINE__);       // before the first key
	paste({ 3, 4 }, 100100 * 1000LL);       Yaws(p, { 0, -90, 90, 0, 180, 270, 360 }, __LINE__);       // keys lie between the pasted ones
	paste({ 0, 1, 2, 3, 4 }, 100 * kSecond); Yaws(p, { 0, 90, 180, 270, 360 }, __LINE__);
	// A pasted group that turns far: the keys after it follow by whole turns, so that the way to them is short again.
	SCamPath two = CamDefaultPath();
	two.key.assign(2, CamDefaultKey()); two.key[1].t_us = 100000; two.key[1].yaw = 300;
	p = round; sel = SEdSelection(); Keys(sel, 0, { 0 });
	CHECK(CamWritePath(two, clip) && EdKeysPaste(p, sel, clip, 100500 * 1000LL));
	Yaws(p, { 0, 0, 300, 450, 540, 630, 720 }, __LINE__);
	First(round).path.key[2].yaw = 900; First(round).path.key[3].yaw = 990; First(round).path.key[4].yaw = 1080;       // two turns typed between keys 2 and 3
	paste({ 4 }, 101500 * 1000LL);          // 495 in the middle: the pasted key takes the turn nearest to it
	Yaws(p, { 0, 90, 360, 900, 990, 1080 }, __LINE__);
	First(round).path.key[1].mask = eCamPos;                     // a key without a direction does not count
	paste({ 1 }, 100500 * 1000LL);          Yaws(p, { 0, 90, 90, 900, 990, 1080 }, __LINE__);
}

static void test_insert_and_anchor()
{
	CFakeModel m;
	m.Show(100 * kSecond); while (m.Busy(0)) {}
	SEdProject p; SEdSelection sel;
	SevenKeys(p, sel);
	SEdActor there, here;
	CHECK(m.Actor(100 * kSecond, there) && m.Actor(117 * kSecond, here));
	CHECK(EdPathAnchor(p.shots[0], m) && p.shots[0].path.anchor.pos[0] == there.pos[0] && p.shots[0].path.anchor.yaw == there.yaw && !strcmp(p.shots[0].path.level, "l01_escape"));
	std::string text;
	CHECK(CamWritePath(p.shots[0].path, text));
	SCamPath path; SCamFileError e;
	CHECK(CamParsePath(text.data(), text.size(), path, e));
	strcpy_s(path.name, "fly_by");
	CHECK(EdPathInsert(p, sel, path, 200 * kSecond, eLoadInPlace, here) && p.shots.size() == 2 && sel.kind == eSelShot && sel.shot == 1 && !strcmp(p.shots[1].name, "fly_by"));
	CHECK(p.shots[1].t_in == 200 * kSecond && p.shots[1].t_out == 206 * kSecond && p.shots[1].path.key[3].pos[0] == p.shots[0].path.key[3].pos[0]);
	CHECK(EdPathInsert(p, sel, path, 300 * kSecond, eLoadAtActor, here) && !strcmp(p.shots[2].name, "fly_by_2"));
	// Seen from the actor both paths lie at the same place.
	const float a = (here.yaw - there.yaw) * 0.0174532925f, c = cosf(a), n = sinf(a);
	for (int k = 0; k < 7; ++k)
	{
		const SCamKey& from = p.shots[0].path.key[k]; const SCamKey& to = p.shots[2].path.key[k];
		const float x = from.pos[0] - there.pos[0], z = from.pos[2] - there.pos[2];
		CHECK(fabsf(to.pos[0] - here.pos[0] - (x * c + z * n)) < 1e-3f && fabsf(to.pos[2] - here.pos[2] - (z * c - x * n)) < 1e-3f);
	}
	SEdActor absent = {};
	CHECK(!EdPathInsert(p, sel, path, 300 * kSecond, eLoadAtActor, absent) && !EdPathInsert(p, sel, path, -1, eLoadInPlace, here) && p.shots.size() == 3 && EdProjectValid(p));
	p.shots[0].t_first = 1000 * kSecond;                         // another level: not known
	const float kept = p.shots[0].path.anchor.pos[0];
	CHECK(!EdPathAnchor(p.shots[0], m) && p.shots[0].path.anchor.pos[0] == kept);

	// The end of the take belongs to its last segment. A model without segments: no level, no anchor.
	m.Show(m.info.length_us); while (m.Busy(0)) {}
	p.shots[0].t_first = m.info.length_us;
	CHECK(EdPathAnchor(p.shots[0], m) && !strcmp(p.shots[0].path.level, "l03_agroprom"));
	struct SBare : CFakeModel { int SegmentCount() const override { return 0; } } bare;
	bare.Show(100 * kSecond); while (bare.Busy(0)) {}
	p.shots[0].t_first = 100 * kSecond; p.shots[0].path.level[0] = 0;
	const float there_before = p.shots[0].path.anchor.pos[0];
	CHECK(bare.Actor(100 * kSecond, there) && !EdPathAnchor(p.shots[0], bare) && !p.shots[0].path.level[0] && p.shots[0].path.anchor.pos[0] == there_before);
}

// Edits in random order: the project can always be written, and a refused edit changes nothing.
static void test_random_edits()
{
	SEdProject p = EdProjectDefault(); SEdSelection sel = {};
	std::string clip;
	int done = 0;
	for (int round = 0; round < 8000; ++round)
	{
		const std::string before = round % 16 ? "" : Text(p);
		const int64_t t = (int64_t)Random(60000) * 1000;
		float arg[4] = { RandomFloat(-20, 20), RandomFloat(-20, 20), RandomFloat(-20, 20), RandomFloat(-400, 400) };
		bool ok = false;
		if (!p.shots.empty() && Random(3) == 0)                  // a selection of any kind, also one that does not fit
		{
			sel = SEdSelection(); sel.kind = Random(6); sel.shot = Random((int)p.shots.size() + 1); sel.index = Random(3);
			for (int k = Random(4); k < 12; k += 1 + Random(5)) sel.keys.push_back(k);
		}
		switch (Random(12))
		{
		case 0: case 1: case 2: ok = EdKeySet(p, sel, t, Pose(arg[0], arg[1], arg[2], arg[3]), RandomFloat(5, 170), (uint32_t)Random(16)); break;
		case 3: ok = Random(4) == 0 && EdKeysDelete(p, sel); break;
		case 4: ok = EdKeysNudge(p, sel, (int64_t)(arg[0] * 300000)); break;
		case 5: ok = EdKeyMove(p, sel, arg); break;
		case 6: ok = EdKeyField(p, sel, Random(eFieldCount + 1), arg[0]); break;
		case 7: case 8: ok = EdPathTool(p, sel, Random(eToolCount + 1), arg); break;
		case 9: ok = EdKeysCopy(p, sel, clip); break;
		case 10: ok = EdKeysPaste(p, sel, clip, t); break;
		case 11: if (!p.shots.empty() && Random(4) == 0) { SCamShot& s = p.shots[(size_t)Random((int)p.shots.size())]; if (!s.path.key.empty() && s.t_in + kSecond < s.t_out) { s.kind = Random(5) ? eShotPath : s.kind; s.t_in += kSecond / 2; ok = true; } } break;
		}
		done += ok;
		const char* why;
		if (!EdProjectValid(p, &why)) { printf("  round %d: %s\n", round, why); CHECK(false); return; }
		if (!before.empty() && !ok) CHECK(Text(p) == before);
		if (p.shots.size() > 12) p.shots.erase(p.shots.begin(), p.shots.begin() + 6);
	}
	printf("  %d of 8000 edits did something\n", done);
	CHECK(done > 2500);
}

// P26c: Delete preset takes one block out and leaves the others as they were; the five names of the game are known.
static void test_preset_delete()
{
	std::string file;
	SEdRenderParams r, got;
	EdPresetBuiltIn(0, r);
	const char* const mine[3] = { "a", "my_4k", "z-last" };
	for (int i = 0; i < 3; ++i) { r.qp = 20 + i; CHECK(EdPresetWrite(r, mine[i], file)); }
	char names[8][32];
	std::string t = file;
	CHECK(EdPresetDelete("my_4k", t) && EdPresetNames(t.data(), t.size(), names, 8) == 2 && !strcmp(names[0], "a") && !strcmp(names[1], "z-last"));
	CHECK(EdPresetParse(t.data(), t.size(), "z-last", got) && got.qp == 22 && EdPresetParse(t.data(), t.size(), "a", got) && got.qp == 20);
	CHECK(!EdPresetParse(t.data(), t.size(), "my_4k", got));
	const std::string kept = t;
	CHECK(!EdPresetDelete("my_4k", t) && !EdPresetDelete("", t) && !EdPresetDelete(0, t) && t == kept);
	CHECK(EdPresetDelete("a", t) && EdPresetDelete("z-last", t) && EdPresetNames(t.data(), t.size(), names, 8) == 0);
	CHECK(EdPresetWrite(r, "again", t) && EdPresetNames(t.data(), t.size(), names, 8) == 1);    // a file without presets takes new ones
	std::string other = "[section]\nx = 1\n", empty;
	CHECK(!EdPresetDelete("x", other) && other == "[section]\nx = 1\n" && !EdPresetDelete("x", empty) && empty.empty());
	for (int i = 0; i < 5; ++i) CHECK(EdPresetIsBuiltIn(EdPresetBuiltIn(i, r)));
	CHECK(!EdPresetIsBuiltIn("my_4k") && !EdPresetIsBuiltIn("") && !EdPresetIsBuiltIn(0) && !EdPresetIsBuiltIn("1080P60"));
}

// P26c, extra K.4: where a render draws the timer, the speedometer and the position. Written only when moved, read
// back exactly, strict like every other line; a project from before has none and reads as scale 1.
// Names of shots, ranges and bookmarks keep what was typed; the file has one form for each (H.8).
static void test_free_names()
{
	SEdProject p = FullProject();
	EdNameText("  \xCF\xF0\xEE \x01Run, 50% \x7F ", p.ranges[0].name);
	CHECK(!strcmp(p.ranges[0].name, "\xCF\xF0\xEE Run, 50%"));
	EdNameText("a b", p.bookmarks[0].name);
	snprintf(p.shots[0].name, sizeof(p.shots[0].name), "Shot #1");
	const std::string text = Text(p);
	CHECK(text.find(" name=%cf%f0%ee%20%52un%2c%2050%25 ") != std::string::npos && text.find(" name=a%20b\n") != std::string::npos);
	SEdProject q;
	SCamFileError e = {};
	CHECK(EdProjectParse(text.data(), text.size(), q, e) && !strcmp(q.ranges[0].name, p.ranges[0].name) && !strcmp(q.bookmarks[0].name, "a b") && !strcmp(q.shots[0].name, "Shot #1"));
	const char* const bad[] = { "a%2", "a%", "%2g", "%61", "%0a", "%00", "a b", "A", "%20a", "a%20", "%2C" };
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
	{
		std::string t = text;
		t.replace(t.find("a%20b"), 5, bad[i]);
		CHECK(!EdProjectParse(t.data(), t.size(), q, e));
	}
	char name[kEdNameSize];
	EdNameText(std::string(100, 'x').c_str(), name);
	CHECK(strlen(name) == 48);
}

static void test_hud_transforms()
{
	SEdProject p = FullProject();
	CHECK(Text(p).find("hudxf") == std::string::npos);
	p.hud_xf[eHudXfTimer].scale = 2.5f; p.hud_xf[eHudXfTimer].x = -300; p.hud_xf[eHudXfTimer].y = 40.5f;
	p.hud_xf[eHudXfPosition].y = -12;                           // scale 0: as 1
	const std::string text = Text(p);
	CHECK(text.find("hudxf group=timer scale=2.5 x=-300 y=40.5\n") != std::string::npos);
	CHECK(text.find("hudxf group=position scale=1 x=0 y=-12\n") != std::string::npos && text.find("group=speedometer") == std::string::npos);
	SEdProject q;
	SCamFileError e = {};
	CHECK(EdProjectParse(text.data(), text.size(), q, e));
	CHECK(q.hud_xf[0].scale == 2.5f && q.hud_xf[0].x == -300 && q.hud_xf[0].y == 40.5f && q.hud_xf[1].scale == 0 && q.hud_xf[2].scale == 1 && q.hud_xf[2].y == -12);
	CHECK(Text(q) == text);
	// Limits: scale 0.25 to 4 (or 0), moves within one picture.
	SEdProject bad = p;
	const float scales[4] = { 0.2f, 4.5f, -1, 1e30f };
	for (int i = 0; i < 4; ++i) { bad.hud_xf[1].scale = scales[i]; CHECK(!EdProjectValid(bad)); }
	bad = p; bad.hud_xf[1].x = 1921; CHECK(!EdProjectValid(bad));
	bad = p; bad.hud_xf[2].y = -1081; CHECK(!EdProjectValid(bad));
	bad = p; bad.hud_xf[0].scale = 0.25f; bad.hud_xf[0].x = 1920; bad.hud_xf[0].y = 1080; CHECK(EdProjectValid(bad));
	Refused(text, "group=timer", "group=minimap", 0);
	Refused(text, "group=position", "group=timer", 0);         // a group twice
	Refused(text, "scale=2.5", "scale=5", 0);
	Refused(text, " y=40.5", "", 0);
	Refused(text, "x=-300", "x=-300 z=1", 0);
	Refused(text, "y=-12", "y=-1200", 0);
}

// A take whose demo time is paced (PLAN 2026-12-18, R6): the identity to 10 s, then 3 s of file time in 1 s of demo time,
// then 2 s of file time from 50 s on in 4 s of demo time. Demo time of a file time rounds down; file time of a demo time
// is the latest file time that is not later in demo time (as srm_demo/dev/SrmPaceMap).
class CPacedModel : public CFakeModel
{
public:
	int64_t DemoOfFile(int64_t f) const override
	{
		if (f < 0) return f;
		if (f <= 10 * kSecond) return f;
		if (f <= 13 * kSecond) return 10 * kSecond + (f - 10 * kSecond) / 3;
		if (f <= 50 * kSecond) return f - 2 * kSecond;
		if (f <= 52 * kSecond) return 48 * kSecond + (f - 50 * kSecond) * 2;
		return f;
	}
	int64_t FileOfDemo(int64_t d) const override
	{
		if (d < 0) return d;
		int64_t lo = 0, hi = 100000 * kSecond;                   // the largest f with DemoOfFile(f) <= d
		while (lo < hi) { const int64_t mid = lo + (hi - lo + 1) / 2; if (DemoOfFile(mid) <= d) lo = mid; else hi = mid - 1; }
		return lo;
	}
};

static bool Ascending(const SEdProject& p)
{
	for (size_t i = 0; i < p.shots.size(); ++i)
		for (size_t k = 1; k < p.shots[i].path.key.size(); ++k) if (p.shots[i].path.key[k].t_us <= p.shots[i].path.key[k - 1].t_us) return false;
	for (size_t i = 1; i < p.speed.size(); ++i) if (p.speed[i].t_us <= p.speed[i - 1].t_us) return false;
	return true;
}

static void test_project_times()
{
	// The identity changes nothing.
	SEdProject p = FullProject();
	const std::string text = Text(p);
	CFakeModel same;
	EdProjectToDemo(p, same);
	CHECK(Text(p) == text);
	EdProjectToFile(p, same);
	CHECK(Text(p) == text);

	// A path over the paced stretches: keys 1 us apart in the squeezed part, one in each part around it.
	SEdSelection sel;
	SCamShot s = {};
	strcpy_s(s.name, "paced");
	s.kind = eShotPath; s.view = EdThirdView(); s.path = CamDefaultPath();
	s.t_in = 9 * kSecond; s.t_out = 60 * kSecond; s.t_first = 9 * kSecond;
	const int64_t at[] = { 9 * kSecond, 10 * kSecond, 10 * kSecond + 1, 10 * kSecond + 2, 11 * kSecond, 40 * kSecond, 51 * kSecond, 55 * kSecond };
	for (int i = 0; i < 8; ++i) { SCamKey k = CamDefaultKey(); k.t_us = at[i] - s.t_first; k.pos[0] = (float)i; s.path.key.push_back(k); }
	p.shots.push_back(s);
	const SSpeedKey squeezed[] = { { 10 * kSecond + 3, 1 }, { 10 * kSecond + 4, 2 } };
	p.speed.insert(p.speed.begin() + 2, squeezed, squeezed + 2);  // the speed keys at 1 s, 7 s, 14 s around them
	SEdRange r = { "r2", 10 * kSecond + 6, 10 * kSecond + 7, "1080p60", eViewFirst }; p.ranges.push_back(r);
	SEdBookmark b = { "late", 51 * kSecond }; p.bookmarks.push_back(b);
	CHECK(EdProjectValid(p));
	const SEdProject file = p;

	CPacedModel w;
	SEdProject demo = file;
	EdProjectToDemo(demo, w);
	CHECK(EdProjectValid(demo) && Ascending(demo));
	const SCamShot& d = demo.shots.back();
	CHECK(d.t_first == 9 * kSecond && d.t_in == 9 * kSecond && d.t_out == 60 * kSecond);
	const int64_t want[] = { 9 * kSecond, 10 * kSecond, 10 * kSecond + 1, 10 * kSecond + 2, 10 * kSecond + kSecond / 3, 38 * kSecond, 50 * kSecond, 55 * kSecond };
	for (int i = 0; i < 8; ++i) CHECK(d.t_first + d.path.key[i].t_us == want[i]);
	CHECK(demo.speed[2].t_us == 10 * kSecond + 1 && demo.speed[3].t_us == 10 * kSecond + 2 && demo.speed[4].t_us == 12 * kSecond + 1);
	CHECK(demo.ranges[1].t_in == 10 * kSecond + 2 && demo.ranges[1].t_out == 10 * kSecond + 3);   // in and out met: out stays behind
	CHECK(demo.ranges[0].t_in == 10 * kSecond + 2 * kSecond / 3 && demo.ranges[0].t_out == 12 * kSecond);
	CHECK(demo.bookmarks[2].t_us == 50 * kSecond && demo.bookmarks[0].t_us == 5 * kSecond && demo.bookmarks[1].t_us == 1);
	// The freeze shot holds film time: its first key time and its keys stay; its in and out are demo time.
	for (size_t i = 0; i < file.shots.size(); ++i)
		if (file.shots[i].kind == eShotFreeze)
		{
			CHECK(demo.shots[i].t_first == 12345 && demo.shots[i].path.key.size() == file.shots[i].path.key.size());
			for (size_t k = 0; k < file.shots[i].path.key.size(); ++k) CHECK(demo.shots[i].path.key[k].t_us == file.shots[i].path.key[k].t_us);
			CHECK(demo.shots[i].t_in == w.DemoOfFile(file.shots[i].t_in) && demo.shots[i].t_out == w.DemoOfFile(file.shots[i].t_out));
		}

	// Written back and read again: one round settles it, the second changes nothing, the file text reads the same.
	SEdProject back = demo;
	EdProjectToFile(back, w);
	CHECK(EdProjectValid(back) && Ascending(back));
	SEdProject demo2 = back, back2;
	EdProjectToDemo(demo2, w);
	CHECK(Same(demo2, demo));
	back2 = demo2;
	EdProjectToFile(back2, w);
	CHECK(Same(back2, back));
	SEdProject read = EdProjectDefault();
	SCamFileError e = {};
	const std::string saved = Text(back);
	CHECK(EdProjectParse(saved.data(), saved.size(), read, e));
	EdProjectToDemo(read, w);
	CHECK(Same(read, demo));
	// A shot on the clipboard holds file time too; pasted at its own place it comes back as it was.
	SEdSelection one; one.kind = eSelShot; one.shot = (int)demo.shots.size() - 1;
	std::string clip;
	CHECK(EdKeysCopy(demo, one, clip, &w) && clip.find(" in=9000000 out=60000000 first=9000000 ") != std::string::npos);
	SEdProject pasted = demo;
	CHECK(EdKeysPaste(pasted, one, clip, d.t_in, &w) && pasted.shots.size() == demo.shots.size() + 1);
	const SCamShot& q = pasted.shots.back();
	CHECK(q.t_in == d.t_in && q.t_out == d.t_out && q.t_first == d.t_first && q.path.key.size() == d.path.key.size());
	for (size_t k = 0; k < q.path.key.size() && k < d.path.key.size(); ++k) CHECK(q.path.key[k].t_us == d.path.key[k].t_us);
	// Where the map is one to one, the file time comes back exactly.
	CHECK(back.shots.back().t_first + back.shots.back().path.key[7].t_us == 55 * kSecond && back.bookmarks[2].t_us == 51 * kSecond && back.ranges[0].t_out == 14 * kSecond);
}

static void run(const char* name, void (*test)())
{
	const int before = g_fail;
	test();
	printf("%s: %s\n", g_fail == before ? "ok" : "FAIL", name);
}

static void test_effectors()
{
	using namespace srmd;
	SEdProject p = EdProjectDefault(), q;
	const std::string old = Text(p);
	SCamFileError e;
	CHECK(EdProjectParse(old.data(), old.size(), q, e));
	for (int i = 0; i < FxCount; ++i)
	{
		CHECK(q.effectors.v[i] == FxInfo(i).initial);
		p.effectors.v[i] = FxInfo(i).high;
	}
	CHECK(FxOrderValid(q.effectors) && FxOrderDefault(q.effectors));
	CHECK(q.effectors.v[giBlend] == 0 && old.find("effect giBlend ") == std::string::npos);
	CHECK(giBlend+1 == giFilter && !*FxInfo(giBlend).items);
	CHECK(q.effectors.v[reflBlend] == 0 && old.find("effect reflBlend ") == std::string::npos);
	CHECK(reflBlend+1 == reflFilter && FxInfo(reflBlend).group == FxReflection && !*FxInfo(reflBlend).items);
	for (int level : {1,2,3,4,12,13,24,32})
	{
		const std::string text = old.substr(0, old.size() - 4) + "effect giBlend " + std::to_string(level) + "\nend\n";
		CHECK(EdProjectParse(text.data(), text.size(), q, e));
		CHECK(q.effectors.v[giBlend] == level && q.effectors.v[giFilter] == FxInfo(giFilter).initial);
		CHECK(q.effectors.v[reflBlend] == 0);
		const std::string both = text.substr(0, text.size() - 4) + "effect reflBlend " + std::to_string(32-level) + "\nend\n";
		CHECK(EdProjectParse(both.data(), both.size(), q, e));
		CHECK(q.effectors.v[reflBlend] == 32-level && q.effectors.v[giBlend] == level);
	}
	CHECK(old.find("effect_order") == std::string::npos);
	const SEffectors zero = {};
	CHECK(!FxOrderValid(zero) && FxOrderDefault(zero));
	for (int i = 0; i < FxLayerCount; ++i) CHECK(FxLayerAt(zero, i) == i);
	std::swap(p.effectors.order[0], p.effectors.order[4]);
	const std::string saved = Text(p);
	CHECK(saved.find("effect giBlend 32\n") != std::string::npos);
	CHECK(saved.find("effect reflBlend 32\n") != std::string::npos);
	CHECK(saved.find("effect_order curves reflection ao hdr gi\n") != std::string::npos);
	CHECK(EdProjectParse(saved.data(), saved.size(), q, e));
	CHECK(Same(p, q));
	CHECK(FxOrderValid(q.effectors) && !FxOrderDefault(q.effectors));
	for (int i = 0; i < FxLayerCount; ++i) CHECK(FxLayerAt(q.effectors, i) == p.effectors.order[i]);
	for (int i = 0; i < FxCount; ++i) CHECK(q.effectors.v[i] == p.effectors.v[i]);
	SEdProject invalidOrder = p;
	invalidOrder.effectors.order[0] = invalidOrder.effectors.order[1];
	std::string unused;
	CHECK(!EdProjectWrite(invalidOrder, unused));
	invalidOrder.effectors.order[0] = FxLayerCount;
	CHECK(!EdProjectWrite(invalidOrder, unused));
	const char* invalid[] = { "effect giOn 0.5\n", "effect aoRadius 11\n", "effect hdrIn nan\n", "effect missing 1\n",
		"effect giOn 1\neffect giOn 0\n", "effect rayScale 7\n", "effect rayScale 5.5\n",
		"effect giBlend -1\n", "effect giBlend 1.5\n", "effect giBlend 33\n",
		"effect reflBlend -1\n", "effect reflBlend 1.5\n", "effect reflBlend 33\n",
		"effect_order gi gi ao hdr curves\n", "effect_order gi reflection ao hdr\n",
		"effect_order gi reflection ao hdr missing\n", "effect_order gi reflection ao hdr curves gi\n",
		"effect_order gi reflection ao hdr curves\neffect_order curves hdr ao reflection gi\n" };
	for (const char* extra : invalid)
	{
		std::string bad = old.substr(0, old.size() - 4) + extra + "end\n";
		CHECK(!EdProjectParse(bad.data(), bad.size(), q, e));
		CHECK(Same(p, q));
	}
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	run("test_effectors", test_effectors);
	run("project_round_trip", test_project_round_trip);
	run("damaged_projects", test_damaged_projects);
	run("key_limit", test_key_limit);
	run("writer_refuses", test_writer_refuses);
	run("render_params", test_render_params);
	run("preset_file", test_preset_file);
	run("undo", test_undo);
	run("set_keys", test_set_keys);
	run("nudge_and_delete", test_nudge_and_delete);
	run("fields_and_tools", test_fields_and_tools);
	run("clipboard", test_clipboard);
	run("paste_turns", test_paste_turns);
	run("insert_and_anchor", test_insert_and_anchor);
	run("random_edits", test_random_edits);
	run("preset_delete", test_preset_delete);
	run("free_names", test_free_names);
	run("hud_transforms", test_hud_transforms);
	run("project_times", test_project_times);
	if (g_fail) { printf("FAILED: %d checks\n", g_fail); return 1; }
	printf("all ok\n");
	return 0;
}
