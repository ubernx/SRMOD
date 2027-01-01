// Standalone unit test of the TAS editor's script document (not part of any vcxproj).
// Build and run from the root of the repository (Git Bash):
//   cmd //c "xr_3da\\tests\\build_test.bat tas_document_test" && intermediate/tas_tests_bin/tas_document_test.exe
// The corpus is read from tools/tas_tests/corpus relative to the working directory. The last line
// of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <string.h>
#include <limits>
#include <string>
#include <vector>
#include "core/TasEdDocument.inl"
#include "core/TasEdPath.inl"
#include "core/TasEdNodeView.inl"
#include "tas_fake_model.h"

using namespace tased;

static int g_fail = 0;          // failed checks of the whole run
static int g_test_fail = 0;     // failed checks of the running test

static void check(bool ok, const char* what, int line)
{
	if (ok) return;
	printf("  FAIL line %d: %s\n", line, what);
	++g_test_fail;
}
#define CHECK(cond) check((cond), #cond, __LINE__)

static void check_text(const std::string& got, const std::string& want, int line)
{
	if (got == want) return;
	printf("  FAIL line %d: text differs\n  --- got:\n%s\n  --- want:\n%s\n", line, got.c_str(), want.c_str());
	++g_test_fail;
}
#define CHECK_TEXT(got, want) check_text((got), (want), __LINE__)

static void run(const char* name, void (*test)())
{
	g_test_fail = 0;
	test();
	printf("%s: %s\n", g_test_fail ? "FAIL" : "ok", name);
	g_fail += g_test_fail;
}

static bool read_file(const std::string& path, std::string& out)
{
	FILE* f = fopen(path.c_str(), "rb");
	if (!f) return false;
	out.clear();
	char buffer[4096];
	size_t n;
	while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) out.append(buffer, n);
	fclose(f);
	return true;
}

static std::string corpus_path(const char* name, const char* suffix, bool golden)
{
	return std::string("tools/tas_tests/corpus/") + (golden ? "golden/" : "") + name + suffix;
}

static int count_of(const std::string& text, const std::string& what)
{
	int n = 0;
	for (std::string::size_type p = text.find(what); p != std::string::npos; p = text.find(what, p + what.size())) ++n;
	return n;
}

static SDocument parse_ok(const std::string& bytes)
{
	SDocument doc;
	const bool ok = ParseScript(bytes, "test", doc);
	CHECK(ok);
	CHECK(!doc.read_only);
	if (doc.read_only) printf("  read-only: %s\n", doc.read_only_reason.c_str());
	return doc;
}

static bool apply(SDocument& doc, const SEdit& edit)
{
	std::string error;
	const bool ok = ApplyEdit(doc, edit, &error);
	if (!ok) printf("  edit %d refused: %s\n", (int)edit.kind, error.c_str());
	return ok;
}

static const char* const kCorpus[] = {
	"tasc_bom", "tasc_case", "tasc_comments", "tasc_console", "tasc_ctrl_z", "tasc_default", "tasc_eol_cr", "tasc_eol_lf", "tasc_eol_mixed",
	"tasc_inc_target", "tasc_include", "tasc_level", "tasc_no_final_newline", "tasc_nul", "tasc_numbers", "tasc_plain", "tasc_plain_level",
	"tasc_rec_a", "tasc_rec_b", "tasc_reject_nolevel", "tasc_reject_notype", "tasc_reject_nozone", "tasc_reject_type", "tasc_spacing",
	"tasc_stats", "tasc_zones",
};

// ---------------------------------------------------------------------------------------------

static void roundtrip_corpus()
{
	int accepted = 0;
	for (size_t i = 0; i < sizeof(kCorpus) / sizeof(kCorpus[0]); ++i) {
		std::string bytes, golden;
		const bool have = read_file(corpus_path(kCorpus[i], ".ltx", false), bytes) && read_file(corpus_path(kCorpus[i], ".txt", true), golden);
		CHECK(have);
		if (!have) { printf("  missing corpus file %s\n", kCorpus[i]); continue; }
		SDocument doc;
		const bool ok = ParseScript(bytes, kCorpus[i], doc);
		CHECK(WriteScript(doc) == bytes);
		const bool golden_accepted = golden.find("\r\naccepted 1\r\n") != std::string::npos;
		CHECK(ok == golden_accepted);
		if (!ok) continue;
		++accepted;
		const bool refused = !strcmp(kCorpus[i], "tasc_ctrl_z") || !strcmp(kCorpus[i], "tasc_nul");
		CHECK(doc.read_only == refused);
		const std::string::size_type p = golden.find("\r\nevent ");
		CHECK(p != std::string::npos);
		if (p == std::string::npos) continue;
		const std::string::size_type b = p + 8;
		const std::string event = golden.substr(b, golden.find("\r\n", b) - b);
		if (EventSource(doc) != event) printf("  %s: event differs\n", kCorpus[i]);
		CHECK(EventSource(doc) == event);
		// items in the replayer's token order, every span classifies as stored
		std::vector<std::string> tokens;
		tasg::SplitTokens(event, tokens);
		CHECK(tokens.size() == doc.items.size());
		for (size_t k = 0; k < tokens.size() && k < doc.items.size(); ++k) {
			const SItem& it = doc.items[k];
			CHECK(doc.lines[it.line].raw.substr(it.begin, it.end - it.begin) == tokens[k]);
		}
	}
	CHECK(accepted == 20);
}

static void roundtrip_refuses_what_it_cannot_keep()
{
	const char* names[] = { "tasc_bom", "tasc_ctrl_z", "tasc_nul" };
	for (int i = 0; i < 3; ++i) {
		std::string bytes;
		CHECK(read_file(corpus_path(names[i], ".ltx", false), bytes));
		SDocument doc;
		const bool ok = ParseScript(bytes, names[i], doc);
		CHECK(!ok || doc.read_only);
		CHECK(doc.read_only);
		CHECK(!doc.read_only_reason.empty());
		CHECK(WriteScript(doc) == bytes);
		const std::string before = WriteScript(doc);
		CHECK(!ApplyEdit(doc, MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "use")));
		CHECK(WriteScript(doc) == before);
	}
}

static void nodes_and_states()
{
	std::string bytes;
	CHECK(read_file(corpus_path("tasc_plain", ".ltx", false), bytes));
	SDocument doc = parse_ok(bytes);
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	CHECK(nodes.size() == 7);
	if (nodes.size() != 7) return;
	const char* waits[7] = { 0, "zone(324, 6, -161.75 | 2, 3, 0, 44, 90)", "airborne()", "ground()", "waitPH(4)", "waitMS(500)", "loadingStage(3)" };
	CHECK(nodes[0].wait_item == -1);
	for (int n = 1; n < 7; ++n) CHECK(nodes[n].wait_item >= 0 && doc.items[nodes[n].wait_item].info.text == waits[n]);
	CHECK(nodes[0].first_item == 0 && nodes[0].end_item == 4);
	CHECK(nodes[1].end_item - nodes[1].first_item == 1);        // +jump
	CHECK(nodes[5].end_item - nodes[5].first_item == 2 + 13 + 25 + 2);
	std::vector<SNodeState> st;
	DeriveStates(doc, nodes, st);
	CHECK(st.size() == 7);
	const unsigned fwd = 1u << (tasg::opHoldForward - 1), autos = 1u << (tasg::opHoldAutosprint - 1), jump = 1u << (tasg::opHoldJump - 1);
	CHECK(st[0].holds == (fwd | autos) && st[0].autosprint && !st[0].yawspeed_set && !st[0].pitchspeed_set && st[0].strafebot == -1 && st[0].strafebot_side == -1);
	CHECK(st[1].holds == (fwd | autos | jump));
	CHECK(st[2].holds == (fwd | autos) && st[3].holds == (fwd | autos) && st[4].holds == (fwd | autos));
	unsigned all = fwd | autos;
	const int more[13] = { 1, 2, 3, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14 };
	for (int i = 0; i < 13; ++i) all |= 1u << (more[i] - 1);
	CHECK(st[5].holds == all && st[6].holds == all);
	CHECK(st[5].yawspeed_set && st[5].yawspeed == 240.f && st[5].pitchspeed_set && st[5].pitchspeed == 90.f);
	CHECK(!st[4].yawspeed_set);
	std::vector<SJump> jumps;
	FindJumps(doc, nodes, jumps);
	CHECK(jumps.size() == 1 && jumps[0].node == 1 && jumps[0].item_wait_after == nodes[4].wait_item && !jumps[0].strafed);
}

// A lift token (design 2026-11-21-tas-elevator, 9): one wait item, one node, its row title; an
// unedited round trip keeps the bytes.
static void check_lift_token(const char* token, const char* title)
{
	const std::string bytes = std::string("[script_stats]\r\nscript_type = default\r\n\r\n[script_event]\r\n+crouch;+back;\r\n") + token
		+ ";\r\nwaitPH(5);\r\n";
	SDocument doc = parse_ok(bytes);
	int waits = 0, lift = -1;
	for (size_t i = 0; i < doc.items.size(); ++i)
		if (doc.items[i].kind == eItemWait) { ++waits; if (doc.items[i].info.has_lift) lift = (int)i; }
	CHECK(waits == 2 && lift >= 0);
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	CHECK(nodes.size() == 3);
	if (nodes.size() == 3 && lift >= 0) {
		CHECK(nodes[1].wait_item == lift);
		CHECK_TEXT(view_detail::wait_title(doc.items[lift]), title);
		CHECK_TEXT(ItemChipText(doc.items[lift]), title);
	}
	CHECK_TEXT(WriteScript(doc), bytes);
}

static void lift_exit_token()
{
	check_lift_token("liftexit()", "Lift exit");
	check_lift_token("LiftExit()", "Lift exit");
	CHECK_TEXT(CanonicalToken(" LIFTEXIT( ) "), "liftexit()");
}

// levelchange(n): the answer to the change-level box (design 2026-11-24-tas-levelchange-gate).
static void levelchange_token()
{
	CHECK_TEXT(CanonicalToken("levelchange(0)"), "levelchange(0)");
	CHECK_TEXT(CanonicalToken(" LEVELCHANGE( 1 ) "), "levelchange(1)");
	CHECK_TEXT(CanonicalToken("levelchange()"), "levelchange(1)");
	static const char* const kScript =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
		"[script_event]\r\n+forward;waitPH(5);\r\nlevelchange();\r\n-forward;\r\n";
	SDocument doc = parse_ok(kScript);
	CHECK_TEXT(WriteScript(doc), kScript);
	int w = -1;
	for (size_t i = 0; i < doc.items.size(); ++i) if (doc.items[i].info.opcode == tasg::opWaitLevelChange) w = (int)i;
	CHECK(w >= 0 && doc.items[w].kind == eItemWait && doc.items[w].info.value == 1.f);
	if (w < 0) return;
	CHECK_TEXT(view_detail::wait_title(doc.items[w]), "Level change: Yes");
	CHECK_TEXT(ItemChipText(doc.items[w]), "level change yes");
	CHECK(apply(doc, MakeEdit(eEditSetValue, w, 0, 0, 0.f)));
	CHECK_TEXT(doc_detail::item_text(doc, w), "levelchange(0)");
	CHECK_TEXT(view_detail::wait_title(doc.items[w]), "Level change: No");
	CHECK_TEXT(ItemChipText(doc.items[w]), "level change no");
	std::string error;
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetValue, w, 0, 0, 2.f), &error) && !error.empty());
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetValue, w, 0, 0, 0.5f), &error));
	CHECK_TEXT(doc_detail::item_text(doc, w), "levelchange(0)");
	CHECK(apply(doc, MakeEdit(eEditSetValue, w, 0, 0, 1.f)));
	CHECK_TEXT(doc_detail::item_text(doc, w), "levelchange(1)");
}

static void speed_gate_tokens()
{
	check_lift_token("velH(>=5)", "Speed H >= 5");
	check_lift_token("velV(<=-16)", "Speed V <= -16");
	check_lift_token("velh(>1e-19)", "Speed H > 1e-19");
	check_lift_token("velV(-2)", "Speed V >= -2");
	CHECK_TEXT(CanonicalToken("VELH( >= 5 )"), "velH(>=5)");
	CHECK_TEXT(CanonicalToken("velv(<-3)"), "velV(<-3)");
}

// liftprimer and liftbounce (design 2026-11-21-tas-elevator, 9): one wait item and one node per token.
static void primer_bounce_tokens()
{
	check_lift_token("liftprimer(forward, back)", "Lift primer forward > back");
	check_lift_token("liftprimer(moveleft, back+moveright, lead=16)", "Lift primer moveleft > back+moveright");
	check_lift_token("liftprimer(forward, back, start=0.5)", "Lift primer forward > back start 0.5");
	check_lift_token("liftbounce(back, 14, 0.005, 0)", "Lift bounce x14 +0.005 -0");
	check_lift_token("LiftBounce(Back, 3, 0.020, 0.01)", "Lift bounce x3 +0.02 -0.01");
	const std::string bytes = "[script_stats]\r\nscript_type = default\r\n\r\n[script_event]\r\n+crouch;+forward;waitPH(60);\r\n"
		"liftprimer(forward, back);\r\nliftbounce(back, 10, 0.02, 0.01);\r\n";
	SDocument doc = parse_ok(bytes);
	std::vector<int> waits;
	for (size_t i = 0; i < doc.items.size(); ++i)
		if (doc.items[i].kind == eItemWait) waits.push_back((int)i);
	CHECK(waits.size() == 3);
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	CHECK(nodes.size() == 4);
	if (waits.size() == 3 && nodes.size() == 4) {
		CHECK(nodes[2].wait_item == waits[1] && nodes[3].wait_item == waits[2]);
		CHECK_TEXT(view_detail::wait_title(doc.items[waits[1]]), "Lift primer forward > back");
		CHECK_TEXT(ItemChipText(doc.items[waits[2]]), "Lift bounce x10 +0.02 -0.01");
	}
	CHECK_TEXT(WriteScript(doc), bytes);
	CHECK_TEXT(CanonicalToken("LiftPrimer( Forward , Back , extra=2 , lead=16 )"), "liftprimer(forward, back, lead=16, extra=2)");
	CHECK_TEXT(CanonicalToken(" LIFTBOUNCE( Back , 3 , 0.020 , 1e-2 ) "), "liftbounce(back, 3, 0.02, 0.01)");
}

// The default texts of the eight lift tiles of the palette (plan Task 6; design 2026-12-04-tas-elevator-optimizations, 11): each is one wait item and one
// node with its row title.
static void lift_tile_default_texts()
{
	check_lift_token("velH(>=1)", "Speed H >= 1");
	check_lift_token("velV(<=0)", "Speed V <= 0");
	check_lift_token("liftprimer(forward, back)", "Lift primer forward > back");
	check_lift_token("liftbounce(back, 10, 0.02, 0.01)", "Lift bounce x10 +0.02 -0.01");
	check_lift_token("liftaccel(back, 10)", "Lift accel to 10");
	check_lift_token("liftexit()", "Lift exit");
	check_lift_token("liftprimerfast(forward, back)", "Lift primer fast forward > back");
	check_lift_token("liftturn(0)", "Lift turn to 0");
}

// The new lift forms (design 2026-12-04-tas-elevator-optimizations, 11): one wait item and one node each, with
// their row titles.
static void new_lift_form_titles()
{
	check_lift_token("liftprimerfast(back, forward, start=1.3)", "Lift primer fast back > forward start 1.3");
	check_lift_token("liftprimerfast(forward, back, lead=16, extra=2)", "Lift primer fast forward > back");
	check_lift_token("liftturn(6.74, key=back)", "Lift turn to 6.74 key back");
	check_lift_token("liftturn(180)", "Lift turn to 180");
	check_lift_token("liftaccel(back, lazyheight=55.13, cap=16)", "Lift accel lazy to 55.13 cap 16");
	check_lift_token("liftaccel(back, lazyheight=55.13, ceiling=60)", "Lift accel lazy to 55.13 ceiling 60");
}

// liftaccel (design 2026-11-21-tas-elevator, 9): a two-stage chain is two wait items and two nodes with
// their own titles; the chain values are not shown.
static void lift_accel_tokens()
{
	check_lift_token("liftaccel(back, 11.635)", "Lift accel to 11.635");
	check_lift_token("liftaccel(back, 11.635, floor=0.62, cap=16, final=20)", "Lift accel to 11.635 cap 16");
	check_lift_token("liftaccel(back, 3, ceiling=1)", "Lift accel to 3 ceiling 1");
	check_lift_token("liftaccel(back, 3, cap=6, ceiling=1.2)", "Lift accel to 3 cap 6 ceiling 1.2");
	check_lift_token("liftbounce(back, 10, 0.02, 0.01, ceiling=0.95)", "Lift bounce x10 +0.02 -0.01 ceiling 0.95");
	const std::string bytes = "[script_stats]\r\nscript_type = default\r\n\r\n[script_event]\r\n+crouch;+forward;waitPH(60);\r\n"
		"liftaccel(back, 3, floor=0.62);\r\nliftaccel(back, 11, floor=3, cap=6);\r\n";
	SDocument doc = parse_ok(bytes);
	std::vector<int> waits;
	for (size_t i = 0; i < doc.items.size(); ++i)
		if (doc.items[i].kind == eItemWait) waits.push_back((int)i);
	CHECK(waits.size() == 3);
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	CHECK(nodes.size() == 4);
	if (waits.size() == 3 && nodes.size() == 4) {
		CHECK(nodes[2].wait_item == waits[1] && nodes[3].wait_item == waits[2]);
		CHECK_TEXT(view_detail::wait_title(doc.items[waits[1]]), "Lift accel to 3");
		CHECK_TEXT(ItemChipText(doc.items[waits[1]]), "Lift accel to 3");
		CHECK_TEXT(view_detail::wait_title(doc.items[waits[2]]), "Lift accel to 11 cap 6");
		CHECK_TEXT(ItemChipText(doc.items[waits[2]]), "Lift accel to 11 cap 6");
	}
	CHECK_TEXT(WriteScript(doc), bytes);
	CHECK_TEXT(CanonicalToken(" LiftAccel( Back , 11.635 , final=20 , cap=16 , floor=0.62 ) "), "liftaccel(back, 11.635, floor=0.62, cap=16, final=20)");
}

// The user's style: a;b;c; without spaces, a trailing ';', CR LF.
static const char* const kUser =
	"[script_stats]\r\n"                                                        // 0
	"script_type = level\r\n"                                                   // 1
	"level_name = l05_bar\r\n"                                                  // 2
	"start_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)\r\n"     // 3
	"\r\n"                                                                      // 4
	"[script_event]\r\n"                                                        // 5
	"yaw(-44);pitch(25);+autosprint;+forward;\r\n"                              // 6  node 0, items 0-3
	";@ label=\"first gate\"\r\n"                                               // 7
	"zone(324, 6, -161.75 | 2, 3, 0, 44, 90);\r\n"                              // 8  node 1, item 4
	"waitPH(4);\r\n"                                                            // 9  node 2, item 5
	"zone(300, 4, -150 | 310, 6, -140);+jump;\r\n"                              // 10 node 3, items 6-7
	"airborne();-jump;\r\n"                                                     // 11 node 4, items 8-9
	"ground();\r\n"                                                             // 12 node 5, item 10
	"waitMS(500);-forward;\r\n";                                                // 13 node 6, items 11-12

// kUser with line `index` replaced by `text` (NULL removes it); with insert, `text` goes before line `index`.
static std::string user_with(int index, const char* text, bool insert = false)
{
	std::vector<std::string> lines;
	const std::string all = kUser;
	for (std::string::size_type b = 0; b < all.size();) {
		const std::string::size_type e = all.find("\r\n", b);
		lines.push_back(all.substr(b, e - b));
		b = e + 2;
	}
	if (insert) lines.insert(lines.begin() + index, text);
	else if (text) lines[index] = text;
	else lines.erase(lines.begin() + index);
	std::string out;
	for (size_t i = 0; i < lines.size(); ++i) out += lines[i] + "\r\n";
	return out;
}

static void edit_insert_node()
{
	SDocument doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 1, 0, 0, 0.f, "ZONE(1,2,3|1,1,1,0,0)")));
	CHECK_TEXT(WriteScript(doc), user_with(9, "zone(1, 2, 3 | 1, 1, 1, 0, 0)", true));
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	CHECK(nodes.size() == 8 && nodes[1].label == "first gate" && nodes[2].label.empty());
	CHECK(!ApplyEdit(doc, MakeEdit(eEditInsertNode, 1, 0, 0, 0.f, "+forward")));    // not a wait
}

static void edit_delete_node()
{
	SDocument doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 1)));
	std::string want = kUser;
	const std::string gone = ";@ label=\"first gate\"\r\nzone(324, 6, -161.75 | 2, 3, 0, 44, 90);\r\n";
	want.erase(want.find(gone), gone.size());
	CHECK_TEXT(WriteScript(doc), want);
	// a node that shares its line: only its tokens go
	// fix round 2: deleting a jump's airborne node deletes the jump (+jump, airborne node, ground wait)
	doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 4)));          // airborne();-jump;
	want = user_with(10, "zone(300, 4, -150 | 310, 6, -140);");
	want.erase(want.find("airborne();-jump;\r\nground();\r\n"), 30);
	CHECK_TEXT(WriteScript(doc), want);
	CHECK(!ApplyEdit(doc, MakeEdit(eEditDeleteNode, 0)));
}

static void edit_move_node()
{
	SDocument doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 2, 6)));
	std::string want = user_with(9, NULL) + "waitPH(4);\r\n";
	CHECK_TEXT(WriteScript(doc), want);
	// a node with its annotation
	doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 1, 2)));
	std::string expect = kUser;
	expect.replace(expect.find(";@ label"), std::string(";@ label=\"first gate\"\r\nzone(324, 6, -161.75 | 2, 3, 0, 44, 90);\r\nwaitPH(4);\r\n").size(),
		"waitPH(4);\r\n;@ label=\"first gate\"\r\nzone(324, 6, -161.75 | 2, 3, 0, 44, 90);\r\n");
	CHECK_TEXT(WriteScript(doc), expect);
}

static void edit_add_item()
{
	SDocument doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditAddItem, 2, -1, 0, 0.f, "+MoveRight")));
	CHECK_TEXT(WriteScript(doc), user_with(9, "waitPH(4); +moveright;"));
	doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditAddItem, 0, 0, 0, 0.f, "use")));
	CHECK_TEXT(WriteScript(doc), user_with(6, "use; yaw(-44);pitch(25);+autosprint;+forward;"));
	CHECK(!ApplyEdit(doc, MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "waitPH(3)")));      // a wait opens a node
	CHECK(!ApplyEdit(doc, MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "a;b")));
}

