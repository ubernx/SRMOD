// Definitions of core/TasEdElements.h.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "TasEdElements.h"

namespace tased {

namespace element_detail {

enum EAction { eActWait = 0, eActGate, eActHold, eActAdd, eActStrafebot, eActJump, eActStrafeJump, eActChain, eActSplit, eActReference, eActRuler };
struct SDef { SElement e; int action; int opcode; const char* token; };

#define TAS_EL(id, tab, label, icon, ends, action, opcode, token) { { id, tab, label, ui::icon, ends }, action, opcode, token }
const SDef kDefs[eElementIdCount] = {
	TAS_EL(eElGate,         eTabTriggers, "Gate",          eIconGate,         false, eActGate, tasg::opWaitZone, 0),
	TAS_EL(eElTimerSteps,   eTabTriggers, "Timer steps",   eIconTimerSteps,   false, eActWait, tasg::opWaitPH, "waitPH(10)"),
	TAS_EL(eElTimerMs,      eTabTriggers, "Timer ms",      eIconTimerMs,      false, eActWait, tasg::opWaitMS, "waitMS(100)"),
	TAS_EL(eElAirborne,     eTabTriggers, "Airborne",      eIconAirborne,     false, eActWait, tasg::opWaitAirborne, "airborne()"),
	TAS_EL(eElGround,       eTabTriggers, "Ground",        eIconGround,       false, eActWait, tasg::opWaitGround, "ground()"),
	TAS_EL(eElSpeedH,       eTabTriggers, "Speed H",       eIconLive,         false, eActWait, tasg::opWaitVelHAbove, "velH(>=1)"),
	TAS_EL(eElSpeedV,       eTabTriggers, "Speed V",       eIconAirborne,     false, eActWait, tasg::opWaitVelVBelow, "velV(<=0)"),
	TAS_EL(eElLiftPrimer,   eTabTriggers, "Lift primer",   eIconJump,         false, eActWait, tasg::opLiftPrimer, "liftprimer(forward, back)"),
	TAS_EL(eElLiftBounce,   eTabTriggers, "Lift bounce",   eIconPulse,        false, eActWait, tasg::opLiftBounce, "liftbounce(back, 10, 0.02, 0.01)"),
	TAS_EL(eElLiftAccel,    eTabTriggers, "Lift accel",    eIconAirborne,     false, eActWait, tasg::opWaitLiftAccel, "liftaccel(back, 10)"),
	TAS_EL(eElLiftPrimerFast, eTabTriggers, "Lift primer fast", eIconJump,     false, eActWait, tasg::opLiftPrimerFast, "liftprimerfast(forward, back)"),
	TAS_EL(eElLiftTurn,     eTabTriggers, "Lift turn",     eIconLook,         false, eActWait, tasg::opWaitLiftTurn, "liftturn(0)"),
	TAS_EL(eElLiftExit,     eTabTriggers, "Lift exit",     eIconGround,       false, eActWait, tasg::opWaitLiftExit, "liftexit()"),
	TAS_EL(eElLoadingStage, eTabTriggers, "Loading stage", eIconLoadingStage, true,  eActWait, tasg::opWaitLoadingStage, "loadingStage(1)"),
	TAS_EL(eElLevelChange,  eTabTriggers, "Level change",  eIconGate,         false, eActWait, tasg::opWaitLevelChange, "levelchange(1)"),

	TAS_EL(eElForward,    eTabKeys, "Forward",    eIconKey, false, eActHold, tasg::opHoldForward, 0),
	TAS_EL(eElBack,       eTabKeys, "Back",       eIconKey, false, eActHold, tasg::opHoldBack, 0),
	TAS_EL(eElMoveLeft,   eTabKeys, "Left",       eIconKey, false, eActHold, tasg::opHoldMoveLeft, 0),
	TAS_EL(eElMoveRight,  eTabKeys, "Right",      eIconKey, false, eActHold, tasg::opHoldMoveRight, 0),
	TAS_EL(eElWalk,       eTabKeys, "Walk",       eIconKey, false, eActHold, tasg::opHoldWalk, 0),
	TAS_EL(eElCrouch,     eTabKeys, "Crouch",     eIconKey, false, eActHold, tasg::opHoldCrouch, 0),
	TAS_EL(eElLeanLeft,   eTabKeys, "Lean left",  eIconKey, false, eActHold, tasg::opHoldLeanLeft, 0),
	TAS_EL(eElLeanRight,  eTabKeys, "Lean right", eIconKey, false, eActHold, tasg::opHoldLeanRight, 0),
	TAS_EL(eElJumpHold,   eTabKeys, "Jump hold",  eIconKey, false, eActHold, tasg::opHoldJump, 0),
	TAS_EL(eElFire,       eTabKeys, "Fire",       eIconKey, false, eActHold, tasg::opHoldFire, 0),
	TAS_EL(eElZoom,       eTabKeys, "Zoom",       eIconKey, false, eActHold, tasg::opHoldZoom, 0),
	TAS_EL(eElAutosprint, eTabKeys, "Autosprint", eIconKey, false, eActHold, tasg::opHoldAutosprint, 0),

	TAS_EL(eElYaw,        eTabLook, "Yaw",         eIconLook, false, eActAdd,  tasg::opYawAbsolute, "yaw(0)"),
	TAS_EL(eElPitch,      eTabLook, "Pitch",       eIconLook, false, eActAdd,  tasg::opPitchAbsolute, "pitch(0)"),
	TAS_EL(eElYawSpeed,   eTabLook, "Yaw speed",   eIconLook, false, eActAdd,  tasg::opYawSpeed, "yawspeed(0)"),
	TAS_EL(eElPitchSpeed, eTabLook, "Pitch speed", eIconLook, false, eActAdd,  tasg::opPitchSpeed, "pitchspeed(0)"),
	TAS_EL(eElTurnLeft,   eTabLook, "Turn left",   eIconLook, false, eActHold, tasg::opHoldLeft, 0),
	TAS_EL(eElTurnRight,  eTabLook, "Turn right",  eIconLook, false, eActHold, tasg::opHoldRight, 0),
	TAS_EL(eElLookUp,     eTabLook, "Look up",     eIconLook, false, eActHold, tasg::opHoldUp, 0),
	TAS_EL(eElLookDown,   eTabLook, "Look down",   eIconLook, false, eActHold, tasg::opHoldDown, 0),
	TAS_EL(eElCursorX,    eTabLook, "Cursor X",    eIconLook, false, eActAdd,  tasg::opCursorX, "cursorX(0)"),
	TAS_EL(eElCursorY,    eTabLook, "Cursor Y",    eIconLook, false, eActAdd,  tasg::opCursorY, "cursorY(0)"),

	TAS_EL(eElPulseJump,  eTabPulses, "Jump",        eIconPulse, false, eActAdd, tasg::opTriggerJump, "jump"),
	TAS_EL(eElSprint,     eTabPulses, "Sprint",      eIconPulse, false, eActAdd, tasg::opTriggerSprint, "sprint"),
	TAS_EL(eElUse,        eTabPulses, "Use",         eIconPulse, false, eActAdd, tasg::opTriggerUse, "use"),
	TAS_EL(eElDrop,       eTabPulses, "Drop",        eIconPulse, false, eActAdd, tasg::opTriggerDrop, "drop"),
	TAS_EL(eElInventory,  eTabPulses, "Inventory",   eIconPulse, false, eActAdd, tasg::opTriggerInventory, "inventory"),
	TAS_EL(eElMedkit,     eTabPulses, "Medkit",      eIconPulse, false, eActAdd, tasg::opTriggerMedkit, "medkit"),
	TAS_EL(eElBandage,    eTabPulses, "Bandage",     eIconPulse, false, eActAdd, tasg::opTriggerBandage, "bandage"),
	TAS_EL(eElKnife,      eTabPulses, "Knife",       eIconPulse, false, eActAdd, tasg::opTriggerKnife, "knife"),
	TAS_EL(eElPistol,     eTabPulses, "Pistol",      eIconPulse, false, eActAdd, tasg::opTriggerPistol, "pistol"),
	TAS_EL(eElRifle,      eTabPulses, "Rifle",       eIconPulse, false, eActAdd, tasg::opTriggerRifle, "rifle"),
	TAS_EL(eElNade,       eTabPulses, "Grenade",     eIconPulse, false, eActAdd, tasg::opTriggerNade, "nade"),
	TAS_EL(eElBinoc,      eTabPulses, "Binoculars",  eIconPulse, false, eActAdd, tasg::opTriggerBinoc, "binoc"),
	TAS_EL(eElBolt,       eTabPulses, "Bolt",        eIconPulse, false, eActAdd, tasg::opTriggerBolt, "bolt"),
	TAS_EL(eElReload,     eTabPulses, "Reload",      eIconPulse, false, eActAdd, tasg::opTriggerReload, "reload"),
	TAS_EL(eElAmmoType,   eTabPulses, "Ammo type",   eIconPulse, false, eActAdd, tasg::opTriggerAmmoType, "type"),
	TAS_EL(eElLauncher,   eTabPulses, "Launcher",    eIconPulse, false, eActAdd, tasg::opTriggerLauncher, "launcher"),
	TAS_EL(eElFiremode,   eTabPulses, "Fire mode",   eIconPulse, false, eActAdd, tasg::opTriggerFiremode, "firemode"),
	TAS_EL(eElQuicksave,  eTabPulses, "Quicksave",   eIconPulse, false, eActAdd, tasg::opTriggerQuicksave, "quicksave"),
	TAS_EL(eElQuickload,  eTabPulses, "Quickload",   eIconPulse, false, eActAdd, tasg::opTriggerQuickload, "quickload"),
	TAS_EL(eElPause,      eTabPulses, "Pause",       eIconPulse, false, eActAdd, tasg::opTriggerPause, "pause"),
	TAS_EL(eElEscape,     eTabPulses, "Escape",      eIconPulse, false, eActAdd, tasg::opTriggerEscape, "escape"),
	TAS_EL(eElTimeAccel,  eTabPulses, "Time accel",  eIconPulse, false, eActAdd, tasg::opTriggerTimeAccel, "timeaccel"),
	TAS_EL(eElTimeDecel,  eTabPulses, "Time decel",  eIconPulse, false, eActAdd, tasg::opTriggerTimeDecel, "timedeccel"),
	TAS_EL(eElMouse1,     eTabPulses, "Mouse 1",     eIconPulse, false, eActAdd, tasg::opTriggerMouse1Click, "mouse1click"),
	TAS_EL(eElMouse2,     eTabPulses, "Mouse 2",     eIconPulse, false, eActAdd, tasg::opTriggerMouse2Click, "mouse2click"),

	TAS_EL(eElJump,       eTabMacros, "Jump",        eIconJump,        false, eActJump, 0, 0),
	TAS_EL(eElStrafeJump, eTabMacros, "Strafe jump", eIconStrafeRight, false, eActStrafeJump, 0, 0),
	TAS_EL(eElJumpChain,  eTabMacros, "Jump chain",  eIconJump,        false, eActChain, 0, 0),
	TAS_EL(eElInclude,    eTabMacros, "Include",     eIconInclude,     true,  eActAdd, 0, "run(segment)"),

	TAS_EL(eElConsole,      eTabConsole, "Console",       eIconConsole, true,  eActAdd, tasg::opConsoleCommand, "hud_crosshair 1"),
	TAS_EL(eElStrafebotOn,  eTabConsole, "Strafebot on",  eIconConsole, false, eActStrafebot, 1, 0),
	TAS_EL(eElStrafebotOff, eTabConsole, "Strafebot off", eIconConsole, false, eActStrafebot, 0, 0),
	TAS_EL(eElTrace,        eTabConsole, "Trace",         eIconConsole, false, eActAdd, tasg::opConsoleCommand, "tas_trace route"),
	TAS_EL(eElTrail,        eTabConsole, "Trail",         eIconConsole, false, eActAdd, tasg::opConsoleCommand, "+trail"),
	TAS_EL(eElQuickHardLoad, eTabConsole, "Quick hard load", eIconConsole, true,  eActAdd, tasg::opConsoleCommand, "quickhardload"),

	TAS_EL(eElSplit,      eTabMeasure, "Split",           eIconGate, false, eActSplit, 0, 0),
	TAS_EL(eElReference,  eTabMeasure, "Reference point", eIconSnap, false, eActReference, 0, 0),
	TAS_EL(eElRuler,      eTabMeasure, "Ruler",           eIconLive, false, eActRuler, 0, 0),
};
#undef TAS_EL

const float kGateDefault[3] = { 1.f, 1.5f, 0.1f };    // half extents (length, height, width) of a new gate without one before it: 2 m wide, 3 m high, 0.2 m thick

inline const SDef* Def(int id) { return id >= 0 && id < eElementIdCount ? &kDefs[id] : 0; }

struct SDocMap {
	std::vector<SNode> nodes; std::vector<SJump> jumps; std::vector<SNodeState> states;
	explicit SDocMap(const SDocument& doc) { BuildNodes(doc, nodes); FindJumps(doc, nodes, jumps); DeriveStates(doc, nodes, states); }
	// The jump whose airborne or ground node is k, else -1.
	int JumpOfAirNode(int k) const
	{
		for (size_t j = 0; j < jumps.size(); ++j) if (k == jumps[j].node + 1 || k == jumps[j].node + 2) return (int)j;
		return -1;
	}
};

// -0 is written as 0, and angles stay in -180..180.
inline float Angle(float degrees)
{
	degrees = fmodf(degrees, 360.f);
	if (degrees > 180.f) degrees -= 360.f;
	if (degrees <= -180.f) degrees += 360.f;
	return degrees == 0.f ? 0.f : degrees;
}

// The gate at or before node k (searching back from k), or FALSE.
inline bool GateBefore(const SDocument& doc, const SDocMap& map, int k, tasg::SZone& out)
{
	if (k >= (int)map.nodes.size()) k = (int)map.nodes.size() - 1;
	for (; k > 0; --k) {
		const int w = map.nodes[k].wait_item;
		if (w >= 0 && doc.items[w].info.opcode == tasg::opWaitZone && doc.items[w].info.has_zone) { out = doc.items[w].info.zone; return true; }
	}
	return false;
}

inline tasg::SZone MakeZone(const float center[3], const float shape[3], float yaw, float pitch)
{
	tasg::SZone z;
	memset(&z, 0, sizeof(z));
	z.center.x = center[0]; z.center.y = center[1]; z.center.z = center[2];
	z.extents.x = shape[0]; z.extents.y = shape[1]; z.extents.z = shape[2];
	z.yaw_deg = Angle(yaw); z.pitch_deg = pitch == 0.f ? 0.f : pitch;
	tasg::FinalizeZone(z);
	return z;
}

// The shape of the gate at or before node k, or the default.
inline void ShapeBefore(const SDocument& doc, const SDocMap& map, int k, float out[3])
{
	tasg::SZone z;
	if (GateBefore(doc, map, k, z)) { out[0] = z.extents.x; out[1] = z.extents.y; out[2] = z.extents.z; }
	else { out[0] = kGateDefault[0]; out[1] = kGateDefault[1]; out[2] = kGateDefault[2]; }
}

// A gate for node k without a position of its own: where the gate at or before it stands, else at
// the start zone, else at the origin.
inline tasg::SZone AnchorGate(const SDocument& doc, const SDocMap& map, int k)
{
	tasg::SZone z;
	if (GateBefore(doc, map, k, z)) return z;
	float center[3] = { 0.f, 0.f, 0.f };
	if (doc.header.has_start_zone) { center[0] = doc.header.start_zone.center.x; center[1] = doc.header.start_zone.center.y; center[2] = doc.header.start_zone.center.z; }
	return MakeZone(center, kGateDefault, 0.f, 0.f);
}

inline std::string Point(const float p[3])
{
	return tasg::FormatFloatShortest(p[0]) + "," + tasg::FormatFloatShortest(p[1]) + "," + tasg::FormatFloatShortest(p[2]);
}

// A key of [editor] without regard to case, the rule of eEditSetEditorValue, which writes the edits
// built here (a hand-written "Split_1" is split_1: SplitEdit takes the next free number).
inline const std::string* EditorValue(const SDocument& doc, const std::string& key)
{
	const std::string wanted = tasg::detail::lower_copy(key);
	for (size_t i = 0; i < doc.editor.size(); ++i) if (tasg::detail::lower_copy(doc.editor[i].first) == wanted) return &doc.editor[i].second;
	return 0;
}

inline SEdit SplitEdit(const SDocument& doc, const tasg::SZone& zone)
{
	int n = 1;
	char key[32];
	for (;; ++n) { snprintf(key, sizeof(key), "split_%d", n); if (!EditorValue(doc, key)) break; }
	return MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, std::string(key) + "=" + tasg::FormatZoneText(zone));
}

inline SEdit ReferenceEdit(const SDocument& doc, const float p[3])
{
	const std::string* old = EditorValue(doc, "reference_path");
	std::string value = old && !old->empty() ? *old + " | " + Point(p) : Point(p);
	return MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "reference_path=" + value);
}

