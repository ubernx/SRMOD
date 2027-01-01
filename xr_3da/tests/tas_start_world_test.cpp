// Unit tests of the start world keys (plan 2026-12-03-tas-loot-live-vs-true, W1, E2): core/TasEdStartWorld.h.
//
//   cmd //c "xr_3da\\tests\\build_test.bat tas_start_world_test" && intermediate/tas_tests_bin/tas_start_world_test.exe

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <string>
#include <vector>
#include "core/TasEdStartWorld.h"
#include "TASStartCheck.h"     // xr_3da/TASStartCheck.h: the true run's start check (W2, W3)

using namespace tased;

static int g_fail = 0;
static int g_test_fail = 0;

static void check(bool ok, const char* what, int line)
{
	if (ok) return;
	printf("  FAIL line %d: %s\n", line, what);
	++g_test_fail;
}
#define CHECK(cond) check((cond), #cond, __LINE__)

static void run(const char* name, void (*test)())
{
	g_test_fail = 0;
	test();
	printf("%s: %s\n", g_test_fail ? "FAIL" : "ok", name);
	g_fail += g_test_fail;
}

// The bytes CSE_PHSkeleton::STATE_Write writes (xrServer_Objects.cpp): startup_animation as a zero-terminated string, the
// flags byte, source_id (u16), then the saved bones when flSavedData (bit 2) is set. Built by hand here.
static std::vector<unsigned char> state_bytes(const char* anim, unsigned char flags, unsigned short source, const std::vector<unsigned char>& bones)
{
	std::vector<unsigned char> b(anim, anim + strlen(anim) + 1);
	b.push_back(flags);
	b.push_back((unsigned char)(source & 0xFF));
	b.push_back((unsigned char)(source >> 8));
	if (flags & kStartPoseSavedData) b.insert(b.end(), bones.begin(), bones.end());
	return b;
}

static void fnv_known_values()
{
	CHECK(StartFnv(0, 0) == 2166136261u);
	const unsigned char a[] = { 'a' };
	CHECK(StartFnv(a, 1) == 0xE40C292Cu);                    // FNV-1a("a")
	const char* foobar = "foobar";
	CHECK(StartFnv((const unsigned char*)foobar, 6) == 0xBF9CF968u);   // FNV-1a("foobar")
	// Continuing a hash equals hashing the joined bytes.
	CHECK(StartFnv((const unsigned char*)foobar + 3, 3, StartFnv((const unsigned char*)foobar, 3)) == 0xBF9CF968u);
}

// P: FNV-1a of every STATE byte after the packet header; no P without flSavedData; any changed byte of the saved bones
// changes P; the startup animation and source id are part of it.
static void pose_hash_bytes()
{
	std::vector<unsigned char> bones;
	for (int i = 0; i < 40; ++i) bones.push_back((unsigned char)(i * 7 + 3));
	const std::vector<unsigned char> s = state_bytes("", kStartPoseSavedData, 0xFFFF, bones);
	unsigned p = 0;
	CHECK(StartPoseHash(&s[0], s.size(), p));
	CHECK(p == StartFnv(&s[0], s.size()));
	unsigned again = 0;
	CHECK(StartPoseHash(&s[0], s.size(), again) && again == p);
	// No saved bones: no P ('-').
	const std::vector<unsigned char> none = state_bytes("", 0, 0xFFFF, bones);
	unsigned q = 0x1234;
	CHECK(!StartPoseHash(&none[0], none.size(), q));
	const std::vector<unsigned char> active = state_bytes("idle", 1 /* flActive */, 7, bones);
	CHECK(!StartPoseHash(&active[0], active.size(), q));
	// A quantised bone byte moved by one step: another P.
	std::vector<unsigned char> moved_bones = bones;
	moved_bones[20] ^= 1;
	const std::vector<unsigned char> moved = state_bytes("", kStartPoseSavedData, 0xFFFF, moved_bones);
	unsigned pm = 0;
	CHECK(StartPoseHash(&moved[0], moved.size(), pm) && pm != p);
	// The animation name and the source id are part of the bytes.
	const std::vector<unsigned char> anim = state_bytes("death_1", kStartPoseSavedData, 0xFFFF, bones);
	unsigned pa = 0;
	CHECK(StartPoseHash(&anim[0], anim.size(), pa) && pa != p);
	const std::vector<unsigned char> src = state_bytes("", kStartPoseSavedData, 3, bones);
	unsigned ps = 0;
	CHECK(StartPoseHash(&src[0], src.size(), ps) && ps != p);
	// Too short to hold the flags.
	const unsigned char shorty[] = { 'a', 'b' };
	CHECK(!StartPoseHash(shorty, sizeof(shorty), q));
	CHECK(!StartPoseHash(0, 0, q));
}

static void hex_values()
{
	CHECK(StartHex(true, 0x0000ABCDu) == "0000ABCD");
	CHECK(StartHex(false, 0x1u) == "-");
	bool has = true; unsigned v = 1;
	CHECK(StartParseHex("-", has, v) && !has);
	CHECK(StartParseHex("7abfc7d5", has, v) && has && v == 0x7ABFC7D5u);
	CHECK(!StartParseHex("7ABFC7D", has, v));
	CHECK(!StartParseHex("7ABFC7DG", has, v));
	CHECK(!StartParseHex("", has, v));
}

static void key_names()
{
	CHECK(IsStartWorldKey("start_world"));
	CHECK(IsStartWorldKey("START_ACTOR"));
	CHECK(IsStartWorldKey("start_env"));
	CHECK(IsStartWorldKey("start_obj_0"));
	CHECK(IsStartWorldKey("start_obj_17"));
	CHECK(!IsStartWorldKey("start_obj_"));
	CHECK(!IsStartWorldKey("start_obj_x"));
	CHECK(!IsStartWorldKey("start_hash"));
	CHECK(!IsStartWorldKey("start_zone"));
	CHECK(!IsStartWorldKey("verified_env"));
	CHECK(StartObjKey(0) == "start_obj_0" && StartObjKey(12) == "start_obj_12");
	CHECK(StartNameListable("rad_stalker_dead"));
	CHECK(!StartNameListable(""));
	CHECK(!StartNameListable("-"));
	CHECK(!StartNameListable("a b"));
	CHECK(!StartNameListable("a=b"));
}