static void edit_set_item_and_delete_item()
{
	SDocument doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditSetItem, 1, 0, 0, 0.f, "PITCH(+30.0)")));
	CHECK_TEXT(WriteScript(doc), user_with(6, "yaw(-44);pitch(30);+autosprint;+forward;"));
	CHECK(apply(doc, MakeEdit(eEditDeleteItem, 2)));
	CHECK_TEXT(WriteScript(doc), user_with(6, "yaw(-44);pitch(30);+forward;"));
	CHECK(apply(doc, MakeEdit(eEditDeleteItem, 2)));
	CHECK_TEXT(WriteScript(doc), user_with(6, "yaw(-44);pitch(30);"));
	CHECK(apply(doc, MakeEdit(eEditMoveItem, 0, 2, -1)));      // yaw to the end of node 2
	CHECK_TEXT(WriteScript(doc), user_with(6, "pitch(30);").replace(user_with(6, "pitch(30);").find("waitPH(4);"), 10, "waitPH(4); yaw(-44);"));
}

static void edit_set_hold()
{
	SDocument doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditSetHold, 2, tasg::opHoldForward, 0)));
	std::string want = user_with(9, "waitPH(4); -forward;");
	want.replace(want.find("waitMS(500);-forward;"), 21, "waitMS(500);");
	CHECK_TEXT(WriteScript(doc), want);
	CHECK(count_of(WriteScript(doc), "-forward") == 1);
	// on again at node 5 (fix round 2: the airborne node 4 takes no items): the -forward of node 2 stays, node 5 gets +forward
	CHECK(apply(doc, MakeEdit(eEditSetHold, 5, tasg::opHoldForward, 1)));
	want.replace(want.find("ground();"), 9, "ground(); +forward;");
	CHECK_TEXT(WriteScript(doc), want);
	// already in that state: no change
	CHECK(apply(doc, MakeEdit(eEditSetHold, 5, tasg::opHoldForward, 1)));
	CHECK_TEXT(WriteScript(doc), want);
}

static void edit_set_zone()
{
	SDocument doc = parse_ok(kUser);
	SEdit e = MakeEdit(eEditSetZone, 6);
	e.zone = doc.items[6].info.zone;                         // the two-corner zone in centre form
	CHECK(apply(doc, e));
	CHECK_TEXT(WriteScript(doc), user_with(10, "zone(305, 5, -145 | 5, 1, 5, 0, 0);+jump;"));
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetZone, 5)));           // waitPH is no zone
}

static void edit_set_value()
{
	SDocument doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditSetValue, 5, 0, 0, 6.f)));
	CHECK_TEXT(WriteScript(doc), user_with(9, "waitPH(6);"));
	CHECK(apply(doc, MakeEdit(eEditSetValue, 0, 0, 0, -35.f)));
	std::string want = user_with(9, "waitPH(6);");
	want.replace(want.find("yaw(-44)"), 8, "yaw(-35)");
	CHECK_TEXT(WriteScript(doc), want);
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetValue, 8, 0, 0, 1.f)));     // airborne() has no number
}

static void edit_set_header()
{
	SDocument doc = parse_ok(kUser);
	CHECK(doc.header.save_name.empty() && doc.header.autostart && doc.header.script_type == "level" && doc.header.level_name == "l05_bar");
	CHECK(apply(doc, MakeEdit(eEditSetHeader, 3, 0, 0, 0.f, "tas_bar_route_a")));
	CHECK_TEXT(WriteScript(doc), user_with(4, "save_name = tas_bar_route_a", true));
	CHECK(doc.header.save_name == "tas_bar_route_a");
	CHECK(apply(doc, MakeEdit(eEditSetHeader, 1, 0, 0, 0.f, "l01_escape")));
	CHECK(apply(doc, MakeEdit(eEditSetHeader, 4, 0, 0, 0.f, "off")));
	std::string want = user_with(4, "save_name = tas_bar_route_a", true);
	want.replace(want.find("l05_bar"), 7, "l01_escape");
	want.replace(want.find("save_name = tas_bar_route_a\r\n") + 29, 0, "autostart = off\r\n");
	CHECK_TEXT(WriteScript(doc), want);
	CHECK(!doc.header.autostart && doc.header.level_name == "l01_escape");
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetHeader, 1, 0, 0, 0.f, "")));    // a level script without level_name is not a script
}

static void edit_set_editor_value()
{
	SDocument doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "version=1")));
	CHECK_TEXT(WriteScript(doc), std::string(kUser) + "\r\n[editor]\r\nversion = 1\r\n");
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "camera_1 = 1,2,3")));
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "version=2")));
	CHECK_TEXT(WriteScript(doc), std::string(kUser) + "\r\n[editor]\r\nversion = 2\r\ncamera_1 = 1,2,3\r\n");
	CHECK(doc.editor.size() == 2 && doc.editor[0].first == "version" && doc.editor[0].second == "2" && doc.editor[1].second == "1,2,3");
}

static void edit_set_label()
{
	SDocument doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditSetLabel, 2, 0, 0, 0.f, "timer")));
	CHECK_TEXT(WriteScript(doc), user_with(9, ";@ label=\"timer\"", true));
	CHECK(apply(doc, MakeEdit(eEditSetLabel, 1, 0, 0, 0.f, "")));
	CHECK_TEXT(WriteScript(doc), user_with(9, ";@ label=\"timer\"", true).replace(std::string(kUser).find(";@ label"), 23, ""));
	CHECK(apply(doc, MakeEdit(eEditSetLabel, 2, 0, 0, 0.f, "renamed")));
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	CHECK(nodes[2].label == "renamed" && nodes[1].label.empty());
	CHECK(count_of(WriteScript(doc), ";@") == 1);
}

static void edit_replace_text()
{
	SDocument doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditReplaceText, 9, 1, 0, 0.f, "waitPH(5);\nuse;")));
	CHECK_TEXT(WriteScript(doc), user_with(9, "waitPH(5);\r\nuse;"));
	CHECK(!ApplyEdit(doc, MakeEdit(eEditReplaceText, 1, 1, 0, 0.f, "script_type = nothing")));
}

static const char* const kJumpLine = "+jump;airborne();-jump;ground();waitPH(4);\r\n";

static void jump_compound()
{
	SDocument doc = parse_ok(kUser);
	std::vector<SNode> nodes;
	std::vector<SJump> jumps;
	BuildNodes(doc, nodes);
	FindJumps(doc, nodes, jumps);
	CHECK(jumps.size() == 1);
	if (jumps.size() == 1)
		CHECK(jumps[0].node == 3 && jumps[0].item_plus_jump == 7 && jumps[0].item_airborne == 8 && jumps[0].item_minus_jump == 9 && jumps[0].item_ground == 10 && jumps[0].item_wait_after == -1);
	const std::string head = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\ntas_strafebot 0;\r\nwaitPH(1);\r\n";
	doc = parse_ok(head + kJumpLine);
	BuildNodes(doc, nodes);
	FindJumps(doc, nodes, jumps);
	CHECK(jumps.size() == 1 && jumps[0].node == 1 && jumps[0].item_wait_after == 6 && !jumps[0].strafed && jumps[0].side == -1);
	doc = parse_ok(head + "+jump;-jump;airborne();ground();\r\n");
	BuildNodes(doc, nodes);
	FindJumps(doc, nodes, jumps);
	CHECK(jumps.empty());
	doc = parse_ok(head + "+jump;airborne();-jump;use;ground();\r\n");
	BuildNodes(doc, nodes);
	FindJumps(doc, nodes, jumps);
	CHECK(jumps.empty());
	doc = parse_ok(head);
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 1, 0, 0, 4.f, "")));
	CHECK_TEXT(WriteScript(doc), head + "+jump; airborne(); -jump; ground(); waitPH(4)\r\n");
	BuildNodes(doc, nodes);
	FindJumps(doc, nodes, jumps);
	CHECK(jumps.size() == 1);
}

static std::string strafe_script(int jumps, bool pinned)
{
	std::string s = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n";
	if (pinned) s += "tas_strafebot 0;\r\n";
	s += "waitPH(1);\r\n";
	for (int i = 0; i < jumps; ++i) s += kJumpLine;
	return s;
}

static void jumps_of(const SDocument& doc, std::vector<SJump>& jumps)
{
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	FindJumps(doc, nodes, jumps);
}

static int jump_count_of(const SDocument& doc)
{
	std::vector<SJump> j;
	jumps_of(doc, j);
	return (int)j.size();
}

static void strafebot_wrapping()
{
	std::vector<SJump> j;
	// three strafed jumps and a plain one after a pinned tas_strafebot 0
	SDocument doc = parse_ok(strafe_script(4, true));
	jumps_of(doc, j);
	CHECK(j.size() == 4);
	if (j.size() != 4) return;
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, j[0].node, 1, -1)));
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, j[1].node, 1, -1)));
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, j[2].node, 1, -1)));
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, j[3].node, 0, -1)));
	std::string want = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\ntas_strafebot 0;\r\nwaitPH(1);\r\n"
		"tas_strafebot 1; +jump;airborne();-jump;ground();waitPH(4);\r\n" + std::string(kJumpLine) + kJumpLine
		+ "tas_strafebot 0; +jump;airborne();-jump;ground();waitPH(4);\r\n";
	CHECK_TEXT(WriteScript(doc), want);
	jumps_of(doc, j);
	CHECK(j.size() == 4 && j[0].strafed && j[1].strafed && j[2].strafed && !j[3].strafed);

	// the script ends after the three strafed jumps: no closing token
	doc = parse_ok(strafe_script(3, true));
	jumps_of(doc, j);
	for (int i = 0; i < 3; ++i) CHECK(apply(doc, MakeEdit(eEditSetStrafebot, j[i].node, 1, -1)));
	CHECK(count_of(WriteScript(doc), "tas_strafebot 1") == 1 && count_of(WriteScript(doc), "tas_strafebot 0") == 1);
	// the middle one plain: off from the middle one, on again from the third
	jumps_of(doc, j);
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, j[1].node, 0, -1)));
	jumps_of(doc, j);
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, j[2].node, 1, -1)));
	want = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\ntas_strafebot 0;\r\nwaitPH(1);\r\n"
		"tas_strafebot 1; +jump;airborne();-jump;ground();waitPH(4);\r\n"
		"tas_strafebot 0; +jump;airborne();-jump;ground();waitPH(4);\r\n"
		"tas_strafebot 1; +jump;airborne();-jump;ground();waitPH(4);\r\n";
	CHECK_TEXT(WriteScript(doc), want);
	jumps_of(doc, j);
	CHECK(j.size() == 3 && j[0].strafed && !j[1].strafed && j[2].strafed);
	// un-strafing all leaves only the pin
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, j[0].node, 0, -1)));
	jumps_of(doc, j);
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, j[2].node, 0, -1)));
	CHECK_TEXT(WriteScript(doc), strafe_script(3, true));

	// side: written once with the first change
	doc = parse_ok(strafe_script(2, true));
	jumps_of(doc, j);
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, j[0].node, 1, 2, 0.f, "", 0)));
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, j[1].node, 1, 2, 0.f, "", 0)));
	CHECK(count_of(WriteScript(doc), "tas_strafebot_side 2") == 1);
	jumps_of(doc, j);
	CHECK(j.size() == 2 && j[1].strafed && j[1].side == 2);

	// unpinned, ambient on: the change is written at its node, no pin at the head of the script (Q2 of play test 2)
	doc = parse_ok(strafe_script(1, false));
	jumps_of(doc, j);
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, j[0].node, 0, -1, 1.f, "", 0)));
	want = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nwaitPH(1);\r\n"
		"tas_strafebot 0; +jump;airborne();-jump;ground();waitPH(4);\r\n";
	CHECK_TEXT(WriteScript(doc), want);
	// pinning by hand (fix round 2: a pin writes both parts, c = side)
	doc = parse_ok(strafe_script(1, false));
	CHECK(apply(doc, MakeEdit(eEditPinStrafebot, 0, 0)));
	CHECK_TEXT(WriteScript(doc), "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\ntas_strafebot 0; tas_strafebot_side 0; waitPH(1);\r\n" + std::string(kJumpLine));
	CHECK(apply(doc, MakeEdit(eEditPinStrafebot, 0, 1, 2)));
	CHECK_TEXT(WriteScript(doc), "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\ntas_strafebot 1; tas_strafebot_side 2; waitPH(1);\r\n" + std::string(kJumpLine));

	// a strafed jump inserted into a plain run: on for it, off again for the next one
	doc = parse_ok(strafe_script(1, true));
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 0, 1, 1, 4.f, "", 0)));
	jumps_of(doc, j);
	CHECK(j.size() == 2 && j[0].strafed && j[0].side == 1 && !j[1].strafed);
}

static void jump_with_keys()
{
	const std::string head = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\ntas_strafebot 0;\r\nwaitPH(1);\r\n";
	SDocument doc = parse_ok(head);
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 1, 0, 0, 4.f, "!forward moveright")));
	CHECK_TEXT(WriteScript(doc), head + "+forward; +moveright; +jump; airborne(); -jump; ground(); -forward; -moveright; waitPH(4)\r\n");
	std::vector<SJump> j;
	jumps_of(doc, j);
	CHECK(j.size() == 1 && j[0].node == 1);
	std::vector<SNode> nodes;
	std::vector<SNodeState> st;
	BuildNodes(doc, nodes);
	DeriveStates(doc, nodes, st);
	CHECK(st.back().holds == 0);
	doc = parse_ok(head);
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 1, 0, 0, 4.f, "forward moveright")));
	CHECK_TEXT(WriteScript(doc), head + "+forward; +moveright; +jump; airborne(); -jump; ground(); waitPH(4)\r\n");
	BuildNodes(doc, nodes);
	DeriveStates(doc, nodes, st);
	CHECK(st.back().holds == ((1u << (tasg::opHoldForward - 1)) | (1u << (tasg::opHoldMoveRight - 1))));
	CHECK(!ApplyEdit(doc, MakeEdit(eEditInsertJump, 1, 0, 0, 4.f, "!forward nokey")));
}

static void timer_split()
{
	const std::string head = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n";
	SDocument doc = parse_ok(head + "waitPH(100);use;\r\n");
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 0, 0, 1, 0.f, "waitPH(30)")));
	CHECK_TEXT(WriteScript(doc), head + "waitPH(30)\r\nwaitPH(70);use;\r\n");
	// a count larger than the timer's is refused, not clamped (Task 20 of plan 2, E-M4); other kinds are not touched
	doc = parse_ok(head + "waitPH(10);\r\n");
	CHECK(!ApplyEdit(doc, MakeEdit(eEditInsertNode, 0, 0, 1, 0.f, "waitPH(30)")));
	CHECK_TEXT(WriteScript(doc), head + "waitPH(10);\r\n");
	doc = parse_ok(head + "waitMS(100);\r\n");
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 0, 0, 1, 0.f, "waitPH(30)")));
	CHECK_TEXT(WriteScript(doc), head + "waitPH(30)\r\nwaitMS(100);\r\n");
	doc = parse_ok(head + "waitPH(100);\r\n");
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 0, 0, 0, 0.f, "waitPH(30)")));
	CHECK_TEXT(WriteScript(doc), head + "waitPH(30)\r\nwaitPH(100);\r\n");
}

static int wait_item_of_value(const SDocument& doc, float value)
{
	for (size_t i = 0; i < doc.items.size(); ++i)
		if (doc.items[i].info.opcode == tasg::opWaitPH && doc.items[i].info.value == value) return (int)i;
	return -1;
}

// E-M3, E-M4 (Task 20 of plan 2): a placing and the removal after it (the world layer's edits: an
// eEditInsertNode that may split the line before a take-off run and shorten the next waitPH, then the
// give-back eEditSetValue and eEditDeleteNode) leave the text byte for byte. A line split for the new
// node is joined again when the node goes; the argument of a wait keeps its spelling (its blanks, and
// its decimals while the value needs no more), and a value set to what it is changes nothing; a cost
// larger than the wait is refused, not clamped.
static void place_and_remove_keep_the_text()
{
	const std::string head = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n";
	// The take-off run shares the line of the wait of node 1: the new node splits it, and its removal joins it.
	const std::string run = head + "+forward\r\nwaitPH(5); +jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(20)\r\n";
	SDocument doc = parse_ok(run);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 1, 0, 0, 0.f, "zone(1,2,3|1,1,1,0,0)")));
	CHECK_TEXT(WriteScript(doc), head + "+forward\r\nwaitPH(5);\r\nzone(1, 2, 3 | 1, 1, 1, 0, 0); +jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(20)\r\n");
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 2)));
	CHECK_TEXT(WriteScript(doc), run);
	// Fix round 1 of Task 20: the blanks the split took from the line (none, two, a tab) come back with the join.
	const char* const blanks[3] = { "", "  ", "\t" };
	for (int k = 0; k < 3; ++k) {
		const std::string spaced = head + "+forward\r\nwaitPH(5);" + blanks[k] + "+jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(20)\r\n";
		doc = parse_ok(spaced);
		CHECK(apply(doc, MakeEdit(eEditInsertNode, 1, 0, 0, 0.f, "zone(1,2,3|1,1,1,0,0)")));
		CHECK_TEXT(WriteScript(doc), head + "+forward\r\nwaitPH(5);\r\nzone(1, 2, 3 | 1, 1, 1, 0, 0); +jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(20)\r\n");
		CHECK(apply(doc, MakeEdit(eEditDeleteNode, 2)));
		CHECK_TEXT(WriteScript(doc), spaced);
	}
	// Fix round 2 of Task 20: the split line stays marked while the line above changes. When the wait above
	// goes and its emptied line with it, the line above is one the split never touched ("+forward", no
	// ";"): the gate's removal leaves the lines apart and keeps every token, with a run that begins with a
	// function and with one that begins with +jump.
	const char* const runs[2] = { "yaw(90); +jump", "+jump" };
	for (int k = 0; k < 2; ++k) {
		const std::string tail = std::string(runs[k]) + "; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(20)\r\n";
		doc = parse_ok(head + "+forward\r\nwaitPH(5); " + tail);
		CHECK(apply(doc, MakeEdit(eEditInsertNode, 1, 0, 0, 0.f, "zone(1,2,3|1,1,1,0,0)")));
		CHECK(apply(doc, MakeEdit(eEditDeleteNode, 1)));
		CHECK_TEXT(WriteScript(doc), head + "+forward\r\nzone(1, 2, 3 | 1, 1, 1, 0, 0); " + tail);
		CHECK(apply(doc, MakeEdit(eEditDeleteNode, 1)));
		CHECK_TEXT(WriteScript(doc), head + "+forward\r\n" + tail);
		for (size_t i = 0; i < doc.items.size(); ++i) CHECK(doc.items[i].kind != eItemRaw);
	}
	// A user's own layout with the split's bytes, not made by a split, stays as it is.
	const std::string own =head + "+forward\r\nwaitPH(5);\r\nwaitPH(7); +jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(20)\r\n";
	doc = parse_ok(own);
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 2)));
	CHECK_TEXT(WriteScript(doc), head + "+forward\r\nwaitPH(5);\r\n+jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(20)\r\n");
	// The spelling of a wait's argument: the gate takes 4 steps of WAITPH( 10.0 ), the removal gives them back.
	const std::string spelled = head + "+forward\r\nWAITPH( 10.0 )\r\nwaitPH(3)\r\n";
	doc = parse_ok(spelled);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 0, 0, 2, 4.f, "zone(1,2,3|1,1,1,0,0)")));
	CHECK(WriteScript(doc).find("WAITPH( 6.0 )") != std::string::npos);
	int item = wait_item_of_value(doc, 6.f);
	CHECK(item >= 0);
	if (item >= 0) CHECK(apply(doc, MakeEdit(eEditSetValue, item, 0, 0, 10.f)));
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 1)));
	CHECK_TEXT(WriteScript(doc), spelled);
	doc = parse_ok(spelled);
	item = wait_item_of_value(doc, 10.f);
	CHECK(item >= 0);
	if (item >= 0) CHECK(apply(doc, MakeEdit(eEditSetValue, item, 0, 0, 10.f)));
	CHECK_TEXT(WriteScript(doc), spelled);
	// A cost larger than the wait that gives it up.
	const std::string short_wait = head + "+forward\r\nwaitPH(2)\r\n";
	doc = parse_ok(short_wait);
	CHECK(!ApplyEdit(doc, MakeEdit(eEditInsertNode, 0, 0, 2, 5.f, "zone(1,2,3|1,1,1,0,0)")));
	CHECK(!ApplyEdit(doc, MakeEdit(eEditInsertNode, 0, 0, 1, 0.f, "waitPH(5)")));
	CHECK_TEXT(WriteScript(doc), short_wait);
}

static void ten_edits(SDocument& doc, CHistory& h)
{
	SEdit e[10] = {
		MakeEdit(eEditInsertNode, 1, 0, 0, 0.f, "waitMS(20)"), MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "use"), MakeEdit(eEditSetValue, 6, 0, 0, 7.f),
		MakeEdit(eEditSetValue, 0, 0, 0, -10.f), MakeEdit(eEditSetHeader, 3, 0, 0, 0.f, "s"), MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "version=1"),
		MakeEdit(eEditSetLabel, 3, 0, 0, 0.f, "x"), MakeEdit(eEditSetHold, 3, tasg::opHoldForward, 0), MakeEdit(eEditDeleteNode, 1), MakeEdit(eEditMoveNode, 1, 3),
	};
	for (int i = 0; i < 10; ++i) {
		h.Record(doc);
		CHECK(apply(doc, e[i]));
	}
}

static void undo_redo()
{
	SDocument doc = parse_ok(kUser);
	CHistory h;
	CHECK(!h.CanUndo() && !h.CanRedo());
	ten_edits(doc, h);
	const std::string edited = WriteScript(doc);
	CHECK(edited != kUser);
	int undos = 0;
	while (h.Undo(doc)) ++undos;
	CHECK(undos == 10);
	CHECK(WriteScript(doc) == kUser);
	int redos = 0;
	while (h.Redo(doc)) ++redos;
	CHECK(redos == 10);
	CHECK(WriteScript(doc) == edited);
	// a group of three edits is one step
	h.Clear();
	doc = parse_ok(kUser);
	h.BeginGroup();
	for (int i = 0; i < 3; ++i) { h.Record(doc); CHECK(apply(doc, MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "use"))); }
	h.EndGroup();
	CHECK(count_of(WriteScript(doc), "use") == 3);
	CHECK(h.Undo(doc) && WriteScript(doc) == kUser && !h.CanUndo() && h.CanRedo());
	CHECK(h.Redo(doc) && count_of(WriteScript(doc), "use") == 3);
	// a new edit after an undo drops the redo steps
	CHECK(h.Undo(doc));
	h.Record(doc);
	CHECK(apply(doc, MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "drop")));
	CHECK(!h.CanRedo());
}