// Every edit an element builds carries the ambient strafebot state in d (the document reads it
// wherever a pin may be needed).
inline void FillAmbient(std::vector<SEdit>& edits, int ambient)
{
	for (size_t i = 0; i < edits.size(); ++i) if (edits[i].d < 0) edits[i].d = ambient;
}

inline SEdit JumpEdit(int after, bool strafed, int side, float wait_after, const SViewState& view, int ambient)
{
	return MakeEdit(eEditInsertJump, after, strafed ? 1 : 0, strafed ? side : 0, wait_after, JumpKeysText(view), ambient);
}

inline std::string WaitToken(int id, const SDocument& doc, const SDocMap& map, int node)
{
	const SDef* def = Def(id);
	if (!def) return std::string();
	if (def->action == eActGate) return tasg::FormatZoneText(AnchorGate(doc, map, node));
	return def->token ? def->token : "";
}

// The node that a node edit's material lands in when inserted after node a: the jump's last node
// for its airborne or ground node, else a (see "after node a" in TasEdDocument.h).
inline int InsertedAfter(const SDocMap& map, int a)
{
	const int j = map.JumpOfAirNode(a);
	return j >= 0 ? map.jumps[j].node_last : a;
}

}   // namespace element_detail

void ElementGateShapeBefore(const SDocument& doc, int k, float out[3])
{
	const element_detail::SDocMap map(doc);
	element_detail::ShapeBefore(doc, map, k, out);
}

