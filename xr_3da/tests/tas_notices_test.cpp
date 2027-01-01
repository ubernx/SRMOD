// Standalone unit test of what plan 3 Task 24 built of the notices (not part of any vcxproj): a notice
// says why and shows where. The reason of a notice in words and the marks of a path's notices
// (core/TasEdPath.h), the fake model that learns notices with reasons, the prediction chip's tooltip,
// the timeline's notice marks with their reasons, the world's notice marks, horizon marker and the end
// of the covered path, the inspector of the node in force at the first unvouched tick, the strafebot's
// own values in the Jumps view, the badge of a strafed jump the bot did not steer and the finish of a
// live run that met a level changer. Build:
//   build_test.bat tas_notices_test      (writes intermediate\tas_tests_bin\tas_notices_test.exe)
// The last line of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include <algorithm>
#include "../TASScriptGrammar.h"
#include "core/TasEdGeometry.inl"
#include "core/TasEdDocument.inl"
#include "core/TasEdPath.inl"
#include "core/TasEdNodeView.inl"
#include "core/TasEdViewState.inl"
#include "core/TasEdTimelineMath.inl"
#include "core/TasEdElements.inl"
#include "core/TasEdStats.inl"
#include "ui/TasUiDraw.inl"
#include "ui/TasUiContext.inl"
#include "ui/TasUiWidgets.inl"
#include "ui/TasEdLayout.inl"
#include "ui/TasEdTopBar.inl"
#include "core/TasEdProjectile.inl"
#include "ui/TasEdTimeline.inl"
#include "ui/TasEdInspector.inl"
#include "ui/TasEdPalette.inl"
#include "ui/TasEdStatsPanel.inl"
#include "ui/TasEdWorldDraw.inl"
#include "ui/TasEdWorldLayer.inl"
#include "ui/TasEdGizmo.inl"
#include <map>
#include "tas_fake_model.h"
#include "tas_test_util.h"

using namespace tased;
using namespace tased::ui;
using namespace tas_test;

static SAtlas g_atlas;

static bool FillNear(const SDrawLog& log, Color c, float x, float y, float reach)
{
	return CountFillsMeeting(log, c, MakeRect(x - reach, y - reach, reach * 2, reach * 2)) > 0;
}

// The demo with notices: a script zone from tick 1 on (it lasts), a character contact at tick 300 and
// again at tick 310 (one mark: the gap is shorter than kNoticeMarkGapTicks) and at tick 500 (a mark of
// its own), a near character at tick 200 (a point notice) and a death bit at tick 600 (no mark).
static void AddDemoNotices(CFakeModel& m)
{
	m.notice_at.clear();
	m.notice_at.push_back(std::make_pair(200u, kNoticeNearCharacter));
	m.notice_at.push_back(std::make_pair(300u, kNoticeCharacterContact));
	m.notice_at.push_back(std::make_pair(310u, kNoticeCharacterContact));
	m.notice_at.push_back(std::make_pair(500u, kNoticeCharacterContact));
	m.notice_at.push_back(std::make_pair(600u, kNoticeDeath));
	m.Load(FakeDemoScript());
}

// ---------------------------------------------------------------------------------------------
// Core: reasons and marks
// ---------------------------------------------------------------------------------------------
static void notice_reasons_in_words()
{
	CHECK(NoticeReason(kNoticeLevelChanger, 412) == "shape contact with a level changer at tick 412");
	CHECK(NoticeReason(kNoticeBeyondOnline, 566) == "objects beyond the online radius are not loaded (from tick 566)");
	CHECK(NoticeReason(kNoticeCharacterContact, 7) == "contact with a character at tick 7");
	// The first unvouching bit leads; a point notice before it does not.
	CHECK(NoticeReason(kNoticeNearCharacter | kNoticeScriptZone, 1) == "the actor is in a scripted zone at tick 1; also: near character");
	// The scripted zone is named by the sample's notice object "zone|<name>" (design 2026-12-05-tas-editor-hardreload-boot, H5);
	// another object of the tick (a moved object, an operation) or an empty name leaves it unnamed.
	CHECK(NoticeReason(kNoticeScriptZone, 2365, 0, 0, "zone|rad_space_restrictor_0012") == "the actor is in scripted zone rad_space_restrictor_0012 at tick 2365");
	CHECK(NoticeReason(kNoticeScriptZone | kNoticeNearCharacter, 3, 0, 0, "zone|esc_zone") == "the actor is in scripted zone esc_zone at tick 3; also: near character");
	CHECK(NoticeReason(kNoticeScriptZone | kNoticeObjectMoved, 4, 0, 0, "box_01") == "the actor is in a scripted zone at tick 4; also: object moved");
	CHECK(NoticeReason(kNoticeScriptZone, 5, 0, 0, "zone|") == "the actor is in a scripted zone at tick 5");
	CHECK((kNoticesNamed & kNoticeScriptZone) != 0);
	CHECK(NoticeReason(kNoticeNearCharacter, 9) == "a character is near the actor at tick 9");
	CHECK(NoticeReason(0, 9).empty());
	// Every bit has a short name of its own, and every bit a sentence with the tick, but for the leftover cursor (bit 26),
	// whose words are the plan's (plan 2026-12-03-tas-loot-live-vs-true, D): the mark stands on its tick.
	for (unsigned bit = 0; bit < kNoticeBits; ++bit)
	{
		CHECK(strcmp(NoticeName(bit), "?") != 0);
		if ((1u << bit) != kNoticeUiLeftover)
			CHECK(NoticeReason(1u << bit, 123).find("123") != std::string::npos);
	}
	CHECK((kNoticesUnvouching & kNoticesPoint) == 0 && (kNoticesUnvouching & kNoticeDeath) == 0);
}

// The two pulse bits of design 2026-11-25-tas-pulses-keep-prediction, 7: bit 16 unvouches, bit 17 is a point notice.
static void notice_pulse_bits()
{
	CHECK(kNoticeItemNotRun == (1u << 16) && kNoticeItemNoEffect == (1u << 17) && kNoticeBits == 32);
	CHECK((kNoticesUnvouching & kNoticeItemNotRun) && !(kNoticesPoint & kNoticeItemNotRun));
	CHECK((kNoticesPoint & kNoticeItemNoEffect) && !(kNoticesUnvouching & kNoticeItemNoEffect));
	CHECK(strcmp(NoticeName(16), "pulse not run") == 0 && strcmp(NoticeName(17), "pulse without effect") == 0);
	CHECK(NoticeReason(kNoticeItemNotRun, 40, 0, "use") == "use at tick 40 is not run in the prediction");
	CHECK(NoticeReason(kNoticeItemNotRun, 40, 0, "escape") == "escape at tick 40: the main menu is mirrored in the prediction (a live run stops before it)");
	CHECK(NoticeReason(kNoticeItemNotRun, 40, 0, "quickload") == "quickload at tick 40 is not run in the prediction: the live game loads the quicksave here");
	CHECK(NoticeReason(kNoticeItemNoEffect, 41, 0, "quicksave") == "quicksave at tick 41 is not run in the prediction (it does not move the actor)");
	// No item: "a pulse".
	CHECK(NoticeReason(kNoticeItemNotRun, 40) == "a pulse at tick 40 is not run in the prediction");
	CHECK(NoticeReason(kNoticeItemNotRun, 40, 0, "") == "a pulse at tick 40 is not run in the prediction");
	CHECK(NoticeReason(kNoticeItemNoEffect, 41, 0, "") == "a pulse at tick 41 is not run in the prediction (it does not move the actor)");
	// The point bit speaks only when no unvouching bit does; the unvouching one leads.
	CHECK(NoticeReason(kNoticeItemNoEffect | kNoticeScriptZone, 5, 0, "firemode") == "the actor is in a scripted zone at tick 5; also: pulse without effect");
	CHECK(NoticeReason(kNoticeItemNoEffect | kNoticeItemNotRun, 5, 0, "use") == "use at tick 5 is not run in the prediction; also: pulse without effect");
	// A mark carries the item of the sample that made it.
	std::vector<SNoticeMark> marks;
	SNoticeScan scan;
	NoticeMarksBegin(scan, marks);
	NoticeMarksAdd(scan, 7, kNoticeItemNotRun, marks, tasg::opTriggerUse);
	NoticeMarksAdd(scan, 90, kNoticeItemNoEffect, marks, tasg::opTriggerQuicksave);
	NoticeMarksAdd(scan, 95, kNoticeScriptZone, marks);
	CHECK(marks.size() == 3);
	if (marks.size() == 3)
	{
		CHECK(marks[0].tick == 7 && marks[0].unvouching && marks[0].item == tasg::opTriggerUse);
		CHECK(marks[1].tick == 90 && !marks[1].unvouching && marks[1].item == tasg::opTriggerQuicksave);
		CHECK(marks[2].item == 0);
	}
	// An item the mark cannot name is dropped: tick 15 has a reload (bit 16, which names the sample) and a
	// no-effect pulse (bit 17); bit 16 was seen 5 ticks earlier, so only bit 17 is fresh and the reload cannot name it.
	NoticeMarksBegin(scan, marks);
	NoticeMarksAdd(scan, 10, kNoticeItemNotRun, marks, tasg::opTriggerUse);
	NoticeMarksAdd(scan, 15, kNoticeItemNotRun | kNoticeItemNoEffect, marks, tasg::opTriggerReload);
	CHECK(marks.size() == 2);
	if (marks.size() == 2) CHECK(marks[1].item == 0);
	// A click the loot window mirror takes on a corpse that holds items (design 2026-12-01-tas-corpse-use-prediction, 7):
	// pseudo items outside the trigger range, named as the clicks, with their own sentence for either item bit.
	CHECK(strcmp(PulseKeyword(kItemLootClick1), "mouse1click") == 0 && strcmp(PulseKeyword(kItemLootClick2), "mouse2click") == 0);
	CHECK(NoticeReasonItem(kNoticeItemNoEffect, 52, 0, kItemLootClick1)
		== "mouse1click at tick 52 is not run in the prediction: it clicks in the loot window, and the items it takes live are not moved");
	CHECK(NoticeReasonItem(kNoticeItemNotRun, 52, 0, kItemLootClick1)
		== "mouse1click at tick 52 is not run in the prediction: it clicks in the loot window, and the items it takes live are not moved");
	CHECK(NoticeReasonItem(kNoticeItemNoEffect, 53, 0, kItemLootClick2)
		== "mouse2click at tick 53 is not run in the prediction: it clicks in the loot window, and the items it takes live are not moved");
	CHECK(NoticeReasonItem(kNoticeItemNotRun, 53, 0, kItemLootClick2)
		== "mouse2click at tick 53 is not run in the prediction: it clicks in the loot window, and the items it takes live are not moved");
	// The click's own keyword keeps its plain sentence, by code or by keyword (only the item code tells a loot click).
	CHECK(NoticeReasonItem(kNoticeItemNotRun, 54, 0, tasg::opTriggerMouse1Click) == "mouse1click at tick 54 is not run in the prediction");
	CHECK(NoticeReason(kNoticeItemNotRun, 54, 0, PulseKeyword(kItemLootClick1)) == "mouse1click at tick 54 is not run in the prediction");
	CHECK(NoticeReasonItem(kNoticeItemNoEffect, 55, 0, tasg::opTriggerQuicksave) == NoticeReason(kNoticeItemNoEffect, 55, 0, "quicksave"));
	CHECK(NoticeReasonItem(kNoticeItemNotRun, 56, 0, 0) == "a pulse at tick 56 is not run in the prediction");
	CHECK(NoticeReason(kNoticeItemNotRun, 54, 0, PulseKeyword(tasg::opTriggerMouse1Click)) == "mouse1click at tick 54 is not run in the prediction");
	CHECK(NoticeReason(kNoticeItemNotRun, 54, 0, "mouse1click") == "mouse1click at tick 54 is not run in the prediction");
	// A mark keeps the pseudo item, as it keeps a trigger opcode.
	NoticeMarksBegin(scan, marks);
	NoticeMarksAdd(scan, 60, kNoticeItemNoEffect, marks, kItemLootClick1);
	NoticeMarksAdd(scan, 200, kNoticeItemNotRun, marks, kItemLootClick2);
	CHECK(marks.size() == 2);
	if (marks.size() == 2)
	{
		CHECK(marks[0].tick == 60 && !marks[0].unvouching && marks[0].item == kItemLootClick1);
		CHECK(marks[1].tick == 200 && marks[1].unvouching && marks[1].item == kItemLootClick2);
	}
}