static void start_world_header()
{
	SStartWorldHeader h = { kStartWorldVersion, 0xC381A96Au, 0x00000001u, 4, 2 };
	CHECK(FormatStartWorld(h) == "1 C381A96A 00000001 4 2");
	SStartWorldHeader r;
	CHECK(ParseStartWorld("1 C381A96A 00000001 4 2", r) && r.version == 1 && r.save_hash == 0xC381A96Au && r.token_hash == 1 && r.count == 4 && r.skipped == 2);
	CHECK(ParseStartWorld("1 C381A96A 00000001 4", r) && r.count == 4 && r.skipped == 0);   // the plan's four fields
	CHECK(!ParseStartWorld("2 C381A96A 00000001 4 2", r));     // another version
	CHECK(!ParseStartWorld("1 - 00000001 4 2", r));
	CHECK(!ParseStartWorld("1 C381A96A 00000001 x 2", r));
	CHECK(!ParseStartWorld("1 C381A96A 00000001 -4 2", r));
	CHECK(!ParseStartWorld("1 C381A96A 00000001 4 2 9", r));
	CHECK(!ParseStartWorld("", r));
}

static void start_obj_values()
{
	SStartObj o = { "rad_stalker_dead", true, 0x7ABFC7D5u, false, 0 };
	CHECK(FormatStartObj(o) == "rad_stalker_dead 7ABFC7D5 -");
	SStartObj r;
	CHECK(ParseStartObj("rad_stalker_dead 7ABFC7D5 -", r) && r.name == "rad_stalker_dead" && r.has_pose && r.pose == 0x7ABFC7D5u && !r.has_shell);
	CHECK(ParseStartObj("door - 98AB9B57", r) && !r.has_pose && r.has_shell && r.shell == 0x98AB9B57u);
	CHECK(!ParseStartObj("door 98AB9B57", r));
	CHECK(!ParseStartObj("- 98AB9B57 -", r));
	CHECK(!ParseStartObj("door xyz -", r));
}

static void start_actor_values()
{
	SStartActor a = { 31.25f, 9, 0x01020304u, 1.0f };
	CHECK(FormatStartActor(a) == "31.2500 9 01020304 1.0000");
	SStartActor r;
	CHECK(ParseStartActor("31.2500 9 01020304 1.0000", r) && r.items == 9 && r.inv_hash == 0x01020304u);
	CHECK(StartActorDifference(r, a).empty());
	CHECK(!ParseStartActor("31.25 9 01020304", r));
	CHECK(!ParseStartActor("31.25 -9 01020304 1", r));
	// W2's compare: weight and power to 1e-3, items and the inventory hash exactly.
	SStartActor b = a;
	b.weight += 0.0009f;
	CHECK(StartActorDifference(b, a).empty());
	b.weight = a.weight + 0.002f;
	CHECK(StartActorDifference(b, a).compare(0, 7, "weight ") == 0);
	b = a; b.power = 0.83f;
	CHECK(StartActorDifference(b, a) == "power 0.83, editor 1.00");
	b = a; b.items = 10;
	CHECK(StartActorDifference(b, a) == "items 10, editor 9");
	b = a; b.inv_hash = 5;
	CHECK(StartActorDifference(b, a) == "inventory 00000005, editor 01020304");
}