tasg::SZone ElementGateZone(const float center[3], const float shape[3], float yaw_deg, float pitch_deg)
{
	return element_detail::MakeZone(center, shape, yaw_deg, pitch_deg);
}

int ElementInsertedAfter(const SDocument& doc, int a)
{
	const element_detail::SDocMap map(doc);
	return element_detail::InsertedAfter(map, a);
}

SNodeState StateAtOwnEnd(const SDocument& doc, const std::vector<SNode>& nodes, const std::vector<SNodeState>& states, int k, int own_end)
{
	SNodeState s;
	if (k > 0 && k - 1 < (int)states.size()) s = states[k - 1];
	else { s.holds = 0; s.autosprint = false; s.yawspeed = s.pitchspeed = 0; s.yawspeed_set = s.pitchspeed_set = false; s.strafebot = -1; s.strafebot_side = -1; }
	if (k < 0 || k >= (int)nodes.size()) return s;
	for (int i = nodes[k].first_item; i < own_end && i < (int)doc.items.size(); ++i)
	{
		const SItem& it = doc.items[i];
		if (it.kind == eItemHold) { const unsigned bit = 1u << (it.info.opcode - 1); if (it.info.hold_on) s.holds |= bit; else s.holds &= ~bit; }
		else if (it.kind == eItemFunction && it.info.opcode == tasg::opYawSpeed) { s.yawspeed = it.info.value; s.yawspeed_set = true; }
		else if (it.kind == eItemFunction && it.info.opcode == tasg::opPitchSpeed) { s.pitchspeed = it.info.value; s.pitchspeed_set = true; }
		else { int which = 0, value = 0; if (StrafebotToken(it, which, value) && value >= 0) { if (which == 0) s.strafebot = value; else s.strafebot_side = value; } }
	}
	return s;
}

