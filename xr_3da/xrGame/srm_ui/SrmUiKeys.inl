// Definitions of SrmUiKeys.h. Compiled once per program: by the game module through
// SrmUiUnit.cpp, by a standalone tool through its only source file.

#include <ctype.h>
#include <string.h>
#include "SrmUiKeys.h"

namespace srmui {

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

const SActionInfo kNoAction = { "", "", false, false, "", "", false };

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

// The mouse buttons keep their roles: mouse1 and mouse3 are never bound, mouse2 only to look.
inline bool MouseRefused(const SActionInfo& action, const char* engine_name)
{
	if (!strcmp(engine_name, "mouse1") || !strcmp(engine_name, "mouse3")) return true;
	return !strcmp(engine_name, "mouse2") && !action.look;
}

inline int ActionById(const SActionTable& actions, const std::string& id)
{
	for (int a = 0; a < actions.count; ++a)
		if (SameWord(id.c_str(), actions.actions[a].id)) return a;
	return -1;
}

inline bool Fits(const SActionTable& actions, const SKeyTable& table) { return table.key.size() == (size_t)actions.count; }

}   // namespace keys_detail

const SActionInfo& ActionInfo(const SActionTable& actions, int a)
{
	if (a < 0 || a >= actions.count) return keys_detail::kNoAction;
	return actions.actions[a];
}

void DefaultKeys(const SActionTable& actions, SKeyTable& out)
{
	out.key.resize(actions.count);
	for (int a = 0; a < actions.count; ++a)
	{
		out.key[a][0] = actions.actions[a].default_primary;
		out.key[a][1] = actions.actions[a].default_secondary;
	}
}

void BindKey(const SActionTable& actions, SKeyTable& table, int a, int slot, const char* key_name)
{
	using namespace keys_detail;
	if (!Fits(actions, table) || a < 0 || a >= actions.count || slot < 0 || slot > 1) return;
	if (!key_name || !key_name[0]) { table.key[a][slot].clear(); return; }
	const char* name = KeyName(key_name);
	if (!name || Fixed(table, name) || MouseRefused(actions.actions[a], name)) return;
	// Within the set of this action (with Ctrl or without) the key leaves every other slot.
	for (int b = 0; b < actions.count; ++b)
		if (actions.actions[b].ctrl == actions.actions[a].ctrl)
			for (int s = 0; s < 2; ++s)
				if (table.key[b][s] == name) table.key[b][s].clear();
	table.key[a][slot] = name;
}

int ActionForKey(const SActionTable& actions, const SKeyTable& table, const char* key_name, bool ctrl_down)
{
	using namespace keys_detail;
	const char* name = KeyName(key_name);
	if (!name || !Fits(actions, table) || Fixed(table, name)) return -1;
	const bool ctrl_key = !strcmp(name, "kLCONTROL") || !strcmp(name, "kRCONTROL");   // not its own modifier
	for (int a = 0; a < actions.count; ++a)
		if (ctrl_key || actions.actions[a].ctrl == ctrl_down)
			if (table.key[a][0] == name || table.key[a][1] == name) return a;
	return -1;
}

bool ParseKeys(const SActionTable& actions, const std::string& file_text, SKeyTable& out)
{
	using namespace keys_detail;
	DefaultKeys(actions, out);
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
		const int a = ActionById(actions, word[0]);
		if (a < 0) continue;
		any = true;
		for (int slot = 0; slot < 2; ++slot)
		{
			const std::string& key = word[1 + slot];
			if (slot == 1 && words < 3) { out.key[a][1].clear(); continue; }
			if (SameWord(key.c_str(), kNone)) { out.key[a][slot].clear(); continue; }
			const char* name = KeyName(key.c_str());
			if (name) BindKey(actions, out, a, slot, name);    // anything else: the slot keeps its key
		}
	}
	if (!any) DefaultKeys(actions, out);
	return any;
}

std::string WriteKeys(const SActionTable& actions, const SKeyTable& table)
{
	std::string text = std::string("; ") + actions.file_title + ": action primary [secondary], key names as for bind\r\n";
	for (int a = 0; a < actions.count && keys_detail::Fits(actions, table); ++a)
	{
		text += actions.actions[a].id;
		text += ' ';
		text += table.key[a][0].empty() ? keys_detail::kNone : table.key[a][0];
		if (!table.key[a][1].empty()) { text += ' '; text += table.key[a][1]; }
		text += "\r\n";
	}
	return text;
}

}