static void start_env_values()
{
	const std::vector<std::string>& names = StartEnvNames();
	CHECK(names.size() == 20 && names[0] == "tas_strafebot" && names[16] == "ui_aspect" && names[17] == "tas_stamina_art_regen_true"
		&& names[18] == "tas_grenade_stable" && names.back() == "tas_ghost_bullets");
	std::vector<std::pair<std::string, std::string> > v;
	v.push_back(std::make_pair(std::string("tas_radar_exo_loot"), std::string("on")));
	v.push_back(std::make_pair(std::string("g_game_difficulty"), std::string(" gd master ")));
	v.push_back(std::make_pair(std::string("not_a_listed_name"), std::string("1")));
	const std::string env = FormatStartEnv(v);
	CHECK(env.compare(0, 16, "tas_strafebot=- ") == 0);
	CHECK(env.find(" tas_radar_exo_loot=on ") != std::string::npos);
	CHECK(env.find(" g_game_difficulty=gd_master ") != std::string::npos);
	CHECK(env.find("not_a_listed_name") == std::string::npos);
	CHECK(env.substr(env.size() - 82) == " ui_aspect=- tas_stamina_art_regen_true=- tas_grenade_stable=- tas_ghost_bullets=-");
	std::vector<std::string> fields;
	StartSplit(env, fields);
	CHECK(fields.size() == names.size());
	CHECK(StartEnvValue("") == "-" && StartEnvValue("a b=c") == "a_b_c");
	// The difference names the first differing value, this run's first.
	std::vector<std::pair<std::string, std::string> > w = v;
	w[0].second = "off";
	CHECK(StartEnvDifference(FormatStartEnv(w), env) == "tas_radar_exo_loot off, editor on");
	CHECK(StartEnvDifference(env, env).empty());
	CHECK(StartEnvDifference("a=1 b=2", "a=1") == "b 2, editor -");
	// tas_stamina_art_regen_true came after projects stored start_env: missing or '-' reads off, on differs.
	CHECK(StartEnvMissingValue("tas_stamina_art_regen_true") == "off" && StartEnvMissingValue("tas_lockstep") == "-");
	CHECK(StartEnvDifference("a=1 tas_stamina_art_regen_true=off", "a=1").empty());
	CHECK(StartEnvDifference("a=1", "a=1 tas_stamina_art_regen_true=off").empty());
	CHECK(StartEnvDifference("a=1 tas_stamina_art_regen_true=off", "a=1 tas_stamina_art_regen_true=-").empty());
	CHECK(StartEnvDifference("a=1 tas_stamina_art_regen_true=on", "a=1") == "tas_stamina_art_regen_true on, editor off");
	CHECK(StartEnvDifference("a=1", "a=1 tas_stamina_art_regen_true=on") == "tas_stamina_art_regen_true off, editor on");
	std::vector<std::pair<std::string, std::string> > on = v;
	on.push_back(std::make_pair(std::string("tas_stamina_art_regen_true"), std::string("off")));
	CHECK(StartEnvDifference(FormatStartEnv(on), env).empty());       // an old stored text against this run, the switch off
	on.back().second = "on";
	CHECK(StartEnvDifference(FormatStartEnv(on), env) == "tas_stamina_art_regen_true on, editor off");
	// tas_grenade_stable (design 2026-12-09-tas-grenade-stable, S11) likewise: missing or '-' reads off, on differs.
	CHECK(StartEnvMissingValue("tas_grenade_stable") == "off");
	CHECK(StartEnvDifference("a=1 tas_grenade_stable=off", "a=1").empty());
	CHECK(StartEnvDifference("a=1", "a=1 tas_grenade_stable=off").empty());
	CHECK(StartEnvDifference("a=1 tas_grenade_stable=off", "a=1 tas_grenade_stable=-").empty());
	CHECK(StartEnvDifference("a=1 tas_grenade_stable=on", "a=1") == "tas_grenade_stable on, editor off");
	CHECK(StartEnvDifference("a=1", "a=1 tas_grenade_stable=on") == "tas_grenade_stable off, editor on");
	std::vector<std::pair<std::string, std::string> > st = v;
	st.push_back(std::make_pair(std::string("tas_grenade_stable"), std::string("off")));
	CHECK(StartEnvDifference(FormatStartEnv(st), env).empty());       // an old stored text against this run, the switch off
	st.back().second = "on";
	CHECK(StartEnvDifference(FormatStartEnv(st), env) == "tas_grenade_stable on, editor off");
	CHECK(StartEnvDifference(env, FormatStartEnv(st)) == "tas_grenade_stable off, editor on");
	// tas_ghost_bullets (design 2026-12-10-tas-ghost-bullets, D6) likewise, after tas_grenade_stable.
	CHECK(StartEnvMissingValue("tas_ghost_bullets") == "off");
	CHECK(StartEnvDifference("a=1 tas_ghost_bullets=off", "a=1").empty());
	CHECK(StartEnvDifference("a=1", "a=1 tas_ghost_bullets=off").empty());
	CHECK(StartEnvDifference("a=1 tas_ghost_bullets=off", "a=1 tas_ghost_bullets=-").empty());
	CHECK(StartEnvDifference("a=1 tas_ghost_bullets=on", "a=1") == "tas_ghost_bullets on, editor off");
	CHECK(StartEnvDifference("a=1", "a=1 tas_ghost_bullets=on") == "tas_ghost_bullets off, editor on");
	std::vector<std::pair<std::string, std::string> > gb = v;
	gb.push_back(std::make_pair(std::string("tas_ghost_bullets"), std::string("off")));
	CHECK(StartEnvDifference(FormatStartEnv(gb), env).empty());       // an old stored text against this run, the switch off
	gb.back().second = "on";
	CHECK(FormatStartEnv(gb).find(" tas_grenade_stable=- tas_ghost_bullets=on") != std::string::npos);
	CHECK(StartEnvDifference(FormatStartEnv(gb), env) == "tas_ghost_bullets on, editor off");
	CHECK(StartEnvDifference(env, FormatStartEnv(gb)) == "tas_ghost_bullets off, editor on");
}

static void list_objects()
{
	std::vector<SStartCaptured> c;
	SStartCaptured corpse = { "rad_stalker_dead", false, false, true, 0x11u, true, 0x22u };
	SStartCaptured item = { "wpn_ak74_10901", true, false, false, 0, true, 0x33u };
	SStartCaptured twin_a = { "box", false, true, false, 0, true, 0x44u };
	SStartCaptured twin_b = { "box", false, true, false, 0, true, 0x55u };
	SStartCaptured door = { "rad_door", false, false, false, 0, true, 0x66u };
	SStartCaptured other = { "far_object", false, false, true, 0x77u, false, 0 };
	c.push_back(corpse); c.push_back(item); c.push_back(twin_a); c.push_back(twin_b); c.push_back(door); c.push_back(other);
	std::vector<std::string> used;
	used.push_back("rad_door"); used.push_back("rad_stalker_dead"); used.push_back("wpn_ak74_10901");
	used.push_back("box"); used.push_back("offline_one"); used.push_back("rad_door");
	std::vector<SStartObj> out;
	unsigned skipped = 99;
	StartListObjects(c, used, out, skipped);
	// In the capture's order; the runtime item, the duplicate name and the name not captured are skipped; a name used
	// twice counts once; an object never used is not listed.
	CHECK(out.size() == 2);
	CHECK(out.size() == 2 && out[0].name == "rad_stalker_dead" && out[0].pose == 0x11u && out[1].name == "rad_door" && !out[1].has_pose && out[1].shell == 0x66u);
	CHECK(skipped == 3);
	StartListObjects(c, std::vector<std::string>(), out, skipped);
	CHECK(out.empty() && skipped == 0);
}