SNodeState RowKeyState(const SDocument& doc, int k)
{
	std::vector<SNode> nodes; std::vector<SJump> jumps; std::vector<SNodeState> states;
	BuildNodes(doc, nodes); FindJumps(doc, nodes, jumps); DeriveStates(doc, nodes, states);
	SNodeState s = StateAtOwnEnd(doc, nodes, states, k, OwnItemsEnd(nodes, jumps, k));
	for (size_t j = 0; j < jumps.size(); ++j)
		if (jumps[j].node == k)
			for (int i = jumps[j].first_takeoff_item; i < jumps[j].item_plus_jump; ++i)
				if (RunHoldIsFromHere(doc, jumps[j], i)) s.holds |= 1u << (doc.items[i].info.opcode - 1);
	return s;
}

void RowHoldEdits(const SDocument& doc, int k, int hold_opcode, std::vector<SEdit>& out)
{
	std::vector<SNode> nodes; std::vector<SJump> jumps; std::vector<SNodeState> states;
	BuildNodes(doc, nodes); FindJumps(doc, nodes, jumps); DeriveStates(doc, nodes, states);
	const unsigned bit = 1u << (hold_opcode - 1);
	const bool held = (RowKeyState(doc, k).holds & bit) != 0;
	const SJump* jump = 0;
	for (size_t j = 0; j < jumps.size(); ++j) if (jumps[j].node == k) jump = &jumps[j];
	int run_press = -1, landing_release = -1;
	if (jump)
	{
		for (int i = jump->first_takeoff_item; i < jump->item_plus_jump; ++i)
			if (doc.items[i].kind == eItemHold && doc.items[i].info.hold_on && doc.items[i].info.opcode == hold_opcode) run_press = i;
		for (int i = jump->first_landing_release; i < jump->end_landing_release; ++i)
			if (doc.items[i].kind == eItemHold && !doc.items[i].info.hold_on && doc.items[i].info.opcode == hold_opcode) landing_release = i;
	}
	if (!held && run_press >= 0 && landing_release >= 0) { out.push_back(MakeEdit(eEditDeleteItem, landing_release)); return; }
	if (held && run_press >= 0 && landing_release < 0)
	{
		out.push_back(MakeEdit(eEditDeleteItem, run_press));
		// Held from before the row too: released on the row as well.
		const SNodeState own = StateAtOwnEnd(doc, nodes, states, k, OwnItemsEnd(nodes, jumps, k));
		if (own.holds & bit) out.push_back(MakeEdit(eEditSetHold, k, hold_opcode, 0));
		return;
	}
	out.push_back(MakeEdit(eEditSetHold, k, hold_opcode, held ? 0 : 1));
}

int ElementCount() { return eElementIdCount; }
const SElement& Element(int index)
{
	using namespace element_detail;
	if (index < 0 || index >= eElementIdCount) index = 0;
	return kDefs[index].e;
}

const char* ElementTabLabel(EElementTab tab)
{
	static const char* const kLabels[eTabCount] = { "Triggers", "Keys", "Look", "Pulses", "Macros", "Console", "Measure" };
	return tab >= 0 && tab < eTabCount ? kLabels[tab] : "";
}

ui::Color ElementTabColor(EElementTab tab)
{
	static const ui::Color kColors[eTabCount] = { ui::kCatTrigger, ui::kCatKeys, ui::kCatLook, ui::kCatPulse, ui::kCatMacro, ui::kCatConsole, ui::kCatMeasure };
	return tab >= 0 && tab < eTabCount ? kColors[tab] : ui::kText;
}

bool ElementIsTrigger(int element_id)
{
	const element_detail::SDef* def = element_detail::Def(element_id);
	return def && def->e.tab == eTabTriggers;
}

std::string JumpKeysText(const SViewState& view)
{
	static const char* const kKeys[6] = { "", "forward", "forward moveleft", "forward moveright", "moveleft", "moveright" };
	const int k = view.jump_keys >= 0 && view.jump_keys < 6 ? view.jump_keys : 0;
	if (!k) return std::string();
	return std::string(view.jump_keys_this_jump_only ? "!" : "") + kKeys[k];
}