// CancelGroup: the cancelled group leaves neither an undo nor a redo step, and the redo history is
// again the one from before the group; a group that recorded nothing reports so and changes nothing.
static void cancel_group()
{
	SDocument doc = parse_ok(kUser);
	CHistory h;
	h.Record(doc);
	CHECK(apply(doc, MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "use")));
	h.Record(doc);
	CHECK(apply(doc, MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "use")));
	CHECK(h.Undo(doc) && count_of(WriteScript(doc), "use") == 1 && h.CanRedo());
	// an outer group of two nested ones, two changes, cancelled: one undo step left, the redo step back
	const SDocument begin = doc;
	h.BeginGroup();
	h.BeginGroup();
	h.Record(doc);
	CHECK(apply(doc, MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "drop")));
	h.EndGroup();
	h.Record(doc);
	CHECK(apply(doc, MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "drop")));
	CHECK(count_of(WriteScript(doc), "drop") == 2 && !h.CanRedo());
	CHECK(h.CancelGroup());
	doc = begin;
	CHECK(h.CanRedo() && h.Redo(doc) && count_of(WriteScript(doc), "use") == 2 && count_of(WriteScript(doc), "drop") == 0);
	CHECK(h.Undo(doc) && h.Undo(doc) && WriteScript(doc) == kUser && !h.CanUndo());
	// the depth is reset: a Record after the cancel opens a step of its own
	CHECK(h.Redo(doc));
	h.Record(doc);
	CHECK(apply(doc, MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "drop")));
	const std::string one_drop = WriteScript(doc);
	h.Record(doc);
	CHECK(apply(doc, MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "drop")));
	CHECK(h.Undo(doc) && WriteScript(doc) == one_drop);
	// a group without a change: false, the history as it was (redo kept)
	CHECK(h.CanRedo());
	h.BeginGroup();
	CHECK(!h.CancelGroup());
	CHECK(h.CanRedo() && h.CanUndo() && WriteScript(doc) == one_drop);
	// no open group: false
	CHECK(!h.CancelGroup());
	// Clear forgets the redo history kept at the begin of a group
	h.BeginGroup();
	h.Record(doc);
	CHECK(apply(doc, MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "drop")));
	h.Clear();
	CHECK(!h.CancelGroup() && !h.CanUndo() && !h.CanRedo());
}

static void compile(const SDocument& doc, tasg::SProgram& p)
{
	p = tasg::SProgram();
	tasg::CompileTokens(EventSource(doc), "test", 0, p, 0, 0, 0);
}

static void compiled_cells_follow_edits()
{
	tasg::SProgram p;
	SDocument doc = parse_ok(kUser);
	compile(doc, p);
	CHECK(p.cells.size() == 13 && p.cells[5].opcode == tasg::opWaitPH && p.cells[5].value == 4.f);
	// wait count 4 to 6
	CHECK(apply(doc, MakeEdit(eEditSetValue, 5, 0, 0, 6.f)));
	compile(doc, p);
	CHECK(p.cells.size() == 13 && p.cells[5].opcode == tasg::opWaitPH && tasg::detail::float_bits(p.cells[5].value) == 0x40C00000u);
	// yaw -35
	CHECK(apply(doc, MakeEdit(eEditSetValue, 0, 0, 0, -35.f)));
	compile(doc, p);
	CHECK(p.cells[0].opcode == tasg::opYawAbsolute && tasg::detail::float_bits(p.cells[0].value) == tasg::detail::float_bits(-35.f));
	// +moveright at node 2: a cell right after the wait
	CHECK(apply(doc, MakeEdit(eEditAddItem, 2, -1, 0, 0.f, "+moveright")));
	compile(doc, p);
	CHECK(p.cells.size() == 14 && p.cells[6].opcode == tasg::opHoldMoveRight && p.cells[6].value == 1.f);
	// forward off at node 2: the release moves from the last node to node 2
	CHECK(apply(doc, MakeEdit(eEditSetHold, 2, tasg::opHoldForward, 0)));
	compile(doc, p);
	CHECK(p.cells.size() == 14 && p.cells[7].opcode == tasg::opHoldForward && p.cells[7].value == 0.f && p.cells[13].opcode == tasg::opWaitMS);
	// the two-corner zone in centre form: the same zone bits
	tasg::SProgram before = p;
	SEdit e = MakeEdit(eEditSetZone, 8);
	e.zone = doc.items[8].info.zone;
	CHECK(doc.items[8].info.opcode == tasg::opWaitZone);
	CHECK(apply(doc, e));
	compile(doc, p);
	CHECK(tasg::FirstDifferentCell(before, p) == -1);
	// a moved zone: zone table entry 1 has the new centre
	e.zone.center.x = 400.f;
	CHECK(apply(doc, e));
	compile(doc, p);
	CHECK(p.zones.size() == 2 && p.zones[1].center.x == 400.f && tasg::FirstDifferentCell(before, p) == 8);
}

static void new_script()
{
	tasg::SZone z;
	CHECK(tasg::ParseZoneText("zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)", z));
	SDocument doc = NewScript("level", "l05_bar", &z, "tas_bar_route_a", 0);
	const std::string want = "[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)\r\n"
		"save_name = tas_bar_route_a\r\n\r\n[script_event]\r\ntas_strafebot 0\r\n\r\n[editor]\r\nversion = 1\r\n";
	CHECK_TEXT(WriteScript(doc), want);
	CHECK(!doc.read_only && doc.default_eol == "\r\n" && doc.header.has_start_zone && doc.items.size() == 1);
	SDocument again;
	CHECK(ParseScript(want, "x", again) && !again.read_only);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 0, 0, 0, 0.f, "waitPH(1)")));
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 1, 1, 0, 4.f, "forward", 0)));
	CHECK_TEXT(WriteScript(doc), "[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)\r\n"
		// Task 16: no pin is added at the head; the jump writes its side with its on token
		"save_name = tas_bar_route_a\r\n\r\n[script_event]\r\ntas_strafebot 0\r\nwaitPH(1)\r\ntas_strafebot 1; tas_strafebot_side 0; +forward; +jump; airborne(); -jump; ground(); waitPH(4)\r\n\r\n[editor]\r\nversion = 1\r\n");
	doc = NewScript("extended", 0, 0, 0, -1);
	CHECK_TEXT(WriteScript(doc), "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n\r\n[editor]\r\nversion = 1\r\n");
	CHECK(apply(doc, MakeEdit(eEditAddItem, 0, -1, 0, 0.f, "use")));
	CHECK_TEXT(WriteScript(doc), "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nuse\r\n\r\n[editor]\r\nversion = 1\r\n");
}

static void line_endings_kept()
{
	// LF file, no final newline: an edit keeps both
	const std::string lf = "[script_stats]\nscript_type = extended\n\n[script_event]\nwaitMS(1)\nwaitMS(2)";
	SDocument doc = parse_ok(lf);
	CHECK(doc.default_eol == "\n");
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 2, 0, 0, 0.f, "waitMS(3)")));
	CHECK_TEXT(WriteScript(doc), lf + "\nwaitMS(3)");
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 3)));
	CHECK_TEXT(WriteScript(doc), lf);
}

// The lines of a text, without their line ends.
static std::vector<std::string> split_lines(const std::string& text)
{
	std::vector<std::string> out;
	size_t at = 0;
	for (;;)
	{
		const size_t end = text.find("\r\n", at);
		if (end == std::string::npos) { out.push_back(text.substr(at)); break; }
		out.push_back(text.substr(at, end - at));
		at = end + 2;
	}
	return out;
}

// ExportScriptText: the keys that speak of the saved text are kept or emptied, the save name is added when
// the header has none.
static void export_script_text()
{
	SDocument doc = parse_ok(kUser);
	const char* const keys[] = { "verified_hash", "verified_ticks", "verified_finish", "verified_env", "verified_pace", "verified_script", "verified_save" };
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "version=1")));
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "camera_1=1,2,3")));
	for (int i = 0; i < 7; ++i)
		CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, std::string(keys[i]) + "=" + (char)('a' + i))));
	const std::string text = WriteScript(doc);
	CHECK_TEXT(ExportScriptText(doc, true, ""), text);
	CHECK_TEXT(WriteScript(doc), text);                       // the document itself is not changed
	const std::string bare = ExportScriptText(doc, false, "");
	const std::vector<std::string> a = split_lines(text), b = split_lines(bare);
	CHECK(a.size() == b.size());
	int changed = 0;
	for (size_t i = 0; i < a.size() && i < b.size(); ++i)
	{
		if (a[i] == b[i]) continue;
		CHECK(a[i].compare(0, 9, "verified_") == 0 && b[i].compare(0, 9, "verified_") == 0);
		++changed;
	}
	CHECK(changed == 7);
	SDocument again;
	CHECK(ParseScript(bare, "test", again));
	for (int i = 0; i < 7; ++i)
		for (size_t k = 0; k < again.editor.size(); ++k)
			if (again.editor[k].first == keys[i]) CHECK(again.editor[k].second.empty());
	bool version_kept = false, camera_kept = false;
	for (size_t k = 0; k < again.editor.size(); ++k)
	{
		if (again.editor[k].first == "version" && again.editor[k].second == "1") version_kept = true;
		if (again.editor[k].first == "camera_1" && again.editor[k].second == "1,2,3") camera_kept = true;
	}
	CHECK(version_kept && camera_kept);
	// The save name: added when the header has none, left alone when it has one.
	const std::string named = ExportScriptText(doc, true, "tas_x");
	CHECK(named != text && named.find("save_name = tas_x") != std::string::npos);
	CHECK_TEXT(ExportScriptText(doc, true, ""), text);
	SDocument has = parse_ok(kUser);
	CHECK(apply(has, MakeEdit(eEditSetHeader, 3, 0, 0, 0.f, "tas_a")));
	CHECK_TEXT(ExportScriptText(has, false, "tas_b"), WriteScript(has));
}

// The start world keys (plan 2026-12-03-tas-loot-live-vs-true, W1; core/TasEdStartWorld.h): written as [editor]
// values, they read back as written and parse into what was formatted; an export without the verification empties
// them together with the verified_ keys, and keeps every other key.
static void start_world_keys()
{
	SDocument doc = parse_ok(kUser);
	SStartWorldHeader h = { kStartWorldVersion, 0xC381A96Au, 0x0BADF00Du, 2, 3 };
	SStartObj corpse = { "rad_stalker_dead", true, 0x7ABFC7D5u, true, 0x98AB9B57u };
	SStartObj door = { "rad_door_01", false, 0, true, 0x12345678u };
	SStartActor actor = { 23.4567f, 6, 0xDEADBEEFu, 1.0f };
	std::vector<std::pair<std::string, std::string> > env;
	env.push_back(std::make_pair(std::string("tas_radar_exo_loot"), std::string("on")));
	env.push_back(std::make_pair(std::string("g_game_difficulty"), std::string("gd master")));
	const std::string env_text = FormatStartEnv(env);
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "version=1")));
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "verified_hash=1884E390")));
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "start_world=" + FormatStartWorld(h))));
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, StartObjKey(0) + "=" + FormatStartObj(corpse))));
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, StartObjKey(1) + "=" + FormatStartObj(door))));
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "start_actor=" + FormatStartActor(actor))));
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "start_env=" + env_text)));
	const std::string text = WriteScript(doc);
	CHECK(text.find("start_world = 1 C381A96A 0BADF00D 2 3\r\n") != std::string::npos);
	CHECK(text.find("start_obj_0 = rad_stalker_dead 7ABFC7D5 98AB9B57\r\n") != std::string::npos);
	CHECK(text.find("start_obj_1 = rad_door_01 - 12345678\r\n") != std::string::npos);
	CHECK(text.find("start_actor = 23.4567 6 DEADBEEF 1.0000\r\n") != std::string::npos);
	CHECK(text.find("g_game_difficulty=gd_master") != std::string::npos);
	SDocument back;
	CHECK(ParseScript(text, "test", back) && !back.read_only);
	CHECK_TEXT(WriteScript(back), text);
	std::string world, obj0, obj1, actor_text, env_back;
	for (size_t k = 0; k < back.editor.size(); ++k)
	{
		if (back.editor[k].first == "start_world") world = back.editor[k].second;
		if (back.editor[k].first == "start_obj_0") obj0 = back.editor[k].second;
		if (back.editor[k].first == "start_obj_1") obj1 = back.editor[k].second;
		if (back.editor[k].first == "start_actor") actor_text = back.editor[k].second;
		if (back.editor[k].first == "start_env") env_back = back.editor[k].second;
	}
	SStartWorldHeader h2;
	CHECK(ParseStartWorld(world, h2) && h2.save_hash == h.save_hash && h2.token_hash == h.token_hash && h2.count == 2 && h2.skipped == 3);
	SStartObj o0, o1;
	CHECK(ParseStartObj(obj0, o0) && o0.name == corpse.name && o0.has_pose && o0.pose == corpse.pose && o0.has_shell && o0.shell == corpse.shell);
	CHECK(ParseStartObj(obj1, o1) && o1.name == door.name && !o1.has_pose && o1.has_shell && o1.shell == door.shell);
	SStartActor a2;
	CHECK(ParseStartActor(actor_text, a2) && a2.items == 6 && a2.inv_hash == 0xDEADBEEFu && StartActorDifference(a2, actor).empty());
	CHECK(env_back == env_text && StartEnvDifference(env_back, env_text).empty());
	// Cleared with the verification: the export without it empties the five start keys and verified_hash, nothing else.
	const std::string bare = ExportScriptText(doc, false, "");
	SDocument cleared;
	CHECK(ParseScript(bare, "test", cleared));
	int emptied = 0, kept = 0;
	for (size_t k = 0; k < cleared.editor.size(); ++k)
	{
		const std::string& key = cleared.editor[k].first;
		if (IsStartWorldKey(key) || key == "verified_hash") { CHECK(cleared.editor[k].second.empty()); ++emptied; }
		else if (key == "version" && cleared.editor[k].second == "1") ++kept;
	}
	CHECK(emptied == 6 && kept == 1);
	CHECK_TEXT(ExportScriptText(doc, true, ""), text);
}

// The run check keys (plan 2026-12-03-tas-loot-live-vs-true, R; core/TasEdRunCheck.h): written as [editor] values, they
// read back and parse into what was formatted; an export without the verification empties them with the start_* keys
// and the verified_ keys, and keeps every other key.
static void run_check_keys()
{
	SDocument doc = parse_ok(kUser);
	SRunHash rh;
	rh.hash = 0xDC35C5E3u; rh.records = 1719; rh.token_hash = 0x825C764Cu; rh.save_hash = 0xC381A96Au; rh.unvouched = 1343;
	SRunExtra ex;
	ex.weight = 11.4660f; ex.items = 31; ex.belt = 2; ex.inv_hash = 0x01234567u; ex.bag = 0x540950A3u;
	std::vector<unsigned> prefix;
	prefix.push_back(0xAAAAAAAAu); prefix.push_back(0x0000BEEFu);
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "version=1")));
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "verified_hash=DC35C5E3")));
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "start_world=1 C381A96A 825C764C 0 0")));
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "run_hash=" + FormatRunHash(rh))));
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "run_extra=" + FormatRunExtra(ex))));
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "run_blocks=" + FormatRunBlocks(kRunBlockSize, prefix))));
	const std::string text = WriteScript(doc);
	CHECK(text.find("run_hash = DC35C5E3 1719 825C764C C381A96A 1343\r\n") != std::string::npos);
	CHECK(text.find("run_extra = 11.4660 31 2 01234567 540950A3\r\n") != std::string::npos);
	CHECK(text.find("run_blocks = 100 AAAAAAAA 0000BEEF\r\n") != std::string::npos);
	SDocument back;
	CHECK(ParseScript(text, "test", back) && !back.read_only);
	CHECK_TEXT(WriteScript(back), text);
	std::string h_text, e_text, b_text;
	for (size_t k = 0; k < back.editor.size(); ++k)
	{
		if (back.editor[k].first == "run_hash") h_text = back.editor[k].second;
		if (back.editor[k].first == "run_extra") e_text = back.editor[k].second;
		if (back.editor[k].first == "run_blocks") b_text = back.editor[k].second;
	}
	SRunHash h2;
	CHECK(ParseRunHash(h_text, h2) && h2.hash == rh.hash && h2.records == 1719 && h2.token_hash == rh.token_hash && h2.save_hash == rh.save_hash && h2.unvouched == 1343);
	SRunExtra e2;
	CHECK(ParseRunExtra(e_text, e2) && RunExtraDifference(e2, ex).empty() && e2.items == 31 && e2.belt == 2 && e2.bag == ex.bag);
	SRunBlocks b2;
	CHECK(ParseRunBlocks(b_text, b2) && b2.block == 100 && b2.prefix == prefix);
	// Without an unvouching notice the fifth field is '-'.
	rh.unvouched = -1;
	CHECK(FormatRunHash(rh) == "DC35C5E3 1719 825C764C C381A96A -");
	CHECK(ParseRunHash(FormatRunHash(rh), h2) && h2.unvouched == -1);
	// Cleared with the start keys: the export without the verification empties them, nothing else.
	const std::string bare = ExportScriptText(doc, false, "");
	SDocument cleared;
	CHECK(ParseScript(bare, "test", cleared));
	int emptied = 0, kept = 0;
	for (size_t k = 0; k < cleared.editor.size(); ++k)
	{
		const std::string& key = cleared.editor[k].first;
		if (IsStartWorldKey(key) || key == "verified_hash") { CHECK(cleared.editor[k].second.empty()); ++emptied; }
		else if (key == "version" && cleared.editor[k].second == "1") ++kept;
	}
	CHECK(emptied == 5 && kept == 1);
	CHECK(IsStartWorldKey("run_hash") && IsStartWorldKey("RUN_EXTRA") && IsStartWorldKey("run_blocks") && !IsStartWorldKey("run_x"));
	CHECK_TEXT(ExportScriptText(doc, true, ""), text);
}

// ---- fix round 1 ----

static const char* const kPinnedHead = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\ntas_strafebot 0;\r\nwaitPH(1);\r\n";

static void set_hold_on_jump_node_keeps_the_compound()
{
	SDocument doc = parse_ok(std::string(kPinnedHead) + kJumpLine);
	CHECK(apply(doc, MakeEdit(eEditSetHold, 1, tasg::opHoldMoveRight, 1)));
	CHECK_TEXT(WriteScript(doc), std::string(kPinnedHead) + "+moveright; +jump;airborne();-jump;ground();waitPH(4);\r\n");
	std::vector<SJump> j;
	jumps_of(doc, j);
	CHECK(j.size() == 1);
	// adding at the end of the node, and moving an item there, also stays before +jump
	CHECK(apply(doc, MakeEdit(eEditAddItem, 1, -1, 0, 0.f, "use")));
	CHECK(apply(doc, MakeEdit(eEditMoveItem, 0, 1, -1)));        // tas_strafebot 0 to the end of node 1
	// fix round 2: +moveright is part of the take-off run, so use and the moved token go before it (the strafebot token joins the run)
	CHECK_TEXT(WriteScript(doc), "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nwaitPH(1);\r\nuse; tas_strafebot 0; +moveright; +jump;airborne();-jump;ground();waitPH(4);\r\n");
	jumps_of(doc, j);
	CHECK(j.size() == 1);
	// the jump hold itself on the compound's node is refused
	std::string error;
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetHold, 1, tasg::opHoldJump, 0), &error) && !error.empty());
	// fix round 2: a new jump or wait after the airborne() or ground() node goes after the jump's last node
	SDocument copy = doc;
	CHECK(apply(copy, MakeEdit(eEditInsertJump, 2, 0, 0, 4.f, "")) && jump_count_of(copy) == 2);
	copy = doc;
	CHECK(apply(copy, MakeEdit(eEditInsertNode, 3, 0, 0, 0.f, "waitMS(5)")) && jump_count_of(copy) == 1);
	// after the +jump node: the new node goes before that +jump, the compound stays
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 1, 0, 0, 0.f, "waitMS(5)")));
	jumps_of(doc, j);
	CHECK(j.size() == 1 && j[0].node == 2);
}

static void insert_strafed_jump_restores_state_after_it()
{
	std::vector<SJump> j;
	// unpinned, ambient on: Task 16: no pin; the existing jump keeps the ambient state (no token decides
	// it), the new one is wrapped with its own on token, no off token
	SDocument doc = parse_ok(strafe_script(1, false));
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 4, 1, 0, 4.f, "", 1)));
	jumps_of(doc, j);
	CHECK(j.size() == 2 && !j[0].strafed && j[0].side < 0 && j[1].strafed && j[1].side == 0);
	if (j.size() != 2) printf("%s\n", WriteScript(doc).c_str());
	CHECK(count_of(WriteScript(doc), "tas_strafebot 1") == 1 && count_of(WriteScript(doc), "tas_strafebot 0") == 0);
	// pinned 0: on before the new jump, off after it; the jumps around it stay plain
	doc = parse_ok(strafe_script(2, true));
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 4, 1, 0, 4.f, "", 0)));
	jumps_of(doc, j);
	CHECK(j.size() == 3 && !j[0].strafed && j[1].strafed && !j[2].strafed);
	CHECK(count_of(WriteScript(doc), "tas_strafebot 1") == 1 && count_of(WriteScript(doc), "tas_strafebot 0") == 2);
	// inside a strafed stretch: a strafed jump adds no token, a plain one is off before and on after
	doc = parse_ok(strafe_script(2, true));
	jumps_of(doc, j);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[0].node, 1, 0, 0.f, "", 0)));
	jumps_of(doc, j);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[1].node, 1, 0, 0.f, "", 0)));
	const std::string stretch = WriteScript(doc);
	CHECK(count_of(stretch, "tas_strafebot 1") == 1);
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 4, 1, 0, 4.f, "", 0)));
	jumps_of(doc, j);
	CHECK(j.size() == 3 && j[0].strafed && j[1].strafed && j[2].strafed);
	CHECK(count_of(WriteScript(doc), "tas_strafebot 1") == 1 && count_of(WriteScript(doc), "tas_strafebot 0") == 1);
	doc = parse_ok(stretch);
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 4, 0, 0, 4.f, "", 0)));
	jumps_of(doc, j);
	CHECK(j.size() == 3 && j[0].strafed && !j[1].strafed && j[2].strafed);
	CHECK(count_of(WriteScript(doc), "tas_strafebot 1") == 2 && count_of(WriteScript(doc), "tas_strafebot 0") == 2);
	// a mid-script toggle without a pin at node 0 counts as unpinned
	doc = parse_ok(strafe_script(1, false) + "waitPH(10);tas_strafebot 0;\r\n");
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 0, 1, 0, 4.f, "", 0)));
	jumps_of(doc, j);
	CHECK(j.size() == 2 && j[0].strafed && !j[1].strafed);
}

