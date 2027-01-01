// Standalone unit test of the import of the older replayer's marker zones (plan 3 Task 24, spec 6.6, 12,
// X17; not part of any vcxproj): a zone file of the old form ($app_data_root$\tas_markers\<level>.zones.txt:
// one "cx, cy, cz | l, h, w, yaw, pitch" per line, comments, "key = value" lines) is read as the replayer
// reads it, and every zone the path enters comes in as a gate on the tick the path enters it, nothing else
// changing its tick; the import is one undo step and leaves the file's text alone; what cannot come in
// says why. Build:
//   build_test.bat tas_markers_test      (writes intermediate\tas_tests_bin\tas_markers_test.exe)
// The last line of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include "../TASScriptGrammar.h"
#include "core/TasEdDocument.inl"
#include "core/TasEdPath.inl"
#include "core/TasEdNodeView.inl"
#include "core/TasEdViewState.inl"
#include "core/TasEdElements.inl"
#include "tas_fake_model.h"
#include "tas_test_util.h"

using namespace tased;
using namespace tas_test;

static unsigned PathHash(const IEditorModel& m)
{
	CPath p;
	for (size_t i = 0; i < m.SampleCount(); ++i) p.Push(m.Sample(i));
	return p.Hash();
}

// The tick of every wait item whose token is not a zone of the list (the script's own nodes).
static std::vector<int> OwnTicks(const IEditorModel& m, const std::vector<std::string>& imported)
{
	std::vector<int> out;
	const SDocument& doc = m.Document();
	for (size_t i = 0; i < doc.items.size(); ++i)
	{
		if (doc.items[i].kind != eItemWait) continue;
		bool theirs = false;
		for (size_t k = 0; k < imported.size(); ++k) if (doc.items[i].info.text == imported[k]) theirs = true;
		if (!theirs) out.push_back(m.TokenTick((int)i));
	}
	return out;
}

static int ItemOfText(const IEditorModel& m, const std::string& text)
{
	const SDocument& doc = m.Document();
	for (size_t i = 0; i < doc.items.size(); ++i) if (doc.items[i].info.text == text) return (int)i;
	return -1;
}

// The text of the wait item before (step -1) or after (step 1) the item, empty when there is none.
static std::string WaitNear(const IEditorModel& m, int item, int step)
{
	const SDocument& doc = m.Document();
	if (item < 0) return std::string();
	for (int i = item + step; i >= 0 && i < (int)doc.items.size(); i += step)
		if (doc.items[i].kind == eItemWait) return doc.items[i].info.text;
	return std::string();
}

// A small zone where the path is on that tick (0.3 m along each side, 2 m high, standing on the ground).
static tasg::SZone ZoneAt(const IEditorModel& m, size_t tick)
{
	const SSample& s = m.Sample(tick);
	tasg::SZone z;
	memset(&z, 0, sizeof(z));
	z.center.x = SnapToStep(s.pos[0], 3); z.center.y = SnapToStep(s.pos[1] + 1.f, 3); z.center.z = SnapToStep(s.pos[2], 3);
	z.extents.x = 0.3f; z.extents.y = 1.f; z.extents.z = 0.3f;
	tasg::FinalizeZone(z);
	return z;
}

// The first tick on which the path meets the zone, the replayer's test.
static int Enters(const IEditorModel& m, const tasg::SZone& z)
{
	for (size_t t = 1; t < m.SampleCount(); ++t)
	{
		const SSample& a = m.Sample(t - 1);
		const SSample& b = m.Sample(t);
		const tasg::SVec3 pa = { a.pos[0], a.pos[1], a.pos[2] }, pb = { b.pos[0], b.pos[1], b.pos[2] };
		if (tasg::ZoneContainsPoint(z, pb) || tasg::ZoneSegmentIntersects(z, pa, pb)) return (int)t;
	}
	return -1;
}

static void zone_file_of_the_old_form()
{
	const std::string text =
		"; tas marker zones for level l05bar\n"
		"1.5, 2, -3 | 0.5, 1, 0.25, 90, 0\n"
		"# a comment\r\n"
		"zone_7 = 10, 0.9, 20 | 1, 1, 1, 0, 0\r\n"
		"not a zone\n"
		"zone(4, 5, 6 | 1, 2, 3, 0, 0)\n"
		"\n";
	std::vector<tasg::SZone> zones;
	ParseMarkerZones(text, zones);
	CHECK(zones.size() == 3);
	if (zones.size() == 3)
	{
		CHECK(tasg::FormatZoneText(zones[0]) == "zone(1.5, 2, -3 | 0.5, 1, 0.25, 90, 0)");
		CHECK(tasg::FormatZoneText(zones[1]) == "zone(10, 0.9, 20 | 1, 1, 1, 0, 0)");
		CHECK(tasg::FormatZoneText(zones[2]) == "zone(4, 5, 6 | 1, 2, 3, 0, 0)");
	}
}