void ElementEditsOnNode(int element_id, const SDocument& doc, int node, const SViewState& view, int ambient_strafebot, std::vector<SEdit>& out)
{
	using namespace element_detail;
	out.clear();
	const SDef* def = Def(element_id);
	if (!def) return;
	const SDocMap map(doc);
	if (node < 0 || node >= (int)map.nodes.size()) return;
	const int air_jump = map.JumpOfAirNode(node);
	const int target = air_jump >= 0 ? map.jumps[air_jump].node : node;        // items go to the take-off node of a jump
	switch (def->action) {
	case eActWait: case eActGate:
		out.push_back(MakeEdit(eEditInsertNode, node, 0, 0, 0.f, WaitToken(element_id, doc, map, node)));
		break;
	case eActHold: {
		// A plain row: the state after its own items, before a take-off run at its end (what the
		// inspector's key pad shows); a jump row: the state after the jump's run.
		if (air_jump < 0) { RowHoldEdits(doc, target, def->opcode, out); break; }
		const bool held = (map.states[target].holds & (1u << (def->opcode - 1))) != 0;
		out.push_back(MakeEdit(eEditSetHold, target, def->opcode, held ? 0 : 1));
		break;
	}
	case eActAdd:
		out.push_back(MakeEdit(eEditAddItem, target, -1, 0, 0.f, def->token));
		break;
	case eActStrafebot:
		out.push_back(MakeEdit(eEditSetStrafebot, target, def->opcode, -1, 0.f, std::string(), ambient_strafebot));
		break;
	case eActJump:
		out.push_back(JumpEdit(node, false, 0, 4.f, view, ambient_strafebot));
		break;
	case eActStrafeJump:
		out.push_back(JumpEdit(node, true, view.jump_side, 4.f, view, ambient_strafebot));
		break;
	case eActChain: {
		// Each jump takes off on the landing tick of the one before, with nothing between them. A
		// jump inserted without a wait after landing would take a following bare timer of the user's
		// (the usual "waitPH(20); +jump") as its own wait, so the chain is built behind a scratch
		// wait W of the first jump: the first jump with W, then the others after W from the last to
		// the first (each takes off on W and pushes the run already there to its own ground node),
		// then W is deleted and the second jump's run joins the first jump's ground node. The node
		// numbers come from a scratch copy.
		SDocument scratch = doc;
		const SEdit first = JumpEdit(node, false, 0, 4.f, view, ambient_strafebot);
		out.push_back(first);
		if (!ApplyEdit(scratch, first) || kJumpChainLength < 2) return;   // refused: the model refuses it again and says why
		const int takeoff = InsertedAfter(map, node);
		const int w = takeoff + 3;
		for (int i = kJumpChainLength - 1; i >= 1; --i) {
			const SEdit e = JumpEdit(w, false, 0, i + 1 == kJumpChainLength ? 4.f : -1.f, view, ambient_strafebot);
			out.push_back(e);
			if (!ApplyEdit(scratch, e)) return;
		}
		out.push_back(MakeEdit(eEditDeleteNode, w, 0, 0, 0.f, std::string(), ambient_strafebot));
		break;
	}
	case eActSplit:
		out.push_back(SplitEdit(doc, AnchorGate(doc, map, node)));
		break;
	case eActReference: {
		const tasg::SZone z = AnchorGate(doc, map, node);
		const float p[3] = { z.center.x, z.center.y, z.center.z };
		out.push_back(ReferenceEdit(doc, p));
		break;
	}
	default:
		break;
	}
	FillAmbient(out, ambient_strafebot);
}

void ElementEditsInWorld(int element_id, const SDocument& doc, int after_node, const float position[3], float path_yaw_deg, const SViewState& view, int ambient_strafebot,
                         std::vector<SEdit>& out)
{
	using namespace element_detail;
	out.clear();
	const SDef* def = Def(element_id);
	if (!def) return;
	const SDocMap map(doc);
	if (after_node < 0) after_node = (int)map.nodes.size() - 1;
	if (after_node >= (int)map.nodes.size()) after_node = (int)map.nodes.size() - 1;
	if (after_node < 0) return;
	float shape[3];
	ShapeBefore(doc, map, after_node, shape);
	const tasg::SZone gate = MakeZone(position, shape, -path_yaw_deg, 0.f);
	switch (def->action) {
	case eActRuler:
		return;
	case eActSplit:
		out.push_back(SplitEdit(doc, gate));                   // across the route, as a gate stands
		FillAmbient(out, ambient_strafebot);
		return;
	case eActReference:
		out.push_back(ReferenceEdit(doc, position));
		FillAmbient(out, ambient_strafebot);
		return;
	case eActWait:
		out.push_back(MakeEdit(eEditInsertNode, after_node, 0, 0, 0.f, def->token));
		FillAmbient(out, ambient_strafebot);
		return;
	default:
		break;
	}
	// A new gate node there; anything but a gate is then placed on it.
	const SEdit insert = MakeEdit(eEditInsertNode, after_node, 0, 0, 0.f, tasg::FormatZoneText(gate));
	out.push_back(insert);
	FillAmbient(out, ambient_strafebot);
	if (def->action == eActGate) return;
	SDocument scratch = doc;
	if (!ApplyEdit(scratch, out[0])) return;
	const SDocMap now(scratch);
	const std::string text = CanonicalToken(insert.text);
	int gate_node = -1;
	for (int k = InsertedAfter(map, after_node) + 1; k < (int)now.nodes.size() && gate_node < 0; ++k)
		if (now.nodes[k].wait_item >= 0 && CanonicalToken(scratch.items[now.nodes[k].wait_item].info.text) == text) gate_node = k;
	if (gate_node < 0) return;
	std::vector<SEdit> more;
	ElementEditsOnNode(element_id, scratch, gate_node, view, ambient_strafebot, more);   // fills d itself
	out.insert(out.end(), more.begin(), more.end());
}

float SnapToStep(float v, int decimals)
{
	if (decimals < 0) decimals = 0;
	if (decimals > 9) decimals = 9;
	char text[64];
	snprintf(text, sizeof(text), "%.*f", decimals, (double)v);
	const float snapped = (float)strtod(text, 0);
	return snapped == 0.f ? 0.f : snapped;
}

bool ItemIsFreeText(const SItem& item)
{
	return item.kind == eItemConsole || item.kind == eItemInclude || item.kind == eItemRaw || item.kind == eItemFunction;
}

