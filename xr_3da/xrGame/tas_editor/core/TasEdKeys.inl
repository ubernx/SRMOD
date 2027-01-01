// Definitions of TasEdKeys.h. Compiled once per program: by the game module through
// TasEdFrontendUnit.cpp, by a standalone tool through its only source file.

#include <ctype.h>
#include <string.h>
#include "TasEdKeys.h"

namespace tased {

namespace keys_detail {

// The key names of the engine's bind command: the name column of keyboards[] in
// xr_3da/xrGame/xr_level_controller.cpp, in its order.
const char* const kKeyNames[] = {
	"kESCAPE", "k1", "k2", "k3", "k4", "k5", "k6", "k7", "k8", "k9", "k0", "kMINUS", "kEQUALS", "kBACK", "kTAB", "kQ", "kW", "kE", "kR", "kT", "kY",
	"kU", "kI", "kO", "kP", "kLBRACKET", "kRBRACKET", "kRETURN", "kLCONTROL", "kA", "kS", "kD", "kF", "kG", "kH", "kJ", "kK", "kL", "kSEMICOLON",
	"kAPOSTROPHE", "kGRAVE", "kLSHIFT", "kBACKSLASH", "kZ", "kX", "kC", "kV", "kB", "kN", "kM", "kCOMMA", "kPERIOD", "kSLASH", "kRSHIFT", "kMULTIPLY",
	"kLMENU", "kSPACE", "kCAPITAL", "kF1", "kF2", "kF3", "kF4", "kF5", "kF6", "kF7", "kF8", "kF9", "kF10", "kNUMLOCK", "kSCROLL", "kNUMPAD7", "kNUMPAD8",
	"kNUMPAD9", "kSUBTRACT", "kNUMPAD4", "kNUMPAD5", "kNUMPAD6", "kADD", "kNUMPAD1", "kNUMPAD2", "kNUMPAD3", "kNUMPAD0", "kDECIMAL", "kF11", "kF12",
	"kF13", "kF14", "kF15", "kKANA", "kCONVERT", "kNOCONVERT", "kYEN", "kNUMPADEQUALS", "kCIRCUMFLEX", "kAT", "kCOLON", "kUNDERLINE", "kKANJI", "kSTOP",
	"kAX", "kUNLABELED", "kNUMPADENTER", "kRCONTROL", "kNUMPADCOMMA", "kDIVIDE", "kSYSRQ", "kRMENU", "kHOME", "kUP", "kPRIOR", "kLEFT", "kRIGHT", "kEND",
	"kDOWN", "kNEXT", "kINSERT", "kDELETE", "kLWIN", "kRWIN", "kAPPS", "kPAUSE", "mouse1", "mouse2", "mouse3" };
const int kKeyCount = (int)(sizeof(kKeyNames) / sizeof(kKeyNames[0]));

const char kEscape[] = "kESCAPE";
const char kNone[] = "none";                     // an empty primary slot in the file

// Defaults: spec 15 and spec 21.7 X12, in the order of EEditorAction; the camera bookmarks of plan 3 Task 24 last.
const SActionInfo kActions[eActCount] = {
	{ "fly_forward", "Fly forward", false, true, "kW", "" },
	{ "fly_back", "Fly back", false, true, "kS", "" },
	{ "fly_left", "Fly left", false, true, "kA", "" },
	{ "fly_right", "Fly right", false, true, "kD", "" },
	{ "fly_up", "Fly up", false, true, "kE", "" },
	{ "fly_down", "Fly down", false, true, "kQ", "" },
	{ "fly_fast", "Fly fast", false, true, "kLSHIFT", "" },
	{ "look", "Look", false, true, "mouse2", "" },
	{ "focus", "Focus selection", false, false, "kF", "" },
	{ "camera_free", "Free camera", false, false, "k1", "" },
	{ "camera_follow", "Follow camera", false, false, "k2", "" },
	{ "camera_first_person", "First person camera", false, false, "k3", "" },
	{ "camera_top", "Top camera", false, false, "k4", "" },
	{ "toggle_snap", "Toggle snapping", false, false, "kG", "" },
	{ "next_snap", "Next snap mode", false, false, "kH", "" },
	{ "toggle_outline", "Toggle outline", false, false, "kO", "" },
	{ "toggle_inspector", "Toggle inspector", false, false, "kI", "" },
	{ "toggle_stats", "Toggle statistics", false, false, "kU", "" },
	{ "toggle_palette", "Toggle palette", false, false, "kP", "" },
	{ "hide_panels", "Hide all panels", false, false, "kTAB", "" },
	{ "play_pause", "Play or pause", false, false, "kSPACE", "" },
	{ "step_forward", "Step forward", false, false, "kRIGHT", "" },
	{ "step_back", "Step back", false, false, "kLEFT", "" },
	{ "step10_forward", "Step 10 forward", false, false, "kUP", "" },
	{ "step10_back", "Step 10 back", false, false, "kDOWN", "" },
	{ "next_node", "Next node", false, false, "kNEXT", "" },
	{ "prev_node", "Previous node", false, false, "kPRIOR", "" },
	{ "to_start", "To start", false, false, "kHOME", "" },
	{ "to_end", "To end", false, false, "kEND", "" },
	{ "live_run", "Live run", false, false, "kF5", "" },
	{ "delete", "Delete", false, false, "kDELETE", "" },
	{ "undo", "Undo", true, false, "kZ", "" },
	{ "redo", "Redo", true, false, "kY", "" },
	{ "save", "Save", true, false, "kS", "" },
	{ "copy", "Copy", true, false, "kC", "" },
	{ "paste", "Paste", true, false, "kV", "" },
	{ "duplicate", "Duplicate", true, false, "kD", "" },
	{ "insert_gate", "Insert gate", false, false, "kT", "" },
	{ "insert_timer", "Insert timer", false, false, "kY", "" },
	{ "add_jump", "Add jump", false, false, "kJ", "" },
	{ "add_strafe_jump", "Add strafe jump", false, false, "kK", "" },
	{ "toggle_strafebot", "Toggle strafebot", false, false, "kB", "" },
	{ "toggle_forward", "Toggle forward", false, false, "kNUMPAD8", "" },
	{ "toggle_back", "Toggle back", false, false, "kNUMPAD5", "" },
	{ "toggle_left", "Toggle left", false, false, "kNUMPAD4", "" },
	{ "toggle_right", "Toggle right", false, false, "kNUMPAD6", "" },
	{ "yaw_fine_minus", "Yaw fine minus", false, false, "kCOMMA", "" },
	{ "yaw_fine_plus", "Yaw fine plus", false, false, "kPERIOD", "" },
	{ "yaw_coarse_minus", "Yaw coarse minus", false, false, "kLBRACKET", "" },
	{ "yaw_coarse_plus", "Yaw coarse plus", false, false, "kRBRACKET", "" },
	{ "timer_minus", "Timer minus one tick", false, false, "kSUBTRACT", "" },
	{ "timer_plus", "Timer plus one tick", false, false, "kADD", "" },
	{ "stop_return", "Stop and return", false, false, "kBACK", "" },
	{ "play_from_selection", "Play from selection", false, false, "kRETURN", "" },
	{ "loop_selection", "Loop selection", false, false, "kL", "" },
	{ "verify", "Verify", false, false, "kF6", "" },
	{ "select_all", "Select all", true, false, "kA", "" },
	{ "camera_bookmark_1", "Camera bookmark 1", false, false, "kF1", "" },
	{ "camera_bookmark_2", "Camera bookmark 2", false, false, "kF2", "" },
	{ "camera_bookmark_3", "Camera bookmark 3", false, false, "kF3", "" },
	{ "camera_bookmark_4", "Camera bookmark 4", false, false, "kF4", "" },
	{ "save_camera_bookmark_1", "Save camera bookmark 1", true, false, "kF1", "" },
	{ "save_camera_bookmark_2", "Save camera bookmark 2", true, false, "kF2", "" },
	{ "save_camera_bookmark_3", "Save camera bookmark 3", true, false, "kF3", "" },
	{ "save_camera_bookmark_4", "Save camera bookmark 4", true, false, "kF4", "" } };

const SActionInfo kNoAction = { "", "", false, false, "", "" };

inline bool SameWord(const char* a, const char* b)
{
	for (; *a && *b; ++a, ++b)
		if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
	return *a == *b;
}

// The engine's spelling of a key name given in any case, or 0.
inline const char* KeyName(const char* name)
{
	if (!name) return 0;
	for (int i = 0; i < kKeyCount; ++i)
		if (SameWord(name, kKeyNames[i])) return kKeyNames[i];
	return 0;
}

// Esc and the console key belong to nobody.
inline bool Fixed(const SKeyTable& table, const char* engine_name) { return !strcmp(engine_name, kEscape) || SameWord(engine_name, table.console_key.c_str()); }

// The mouse buttons keep their roles (spec X12): mouse1 and mouse3 are never bound, mouse2 only to Look.
inline bool MouseRefused(int action, const char* engine_name)
{
	if (!strcmp(engine_name, "mouse1") || !strcmp(engine_name, "mouse3")) return true;
	return !strcmp(engine_name, "mouse2") && action != eActLook;
}

inline int ActionById(const std::string& id)
{
	for (int a = 0; a < eActCount; ++a)
		if (SameWord(id.c_str(), kActions[a].id)) return a;
	return -1;
}

}   // namespace keys_detail

const SActionInfo& ActionInfo(EEditorAction a)
{
	if (a < 0 || a >= eActCount) return keys_detail::kNoAction;
	return keys_detail::kActions[a];
}

void DefaultKeys(SKeyTable& out)
{
	for (int a = 0; a < eActCount; ++a)
	{
		out.key[a][0] = keys_detail::kActions[a].default_primary;
		out.key[a][1] = keys_detail::kActions[a].default_secondary;
	}
}

void BindKey(SKeyTable& table, EEditorAction a, int slot, const char* key_name)
{
	using namespace keys_detail;
	if (a < 0 || a >= eActCount || slot < 0 || slot > 1) return;
	if (!key_name || !key_name[0]) { table.key[a][slot].clear(); return; }
	const char* name = KeyName(key_name);
	if (!name || Fixed(table, name) || MouseRefused(a, name)) return;
	// Within the set of this action (with Ctrl or without) the key leaves every other slot.
	for (int b = 0; b < eActCount; ++b)
		if (kActions[b].ctrl == kActions[a].ctrl)
			for (int s = 0; s < 2; ++s)
				if (table.key[b][s] == name) table.key[b][s].clear();
	table.key[a][slot] = name;
}

int ActionForKey(const SKeyTable& table, const char* key_name, bool ctrl_down)
{
	using namespace keys_detail;
	const char* name = KeyName(key_name);
	if (!name || Fixed(table, name)) return -1;
	const bool ctrl_key = !strcmp(name, "kLCONTROL") || !strcmp(name, "kRCONTROL");   // not its own modifier
	for (int a = 0; a < eActCount; ++a)
		if (ctrl_key || kActions[a].ctrl == ctrl_down)
			if (table.key[a][0] == name || table.key[a][1] == name) return a;
	return -1;
}

bool ParseKeys(const std::string& file_text, SKeyTable& out)
{
	using namespace keys_detail;
	DefaultKeys(out);
	bool any = false;
	size_t pos = 0;
	while (pos < file_text.size())
	{
		size_t end = file_text.find('\n', pos);
		if (end == std::string::npos) end = file_text.size();
		std::string line = file_text.substr(pos, end - pos);
		pos = end + 1;
		const size_t comment = line.find_first_of(";#");
		if (comment != std::string::npos) line.erase(comment);
		// The first three words; what follows them is ignored.
		std::string word[3];
		int words = 0;
		size_t i = 0;
		while (words < 3)
		{
			while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) ++i;
			if (i >= line.size()) break;
			const size_t start = i;
			while (i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '\r') ++i;
			word[words++] = line.substr(start, i - start);
		}
		if (words < 2) continue;                                     // no key named: not a binding
		const int a = ActionById(word[0]);
		if (a < 0) continue;
		any = true;
		for (int slot = 0; slot < 2; ++slot)
		{
			const std::string& key = word[1 + slot];
			if (slot == 1 && words < 3) { out.key[a][1].clear(); continue; }
			if (SameWord(key.c_str(), kNone)) { out.key[a][slot].clear(); continue; }
			const char* name = KeyName(key.c_str());
			if (name) BindKey(out, (EEditorAction)a, slot, name);    // anything else: the slot keeps its key
		}
	}
	if (!any) DefaultKeys(out);
	return any;
}

std::string WriteKeys(const SKeyTable& table)
{
	std::string text = "; TAS editor key bindings: action primary [secondary], key names as for bind\r\n";
	for (int a = 0; a < eActCount; ++a)
	{
		text += keys_detail::kActions[a].id;
		text += ' ';
		text += table.key[a][0].empty() ? keys_detail::kNone : table.key[a][0];
		if (!table.key[a][1].empty()) { text += ' '; text += table.key[a][1]; }
		text += "\r\n";
	}
	return text;
}

}