static void zones_come_in_as_gates_on_their_ticks()
{
	CFakeModel m;
	const unsigned hash = PathHash(m);
	const std::string before = WriteScript(m.Document());
	// Two zones in the stretch of the timer of 142 steps (after the first strafed jump, before tick 655),
	// one between the first jump and the gate of tick 401, one inside the air of the jump of tick 655
	// (into the jump, X17), one far from the path (not entered), and the demo's own first gate (a gate
	// already).
	const tasg::SZone z300 = ZoneAt(m, 300), z560 = ZoneAt(m, 560), z600 = ZoneAt(m, 600), z700 = ZoneAt(m, 700);
	tasg::SZone far_zone = z300; far_zone.center.x += 500.f; tasg::FinalizeZone(far_zone);
	std::string own_gate;
	for (size_t i = 0; i < m.Document().items.size() && own_gate.empty(); ++i)
		if (m.Document().items[i].info.opcode == tasg::opWaitZone) own_gate = tasg::FormatZoneText(m.Document().items[i].info.zone);
	std::string file = "; tas marker zones for level l05bar\n";
	const tasg::SZone list[5] = { z600, z300, far_zone, z700, z560 };
	for (int k = 0; k < 5; ++k)
	{
		std::string t = tasg::FormatZoneText(list[k]);
		file += t.substr(5, t.size() - 6) + "\n";                       // the old form, without zone( )
	}
	file += own_gate.substr(5, own_gate.size() - 6) + "\n";
	m.marker_zones = true; m.marker_zones_text = file; m.marker_zones_path = "tas_markers\\l05bar.zones.txt";
	const int t300 = Enters(m, z300), t560 = Enters(m, z560), t600 = Enters(m, z600), t700 = Enters(m, z700);
	CHECK(t300 > 0 && t560 > t300 && t600 > t560 && t700 > 655);
	SMarkerImport import;
	std::string summary;
	CHECK(ImportMarkerZones(m, import, summary));
	CHECK(import.zones == 6 && import.imported == 4 && import.skipped.size() == 2);
	CHECK(summary.compare(0, 37, "Imported 4 of 6 marker zones as gates") == 0);
	bool far_said = false, own_said = false;
	for (size_t i = 0; i < import.skipped.size(); ++i)
	{
		if (import.skipped[i].find("does not enter it") != std::string::npos) far_said = true;
		if (import.skipped[i].find("a gate of the script already") != std::string::npos) own_said = true;
	}
	CHECK(far_said && own_said);
	// The gates stand in the order the path meets them and resolve on the tick it enters each.
	const std::string g300 = tasg::FormatZoneText(z300), g560 = tasg::FormatZoneText(z560), g600 = tasg::FormatZoneText(z600), g700 = tasg::FormatZoneText(z700);
	const int i300 = ItemOfText(m, g300), i560 = ItemOfText(m, g560), i600 = ItemOfText(m, g600), i700 = ItemOfText(m, g700);
	CHECK(i300 >= 0 && i560 > i300 && i600 > i560 && i700 > i600);
	CHECK(m.TokenTick(i300) == t300 && m.TokenTick(i560) == t560 && m.TokenTick(i600) == t600 && m.TokenTick(i700) == t700);
	// Nothing else changes its tick; the path is the path.
	std::vector<std::string> imported; imported.push_back(g300); imported.push_back(g560); imported.push_back(g600); imported.push_back(g700);
	CFakeModel original;
	CHECK(OwnTicks(m, imported) == OwnTicks(original, imported));
	CHECK(PathHash(m) == hash);
	// The file was only read.
	CHECK(m.marker_zones_text == file);
	// One undo step takes all four out again.
	CHECK(m.Undo());
	CHECK(WriteScript(m.Document()) == before);
	// A second import of the same file brings the same gates; with them in the script a third brings none.
	CHECK(m.Redo());
	CHECK(!ImportMarkerZones(m, import, summary));
	CHECK(import.imported == 0 && summary.compare(0, 27, "No marker zone was imported") == 0);
}

