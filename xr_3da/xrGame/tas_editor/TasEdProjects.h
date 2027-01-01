#pragma once

// Projects (spec 10.1, 10.2, R10, P2): a project is a collected script plus the save its save_name
// names. ProjectList derives a status for every collected script with the replayer's own zone test
// (TASEdZoneContains) and level key (tasg::NormalizeLevelKey). The status is a prediction: the
// replayer tests the actor's position after a physics step, not the saved one.
//
// The functions that change a project write the script file through the document of the editor
// (ParseScript, ApplyEdit with eEditSetHeader, WriteScript), which keeps every other line of the
// file, and reload the script library afterwards. A file that cannot be written, or whose text the
// document does not write back byte for byte, is refused with the reason.

#include <string>
#include <vector>
#include "../../TASReplayerEditor.h"
#include "TasEdSaves.h"

namespace tased {

enum EProjectStatus { eProjReady = 0, eProjStartMismatch, eProjWrongLevel, eProjNoSave, eProjSaveMissing, eProjSaveInvalid, eProjReadOnlySyntax };

struct SProject {
	STASEdScriptInfo script;
	EProjectStatus status;
	string256 status_text;      // a sentence for the user; empty for ready
	SSaveInfo save;             // the save save_name names, as SaveRead gives it
	bool active;                // autostart is on
	string128 other_active;     // keys of the other active level scripts of the level whose start zone contains this script's start, comma separated
	bool has_stored_verify;     // [editor] verified_hash is present and verified_save is the hash of the save's bytes
	float stored_finish_seconds;// [editor] verified_finish (a tick) times the tick length of verified_env, -1 when absent or without verified_hash
	bool stored_lockstep_only;  // [editor] verified_env ends with " nolockstep": the verification holds for the lockstep replay only
	u32 node_count;             // nodes of the script, 0 when it cannot be parsed
	string256 also_starts;      // keys of the other scripts the autostart would start with this one from its start, separated by spaces (the list of CSession::AlsoAutostarts)
	u32 also_starts_count;      // how many keys also_starts holds
	bool override_older;        // the script is an override (script.overrides) whose last write time is older than that of the config-folder file it hides
	string_path hidden_path;    // the config-folder file an override hides; empty for a script that hides nothing
};

LPCSTR ProjectStatusName(EProjectStatus status);   // ready, start_mismatch, wrong_level, no_save, save_missing, save_invalid, read_only_syntax
void ProjectList(xr_vector<SProject>& out);        // every collected script with its status (spec 10.1)
bool ProjectAssignSave(LPCSTR script_key, LPCSTR source_save, string256& out_error);   // copies the source to the project save and writes save_name; a copy empties the stored verification
void ProjectsForgetVerification(LPCSTR save_name);                                      // after that save was written again: the stored verification of every script of the editor's folder that names it is emptied unless verified_save names its bytes now
bool ProjectFixStartZone(LPCSTR script_key, string256& out_error);                      // moves start_zone to a 0.2 m box around the save's actor position
bool ProjectSetActive(LPCSTR script_key, string256& out_error);                         // autostart on for it, off for the other level scripts whose start zone contains its start (spec R10)
bool ProjectCreateScript(LPCSTR name, int script_type, LPCSTR level_name, LPCSTR save_name, string256& out_error, int reload = 0);   // a new script in the application-data root from NewScript, start_zone around the save's actor (TasEdJobs.h); reload: tasg::EScriptReload of a level script, written as script_type level_hardreload or level_reload
bool ProjectWriteTarget(const STASEdScriptInfo& info, std::string& out_path, std::string* out_error);   // the file a change of that script is written to: its own file under the application-data root, else (the game's config folder, never written) the file of the same key under that root, an override; false with the reason when that file cannot be written, and for a config-folder script also when any file lies at the override path (the library did not take it, so it is kept). The script's present text is the file info.path names.
bool ProjectReadFile(LPCSTR path, std::string& out);                                    // the file's bytes; false when it cannot be opened
void ProjectNamedSaves(std::vector<std::string>& out);                                  // the save_name values (lower case) of every file of the script roots that can name a save: collected, rejected, hidden by an override
u32 ProjectAlsoAutostarts(LPCSTR own_key, int own_type, LPCSTR level_key, const float start[3], std::string& out_names);   // the other scripts the autostart would start with a script of that key, type and level from that start (spec 7.7, R10): keys separated by spaces, and their count

}