// The weapon bits of design 2026-11-27-tas-fire-zoom-prediction, 6: a shot not flown (a point notice that makes no mark),
// the automatic reload and a launcher not run and a grenade thrown (unvouching), a bolt thrown (a point notice).
static void notice_weapon_bits()
{
	CHECK(kNoticeShot == (1u << 18) && kNoticeReload == (1u << 19) && kNoticeLauncher == (1u << 20) && kNoticeGrenade == (1u << 21)
		&& kNoticeBolt == (1u << 22));
	CHECK((kNoticesPoint & kNoticeShot) && !(kNoticesUnvouching & kNoticeShot));
	CHECK((kNoticesUnvouching & kNoticeReload) && !(kNoticesPoint & kNoticeReload));
	CHECK((kNoticesUnvouching & kNoticeLauncher) && !(kNoticesPoint & kNoticeLauncher));
	CHECK((kNoticesUnvouching & kNoticeGrenade) && !(kNoticesPoint & kNoticeGrenade));
	CHECK((kNoticesPoint & kNoticeBolt) && !(kNoticesUnvouching & kNoticeBolt));
	CHECK(strcmp(NoticeName(18), "shot not flown") == 0 && strcmp(NoticeName(19), "reload not run") == 0);
	CHECK(strcmp(NoticeName(20), "launcher not fired") == 0 && strcmp(NoticeName(21), "grenade thrown") == 0);
	CHECK(strcmp(NoticeName(22), "bolt thrown") == 0);
	CHECK(NoticeReason(kNoticeShot, 30) == "shot at tick 30 is not flown in the prediction (what it hits is not simulated)");
	CHECK(NoticeReason(kNoticeReload, 31) == "the weapon reloads by itself at tick 31 in the live game; the reload is not run in the prediction");
	CHECK(NoticeReason(kNoticeLauncher, 32) == "a launcher round or rocket at tick 32 is not fired in the prediction");
	CHECK(NoticeReason(kNoticeGrenade, 33) == "grenade thrown at tick 33: its flight is drawn by the editor; the explosion is not simulated");
	CHECK(NoticeReason(kNoticeBolt, 34) == "bolt thrown at tick 34: its flight is drawn by the editor");
	// The unvouching reload leads over the shot of the same tick.
	CHECK(NoticeReason(kNoticeShot | kNoticeReload, 35) == "the weapon reloads by itself at tick 35 in the live game; the reload is not run in the prediction; also: shot not flown");
	// A full-auto burst raises the shot bit every few ticks for a long time: it makes no mark, so the marks are left for
	// the notices after it (a bolt thrown at the end of the burst still gets one).
	std::vector<SNoticeMark> marks;
	SNoticeScan scan;
	NoticeMarksBegin(scan, marks);
	for (unsigned tick = 10; tick < 10000; tick += 3)
		NoticeMarksAdd(scan, tick, kNoticeShot, marks);
	CHECK(marks.empty());
	NoticeMarksAdd(scan, 10001, kNoticeShot | kNoticeBolt, marks);
	CHECK(marks.size() == 1);
	if (marks.size() == 1) CHECK(marks[0].tick == 10001 && marks[0].bits == kNoticeBolt && !marks[0].unvouching);
	NoticeMarksAdd(scan, 10002, kNoticeGrenade, marks);
	CHECK(marks.size() == 2);
	if (marks.size() == 2) CHECK(marks[1].bits == kNoticeGrenade && marks[1].unvouching);
}

// The moved bit of design 2026-11-27-tas-physics-prediction, 6.3: a joined physics object the prediction moved (simulated
// as live); a point notice that makes a mark, named after the object.
static void notice_object_moved_bit()
{
	CHECK(kNoticeObjectMoved == (1u << 23) && kNoticeBits == 32);
	CHECK((kNoticesPoint & kNoticeObjectMoved) && !(kNoticesUnvouching & kNoticeObjectMoved));
	CHECK(strcmp(NoticeName(23), "object moved") == 0 && strcmp(NoticeName(24), "touched while settling") == 0 && strcmp(NoticeName(32), "?") == 0);
	CHECK(NoticeReason(kNoticeObjectMoved, 412, 0, 0, "gar_dolg_pass_gates") == "gar_dolg_pass_gates is moved by the prediction at tick 412 (simulated as live)");
	CHECK(NoticeReason(kNoticeObjectMoved, 412) == "an object is moved by the prediction at tick 412 (simulated as live)");
	// Fixer round 2: a grenade mark's name in the tick's one slot is no object's name.
	CHECK(NoticeReason(kNoticeObjectMoved | kNoticeBlast, 412, 0, 0, "grenade_rgd5|boom|0|0|-|0|0").find("an object is moved by the prediction at tick 412") == 0);
	CHECK(NoticeReason(kNoticeSettlingContact, 9, 0, 0, "grenade_rgd5|throw") == "an object is touched by the prediction at tick 9 while it still settles (live it may lie a little elsewhere)");
	// It makes a mark of its own (a point mark), unlike the shot bit.
	std::vector<SNoticeMark> marks;
	SNoticeScan scan;
	NoticeMarksBegin(scan, marks);
	NoticeMarksAdd(scan, 412, kNoticeObjectMoved, marks);
	CHECK(marks.size() == 1);
	if (marks.size() == 1) CHECK(marks[0].tick == 412 && marks[0].bits == kNoticeObjectMoved && !marks[0].unvouching);
}

// The settling-contact bit of design 2026-12-01-tas-corpse-ragdoll-prediction, 6: a joined dead body touched by the
// prediction while it still settled by itself; a point notice that makes a mark, named after the body, never unvouching.
static void notice_settling_contact_bit()
{
	CHECK(kNoticeSettlingContact == (1u << 24) && kNoticeBits == 32);
	CHECK((kNoticesPoint & kNoticeSettlingContact) && !(kNoticesUnvouching & kNoticeSettlingContact));
	CHECK(strcmp(NoticeName(24), "touched while settling") == 0);
	CHECK(NoticeReason(kNoticeSettlingContact, 1371, 0, 0, "rad_stalker_dead") == "rad_stalker_dead is touched by the prediction at tick 1371 while it still settles (live it may lie a little elsewhere)");
	CHECK(NoticeReason(kNoticeSettlingContact, 5) == "an object is touched by the prediction at tick 5 while it still settles (live it may lie a little elsewhere)");
	// After an unvouching bit it is only named.
	CHECK(NoticeReason(kNoticeSettlingContact | kNoticeBeyondOnline, 9) == "objects beyond the online radius are not loaded (from tick 9); also: touched while settling");
	std::vector<SNoticeMark> marks;
	SNoticeScan scan;
	NoticeMarksBegin(scan, marks);
	NoticeMarksAdd(scan, 1371, kNoticeSettlingContact, marks);
	CHECK(marks.size() == 1);
	if (marks.size() == 1) CHECK(marks[0].tick == 1371 && marks[0].bits == kNoticeSettlingContact && !marks[0].unvouching);
}

