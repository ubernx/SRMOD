// Definitions of core/TasEdNodeView.h.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "TasEdNodeView.h"

namespace tased {

namespace view_detail {

const char* const kDot = " \xC2\xB7 ";     // " · " in UTF-8

// The key letter of a movement hold, 0 for other holds.
inline const char* key_letter(int opcode)
{
	switch (opcode) {
	case tasg::opHoldForward: return "W";
	case tasg::opHoldMoveLeft: return "A";
	case tasg::opHoldBack: return "S";
	case tasg::opHoldMoveRight: return "D";
	default: return 0;
	}
}

inline std::string hold_name(const SItem& item)
{
	const char* letter = key_letter(item.info.opcode);
	return letter ? std::string(letter) : item.info.name;
}

// "-44", "-35.5", "12.345": whole numbers without decimals, otherwise up to three.
inline std::string short_number(float v)
{
	char buffer[32];
	if (fabsf(v - floorf(v + 0.5f)) < 0.0005f) { snprintf(buffer, sizeof(buffer), "%d", (int)floorf(v + 0.5f)); return buffer; }
	snprintf(buffer, sizeof(buffer), "%.3f", v);
	size_t n = strlen(buffer);
	while (n > 0 && buffer[n - 1] == '0') buffer[--n] = 0;
	if (n > 0 && buffer[n - 1] == '.') buffer[--n] = 0;
	return buffer;
}

inline std::string fixed3(float v)
{
	char buffer[32];
	snprintf(buffer, sizeof(buffer), "%.3f", v);
	return buffer;
}

inline const char* side_word(int side)
{
	return side == 1 ? "left" : side == 2 ? "right" : "auto";
}

// The keys W A S D held in the given hold bits, separated by spaces.
inline std::string held_keys(unsigned holds)
{
	static const int kOrder[4] = { tasg::opHoldForward, tasg::opHoldMoveLeft, tasg::opHoldBack, tasg::opHoldMoveRight };
	std::string out;
	for (int k = 0; k < 4; ++k) {
		if (!(holds & (1u << (kOrder[k] - 1)))) continue;
		if (!out.empty()) out += " ";
		out += key_letter(kOrder[k]);
	}
	return out;
}

inline void append_part(std::string& detail, const std::string& part)
{
	if (part.empty()) return;
	if (!detail.empty()) detail += kDot;
	detail += part;
}

// The title of a lift token's row and chip (design 2026-11-21-tas-elevator, 9); empty for another item.
inline std::string lift_title(const tasg::STokenInfo& info)
{
	if (!info.has_lift) return std::string();
	switch (info.opcode) {
	case tasg::opWaitLiftExit: return "Lift exit";
	case tasg::opWaitVelHAbove:
	case tasg::opWaitVelHBelow: return "Speed H " + info.lift.cmp + " " + tasg::FormatFloatShortest(info.lift.value);
	case tasg::opWaitVelVAbove:
	case tasg::opWaitVelVBelow: return "Speed V " + info.lift.cmp + " " + tasg::FormatFloatShortest(info.lift.value);
	case tasg::opLiftPrimer:
	case tasg::opLiftPrimerFast:
		return std::string(info.opcode == tasg::opLiftPrimerFast ? "Lift primer fast " : "Lift primer ") + tasg::detail::key_set_text(info.lift.key) + " > " + tasg::detail::key_set_text(info.lift.opposite)
			+ (info.lift.has_start ? " start " + tasg::FormatFloatShortest(info.lift.start_y) : std::string());
	case tasg::opLiftBounce:
		return "Lift bounce x" + tasg::FormatFloatShortest((float)info.lift.count) + " +" + tasg::FormatFloatShortest(info.lift.up)
			+ " -" + tasg::FormatFloatShortest(info.lift.down)
			+ (info.lift.has_ceiling ? " ceiling " + tasg::FormatFloatShortest(info.lift.ceiling) : std::string());
	case tasg::opWaitLiftTurn:     // design 2026-12-04-tas-elevator-optimizations, 11
		return "Lift turn to " + tasg::FormatFloatShortest(info.lift.target)
			+ (info.lift.turn_key ? " key " + tasg::detail::key_set_text(info.lift.turn_key) : std::string());
	case tasg::opWaitLiftAccel:     // a lazy stage (lazyheight=): "Lift accel lazy to"
		return std::string(info.lift.has_lazy ? "Lift accel lazy to " : "Lift accel to ") + tasg::FormatFloatShortest(info.lift.target)
			+ (info.lift.has_cap ? " cap " + tasg::FormatFloatShortest(info.lift.cap) : std::string())
			+ (info.lift.has_ceiling ? " ceiling " + tasg::FormatFloatShortest(info.lift.ceiling) : std::string());
	default: return info.text;
	}
}

inline std::string wait_title(const SItem& wait)
{
	char buffer[64];
	if (wait.info.has_lift) return lift_title(wait.info);
	switch (wait.info.opcode) {
	case tasg::opWaitPH: snprintf(buffer, sizeof(buffer), "Timer %d steps", (int)ceilf(wait.info.value > 0.f ? wait.info.value : 0.f)); return buffer;     // the replayer waits the count rounded up
	case tasg::opWaitMS: snprintf(buffer, sizeof(buffer), "Timer %d ms", (int)floorf(wait.info.value + 0.5f)); return buffer;
	case tasg::opWaitZone: return "Gate";
	case tasg::opWaitAirborne: return "Airborne";
	case tasg::opWaitGround: return "Ground";
	case tasg::opWaitLoadingStage: snprintf(buffer, sizeof(buffer), "Loading stage %d", (int)wait.info.value); return buffer;
	case tasg::opWaitLevelChange: return wait.info.value != 0.f ? "Level change: Yes" : "Level change: No";
	default: return "Wait";
	}
}

// Yaw set by the items [first, end), movement keys pressed (then the keys held after them, from
// the hold bits held before them) or only released, autosprint switched on.
inline std::string items_detail(const SDocument& doc, int first, int end, unsigned holds, unsigned from_here = 0)
{
	std::string detail, yaw, released;
	bool pressed = false, autosprint = false;
	for (int i = first; i < end; ++i) {
		const SItem& item = doc.items[i];
		if (item.kind == eItemFunction && item.info.opcode == tasg::opYawAbsolute) yaw = "yaw " + short_number(item.info.value);
		if (item.kind != eItemHold) continue;
		const unsigned bit = 1u << (item.info.opcode - 1);
		holds = item.info.hold_on ? (holds | bit) : (holds & ~bit);
		const char* letter = key_letter(item.info.opcode);
		if (letter) {
			if (item.info.hold_on) pressed = true;
			else { if (!released.empty()) released += " "; released += letter; }
		}
		if (item.info.opcode == tasg::opHoldAutosprint && item.info.hold_on) autosprint = true;
	}
	append_part(detail, yaw);
	if (from_here) { pressed = true; holds |= from_here; }
	if (pressed) append_part(detail, held_keys(holds));
	else if (!released.empty()) append_part(detail, "release " + released);
	if (autosprint) append_part(detail, "autosprint");
	return detail;
}

// Yaw and the movement keys pressed in a jump's take-off run (without its +jump), without the presses
// that hold from the take-off node on (they are the plain row's).
inline std::string run_detail(const SDocument& doc, const SJump& jump, bool plain_row)
{
	std::string detail, yaw;
	unsigned holds = 0;
	for (int i = jump.first_takeoff_item; i < jump.item_plus_jump; ++i) {
		const SItem& item = doc.items[i];
		if (item.kind == eItemFunction && item.info.opcode == tasg::opYawAbsolute) yaw = "yaw " + short_number(item.info.value);
		if (item.kind == eItemHold && item.info.hold_on && key_letter(item.info.opcode) && !(plain_row && RunHoldIsFromHere(doc, jump, i))) holds |= 1u << (item.info.opcode - 1);
	}
	append_part(detail, yaw);
	append_part(detail, held_keys(holds));
	return detail;
}

// The jumps of the document, and for every node the jump it takes off (-1) and whether its wait
// belongs to a jump (airborne node, ground node, wait after landing).
struct SRowMap {
	std::vector<SNode> nodes; std::vector<SJump> jumps; std::vector<int> takeoff_of; std::vector<bool> in_jump;
	explicit SRowMap(const SDocument& doc)
	{
		BuildNodes(doc, nodes);
		FindJumps(doc, nodes, jumps);
		takeoff_of.assign(nodes.size(), -1);
		in_jump.assign(nodes.size(), false);
		for (size_t j = 0; j < jumps.size(); ++j) takeoff_of[jumps[j].node] = (int)j;
		for (size_t k = 0; k < nodes.size(); ++k) in_jump[k] = WaitInJump(jumps, (int)k);      // the document's definitions
	}
	// the end of node k's own items: before a take-off run
	int own_end(int k) const { return OwnItemsEnd(nodes, jumps, k); }
};

inline float horizontal_distance(const IEditorModel& model, int tick_a, int tick_b)
{
	if (tick_a < 0 || tick_b < 0 || (size_t)tick_a >= model.SampleCount() || (size_t)tick_b >= model.SampleCount()) return -1.f;
	const SSample& a = model.Sample((size_t)tick_a);
	const SSample& b = model.Sample((size_t)tick_b);
	const float dx = b.pos[0] - a.pos[0], dz = b.pos[2] - a.pos[2];
	return sqrtf(dx * dx + dz * dz);
}

}

void JumpRunState(const IEditorModel& model, const SNodeState& state, bool& out_on, int& out_side, bool& out_ambient)
{
	const int ambient = model.AmbientStrafebot();
	out_ambient = state.strafebot < 0;
	out_on = out_ambient ? ambient >= 0 && (ambient & 1) != 0 : state.strafebot == 1;
	out_side = state.strafebot_side >= 0 ? state.strafebot_side : ambient >= 0 ? ambient >> 1 : 0;
}

std::string AmbientStrafeText(const IEditorModel& model)
{
	const int ambient = model.AmbientStrafebot();
	return ambient < 0 ? "ambient" : (ambient & 1) ? "ambient: on" : "ambient: off";
}

void BuildNodeViews(const IEditorModel& model, std::vector<SNodeView>& out)
{
	using namespace view_detail;
	out.clear();
	const SDocument& doc = model.Document();
	const SRowMap map(doc);
	std::vector<SNodeState> states;
	DeriveStates(doc, map.nodes, states);

	for (size_t k = 0; k < map.nodes.size(); ++k) {
		const SNode& node = map.nodes[k];
		if (k == 0 || !map.in_jump[k]) {
			SNodeView v;
			v.node = (int)k;
			v.tick = k == 0 ? 0 : model.TokenTick(node.wait_item);
			v.reached = v.tick >= 0;
			v.is_jump = false; v.strafed = false; v.jump_side = -1; v.strafe_ambient = false;
			v.jump = -1; v.takeoff_node = -1; v.tick_landing = -1; v.tick_end = v.tick;
			unsigned from_here = 0;
			if (map.takeoff_of[k] >= 0) {
				const SJump& j = map.jumps[map.takeoff_of[k]];
				for (int i = j.first_takeoff_item; i < j.item_plus_jump; ++i)
					if (RunHoldIsFromHere(doc, j, i) && key_letter(doc.items[i].info.opcode)) from_here |= 1u << (doc.items[i].info.opcode - 1);
			}
			v.detail = items_detail(doc, node.first_item, map.own_end((int)k), k == 0 ? 0u : states[k - 1].holds, from_here);
			if (k == 0) {
				v.category = eCatStart; v.color = ui::kStart; v.title = "Start";
			} else {
				v.category = eCatTrigger; v.color = ui::kCatTrigger;
				v.title = wait_title(doc.items[node.wait_item]);
			}
			out.push_back(v);
		}
		if (map.takeoff_of[k] < 0) continue;
		const SJump& j = map.jumps[map.takeoff_of[k]];
		SNodeView v;
		v.node = j.node + 1;
		v.jump = map.takeoff_of[k];
		v.takeoff_node = j.node;
		v.tick = k == 0 ? 0 : model.TokenTick(node.wait_item);
		v.reached = v.tick >= 0;
		v.tick_landing = model.TokenTick(j.item_ground);
		v.tick_end = j.item_wait_after >= 0 ? model.TokenTick(j.item_wait_after) : v.tick_landing;
		v.category = eCatMacro; v.color = ui::kCatMacro;
		v.is_jump = true;
		JumpRunState(model, states[j.node], v.strafed, v.jump_side, v.strafe_ambient);
		v.title = v.strafed ? "Strafe jump" : "Jump";
		if (v.strafed) v.detail = side_word(v.jump_side);
		if (v.strafe_ambient) append_part(v.detail, AmbientStrafeText(model));
		append_part(v.detail, run_detail(doc, j, k == 0 || !map.in_jump[k]));
		const float length = horizontal_distance(model, model.TokenTick(j.item_airborne), v.tick_landing);
		if (length >= 0.f) append_part(v.detail, fixed3(length) + " m");
		out.push_back(v);
	}
}

void ViewItems(const IEditorModel& model, const SNodeView& view, std::vector<int>& out_items, int* out_first_landing)
{
	const SDocument& doc = model.Document();
	const view_detail::SRowMap map(doc);
	RowItems(doc, map.nodes, map.jumps, view.node, view.jump, out_items, out_first_landing);      // the document's definition of a row's own items
}

std::string ItemChipText(const SItem& item)
{
	using namespace view_detail;
	const tasg::STokenInfo& info = item.info;
	switch (item.kind) {
	case eItemHold:
		return (info.hold_on ? "hold " : "release ") + hold_name(item);
	case eItemPulse:
		return info.name;
	case eItemFunction:
		switch (info.opcode) {
		case tasg::opYawAbsolute: return "yaw " + fixed3(info.value);
		case tasg::opPitchAbsolute: return "pitch " + fixed3(info.value);
		case tasg::opYawSpeed: return "yaw speed " + fixed3(info.value);
		case tasg::opPitchSpeed: return "pitch speed " + fixed3(info.value);
		case tasg::opCursorX: return "cursor x " + short_number(info.value);
		case tasg::opCursorY: return "cursor y " + short_number(info.value);
		default: return info.text;
		}
	case eItemWait:
		if (info.has_lift) return lift_title(info);
		switch (info.opcode) {
		case tasg::opWaitPH: return "wait " + short_number(info.value) + " steps";
		case tasg::opWaitMS: return "wait " + short_number(info.value) + " ms";
		case tasg::opWaitZone: return "gate";
		case tasg::opWaitAirborne: return "airborne";
		case tasg::opWaitGround: return "ground";
		case tasg::opWaitLoadingStage: return "loading stage " + short_number(info.value);
		case tasg::opWaitLevelChange: return info.value != 0.f ? "level change yes" : "level change no";
		default: return info.text;
		}
	case eItemInclude:
		return "run " + info.name;
	case eItemConsole: {
		int which = 0, value = 0;
		if (StrafebotToken(item, which, value) && value >= 0)
			return which == 0 ? (value ? "strafebot on" : "strafebot off") : std::string("strafebot ") + side_word(value);
		return info.text;
	}
	default:
		return info.text;
	}
}

ui::Color ItemColor(const SItem& item)
{
	switch (item.kind) {
	case eItemHold: return ui::kCatKeys;
	case eItemPulse: return ui::kCatPulse;
	case eItemFunction: return item.info.opcode == tasg::opCursorX || item.info.opcode == tasg::opCursorY ? ui::kCatPulse : ui::kCatLook;
	case eItemWait: return ui::kCatTrigger;
	case eItemInclude: return ui::kCatMacro;
	default: return ui::kCatConsole;
	}
}

}