// A zone 2 cm along each side where the path is on that tick: the path enters it on that tick.
static tasg::SZone ThinZoneAt(const IEditorModel& m, size_t tick)
{
	tasg::SZone z = ZoneAt(m, tick);
	z.extents.x = 0.01f; z.extents.z = 0.01f;
	tasg::FinalizeZone(z);
	return z;
}

// Zones the path enters inside a jump come in as X17 places an element on such a tick (spec 12, S5-19):
// in the jump's air between its -jump and its ground(), in its wait after landing directly after its
// ground() (that wait gives up the gate's ticks); only the tick on which the wait after landing resolves
// is no place (another wait resolves there). Everything else keeps its tick, the path its hash.
static void zones_inside_a_jump_come_in_as_x17_places_them()
{
	CFakeModel m;
	const unsigned hash = PathHash(m);
	const std::string before = WriteScript(m.Document());
	std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
	std::vector<SJump> jumps; FindJumps(m.Document(), nodes, jumps);
	CHECK(jumps.size() == 3);
	if (jumps.size() != 3) return;
	int from[3], land[3], end[3];
	for (int j = 0; j < 3; ++j)
	{
		from[j] = m.TokenTick(nodes[jumps[j].node].wait_item);
		land[j] = m.TokenTick(nodes[jumps[j].node + 2].wait_item);
		end[j] = m.TokenTick(nodes[jumps[j].node_last].wait_item);
	}
	CHECK(jumps[0].node_last == jumps[0].node + 3 && jumps[2].node_last == jumps[2].node + 3);
	CHECK(from[2] == 655 && land[2] > from[2] + 60 && end[2] == land[2] + 4 && end[0] == land[0] + 4);
	// Two zones in the air of the jump of tick 655 and one in its wait after landing, one on the tick
	// that wait resolves on (not imported), one in the air of the first jump and one in its wait.
	const tasg::SZone air_a = ZoneAt(m, from[2] + 30), air_b = ZoneAt(m, from[2] + 60), wait_c = ThinZoneAt(m, land[2] + 2);
	const tasg::SZone end_d = ThinZoneAt(m, end[2]), air_e = ZoneAt(m, from[0] + 45), wait_f = ThinZoneAt(m, land[0] + 1);
	const tasg::SZone list[6] = { wait_c, air_a, end_d, air_e, wait_f, air_b };
	std::string file = "; tas marker zones for level l05bar\n";
	for (int k = 0; k < 6; ++k)
	{
		const std::string t = tasg::FormatZoneText(list[k]);
		file += t.substr(5, t.size() - 6) + "\n";
	}
	m.marker_zones = true; m.marker_zones_text = file; m.marker_zones_path = "tas_markers\\l05bar.zones.txt";
	int enters[6];
	for (int k = 0; k < 6; ++k) enters[k] = Enters(m, list[k]);
	CHECK(enters[0] == land[2] + 2 && enters[2] == end[2] && enters[4] == land[0] + 1);
	CHECK(enters[1] > from[2] + 1 && enters[1] < enters[5] && enters[5] < land[2] && enters[3] > from[0] + 1 && enters[3] < land[0]);
	SMarkerImport import;
	std::string summary;
	CHECK(ImportMarkerZones(m, import, summary));
	CHECK(import.zones == 6 && import.imported == 5 && import.skipped.size() == 1);
	CHECK(import.skipped.size() == 1 && import.skipped[0].find("on which another wait resolves") != std::string::npos);
	// Each gate resolves on the tick the path enters its zone.
	std::vector<std::string> imported;
	for (int k = 0; k < 6; ++k)
	{
		if (k == 2) { CHECK(ItemOfText(m, tasg::FormatZoneText(list[k])) < 0); continue; }
		const std::string text = tasg::FormatZoneText(list[k]);
		imported.push_back(text);
		const int item = ItemOfText(m, text);
		CHECK(item >= 0 && m.TokenTick(item) == enters[k]);
	}
	// The gates in a wait after landing stand directly after its ground(), and that wait gave up their ticks.
	CHECK(WaitNear(m, ItemOfText(m, tasg::FormatZoneText(wait_c)), -1) == "ground()");
	CHECK(WaitNear(m, ItemOfText(m, tasg::FormatZoneText(wait_c)), 1) == "waitPH(2)");
	CHECK(WaitNear(m, ItemOfText(m, tasg::FormatZoneText(wait_f)), -1) == "ground()");
	CHECK(WaitNear(m, ItemOfText(m, tasg::FormatZoneText(wait_f)), 1) == "waitPH(3)");
	// The gates in the air stand after the -jump of its airborne(), the earlier one first, before its ground().
	CHECK(WaitNear(m, ItemOfText(m, tasg::FormatZoneText(air_a)), -1) == "airborne()");
	CHECK(WaitNear(m, ItemOfText(m, tasg::FormatZoneText(air_a)), 1) == tasg::FormatZoneText(air_b));
	CHECK(WaitNear(m, ItemOfText(m, tasg::FormatZoneText(air_b)), 1) == "ground()");
	CHECK(WaitNear(m, ItemOfText(m, tasg::FormatZoneText(air_e)), -1) == "airborne()");
	CHECK(WaitNear(m, ItemOfText(m, tasg::FormatZoneText(air_e)), 1) == "ground()");
	// Nothing else changes its tick; the path is the path; one undo step takes them all out.
	CFakeModel original;
	CHECK(OwnTicks(m, imported) == OwnTicks(original, imported));
	CHECK(PathHash(m) == hash);
	CHECK(m.Undo());
	CHECK(WriteScript(m.Document()) == before);
}