// The not-predicted bit of plan 2026-12-03-tas-loot-live-vs-true, A5: an operation the frozen world refuses and the live
// game runs; unvouching, named "<kind>|<name>" by the sample's notice object.
static void notice_not_predicted_bit()
{
	CHECK(kNoticeNotPredicted == (1u << 25) && kNoticeBits == 32);
	CHECK((kNoticesUnvouching & kNoticeNotPredicted) && !(kNoticesPoint & kNoticeNotPredicted));
	CHECK((kNoticesNamed & kNoticeNotPredicted) && (kNoticesNamed & kNoticeObjectMoved) && (kNoticesNamed & kNoticeSettlingContact));
	CHECK(strcmp(NoticeName(25), "not predicted") == 0);
	CHECK(NoticeReason(kNoticeNotPredicted, 1376, 0, 0, "eat|medkit") == "eat 'medkit' at tick 1376 is not predicted: the frozen world does not eat items from a window");
	CHECK(NoticeReason(kNoticeNotPredicted, 5, 0, 0, "drop|wpn_ak74") == "drop 'wpn_ak74' at tick 5 is not predicted: with tas_editor_predict_drops 0, or for a used-up item (the game destroys it), the bolt, a grenade of a thrown kind (tas_editor_predict_grenades 0) or a thrown grenade that is not used up yet, the frozen world does not drop it");
	CHECK(NoticeReason(kNoticeNotPredicted, 5, 0, 0, "fall|wpn_ak74") == "the fall of 'wpn_ak74' at tick 5 is not predicted: tas_ignore_item_collision 0: live, the item can touch the actor");
	CHECK(NoticeReason(kNoticeNotPredicted, 5, 0, 0, "attach|wpn_addon_scope") == "attach 'wpn_addon_scope' at tick 5 is not predicted: the frozen world does not attach addons");
	CHECK(NoticeReason(kNoticeNotPredicted, 5, 0, 0, "detach|wpn_ak74") == "detach 'wpn_ak74' at tick 5 is not predicted: the frozen world does not detach addons");
	CHECK(NoticeReason(kNoticeNotPredicted, 5, 0, 0, "artefact|af_medusa") == "artefact activation of 'af_medusa' at tick 5 is not predicted: the frozen world does not activate artefacts");
	CHECK(NoticeReason(kNoticeNotPredicted, 5, 0, 0, "unload|wpn_val") == "unload magazine of 'wpn_val' at tick 5 is not predicted: the frozen world does not unload magazines");
	CHECK(NoticeReason(kNoticeNotPredicted, 5, 0, 0, "reload|wpn_ak74") == "the reload of 'wpn_ak74' at tick 5 is not predicted: live, it unloads into a new ammo box, and the frozen world spawns nothing");
	CHECK(NoticeReason(kNoticeNotPredicted, 5, 0, 0, "key|medkit") == "key 'medkit' in the inventory window at tick 5 is not predicted: the window forwards it to the actor, and the frozen world does not run its action there (use, reload, a firearm's ammo type, launcher; drop with tas_editor_predict_drops 0)");
	CHECK(NoticeReason(kNoticeNotPredicted, 5, 0, 0, "info|rad_stalker_dead") == "the info transfer of 'rad_stalker_dead' at tick 5 is not predicted: the actor receives its info portions live and their scripts run");
	CHECK(NoticeReason(kNoticeNotPredicted, 1373, 0, 0, "deathdrop|rad_stalker_dead") == "loot of 'rad_stalker_dead' at tick 1373 is not predicted: its death drop is not in the save (random per load)");
	CHECK(NoticeReason(kNoticeNotPredicted, 1400, 0, 0, "fire|wpn_ak74") == "firing 'wpn_ak74' at tick 1400 is not predicted: its condition is random per run");
	// Without a name, or with a kind this build does not know.
	CHECK(NoticeReason(kNoticeNotPredicted, 7) == "an operation at tick 7 is not predicted");
	CHECK(NoticeReason(kNoticeNotPredicted, 7, 0, 0, "wpn_ak74") == "'wpn_ak74' at tick 7 is not predicted");
	CHECK(NoticeReason(kNoticeNotPredicted, 7, 0, 0, "repair|wpn_ak74") == "repair 'wpn_ak74' at tick 7 is not predicted");
	// It leads before a point notice and after an earlier unvouching bit is only named.
	CHECK(NoticeReason(kNoticeNotPredicted | kNoticeObjectMoved, 7, 0, 0, "eat|medkit") == "eat 'medkit' at tick 7 is not predicted: the frozen world does not eat items from a window; also: object moved");
	CHECK(NoticeReason(kNoticeNotPredicted | kNoticeBeyondOnline, 9) == "objects beyond the online radius are not loaded (from tick 9); also: not predicted");
	std::vector<SNoticeMark> marks;
	SNoticeScan scan;
	NoticeMarksBegin(scan, marks);
	NoticeMarksAdd(scan, 1376, kNoticeNotPredicted, marks);
	CHECK(marks.size() == 1);
	if (marks.size() == 1) CHECK(marks[0].tick == 1376 && marks[0].bits == kNoticeNotPredicted && marks[0].unvouching);
	// Each operation is its own mark within the gap when its notice object differs (S6 gate row 3: the eat of a medkit
	// 3 ticks after the corpse's info transfer); the same object within the gap stays one mark (the shots of one
	// random-condition weapon); without an object the gap rule alone holds.
	NoticeMarksBegin(scan, marks);
	NoticeMarksAdd(scan, 1373, kNoticeNotPredicted, marks, 0, "info|rad_stalker_dead");
	NoticeMarksAdd(scan, 1376, kNoticeNotPredicted, marks, 0, "eat|medkit");
	NoticeMarksAdd(scan, 1378, kNoticeNotPredicted, marks, 0, "unload|wpn_val");
	NoticeMarksAdd(scan, 1400, kNoticeNotPredicted, marks, 0, "fire|wpn_ak74");
	NoticeMarksAdd(scan, 1404, kNoticeNotPredicted, marks, 0, "fire|wpn_ak74");
	NoticeMarksAdd(scan, 1408, kNoticeNotPredicted, marks, 0, "fire|wpn_ak74");
	NoticeMarksAdd(scan, 1410, kNoticeNotPredicted | kNoticeBeyondOnline, marks, 0, "fire|wpn_ak74");
	NoticeMarksAdd(scan, 1412, kNoticeNotPredicted, marks);
	CHECK(marks.size() == 5);
	if (marks.size() == 5) {
		CHECK(marks[0].tick == 1373 && marks[1].tick == 1376 && marks[2].tick == 1378 && marks[3].tick == 1400 && marks[4].tick == 1410);
		CHECK(marks[1].bits == kNoticeNotPredicted && marks[1].unvouching && marks[2].bits == kNoticeNotPredicted);
		CHECK(marks[4].bits == kNoticeBeyondOnline);
	}
}

// The notices of tas_replayer_ui_isolation 0 (plan 2026-12-03-tas-loot-live-vs-true, D): the leftover cursor (bit 26, a
// point notice) and every double click of a program, two presses on one cell 1..125 ticks apart, decided by real time: a
// warning for 1..10 ticks (bit 27, a point notice, the prediction stays vouched), unvouching for 11..125 (bit 28).
static void notice_ui_switch0_bits()
{
	CHECK(kNoticeUiLeftover == (1u << 26) && kNoticeUiDoubleClick == (1u << 27) && kNoticeUiDoubleClickRealTime == (1u << 28));
	CHECK(kNoticeBits == 32);
	CHECK((kNoticesPoint & kNoticeUiLeftover) && !(kNoticesUnvouching & kNoticeUiLeftover));
	CHECK((kNoticesPoint & kNoticeUiDoubleClick) && !(kNoticesUnvouching & kNoticeUiDoubleClick));
	CHECK((kNoticesUnvouching & kNoticeUiDoubleClickRealTime) && !(kNoticesPoint & kNoticeUiDoubleClickRealTime));
	CHECK((kNoticesNamed & kNoticeUiDoubleClick) && (kNoticesNamed & kNoticeUiDoubleClickRealTime) && !(kNoticesNamed & kNoticeUiLeftover));
	CHECK(strcmp(NoticeName(26), "leftover cursor") == 0);
	CHECK(strcmp(NoticeName(27), "real-time double click (warning)") == 0 && strcmp(NoticeName(28), "real-time double click") == 0);
	// The split: K = 1, 10 warn; 11, 125 unvouch; 0 (one frame) and 126 are no notice.
	CHECK(kUiDoubleClickWarnTicks == 10 && kUiDoubleClickMaxTicks == 125);
	CHECK(UiDoubleClickNotice(0) == 0);
	CHECK(UiDoubleClickNotice(1) == kNoticeUiDoubleClick);
	CHECK(UiDoubleClickNotice(5) == kNoticeUiDoubleClick);
	CHECK(UiDoubleClickNotice(10) == kNoticeUiDoubleClick);
	CHECK(UiDoubleClickNotice(11) == kNoticeUiDoubleClickRealTime);
	CHECK(UiDoubleClickNotice(24) == kNoticeUiDoubleClickRealTime);
	CHECK(UiDoubleClickNotice(125) == kNoticeUiDoubleClickRealTime);
	CHECK(UiDoubleClickNotice(126) == 0);
	CHECK(UiDoubleClickNotice(100000) == 0);
	for (unsigned k = 1; k <= 126; ++k)
	{
		const unsigned bit = UiDoubleClickNotice(k);
		CHECK(k <= 10 ? bit == kNoticeUiDoubleClick : (k <= 125 ? bit == kNoticeUiDoubleClickRealTime : bit == 0));
	}
	// The words, exactly as the plan has them; the gap rides in the notice object "dbclick|<K>".
	CHECK(UiLeftoverText() == "window click before any cursorX/cursorY of the program uses the leftover cursor");
	CHECK(NoticeReason(kNoticeUiLeftover, 1373) == "window click before any cursorX/cursorY of the program uses the leftover cursor");
	CHECK(UiDoubleClickText(1376, 1) == "double click at tick 1376 (presses 1 ticks apart) is decided by real time while tas_replayer_ui_isolation is 0");
	CHECK(NoticeReason(kNoticeUiDoubleClick, 1376, 0, 0, "dbclick|1") == "double click at tick 1376 (presses 1 ticks apart) is decided by real time while tas_replayer_ui_isolation is 0");
	CHECK(NoticeReason(kNoticeUiDoubleClick, 1385, 0, 0, "dbclick|10") == "double click at tick 1385 (presses 10 ticks apart) is decided by real time while tas_replayer_ui_isolation is 0");
	CHECK(NoticeReason(kNoticeUiDoubleClickRealTime, 1386, 0, 0, "dbclick|11") == "double click at tick 1386 (presses 11 ticks apart) is decided by real time while tas_replayer_ui_isolation is 0");
	CHECK(NoticeReason(kNoticeUiDoubleClickRealTime, 1500, 0, 0, "dbclick|125") == "double click at tick 1500 (presses 125 ticks apart) is decided by real time while tas_replayer_ui_isolation is 0");
	// Without its object (another named notice took the tick) the gap is left out.
	CHECK(NoticeReason(kNoticeUiDoubleClickRealTime, 1400) == "double click at tick 1400 is decided by real time while tas_replayer_ui_isolation is 0");
	CHECK(NoticeReason(kNoticeUiDoubleClick, 1400, 0, 0, "eat|medkit") == "double click at tick 1400 is decided by real time while tas_replayer_ui_isolation is 0");
	// An unvouching double click leads before a point notice; a warning gives way to an unvouching bit.
	CHECK(NoticeReason(kNoticeUiDoubleClickRealTime | kNoticeUiLeftover, 1399, 0, 0, "dbclick|24") == "double click at tick 1399 (presses 24 ticks apart) is decided by real time while tas_replayer_ui_isolation is 0; also: leftover cursor");
	CHECK(NoticeReason(kNoticeUiDoubleClick | kNoticeNotPredicted, 1376, 0, 0, "info|rad_stalker_dead") == "the info transfer of 'rad_stalker_dead' at tick 1376 is not predicted: the actor receives its info portions live and their scripts run; also: real-time double click (warning)");
	CHECK(NoticeReason(kNoticeUiLeftover | kNoticeNotPredicted, 1373, 0, 0, "info|rad_stalker_dead") == "the info transfer of 'rad_stalker_dead' at tick 1373 is not predicted: the actor receives its info portions live and their scripts run; also: leftover cursor");
	// Marks: the warning is a point mark, the real-time one unvouches; radmain2's line 38 (presses at 1375 and 1376).
	std::vector<SNoticeMark> marks;
	SNoticeScan scan;
	NoticeMarksBegin(scan, marks);
	NoticeMarksAdd(scan, 1373, kNoticeUiLeftover, marks);
	NoticeMarksAdd(scan, 1376, kNoticeUiDoubleClick, marks);
	NoticeMarksAdd(scan, 1500, kNoticeUiDoubleClickRealTime, marks);
	CHECK(marks.size() == 3);
	if (marks.size() == 3) {
		CHECK(marks[0].tick == 1373 && marks[0].bits == kNoticeUiLeftover && !marks[0].unvouching);
		CHECK(marks[1].tick == 1376 && marks[1].bits == kNoticeUiDoubleClick && !marks[1].unvouching);
		CHECK(marks[2].tick == 1500 && marks[2].bits == kNoticeUiDoubleClickRealTime && marks[2].unvouching);
	}
}