// E2: which part of a stored verification is not the current prediction's.
static void stored_verification()
{
	SStoredVerifyCheck c;
	c.stored_hash = "1884E390"; c.hash = "1884e390";
	c.stored_env = "1 1 0.02 0.01"; c.env = "1 1 0.02 0.01";
	c.stored_start_env = ""; c.start_env = "tas_radar_exo_loot=on";
	c.stored_save = "C381A96A"; c.save = "c381a96a";
	c.tokens_match = true;
	CHECK(StoredVerificationDiffers(c).empty());               // no start_env stored: not compared (older files)
	c.stored_start_env = "tas_radar_exo_loot=on";
	CHECK(StoredVerificationDiffers(c).empty());
	c.stored_start_env = "tas_radar_exo_loot=off";
	CHECK(StoredVerificationDiffers(c) == "the start environment (tas_radar_exo_loot on, editor off)");
	// A stored text from before tas_stamina_art_regen_true holds against a run with it off, not with it on.
	c.start_env = "tas_radar_exo_loot=on tas_stamina_art_regen_true=off";
	c.stored_start_env = "tas_radar_exo_loot=on";
	CHECK(StoredVerificationDiffers(c).empty());
	c.start_env = "tas_radar_exo_loot=on tas_stamina_art_regen_true=on";
	CHECK(StoredVerificationDiffers(c) == "the start environment (tas_stamina_art_regen_true on, editor off)");
	// A stored text from before tas_grenade_stable holds against a run with it off, not with it on.
	c.start_env = "tas_radar_exo_loot=on tas_grenade_stable=off";
	CHECK(StoredVerificationDiffers(c).empty());
	c.start_env = "tas_radar_exo_loot=on tas_grenade_stable=on";
	CHECK(StoredVerificationDiffers(c) == "the start environment (tas_grenade_stable on, editor off)");
	c.start_env = "tas_radar_exo_loot=on";
	c.stored_start_env = "tas_radar_exo_loot=on tas_grenade_stable=on";
	CHECK(StoredVerificationDiffers(c) == "the start environment (tas_grenade_stable off, editor on)");
	// tas_ghost_bullets likewise (design 2026-12-10-tas-ghost-bullets, D6).
	c.stored_start_env = "tas_radar_exo_loot=on";
	c.start_env = "tas_radar_exo_loot=on tas_ghost_bullets=off";
	CHECK(StoredVerificationDiffers(c).empty());
	c.start_env = "tas_radar_exo_loot=on tas_ghost_bullets=on";
	CHECK(StoredVerificationDiffers(c) == "the start environment (tas_ghost_bullets on, editor off)");
	c.start_env = "tas_radar_exo_loot=on";
	c.stored_start_env = "tas_radar_exo_loot=on tas_ghost_bullets=on";
	CHECK(StoredVerificationDiffers(c) == "the start environment (tas_ghost_bullets off, editor on)");
	c.stored_start_env = "tas_radar_exo_loot=on";
	c.start_env = "tas_radar_exo_loot=on";
	c.stored_start_env = "";
	c.hash = "DC35C5E3";
	CHECK(StoredVerificationDiffers(c) == "the path");
	c.env = "1 0 0.02 0.01";
	CHECK(StoredVerificationDiffers(c) == "the environment");
	c.save = "73F49EE3";
	CHECK(StoredVerificationDiffers(c) == "the save");
	c.save = "";
	CHECK(StoredVerificationDiffers(c) == "the save");
	c.tokens_match = false;
	CHECK(StoredVerificationDiffers(c) == "the script's tokens");
	c.stored_hash = "";
	CHECK(StoredVerificationDiffers(c).empty());               // nothing stored: nothing to say
}


// ---------------------------------------------------------------------------------------------
// The true run's start check (xr_3da/TASStartCheck.h, plan W2/W3).

static bool has_line(const tasstart::SResult& r, const std::string& text, bool red)
{
	for (size_t i = 0; i < r.lines.size(); ++i)
		if (r.lines[i].text == text && r.lines[i].red == red) return true;
	return false;
}

static bool any_contains(const tasstart::SResult& r, const char* part)
{
	for (size_t i = 0; i < r.lines.size(); ++i)
		if (r.lines[i].text.find(part) != std::string::npos) return true;
	return false;
}

static tasstart::TEditorValues keys_with(const char* pose, const char* shell)
{
	tasstart::TEditorValues v;
	v.push_back(std::make_pair(std::string("verified_hash"), std::string("1884E390")));
	v.push_back(std::make_pair(std::string("start_world"), std::string("1 0FCF2BC9 1557B78D 1 0")));
	v.push_back(std::make_pair(std::string("start_obj_0"), std::string("rad_stalker_dead ") + pose + " " + shell));
	v.push_back(std::make_pair(std::string("start_actor"), std::string("12.5000 14 EC1B93E5 1.0000")));
	v.push_back(std::make_pair(std::string("start_env"), std::string("tas_radar_exo_loot=on tas_lockstep=0 ui_aspect=1.3333")));
	return v;
}

static STASStartObject run_obj(bool found, bool has_pose, unsigned pose, bool has_shell, unsigned shell)
{
	STASStartObject o;
	memset(&o, 0, sizeof(o));
	strcpy_s(o.name, sizeof(o.name), "rad_stalker_dead");
	o.found = found; o.has_pose = has_pose; o.pose = pose; o.has_shell = has_shell; o.shell = shell;
	return o;
}

static STASStartActor run_actor(float power)
{
	STASStartActor a;
	memset(&a, 0, sizeof(a));
	a.valid = true; a.weight = 12.5f; a.items = 14; a.inv_hash = 0xEC1B93E5; a.power = power;
	return a;
}

static void check_token_hash()
{
	std::vector<std::string> t;
	t.push_back("a"); t.push_back("b");
	CHECK(tasstart::TokenHash(t) == StartFnv((const unsigned char*)"a\nb\n", 4));
	CHECK(tasstart::TokenHash(std::vector<std::string>()) == 2166136261u);
}