// Two zones in one wait after landing (the jump of tick 655, whose waitPH(4) resolves 4 ticks after the
// landing): the later gate comes in first and that waitPH gives up its ticks, the earlier then goes
// directly after ground() and gives up nothing. Both resolve on their ticks; nothing else moves.
static void two_zones_in_one_wait_after_landing_both_come_in()
{
	CFakeModel m;
	const unsigned hash = PathHash(m);
	const std::string before = WriteScript(m.Document());
	std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
	std::vector<SJump> jumps; FindJumps(m.Document(), nodes, jumps);
	CHECK(jumps.size() == 3);
	if (jumps.size() != 3) return;
	const int land = m.TokenTick(nodes[jumps[2].node + 2].wait_item), end = m.TokenTick(nodes[jumps[2].node_last].wait_item);
	CHECK(jumps[2].node_last == jumps[2].node + 3 && end == land + 4);
	const tasg::SZone early = ThinZoneAt(m, land + 1), late = ThinZoneAt(m, land + 3);
	const tasg::SZone list[2] = { early, late };
	std::string file = "; tas marker zones for level l05bar\n";
	for (int k = 0; k < 2; ++k)
	{
		const std::string t = tasg::FormatZoneText(list[k]);
		file += t.substr(5, t.size() - 6) + "\n";
	}
	m.marker_zones = true; m.marker_zones_text = file; m.marker_zones_path = "tas_markers\\l05bar.zones.txt";
	CHECK(Enters(m, early) == land + 1 && Enters(m, late) == land + 3);
	SMarkerImport import;
	std::string summary;
	CHECK(ImportMarkerZones(m, import, summary));
	CHECK(import.zones == 2 && import.imported == 2 && import.skipped.empty());
	const std::string ge = tasg::FormatZoneText(early), gl = tasg::FormatZoneText(late);
	const int ie = ItemOfText(m, ge), il = ItemOfText(m, gl);
	CHECK(ie >= 0 && il > ie);
	CHECK(m.TokenTick(ie) == land + 1 && m.TokenTick(il) == land + 3);
	// ground(), the earlier gate, the later gate, waitPH(1).
	CHECK(WaitNear(m, ie, -1) == "ground()");
	CHECK(WaitNear(m, ie, 1) == gl);
	CHECK(WaitNear(m, il, 1) == "waitPH(1)");
	std::vector<std::string> imported; imported.push_back(ge); imported.push_back(gl);
	CFakeModel original;
	CHECK(OwnTicks(m, imported) == OwnTicks(original, imported));
	CHECK(PathHash(m) == hash);
	CHECK(m.Undo());
	CHECK(WriteScript(m.Document()) == before);
}