// The change-level box's verdict marks: point notices that never end the trust in the prediction.
static void notice_level_change_verdicts()
{
	CHECK(kNoticeLevelChangeApproved == (1u << 12) && kNoticeLevelChangeRejected == (1u << 13));
	CHECK(strcmp(NoticeName(12), "level change approved") == 0);
	CHECK(strcmp(NoticeName(13), "level change rejected") == 0);
	CHECK(NoticeReason(kNoticeLevelChangeApproved, 40) == "level change approved at tick 40 (approximate)");
	CHECK(NoticeReason(kNoticeLevelChangeRejected, 41) == "level change rejected at tick 41");
	const unsigned both = kNoticeLevelChangeApproved | kNoticeLevelChangeRejected;
	CHECK((kNoticesPoint & both) == both);
	CHECK((kNoticesUnvouching & both) == 0);
	CHECK(kNoticeLevelChangeExact == (1u << 14) && kNoticeLevelChangeStays == (1u << 15) && kNoticeBits == 32);
	CHECK(((kNoticesPoint & (kNoticeLevelChangeExact | kNoticeLevelChangeStays)) == (kNoticeLevelChangeExact | kNoticeLevelChangeStays)) && !(kNoticesUnvouching & (kNoticeLevelChangeExact | kNoticeLevelChangeStays)));
	// The exact bit drops "(approximate)"; the verdict rides after an unvouching reason without its helper bits.
	CHECK(NoticeReason(kNoticeLevelChangeApproved | kNoticeLevelChangeExact, 40) == "level change approved at tick 40");
	CHECK(NoticeReason(kNoticeLevelChanger | kNoticeLevelChangeApproved, 7) == "shape contact with a level changer at tick 7; level change approved at tick 7 (approximate)");
	CHECK(NoticeReason(kNoticeLevelChanger | kNoticeLevelChangeApproved | kNoticeLevelChangeExact | kNoticeScriptZone, 7)
		== "shape contact with a level changer at tick 7; level change approved at tick 7; also: script zone");
}

// The words of a verdict as the label, the tile and the console say them.
static void notice_level_change_verdict_text()
{
	const float warp[3] = { 1.f, 2.5f, -3.f };
	CHECK(LevelChangeVerdictText(kNoticeLevelChangeApproved, 40, 0) == "level change approved at tick 40 (approximate)");
	CHECK(LevelChangeVerdictText(kNoticeLevelChangeApproved | kNoticeLevelChangeExact, 40, 0) == "level change approved at tick 40");
	CHECK(LevelChangeVerdictText(kNoticeLevelChangeApproved | kNoticeLevelChangeExact, 123, 0) == "level change approved at tick 123");   // a live run's tick
	CHECK(LevelChangeVerdictText(kNoticeLevelChangeRejected, 41, warp) == "level change rejected at tick 41, warped to 1.00, 2.50, -3.00");
	CHECK(LevelChangeVerdictText(kNoticeLevelChangeRejected | kNoticeLevelChangeStays, 41, warp) == "level change rejected at tick 41, no reject point (stays inside)");
	CHECK(LevelChangeVerdictText(kNoticeLevelChanger, 41, warp).empty());
}

static void notice_marks_where_a_notice_appears()
{
	std::vector<SNoticeMark> marks;
	SNoticeScan scan;
	NoticeMarksBegin(scan, marks);
	for (unsigned t = 1; t < 200; ++t) NoticeMarksAdd(scan, t, kNoticeScriptZone, marks);          // a lasting notice: one mark
	NoticeMarksAdd(scan, 150, kNoticeScriptZone | kNoticeTutorial, marks);                       // a new bit on a tick of a lasting one
	NoticeMarksAdd(scan, 160, kNoticeTutorial, marks);                                            // within the gap: no new mark
	NoticeMarksAdd(scan, 160 + kNoticeMarkGapTicks + 1, kNoticeTutorial, marks);                  // after the gap: a new mark
	NoticeMarksAdd(scan, 300, kNoticeDeath, marks);                                               // the death is a horizon, not a mark
	CHECK(marks.size() == 3);
	if (marks.size() == 3)
	{
		CHECK(marks[0].tick == 1 && marks[0].bits == kNoticeScriptZone && marks[0].unvouching);
		CHECK(marks[1].tick == 150 && marks[1].bits == kNoticeTutorial && !marks[1].unvouching);
		CHECK(marks[2].tick == 160 + kNoticeMarkGapTicks + 1 && !marks[2].unvouching);
	}
	// Bounded.
	NoticeMarksBegin(scan, marks);
	for (unsigned t = 0; t < 100000; t += kNoticeMarkGapTicks + 2) NoticeMarksAdd(scan, t, kNoticeShellContact, marks);
	CHECK(marks.size() == kNoticeMarksMax);
}

// The fake model learns notices: the status says from which tick the path is unvouched, and why.
static void fake_model_learns_notices()
{
	CFakeModel m;
	SStatusView st; m.Status(st);
	CHECK(st.unvouched_from == UINT_MAX && st.unvouched_reason.empty());
	AddDemoNotices(m);
	m.Status(st);
	CHECK(st.unvouched_from == 300);                                     // the near character at 200 is a point notice
	CHECK(st.unvouched_reason == "contact with a character at tick 300");
	CHECK(m.Sample(200).notices == kNoticeNearCharacter && m.Sample(500).notices == kNoticeCharacterContact);
}

// ---------------------------------------------------------------------------------------------
// The prediction chip
// ---------------------------------------------------------------------------------------------
struct SPanelRig
{
	CContext c; CFakeModel model; SViewState view; std::vector<SNodeView> nodes; SDrawLog log;
	SPanelRig() { ResetPanelState(); DefaultViewState(view); BuildNodeViews(model, nodes); }
	SFrameContext Frame() { BuildNodeViews(model, nodes); SFrameContext f = { &c, &model, &view, &nodes }; return f; }
};

static void prediction_chip_names_the_reason()
{
	SPanelRig rig;
	AddDemoNotices(rig.model);
	const float w = 1920, h = 1080;
	const SRect bar = MakeRect(0, 0, w, 44);
	STopBarRects t;
	SInput in = MakeInput(5, 500, 0); in.screen_w = w; in.screen_h = h; in.scale = 1;
	rig.c.BeginFrame(in, &g_atlas);
	{ SFrameContext f = rig.Frame(); TopBarLayout(f, bar, t); }
	rig.c.EndFrame();
	const float px = (t.prediction.x0 + t.prediction.x1) * 0.5f, py = (t.prediction.y0 + t.prediction.y1) * 0.5f;
	for (int frame = 0; frame < 2; ++frame)
	{
		in = MakeInput(px, py, 1 + frame); in.screen_w = w; in.screen_h = h; in.scale = 1;
		rig.c.BeginFrame(in, &g_atlas);
		SFrameContext f = rig.Frame(); TopBar(f, bar);
		rig.c.EndFrame();
	}
	CHECK(rig.c.TooltipText() == "PREDICTED, unvouched from tick 300: contact with a character at tick 300");
}

// ---------------------------------------------------------------------------------------------
// The timeline
// ---------------------------------------------------------------------------------------------
static void timeline_marks_say_why()
{
	SPanelRig rig;
	AddDemoNotices(rig.model);
	rig.view.timeline_first_tick = 0; rig.view.timeline_ticks_visible = 800;
	SPanelRects rects; LayoutPanels(1920, 1080, 1, rig.view, false, rects);
	const SRect r = rects.timeline;
	const STimelineMap map = TimelineMapOf(r, 1, rig.view);
	const float grid_top = r.y0 + kTimelineRulerH;
	struct SProbe { unsigned tick; const char* tip; bool full; };
	const SProbe probes[3] = {
		{ 200, "Point notice: a character is near the actor at tick 200", false },
		{ 300, "Notice: contact with a character at tick 300", true },
		{ 500, "Notice: contact with a character at tick 500", true } };
	for (int p = 0; p < 3; ++p)
	{
		const float x = floorf(TickToX(map, (float)probes[p].tick));
		for (int frame = 0; frame < 2; ++frame)
		{
			rig.log = SDrawLog();
			rig.c.Draw().SetLog(&rig.log);
			SInput in = MakeInput(x + 0.5f, grid_top + 2, 1 + p + frame * 0.1); in.screen_w = 1920; in.screen_h = 1080; in.scale = 1;
			rig.c.BeginFrame(in, &g_atlas);
			SFrameContext f = rig.Frame(); STimelineResult out; TimelinePanel(f, r, out);
			rig.c.EndFrame();
			rig.c.Draw().SetLog(0);
		}
		CHECK(rig.c.TooltipText() == probes[p].tip);
		// A point notice hangs half as far down as an unvouching one.
		CHECK(FillNear(rig.log, kWarning, x, grid_top + 1, 1));
		CHECK(FillNear(rig.log, kWarning, x, grid_top + kTimelineNoticeH - 1, 1) == probes[p].full);
	}
	// The second contact at tick 310 is part of the mark at 300; the death at 600 makes none.
	const float x310 = floorf(TickToX(map, 310.f)), x600 = floorf(TickToX(map, 600.f));
	CHECK(!FillNear(rig.log, kWarning, x310, grid_top + 1, 0));
	CHECK(!FillNear(rig.log, kWarning, x600, grid_top + 1, 0));
}