static void check_prepare()
{
	tasstart::SStored st;
	tasstart::SResult r;
	tasstart::TEditorValues none;
	CHECK(!tasstart::Prepare("radmain2", none, 0x1557B78D, st, r));
	CHECK(r.verdict == tasstart::eVerdictNoKeys);
	CHECK(has_line(r, "start check: 'radmain2' has no stored start world (open and Save it in the editor)", false));
	tasstart::TEditorValues bad = keys_with("12345678", "-");
	bad[2].second = "rad_stalker_dead 1234";               // malformed start_obj_0
	CHECK(!tasstart::Prepare("radmain2", bad, 0x1557B78D, st, r));
	CHECK(has_line(r, "start check: 'radmain2' has a malformed stored start world (open and Save it in the editor)", false));
	CHECK(!tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78E, st, r));
	CHECK(r.verdict == tasstart::eVerdictNotChecked);
	CHECK(has_line(r, "start check: not checked, stored keys belong to another script text", false));
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	CHECK(st.objects.size() == 1 && st.objects[0].name == "rad_stalker_dead" && st.objects[0].has_pose && st.objects[0].pose == 0x12345678);
	CHECK(st.has_actor && st.actor.items == 14 && r.objects == 1);
	std::vector<std::string> names;
	names.push_back("radmain.ltx"); names.push_back("radmain2.ltx");
	tasstart::NotCheckedMatched(names, r);
	CHECK(r.verdict == tasstart::eVerdictNotChecked);
	CHECK(has_line(r, "start check: not checked, 2 level scripts matched (radmain.ltx radmain2.ltx)", false));
}

static void check_compare()
{
	const std::string env = "tas_radar_exo_loot=on tas_lockstep=0 ui_aspect=1.3333";
	tasstart::SStored st;
	tasstart::SResult r;
	std::vector<STASStartObject> objs(1);
	// Equal pose: the pass line, no HUD.
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	objs[0] = run_obj(true, true, 0x12345678, true, 0xAAAA0000);
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env, tasstart::eRemedyAdopt, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictPass && r.hud.empty() && r.lines.size() == 1);
	CHECK(has_line(r, "start check 'radmain2': 1 objects, actor and env as in the editor", false));
	// Another pose: one red line naming the object with both values, the HUD line, the adopt remedy.
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	objs[0] = run_obj(true, true, 0x9ABCDEF0, false, 0);
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env, tasstart::eRemedyAdopt, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictDiffers && r.differences == 1);
	CHECK(has_line(r, "! start world differs from 'radmain2': rad_stalker_dead saved pose 9ABCDEF0, editor 12345678", true));
	CHECK(r.hud == "start world differs from 'radmain2': rad_stalker_dead saved pose 9ABCDEF0, editor 12345678");
	CHECK(has_line(r, "start check 'radmain2': this run's start world is kept as tas_startworld_radmain2.sav; adopt it with "
		"tas_editor_assign_save radmain2 tas_startworld_radmain2", false));
	// The quickhardload fallback: the rebuild remedy.
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env, tasstart::eRemedyRebuild, "l10radar", r);
	CHECK(any_contains(r, "no in-place save in this run: build the project with tas_editor_new radmain2 level_hardreload l10radar arrival"));
	// Two objects: a shell difference first, a pose difference second: the HUD names the pose.
	{
		tasstart::TEditorValues v = keys_with("12345678", "0000AAAA");
		v[1].second = "1 0FCF2BC9 1557B78D 2 0";
		v.insert(v.begin() + 2, std::make_pair(std::string("start_obj_0"), std::string("rad_medkit -  0000BBBB")));
		v[3].first = "start_obj_1";
		std::vector<STASStartObject> two(2);
		two[0] = run_obj(true, false, 0, true, 0x0000BBBC);
		strcpy_s(two[0].name, sizeof(two[0].name), "rad_medkit");
		two[1] = run_obj(true, true, 0x9ABCDEF0, true, 0x0000AAAA);
		CHECK(tasstart::Prepare("radmain2", v, 0x1557B78D, st, r));
		tasstart::Compare("radmain2", false, st, two, run_actor(1.f), env, tasstart::eRemedyAdopt, "l10radar", r);
		CHECK(r.differences == 2);
		CHECK(r.hud == "start world differs from 'radmain2': rad_stalker_dead saved pose 9ABCDEF0, editor 12345678 (+1 more, see the log)");
	}
	// Plain level entry, no saved pose in this run: not comparable, no HUD, no remedy.
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	objs[0] = run_obj(true, false, 0, true, 0x1);
	tasstart::Compare("radmain2", true, st, objs, run_actor(1.f), env, tasstart::eRemedyNone, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictNotComparable && r.hud.empty() && r.not_comparable == 1);
	CHECK(has_line(r, "start check 'radmain2': rad_stalker_dead has a saved pose in the editor's project save and none in this run "
		"(plain level entry): not comparable", false));
	CHECK(has_line(r, "start check 'radmain2': 1 objects (1 not comparable), actor and env as in the editor", false));
	CHECK(!any_contains(r, "tas_editor_assign_save") && !any_contains(r, "tas_editor_new"));
	// A reload type without a saved pose in this run: a difference ("-").
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env, tasstart::eRemedyNone, "l10radar", r);
	CHECK(has_line(r, "! start world differs from 'radmain2': rad_stalker_dead saved pose -, editor 12345678", true));
	CHECK(!any_contains(r, "tas_editor_assign_save") && !any_contains(r, "tas_editor_new"));   // no remedy without a reload
	// Not online: not comparable.
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	objs[0] = run_obj(false, false, 0, false, 0);
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env, tasstart::eRemedyAdopt, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictNotComparable);
	CHECK(has_line(r, "start check 'radmain2': rad_stalker_dead is not online in this run: not comparable", false));
	// Shell state stored (no pose): compared.
	CHECK(tasstart::Prepare("radmain2", keys_with("-", "0000ABCD"), 0x1557B78D, st, r));
	objs[0] = run_obj(true, false, 0, true, 0x0000ABCE);
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env, tasstart::eRemedyNone, "l10radar", r);
	CHECK(has_line(r, "! start world differs from 'radmain2': rad_stalker_dead shell state 0000ABCE, editor 0000ABCD", true));
	// Plain level entry: a shell state is not compared.
	CHECK(tasstart::Prepare("radmain2", keys_with("-", "0000ABCD"), 0x1557B78D, st, r));
	objs[0] = run_obj(true, false, 0, true, 0x0000ABCE);
	tasstart::Compare("radmain2", true, st, objs, run_actor(1.f), env, tasstart::eRemedyNone, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictNotComparable && r.not_comparable == 1 && r.lines.size() == 1);
	// Nothing stored to compare (P-only class without a pose): counted, no line of its own.
	CHECK(tasstart::Prepare("radmain2", keys_with("-", "-"), 0x1557B78D, st, r));
	objs[0] = run_obj(true, false, 0, false, 0);
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env, tasstart::eRemedyNone, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictNotComparable && r.lines.size() == 1);
	// Actor power (1e-3) and env.
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	objs[0] = run_obj(true, true, 0x12345678, false, 0);
	tasstart::Compare("radmain2", false, st, objs, run_actor(0.83f), env, tasstart::eRemedyNone, "l10radar", r);
	CHECK(has_line(r, "! start actor differs from 'radmain2': power 0.83, editor 1.00", true));
	CHECK(r.hud == "start actor differs from 'radmain2': power 0.83, editor 1.00");
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.0005f), env, tasstart::eRemedyNone, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictPass);                // within 1e-3
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	tasstart::Compare("radmain2", false, st, objs, run_actor(0.83f), "tas_radar_exo_loot=off tas_lockstep=0 ui_aspect=1.3333",
		tasstart::eRemedyNone, "l10radar", r);
	CHECK(has_line(r, "! start env differs from 'radmain2': tas_radar_exo_loot off, editor on", true));
	CHECK(r.differences == 2 && r.hud == "start actor differs from 'radmain2': power 0.83, editor 1.00 (+1 more, see the log)");
	// A stored env from before tas_stamina_art_regen_true (env) passes against a run with it off; on differs.
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env + " tas_stamina_art_regen_true=off", tasstart::eRemedyNone, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictPass && r.differences == 0);
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env + " tas_stamina_art_regen_true=on", tasstart::eRemedyNone, "l10radar", r);
	CHECK(has_line(r, "! start env differs from 'radmain2': tas_stamina_art_regen_true on, editor off", true));
	// tas_grenade_stable likewise (design 2026-12-09-tas-grenade-stable, S11): a route made with 1 replayed with 0 differs.
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env + " tas_grenade_stable=off", tasstart::eRemedyNone, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictPass && r.differences == 0);
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env + " tas_grenade_stable=on", tasstart::eRemedyNone, "l10radar", r);
	CHECK(has_line(r, "! start env differs from 'radmain2': tas_grenade_stable on, editor off", true));
	// tas_ghost_bullets likewise (design 2026-12-10-tas-ghost-bullets, D6): a route made with 0 replayed with 1 differs.
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env + " tas_ghost_bullets=off", tasstart::eRemedyNone, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictPass && r.differences == 0);
	CHECK(tasstart::Prepare("radmain2", keys_with("12345678", "-"), 0x1557B78D, st, r));
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env + " tas_ghost_bullets=on", tasstart::eRemedyNone, "l10radar", r);
	CHECK(has_line(r, "! start env differs from 'radmain2': tas_ghost_bullets on, editor off", true));
	CHECK(std::string(tasstart::VerdictName(tasstart::eVerdictDiffers)) == "differs");
	CHECK(std::string(tasstart::VerdictName(tasstart::eVerdictNotComparable)) == "notcomparable");
}

