// Definitions of SrmEdKeys.h. No precompiled header.

#include <stdio.h>
#include <string.h>
#include "SrmEdKeys.h"

namespace srmd { namespace ed {

namespace keys_table_detail {

using srmui::SActionInfo;

// H.5. Roll is on Z and C, never on a mouse button: the right button is look, as in the TAS editor.
const SActionInfo kActions[eActCount] = {
	{ "fly_forward", "Fly forward", false, true, "kW", "", false },
	{ "fly_back", "Fly back", false, true, "kS", "", false },
	{ "fly_left", "Fly left", false, true, "kA", "", false },
	{ "fly_right", "Fly right", false, true, "kD", "", false },
	{ "fly_down", "Fly down", false, true, "kQ", "", false },
	{ "fly_up", "Fly up", false, true, "kE", "", false },
	{ "fly_fast", "Fly and roll 4x faster", false, true, "kLSHIFT", "", false },
	{ "roll_left", "Roll left", false, true, "kZ", "", false },
	{ "roll_right", "Roll right", false, true, "kC", "", false },
	{ "look", "Look (hold)", false, true, "mouse2", "", true },
	{ "roll_level", "Level the horizon", false, false, "kX", "", false },
	{ "view_free", "Free view", false, false, "k1", "", false },
	{ "view_follow", "Follow view", false, false, "k2", "", false },
	{ "view_first", "First person view", false, false, "k3", "", false },
	{ "view_third", "Third person view", false, false, "k4", "", false },
	{ "view_path", "Path view", false, false, "k5", "", false },
	{ "path_view", "Path view and back", false, false, "kR", "", false },
	{ "play", "Play, pause (Shift: back)", false, false, "kSPACE", "", false },
	{ "step_forward", "One frame forward", false, false, "kRIGHT", "", false },
	{ "step_back", "One frame back", false, false, "kLEFT", "", false },
	{ "step10_forward", "Ten frames forward", false, false, "kUP", "", false },
	{ "step10_back", "Ten frames back", false, false, "kDOWN", "", false },
	{ "slower", "Slower", false, false, "kSUBTRACT", "", false },
	{ "faster", "Faster", false, false, "kADD", "", false },
	{ "to_start", "To the start of the take", false, false, "kHOME", "", false },
	{ "to_end", "To the end of the take", false, false, "kEND", "", false },
	{ "stop_return", "Stop and return", false, false, "kBACK", "", false },
	{ "key_prev", "Previous camera key", false, false, "kPRIOR", "", false },
	{ "key_next", "Next camera key", false, false, "kNEXT", "", false },
	{ "event_prev", "Previous event", true, false, "kLEFT", "", false },
	{ "event_next", "Next event", true, false, "kRIGHT", "", false },
	{ "key_set", "Camera key here", false, false, "kT", "", false },
	{ "speed_key", "Speed key here", false, false, "kY", "", false },
	{ "look_target", "Look-at under the pointer", false, false, "kV", "", false },
	{ "bookmark_add", "Bookmark here", false, false, "kB", "", false },
	{ "bookmark_next", "Next bookmark", false, false, "kN", "", false },
	{ "range_in", "Range starts here", false, false, "kLBRACKET", "", false },
	{ "range_out", "Range ends here", false, false, "kRBRACKET", "", false },
	{ "nudge_back", "Selection one frame earlier", false, false, "kCOMMA", "", false },
	{ "nudge_forward", "Selection one frame later", false, false, "kPERIOD", "", false },
	{ "shot_play", "Play the shot", false, false, "kRETURN", "", false },
	{ "loop", "Loop the range", false, false, "kL", "", false },
	{ "frame", "Frame selection or actor", false, false, "kF", "", false },
	{ "grid", "Grid snapping", false, false, "kG", "", false },
	{ "hud", "Hide or show the HUD", false, false, "kH", "", false },
	{ "outline", "Outline", false, false, "kO", "", false },
	{ "inspector", "Inspector", false, false, "kI", "", false },
	{ "panels", "All panels", false, false, "kTAB", "", false },
	{ "camera_bookmark_1", "Camera bookmark 1", false, false, "kF1", "", false },
	{ "camera_bookmark_2", "Camera bookmark 2", false, false, "kF2", "", false },
	{ "camera_bookmark_3", "Camera bookmark 3", false, false, "kF3", "", false },
	{ "camera_bookmark_4", "Camera bookmark 4", false, false, "kF4", "", false },
	{ "store_camera_bookmark_1", "Store camera bookmark 1", true, false, "kF1", "", false },
	{ "store_camera_bookmark_2", "Store camera bookmark 2", true, false, "kF2", "", false },
	{ "store_camera_bookmark_3", "Store camera bookmark 3", true, false, "kF3", "", false },
	{ "store_camera_bookmark_4", "Store camera bookmark 4", true, false, "kF4", "", false },
	{ "render", "Render", false, false, "kF5", "", false },
	{ "check", "Check the file", false, false, "kF6", "", false },
	{ "delete", "Delete", false, false, "kDELETE", "", false },
	{ "undo", "Undo", true, false, "kZ", "", false },
	{ "redo", "Redo", true, false, "kY", "", false },
	{ "save", "Save the project", true, false, "kS", "", false },
	{ "copy", "Copy", true, false, "kC", "", false },
	{ "paste", "Paste at the playhead", true, false, "kV", "", false },
	{ "duplicate", "Duplicate", true, false, "kD", "", false },
	{ "select_all", "Select all keys", true, false, "kA", "", false },
	{ "trail", "Trail of the actor, by speed", false, false, "kP", "", false },
	{ "effects", "Effects", false, false, "kF7", "", false },
	{ "plugin", "Panel of the plug-in", false, false, "kF8", "", false } };

const SEdKeyCommand kCommands[eActCount] = {
	{ CMD_NONE, 0 }, { CMD_NONE, 0 }, { CMD_NONE, 0 }, { CMD_NONE, 0 }, { CMD_NONE, 0 }, { CMD_NONE, 0 }, { CMD_NONE, 0 }, { CMD_NONE, 0 }, { CMD_NONE, 0 }, { CMD_NONE, 0 },
	{ CMD_ROLL_LEVEL, 0 }, { CMD_VIEW, 1 }, { CMD_VIEW, 2 }, { CMD_VIEW, 3 }, { CMD_VIEW, 4 }, { CMD_VIEW, 5 }, { CMD_PATH_VIEW, 0 },
	{ CMD_PLAY, 0 }, { CMD_STEP, 1 }, { CMD_STEP, -1 }, { CMD_STEP, 10 }, { CMD_STEP, -10 }, { CMD_SPEED_STEP, -1 }, { CMD_SPEED_STEP, 1 }, { CMD_HOME, 0 }, { CMD_END, 0 }, { CMD_STOP_RETURN, 0 },
	{ CMD_KEY_PREV, 0 }, { CMD_KEY_NEXT, 0 }, { CMD_EVENT_PREV, 0 }, { CMD_EVENT_NEXT, 0 }, { CMD_KEY_SET, 0 }, { CMD_SPEED_KEY_SET, 0 }, { CMD_LOOK_TARGET, 0 }, { CMD_BOOKMARK_ADD, 0 }, { CMD_BOOKMARK_NEXT, 0 },
	{ CMD_RANGE_IN, -1 }, { CMD_RANGE_OUT, -1 }, { CMD_KEY_NUDGE, -1 }, { CMD_KEY_NUDGE, 1 }, { CMD_SHOT_PLAY, 0 }, { CMD_LOOP, 0 }, { CMD_FRAME_SELECTION, 0 }, { CMD_GRID, 0 }, { CMD_HUD, 0 },
	{ CMD_PANEL, 0 }, { CMD_PANEL, 1 }, { CMD_PANEL, 2 }, { CMD_CAM_GO, 0 }, { CMD_CAM_GO, 1 }, { CMD_CAM_GO, 2 }, { CMD_CAM_GO, 3 }, { CMD_CAM_STORE, 0 }, { CMD_CAM_STORE, 1 }, { CMD_CAM_STORE, 2 }, { CMD_CAM_STORE, 3 },
	{ CMD_RENDER_DIALOG, 0 }, { CMD_CHECK, 0 }, { CMD_DELETE, 0 }, { CMD_UNDO, 0 }, { CMD_REDO, 0 }, { CMD_SAVE, 0 }, { CMD_COPY, 0 }, { CMD_PASTE, 0 }, { CMD_DUPLICATE, 0 }, { CMD_SELECT_ALL, 0 }, { CMD_TRAIL, 0 }, { CMD_EFFECTS, 0 }, { CMD_PLUGIN, 0 } };

const SEdKeyCommand kNoCommand = { CMD_NONE, 0 };

inline bool Bound(const srmui::SKeyTable& keys, int action, const char* const* down, int count)
{
	if (action < 0 || action >= (int)keys.key.size()) return false;
	for (int slot = 0; slot < 2; ++slot)
	{
		const std::string& k = keys.key[action][slot];
		if (k.empty()) continue;
		for (int i = 0; i < count; ++i) if (down[i] && !_stricmp(down[i], k.c_str())) return true;
	}
	return false;
}

struct SName { const char* engine; const char* title; };
const SName kNames[] = {
	{ "kSPACE", "Space" }, { "kRETURN", "Enter" }, { "kBACK", "Backspace" }, { "kTAB", "Tab" }, { "kDELETE", "Delete" }, { "kINSERT", "Insert" },
	{ "kHOME", "Home" }, { "kEND", "End" }, { "kPRIOR", "Page Up" }, { "kNEXT", "Page Down" }, { "kLEFT", "Left" }, { "kRIGHT", "Right" },
	{ "kUP", "Up" }, { "kDOWN", "Down" }, { "kLBRACKET", "[" }, { "kRBRACKET", "]" }, { "kCOMMA", "," }, { "kPERIOD", "." }, { "kSLASH", "/" },
	{ "kSEMICOLON", ";" }, { "kAPOSTROPHE", "'" }, { "kMINUS", "-" }, { "kEQUALS", "=" }, { "kBACKSLASH", "\\" }, { "kGRAVE", "`" },
	{ "kSUBTRACT", "Numpad -" }, { "kADD", "Numpad +" }, { "kMULTIPLY", "Numpad *" }, { "kDIVIDE", "Numpad /" }, { "kDECIMAL", "Numpad ." },
	{ "kNUMPADENTER", "Numpad Enter" }, { "kLSHIFT", "Left Shift" }, { "kRSHIFT", "Right Shift" }, { "kLCONTROL", "Left Ctrl" }, { "kRCONTROL", "Right Ctrl" },
	{ "kLMENU", "Left Alt" }, { "kRMENU", "Right Alt" }, { "kCAPITAL", "Caps Lock" }, { "kESCAPE", "Esc" },
	{ "mouse1", "Left mouse" }, { "mouse2", "Right mouse" }, { "mouse3", "Middle mouse" } };

}   // namespace keys_table_detail

const srmui::SActionTable& EdActions()
{
	static const srmui::SActionTable table = { keys_table_detail::kActions, eActCount, "Keys of the demo editor (srm_demos_editor)" };
	return table;
}

const SEdKeyCommand& EdActionCommand(int action)
{
	return action >= 0 && action < eActCount ? keys_table_detail::kCommands[action] : keys_table_detail::kNoCommand;
}

void EdHeldFromKeys(const srmui::SKeyTable& keys, const char* const* down, int count, bool alt, bool ctrl, bool shift, SEdHeld& out)
{
	using keys_table_detail::Bound;
	SEdHeld h = {};
	h.look = Bound(keys, eActLook, down, count);
	h.alt = alt; h.ctrl = ctrl; h.shift = shift;
	if (!ctrl)
	{
		h.forward = Bound(keys, eActFlyForward, down, count); h.back = Bound(keys, eActFlyBack, down, count);
		h.left = Bound(keys, eActFlyLeft, down, count); h.right = Bound(keys, eActFlyRight, down, count);
		h.up = Bound(keys, eActFlyUp, down, count); h.down = Bound(keys, eActFlyDown, down, count);
		h.fast = Bound(keys, eActFlyFast, down, count);
		h.roll_left = Bound(keys, eActRollLeft, down, count); h.roll_right = Bound(keys, eActRollRight, down, count);
	}
	out = h;
}

void EdKeyTitle(const char* engine_name, char* out, size_t cap)
{
	using namespace keys_table_detail;
	if (!cap) return;
	out[0] = 0;
	if (!engine_name || !*engine_name) return;
	for (size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i)
		if (!_stricmp(engine_name, kNames[i].engine)) { snprintf(out, cap, "%s", kNames[i].title); return; }
	const char* name = engine_name[0] == 'k' ? engine_name + 1 : engine_name;
	if (!_strnicmp(name, "NUMPAD", 6)) { snprintf(out, cap, "Numpad %s", name + 6); return; }
	snprintf(out, cap, "%s", name);
}

void EdActionKeys(const srmui::SKeyTable& keys, int action, char* out, size_t cap)
{
	if (!cap) return;
	out[0] = 0;
	if (action < 0 || action >= (int)keys.key.size() || action >= eActCount) return;
	const bool ctrl = EdActions().actions[action].ctrl;
	size_t at = 0;
	for (int slot = 0; slot < 2; ++slot)
	{
		char title[32];
		EdKeyTitle(keys.key[action][slot].c_str(), title, sizeof(title));
		if (!*title) continue;
		const int n = snprintf(out + at, cap - at, "%s%s%s", at ? " / " : "", ctrl ? "Ctrl+" : "", title);
		if (n < 0 || (size_t)n >= cap - at) break;
		at += (size_t)n;
	}
}

}}