// ---------------------------------------------------------------------------------------------
// The world
// ---------------------------------------------------------------------------------------------
static SVec V(float x, float y, float z) { SVec v = { x, y, z }; return v; }

static SWorldFrame MakeWorldFrame(const SVec& eye, const SVec& target)
{
	const float w = 1920, h = 1080;
	SWorldFrame fr;
	fr.view = LookTo(eye, Sub(target, eye), V(0, 1, 0));
	fr.proj = Perspective(VerticalFovDeg(90, w / h), w / h, 0.1f, 2000);
	fr.eye = eye;
	fr.right = V(fr.view.m[0], fr.view.m[4], fr.view.m[8]);
	fr.up = V(fr.view.m[1], fr.view.m[5], fr.view.m[9]);
	fr.screen_w = w; fr.screen_h = h;
	fr.world_rect = MakeRect(0, 0, w, h);
	return fr;
}

struct SWorldRig
{
	CFakeModel* model; SViewState view; std::vector<SNodeView> nodes; CContext ctx; CFakeWorld world; SDragPayload drag;
	CWorldDrawList list; SWorldFrame frame; SWorldResult result; SDrawLog log; double time;
	explicit SWorldRig(CFakeModel* m) : model(m), time(1)
	{
		ResetPanelState(); ResetWorldState(); DefaultViewState(view);
		memset(&drag, 0, sizeof(drag)); drag.element_id = -1;
		frame = MakeWorldFrame(V(-10, 50, -18), V(-10, 0, 30));
	}
	void Frame(float x, float y)
	{
		SInput in = MakeInput(x, y, time); time += 0.05;
		log = SDrawLog();
		ctx.Draw().SetLog(&log);
		ctx.BeginFrame(in, &g_atlas);
		BuildNodeViews(*model, nodes);
		SFrameContext f = { &ctx, model, &view, &nodes };
		list.Clear();
		BuildWorld(f, frame, world, drag, list, result);
		ctx.EndFrame();
		ctx.Draw().SetLog(0);
	}
};

static void world_marks_say_why_and_where()
{
	CFakeModel m;
	AddDemoNotices(m);
	SWorldRig rig(&m);
	rig.Frame(5, 5);
	const SWorldState& s = WorldState();
	CHECK(s.notice_marks.size() == 3);               // 200 (point), 300 and 500; not 310, not 600
	// Each drawn mark stands where its sample is on the screen.
	int drawn300 = -1;
	for (size_t k = 0; k < s.notice_drawn.size(); ++k)
	{
		const SNoticeMark& mk = s.notice_marks[s.notice_drawn[k]];
		const SSample& smp = m.Sample(mk.tick);
		const SVec p = V(smp.pos[0], smp.pos[1], smp.pos[2]);
		float sx = 0, sy = 0, depth = 0;
		CHECK(Project(Mul(rig.frame.view, rig.frame.proj), p, 1920, 1080, sx, sy, depth));
		CHECK(fabsf(s.notice_xy[k * 2] - sx) < 1.5f && fabsf(s.notice_xy[k * 2 + 1] - sy) < 1.5f);
		if (mk.tick == 300) drawn300 = (int)k;
	}
	CHECK(drawn300 >= 0);
	// The mark at the first unvouched tick says the whole reason; the next unvouching one its short name.
	CHECK(FindText(rig.log, "contact with a character at tick 300") != 0);
	CHECK(FindText(rig.log, "character contact") != 0);
	CHECK(FindTextContaining(rig.log, "near the actor") == 0);    // a point notice has no words, only its dot and its hover
	// The pointer on a mark: no ghost of the trail there, the whole reason in the tooltip box.
	if (drawn300 >= 0)
	{
		rig.Frame(s.notice_xy[drawn300 * 2], s.notice_xy[drawn300 * 2 + 1]);
		CHECK(rig.result.hover_tick == -1);
	}
}

// The horizon stands as a pill with its reason at the path's last tick (spec 12).
class CHorizonModel : public CFakeModel {
public:
	virtual void Status(SStatusView& out) const
	{
		CFakeModel::Status(out);
		out.status = eStatusPredictedTo; out.horizon = eHorizonStall; out.tick = 400; out.reason = "wait 'zone(1, 2, 3 | 1, 1, 1, 0, 0)' did not resolve";
	}
};

static void world_horizon_marker_with_reason()
{
	CHorizonModel m;
	SWorldRig rig(&m);
	rig.Frame(5, 5);
	CHECK(WorldState().horizon_drawn_tick == 400);
	CHECK(FindText(rig.log, "Prediction ends: wait 'zone(1, 2, 3 | 1, 1, 1, 0, 0)' did not resolve") != 0);
	// The script's end is no horizon to mark.
	CFakeModel plain;
	SWorldRig rig2(&plain);
	rig2.Frame(5, 5);
	CHECK(WorldState().horizon_drawn_tick == -1);
}

// Review B-18: when the game outside leaves lockstep after the script's last cell, the tail after the
// finish is named as not covered, and the verified edge ends at the finish.
static void world_tail_outside_lockstep_is_named()
{
	CFakeModel m;
	SWorldRig rig(&m);
	rig.Frame(5, 5);
	CHECK(WorldState().tail_drawn_tick == -1);
	m.info_tail_covered = false;
	rig.Frame(5, 5);
	CHECK(m.FinishTick() >= 0 && WorldState().tail_drawn_tick == m.FinishTick());
	CHECK(FindTextContaining(rig.log, "not verified") != 0);
}

// ---------------------------------------------------------------------------------------------
// The inspector
// ---------------------------------------------------------------------------------------------
static void inspector_names_the_first_reason()
{
	SPanelRig rig;
	AddDemoNotices(rig.model);
	BuildNodeViews(rig.model, rig.nodes);
	// The row in force at tick 300, and one that is not.
	int in_force = -1, other = -1;
	for (size_t i = 0; i < rig.nodes.size(); ++i)
	{
		const SNodeView& v = rig.nodes[i];
		if (!v.reached || v.tick < 0) continue;
		int next = INT_MAX;
		for (size_t k = i + 1; k < rig.nodes.size(); ++k) if (rig.nodes[k].reached && rig.nodes[k].tick > v.tick) { next = rig.nodes[k].tick; break; }
		if (v.tick <= 300 && 300 < next) in_force = v.node; else if (other < 0) other = v.node;
	}
	CHECK(in_force >= 0 && other >= 0);
	const SRect r = MakeRect(1568, 56, 340, 782);
	for (int pass = 0; pass < 2; ++pass)
	{
		rig.view.selected_nodes.assign(1, pass == 0 ? in_force : other);
		rig.log = SDrawLog();
		rig.c.Draw().SetLog(&rig.log);
		rig.c.BeginFrame(MakeInput(5, 5, 1 + pass), &g_atlas);
		SFrameContext f = rig.Frame(); SDragPayload drag; memset(&drag, 0, sizeof(drag)); drag.element_id = -1;
		InspectorPanel(f, r, &drag);
		rig.c.EndFrame();
		rig.c.Draw().SetLog(0);
		const bool shown = Width(PanelState().ins_notice) > 0;
		CHECK(shown == (pass == 0));
		CHECK((FindTextContaining(rig.log, "Unvouched from here") != 0) == (pass == 0));
	}
}

// ---------------------------------------------------------------------------------------------
// Statistics and badges
// ---------------------------------------------------------------------------------------------
class CVerifiedModel : public CFakeModel {
public:
	virtual void Status(SStatusView& out) const { CFakeModel::Status(out); out.verify = eVerifyVerified; }
};

struct SStatsRig
{
	CContext ctx; SViewState view; std::vector<SNodeView> rows; SDrawLog log; SPanelRects rects;
	SStatsRig() { ResetPanelState(); DefaultViewState(view); view.show_stats = true; }
	void Run(IEditorModel& model, double time)
	{
		log = SDrawLog();
		ctx.Draw().SetLog(&log);
		LayoutPanels(1920, 1080, 1, view, false, rects);
		SInput in = MakeInput(1900, 20, time); in.screen_w = 1920; in.screen_h = 1080; in.scale = 1;
		ctx.BeginFrame(in, &g_atlas);
		BuildNodeViews(model, rows);
		SFrameContext f = { &ctx, &model, &view, &rows };
		StatsPanel(f, rects.stats);
		ctx.EndFrame();
		ctx.Draw().SetLog(0);
	}
};

static void jumps_show_the_bots_values()
{
	CFakeModel m;
	SStatsRig rig;
	PanelState().st_tab = eStatsJumps;
	rig.Run(m, 1);
	CHECK(FindText(rig.log, "17 / 3 / 0.250") == 0);
	// The strafed jumps of the demo with the bot's summaries over their air.
	std::vector<int> strafed;
	for (size_t i = 0; i < rig.rows.size(); ++i) if (rig.rows[i].is_jump && rig.rows[i].strafed && rig.rows[i].reached) strafed.push_back((int)i);
	CHECK(strafed.size() == 2);
	if (strafed.size() == 2)
	{
		const SNodeView& a = rig.rows[strafed[0]];
		const SBotJumpView bot = { (unsigned)a.tick + 1, (unsigned)a.tick_landing, 2, 17, 3, 0.25f };
		m.bot_jumps.push_back(bot);
		rig.Run(m, 2);
		CHECK(FindText(rig.log, "Bot k/m/err") != 0);                    // with summaries the column is kept before the speed at take-off
		CHECK(FindText(rig.log, "17 / 3 / 0.250") != 0);
	}
}