static void check_lockstep_and_classes()
{
	CHECK(tasstart::WithLockstep("tas_lockstep_auto=1 tas_lockstep=1 x=2", 0) == "tas_lockstep_auto=1 tas_lockstep=0 x=2");
	CHECK(tasstart::WithLockstep("a=1", 0) == "a=1");
	CHECK(StartShellClassComparable("AI_STL_S"));                // stalkers and items keep S
	CHECK(StartShellClassComparable("II_MEDKI"));
	CHECK(!StartShellClassComparable("P_DSTRBL"));               // measured unstable across load kinds (T10g)
	CHECK(StartShellClassComparable(""));
}

// ---------------------------------------------------------------------------------------------
// S with never-set auto-disable flags (plan 2026-12-05, section 10): StartShellHash and the start check's line.

// The start check's shell state of rad_code_door (id 11686) in a passing load:
// 1859 bytes. CBaseDisableData::m_disabled of element 0 (the frame) is at 190,
// of element 1 (the leaf) at 908; both 00 here.
static const char* const kDoorHex =
	"000000000000000000000000000100000013000000000600000000A40A3F0030913F00B08D3D0000803F000000000000000000000000000000000000"
	"803F000000000000000000000000000000000000803F000000003684974367C81CC2F7ABA1C10000803F0100000001020000000000803F0000000000"
	"00000000000000000000000000803F000000000000000000000000000000000000803F000000003684974386E516C256E2A1C10000803F0000010000"
	"00214000400001000100000000000000000000000000002C879743F5C515C2CAE2A1C10000000000000000000000000000000000000000000000006F"
	"12833ACDCCCC3D0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000AD7A33BCD"
	"CC4C3D000020410008BFB7000095B780D7FD36000000006DBE253C92FB8AB1766DED300000000092FB8AB154E3A6397A9B043000000000766DED307A"
	"9B0430ECA1263C00000000010000000C00000020BCBE4C00000000000000000000000000000000AA5F635900000000000000000000000000000000AA"
	"5F635900000000000000000000000000000000AA5F6359000000007C1D9025000000000000000000000000000000007C1D9025000000000000000000"
	"000000000000007C1D90250000000077CC2B322C879743F5C515C2CAE2A1C1000000000000803F0000000000000000000000000000803F0000000000"
	"00000000000000000000000000803F000000000000000000000000000000000000803F00000000000000000000000000000000000000000000000000"
	"0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000AE"
	"47813FAE47813F2C879743F5C515C2CAE2A1C1000000000000000000000000000080BF2C879743F5C515C2CAE2A1C100000000000000000000000000"
	"0080BF63141D41000016430AD7A33C6F12833A0100000001000000000080FF000080FF000080FF00000000000001FFFFFFFFFFFFFFFF120000000000"
	"000000000000000000000000000000000000000000000000000000000000018B8ABD3C8CC88F3EA03267B933CCAC37120090327FBF000000002F08A2"
	"3D000000000D9F6B340000803FB98C3936000000002F08A2BD17223A3690327FBF0000000036849743F46F17C256E2A1C10000803F01000100000001"
	"400040000100010000000000000000000000000000EBC99743393A18C26704A2C10000000000000000000000000000000000000000000000006F1283"
	"3ACDCCCC3D000000000000000000000000B98C39362F08A2BD000000000000000000000000000000000000000000000000000000000AD7A33BCDCC4C"
	"3D0000F041000080B30000003301F0A0B6000000003FF74D41B0A6FCA7291F893400000000B0A6FCA74BE13B40A5E196B500000000291F8934A5E196"
	"B545B67C410000000001000000040000000000F041000080B30000003301F0A0B6000000003FF74D41B0A6FCA7291F893400000000B0A6FCA74BE13B"
	"40A5E196B500000000291F8934A5E196B545B67C410000000028189F3D5854AAA542A6ACB0000000005854AAA5BE68AE3EF742D0320000000043A6AC"
	"B0F842D03257AA813D000000008988083DEBC99743393A18C26704A2C100000000BB2822BD60CE6B339FCC7F3FBCFCB93590327FBF0D9F6B342F08A2"
	"BD00000000000000000000803F17223A36000000002F08A23DB98C393690327FBF000000000000000000000000000000000000000000000000000000"
	"000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000AE4781"
	"3FAE47813FEBC99743393A18C26704A2C160CE6B339FCC7F3FBCFCB935BB28223DEBC99743393A18C26704A2C160CE6B339FCC7F3FBCFCB935BB2822"
	"3D63141D41000016430AD7A33C6F12833A0100000001000000000080FF000080FF000080FF00000000000001FFFFFFFFFFFFFFFF1200000000000100"
	"0000000000000000000000000000000000000000000000000000000001724F0BBF16454ABE5B1CD9BCA3FE043E120001000000010000000100000001"
	"000000199AEE3CF84E02340100000000000080683BD4BF3EFE43C00000C03E17B7D135010000000000000000000000000000000000803F0000000000"
	"00000000000000000000000100000001000000020000000000000000000000000000000000000000000000000000000080BDBC80FFD4BE00006A3900"
	"00000061500B3FFB444A3EA71CD93C000000000D9F6B340000803FB98C393600000000000080A80000803F0000802A00000000BB2822BD60CE6B339F"
	"CC7F3FBCFCB9350000000000000000683BD4BF000000800000803FF84E02340000C03E17B7D135000000000000000000000000000000000000803F00"
	"0000000000000000000000000000000000803F000000000000000000000000000000000000803F0000000000000080205CBCBFC87BD93C0000803F";