static void set_jump_strafed_single_edit()
{
	std::vector<SJump> j;
	SDocument doc = parse_ok(strafe_script(3, true));
	jumps_of(doc, j);
	for (int i = 0; i < 3; ++i) { jumps_of(doc, j); CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[i].node, 1, 0, 0.f, "", 0))); }
	CHECK(count_of(WriteScript(doc), "tas_strafebot 1") == 1);
	jumps_of(doc, j);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[1].node, 0, 0, 0.f, "", 0)));
	// fix round 2: the plain jump is off before and on after its landing; Task 16: the side is not
	// pinned, the first jump writes it (ambient d = 0) with its on token
	const std::string want = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\ntas_strafebot 0;\r\nwaitPH(1);\r\n"
		"tas_strafebot 1; tas_strafebot_side 0; +jump;airborne();-jump;ground();waitPH(4);\r\n"
		"tas_strafebot 0; +jump;airborne();-jump;ground(); tas_strafebot 1;waitPH(4);\r\n"
		"+jump;airborne();-jump;ground();waitPH(4);\r\n";
	CHECK_TEXT(WriteScript(doc), want);
	jumps_of(doc, j);
	CHECK(j.size() == 3 && j[0].strafed && !j[1].strafed && j[2].strafed && j[2].side == 0);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[1].node, 1, 0, 0.f, "", 0)));
	CHECK(count_of(WriteScript(doc), "tas_strafebot 1") == 1 && count_of(WriteScript(doc), "tas_strafebot 0") == 1);
	jumps_of(doc, j);
	CHECK(j.size() == 3 && j[0].strafed && j[1].strafed && j[2].strafed);
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetJumpStrafed, 2, 1, 0)));      // node 2 holds no +jump
}

static void ambient_unknown_is_refused()
{
	// Task 16: an unknown ambient refuses where the state has to be restored after the jump (a jump follows)
	SDocument doc = parse_ok(strafe_script(2, false));
	const std::string before = WriteScript(doc);
	std::vector<SJump> j;
	jumps_of(doc, j);
	std::string error;
	CHECK(!ApplyEdit(doc, MakeEdit(eEditInsertJump, 1, 1, 0, 4.f, "", -1), &error) && !error.empty());
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetJumpStrafed, j[0].node, 1, 0, 0.f, "", -1), &error) && !error.empty());
	CHECK(WriteScript(doc) == before);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[0].node, 1, 0, 0.f, "", 0)));
	CHECK(count_of(WriteScript(doc), "tas_strafebot 0") == 1 && count_of(WriteScript(doc), "tas_strafebot 1") == 1);
}

static void move_node_keeps_missing_final_newline()
{
	const std::string lf = "[script_stats]\nscript_type = extended\n\n[script_event]\nwaitMS(1)\nwaitMS(2)\nwaitMS(3)";
	SDocument doc = parse_ok(lf);
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 1, 3)));
	CHECK_TEXT(WriteScript(doc), "[script_stats]\nscript_type = extended\n\n[script_event]\nwaitMS(2)\nwaitMS(3)\nwaitMS(1)");
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 3, 0)));
	CHECK_TEXT(WriteScript(doc), lf);
}

// ---- fix round 2: one definition of a jump ----

static const char* const kHead0 = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n";
static const char* const kPin00 = "tas_strafebot 0; tas_strafebot_side 0;\r\n";
static const char* const kGate = "zone(1, 2, 3 | 1, 1, 1, 0, 0)";

// The user's chain form: a pin, waitPH(1), then n lines +jump;airborne();-jump;ground();waitPH(4);
static std::string chain(int n, const char* pin = kPin00)
{
	std::string s = std::string(kHead0) + pin + "waitPH(1);\r\n";
	for (int i = 0; i < n; ++i) s += kJumpLine;
	return s;
}

static std::string jump_states(const SDocument& doc)       // "on/side" of every jump
{
	std::vector<SNode> nodes;
	std::vector<SNodeState> st;
	std::vector<SJump> j;
	BuildNodes(doc, nodes);
	DeriveStates(doc, nodes, st);
	FindJumps(doc, nodes, j);
	std::string s;
	for (size_t k = 0; k < j.size(); ++k) {
		char b[32];
		sprintf(b, "%s%d/%d", k ? " " : "", st[j[k].node].strafebot, st[j[k].node].strafebot_side);
		s += b;
	}
	return s;
}

static int jump_count(const SDocument& doc)
{
	std::vector<SJump> j;
	jumps_of(doc, j);
	return (int)j.size();
}

static bool refused_with(SDocument& doc, const SEdit& e, const char* text)
{
	const std::string before = WriteScript(doc);
	std::string error;
	const bool refused = !ApplyEdit(doc, e, &error);
	if (refused && text && error != text) printf("  error was: %s\n", error.c_str());
	return refused && WriteScript(doc) == before && (!text || error == text);
}

static void jump_definition()
{
	std::vector<SJump> j;
	std::vector<SNode> nodes;
	SDocument doc = parse_ok(chain(5));
	BuildNodes(doc, nodes);
	jumps_of(doc, j);
	CHECK(j.size() == 5);
	for (size_t k = 0; k < j.size(); ++k) {
		CHECK(j[k].node == 1 + 3 * (int)k && j[k].node_last == j[k].node + 3 && j[k].item_wait_after == nodes[j[k].node + 3].wait_item);
		CHECK(j[k].first_landing_release == j[k].end_landing_release && j[k].first_takeoff_item == j[k].item_plus_jump);
		if (k > 0) CHECK(j[k].node == j[k - 1].node_last);
	}
	// a jump on the landing tick
	doc = parse_ok(std::string(kHead0) + "waitPH(1);+jump;airborne();-jump;ground();-forward;+jump;airborne();-jump;ground();\r\n");
	jumps_of(doc, j);
	CHECK(j.size() == 2);
	if (j.size() == 2)
		CHECK(j[0].node == 1 && j[1].node == 3 && j[0].node_last == 3 && j[0].item_wait_after == -1 && j[0].end_landing_release - j[0].first_landing_release == 1
			&& j[1].first_takeoff_item == j[0].end_landing_release && j[1].node_last == 5);
	// anything else on the airborne node: no jump; anything on the ground node: a jump
	doc = parse_ok(std::string(kHead0) + "waitPH(1);+jump;airborne();-jump;+forward;ground();\r\n");
	CHECK(jump_count(doc) == 0);
	doc = parse_ok(std::string(kHead0) + "waitPH(1);+jump;airborne();-jump;ground();-forward;use;-back;\r\n");
	jumps_of(doc, j);
	CHECK(j.size() == 1 && j[0].end_landing_release - j[0].first_landing_release == 1);
	// take-off runs: holds on, functions and strafebot tokens before +jump
	doc = parse_ok(std::string(kHead0) + "waitPH(1);use;yaw(-35); tas_strafebot 1; +forward; +jump;airborne();-jump;ground();\r\n");
	jumps_of(doc, j);
	CHECK(j.size() == 1 && j[0].item_plus_jump - j[0].first_takeoff_item == 3);
	doc = parse_ok(std::string(kHead0) + "waitPH(1);use; +forward; +jump;airborne();-jump;ground();\r\n");
	jumps_of(doc, j);
	CHECK(j.size() == 1 && j[0].item_plus_jump - j[0].first_takeoff_item == 1);
	// the pin is never part of a run
	doc = parse_ok(std::string(kHead0) + "tas_strafebot 0; tas_strafebot_side 0; +jump;airborne();-jump;ground();\r\n");
	jumps_of(doc, j);
	CHECK(j.size() == 1 && j[0].node == 0 && j[0].first_takeoff_item == 2 && j[0].item_plus_jump == 2);
	int which = -1, value = -1;
	CHECK(StrafebotToken(doc.items[0], which, value) && which == 0 && value == 0);
	CHECK(StrafebotToken(doc.items[1], which, value) && which == 1 && value == 0);
	CHECK(!StrafebotToken(doc.items[2], which, value));
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, 0, 1, 2)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + "tas_strafebot 0; tas_strafebot_side 0; tas_strafebot 1; tas_strafebot_side 2; +jump;airborne();-jump;ground();\r\n");
	jumps_of(doc, j);
	CHECK(j.size() == 1 && j[0].strafed && j[0].side == 2 && j[0].first_takeoff_item == 2);
	// a waitPH after the landing is the jump's only when it holds nothing of its own
	doc = parse_ok(std::string(kHead0) + "waitPH(1);+jump;airborne();-jump;ground();waitPH(4);-forward;\r\n");
	jumps_of(doc, j);
	CHECK(j.size() == 1 && j[0].item_wait_after == -1 && j[0].node_last == 3);
	doc = parse_ok(std::string(kHead0) + "waitPH(1);+jump;airborne();-jump;ground();waitPH(4);+jump;airborne();-jump;ground();\r\n");
	BuildNodes(doc, nodes);
	jumps_of(doc, j);
	CHECK(j.size() == 2 && j[0].item_wait_after == nodes[4].wait_item && j[0].node_last == 4 && j[1].node == 4);
}

static void insert_node_after_jump_in_a_chain()
{
	const std::string want = std::string(kHead0) + kPin00 + "waitPH(1);\r\n" + kJumpLine + kGate + "\r\n" + kJumpLine + kJumpLine + kJumpLine + kJumpLine;
	const int at[3] = { 4, 2, 3 };              // jump 1's wait after landing, airborne node, ground node
	for (int i = 0; i < 3; ++i) {
		SDocument doc = parse_ok(chain(5));
		CHECK(apply(doc, MakeEdit(eEditInsertNode, at[i], 0, 0, 0.f, kGate)));
		CHECK_TEXT(WriteScript(doc), want);
		std::vector<SJump> j;
		jumps_of(doc, j);
		CHECK(j.size() == 5 && j[0].node_last == 4 && j[1].node == 5);
	}
}

// Fix round 1 of Task 16 of plan 2: a wait put into a jump's air (eEditInsertNode, b = 1, after its
// airborne node) stands between its -jump and its ground(). That jump is no compound any more, every
// other jump stays one, nothing else of the text changes, and the history undoes it in one step.
static void insert_node_into_a_jumps_air()
{
	const std::string base = chain(3);
	// nodes: 0 pin, 1 waitPH(1) + jump 0's +jump, 2, 3, 4 its wait + jump 1's +jump, 5 airborne, 6 ground, 7 wait + jump 2's +jump, 8, 9, 10
	SDocument doc = parse_ok(base);
	CHistory history;
	history.Record(doc);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 5, 1, 0, 0.f, kGate)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(1);\r\n" + kJumpLine + "+jump;airborne();-jump; " + kGate + ";ground();waitPH(4);\r\n" + kJumpLine);
	std::vector<SJump> j;
	jumps_of(doc, j);
	CHECK(j.size() == 2 && j[0].node == 1 && j[1].node == 8);
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	CHECK(nodes.size() == 12 && doc.items[nodes[6].wait_item].info.opcode == tasg::opWaitZone && doc.items[nodes[7].wait_item].info.opcode == tasg::opWaitGround);
	CHECK(history.Undo(doc) && WriteScript(doc) == base);
	// A timer the same way; c = 1 shortens nothing there (the node after it is ground()).
	doc = parse_ok(base);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 2, 1, 1, 0.f, "waitPH(7)")));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(1);\r\n" + "+jump;airborne();-jump; waitPH(7);ground();waitPH(4);\r\n" + kJumpLine + kJumpLine);
	// Only a jump's airborne node takes it; without b = 1 the airborne node still means the jump's end.
	const int refused[4] = { 1, 3, 4, 6 };
	for (int i = 0; i < 4; ++i) {
		doc = parse_ok(base);
		std::string error;
		CHECK(!ApplyEdit(doc, MakeEdit(eEditInsertNode, refused[i], 1, 0, 0.f, kGate), &error) && WriteScript(doc) == base);
	}
	doc = parse_ok(base);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 5, 0, 0, 0.f, kGate)) && jump_count_of(doc) == 3);
	// The last jump of a chain: its air takes the gate and gives it back.
	doc = parse_ok(base);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 8, 1, 0, 0.f, kGate)) && jump_count_of(doc) == 2);
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(1);\r\n" + kJumpLine + kJumpLine + "+jump;airborne();-jump; " + kGate + ";ground();waitPH(4);\r\n");
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 9)) && WriteScript(doc) == base && jump_count_of(doc) == 3);
	// A strafed jump with explicit tokens (K's tas_strafebot 1 before it and its restore after it): no token is touched.
	const std::string strafed = std::string(kHead0) + kPin00 + "waitPH(1);\r\ntas_strafebot 1; tas_strafebot_side 0; +jump;airborne();-jump;ground();tas_strafebot 0;waitPH(4);\r\n" + kJumpLine;
	doc = parse_ok(strafed);
	const std::string states_before = jump_states(doc);
	CHECK(jump_count_of(doc) == 2);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 2, 1, 0, 0.f, kGate)) && jump_count_of(doc) == 1);
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(1);\r\ntas_strafebot 1; tas_strafebot_side 0; +jump;airborne();-jump; " + kGate + ";ground();tas_strafebot 0;waitPH(4);\r\n" + kJumpLine);
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 3)) && WriteScript(doc) == strafed && jump_states(doc) == states_before);
}

// Fix round 2: c = 2 with b = 0: the next node's waitPH gives up the ticks the new wait costs.
static void insert_node_shortens_the_next_timer()
{
	const std::string base = std::string(kHead0) + kPin00 + "waitPH(10);\r\nwaitPH(8);\r\n";
	SDocument doc = parse_ok(base);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 1, 0, 2, 3.f, "waitMS(30)")));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(10);\r\nwaitMS(30)\r\nwaitPH(5);\r\n");
	doc = parse_ok(base);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 1, 0, 2, 3.f, kGate)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(10);\r\n" + kGate + "\r\nwaitPH(5);\r\n");
	// a following wait that is no waitPH is not touched
	doc = parse_ok(std::string(kHead0) + kPin00 + "waitPH(10);\r\nwaitMS(80);\r\n");
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 1, 0, 2, 3.f, kGate)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(10);\r\n" + kGate + "\r\nwaitMS(80);\r\n");
	// Fix round 3: c = 3 shortens a following waitMS by value milliseconds, and no waitPH
	doc = parse_ok(std::string(kHead0) + kPin00 + "waitPH(10);\r\nwaitMS(80);\r\n");
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 1, 0, 3, 30.f, kGate)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(10);\r\n" + kGate + "\r\nwaitMS(50);\r\n");
	doc = parse_ok(base);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 1, 0, 3, 30.f, kGate)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(10);\r\n" + kGate + "\r\nwaitPH(8);\r\n");
}

// Fix round 2: what stands in a jump's air can be taken out again (delete, move, cut and paste),
// and the text is the one before it was put there.
static void air_element_taken_out_again()
{
	const std::string base = chain(3);
	const char* const things[2] = { kGate, "waitPH(7)" };
	for (int e = 0; e < 2; ++e) {
		SDocument doc = parse_ok(base);
		CHistory history;
		history.Record(doc);
		CHECK(apply(doc, MakeEdit(eEditInsertNode, 5, 1, 0, 0.f, things[e])));
		const std::string placed = WriteScript(doc);
		CHECK(jump_count_of(doc) == 2);
		// delete: the jump is a compound again, byte for byte the text before the placing
		history.Record(doc);
		CHECK(apply(doc, MakeEdit(eEditDeleteNode, 6)));
		CHECK_TEXT(WriteScript(doc), base);
		CHECK(jump_count_of(doc) == 3);
		CHECK(history.Undo(doc) && WriteScript(doc) == placed && jump_count_of(doc) == 2);
		CHECK(history.Redo(doc) && WriteScript(doc) == base && jump_count_of(doc) == 3);
		// move out of the air, to the end and to before the first jump: the jump is a compound again
		const int targets[2] = { 11, 1 };
		for (int t = 0; t < 2; ++t) {
			doc = parse_ok(base);
			CHECK(apply(doc, MakeEdit(eEditInsertNode, 5, 1, 0, 0.f, things[e])));
			CHistory moves;
			moves.Record(doc);
			CHECK(apply(doc, MakeEdit(eEditMoveNode, 6, targets[t])));
			CHECK(jump_count_of(doc) == 3);
			CHECK(WriteScript(doc) != base && WriteScript(doc).find(things[e]) != std::string::npos);
			CHECK(moves.Undo(doc) && WriteScript(doc) == placed && jump_count_of(doc) == 2);
		}
		// cut and paste elsewhere: the delete, then the insertion after another node
		doc = parse_ok(base);
		CHECK(apply(doc, MakeEdit(eEditInsertNode, 5, 1, 0, 0.f, things[e])));
		CHECK(apply(doc, MakeEdit(eEditDeleteNode, 6)));
		CHECK(WriteScript(doc) == base);
		CHECK(apply(doc, MakeEdit(eEditInsertNode, 1, 0, 0, 0.f, things[e])) && jump_count_of(doc) == 3);
	}
	// Fix round 3: the only wait in a broken jump's air moved to where it is (or one row up, directly
	// after the take-off node) leaves the jump broken and is no refusal.
	{
		SDocument doc = parse_ok(base);
		CHECK(apply(doc, MakeEdit(eEditInsertNode, 5, 1, 0, 0.f, kGate)));
		const std::string placed = WriteScript(doc);
		CHECK(apply(doc, MakeEdit(eEditMoveNode, 6, 6)) && WriteScript(doc) == placed && jump_count_of(doc) == 2);
		CHECK(apply(doc, MakeEdit(eEditMoveNode, 6, 5)) && WriteScript(doc) == placed && jump_count_of(doc) == 2);
	}
	// Two things in one jump's air: deleting one of them leaves the jump broken, as before.
	SDocument two = parse_ok(base);
	CHECK(apply(two, MakeEdit(eEditInsertNode, 5, 1, 0, 0.f, kGate)));
	CHECK(apply(two, MakeEdit(eEditInsertNode, 6, 0, 0, 0.f, "waitPH(2)")) && jump_count_of(two) == 2);
	CHECK(apply(two, MakeEdit(eEditDeleteNode, 6)) && jump_count_of(two) == 2);
	CHECK(apply(two, MakeEdit(eEditDeleteNode, 6)) && WriteScript(two) == base && jump_count_of(two) == 3);
	// A node that is no jump's air stays as it was: deleting one next to a compound jump changes no jump.
	SDocument plain = parse_ok(std::string(kHead0) + kPin00 + "waitPH(1);\r\nwaitPH(5);\r\n" + kJumpLine);
	CHECK(apply(plain, MakeEdit(eEditDeleteNode, 2)) && jump_count_of(plain) == 1);
}

// Fix round 2: a place in a jump's wait after landing splits that wait (b = 2, c = 2, value = the
// ticks the new wait costs): the sum of the ticks stays, the jump stays a compound.
static void insert_node_into_the_wait_after_landing()
{
	const std::string base = chain(3);
	// nodes: 0 pin, 1 waitPH(1) + jump 0's +jump, 2 airborne, 3 ground, 4 its wait + jump 1's +jump, 5, 6, 7 ...
	SDocument doc = parse_ok(base);
	CHistory history;
	history.Record(doc);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 3, 2, 2, 2.f, kGate)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(1);\r\n+jump;airborne();-jump;ground(); " + kGate + ";waitPH(2);\r\n" + kJumpLine + kJumpLine);
	CHECK(jump_count_of(doc) == 3);
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	CHECK(nodes.size() == 12 && doc.items[nodes[4].wait_item].info.opcode == tasg::opWaitZone && doc.items[nodes[5].wait_item].info.opcode == tasg::opWaitPH && doc.items[nodes[5].wait_item].info.value == 2.f);
	CHECK(history.Undo(doc) && WriteScript(doc) == base);
	// a timer of either kind: the wait after landing is shortened by the ticks the timer costs
	const char* const timers[2] = { "waitPH(3)", "waitMS(48)" };
	for (int k = 0; k < 2; ++k) {
		doc = parse_ok(base);
		CHECK(apply(doc, MakeEdit(eEditInsertNode, 3, 2, 2, 3.f, timers[k])));
		CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(1);\r\n+jump;airborne();-jump;ground(); " + timers[k] + ";waitPH(1);\r\n" + kJumpLine + kJumpLine);
		CHECK(jump_count_of(doc) == 3);
	}
	// the last jump of a chain, and the jump on a start with its own keys
	doc = parse_ok(base);
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 9, 2, 2, 1.f, "waitPH(1)")) && jump_count_of(doc) == 3);
	// Only a jump's ground node with a wait after landing takes it.
	const int refused[4] = { 1, 2, 4, 5 };
	for (int i = 0; i < 4; ++i) {
		doc = parse_ok(base);
		std::string error;
		CHECK(!ApplyEdit(doc, MakeEdit(eEditInsertNode, refused[i], 2, 2, 1.f, kGate), &error) && WriteScript(doc) == base);
	}
}

static void insert_before_a_jump_moves_its_run()
{
	const std::string head = std::string(kHead0) + kPin00;
	SDocument doc = parse_ok(head + kGate + "; yaw(-35); tas_strafebot 1; tas_strafebot_side 2; +forward; +jump; airborne(); -jump; ground(); waitPH(4)\r\n");
	CHECK(jump_states(doc) == "1/2");
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 1, 0, 0, 0.f, "waitMS(5)")));
	// +forward holds from node 1 on (the jump does not release it): it is node 1's own key and stays there.
	CHECK_TEXT(WriteScript(doc), head + kGate + "; +forward;\r\nwaitMS(5); yaw(-35); tas_strafebot 1; tas_strafebot_side 2; +jump; airborne(); -jump; ground(); waitPH(4)\r\n");
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	std::vector<SJump> j;
	jumps_of(doc, j);
	CHECK(nodes.size() > 2 && nodes[1].end_item - nodes[1].first_item == 1 && nodes[2].end_item - nodes[2].first_item == 4);
	CHECK(j.size() == 1 && j[0].node == 2 && j[0].strafed && j[0].side == 2 && j[0].first_takeoff_item == nodes[2].first_item);
}