bool PlacementResult(const SDocument& doc, const std::vector<SEdit>& edits, int& out_row, int& out_free_item)
{
	using namespace element_detail;
	out_row = -1; out_free_item = -1;
	bool jump_found = false;            // the first new jump's row wins (a chain, a gate with a jump); later edits of a list only add after it
	SDocument scratch = doc;
	for (size_t i = 0; i < edits.size(); ++i) {
		const SEdit& e = edits[i];
		const SDocMap before(scratch);
		const int at = e.kind == eEditInsertNode && (e.b == 1 || e.b == 2) ? e.a   // into a jump's air or its wait after landing: after its airborne or ground node
			: e.kind == eEditInsertNode || e.kind == eEditInsertJump ? InsertedAfter(before, e.a) : -1;
		std::vector<int> old_items;
		if (e.kind == eEditAddItem && e.a >= 0 && e.a < (int)before.nodes.size())
			for (int k = before.nodes[e.a].first_item; k < before.nodes[e.a].end_item; ++k) old_items.push_back(k);
		if (!ApplyEdit(scratch, e)) { out_row = -1; out_free_item = -1; return false; }
		const SDocMap now(scratch);
		out_free_item = -1;
		if (e.kind == eEditInsertNode && !jump_found) out_row = at + 1;  // the new material follows the rest of node a
		else if (e.kind == eEditInsertJump && !jump_found) {
			for (size_t j = 0; j < now.jumps.size(); ++j) if (now.jumps[j].node == at) { out_row = at + 1; jump_found = true; }   // its airborne node
		}
		else if (e.kind == eEditAddItem && e.a >= 0 && e.a < (int)now.nodes.size()) {
			// The new item: the one of the node whose text is the token, counted from the end.
			const std::string want = CanonicalToken(e.text);
			for (int k = now.nodes[e.a].end_item - 1; k >= now.nodes[e.a].first_item && out_free_item < 0; --k)
				if (CanonicalToken(scratch.items[k].info.text) == want && ItemIsFreeText(scratch.items[k])) out_free_item = k;
		}
	}
	return true;
}

std::string ElementTokenText(int element_id)
{
	using namespace element_detail;
	const SDef* def = Def(element_id);
	if (!def) return std::string();
	if (def->action == eActHold) {
		return def->opcode >= 1 && def->opcode <= 16 ? std::string("+") + doc_detail::kHoldNames[def->opcode - 1] : std::string();   // indexed by opcode - 1
	}
	if (def->action == eActStrafebot) return def->opcode ? "tas_strafebot 1" : "tas_strafebot 0";
	return def->token ? def->token : "";
}

bool ElementReplaceWait(int element_id, const SDocument& doc, int node, SEdit& out)
{
	using namespace element_detail;
	if (!ElementIsTrigger(element_id)) return false;
	const SDocMap map(doc);
	if (node <= 0 || node >= (int)map.nodes.size() || map.nodes[node].wait_item < 0) return false;
	for (size_t j = 0; j < map.jumps.size(); ++j)
		if (node > map.jumps[j].node && node <= map.jumps[j].node_last) return false;    // a jump's own waits
	out = MakeEdit(eEditSetItem, map.nodes[node].wait_item, 0, 0, 0.f, WaitToken(element_id, doc, map, node));
	return true;
}

bool ConvertWaitEdit(const IEditorModel& model, int node, SEdit& out, std::string& out_why)
{
	using namespace element_detail;
	const SDocument& doc = model.Document();
	const SDocMap map(doc);
	char text[160];
	if (node <= 0 || node >= (int)map.nodes.size() || map.nodes[node].wait_item < 0) { out_why = "only a gate or a timer converts"; return false; }
	for (size_t j = 0; j < map.jumps.size(); ++j)
		if (node > map.jumps[j].node && node <= map.jumps[j].node_last) { out_why = "a wait of a jump does not convert"; return false; }    // the take-off node's own wait is not the jump's
	const int wait = map.nodes[node].wait_item;
	const int op = doc.items[wait].info.opcode;
	if (op != tasg::opWaitZone && op != tasg::opWaitPH && op != tasg::opWaitMS) { out_why = "only a gate or a timer converts"; return false; }
	const int tick = model.TokenTick(wait);
	const int previous = map.nodes[node - 1].wait_item;
	const int from = node - 1 == 0 ? 0 : (previous >= 0 ? model.TokenTick(previous) : -1);
	const size_t count = model.SampleCount();
	if (tick < 0 || (size_t)tick >= count) { out_why = "the wait does not resolve in the prediction"; return false; }
	if (from < 0 || from >= tick) { out_why = "the node before it does not resolve before it"; return false; }
	if (op == tasg::opWaitZone)
	{
		snprintf(text, sizeof(text), "waitPH(%d)", tick - from);
		out = MakeEdit(eEditSetItem, wait, 0, 0, 0.f, text);
		return true;
	}
	// To a gate: across the movement of the timer's tick (from the sample before it to its sample).
	const SSample& a = model.Sample((size_t)tick - 1);
	const SSample& b = model.Sample((size_t)tick);
	float dx = b.pos[0] - a.pos[0], dz = b.pos[2] - a.pos[2];
	const float length = sqrtf(dx * dx + dz * dz);
	snprintf(text, sizeof(text), "the actor does not move on tick %d: no gate can resolve there", tick);
	if (length < 1e-4f) { out_why = text; return false; }
	dx /= length; dz /= length;
	const float yaw = SnapToStep(atan2f(dx, dz) * 57.29577951f, kDerivedAngleDecimals);
	float shape[3];
	ShapeBefore(doc, map, node, shape);
	// The near face on the tick's movement: tried at its middle first, then nearer either end.
	static const float kAlong[5] = { 0.5f, 0.25f, 0.75f, 0.1f, 0.9f };
	for (int k = 0; k < 5; ++k)
	{
		const float px = a.pos[0] + (b.pos[0] - a.pos[0]) * kAlong[k], pz = a.pos[2] + (b.pos[2] - a.pos[2]) * kAlong[k];
		const float py = a.pos[1] + (b.pos[1] - a.pos[1]) * kAlong[k];
		const float center[3] = { SnapToStep(px + dx * shape[2], 3), SnapToStep(py + shape[1], 3), SnapToStep(pz + dz * shape[2], 3) };
		const tasg::SZone zone = MakeZone(center, shape, -yaw, 0.f);
		// The tick the actor first meets the zone, from the tick after the wait begins (a wait costs a tick).
		int met = -1;
		for (int t = from + 1; t <= tick && met < 0; ++t)
		{
			const SSample& p = model.Sample((size_t)t - 1);
			const SSample& q = model.Sample((size_t)t);
			const tasg::SVec3 pa = { p.pos[0], p.pos[1], p.pos[2] }, pb = { q.pos[0], q.pos[1], q.pos[2] };
			if (tasg::ZoneContainsPoint(zone, pb) || tasg::ZoneSegmentIntersects(zone, pa, pb)) met = t;
		}
		if (met != tick) continue;
		out = MakeEdit(eEditSetItem, wait, 0, 0, 0.f, tasg::FormatZoneText(zone));
		return true;
	}
	snprintf(text, sizeof(text), "no gate across the path resolves on tick %d", tick);
	out_why = text;
	return false;
}