// A chain: the second jump takes off on the tick the first jump's wait after landing resolves. A zone in
// the first jump's wait after landing and one in the second jump's air both come in; a zone entered on
// the tick of the second take-off does not (another wait resolves there). Nothing else moves.
static void zones_in_a_chain_of_jumps_come_in()
{
	const std::string text =
		"[script_stats]\r\n"
		"script_type = level\r\n"
		"level_name = l05_bar\r\n"
		"start_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\n"
		"save_name = tas_bar_route_a\r\n"
		"\r\n"
		"[script_event]\r\n"
		"yaw(-44); +forward\r\n"
		"waitPH(118)\r\n"
		"waitPH(13); +jump; airborne(); -jump; ground(); waitPH(6); +jump; airborne(); -jump; ground(); waitPH(4)\r\n"
		"waitPH(100); -forward\r\n";
	CFakeModel m(text);
	CHECK(!m.Document().read_only);
	const unsigned hash = PathHash(m);
	const std::string before = WriteScript(m.Document());
	std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
	std::vector<SJump> jumps; FindJumps(m.Document(), nodes, jumps);
	CHECK(jumps.size() == 2);
	if (jumps.size() != 2) return;
	CHECK(jumps[0].node_last == jumps[0].node + 3 && jumps[1].node == jumps[0].node_last && jumps[1].node_last == jumps[1].node + 3);
	const int land_a = m.TokenTick(nodes[jumps[0].node + 2].wait_item), end_a = m.TokenTick(nodes[jumps[0].node_last].wait_item);
	const int air_b = m.TokenTick(nodes[jumps[1].node + 1].wait_item), land_b = m.TokenTick(nodes[jumps[1].node + 2].wait_item);
	CHECK(end_a == land_a + 6 && air_b > end_a && land_b > air_b + 60);
	const tasg::SZone wait_a = ThinZoneAt(m, land_a + 2), on_takeoff = ThinZoneAt(m, end_a), in_air_b = ZoneAt(m, air_b + 30);
	const tasg::SZone list[3] = { in_air_b, on_takeoff, wait_a };
	std::string file = "; tas marker zones for level l05bar\n";
	for (int k = 0; k < 3; ++k)
	{
		const std::string t = tasg::FormatZoneText(list[k]);
		file += t.substr(5, t.size() - 6) + "\n";
	}
	m.marker_zones = true; m.marker_zones_text = file; m.marker_zones_path = "tas_markers\\l05bar.zones.txt";
	const int enter_air = Enters(m, in_air_b);
	CHECK(Enters(m, wait_a) == land_a + 2 && Enters(m, on_takeoff) == end_a && enter_air > air_b && enter_air < land_b);
	SMarkerImport import;
	std::string summary;
	CHECK(ImportMarkerZones(m, import, summary));
	CHECK(import.zones == 3 && import.imported == 2 && import.skipped.size() == 1);
	CHECK(import.skipped.size() == 1 && import.skipped[0].find("on which another wait resolves") != std::string::npos);
	const std::string gw = tasg::FormatZoneText(wait_a), ga = tasg::FormatZoneText(in_air_b);
	const int iw = ItemOfText(m, gw), ia = ItemOfText(m, ga);
	CHECK(iw >= 0 && ia > iw && ItemOfText(m, tasg::FormatZoneText(on_takeoff)) < 0);
	CHECK(m.TokenTick(iw) == land_a + 2 && m.TokenTick(ia) == enter_air);
	CHECK(WaitNear(m, iw, -1) == "ground()" && WaitNear(m, iw, 1) == "waitPH(4)");
	CHECK(WaitNear(m, ia, -1) == "airborne()" && WaitNear(m, ia, 1) == "ground()");
	std::vector<std::string> imported; imported.push_back(gw); imported.push_back(ga);
	CFakeModel original(text);
	CHECK(OwnTicks(m, imported) == OwnTicks(original, imported));
	CHECK(PathHash(m) == hash);
	CHECK(m.Undo());
	CHECK(WriteScript(m.Document()) == before);
}

static void no_file_says_so()
{
	CFakeModel m;
	SMarkerImport import;
	std::string summary;
	const std::string before = WriteScript(m.Document());
	CHECK(!ImportMarkerZones(m, import, summary) && summary.compare(0, 30, "No marker zones for this level") == 0);
	m.marker_zones = true; m.marker_zones_text = "; tas marker zones for level l05bar\n"; m.marker_zones_path = "x";
	CHECK(!ImportMarkerZones(m, import, summary) && summary.find("holds no zone") != std::string::npos);
	CHECK(WriteScript(m.Document()) == before && !m.CanUndo());
}

int main()
{
	run("zone_file_of_the_old_form", zone_file_of_the_old_form);
	run("zones_come_in_as_gates_on_their_ticks", zones_come_in_as_gates_on_their_ticks);
	run("zones_inside_a_jump_come_in_as_x17_places_them", zones_inside_a_jump_come_in_as_x17_places_them);
	run("two_zones_in_one_wait_after_landing_both_come_in", two_zones_in_one_wait_after_landing_both_come_in);
	run("zones_in_a_chain_of_jumps_come_in", zones_in_a_chain_of_jumps_come_in);
	run("no_file_says_so", no_file_says_so);
	return finish();
}