static void badge_for_a_strafed_jump_the_bot_did_not_steer()
{
	CFakeModel m;
	std::vector<SNodeView> rows;
	BuildNodeViews(m, rows);
	int strafed = -1;
	for (size_t i = 0; i < rows.size() && strafed < 0; ++i) if (rows[i].is_jump && rows[i].strafed && rows[i].reached) strafed = (int)i;
	CHECK(strafed >= 0);
	if (strafed < 0) return;
	std::vector<SWorldBadge> b;
	NodeBadges(m, rows[strafed], b);
	for (size_t k = 0; k < b.size(); ++k) CHECK(b[k].text.find("bot idle") == std::string::npos);
	// A movement key held on the jump tick and a tick of one step: neither reason of X6 holds, the badge
	// names none.
	m.bot_never_steers = true;
	m.Load(FakeDemoScript());
	BuildNodeViews(m, rows);
	CHECK((m.Sample((size_t)rows[strafed].tick).mstate_wishful & 15u) != 0);
	NodeBadges(m, rows[strafed], b);
	bool found = false;
	for (size_t k = 0; k < b.size(); ++k) if (b[k].text == "bot idle") found = true;
	CHECK(found);
	// No movement key on the jump tick: the badge says so.
	m.wishful_mask = 0;
	m.Load(FakeDemoScript());
	BuildNodeViews(m, rows);
	NodeBadges(m, rows[strafed], b);
	found = false;
	for (size_t k = 0; k < b.size(); ++k) if (b[k].text == "bot idle: no key") found = true;
	CHECK(found);
	m.info_lockstep = 2;
	NodeBadges(m, rows[strafed], b);
	found = false;
	for (size_t k = 0; k < b.size(); ++k) if (b[k].text == "bot idle: tick x2") found = true;
	CHECK(found);
}

// X14: the finish of a live run that met a level changer is its trigger tick, not "about".
static void live_changer_tick_is_the_finish()
{
	CVerifiedModel m;
	m.changer_notices = true;
	SLevelChangerView lc; m.LevelChanger(0, lc);
	m.start_pos[0] = lc.shapes[0].center[0] - 3; m.start_pos[1] = 0; m.start_pos[2] = lc.shapes[0].center[2] - 3;
	m.Load(FakeDemoScript());
	SStatsRig rig;
	PanelState().st_tab = eStatsSummary;
	rig.Run(m, 1);
	const bool predicted = FindTextContaining(rig.log, "about ") != 0 || FindText(rig.log, "not reached") != 0 || FindText(rig.log, "at the start") != 0;
	CHECK(predicted);
	m.live_changer_tick = 420;
	rig.Run(m, 2);
	CHECK(FindText(rig.log, "4.20 s") != 0);
	CHECK(FindTextContaining(rig.log, "about ") == 0);
	// Not from a verdict of an older text: without a current verification the finish is predicted again.
	CFakeModel unverified;
	unverified.live_changer_tick = 420;
	rig.Run(unverified, 3);
	CHECK(FindText(rig.log, "4.20 s") == 0);
}

// The strikes of a predicted zone (design 2026-12-06-tas-electra-prediction, E5, E6): bit 29 is a point notice named by
// its object, and the path-deciding cases are bit 25 kinds with their own sentences.
static void notice_zone_strike_bit()
{
	CHECK(kNoticeZoneStrike == (1u << 29) && kNoticeBits == 32);
	CHECK((kNoticesPoint & kNoticeZoneStrike) && !(kNoticesUnvouching & kNoticeZoneStrike) && (kNoticesNamed & kNoticeZoneStrike));
	CHECK(strcmp(NoticeName(29), "zone strike") == 0);
	CHECK(NoticeReason(kNoticeZoneStrike, 2023, 0, 0, "pri_zone_witches_galantine") == "pri_zone_witches_galantine strikes the actor at tick 2023");
	CHECK(NoticeReason(kNoticeZoneStrike, 2023, 0, 0, "pri_zone_witches_galantine|edge") == "pri_zone_witches_galantine strikes the actor at tick 2023 near its cut-off (live may not strike; the path is the same)");
	CHECK(NoticeReason(kNoticeZoneStrike, 7, 0, 0, "z|nostrike") == "z may strike the actor at tick 7 (near its cut-off, not predicted; the path is the same)");
	CHECK(NoticeReason(kNoticeZoneStrike, 8, 0, 0, "z:stalker_1") == "z strikes stalker_1 at tick 8 (not predicted: the hit is not delivered)");
	CHECK(NoticeReason(kNoticeZoneStrike, 9) == "an anomaly strikes at tick 9");
	CHECK(ZoneStrikeHitsActor("z") && ZoneStrikeHitsActor("z|edge") && ZoneStrikeHitsActor("zonecut|z") && !ZoneStrikeHitsActor("z:stalker_1"));
	// A bit 25 zone kind on the strike's tick names the tick: the mark reads past the kind, the judge too (review round 2).
	CHECK(ZoneStrikeHitsActor("zonetaint|z") && ZoneStrikeHitsActor("zonegate|limping") && ZoneStrikeHitsActor("zonebolt|z"));
	CHECK(!ZoneStrikeHitsActor("zonehit|z:stalker_1"));
	CHECK(NoticeReason(kNoticeZoneStrike, 2024, 0, 0, "zonecut|z") == "z strikes the actor at tick 2024");
	// zonegate names the gate, not the zone (review round 3): the zone is unnamed, the strike is still on the actor.
	CHECK(NoticeReason(kNoticeZoneStrike, 2024, 0, 0, "zonegate|limping") == "an anomaly strikes the actor at tick 2024");
	// zonebolt names the anomaly a projectile lies in (maybe another one), and any other bit 25 operation names no zone at all
	// (review round 3, minor): the mark is unnamed, the strike still on the actor.
	CHECK(NoticeReason(kNoticeZoneStrike, 2024, 0, 0, "zonebolt|z") == "an anomaly strikes the actor at tick 2024");
	CHECK(NoticeReason(kNoticeZoneStrike, 2024, 0, 0, "fire|wpn_ak74") == "an anomaly strikes the actor at tick 2024");
	CHECK(ZoneStrikeHitsActor("fire|wpn_ak74"));
	CHECK(NoticeReason(kNoticeZoneStrike, 2024, 0, 0, "zonehit|z:box") == "z strikes box at tick 2024 (not predicted: the hit is not delivered)");
	CHECK(NoticeReason(kNoticeNotPredicted | kNoticeZoneStrike, 2023, 0, 0, "zonecut|z") == "the strike of z at tick 2023 is near its cut-off: live may strike or not, and the hit would stop the actor on the ground or at a wall, or end its sprint; also: zone strike");
	CHECK(NoticeReason(kNoticeNotPredicted, 2100, 0, 0, "zonegate|limping") == "the health and stamina band of the predicted anomaly strikes and grenade blasts reaches the limping gate at tick 2100: live may decide it otherwise");
	CHECK(NoticeReason(kNoticeNotPredicted, 5, 0, 0, "zonehit|z:box_01") == "z strikes box_01 at tick 5 is not predicted: the hit moves an object the prediction simulates as live");
	CHECK(NoticeReason(kNoticeNotPredicted, 6, 0, 0, "zonebolt|z") == "a thrown projectile is inside z at tick 6: live it wakes the zone, the prediction's projectile cannot");
	CHECK(NoticeReason(kNoticeNotPredicted, 7, 0, 0, "zonetaint|z") == "the strike of z at tick 7 comes from a zone whose cycle may differ live (it held or struck another object)");
	// A thrown bolt wakes the predicted electras (design 2026-12-07-tas-electra-bolt, B3, B4): the wake and the strike on the
	// bolt are point marks, never a hit on the actor for the judge.
	CHECK(NoticeReason(kNoticeZoneStrike, 2993, 0, 0, "pri_zone_witches_galantine_0013:@wake") == "the thrown bolt wakes pri_zone_witches_galantine_0013 at tick 2993");
	CHECK(NoticeReason(kNoticeZoneStrike, 3000, 0, 0, "z:@bolt") == "z strikes the thrown bolt at tick 3000 (its push is not simulated)");
	CHECK(!ZoneStrikeHitsActor("z:@wake") && !ZoneStrikeHitsActor("z:@bolt"));
	// A strike on the actor 10 ticks after a wake is its own mark; the wakes and the bolt strikes within the gap stay one;
	// a second strike of the same zone within the gap stays with the first.
	std::vector<SNoticeMark> marks;
	SNoticeScan scan;
	NoticeMarksBegin(scan, marks);
	NoticeMarksAdd(scan, 0, kNoticeZoneStrike, marks, 0, "z1:@wake");
	NoticeMarksAdd(scan, 4, kNoticeZoneStrike, marks, 0, "z2:@wake");
	NoticeMarksAdd(scan, 6, kNoticeZoneStrike, marks, 0, "z2:@bolt");
	NoticeMarksAdd(scan, 10, kNoticeZoneStrike, marks, 0, "z2");
	NoticeMarksAdd(scan, 14, kNoticeZoneStrike, marks, 0, "z2");
	NoticeMarksAdd(scan, 16, kNoticeZoneStrike, marks, 0, "z1:@bolt");
	CHECK(marks.size() == 2);
	if (marks.size() == 2) CHECK(marks[0].tick == 0 && marks[1].tick == 10 && marks[1].bits == kNoticeZoneStrike && !marks[1].unvouching);
}