void ParseMarkerZones(const std::string& text, std::vector<tasg::SZone>& out)
{
	out.clear();
	size_t pos = 0;
	while (pos < text.size())
	{
		size_t end = text.find('\n', pos);
		if (end == std::string::npos) end = text.size();
		std::string line = tasg::detail::trim_copy(text.substr(pos, end - pos));
		pos = end + 1;
		if (line.empty() || line[0] == ';' || line[0] == '#') continue;
		const size_t equals = line.find('=');
		if (equals != std::string::npos) line = tasg::detail::trim_copy(line.substr(equals + 1));
		tasg::SZone zone;
		if (tasg::ParseZoneText(line, zone)) out.push_back(zone);
	}
}

void MarkerZoneImportEdits(const IEditorModel& model, const std::vector<tasg::SZone>& zones, SMarkerImport& out)
{
	using namespace element_detail;
	out.edits.clear(); out.skipped.clear(); out.zones = (int)zones.size(); out.imported = 0;
	const SDocument& doc = model.Document();
	const SDocMap map(doc);
	const size_t count = model.SampleCount(), simulated = model.SimulatedTo();
	// The tick each node's wait resolved on (node 0: 0 when there is a path), and the jumps' stretches.
	std::vector<int> ticks(map.nodes.size(), -1);
	for (size_t k = 0; k < map.nodes.size(); ++k) ticks[k] = k == 0 ? (count ? 0 : -1) : (map.nodes[k].wait_item >= 0 ? model.TokenTick(map.nodes[k].wait_item) : -1);
	SInfoView info; model.Info(info);
	float tick_ms = floorf(info.tick_seconds * 1000.f + 0.5f);
	if (tick_ms < 1.f) tick_ms = 1.f;
	struct SFound { int tick; size_t zone; };
	std::vector<SFound> found;
	char reason[160];
	for (size_t z = 0; z < zones.size(); ++z)
	{
		const std::string text = tasg::FormatZoneText(zones[z]);
		bool present = false;
		for (size_t i = 0; i < doc.items.size() && !present; ++i)
			present = doc.items[i].kind == eItemWait && doc.items[i].info.opcode == tasg::opWaitZone && doc.items[i].info.has_zone && tasg::FormatZoneText(doc.items[i].info.zone) == text;
		if (present) { out.skipped.push_back(text + ": it is a gate of the script already"); continue; }
		int enter = -1;
		for (size_t t = 1; t < simulated && t < count && enter < 0; ++t)
		{
			const SSample& a = model.Sample(t - 1);
			const SSample& b = model.Sample(t);
			const tasg::SVec3 pa = { a.pos[0], a.pos[1], a.pos[2] }, pb = { b.pos[0], b.pos[1], b.pos[2] };
			if (tasg::ZoneContainsPoint(zones[z], pb) || tasg::ZoneSegmentIntersects(zones[z], pa, pb)) enter = (int)t;
		}
		if (enter < 0) { out.skipped.push_back(text + (simulated < count ? ": the path there is not simulated yet" : ": the path does not enter it")); continue; }
		const SFound f = { enter, z };
		found.push_back(f);
	}
	// The latest first: an insertion after a later node leaves the earlier nodes' numbers as they are.
	for (size_t a = 0; a < found.size(); ++a)
		for (size_t b = a + 1; b < found.size(); ++b)
			if (found[b].tick > found[a].tick) { const SFound t = found[a]; found[a] = found[b]; found[b] = t; }
	int last_after = -1, last_tick = -1;
	// Per jump, the tick of the gate this import put into its air and into its wait after landing (-1: none).
	std::vector<int> air_tick(map.jumps.size(), -1), wait_tick(map.jumps.size(), -1);
	// Per jump, TRUE once this import broke the next jump of its chain (its wait after landing is that jump's take-off).
	std::vector<bool> wait_lost(map.jumps.size(), false);
	const int ambient = model.AmbientStrafebot();
	for (size_t i = 0; i < found.size(); ++i)
	{
		const int tick = found[i].tick;
		const tasg::SZone& zone = zones[found[i].zone];
		const std::string text = tasg::FormatZoneText(zone);
		// Inside a jump (after its take-off up to the end of its wait after landing) the gate goes into the
		// jump as spec X17 places an element on such a tick (PlaceAtTickEdits of the world layer), so that the
		// jump's landing and everything after it keep their ticks: before the landing into its air, directly
		// after the -jump of its airborne node (its wait begins when airborne() resolves, and it must resolve
		// before the landing, so that ground() is waited for on the landing tick); from the landing on into
		// its wait after landing, directly after its ground(), and that waitPH gives up the gate's ticks and
		// keeps one at the least. The gate resolves on the first tick after its wait begins on which the path
		// meets the zone (the replayer's test). A second gate of this import in the same air goes in after
		// the airborne node plainly (the first made the jump no compound), a second in the same wait goes in
		// directly after the ground node plainly and gives up nothing (it stands before the first, which keeps
		// its tick; with the first the waitPH is the jump's no longer). The same plain insertion holds in a
		// chain whose next jump got a gate in its air first: that jump is no jump then, so the waitPH that
		// takes it off is this jump's no longer. The tick the wait after landing resolves on is no place:
		// another wait resolves there (in a chain the next jump's take-off as well).
		int jump = -1;
		for (size_t j = 0; j < map.jumps.size() && jump < 0; ++j)
		{
			const int from = ticks[map.jumps[j].node], end = ticks[map.jumps[j].node_last];
			if (from >= 0 && end >= 0 && tick > from && tick <= end) jump = (int)j;
		}
		if (jump >= 0)
		{
			const SJump& jp = map.jumps[jump];
			const int air = ticks[jp.node + 1], land = ticks[jp.node + 2], end = ticks[jp.node_last];
			const bool into_air = tick < land;
			const int begins = into_air ? air : land;            // the tick the gate's wait begins on
			const int before = into_air ? land : end;            // it must resolve before this tick
			int met = -1;
			if (air >= 0 && land >= 0 && (into_air || jp.node_last == jp.node + 3))
				for (int t = begins + 1; t < before && met < 0; ++t)
				{
					const SSample& a = model.Sample((size_t)t - 1);
					const SSample& b = model.Sample((size_t)t);
					const tasg::SVec3 pa = { a.pos[0], a.pos[1], a.pos[2] }, pb = { b.pos[0], b.pos[1], b.pos[2] };
					if (tasg::ZoneContainsPoint(zone, pb) || tasg::ZoneSegmentIntersects(zone, pa, pb)) met = t;
				}
			const int placed = into_air ? air_tick[jump] : wait_tick[jump];
			if (met < 0 || (placed >= 0 && met >= placed))
			{
				if (tick == end || (placed >= 0 && met == placed)) snprintf(reason, sizeof(reason), ": the path enters it on tick %d, on which another wait resolves", met >= 0 ? met : tick);
				else snprintf(reason, sizeof(reason), ": the path enters it on tick %d, inside a jump with no room for a gate there: place it by hand", tick);
				out.skipped.push_back(text + reason);
				continue;
			}
			// b = 2 only while the document still finds the jump's wait after landing (ApplyEdit refuses it otherwise).
			const bool wait_is_the_jumps = placed < 0 && !wait_lost[jump];
			SEdit e = MakeEdit(eEditInsertNode, into_air ? jp.node + 1 : jp.node + 2, into_air ? (placed >= 0 ? 0 : 1) : (wait_is_the_jumps ? 2 : 0), 0, 0.f, text, ambient);
			if (!into_air && placed < 0) { e.c = 2; e.value = (float)(met - land); }   // the wait after landing is a waitPH
			(into_air ? air_tick[jump] : wait_tick[jump]) = met;
			// A gate in this jump's air breaks it as a jump: a jump whose wait after landing takes it off loses that wait.
			if (into_air && placed < 0)
				for (size_t j = 0; j < map.jumps.size(); ++j) if ((int)j != jump && map.jumps[j].node_last == jp.node) wait_lost[j] = true;
			out.edits.push_back(e);
			++out.imported;
			continue;
		}
		// After the last node that resolved before the tick (a wait begins on the tick the node before
		// resolved on and is tested from the tick after it).
		int after = 0;
		for (size_t k = 1; k < map.nodes.size(); ++k) if (ticks[k] >= 0 && ticks[k] < tick) after = (int)k;
		const int next = InsertedAfter(map, after) + 1;
		const int next_tick = next > 0 && next < (int)map.nodes.size() ? ticks[next] : -1;
		snprintf(reason, sizeof(reason), ": the path enters it on tick %d, on which another wait resolves", tick);
		if (next_tick == tick || (after == last_after && last_tick == tick)) { out.skipped.push_back(text + reason); continue; }
		SEdit e = MakeEdit(eEditInsertNode, after, 0, 0, 0.f, text, ambient);
		// A timer that follows begins on the gate's tick: it gives up the ticks the gate costs. Not a timer
		// a gate of this import was put before already (it gave up its ticks to that gate).
		const int w = next > 0 && next < (int)map.nodes.size() ? map.nodes[next].wait_item : -1;
		const int op = w >= 0 ? doc.items[w].info.opcode : 0;
		if (after != last_after && next_tick > tick && (op == tasg::opWaitPH || op == tasg::opWaitMS))
		{
			const int begins = ticks[next - 1];                  // the tick the timer began on: the node before it resolved
			const int cost = tick - (begins >= 0 ? begins : 0);
			e.c = op == tasg::opWaitMS ? 3 : 2;
			e.value = op == tasg::opWaitMS ? (float)cost * tick_ms : (float)cost;
		}
		out.edits.push_back(e);
		++out.imported;
		last_after = after; last_tick = tick;
	}
}