// The play test's P5: a timer after the start node, whose run is the start's own +forward and a strafed
// jump's tokens. The start keeps +forward (and the pin); the timer takes only the jump; a key the jump
// releases on landing (for this jump only) goes with the jump.
static void insert_after_the_start_keeps_its_keys()
{
	SDocument doc = parse_ok(std::string(kHead0) + "tas_strafebot 0; tas_strafebot_side 0;\r\ntas_strafebot 1; +forward; +jump; airborne(); -jump; ground(); waitPH(4)\r\n");
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 0, 0, 1, 0.f, "waitPH(121)", 0)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + "tas_strafebot 0; tas_strafebot_side 0; +forward;\r\nwaitPH(121)\r\ntas_strafebot 1; +jump; airborne(); -jump; ground(); waitPH(4)\r\n");
	std::vector<SNodeState> states;
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	DeriveStates(doc, nodes, states);
	CHECK(!states.empty() && (states[0].holds & (1u << (tasg::opHoldForward - 1))) != 0);
	SDocument only = parse_ok(std::string(kHead0) + "+forward; +moveleft; +jump; airborne(); -jump; ground(); -moveleft; waitPH(4)\r\n");
	CHECK(apply(only, MakeEdit(eEditInsertNode, 0, 0, 0, 0.f, "waitPH(3)")));
	CHECK_TEXT(WriteScript(only), std::string(kHead0) + "+forward; waitPH(3)\r\n+moveleft; +jump; airborne(); -jump; ground(); -moveleft; waitPH(4)\r\n");
}

static void insert_jump_everywhere()
{
	const std::string base = std::string(kHead0) + kPin00 + "waitPH(1);\r\n" + kGate + ";\r\n" + kJumpLine + kJumpLine;
	// nodes: 0 pin, 1 waitPH(1), 2 gate + jump 0's +jump, 3, 4, 5 its wait + jump 1's +jump, 6, 7, 8 its wait
	const int mapped[9] = { 0, 1, 2, 5, 5, 5, 8, 8, 8 };
	for (int a = 0; a < 9; ++a)
		for (int strafed = 0; strafed < 2; ++strafed)
			for (int w = 0; w < 2; ++w) {
				SDocument doc = parse_ok(base);
				std::vector<SNode> nodes;
				std::vector<SJump> before, after;
				BuildNodes(doc, nodes);
				jumps_of(doc, before);
				std::vector<std::vector<std::string> > takeoff;      // tokens of the earlier jumps' take-off nodes
				for (size_t k = 0; k < before.size(); ++k) {
					std::vector<std::string> t;
					if (before[k].node < a && before[k].node != mapped[a])
						for (int i = nodes[before[k].node].wait_item < 0 ? 0 : nodes[before[k].node].wait_item; i < nodes[before[k].node].end_item; ++i) t.push_back(doc_detail::item_text(doc, i));
					takeoff.push_back(t);
				}
				const bool ok = apply(doc, MakeEdit(eEditInsertJump, a, strafed, 2, w ? -1.f : 4.f));
				CHECK(ok);
				if (!ok) continue;
				BuildNodes(doc, nodes);
				jumps_of(doc, after);
				CHECK(after.size() == before.size() + 1);
				int fresh = -1;
				for (size_t k = 0; k < after.size(); ++k) if (after[k].node == mapped[a]) fresh = (int)k;
				CHECK(fresh >= 0);
				for (size_t k = 0; k < after.size(); ++k) {
					if ((int)k == fresh) CHECK(after[k].strafed == (strafed != 0) && (!strafed || after[k].side == 2));
					else CHECK(!after[k].strafed);
				}
				for (size_t k = 0; k < before.size(); ++k) {
					if (takeoff[k].empty()) continue;
					std::vector<std::string> t;
					for (int i = nodes[before[k].node].wait_item < 0 ? 0 : nodes[before[k].node].wait_item; i < nodes[before[k].node].end_item; ++i) t.push_back(doc_detail::item_text(doc, i));
					CHECK(t == takeoff[k]);
				}
				if (g_test_fail) { printf("  a %d strafed %d no wait %d\n%s\n", a, strafed, w, WriteScript(doc).c_str()); return; }
			}
	// the layout
	SDocument doc = parse_ok(chain(2));
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 4, 0, 0, 4.f)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(1);\r\n" + kJumpLine + "+jump; airborne(); -jump; ground(); waitPH(4)\r\n" + kJumpLine);
	doc = parse_ok(chain(2));
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 1, 0, 0, -1.f)));         // before jump 1, no wait: jump 1 takes off on the new jump's landing tick
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(1);\r\n+jump; airborne(); -jump; ground()\r\n" + kJumpLine + kJumpLine);
	std::vector<SJump> j;
	jumps_of(doc, j);
	CHECK(j.size() == 3 && j[0].node == 1 && j[1].node == 3 && j[2].node == 6);
	doc = parse_ok(std::string(kHead0) + kPin00 + "waitPH(1);+jump;airborne();-jump;ground();waitPH(4);\r\n");
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 1, 0, 0, 4.f)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(1);+jump; airborne(); -jump; ground(); waitPH(4); +jump;airborne();-jump;ground();waitPH(4);\r\n");
	CHECK(jump_count(doc) == 2);
}

// A gate, a jump with a key for this jump only (forward), a key that stays held (moveright), a
// landing release of a key the run did not press (back), then a jump that takes off at the first
// one's wait after landing.
static const char* const kDel =
	"waitPH(1);use;+forward;+moveright;+jump;\r\n"      // node 1, items 2-6
	"airborne();-jump;\r\n"                              // node 2, items 7-8
	";@ label=\"landing\"\r\n"
	"ground();-forward;-back;yaw(10);\r\n"               // node 3, items 9-12
	"waitPH(4);+crouch;+jump;\r\n"                       // node 4, items 13-15
	"airborne();-jump;\r\n"                              // node 5, items 16-17
	"ground();-crouch;\r\n"                              // node 6, items 18-19
	"waitPH(2);use;\r\n";                                // node 7, items 20-21

static std::string del_doc() { return std::string(kHead0) + kPin00 + kDel; }

static void delete_node_and_delete_jump()
{
	const std::string head = std::string(kHead0) + kPin00;
	const std::string tail = "airborne();-jump;\r\nground();-crouch;\r\nwaitPH(2);use;\r\n";
	// the jump goes with its own keys; the held key, the foreign release and the next jump's run join the take-off node
	const std::string no_jump = head + "waitPH(1);use;+moveright;\r\n-back;yaw(10);\r\n+crouch;+jump;\r\n" + tail;
	SDocument doc = parse_ok(del_doc());
	CHECK(apply(doc, MakeEdit(eEditDeleteJump, 1)));
	CHECK_TEXT(WriteScript(doc), no_jump);
	CHECK(jump_count(doc) == 1);
	std::vector<SJump> j;
	jumps_of(doc, j);
	CHECK(j.size() == 1 && j[0].node == 1);
	doc = parse_ok(del_doc());
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 2)));               // the airborne node
	CHECK_TEXT(WriteScript(doc), no_jump);
	doc = parse_ok(del_doc());
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 3)));               // the ground node
	CHECK_TEXT(WriteScript(doc), no_jump);
	// deleting the gate before a jump keeps the jump, which then takes off at the node before
	doc = parse_ok(del_doc());
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 1)));
	CHECK_TEXT(WriteScript(doc), head + "+forward;+moveright;+jump;\r\nairborne();-jump;\r\n;@ label=\"landing\"\r\nground();-forward;-back;yaw(10);\r\nwaitPH(4);+crouch;+jump;\r\n" + tail);
	jumps_of(doc, j);
	CHECK(j.size() == 2 && j[0].node == 0);
	// the wait after landing that is the next jump's take-off node: the run joins the ground node
	doc = parse_ok(del_doc());
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 4)));
	CHECK_TEXT(WriteScript(doc), head + "waitPH(1);use;+forward;+moveright;+jump;\r\nairborne();-jump;\r\n;@ label=\"landing\"\r\nground();-forward;-back;yaw(10);\r\n+crouch;+jump;\r\n" + tail);
	jumps_of(doc, j);
	CHECK(j.size() == 2 && j[1].node == 3);
	// an ordinary node
	doc = parse_ok(del_doc());
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 7)));
	std::string want = del_doc();
	want.erase(want.find("waitPH(2);use;\r\n"));
	CHECK_TEXT(WriteScript(doc), want);
	CHECK(refused_with(doc, MakeEdit(eEditDeleteJump, 2), 0));        // not a take-off node
	// a jump on the landing tick: deleting the ground node deletes the first jump, the second takes off at its take-off node
	doc = parse_ok(head + "waitPH(1);+jump;\r\nairborne();-jump;\r\nground();-forward;+jump;\r\nairborne();-jump;\r\nground();\r\n");
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 3)));
	CHECK_TEXT(WriteScript(doc), head + "waitPH(1);\r\n-forward;+jump;\r\nairborne();-jump;\r\nground();\r\n");
	CHECK(jump_count(doc) == 1);
	// deleting the first of three strafed jumps leaves two strafed jumps
	doc = parse_ok(chain(3));
	for (int i = 0; i < 3; ++i) { jumps_of(doc, j); CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[i].node, 1, 2))); }
	CHECK(jump_states(doc) == "1/2 1/2 1/2");
	CHECK(apply(doc, MakeEdit(eEditDeleteJump, 1)));
	// fix round 4: the deleted jump's wrap goes with it, and the next jump is wrapped again
	CHECK_TEXT(WriteScript(doc), head + "waitPH(1);\r\ntas_strafebot 1; tas_strafebot_side 2; +jump;airborne();-jump;ground();waitPH(4);\r\n" + kJumpLine);
	CHECK(jump_states(doc) == "1/2 1/2");
	// deleting a plain jump between strafed ones, and a strafed one between plain ones
	doc = parse_ok(chain(3));
	jumps_of(doc, j);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[1].node, 1, 2)));
	CHECK(jump_states(doc) == "0/0 1/2 0/0");
	CHECK(apply(doc, MakeEdit(eEditDeleteJump, j[1].node)));
	CHECK(jump_states(doc) == "0/0 0/0");
	CHECK_TEXT(WriteScript(doc), chain(2));
}

static void holds_next_to_jumps()
{
	const char* const air = "a jump's airborne node takes no items; put it on the take-off node or after the landing";
	const std::string head = std::string(kHead0) + kPin00;
	// before the take-off run
	SDocument doc = parse_ok(del_doc());
	CHECK(apply(doc, MakeEdit(eEditSetHold, 1, tasg::opHoldMoveLeft, 1)));
	CHECK(apply(doc, MakeEdit(eEditAddItem, 1, -1, 0, 0.f, "use")));
	std::string want = del_doc();
	want.replace(want.find("waitPH(1);use;+forward;"), 23, "waitPH(1);use;use; +moveleft; +forward;");      // +moveleft joined the run, use went before it
	CHECK_TEXT(WriteScript(doc), want);
	CHECK(jump_count(doc) == 2);
	doc = parse_ok(del_doc());
	CHECK(apply(doc, MakeEdit(eEditMoveItem, 12, 1, -1)));              // yaw(10) to the end of node 1: before the run, so it joins the run
	want = del_doc();
	want.replace(want.find("waitPH(1);use;+forward;"), 23, "waitPH(1);use;yaw(10); +forward;");
	want.replace(want.find("-back;yaw(10);"), 14, "-back;");
	CHECK_TEXT(WriteScript(doc), want);
	std::vector<SJump> j;
	jumps_of(doc, j);
	CHECK(j.size() == 2 && j[0].item_plus_jump - j[0].first_takeoff_item == 3);
	// the airborne node takes nothing
	doc = parse_ok(del_doc());
	CHECK(refused_with(doc, MakeEdit(eEditSetHold, 2, tasg::opHoldMoveLeft, 1), air));
	CHECK(refused_with(doc, MakeEdit(eEditAddItem, 2, -1, 0, 0.f, "use"), air));
	CHECK(refused_with(doc, MakeEdit(eEditMoveItem, 3, 2, -1), air));
	// the ground node: a release joins the landing releases, anything else goes after them
	CHECK(apply(doc, MakeEdit(eEditSetHold, 3, tasg::opHoldMoveRight, 0)));
	CHECK(apply(doc, MakeEdit(eEditAddItem, 3, -1, 0, 0.f, "use")));
	want = del_doc();
	want.replace(want.find("ground();-forward;-back;yaw(10);"), 32, "ground();-forward;-back;-moveright; yaw(10); use;");
	CHECK_TEXT(WriteScript(doc), want);
	CHECK(jump_count(doc) == 2);
	// the ground node of a jump on the landing tick: after the releases, before the next run
	doc = parse_ok(head + "waitPH(1);+jump;\r\nairborne();-jump;\r\nground();-forward;+jump;\r\nairborne();-jump;\r\nground();\r\n");
	CHECK(apply(doc, MakeEdit(eEditAddItem, 3, -1, 0, 0.f, "-moveleft")));
	CHECK(apply(doc, MakeEdit(eEditAddItem, 3, -1, 0, 0.f, "use")));
	CHECK_TEXT(WriteScript(doc), head + "waitPH(1);+jump;\r\nairborne();-jump;\r\nground();-forward;-moveleft; use; +jump;\r\nairborne();-jump;\r\nground();\r\n");
	CHECK(jump_count(doc) == 2);
	// the jump hold of a take-off node
	doc = parse_ok(del_doc());
	CHECK(refused_with(doc, MakeEdit(eEditSetHold, 1, tasg::opHoldJump, 0), 0) && refused_with(doc, MakeEdit(eEditSetHold, 1, tasg::opHoldJump, 1), 0));
}

static void guard_refuses_what_breaks_a_jump()
{
	// an item put on the airborne node by explicit position would break the jump: refused, and the error says why
	SDocument doc = parse_ok(del_doc());
	std::string error;
	CHECK(!ApplyEdit(doc, MakeEdit(eEditAddItem, 2, 0, 0, 0.f, "use"), &error) && error.find("jumps") != std::string::npos);
	// a node after a take-off node, appended naively, would split the jump: section 3 puts it before the run
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 1, 0, 0, 0.f, "waitMS(5)")));
	CHECK(jump_count(doc) == 2);
	// no edit kind outside the allowed list changes the count otherwise than it demands
	const std::string docs[3] = { chain(3), del_doc(), std::string(kHead0) + kPin00 + "waitPH(1);+jump;\r\nairborne();-jump;\r\nground();-forward;+jump;\r\nairborne();-jump;\r\nground();\r\n" };
	int tried = 0, applied = 0;
	for (int d = 0; d < 3; ++d) {
		const SDocument base = parse_ok(docs[d]);
		std::vector<SNode> nodes;
		std::vector<SJump> j;
		BuildNodes(base, nodes);
		FindJumps(base, nodes, j);
		const int n = (int)nodes.size(), items = (int)base.items.size();
		std::vector<SEdit> edits;
		for (int a = 0; a < n; ++a) {
			edits.push_back(MakeEdit(eEditInsertNode, a, 0, 0, 0.f, "waitMS(5)"));
			edits.push_back(MakeEdit(eEditInsertNode, a, 0, 1, 0.f, "waitPH(2)"));
			edits.push_back(MakeEdit(eEditDeleteNode, a));
			for (int b = 0; b < n; ++b) edits.push_back(MakeEdit(eEditMoveNode, a, b));
			for (int p = -1; p < 2; ++p) {
				edits.push_back(MakeEdit(eEditAddItem, a, p, 0, 0.f, "use"));
				edits.push_back(MakeEdit(eEditAddItem, a, p, 0, 0.f, "+moveright"));
				edits.push_back(MakeEdit(eEditAddItem, a, p, 0, 0.f, "-forward"));
			}
			const int holds[3] = { tasg::opHoldForward, tasg::opHoldJump, tasg::opHoldMoveRight };
			for (int h = 0; h < 3; ++h) for (int c = 0; c < 2; ++c) edits.push_back(MakeEdit(eEditSetHold, a, holds[h], c));
			for (int b = 0; b < 2; ++b) { edits.push_back(MakeEdit(eEditSetStrafebot, a, b, -1)); edits.push_back(MakeEdit(eEditSetStrafebot, a, b, 2)); }
			edits.push_back(MakeEdit(eEditSetLabel, a, 0, 0, 0.f, "x"));
			for (int b = 0; b < 2; ++b) for (int w = 0; w < 2; ++w) edits.push_back(MakeEdit(eEditInsertJump, a, b, 2, w ? -1.f : 4.f));
			for (int b = 0; b < 2; ++b) for (int c = 0; c < 3; ++c) edits.push_back(MakeEdit(eEditSetJumpStrafed, a, b, c));
			edits.push_back(MakeEdit(eEditDeleteJump, a));
		}
		for (int i = 0; i < items; ++i) { edits.push_back(MakeEdit(eEditSetValue, i, 0, 0, 7.f)); edits.push_back(MakeEdit(eEditSetZone, i)); }
		for (int b = 0; b < 2; ++b) for (int c = 0; c < 3; ++c) edits.push_back(MakeEdit(eEditPinStrafebot, 0, b, c));
		edits.push_back(MakeEdit(eEditSetHeader, 3, 0, 0, 0.f, "s"));
		edits.push_back(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "k=v"));
		for (size_t k = 0; k < edits.size(); ++k) {
			const SEdit& e = edits[k];
			SDocument doc2 = base;
			++tried;
			std::string refusal;
			if (!ApplyEdit(doc2, e, &refusal)) {
				CHECK(WriteScript(doc2) == docs[d]);
				// ordinary edits are handled by the rules, never caught by the guard
				const bool ordinary = e.kind == eEditInsertNode || e.kind == eEditInsertJump || e.kind == eEditMoveNode;
				if (ordinary && refusal.find("refused: the edit would change the number of jumps") == 0)
					printf("  doc %d kind %d a %d b %d: %s\n", d, (int)e.kind, e.a, e.b, refusal.c_str());
				CHECK(!ordinary || refusal.find("refused: the edit would change the number of jumps") != 0);
				continue;
			}
			++applied;
			int want = 0;
			if (e.kind == eEditInsertJump) want = 1;
			else if (e.kind == eEditDeleteJump) want = -1;
			else if (e.kind == eEditDeleteNode)
				for (size_t q = 0; q < j.size(); ++q) if (e.a == j[q].node + 1 || e.a == j[q].node + 2) want = -1;
			const int got = jump_count(doc2) - (int)j.size();
			if (got != want) printf("  doc %d kind %d a %d b %d c %d: count %+d, want %+d\n", d, (int)e.kind, e.a, e.b, e.c, got, want);
			CHECK(got == want);
		}
	}
	CHECK(applied > 100 && applied < tried);
}

static void strafebot_state_with_side()
{
	std::vector<SJump> j;
	const std::string head = std::string(kHead0) + kPin00 + "waitPH(1);\r\n";
	const std::string first = "tas_strafebot 1; tas_strafebot_side 2; +jump;airborne();-jump;ground();waitPH(4);\r\n";
	// pinned (0, 0): three strafed jumps right share one on and no restore at the end
	SDocument doc = parse_ok(chain(3));
	for (int i = 0; i < 3; ++i) { jumps_of(doc, j); CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[i].node, 1, 2))); }
	const std::string three = head + first + kJumpLine + kJumpLine;
	CHECK_TEXT(WriteScript(doc), three);
	CHECK(jump_states(doc) == "1/2 1/2 1/2");
	// a plain jump follows: one restore, both parts
	SDocument doc4 = parse_ok(chain(4));
	for (int i = 0; i < 3; ++i) { jumps_of(doc4, j); CHECK(apply(doc4, MakeEdit(eEditSetJumpStrafed, j[i].node, 1, 2))); }
	CHECK_TEXT(WriteScript(doc4), head + first + kJumpLine + "+jump;airborne();-jump;ground(); tas_strafebot 0; tas_strafebot_side 0;waitPH(4);\r\n" + kJumpLine);
	CHECK(jump_states(doc4) == "1/2 1/2 1/2 0/0");
	// the middle one plain: on, off, on, and no restore after the last jump
	jumps_of(doc, j);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[1].node, 0, 2)));
	CHECK_TEXT(WriteScript(doc), head + first + "tas_strafebot 0; +jump;airborne();-jump;ground(); tas_strafebot 1;waitPH(4);\r\n" + kJumpLine);
	CHECK(jump_states(doc) == "1/2 0/2 1/2");
	// strafed again: the text of the three strafed jumps
	jumps_of(doc, j);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[1].node, 1, 2)));
	CHECK_TEXT(WriteScript(doc), three);
	// pinned (1, 2): a strafed jump with side 2 needs no token
	const char* const pin12 = "tas_strafebot 1; tas_strafebot_side 2;\r\n";
	doc = parse_ok(chain(2, pin12));
	jumps_of(doc, j);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[0].node, 1, 2)));
	CHECK_TEXT(WriteScript(doc), chain(2, pin12));
	CHECK(apply(doc, MakeEdit(eEditInsertJump, j[0].node_last, 1, 2, 4.f)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + pin12 + "waitPH(1);\r\n" + kJumpLine + "+jump; airborne(); -jump; ground(); waitPH(4)\r\n" + kJumpLine);
	// side 1: the side before the jump, side 2 again after it when another jump follows
	doc = parse_ok(chain(2, pin12));
	jumps_of(doc, j);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[0].node, 1, 1)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + pin12 + "waitPH(1);\r\ntas_strafebot_side 1; +jump;airborne();-jump;ground(); tas_strafebot_side 2;waitPH(4);\r\n" + kJumpLine);
	CHECK(jump_states(doc) == "1/1 1/2");
	doc = parse_ok(chain(1, pin12));
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, 1, 1, 1)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + pin12 + "waitPH(1);\r\ntas_strafebot_side 1; +jump;airborne();-jump;ground();waitPH(4);\r\n");
	// unpinned, ambient (1, 2): Task 16: the jump's own tokens, no pin at the head (the last jump restores nothing)
	const std::string unpinned = std::string(kHead0) + "waitPH(1);\r\n" + kJumpLine;
	doc = parse_ok(unpinned);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, 1, 1, 2, 0.f, "", 1 + 2 * 2)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + "waitPH(1);\r\ntas_strafebot 1; tas_strafebot_side 2; +jump;airborne();-jump;ground();waitPH(4);\r\n");
	// unknown ambient: refused where a jump has to restore it (a jump follows), accepted on the last jump
	doc = parse_ok(unpinned + kJumpLine);
	CHECK(refused_with(doc, MakeEdit(eEditSetJumpStrafed, 1, 1, 2, 0.f, "", -1), 0));
	CHECK(refused_with(doc, MakeEdit(eEditInsertJump, 1, 1, 2, 4.f, "", -1), 0));
	doc = parse_ok(unpinned);
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 4, 1, 2, 4.f, "", -1)));
	doc = parse_ok(unpinned);
	CHECK(refused_with(doc, MakeEdit(eEditSetStrafebot, 1, 1, 2, 0.f, "", -1), 0));
}

