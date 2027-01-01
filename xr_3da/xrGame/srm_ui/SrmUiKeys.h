#pragma once

// An editor's own key table: actions with two key slots each, key names as the engine's bind command
// spells them (the table in xr_3da/xrGame/xr_level_controller.cpp). The caller owns the list of
// actions (SActionTable) and gives it to every function; an action is its index in that list.
// Definitions are in SrmUiKeys.inl.
//
// Actions with Ctrl and actions without are two sets: within a set a key belongs to one action and
// binding it again moves it; the same key may do one action alone and another with Ctrl. Esc
// (kESCAPE) and the console key (SKeyTable::console_key, kGRAVE unless the game says otherwise)
// are fixed and cannot be bound. The mouse buttons have fixed roles: mouse1 and mouse3 cannot be
// bound, mouse2 only to the action marked look. The file is one line
// "action primary [secondary]" per action, "none" for an empty primary slot; ';' and '#' start
// comments.

#include <array>
#include <string>
#include <vector>

namespace srmui {

struct SActionInfo { const char* id; const char* title; bool ctrl; bool hold; const char* default_primary; const char* default_secondary; bool look; };   // key names as the game's bind command uses them (kW, kSPACE, mouse2, ...); look: the action that may have mouse2
struct SActionTable { const SActionInfo* actions; int count; const char* file_title; };   // ids are single words, different in any case; file_title: the comment on the first line of the key file, one line
const SActionInfo& ActionInfo(const SActionTable& actions, int a);  // an action out of range has an empty description
// Made by DefaultKeys or ParseKeys: one entry of key for each action. With a table of another size BindKey does nothing and ActionForKey finds nothing.
struct SKeyTable { std::vector<std::array<std::string, 2> > key; std::string console_key = "kGRAVE"; };   // console_key: the engine name of the key bound to the console; not part of the key file

void DefaultKeys(const SActionTable& actions, SKeyTable& out);      // leaves console_key alone
// Starts from the defaults. FALSE when the text holds no binding at all; out then holds the defaults.
bool ParseKeys(const SActionTable& actions, const std::string& file_text, SKeyTable& out);       // lines "action primary [secondary]"; unknown actions and names are skipped
std::string WriteKeys(const SActionTable& actions, const SKeyTable& table);
// key_name in any case; 0 or "" empties the slot; an unknown name, slot or action changes nothing.
// Refused: kESCAPE, table.console_key, mouse1, mouse3, and mouse2 for every action that is not marked look.
void BindKey(const SActionTable& actions, SKeyTable& table, int a, int slot, const char* key_name);   // a key belongs to one action of the group: binding moves it; Esc and the console key are refused
// A Ctrl key bound to an action does it whatever ctrl_down says.
int  ActionForKey(const SActionTable& actions, const SKeyTable& table, const char* key_name, bool ctrl_down);   // -1 when none; actions with ctrl need it, the others must not have it

}