static const unsigned kDoorFlags[2] = { 190, 908 };

static std::vector<unsigned char> door_state()
{
	std::vector<unsigned char> b;
	const size_t n = strlen(kDoorHex);
	for (size_t i = 0; i + 1 < n; i += 2)
	{
		char pair[3] = { kDoorHex[i], kDoorHex[i + 1], 0 };
		b.push_back((unsigned char)strtoul(pair, 0, 16));
	}
	return b;
}

static unsigned fnv_of(const std::vector<unsigned char>& b) { return StartFnv(&b[0], b.size()); }
static unsigned shell_of(const std::vector<unsigned char>& b, unsigned& unset) { return StartShellHash(&b[0], b.size(), kDoorFlags, 2, unset); }

static void shell_hash_flags()
{
	const std::vector<unsigned char> door = door_state();
	CHECK(strlen(kDoorHex) == 3718 && door.size() == 1859);
	CHECK(door[190] == 0 && door[908] == 0);
	unsigned unset = 99;
	CHECK(fnv_of(door) == 0x5FBB82C2u);
	CHECK(shell_of(door, unset) == 0x5FBB82C2u && unset == 0);
	// Never-set flags (bytes above 1, the measured failing loads): hashed as clear and counted.
	std::vector<unsigned char> b = door;
	b[190] = 0xBF;
	CHECK(fnv_of(b) == 0x7FF6CBCFu);
	CHECK(shell_of(b, unset) == 0x5FBB82C2u && unset == 1);
	b = door; b[190] = 0xAB;
	CHECK(fnv_of(b) == 0x5A60B433u);
	CHECK(shell_of(b, unset) == 0x5FBB82C2u && unset == 1);
	b = door; b[190] = 0x0A; b[908] = 0xF0;
	CHECK(fnv_of(b) == 0x94061860u);
	CHECK(shell_of(b, unset) == 0x5FBB82C2u && unset == 2);
	b = door; b[190] = 0xAA; b[908] = 0x8A;
	CHECK(fnv_of(b) == 0x0DBA5BD2u);
	CHECK(shell_of(b, unset) == 0x5FBB82C2u && unset == 2);
	// A set flag stays a difference.
	b = door; b[190] = 0x01;
	CHECK(shell_of(b, unset) == 0xA26CC245u && unset == 0 && fnv_of(b) == 0xA26CC245u);
	b = door; b[908] = 0x01;
	CHECK(shell_of(b, unset) == 0x066D8D65u && unset == 0);
	b = door; b[190] = 0x01; b[908] = 0x01;
	CHECK(shell_of(b, unset) == 0xA56CD422u && unset == 0);
	// Another byte stays a difference.
	b = door; b[190] = 0xBF; b[400] ^= 1;
	CHECK(shell_of(b, unset) == 0x0BBD54FDu && unset == 1);
	// No offsets: StartFnv; an offset at or beyond n is ignored; the input is not modified.
	b = door; b[190] = 0xBF; b[908] = 0xF0;
	const std::vector<unsigned char> before = b;
	CHECK(StartShellHash(&b[0], b.size(), 0, 0, unset) == fnv_of(b) && unset == 0);
	const unsigned beyond[3] = { 1859, 5000, 190 };
	CHECK(StartShellHash(&b[0], b.size(), beyond, 2, unset) == fnv_of(b) && unset == 0);
	b[1858] = 0x77;
	CHECK(StartShellHash(&b[0], b.size() - 1, beyond, 2, unset) == StartFnv(&b[0], b.size() - 1) && unset == 0);
	b[1858] = before[1858];
	CHECK(StartShellHash(&b[0], b.size(), beyond + 2, 1, unset) == StartShellHash(&b[0], b.size(), kDoorFlags, 1, unset) && unset == 1);
	CHECK(shell_of(b, unset) != 0 && unset == 2);
	CHECK(b == before);
}