static void jump_cells(const tasg::SProgram& p, int& on, int& off, int& air, int& ground)
{
	on = off = air = ground = 0;
	for (size_t i = 0; i < p.cells.size(); ++i) {
		if (p.cells[i].opcode == tasg::opHoldJump) (p.cells[i].value != 0.f ? on : off)++;
		else if (p.cells[i].opcode == tasg::opWaitAirborne) ++air;
		else if (p.cells[i].opcode == tasg::opWaitGround) ++ground;
	}
}

static void compiled_cells_after_jump_edits()
{
	tasg::SProgram p;
	int on, off, air, ground;
	std::vector<SJump> j;
	// a gate after jump 1 of the chain
	SDocument doc = parse_ok(chain(5));
	CHECK(apply(doc, MakeEdit(eEditInsertNode, 4, 0, 0, 0.f, kGate)));
	compile(doc, p);
	jump_cells(p, on, off, air, ground);
	CHECK(on == 5 && off == 5 && air == 5 && ground == 5 && p.zones.size() == 1 && p.console_commands.size() == 2);
	// a jump without a wait after jump 1's ground node
	doc = parse_ok(chain(5));
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 3, 0, 0, -1.f)));
	compile(doc, p);
	jump_cells(p, on, off, air, ground);
	CHECK(on == 6 && off == 6 && air == 6 && ground == 6);
	// a deleted jump with its own key
	doc = parse_ok(del_doc());
	CHECK(apply(doc, MakeEdit(eEditDeleteJump, 1)));
	compile(doc, p);
	jump_cells(p, on, off, air, ground);
	int forward = 0;
	for (size_t i = 0; i < p.cells.size(); ++i) if (p.cells[i].opcode == tasg::opHoldForward) ++forward;
	CHECK(on == 1 && off == 1 && air == 1 && ground == 1 && forward == 0);
	// three strafed jumps right and a plain one: the console strings in order
	doc = parse_ok(chain(4));
	for (int i = 0; i < 3; ++i) { jumps_of(doc, j); CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[i].node, 1, 2))); }
	compile(doc, p);
	jump_cells(p, on, off, air, ground);
	const char* const want[6] = { "tas_strafebot 0", "tas_strafebot_side 0", "tas_strafebot 1", "tas_strafebot_side 2", "tas_strafebot 0", "tas_strafebot_side 0" };
	CHECK(on == 4 && off == 4 && air == 4 && ground == 4 && p.console_commands.size() == 6);
	for (size_t i = 0; i < 6 && i < p.console_commands.size(); ++i) CHECK(p.console_commands[i] == want[i]);
	int first_jump = -1, wrap = -1;
	for (int i = 0; i < (int)p.cells.size(); ++i) {
		if (first_jump < 0 && p.cells[i].opcode == tasg::opHoldJump) first_jump = i;
		if (wrap < 0 && p.cells[i].opcode == tasg::opConsoleCommand && p.cells[i].value == 2.f) wrap = i;
	}
	CHECK(wrap >= 0 && wrap + 2 == first_jump);
}

// A pin, a timer, a gate with jump 0, an ordinary timer, a timer with jump 1.
static const char* const kMove =
	"waitPH(1);\r\n"                                                        // node 1
	"zone(1, 2, 3 | 1, 1, 1, 0, 0);+jump;\r\n"                              // node 2 (gate, jump 0 takes off)
	"airborne();-jump;\r\n"                                                 // node 3
	"ground();\r\n"                                                         // node 4
	"waitPH(4);\r\n"                                                        // node 5 (jump 0's wait after landing)
	"waitMS(100);use;\r\n"                                                  // node 6
	"waitPH(2);+jump;airborne();-jump;ground();waitPH(4);\r\n";             // nodes 7-10 (jump 1)

static void move_node_and_move_jump()
{
	const std::string head = std::string(kHead0) + kPin00;
	const std::string base = head + kMove;
	// an ordinary node: its lines move as they are
	SDocument doc = parse_ok(base);
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 6, 1)));
	CHECK_TEXT(WriteScript(doc), head + "waitPH(1);\r\nwaitMS(100);use;\r\nzone(1, 2, 3 | 1, 1, 1, 0, 0);+jump;\r\nairborne();-jump;\r\nground();\r\nwaitPH(4);\r\n"
		"waitPH(2);+jump;airborne();-jump;ground();waitPH(4);\r\n");
	CHECK(jump_count(doc) == 2);
	// a take-off node: the gate moves, its run stays and takes off at the node before
	doc = parse_ok(base);
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 2, 6)));
	CHECK_TEXT(WriteScript(doc), head + "waitPH(1);\r\n+jump;\r\nairborne();-jump;\r\nground();\r\nwaitPH(4);\r\nwaitMS(100);use;\r\nzone(1, 2, 3 | 1, 1, 1, 0, 0)\r\n"
		"waitPH(2);+jump;airborne();-jump;ground();waitPH(4);\r\n");
	std::vector<SJump> j;
	jumps_of(doc, j);
	CHECK(j.size() == 2 && j[0].node == 1);
	// a jump (named by its airborne node) after the ordinary timer; a strafed jump keeps its state
	doc = parse_ok(base);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, 2, 1, 2)));
	CHECK(jump_states(doc) == "1/2 0/0");
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 3, 6)));
	CHECK_TEXT(WriteScript(doc), head + "waitPH(1);\r\nzone(1, 2, 3 | 1, 1, 1, 0, 0);\r\nwaitMS(100);use;\r\n"
		"tas_strafebot 1; tas_strafebot_side 2; +jump; airborne(); -jump; ground(); tas_strafebot 0; tas_strafebot_side 0; waitPH(4)\r\n"
		"waitPH(2);+jump;airborne();-jump;ground();waitPH(4);\r\n");
	CHECK(jump_states(doc) == "1/2 0/0");
	// the last jump, strafed, (named by its ground node) before the first: both keep their states
	doc = parse_ok(base);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, 7, 1, 2)));
	CHECK(jump_states(doc) == "0/0 1/2");
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 9, 1)));
	CHECK_TEXT(WriteScript(doc), head + "waitPH(1);\r\ntas_strafebot 1; tas_strafebot_side 2; +jump; airborne(); -jump; ground(); tas_strafebot 0; tas_strafebot_side 0; waitPH(4)\r\n"
		"zone(1, 2, 3 | 1, 1, 1, 0, 0);+jump;\r\nairborne();-jump;\r\nground();\r\nwaitPH(4);\r\nwaitMS(100);use;\r\nwaitPH(2);\r\n");
	CHECK(jump_states(doc) == "1/2 0/0");
	// b inside a jump means its last node
	doc = parse_ok(base);
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 6, 9)));
	CHECK_TEXT(WriteScript(doc), head + "waitPH(1);\r\nzone(1, 2, 3 | 1, 1, 1, 0, 0);+jump;\r\nairborne();-jump;\r\nground();\r\nwaitPH(4);\r\n"
		"waitPH(2);+jump;airborne();-jump;ground();waitPH(4);\r\nwaitMS(100);use;\r\n");
	// a destination with a run is split before it, the run follows the moved node
	doc = parse_ok(base);
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 6, 7)));
	CHECK_TEXT(WriteScript(doc), head + "waitPH(1);\r\nzone(1, 2, 3 | 1, 1, 1, 0, 0);+jump;\r\nairborne();-jump;\r\nground();\r\nwaitPH(4);\r\n"
		"waitPH(2);\r\nwaitMS(100); use; +jump;airborne();-jump;ground();waitPH(4);\r\n");
	jumps_of(doc, j);
	CHECK(j.size() == 2 && j[1].node == 7);
	// refused
	doc = parse_ok(base);
	CHECK(refused_with(doc, MakeEdit(eEditMoveNode, 0, 3), 0));
	CHECK(refused_with(doc, MakeEdit(eEditMoveNode, 5, 6), "the wait after a landing moves with its jump"));
	CHECK(refused_with(doc, MakeEdit(eEditMoveNode, 3, 4), 0) && refused_with(doc, MakeEdit(eEditMoveNode, 3, 5), 0));
}

// ---- fix round 3 ----

static void cleanup_leaves_user_tokens()
{
	// pin (0, 2); jumps 0 and 1; an ordinary node with tas_strafebot 1 twice; an ordinary node with a
	// redundant tas_strafebot_side 2; jump 2 (strafed by the user's tokens)
	const char* const twice = "\r\nwaitMS(100);tas_strafebot 1; tas_strafebot 1;use;\r\n";
	const char* const side = "\r\nwaitMS(50);tas_strafebot_side 2;use;\r\n";
	const std::string base = std::string(kHead0) + "tas_strafebot 0; tas_strafebot_side 2;\r\nwaitPH(1);\r\n" + kJumpLine + kJumpLine
		+ (twice + 2) + (side + 2) + "waitPH(2);\r\n" + kJumpLine;
	// nodes: 1 T0, 2, 3, 4 T1, 5, 6, 7, 8 twice, 9 side, 10 T2, 11, 12, 13
	struct SCase { SEdit edit; const char* states; };
	const SCase cases[] = {
		{ MakeEdit(eEditInsertJump, 1, 0, 0, 4.f, "", 0), "0/2 0/2 0/2 1/2" },
		{ MakeEdit(eEditInsertJump, 2, 1, 2, 4.f, "", 0), "0/2 1/2 0/2 1/2" },
		{ MakeEdit(eEditDeleteJump, 1, 0, 0, 0.f, "", 0), "0/2 1/2" },
		{ MakeEdit(eEditSetJumpStrafed, 4, 1, 2, 0.f, "", 0), "0/2 1/2 1/2" },
		{ MakeEdit(eEditSetJumpStrafed, 10, 0, 0, 0.f, "", 0), "0/2 0/2 0/2" },
		{ MakeEdit(eEditMoveNode, 2, 9, 0, 0.f, "", 0), "0/2 0/2 1/2" },
	};
	SDocument doc = parse_ok(base);
	CHECK(jump_states(doc) == "0/2 0/2 1/2");
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
		doc = parse_ok(base);
		CHECK(apply(doc, cases[i].edit));
		const std::string got = WriteScript(doc);
		CHECK(count_of(got, twice) == 1 && count_of(got, side) == 1);
		CHECK(got.find(std::string(kHead0) + "tas_strafebot 0; tas_strafebot_side 2;\r\n") == 0);
		CHECK(jump_states(doc) == cases[i].states);
		if (g_test_fail) { printf("  case %d: states %s\n%s\n", (int)i, jump_states(doc).c_str(), got.c_str()); return; }
	}
}

static void labels_survive_moves()
{
	// a jump with labelled airborne, ground and wait-after-landing nodes, moved after node 6
	const char* const labelled = ";@ label=\"air\"\r\nairborne();-jump;\r\n;@ label=\"ground\"\r\nground();\r\n;@ label=\"after\"\r\nwaitPH(4);\r\n";
	const std::string tail = "waitMS(100);use;\r\nwaitPH(2);use;\r\n";
	const std::string docs[2] = {
		std::string(kHead0) + kPin00 + "waitPH(1);\r\nwaitMS(10);\r\n+jump;\r\n" + labelled + tail,     // the run on a line of its own
		std::string(kHead0) + kPin00 + "waitPH(1);\r\nwaitMS(10);+jump;\r\n" + labelled + tail,       // the run after the take-off wait
	};
	int moved = 0;
	for (int d = 0; d < 2; ++d) {
		SDocument doc = parse_ok(docs[d]);
		std::vector<SNode> nodes;
		BuildNodes(doc, nodes);
		CHECK(nodes.size() == 8 && nodes[3].label == "air" && nodes[4].label == "ground" && nodes[5].label == "after");
		const std::string before = WriteScript(doc);
		std::string error;
		if (!ApplyEdit(doc, MakeEdit(eEditMoveNode, 3, 6, 0, 0.f, "", 0), &error)) {
			CHECK(WriteScript(doc) == before);
			CHECK(error == "the label cannot be kept");
			continue;
		}
		++moved;
		BuildNodes(doc, nodes);
		std::vector<SJump> j;
		jumps_of(doc, j);
		CHECK(j.size() == 1);
		if (j.size() != 1) continue;
		const int t = j[0].node;
		CHECK(t + 3 < (int)nodes.size() && nodes[t + 1].label == "air" && nodes[t + 2].label == "ground" && nodes[t + 3].label == "after" && j[0].node_last == t + 3);
		int labels = 0;
		for (size_t k = 0; k < nodes.size(); ++k) if (!nodes[k].label.empty()) ++labels;
		CHECK(labels == 3);
		if (g_test_fail) printf("%s\n", WriteScript(doc).c_str());
	}
	CHECK(moved >= 1);
}

static void structural_edits_do_not_pin()
{
	// MakeEdit's default d is unknown
	CHECK(MakeEdit(eEditDeleteJump, 1).d == -1);
	// no strafebot token: none appears
	const std::string plain = std::string(kHead0) + "waitPH(1);\r\n" + kJumpLine + kJumpLine + "waitMS(100);use;\r\n";
	// nodes: 1 T0, 2, 3, 4 T1, 5, 6, 7, 8 waitMS(100)
	const SEdit edits[3] = { MakeEdit(eEditDeleteJump, 1), MakeEdit(eEditMoveNode, 2, 8), MakeEdit(eEditInsertJump, 8, 0, 0, 4.f) };
	for (int i = 0; i < 3; ++i) {
		SDocument doc = parse_ok(plain);
		CHECK(apply(doc, edits[i]));
		CHECK(count_of(WriteScript(doc), "tas_strafebot") == 0);
		if (g_test_fail) { printf("  edit %d\n%s\n", i, WriteScript(doc).c_str()); return; }
	}
	// a strafed jump written by hand in an unpinned script
	const std::string strafed_line = "tas_strafebot 1; +jump;airborne();-jump;ground(); tas_strafebot 0;waitPH(4);\r\n";
	const std::string hand = std::string(kHead0) + "waitPH(1);\r\n" + kJumpLine + strafed_line + kJumpLine;
	// nodes: 1 T0, 2, 3, 4 T1 (strafed), 5, 6, 7 T2, 8, 9, 10
	SDocument doc = parse_ok(hand);
	CHECK(jump_states(doc) == "-1/-1 1/-1 0/-1");
	// deleting the ambient jump needs no pin: no token changes (fix round 4: the dead refusal branch is gone)
	CHECK(apply(doc, MakeEdit(eEditDeleteJump, 1)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + "waitPH(1);\r\n" + strafed_line + kJumpLine);
	CHECK(jump_states(doc) == "1/-1 0/-1");
	// moving the strafed jump before the first one has to restore an unknown state: refused, or pinned with d
	doc = parse_ok(hand);
	CHECK(refused_with(doc, MakeEdit(eEditMoveNode, 5, 0), "the script is not pinned and the ambient strafebot state is unknown"));
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 5, 0, 0, 0.f, "", 0)));
	CHECK(WriteScript(doc).find(std::string(kHead0) + "tas_strafebot 0\r\n") == 0);       // fix round 4: a pin before items of node 0 is a line of its own
	CHECK(jump_states(doc) == "1/-1 0/-1 0/-1");
	if (g_test_fail) printf("%s\n", WriteScript(doc).c_str());
}

// ---- fix round 4: strafebot tokens protected by where they stood before the edit ----

static const char* const kAmbient = "the script is not pinned and the ambient strafebot state is unknown";

static int count_lines(const SDocument& doc, const std::string& raw)
{
	int n = 0;
	for (size_t i = 0; i < doc.lines.size(); ++i) if (doc.lines[i].raw == raw) ++n;
	return n;
}

static void insert_behind_a_user_token()
{
	// pin (0, 0); jump 0; an ordinary node whose own items end with the user's strafebot tokens; jump 1
	// takes off at the next ordinary node
	struct SUserDoc { const char* line; const char* states; const char* plain; const char* strafed; const char* moved; };
	const SUserDoc docs[2] = {
		{ "waitMS(100);use;tas_strafebot 0;tas_strafebot 0;", "0/0 0/0", "0/0 0/0 0/0", "0/0 1/2 0/0", "0/0 0/0" },
		{ "waitMS(100);use;tas_strafebot 1;", "0/0 1/0", "0/0 0/0 1/0", "0/0 1/2 1/0", "0/0 1/0" },
	};
	// nodes: 1 T0, 2, 3, 4 its wait, 5 the user's node, 6 T1, 7, 8, 9
	for (int u = 0; u < 2; ++u) {
		const std::string base = std::string(kHead0) + kPin00 + "waitPH(1);\r\n" + kJumpLine + docs[u].line + "\r\nwaitMS(200);use;\r\n" + kJumpLine;
		const SEdit edits[3] = { MakeEdit(eEditInsertJump, 5, 0, 0, 4.f), MakeEdit(eEditInsertJump, 5, 1, 2, 4.f), MakeEdit(eEditMoveNode, 2, 5) };
		const char* const states[3] = { docs[u].plain, docs[u].strafed, docs[u].moved };
		SDocument doc = parse_ok(base);
		CHECK(jump_states(doc) == docs[u].states);
		for (int e = 0; e < 3; ++e) {
			doc = parse_ok(base);
			CHECK(apply(doc, edits[e]));
			CHECK(count_lines(doc, docs[u].line) == 1);                     // the user's line, byte for byte
			CHECK(jump_states(doc) == states[e]);
			if (g_test_fail) { printf("  doc %d edit %d: states %s\n%s\n", u, e, jump_states(doc).c_str(), WriteScript(doc).c_str()); return; }
		}
	}
	// the tokens that the new jump needs follow the user's token, they never replace it
	const std::string on = std::string(kHead0) + kPin00 + "waitPH(1);\r\n" + kJumpLine + "waitMS(100);use;tas_strafebot 1;\r\nwaitMS(200);use;\r\n";
	SDocument doc = parse_ok(on + kJumpLine);
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 5, 0, 0, 4.f)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(1);\r\n" + kJumpLine + "waitMS(100);use;tas_strafebot 1;\r\n"
		"tas_strafebot 0; +jump; airborne(); -jump; ground(); tas_strafebot 1; waitPH(4)\r\nwaitMS(200);use;\r\n" + kJumpLine);
	doc = parse_ok(on + kJumpLine);
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 2, 5)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(1);\r\nwaitMS(100);use;tas_strafebot 1;\r\n"
		"tas_strafebot 0; +jump;airborne();-jump;ground(); tas_strafebot 1;waitPH(4);\r\nwaitMS(200);use;\r\n" + kJumpLine);
}

static void plain_jump_behind_an_on_token()
{
	// unpinned; an ordinary node ends with tas_strafebot 1; jump 0 takes off at the next ordinary node
	const std::string head = std::string(kHead0) + "waitPH(1);\r\n";
	const std::string tail = "waitMS(200);use;\r\n" + std::string(kJumpLine);
	const std::string base = head + "waitMS(100);use;tas_strafebot 1;\r\n" + tail;
	const std::string want = head + "waitMS(100);use;tas_strafebot 1;\r\ntas_strafebot 0; +jump; airborne(); -jump; ground(); tas_strafebot 1; waitPH(4)\r\n" + tail;
	for (int d = -1; d <= 0; ++d) {
		SDocument doc = parse_ok(base);
		CHECK(jump_states(doc) == "1/-1");
		CHECK(apply(doc, MakeEdit(eEditInsertJump, 2, 0, 0, 4.f, "", d)));
		CHECK_TEXT(WriteScript(doc), want);             // plain; no pin and no side token
		CHECK(jump_states(doc) == "0/-1 1/-1");
	}
	// the side: another side than the one in force is restored after the landing
	const std::string sided = head + "waitMS(100);use;tas_strafebot 1;tas_strafebot_side 2;\r\n" + tail;
	SDocument doc = parse_ok(sided);
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 2, 1, 1, 4.f)));
	CHECK_TEXT(WriteScript(doc), head + "waitMS(100);use;tas_strafebot 1;tas_strafebot_side 2;\r\n"
		"tas_strafebot_side 1; +jump; airborne(); -jump; ground(); tas_strafebot_side 2; waitPH(4)\r\n" + tail);
	CHECK(jump_states(doc) == "1/1 1/2");
	// the side in force is the unknown ambient one: refused; with d the side is pinned
	doc = parse_ok(base);
	CHECK(refused_with(doc, MakeEdit(eEditInsertJump, 2, 1, 1, 4.f), kAmbient));
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 2, 1, 1, 4.f, "", 1 + 2 * 0)));
	CHECK(count_lines(doc, "waitMS(100);use;tas_strafebot 1;") == 1);
	CHECK(jump_states(doc) == "1/1 1/0");
	if (g_test_fail) printf("%s\n", WriteScript(doc).c_str());
}