// The grenades of the prediction (design 2026-12-08-tas-grenade-prediction, N12): bits 30 and 31 are point notices named by
// their objects, never unvouching; bit 25's grenade kinds have their own words.
static void notice_blast_bits()
{
	CHECK(kNoticeBlast == (1u << 30) && kNoticeBlastHit == (1u << 31) && kNoticeBits == 32);
	CHECK((kNoticesPoint & kNoticeBlast) && (kNoticesPoint & kNoticeBlastHit) && (kNoticesNamed & kNoticeBlast) && (kNoticesNamed & kNoticeBlastHit));
	CHECK(!(kNoticesUnvouching & kNoticeBlast) && !(kNoticesUnvouching & kNoticeBlastHit));
	CHECK(strcmp(NoticeName(30), "grenade") == 0 && strcmp(NoticeName(31), "grenade hit") == 0 && strcmp(NoticeName(32), "?") == 0);
	// The objects as the game module builds them.
	CHECK(BlastThrowObject("grenade_rgd5") == "grenade_rgd5|throw");
	CHECK(BlastBoomObject("grenade_f1", 2, 1, "r", 0, 0) == "grenade_f1|boom|2|1|r|0|0");
	CHECK(BlastBoomObject("grenade_f1", 0, 0, 0, 3, 5) == "grenade_f1|boom|0|0|-|3|5");
	CHECK(BlastHitObject("grenade_rgd5", "0.95", "0.90", "1.00", "0.875", "0.870", "0.880", "") == "grenade_rgd5|hit|0.95|0.90|1.00|0.875|0.870|0.880|-");
	CHECK(BlastHitObject("grenade_rgd5", "1.00", "1.00", "1.00", "0.875", "0.875", "0.875", "tbsf").size() < 64);
	CHECK(BlastObjectSection("grenade_rgd5|hit|1|1|1|1|1|1|-") == "grenade_rgd5" && BlastObjectSection("grenade_f1|boom|0|0|-|0|0") == "grenade_f1");
	CHECK(BlastObjectSection("nadehit|grenade_rgd5 q2/4 m") == "grenade_rgd5" && BlastObjectSection("nadefuse|grenade_f1") == "grenade_f1");
	CHECK(BlastObjectSection("fire|wpn_ak74").empty() && BlastObjectSection(0).empty() && BlastObjectSection("box_01").empty());
	// Bit 30: the throw, the explosion with a certain and an uncertain fuse, the four fragment classes.
	CHECK(NoticeReason(kNoticeBlast, 4057, 0, 0, "grenade_f1|throw") == "grenade_f1 thrown at tick 4057: its flight and explosion are predicted");
	CHECK(NoticeReason(kNoticeBlast, 4310, 0, 0, "grenade_f1|boom|0|0|-|0|0") == "grenade_f1 explodes at tick 4310");
	CHECK(NoticeReason(kNoticeBlast, 4830, 0, 0, "grenade_rgd5|boom|0|0|-|2|7") == "grenade_rgd5 explodes at about tick 4830 (fuse uncertain: live between tick 4828 and 4837)");
	CHECK(NoticeReason(kNoticeBlast, 1, 0, 0, "grenade_rgd5|boom|0|0|-|5|0") == "grenade_rgd5 explodes at about tick 1 (fuse uncertain: live between tick 0 and 1)");
	CHECK(NoticeReason(kNoticeBlast, 10, 0, 0, "grenade_rgd5|boom|3|2|-|0|0") == "grenade_rgd5 explodes at tick 10: 3 characters and 2 objects in its blast are not moved by the prediction");
	CHECK(NoticeReason(kNoticeBlast, 10, 0, 0, "grenade_f1|boom|0|0|123|0|0") == "grenade_f1 explodes at tick 10; a fragment can hit the actor directly (about 12.3 %, bounces not counted; not simulated)");
	CHECK(NoticeReason(kNoticeBlast, 10, 0, 0, "grenade_f1|boom|0|1|r|0|0") == "grenade_f1 explodes at tick 10: 0 characters and 1 objects in its blast are not moved by the prediction; a fragment can reach the actor only after a bounce (not simulated)");
	CHECK(NoticeReason(kNoticeBlast, 10, 0, 0, "grenade_rgd5|boom|0|0|rr|1|1") == "grenade_rgd5 explodes at about tick 10 (fuse uncertain: live between tick 9 and 11); a fragment can reach the actor only after two or more bounces (not simulated)");
	// Bit 31: the hit with every letter, and none.
	CHECK(NoticeReason(kNoticeBlastHit, 4580, 0, 0, "grenade_rgd5|hit|0.95|0.90|1.00|0.875|0.870|0.880|-")
		== "the blast of 'grenade_rgd5' hits the actor at tick 4580: approximate (effect 0.95, live 0.90 to 1.00; health 0.875, live 0.870 to 0.880)");
	CHECK(NoticeReason(kNoticeBlastHit, 4580, 0, 0, "grenade_rgd5|hit|1.00|0.62|1.00|0.866|0.866|0.900|tbsf")
		== "the blast of 'grenade_rgd5' hits the actor at tick 4580: approximate (effect 1.00, live 0.62 to 1.00; health 0.866, live 0.866 to 0.900; a character stands in the blast; the actor's box is undecided; stance not measured; fuse uncertain)");
	CHECK(NoticeReason(kNoticeBlastHit, 7, 0, 0, "grenade_f1|hit|0.50|0.40|0.60|0.9|0.8|1|b")
		== "the blast of 'grenade_f1' hits the actor at tick 7: approximate (effect 0.50, live 0.40 to 0.60; health 0.9, live 0.8 to 1; the actor's box is undecided)");
	CHECK(NoticeReason(kNoticeBlastHit, 7, 0, 0, "grenade_f1|hit|0.50|0.40|0.60|0.9|0.8|1|s").find("; stance not measured)") != std::string::npos);
	CHECK(NoticeReason(kNoticeBlastHit, 7, 0, 0, "grenade_f1|hit|0.50|0.40|0.60|0.9|0.8|1|t").find("; a character stands in the blast)") != std::string::npos);
	CHECK(NoticeReason(kNoticeBlastHit, 7, 0, 0, "grenade_f1|hit|0.50|0.40|0.60|0.9|0.8|1|f").find("; fuse uncertain)") != std::string::npos);
	// The fallbacks: a bit 25 name on the tick, a malformed object, none.
	CHECK(NoticeReason(kNoticeBlast, 12, 0, 0, "nadefuse|grenade_rgd5") == "a grenade mark at tick 12");
	CHECK(NoticeReason(kNoticeBlast, 12, 0, 0, "grenade_rgd5|boom|0|0|x|0|0") == "a grenade mark at tick 12");
	CHECK(NoticeReason(kNoticeBlast, 12, 0, 0, "grenade_rgd5|boom|0|0") == "a grenade mark at tick 12");
	CHECK(NoticeReason(kNoticeBlast, 12) == "a grenade mark at tick 12");
	CHECK(NoticeReason(kNoticeBlastHit, 13, 0, 0, "nadehit|grenade_rgd5 q2/4") == "a grenade's blast hits the actor at tick 13 (approximate)");
	CHECK(NoticeReason(kNoticeBlastHit, 13, 0, 0, "grenade_rgd5|hit|0.95|0.90|1.00|0.875|0.870|0.880|x") == "a grenade's blast hits the actor at tick 13 (approximate)");
	CHECK(NoticeReason(kNoticeBlastHit, 13, 0, 0, "grenade_rgd5|hit|0.95|0.90|1.00|0.875|0.870") == "a grenade's blast hits the actor at tick 13 (approximate)");
	CHECK(NoticeReason(kNoticeBlastHit, 13) == "a grenade's blast hits the actor at tick 13 (approximate)");
	// Both bits on one tick: the first bit speaks, the other is listed.
	CHECK(NoticeReason(kNoticeBlast | kNoticeBlastHit, 14, 0, 0, "grenade_rgd5|boom|0|0|rr|0|0") == "grenade_rgd5 explodes at tick 14; a fragment can reach the actor only after two or more bounces (not simulated); also: grenade hit");
	// A tick-uncertain hit also unvouches with bit 25 nadehit, which then names the tick and speaks first.
	CHECK(NoticeReason(kNoticeNotPredicted | kNoticeBlastHit, 15, 0, 0, "nadehit|grenade_rgd5 m") == "the blast of 'grenade_rgd5' on the actor at tick 15 is not exactly predicted: the actor stands at the edge of the blast's reach: live may not hit; also: grenade hit");
	// The five bit 25 kinds; nadehit with q, with m, with both, with z, and malformed.
	CHECK(NoticeReason(kNoticeNotPredicted, 20, 0, 0, "nadehit|grenade_rgd5 q2/4") == "the blast of 'grenade_rgd5' on the actor at tick 20 is not exactly predicted: 4 other objects lie in the blast and the game hits three objects a frame (queue place 2 of 4): live can hit a tick or more earlier or later");
	CHECK(NoticeReason(kNoticeNotPredicted, 20, 0, 0, "nadehit|grenade_f1 m") == "the blast of 'grenade_f1' on the actor at tick 20 is not exactly predicted: the actor stands at the edge of the blast's reach: live may not hit");
	CHECK(NoticeReason(kNoticeNotPredicted, 20, 0, 0, "nadehit|grenade_rgd5 q0/3 m") == "the blast of 'grenade_rgd5' on the actor at tick 20 is not exactly predicted: 3 other objects lie in the blast and the game hits three objects a frame (queue place 0 of 3): live can hit a tick or more earlier or later; the actor stands at the edge of the blast's reach: live may not hit");
	CHECK(NoticeReason(kNoticeNotPredicted, 20, 0, 0, "nadehit|grenade_rgd5 z") == "the blast of 'grenade_rgd5' on the actor at tick 20 is not exactly predicted: the blast's effect on the actor lies at the game's hit threshold (some of its samples below it, some above): live may not hit");
	CHECK(NoticeReason(kNoticeNotPredicted, 20, 0, 0, "nadehit|grenade_rgd5 q12/15 m z").size() < 512);
	CHECK(NoticeReason(kNoticeNotPredicted, 20, 0, 0, "nadehit|grenade_rgd5 q12/15 m z").find("queue place 12 of 15): live can hit a tick or more earlier or later; the actor stands at the edge of the blast's reach: live may not hit; the blast's effect") != std::string::npos);
	CHECK(NoticeReason(kNoticeNotPredicted, 20, 0, 0, "nadehit|grenade_rgd5") == "nadehit 'grenade_rgd5' at tick 20 is not predicted");
	CHECK(NoticeReason(kNoticeNotPredicted, 20, 0, 0, "nadehit|grenade_rgd5 qx/4") == "nadehit 'grenade_rgd5 qx/4' at tick 20 is not predicted");
	CHECK(NoticeReason(kNoticeNotPredicted, 20, 0, 0, "nadehit|grenade_rgd5 m m") == "nadehit 'grenade_rgd5 m m' at tick 20 is not predicted");
	CHECK(NoticeReason(kNoticeNotPredicted, 21, 0, 0, "nadefuse|grenade_rgd5") == "the explosion tick of 'grenade_rgd5' at tick 21 is not predicted: the fuse is tested on the grenade's scheduled updates and their phase is uncertain: live can explode a few ticks earlier or later, and the actor is in the blast's reach or reads its camera shake");
	CHECK(NoticeReason(kNoticeNotPredicted, 22, 0, 0, "nadeobj|explosive_barrel_0003") == "the push of a grenade's blast on 'explosive_barrel_0003' at tick 22 is not predicted: the frozen world delivers a blast to the actor only");
	CHECK(NoticeReason(kNoticeNotPredicted, 23, 0, 0, "nadepush|box_01") == "'box_01' was in a grenade's blast before the run touched it at tick 23: live the blast moved it, the frozen world delivers a blast to the actor only");
	CHECK(NoticeReason(kNoticeNotPredicted, 24, 0, 0, "nadeskip|grenade_f1") == "the explosion of 'grenade_f1' at tick 24 is not predicted: the frozen world has no predicted flight for it");
	// The longest names the tick's 64-character buffer holds fit the sentences.
	const std::string long_name = "nadeobj|" + std::string(55, 'x');
	CHECK(NoticeReason(kNoticeNotPredicted, 4294967295u, 0, 0, long_name.c_str()).find(std::string(55, 'x') + "' at tick 4294967295 is not predicted: the frozen world delivers") != std::string::npos);
	const std::string long_push = "nadepush|" + std::string(54, 'y');
	CHECK(NoticeReason(kNoticeNotPredicted, 4294967295u, 0, 0, long_push.c_str()).find("delivers a blast to the actor only") != std::string::npos);
	// Freshness: bits 30 and 31 are each fresh again within the gap when their object differs (a second grenade's throw or
	// explosion, a second hit); the same object within the gap stays one mark.
	std::vector<SNoticeMark> marks;
	SNoticeScan scan;
	NoticeMarksBegin(scan, marks);
	NoticeMarksAdd(scan, 0, kNoticeBlast, marks, 0, "grenade_rgd5|throw");
	NoticeMarksAdd(scan, 3, kNoticeBlast, marks, 0, "grenade_rgd5|throw");
	NoticeMarksAdd(scan, 8, kNoticeBlast, marks, 0, "grenade_f1|throw");
	NoticeMarksAdd(scan, 9, kNoticeBlastHit, marks, 0, "grenade_rgd5|hit|1|1|1|1|1|1|-");
	NoticeMarksAdd(scan, 12, kNoticeBlastHit, marks, 0, "grenade_rgd5|hit|1|1|1|1|1|1|-");
	NoticeMarksAdd(scan, 14, kNoticeBlastHit, marks, 0, "grenade_f1|hit|1|1|1|1|1|1|-");
	NoticeMarksAdd(scan, 20, kNoticeBlast, marks, 0, "grenade_rgd5|boom|0|0|-|0|0");
	CHECK(marks.size() == 5);
	if (marks.size() == 5)
	{
		CHECK(marks[0].tick == 0 && marks[1].tick == 8 && marks[2].tick == 9 && marks[3].tick == 14 && marks[4].tick == 20);
		CHECK(marks[1].bits == kNoticeBlast && marks[3].bits == kNoticeBlastHit && !marks[1].unvouching && !marks[3].unvouching);
	}
	// Without a name the gap rule alone decides.
	NoticeMarksBegin(scan, marks);
	NoticeMarksAdd(scan, 0, kNoticeBlast | kNoticeBlastHit, marks);
	NoticeMarksAdd(scan, 5, kNoticeBlast | kNoticeBlastHit, marks);
	NoticeMarksAdd(scan, 31, kNoticeBlastHit, marks);
	CHECK(marks.size() == 2 && marks[0].bits == (kNoticeBlast | kNoticeBlastHit));
	if (marks.size() == 2) CHECK(marks[1].tick == 31 && marks[1].bits == kNoticeBlastHit);
}