// The stored keys of the door (start_obj_0 = rad_code_door <pose> <shell>) and a run reading with shell_unset.
static tasstart::TEditorValues door_keys(const char* pose, const char* shell)
{
	tasstart::TEditorValues v = keys_with(pose, shell);
	v[2].second = std::string("rad_code_door ") + pose + " " + shell;
	return v;
}

static STASStartObject door_obj(bool has_pose, unsigned pose, unsigned shell, unsigned unset)
{
	STASStartObject o = run_obj(true, has_pose, pose, true, shell);
	strcpy_s(o.name, sizeof(o.name), "rad_code_door");
	o.shell_unset = unset;
	return o;
}

static void check_compare_unset_flags()
{
	const std::string env = "tas_radar_exo_loot=on tas_lockstep=0 ui_aspect=1.3333";
	const std::string unset2 = "start check 'radmain2': rad_code_door has an auto-disable flag the game never set in this load "
		"(2 of its physics elements): compared as clear";
	const std::string unset1 = "start check 'radmain2': rad_code_door has an auto-disable flag the game never set in this load "
		"(1 of its physics elements): compared as clear";
	tasstart::SStored st;
	tasstart::SResult r;
	std::vector<STASStartObject> objs(1);
	// Equal S with two never-set flags: the line (not red), then the pass line; a pass, nothing counted.
	CHECK(tasstart::Prepare("radmain2", door_keys("-", "5FBB82C2"), 0x1557B78D, st, r));
	objs[0] = door_obj(false, 0, 0x5FBB82C2, 2);
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env, tasstart::eRemedyAdopt, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictPass && r.differences == 0 && r.not_comparable == 0 && r.hud.empty());
	CHECK(r.lines.size() == 2);
	CHECK(r.lines.size() == 2 && r.lines[0].text == unset2 && !r.lines[0].red);
	CHECK(r.lines.size() == 2 && r.lines[1].text == "start check 'radmain2': 1 objects, actor and env as in the editor" && !r.lines[1].red);
	// Different S with one never-set flag: the line, then the red shell-state line.
	CHECK(tasstart::Prepare("radmain2", door_keys("-", "5FBB82C2"), 0x1557B78D, st, r));
	objs[0] = door_obj(false, 0, 0x0BBD54FD, 1);
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env, tasstart::eRemedyNone, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictDiffers && r.differences == 1);
	CHECK(r.lines.size() >= 2 && r.lines[0].text == unset1 && !r.lines[0].red);
	CHECK(r.lines.size() >= 2 && r.lines[1].text == "! start world differs from 'radmain2': rad_code_door shell state 0BBD54FD, editor 5FBB82C2" && r.lines[1].red);
	// A plain level entry: no line (a shell state is not compared there).
	CHECK(tasstart::Prepare("radmain2", door_keys("-", "5FBB82C2"), 0x1557B78D, st, r));
	objs[0] = door_obj(false, 0, 0x5FBB82C2, 1);
	tasstart::Compare("radmain2", true, st, objs, run_actor(1.f), env, tasstart::eRemedyNone, "l10radar", r);
	CHECK(!any_contains(r, "auto-disable flag"));
	// A saved-pose difference on the object: the saved-pose line only.
	CHECK(tasstart::Prepare("radmain2", door_keys("12345678", "5FBB82C2"), 0x1557B78D, st, r));
	objs[0] = door_obj(true, 0x9ABCDEF0, 0x5FBB82C2, 1);
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env, tasstart::eRemedyNone, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictDiffers && r.differences == 1 && r.lines.size() == 1);
	CHECK(has_line(r, "! start world differs from 'radmain2': rad_code_door saved pose 9ABCDEF0, editor 12345678", true));
	CHECK(!any_contains(r, "auto-disable flag"));
	// No S stored: no line.
	CHECK(tasstart::Prepare("radmain2", door_keys("12345678", "-"), 0x1557B78D, st, r));
	objs[0] = door_obj(true, 0x12345678, 0x5FBB82C2, 2);
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env, tasstart::eRemedyNone, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictPass && r.lines.size() == 1 && !any_contains(r, "auto-disable flag"));
	// shell_unset 0: the lines of today.
	CHECK(tasstart::Prepare("radmain2", door_keys("-", "5FBB82C2"), 0x1557B78D, st, r));
	objs[0] = door_obj(false, 0, 0x5FBB82C2, 0);
	tasstart::Compare("radmain2", false, st, objs, run_actor(1.f), env, tasstart::eRemedyNone, "l10radar", r);
	CHECK(r.verdict == tasstart::eVerdictPass && r.lines.size() == 1 && !any_contains(r, "auto-disable flag"));
}

int main()
{
	run("fnv_known_values", fnv_known_values);
	run("pose_hash_bytes", pose_hash_bytes);
	run("hex_values", hex_values);
	run("key_names", key_names);
	run("start_world_header", start_world_header);
	run("start_obj_values", start_obj_values);
	run("start_actor_values", start_actor_values);
	run("start_env_values", start_env_values);
	run("list_objects", list_objects);
	run("stored_verification", stored_verification);
	run("check_token_hash", check_token_hash);
	run("check_prepare", check_prepare);
	run("check_compare", check_compare);
	run("check_lockstep_and_classes", check_lockstep_and_classes);
	run("shell_hash_flags", shell_hash_flags);
	run("check_compare_unset_flags", check_compare_unset_flags);
	if (g_fail) { printf("%d checks failed\n", g_fail); return 1; }
	printf("all ok\n");
	return 0;
}