static void moved_ambient_jump_keeps_its_state()
{
	// a strafed jump written by hand in an unpinned script; jump 0 runs with the ambient state
	const std::string strafed_line = "tas_strafebot 1; +jump;airborne();-jump;ground(); tas_strafebot 0;waitPH(4);\r\n";
	const std::string hand = std::string(kHead0) + "waitPH(1);\r\n" + kJumpLine + strafed_line + kJumpLine;
	// nodes: 1 T0, 2, 3, 4 T1 (strafed), 5, 6, 7 T2, 8, 9, 10; jump 0 moved behind jump 1, before jump 2
	SDocument doc = parse_ok(hand);
	CHECK(jump_states(doc) == "-1/-1 1/-1 0/-1");
	CHECK(refused_with(doc, MakeEdit(eEditMoveNode, 2, 5), kAmbient));
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 2, 5, 0, 0.f, "", 1)));      // ambient on: jump 0 still runs strafed
	CHECK(jump_states(doc) == "1/-1 1/-1 0/-1");
	if (g_test_fail) printf("%s\n", WriteScript(doc).c_str());
	doc = parse_ok(hand);
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 2, 5, 0, 0.f, "", 0)));      // ambient off: jump 0 still runs plain
	CHECK(jump_states(doc) == "1/-1 0/-1 0/-1");
	// behind a user's tas_strafebot 1, at the end of the script
	const std::string user = std::string(kHead0) + "waitPH(1);\r\n" + kJumpLine + "waitMS(100);tas_strafebot 1;use;\r\nwaitMS(200);use;\r\n";
	// nodes: 1 T0, 2, 3, 4, 5 the user's node, 6
	doc = parse_ok(user);
	CHECK(refused_with(doc, MakeEdit(eEditMoveNode, 2, 6), kAmbient));
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 2, 6, 0, 0.f, "", 0)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + "waitPH(1);\r\nwaitMS(100);tas_strafebot 1;use;\r\nwaitMS(200);use;\r\ntas_strafebot 0; +jump;airborne();-jump;ground();waitPH(4);\r\n");
	CHECK(jump_states(doc) == "0/-1");
	doc = parse_ok(user);
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 2, 6, 0, 0.f, "", 1)));      // ambient on: the state there is already on, the side stays ambient
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + "waitPH(1);\r\nwaitMS(100);tas_strafebot 1;use;\r\nwaitMS(200);use;\r\n" + kJumpLine);
	CHECK(jump_states(doc) == "1/-1");
}

static void deleted_strafed_jump_takes_its_tokens()
{
	const std::string head = std::string(kHead0) + kPin00 + "waitPH(1);\r\n";
	// jump 1 takes off at jump 0's wait after landing; nodes: 1 T0, 2, 3, 4 T1, 5, 6, 7, 8 T2 (waitMS(100)), 9, 10, 11
	const std::string base = head + kJumpLine + kJumpLine + "waitMS(100);use;\r\n" + kJumpLine;
	const std::string want = head + kJumpLine + "waitMS(100);use;\r\n" + kJumpLine;
	const SEdit deletes[3] = { MakeEdit(eEditDeleteJump, 4), MakeEdit(eEditDeleteNode, 5), MakeEdit(eEditDeleteNode, 6) };
	for (int e = 0; e < 3; ++e) {
		SDocument doc = parse_ok(base);
		CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, 4, 1, 2)));
		CHECK(jump_states(doc) == "0/0 1/2 0/0");
		CHECK(apply(doc, deletes[e]));
		CHECK_TEXT(WriteScript(doc), want);
		std::vector<SJump> j;
		jumps_of(doc, j);
		CHECK(j.size() == 2 && j[0].node_last == 4 && j[0].item_wait_after >= 0);     // jump 0 keeps its wait after landing
		CHECK(jump_states(doc) == "0/0 0/0");
	}
	// a user's token in the take-off node stays, the jump's own tokens go
	const std::string user = head + "waitMS(100);tas_strafebot_side 1;use;\r\n" + kJumpLine + kJumpLine;
	// nodes: 1, 2 T1, 3, 4, 5 T2, 6, 7, 8
	SDocument doc = parse_ok(user);
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, 2, 1, 2)));
	CHECK_TEXT(WriteScript(doc), head + "waitMS(100);tas_strafebot_side 1;use;\r\n"
		"tas_strafebot 1; tas_strafebot_side 2; +jump;airborne();-jump;ground(); tas_strafebot 0; tas_strafebot_side 1;waitPH(4);\r\n" + kJumpLine);
	CHECK(apply(doc, MakeEdit(eEditDeleteJump, 2)));
	CHECK_TEXT(WriteScript(doc), head + "waitMS(100);tas_strafebot_side 1;use;\r\n" + kJumpLine);
	CHECK(jump_states(doc) == "0/1");
	// the last jump, strafed: its wrap goes with it
	doc = parse_ok(chain(2));
	CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, 4, 1, 2)));
	CHECK(apply(doc, MakeEdit(eEditDeleteJump, 4)));
	CHECK_TEXT(WriteScript(doc), chain(1));
}

static void move_jump_keeps_lines_between_its_items()
{
	// a jump with lines of its own moves behind a node that has no line of its own: the comment and
	// the blank line between its items stay in the file, in order, and undo gives the bytes back
	const std::string text = std::string(kHead0) + kPin00 + "waitPH(1);\r\n+jump;\r\n; a comment\r\n\r\nairborne();-jump;\r\nground();waitPH(4);\r\nwaitMS(100);use;waitMS(200);use;\r\n";
	SDocument doc = parse_ok(text);
	CHistory h;
	h.Record(doc);
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 2, 5)));
	const std::string out = WriteScript(doc);
	CHECK(out != text);
	CHECK(count_lines(doc, "; a comment") == 1);
	const std::string::size_type c = out.find("\r\n; a comment\r\n\r\n");
	CHECK(c != std::string::npos);
	CHECK(count_of(out, "+jump") == 1 && count_of(out, "waitMS(200)") == 1);
	if (g_test_fail) printf("%s\n", out.c_str());
	CHECK(h.Undo(doc) && WriteScript(doc) == text);
}

static void move_jump_verbatim_exact_text()
{
	// a jump with "; c" and a blank line between its items moves behind a node that has a line of its
	// own: the exact text, and undo gives the bytes back
	const std::string text = std::string(kHead0) + kPin00 + "waitPH(1);\r\n+jump;\r\n; c\r\n\r\nairborne();-jump;\r\nground();waitPH(4);\r\nwaitMS(100);use;\r\nwaitMS(200);use;\r\n";
	SDocument doc = parse_ok(text);
	CHistory h;
	h.Record(doc);
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 2, 6)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(1);\r\nwaitMS(100);use;\r\nwaitMS(200);use;\r\n+jump;\r\n; c\r\n\r\nairborne();-jump;\r\nground();waitPH(4);\r\n");
	CHECK(h.Undo(doc) && WriteScript(doc) == text);
	// the same jump moved to the end of a file without a final newline
	const std::string bare = std::string(kHead0) + kPin00 + "waitPH(1);\r\n+jump;\r\n; c\r\n\r\nairborne();-jump;\r\nground();waitPH(4);\r\nwaitMS(100);use;\r\nwaitMS(200);use;";
	doc = parse_ok(bare);
	CHistory h2;
	h2.Record(doc);
	CHECK(apply(doc, MakeEdit(eEditMoveNode, 2, 6)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + kPin00 + "waitPH(1);\r\nwaitMS(100);use;\r\nwaitMS(200);use;\r\n+jump;\r\n; c\r\n\r\nairborne();-jump;\r\nground();waitPH(4);");
	CHECK(h2.Undo(doc) && WriteScript(doc) == bare);
}

// InsertJump: a malformed function word in the run is refused with its own reason (not "not a hold
// name"); +jump and -jump in the landing tokens are refused.
static void insert_jump_refusal_reasons()
{
	const std::string head = std::string(kHead0) + kPin00 + "waitPH(1);\r\n";
	SDocument doc = parse_ok(head);
	std::string error;
	CHECK(!ApplyEdit(doc, MakeEdit(eEditInsertJump, 1, 0, 0, 4.f, "forward yaw(abc)"), &error));
	CHECK(error.find("not a hold name") == std::string::npos && error.find("function") != std::string::npos);
	if (g_test_fail) printf("  ... %s\n", error.c_str());
	error.clear();
	CHECK(!ApplyEdit(doc, MakeEdit(eEditInsertJump, 1, 0, 0, 4.f, "forward | +jump"), &error));
	CHECK(error.find("+jump or -jump") != std::string::npos);
	error.clear();
	CHECK(!ApplyEdit(doc, MakeEdit(eEditInsertJump, 1, 0, 0, 4.f, "forward | -jump"), &error));
	CHECK(error.find("+jump or -jump") != std::string::npos);
	CHECK(WriteScript(doc) == head);
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 1, 0, 0, 4.f, "forward | -forward")));       // a landing release of another key still goes
}

static void move_jump_with_orphan_annotation_is_refused()
{
	// an annotation above the jump's take-off line labels no node: moved off its line it would label
	// another node, so the move is refused and the document stays as it is
	const std::string text = std::string(kHead0) + kPin00 + "waitPH(1);\r\n;@ note\r\n+jump;\r\nairborne();-jump;\r\nground();waitPH(4);\r\nwaitMS(100);use;waitMS(200);use;\r\n";
	SDocument doc = parse_ok(text);
	CHECK(refused_with(doc, MakeEdit(eEditMoveNode, 2, 5), "the label cannot be kept"));
	CHECK(WriteScript(doc) == text);
}

static void no_pin_by_position()
{
	// a jump's own token that an edit would make the first item of node 0 goes; the jump is wrapped
	// again, which pins from d (refused when d is unknown)
	const std::string strafed_line = "tas_strafebot 1; +jump;airborne();-jump;ground(); tas_strafebot 0;waitPH(4);\r\n";
	const std::string node0 = std::string(kHead0) + kJumpLine + strafed_line + kJumpLine;
	// nodes: 0 T0, 1, 2, 3 T1 (strafed), 4, 5, 6 T2, 7, 8, 9
	SDocument doc = parse_ok(node0);
	CHECK(refused_with(doc, MakeEdit(eEditDeleteJump, 0), kAmbient));
	CHECK(apply(doc, MakeEdit(eEditDeleteJump, 0, 0, 0, 0.f, "", 0)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + "tas_strafebot 0\r\n" + strafed_line + kJumpLine);
	CHECK(jump_states(doc) == "1/-1 0/-1");
	const std::string empty0 = std::string(kHead0) + "waitPH(1);tas_strafebot 1;+jump;airborne();-jump;ground();tas_strafebot 0;waitPH(4);\r\n" + kJumpLine + kJumpLine;
	doc = parse_ok(empty0);
	CHECK(refused_with(doc, MakeEdit(eEditDeleteNode, 1), kAmbient));
	CHECK(apply(doc, MakeEdit(eEditDeleteNode, 1, 0, 0, 0.f, "", 1)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + "tas_strafebot 1\r\n+jump;airborne();-jump;ground();waitPH(4);\r\ntas_strafebot 0; +jump;airborne();-jump;ground();waitPH(4);\r\n" + kJumpLine);
	CHECK(jump_states(doc) == "1/-1 0/-1 0/-1");
	const std::string keys = std::string(kHead0) + "+forward;tas_strafebot 1;+jump;\r\nairborne();-jump;\r\nground();-forward;tas_strafebot 0;\r\nwaitPH(4);\r\n" + kJumpLine;
	doc = parse_ok(keys);
	CHECK(refused_with(doc, MakeEdit(eEditSetHold, 0, tasg::opHoldForward, 0), kAmbient));
	CHECK(apply(doc, MakeEdit(eEditSetHold, 0, tasg::opHoldForward, 0, 0.f, "", 0)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + "tas_strafebot 0\r\ntas_strafebot 1; +jump;\r\nairborne();-jump;\r\nground(); tas_strafebot 0;\r\nwaitPH(4);\r\n" + kJumpLine);
	CHECK(jump_states(doc) == "1/-1 0/-1");
	// a plain jump with an odd d as the only jump at node 0: the pin comes from d, the jump's token follows it
	doc = parse_ok(std::string(kHead0) + "waitPH(1);\r\n");
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 0, 0, 0, 4.f, "", 1)));
	CHECK_TEXT(WriteScript(doc), std::string(kHead0) + "tas_strafebot 1\r\ntas_strafebot 0; +jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(1);\r\n");
	CHECK(jump_states(doc) == "0/-1");
	// a new pin before the user's tokens of node 0 is a line of its own: their line stays as it is
	const std::string user0 = std::string(kHead0) + "use; tas_strafebot 1; tas_strafebot 1;\r\nwaitPH(1);\r\n" + kJumpLine + kJumpLine;
	doc = parse_ok(user0);
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 1, 1, 1, 4.f, "", 1)));
	CHECK(count_lines(doc, "use; tas_strafebot 1; tas_strafebot 1;") == 1);
	// Task 16: no pin is written at the head; the side the jump changes is restored after it from d
	CHECK(WriteScript(doc).find(std::string(kHead0) + "use; tas_strafebot 1; tas_strafebot 1;\r\n") == 0);
	CHECK(jump_states(doc) == "1/1 1/0 1/0");
	if (g_test_fail) printf("%s\n", WriteScript(doc).c_str());
}

// ---- a copy of a row (fix round 2 of Task 9) ----

// What CopyRow describes, as one text: "jump run=back,yaw(20),moveleft | use on=1 side=-1 after=4" or
// "node waitPH(10) | tas_strafebot 1 | use".
static std::string copy_text(const SRowCopy& c)
{
	std::string s;
	if (c.jump) {
		s = "jump run=";
		for (size_t i = 0; i < c.run.size(); ++i) s += (i ? "," : "") + c.run[i];
		for (size_t i = 0; i < c.items.size(); ++i) s += " | " + c.items[i];
		char tail[64];
		snprintf(tail, sizeof(tail), " on=%d side=%d after=%g", c.on, c.side, c.after);
		return s + tail;
	}
	s = "node " + c.wait;
	for (size_t i = 0; i < c.items.size(); ++i) s += " | " + c.items[i];
	return s;
}

// Serialized, parsed and serialized again: the same text.
static bool reserializes(const SDocument& doc)
{
	SDocument again;
	return ParseScript(WriteScript(doc), "test", again) && !again.read_only && WriteScript(again) == WriteScript(doc);
}

// The texts of the items of jump k, from the first of its take-off run to its last item.
static std::string jump_tokens(const SDocument& doc, int k)
{
	std::vector<SNode> nodes;
	std::vector<SJump> j;
	BuildNodes(doc, nodes);
	FindJumps(doc, nodes, j);
	if (k >= (int)j.size()) return "(no jump)";
	const int last = j[k].item_wait_after >= 0 ? j[k].item_wait_after : nodes[j[k].node + 2].end_item - 1;
	std::string s;
	for (int i = j[k].first_takeoff_item; i <= last; ++i) {
		const SItem& it = doc.items[i];
		s += doc.lines[it.line].raw.substr(it.begin, it.end - it.begin) + ";";
	}
	return s;
}

static int strafebot_tokens(const SDocument& doc)
{
	int n = 0, which, value;
	for (size_t i = 0; i < doc.items.size(); ++i) if (StrafebotToken(doc.items[i], which, value)) ++n;
	return n;
}

// A copy of an ordinary row put after node a as the shell's paste does: the wait inserted after node
// a, then each token added at the end of the new node a + 1. FALSE when an edit is refused.
static bool paste_node(SDocument& doc, const SRowCopy& c, int a, int d)
{
	if (!apply(doc, MakeEdit(eEditInsertNode, a, 0, 0, 0.f, c.wait, d))) return false;
	for (size_t i = 0; i < c.items.size(); ++i) if (!apply(doc, MakeEdit(eEditAddItem, a + 1, -1, 0, 0.f, c.items[i], d))) return false;
	return true;
}

static void copied_jump_keeps_its_keys_and_side()
{
	// nodes: 0, 1 waitPH(1), 2 the jump's take-off node, 3 its airborne node, 4 its ground node, 5 its wait after landing, 6
	struct SCase { std::string text; const char* states; const char* copy; int d; };
	std::vector<SCase> cases;
	{
		// side -1: the jump is strafed with the ambient side (the script pins the on part only)
		SCase c = { std::string(kHead0) + "tas_strafebot 0;\r\nwaitPH(1);\r\nwaitPH(10); +back; +moveleft; tas_strafebot 1; +jump; airborne(); -jump; ground(); -back; -moveleft; waitPH(4)\r\nwaitPH(30);\r\n",
			"1/-1", "jump run=back,moveleft on=1 side=-1 after=4", 0 };
		cases.push_back(c);
	}
	// side 1 (left) and auto, made by the document's own edit
	for (int side = 1; side >= 0; --side) {
		SDocument doc = parse_ok(std::string(kHead0) + kPin00 + "waitPH(1);\r\nwaitPH(10);\r\nwaitPH(30);\r\n");
		CHECK(apply(doc, MakeEdit(eEditInsertJump, 2, 1, side, 4.f, "!back moveleft", 0)));
		SCase c = { WriteScript(doc), side ? "1/1" : "1/0", side ? "jump run=back,moveleft on=1 side=1 after=4" : "jump run=back,moveleft on=1 side=0 after=4", 0 };
		cases.push_back(c);
	}
	{
		// an unpinned script: the jump runs with the ambient state; the copy too, though d says it is on
		SCase c = { std::string(kHead0) + "waitPH(1);\r\nwaitPH(10); +back; +jump; airborne(); -jump; ground(); -back; waitPH(4)\r\nwaitPH(30);\r\n",
			"-1/-1", "jump run=back on=-1 side=-1 after=4", 1 };
		cases.push_back(c);
	}
	for (size_t u = 0; u < cases.size(); ++u) {
		SDocument doc = parse_ok(cases[u].text);
		CHECK(jump_states(doc) == cases[u].states);
		const std::string original = jump_tokens(doc, 0);
		SRowCopy c;
		CHECK(CopyRow(doc, 3, c));
		CHECK(copy_text(c) == cases[u].copy);
		CHECK(apply(doc, JumpCopyEdit(c, 3, cases[u].d)));                   // behind itself: after the jump's last node
		CHECK(jump_states(doc) == std::string(cases[u].states) + " " + cases[u].states);
		CHECK(jump_tokens(doc, 0) == original);                              // the original as it was
		SRowCopy again;
		std::vector<SNode> nodes;
		std::vector<SJump> j;
		BuildNodes(doc, nodes);
		FindJumps(doc, nodes, j);
		CHECK(j.size() == 2 && CopyRow(doc, j.size() == 2 ? j[1].node + 1 : 0, again) && copy_text(again) == cases[u].copy);
		CHECK(reserializes(doc));
		if (g_test_fail) { printf("  case %u: copy %s, states %s\n%s\n", (unsigned)u, copy_text(c).c_str(), jump_states(doc).c_str(), WriteScript(doc).c_str()); return; }
	}
}

static void copied_row_keeps_the_users_strafebot_state()
{
	// nodes: 0, 1 waitPH(1), 2 waitPH(10), 3 waitPH(20), 4 waitPH(30); the user turns the bot on at 2 and off at 3
	SDocument doc = parse_ok(std::string(kHead0) + kPin00 + "waitPH(1);\r\nwaitPH(10); use;\r\nwaitPH(20); use;\r\nwaitPH(30); use;\r\n");
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, 2, 1, -1, 0.f, "", 0)));
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, 3, 0, -1, 0.f, "", 0)));
	const SDocument toggled = doc;
	SRowCopy c;
	CHECK(CopyRow(doc, 2, c));
	CHECK(copy_text(c) == "node waitPH(10) | tas_strafebot 1 | use");
	// pasted after node 3, where the bot is off: the copy turns it on as its original does
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	const int original_line = doc.items[nodes[2].wait_item].line;
	const std::string line = doc.lines[original_line].raw;
	CHECK(paste_node(doc, c, 3, 0));
	std::vector<SNodeState> st;
	BuildNodes(doc, nodes);
	DeriveStates(doc, nodes, st);
	CHECK(nodes.size() == 6 && st[2].strafebot == 1 && st[3].strafebot == 0 && st[4].strafebot == 1);
	SRowCopy pasted;
	CHECK(CopyRow(doc, 4, pasted) && copy_text(pasted) == copy_text(c));
	CHECK(doc.lines[original_line].raw == line);
	CHECK(reserializes(doc));
	if (g_test_fail) printf("%s\n", WriteScript(doc).c_str());
	// a row with nothing of its own: the text gains no strafebot token
	doc = toggled;
	const int tokens = strafebot_tokens(doc);
	CHECK(CopyRow(doc, 1, c) && copy_text(c) == "node waitPH(1)");
	CHECK(paste_node(doc, c, 3, 0));
	CHECK(strafebot_tokens(doc) == tokens && reserializes(doc));
	doc = toggled;
	CHECK(CopyRow(doc, 4, c) && copy_text(c) == "node waitPH(30) | use");
	CHECK(paste_node(doc, c, 1, 0));
	CHECK(strafebot_tokens(doc) == tokens && reserializes(doc));
}

// ---- a copy of a row, round 2 (fix round 3 of Task 9): what the row shows is what the copy carries ----

// The chips of jump row k (ViewItems, ItemChipText) of the text, as one text; detail gets the row's detail.
static std::string jump_row_chips(const std::string& text, int k, std::string* detail = 0)
{
	CFakeModel model(text);
	std::vector<SNodeView> rows;
	BuildNodeViews(model, rows);
	int n = 0;
	for (size_t r = 0; r < rows.size(); ++r) {
		if (!rows[r].is_jump) continue;
		if (n++ != k) continue;
		std::vector<int> items;
		int first_landing = 0;
		ViewItems(model, rows[r], items, &first_landing);
		std::string s;
		for (size_t i = 0; i < items.size(); ++i) s += std::string(i ? ((int)i == first_landing ? " / " : ", ") : "") + ItemChipText(model.Document().items[items[i]]);
		if (detail) *detail = rows[r].detail;
		return s;
	}
	return "(no jump row)";
}

static void copied_jump_carries_its_run_and_landing_items()
{
	// nodes: 0, 1 waitPH(1), 2 the take-off node, 3 airborne, 4 ground, 5 the wait after landing, 6
	const std::string text = std::string(kHead0) + "tas_strafebot 0;\r\nwaitPH(1);\r\n"
		"waitPH(10); +back; yaw(20); +moveleft; tas_strafebot 1; +jump; airborne(); -jump; ground(); -back; -moveleft; pitch(5); use; waitPH(4)\r\nwaitPH(30);\r\n";
	SDocument doc = parse_ok(text);
	const std::string chips = jump_row_chips(text, 0);
	CHECK(chips == "hold S, yaw 20.000, hold A / release S, release A, pitch 5.000, use");
	SRowCopy c;
	CHECK(CopyRow(doc, 3, c));
	CHECK(copy_text(c) == "jump run=back,yaw(20),moveleft | pitch(5) | use on=1 side=-1 after=4");
	const std::string original = jump_tokens(doc, 0);
	CHECK(apply(doc, JumpCopyEdit(c, 3, 0)));                                // behind itself
	CHECK(jump_tokens(doc, 0) == original);                                  // the original's text is unchanged
	CHECK(jump_states(doc) == "1/-1 1/-1");
	const std::string copied = WriteScript(doc);
	CHECK(jump_row_chips(copied, 0) == chips);
	CHECK(jump_row_chips(copied, 1) == chips);                               // the copy's row shows the same chips
	CHECK(reserializes(doc));
	SRowCopy again;
	std::vector<SNode> nodes;
	std::vector<SJump> j;
	BuildNodes(doc, nodes);
	FindJumps(doc, nodes, j);
	CHECK(j.size() == 2 && CopyRow(doc, j.size() == 2 ? j[1].node + 1 : 0, again) && copy_text(again) == copy_text(c));
	if (g_test_fail) printf("  copy %s\n  chips %s\n  copy's chips %s\n%s\n", copy_text(c).c_str(), chips.c_str(), jump_row_chips(copied, 1).c_str(), copied.c_str());
}