// tas_grenade_stable (design 2026-12-09-tas-grenade-stable, S9, round 2 rulings 2 and 9): the bit 30 object
// "<section>|stable|<e>|<h>|<letters>" of the exact hit, its letters -, f, t, ft; the boom object's fragment class s.
static void notice_blast_stable()
{
	CHECK(BlastStableObject("grenade_rgd5", "1.18", "0.651", "") == "grenade_rgd5|stable|1.18|0.651|-");
	CHECK(BlastStableObject("grenade_rgd5", "1.18", "0.651", "ft") == "grenade_rgd5|stable|1.18|0.651|ft");
	CHECK(BlastStableObject("grenade_rgd5", "1.18", "0.651", "ft").size() < 64);
	CHECK(BlastObjectSection("grenade_rgd5|stable|1.18|0.651|-") == "grenade_rgd5");
	CHECK(NoticeReason(kNoticeBlast, 521, 0, 0, "grenade_rgd5|stable|1.18|0.651|-")
		== "the blast of 'grenade_rgd5' hits the actor at tick 521: exact with tas_grenade_stable 1 (effect 1.18, health 0.651)");
	CHECK(NoticeReason(kNoticeBlast, 521, 0, 0, "grenade_rgd5|stable|1.18|0.651|f")
		== "the blast of 'grenade_rgd5' hits the actor at tick 521: exact with tas_grenade_stable 1 (effect 1.18, health 0.651; fuse uncertain)");
	CHECK(NoticeReason(kNoticeBlast, 521, 0, 0, "grenade_rgd5|stable|1.18|0.651|t")
		== "the blast of 'grenade_rgd5' hits the actor at tick 521: exact with tas_grenade_stable 1 (effect 1.18, health 0.651; a living character is in the blast: the launch's end is not predicted)");
	CHECK(NoticeReason(kNoticeBlast, 521, 0, 0, "grenade_rgd5|stable|1.18|0.651|ft")
		== "the blast of 'grenade_rgd5' hits the actor at tick 521: exact with tas_grenade_stable 1 (effect 1.18, health 0.651; fuse uncertain; a living character is in the blast: the launch's end is not predicted)");
	// The fragment class s.
	CHECK(BlastBoomObject("grenade_rgd5", 0, 0, "s", 0, 0) == "grenade_rgd5|boom|0|0|s|0|0");
	CHECK(NoticeReason(kNoticeBlast, 520, 0, 0, "grenade_rgd5|boom|0|0|s|0|0") == "grenade_rgd5 explodes at tick 520; its fragments cannot hit the actor (tas_grenade_stable 1)");
	CHECK(NoticeReason(kNoticeBlast, 520, 0, 0, "grenade_rgd5|boom|1|0|s|2|3") == "grenade_rgd5 explodes at about tick 520 (fuse uncertain: live between tick 518 and 523): 1 characters and 0 objects in its blast are not moved by the prediction; its fragments cannot hit the actor (tas_grenade_stable 1)");
	// Malformed stable objects keep the neutral fallback.
	CHECK(NoticeReason(kNoticeBlast, 12, 0, 0, "grenade_rgd5|stable|1.18|0.651") == "a grenade mark at tick 12");
	CHECK(NoticeReason(kNoticeBlast, 12, 0, 0, "grenade_rgd5|stable|1.18|0.651|x") == "a grenade mark at tick 12");
	CHECK(NoticeReason(kNoticeBlast, 12, 0, 0, "grenade_rgd5|stable|1.18|0.651|tf") == "a grenade mark at tick 12");
	CHECK(NoticeReason(kNoticeBlast, 12, 0, 0, "grenade_rgd5|stable|1.18|0.651|") == "a grenade mark at tick 12");
	CHECK(NoticeReason(kNoticeBlast, 12, 0, 0, "grenade_rgd5|stable|abc|0.651|-") == "a grenade mark at tick 12");
	CHECK(NoticeReason(kNoticeBlast, 12, 0, 0, "grenade_rgd5|stable|1.18|0.6x|-") == "a grenade mark at tick 12");
	CHECK(NoticeReason(kNoticeBlast, 12, 0, 0, "|stable|1.18|0.651|-") == "a grenade mark at tick 12");
	CHECK(NoticeReason(kNoticeBlast, 12, 0, 0, "grenade_rgd5|stable|1.18|0.651|-|x") == "a grenade mark at tick 12");
	CHECK(NoticeReason(kNoticeBlast, 12, 0, 0, "grenade_rgd5|boom|0|0|ss|0|0") == "a grenade mark at tick 12");
	// Bit 30 stays a named point bit that does not unvouch; the masks are unchanged.
	CHECK((kNoticesPoint & kNoticeBlast) && (kNoticesNamed & kNoticeBlast) && !(kNoticesUnvouching & kNoticeBlast));
	std::vector<SNoticeMark> marks;
	SNoticeScan scan;
	NoticeMarksBegin(scan, marks);
	NoticeMarksAdd(scan, 520, kNoticeBlast, marks, 0, "grenade_rgd5|boom|0|0|s|0|0");
	NoticeMarksAdd(scan, 521, kNoticeBlast, marks, 0, "grenade_rgd5|stable|1.18|0.651|-");
	CHECK(marks.size() == 2 && !marks[0].unvouching && !marks[1].unvouching && marks[1].bits == kNoticeBlast);
}

int main()
{
	MakeFakeAtlas(g_atlas);
	run("notice_reasons_in_words", notice_reasons_in_words);
	run("notice_pulse_bits", notice_pulse_bits);
	run("notice_weapon_bits", notice_weapon_bits);
	run("notice_object_moved_bit", notice_object_moved_bit);
	run("notice_settling_contact_bit", notice_settling_contact_bit);
	run("notice_not_predicted_bit", notice_not_predicted_bit);
	run("notice_ui_switch0_bits", notice_ui_switch0_bits);
	run("notice_zone_strike_bit", notice_zone_strike_bit);
	run("notice_blast_bits", notice_blast_bits);
	run("notice_blast_stable", notice_blast_stable);
	run("notice_level_change_verdicts", notice_level_change_verdicts);
	run("notice_level_change_verdict_text", notice_level_change_verdict_text);
	run("notice_marks_where_a_notice_appears", notice_marks_where_a_notice_appears);
	run("fake_model_learns_notices", fake_model_learns_notices);
	run("prediction_chip_names_the_reason", prediction_chip_names_the_reason);
	run("timeline_marks_say_why", timeline_marks_say_why);
	run("world_marks_say_why_and_where", world_marks_say_why_and_where);
	run("world_horizon_marker_with_reason", world_horizon_marker_with_reason);
	run("world_tail_outside_lockstep_is_named", world_tail_outside_lockstep_is_named);
	run("inspector_names_the_first_reason", inspector_names_the_first_reason);
	run("jumps_show_the_bots_values", jumps_show_the_bots_values);
	run("badge_for_a_strafed_jump_the_bot_did_not_steer", badge_for_a_strafed_jump_the_bot_did_not_steer);
	run("live_changer_tick_is_the_finish", live_changer_tick_is_the_finish);
	return finish();
}