bool ImportMarkerZones(IEditorModel& model, SMarkerImport& out, std::string& out_summary)
{
	std::string text, path;
	out.edits.clear(); out.skipped.clear(); out.zones = 0; out.imported = 0;
	if (!model.MarkerZonesText(text, path)) { out_summary = "No marker zones for this level" + (path.empty() ? std::string() : " (" + path + ")"); return false; }
	std::vector<tasg::SZone> zones;
	ParseMarkerZones(text, zones);
	if (zones.empty()) { out_summary = "The marker zone file holds no zone (" + path + ")"; return false; }
	MarkerZoneImportEdits(model, zones, out);
	char line[96];
	if (out.edits.empty())
	{
		out_summary = "No marker zone was imported" + (out.skipped.empty() ? std::string() : ": " + out.skipped[0]);
		return false;
	}
	model.BeginEditGroup();
	std::string error;
	int applied = 0;
	for (size_t i = 0; i < out.edits.size(); ++i)
	{
		if (!model.Apply(out.edits[i], &error)) { out.skipped.push_back(out.edits[i].text + ": " + error); continue; }
		++applied;
	}
	model.EndEditGroup();
	out.imported = applied;
	snprintf(line, sizeof(line), "Imported %d of %d marker zones as gates", applied, out.zones);
	out_summary = line;
	if (!out.skipped.empty()) out_summary += "; skipped: " + out.skipped[0] + (out.skipped.size() > 1 ? " (and more)" : "");
	return applied > 0;
}

}