static void copied_jump_without_a_plain_row_keeps_its_held_press()
{
	// nodes: 0, 1, 2 the first jump's take-off node, 3, 4 its ground node, where the second jump takes off
	// with +forward held from there on (no plain row: the jump row shows it), 5, 6 its ground node with a
	// release of a key held from before, 7 its wait after landing, 8
	const std::string text = std::string(kHead0) + kPin00 + "waitPH(1);\r\n"
		"waitPH(10); +jump; airborne(); -jump; ground(); +forward; +jump; airborne(); -jump; ground(); -back; use; waitPH(4)\r\nwaitPH(30);\r\n";
	SDocument doc = parse_ok(text);
	const std::string chips = jump_row_chips(text, 1);
	CHECK(chips == "hold W / release S, use");
	SRowCopy c;
	CHECK(CopyRow(doc, 5, c));
	CHECK(copy_text(c) == "jump run=+forward | -back | use on=0 side=-1 after=4");
	CHECK(apply(doc, JumpCopyEdit(c, 5, 0)));
	const std::string copied = WriteScript(doc);
	CHECK(jump_row_chips(copied, 1) == chips && jump_row_chips(copied, 2) == chips);
	CHECK(count_of(copied, "+forward") == 2 && count_of(copied, "-forward") == 0);    // held on, as in the original
	CHECK(jump_states(doc) == "0/0 0/0 0/0" && reserializes(doc));
	if (g_test_fail) printf("  copy %s\n  chips %s\n%s\n", copy_text(c).c_str(), chips.c_str(), copied.c_str());
}

static void copied_jump_with_two_keys_reads_back_through_its_row()
{
	// two keys for this jump only, made by the document's own edit; the copy read through the row view
	SDocument doc = parse_ok(std::string(kHead0) + kPin00 + "waitPH(1);\r\nwaitPH(10);\r\nwaitPH(30);\r\n");
	CHECK(apply(doc, MakeEdit(eEditInsertJump, 2, 1, 1, 4.f, "!back moveleft", 0)));
	const std::string text = WriteScript(doc);
	std::string detail;
	const std::string chips = jump_row_chips(text, 0, &detail);
	CHECK(chips == "hold S, hold A / release S, release A");
	SRowCopy c;
	CHECK(CopyRow(doc, 3, c));
	CHECK(apply(doc, JumpCopyEdit(c, 3, 0)));
	std::string copy_detail;
	CHECK(jump_row_chips(WriteScript(doc), 1, &copy_detail) == chips);
	CHECK(detail.find("left \xC2\xB7 A S") == 0 && copy_detail.find("left \xC2\xB7 A S") == 0);   // the detail without the jump's length
	CHECK(jump_states(doc) == "1/1 1/1" && reserializes(doc));
	if (g_test_fail) printf("  chips %s, detail %s / %s\n%s\n", chips.c_str(), detail.c_str(), copy_detail.c_str(), WriteScript(doc).c_str());
}

static void copied_ambient_jump_takes_its_state_from_d()
{
	// an unpinned script: the jump at node 2 runs with the ambient state; the user turns the bot on at node 6
	const std::string text = std::string(kHead0) + "waitPH(1);\r\nwaitPH(10); +back; +jump; airborne(); -jump; ground(); -back; waitPH(4)\r\nwaitPH(30); tas_strafebot 1; use\r\nwaitPH(40);\r\n";
	SDocument doc = parse_ok(text);
	CHECK(jump_states(doc) == "-1/-1");
	SRowCopy c;
	CHECK(CopyRow(doc, 3, c));
	CHECK(copy_text(c) == "jump run=back on=-1 side=-1 after=4");
	// pasted after node 6, where the user's token decides the on part: the copy takes it from d
	SDocument off = doc;
	CHECK(apply(off, JumpCopyEdit(c, 6, 0)));
	CHECK(jump_states(off) == "-1/-1 0/-1");
	CHECK(reserializes(off));
	SDocument on = doc;
	CHECK(apply(on, JumpCopyEdit(c, 6, 1)));
	CHECK(jump_states(on) == "-1/-1 1/-1");
	// with the ambient state unknown the paste is refused, with the reason
	SDocument unknown = doc;
	CHECK(refused_with(unknown, JumpCopyEdit(c, 6, -1), kAmbient));
	// where no token decides it, the copy runs with the ambient state and needs no d
	SDocument here = doc;
	CHECK(apply(here, JumpCopyEdit(c, 3, -1)));
	CHECK(jump_states(here) == "-1/-1 -1/-1" && strafebot_tokens(here) == 1);
	if (g_test_fail) printf("%s\n%s\n", WriteScript(off).c_str(), WriteScript(on).c_str());
}

// E-M5: a number the script cannot hold is refused, and the document stays as it was.
static void edit_set_value_refuses_what_the_script_cannot_hold()
{
	SDocument doc = parse_ok(kUser);
	const std::string before = WriteScript(doc);
	std::string error;
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetValue, 5, 0, 0, std::numeric_limits<float>::quiet_NaN()), &error));
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetValue, 5, 0, 0, std::numeric_limits<float>::infinity()), &error));
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetValue, 0, 0, 0, -std::numeric_limits<float>::infinity()), &error));   // yaw
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetValue, 5, 0, 0, -3.f), &error));                                     // waitPH
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetValue, 5, 0, 0, 2.5f), &error));
	CHECK(error.find("whole number") != std::string::npos);
	CHECK(WriteScript(doc) == before);
	CHECK(apply(doc, MakeEdit(eEditSetValue, 0, 0, 0, -35.5f)));                                               // a function takes any finite number
	CHECK(apply(doc, MakeEdit(eEditSetValue, 5, 0, 0, 0.f)));
	// A whole count beyond the range of a 64-bit integer is still whole (fix round 1 of Task 19: the test
	// went through a conversion to long long, undefined there, and called it "not a whole number").
	CHECK(apply(doc, MakeEdit(eEditSetValue, 5, 0, 0, 1e19f)));
	CHECK(doc.items[5].info.value == 1e19f);
}

// E-M6: an edit after which a line of [script_event] would change its kind is refused (the review's
// probe: "+forward; [abc]", delete +forward: the line would be a section header and every item after it
// would leave [script_event]).
static void edit_keeps_line_kinds()
{
	SDocument doc = parse_ok(std::string(kHead0) + "+forward; [abc]\r\nwaitPH(2);-forward;\r\n");
	CHECK(doc.items.size() == 4);
	const std::string before = WriteScript(doc);
	std::string error;
	CHECK(!ApplyEdit(doc, MakeEdit(eEditDeleteItem, 0), &error));
	CHECK(error.find("section header or a comment") != std::string::npos);
	CHECK(WriteScript(doc) == before && doc.items.size() == 4);
	CHECK(!ApplyEdit(doc, MakeEdit(eEditMoveItem, 0, 1, -1), &error));          // moved away: the same
	doc = parse_ok(std::string(kHead0) + "+forward; //abc\r\nwaitPH(2);-forward;\r\n");
	CHECK(!ApplyEdit(doc, MakeEdit(eEditDeleteItem, 0), &error));               // a comment
	doc = parse_ok(std::string(kHead0) + "+forward; [abc]\r\nwaitPH(2);-forward;\r\n");
	CHECK(apply(doc, MakeEdit(eEditDeleteItem, 1)));                            // the token itself may go
	CHECK(doc.items.size() == 3);
	CHECK(apply(doc, MakeEdit(eEditSetLabel, 1, 0, 0, 0.f, "a label")));       // a label line is the edit's own comment
	// The token "[editor]" is a section header like any other when it comes to stand first on its line
	// (fix round 1 of Task 19): only eEditSetEditorValue writes that header itself.
	doc = parse_ok(std::string(kHead0) + "+forward; [editor]\r\nwaitPH(2);-forward;\r\n");
	CHECK(doc.items.size() == 4);
	CHECK(!ApplyEdit(doc, MakeEdit(eEditDeleteItem, 0), &error));
	CHECK(error.find("section header or a comment") != std::string::npos);
	CHECK(doc.items.size() == 4);
	CHECK(apply(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "split_1=5")));
}

// E-M1: strafebot tokens are read as the game's console reads them: the name as written, the value as
// CCC_Boolean and CCC_Integer take it.
static void strafebot_tokens_as_the_console_reads_them()
{
	SDocument doc = parse_ok(std::string(kHead0) + "waitPH(1);tas_strafebot true;tas_strafebot maybe;Tas_Strafebot 1;tas_strafebot  on ;tas_strafebot 2;"
		"tas_strafebot_side 3;tas_strafebot_side 2x;tas_strafebot;tas_strafebot_side\t1\r\n");
	int which = -1, value = -1;
	CHECK(StrafebotToken(doc.items[1], which, value) && which == 0 && value == 0);     // atoi("true") is 0: off, as in the game
	CHECK(StrafebotToken(doc.items[2], which, value) && which == 0 && value == 0);     // any other word likewise
	CHECK(!StrafebotToken(doc.items[3], which, value));                                // another case is no command of the console
	CHECK(StrafebotToken(doc.items[4], which, value) && which == 0 && value == 1);
	CHECK(StrafebotToken(doc.items[5], which, value) && which == 0 && value == -1);    // out of range: the console changes nothing
	CHECK(StrafebotToken(doc.items[6], which, value) && which == 1 && value == -1);
	CHECK(StrafebotToken(doc.items[7], which, value) && which == 1 && value == 2);     // the leading integer
	CHECK(StrafebotToken(doc.items[8], which, value) && which == 0 && value == -1);    // no argument: the console prints the value
	CHECK(StrafebotToken(doc.items[9], which, value) && which == 1 && value == 1);     // a tab is a space for the console
	// The states rest on the game's state: "tas_strafebot true" after "tas_strafebot 1" is off.
	doc = parse_ok(std::string(kHead0) + "waitPH(1);tas_strafebot 1;waitPH(1);tas_strafebot true;waitPH(1);\r\n");
	std::vector<SNode> nodes;
	std::vector<SNodeState> st;
	BuildNodes(doc, nodes);
	DeriveStates(doc, nodes, st);
	CHECK(st.size() == 4 && st[1].strafebot == 1 && st[2].strafebot == 0);
	// "Tas_Strafebot 1" at the head of node 0 is no pin and no state: the game has no such command.
	doc = parse_ok(std::string(kHead0) + "Tas_Strafebot 1;waitPH(1);\r\n");
	BuildNodes(doc, nodes);
	DeriveStates(doc, nodes, st);
	CHECK(st.size() == 2 && st[0].strafebot == -1 && st[1].strafebot == -1);
}

// Q2 of play test 2: the strafebot switch of a node that is not a jump never changes a jump it is not
// about. A click on the state the node runs with is no edit; a click on another state writes its token
// at that node, never at the head of the script.
static std::string gate_script(bool pinned)
{
	std::string s = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n";
	if (pinned) s += "tas_strafebot 0;\r\n";
	s += "waitPH(1);\r\nzone(300, 4, -150 | 2, 3, 0, 44, 90);\r\nwaitPH(2);\r\n";
	for (int i = 0; i < 3; ++i) s += kJumpLine;
	return s;
}

static void strafebot_switch_of_a_gate_changes_no_other_jump()
{
	const std::string head = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nwaitPH(1);\r\n";
	const std::string gate = "zone(300, 4, -150 | 2, 3, 0, 44, 90);\r\nwaitPH(2);\r\n";
	const std::string jumps = std::string(kJumpLine) + kJumpLine + kJumpLine;
	// ambient on (d = 1), no token: Auto at the gate is no edit
	SDocument doc = parse_ok(gate_script(false));
	const std::string before = WriteScript(doc);
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, 2, 1, 0, 0.f, "", 1)));
	CHECK_TEXT(WriteScript(doc), before);
	// ambient off (d = 0), no token: Off at the gate is no edit
	doc = parse_ok(gate_script(false));
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, 2, 0, -1, 0.f, "", 0)));
	CHECK_TEXT(WriteScript(doc), before);
	// ambient on: Off at the gate writes its token at the gate and nothing at the head of the script
	doc = parse_ok(gate_script(false));
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, 2, 0, -1, 0.f, "", 1)));
	CHECK_TEXT(WriteScript(doc), head + "zone(300, 4, -150 | 2, 3, 0, 44, 90); tas_strafebot 0;\r\nwaitPH(2);\r\n" + jumps);
	// ambient off: Left at the gate switches the bot on from the gate, nothing at the head
	doc = parse_ok(gate_script(false));
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, 2, 1, 1, 0.f, "", 0)));
	CHECK_TEXT(WriteScript(doc), head + "zone(300, 4, -150 | 2, 3, 0, 44, 90); tas_strafebot 1; tas_strafebot_side 1;\r\nwaitPH(2);\r\n" + jumps);
	// Minor 16 of play test 2: ambient on, Left at the gate writes both tokens, so that the jumps after the
	// gate do not run on the console's side (the console's side is not written by anything else)
	doc = parse_ok(gate_script(false));
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, 2, 1, 1, 0.f, "", 1)));
	CHECK_TEXT(WriteScript(doc), head + "zone(300, 4, -150 | 2, 3, 0, 44, 90); tas_strafebot 1; tas_strafebot_side 1;\r\nwaitPH(2);\r\n" + jumps);
	// ambient on, side 0 (auto): Off, then Auto after Off writes both tokens
	doc = parse_ok(gate_script(false));
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, 2, 0, -1, 0.f, "", 1)));
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, 2, 1, 0, 0.f, "", 1)));
	CHECK_TEXT(WriteScript(doc), head + "zone(300, 4, -150 | 2, 3, 0, 44, 90); tas_strafebot 1; tas_strafebot_side 0;\r\nwaitPH(2);\r\n" + jumps);
	// pinned off, gate then jumps: Off is no edit
	doc = parse_ok(gate_script(true));
	const std::string pinned_before = WriteScript(doc);
	CHECK(apply(doc, MakeEdit(eEditSetStrafebot, 2, 0, -1, 0.f, "", 0)));
	CHECK_TEXT(WriteScript(doc), pinned_before);
	// ambient on: Off at the first jump only turns that jump off, and the jumps after it keep the bot
	doc = parse_ok(gate_script(false));
	{
		std::vector<SJump> j;
		jumps_of(doc, j);
		CHECK(j.size() == 3);
		if (j.size() == 3) CHECK(apply(doc, MakeEdit(eEditSetJumpStrafed, j[1].node, 0, 0, 0.f, "", 1)));
		const std::string text = WriteScript(doc);
		CHECK(text.find("[script_event]\r\nwaitPH(1);") != std::string::npos);
		CHECK_TEXT(text, head + gate + kJumpLine + "tas_strafebot 0; +jump;airborne();-jump;ground(); tas_strafebot 1;waitPH(4);\r\n" + kJumpLine);
	}
}

static void reload_script_types()
{
	tasg::SZone zone;
	memset(&zone, 0, sizeof(zone));
	zone.center.x = 1.f;
	zone.extents.x = zone.extents.y = zone.extents.z = 0.1f;
	SDocument hard = NewScript("level_hardreload", "l02_garbage", &zone, "tas_x", -1);
	CHECK(hard.header.script_type == "level_hardreload");
	tasg::SParsedFile file;
	tasg::ParseScriptText(WriteScript(hard), "x", file);
	CHECK(file.accepted && file.header.type == tasg::eScriptLevel && file.header.reload == tasg::eReloadHard);
	SDocument soft = NewScript("level_reload", "l01_escape", &zone, "tas_y", -1);
	tasg::ParseScriptText(WriteScript(soft), "y", file);
	CHECK(file.accepted && file.header.type == tasg::eScriptLevel && file.header.reload == tasg::eReloadSoft);
	SDocument doc = parse_ok(kUser);
	CHECK(apply(doc, MakeEdit(eEditSetHeader, 0, 0, 0, 0.f, "level_reload")));
	CHECK(doc.header.script_type == "level_reload");
	CHECK(!ApplyEdit(doc, MakeEdit(eEditSetHeader, 0, 0, 0, 0.f, "level_hard_reload")));	// not a script type: refused
	CHECK(doc.header.script_type == "level_reload");
}

int main()
{
	run("copied_jump_carries_its_run_and_landing_items", copied_jump_carries_its_run_and_landing_items);
	run("copied_jump_with_two_keys_reads_back_through_its_row", copied_jump_with_two_keys_reads_back_through_its_row);
	run("copied_ambient_jump_takes_its_state_from_d", copied_ambient_jump_takes_its_state_from_d);
	run("copied_jump_without_a_plain_row_keeps_its_held_press", copied_jump_without_a_plain_row_keeps_its_held_press);
	run("copied_jump_keeps_its_keys_and_side", copied_jump_keeps_its_keys_and_side);
	run("copied_row_keeps_the_users_strafebot_state", copied_row_keeps_the_users_strafebot_state);
	run("insert_behind_a_user_token", insert_behind_a_user_token);
	run("plain_jump_behind_an_on_token", plain_jump_behind_an_on_token);
	run("moved_ambient_jump_keeps_its_state", moved_ambient_jump_keeps_its_state);
	run("deleted_strafed_jump_takes_its_tokens", deleted_strafed_jump_takes_its_tokens);
	run("move_jump_keeps_lines_between_its_items", move_jump_keeps_lines_between_its_items);
	run("move_jump_verbatim_exact_text", move_jump_verbatim_exact_text);
	run("insert_jump_refusal_reasons", insert_jump_refusal_reasons);
	run("move_jump_with_orphan_annotation_is_refused", move_jump_with_orphan_annotation_is_refused);
	run("no_pin_by_position", no_pin_by_position);
	run("cleanup_leaves_user_tokens", cleanup_leaves_user_tokens);
	run("labels_survive_moves", labels_survive_moves);
	run("structural_edits_do_not_pin", structural_edits_do_not_pin);
	run("jump_definition", jump_definition);
	run("insert_node_after_jump_in_a_chain", insert_node_after_jump_in_a_chain);
	run("insert_node_into_a_jumps_air", insert_node_into_a_jumps_air);
	run("air_element_taken_out_again", air_element_taken_out_again);
	run("insert_node_into_the_wait_after_landing", insert_node_into_the_wait_after_landing);
	run("insert_node_shortens_the_next_timer", insert_node_shortens_the_next_timer);
	run("insert_before_a_jump_moves_its_run", insert_before_a_jump_moves_its_run);
	run("insert_after_the_start_keeps_its_keys", insert_after_the_start_keeps_its_keys);
	run("insert_jump_everywhere", insert_jump_everywhere);
	run("delete_node_and_delete_jump", delete_node_and_delete_jump);
	run("holds_next_to_jumps", holds_next_to_jumps);
	run("guard_refuses_what_breaks_a_jump", guard_refuses_what_breaks_a_jump);
	run("strafebot_state_with_side", strafebot_state_with_side);
	run("compiled_cells_after_jump_edits", compiled_cells_after_jump_edits);
	run("move_node_and_move_jump", move_node_and_move_jump);
	run("set_hold_on_jump_node_keeps_the_compound", set_hold_on_jump_node_keeps_the_compound);
	run("insert_strafed_jump_restores_state_after_it", insert_strafed_jump_restores_state_after_it);
	run("set_jump_strafed_single_edit", set_jump_strafed_single_edit);
	run("ambient_unknown_is_refused", ambient_unknown_is_refused);
	run("move_node_keeps_missing_final_newline", move_node_keeps_missing_final_newline);
	run("roundtrip_corpus", roundtrip_corpus);
	run("roundtrip_refuses_what_it_cannot_keep", roundtrip_refuses_what_it_cannot_keep);
	run("nodes_and_states", nodes_and_states);
	run("edit_insert_node", edit_insert_node);
	run("edit_delete_node", edit_delete_node);
	run("edit_move_node", edit_move_node);
	run("edit_add_item", edit_add_item);
	run("edit_set_item_and_delete_item", edit_set_item_and_delete_item);
	run("edit_set_hold", edit_set_hold);
	run("edit_set_zone", edit_set_zone);
	run("edit_set_value", edit_set_value);
	run("edit_set_value_refuses_what_the_script_cannot_hold", edit_set_value_refuses_what_the_script_cannot_hold);
	run("edit_keeps_line_kinds", edit_keeps_line_kinds);
	run("strafebot_tokens_as_the_console_reads_them", strafebot_tokens_as_the_console_reads_them);
	run("edit_set_header", edit_set_header);
	run("reload_script_types", reload_script_types);
	run("edit_set_editor_value", edit_set_editor_value);
	run("export_script_text", export_script_text);
	run("start_world_keys", start_world_keys);
	run("run_check_keys", run_check_keys);
	run("edit_set_label", edit_set_label);
	run("edit_replace_text", edit_replace_text);
	run("jump_compound", jump_compound);
	run("strafebot_wrapping", strafebot_wrapping);
	run("strafebot_switch_of_a_gate_changes_no_other_jump", strafebot_switch_of_a_gate_changes_no_other_jump);
	run("jump_with_keys", jump_with_keys);
	run("timer_split", timer_split);
	run("place_and_remove_keep_the_text", place_and_remove_keep_the_text);
	run("undo_redo", undo_redo);
	run("cancel_group", cancel_group);
	run("compiled_cells_follow_edits", compiled_cells_follow_edits);
	run("new_script", new_script);
	run("line_endings_kept", line_endings_kept);
	run("lift_exit_token", lift_exit_token);
	run("levelchange_token", levelchange_token);
	run("speed_gate_tokens", speed_gate_tokens);
	run("primer_bounce_tokens", primer_bounce_tokens);
	run("lift_accel_tokens", lift_accel_tokens);
	run("lift_tile_default_texts", lift_tile_default_texts);
	run("new_lift_form_titles", new_lift_form_titles);
	if (g_fail) { printf("%d checks failed\n", g_fail); return 1; }
	printf("all ok\n");
	return 0;
}
