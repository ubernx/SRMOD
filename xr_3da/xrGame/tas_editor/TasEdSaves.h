#pragma once

// Saved games for the editor (spec 10.1, 10.2, P2, P3, P4, P11; research map 07, section 3).
//
// Reading: the editor's own reader opens the file from the disk and checks every length and count
// it reads against what is left of the file before using it: the length, the unpacked size, the
// compressed stream (an LZO decoder that checks both buffers), the chunk lengths, the ALife version
// chunk, the class and id of the first object (the actor), the game vertex and the level id. A file
// that fails a check gives valid = false and a problem a user can read; nothing of the engine that
// asserts (CSavedGameWrapper, IReader, NET_Packet, F_entity_Create) sees the file. Results are cached
// by name, size and time; a writer drops the entry of the save it writes (SaveForget).
//
// Writing: the editor writes only saves whose names start with "tas_" (project saves and test
// saves), never a save of the user's: SaveCopy writes only such targets, SaveDelete deletes only
// such names, and every name is checked to stay inside the saves folder. Project saves get a fixed
// old file time (P11). SaveCurrentGameAs saves the running game and is refused while an editing
// session is open.

namespace tased {

struct SSaveInfo {
	string128 name;          // without ".sav", lower case as on the disk
	bool valid;              // every check passed; the fields below are set only then (file_time, file_size whenever the file exists)
	string128 problem;       // why it is not valid, readable by a user
	string64 level_name;     // the level of the actor's game vertex: the level the save boots
	u32 level_id;
	Fvector position;        // the actor's o_Position
	float yaw, pitch;        // the actor's o_torso yaw and pitch in radians, as the save stores them
	u64 game_time;           // ALife game time in ms
	float health;
	u32 file_time;           // last write time of the .sav, seconds since 1970 (UTC)
	u32 file_size;
	bool is_project_save;    // the name starts with "tas_"
	bool refused_source;     // <user>_quicksave or <user>_autosave (SaveNameIsRefused)
	bool hashed;             // the file was read whole: bytes_hash is set
	unsigned bytes_hash;     // FNV-1a over the file's bytes, as SaveBytesHash gives it (the verified_save of a stored verification)
	// The space restrictors of the object chunk (plan 2026-12-05 tas-editor-hardreload-boot, H1; the layout tools/sav_probe.py reads):
	// dead_restrictors counts those whose client data starts with an empty logic header (four printable stringZ, the first,
	// ini_filename, empty), the restrictors of a level_hardreload's dead save. objects_read: every record of the object chunk was
	// walked; when FALSE the counts are 0 (the save stays valid: the actor is read on its own).
	// restrictors and dead_restrictors count only the restrictors on the actor's level (their game vertex's level is level_id;
	// design 2026-12-05-tas-editor-entry-credit, S7): a raw autosave holds dead restrictors of other levels (sarcstart 188).
	bool objects_read;
	u32 object_count;
	u32 restrictors;
	u32 dead_restrictors;
	// A raw level-change autosave (design 2026-12-05-tas-editor-entry-credit, S1, rule R of core/TasEdSaveEntry.h): some
	// level_changer's destination is the actor's spawn (graph vertex, o_Position, o_Angle bit for bit; entry_changer its name)
	// AND the actor binder's weather level (binder_level, "" when it does not read) is another level than level_name. Anything
	// unreadable: FALSE.
	bool level_change_entry;
	string64 entry_changer;
	string64 binder_level;
};

bool SaveExists(LPCSTR name);                                           // <saves>\<name>.sav exists on the disk (not the file system's index)
bool SaveRead(LPCSTR name, SSaveInfo& out);                             // never asserts; caches by name, size and time; returns out.valid
void SaveList(xr_vector<SSaveInfo>& out, bool include_project_saves);   // rescans the saves folder first; sorted by name; a session's boot save (SaveIsBootName) is not listed unless a script file names it
bool SaveNameIsRefused(LPCSTR name);                                    // <user>_quicksave, <user>_autosave: by name, and for a save that exists by its file (a short name or a hard link of one of them)
void SaveRefusedSentence(LPCSTR name, string256& out);                  // the one sentence that refuses such a save as a project save (plan 1 Task 8)
void SaveMakeProjectName(LPCSTR script_key, string128& out);            // spec P2; free on the disk and among the save_name values of every script file (ProjectNamedSaves); never a boot name (SaveIsBootName)
// The private dead save of a level_hardreload session's boot (plan 2026-12-05 tas-editor-hardreload-boot, H2, H4):
// tas_hr_<key>, the key lower case with every character other than a-z, 0-9 and _ as _, never a name a script file names
// (ProjectNamedSaves; _2, _3 .. then). The save browser lists (SaveList) never show a name SaveIsBootName names.
// The private live save of a level_reload session's boot (design 2026-12-06-tas-editor-softreload-boot, S7) is the same with
// the prefix tas_sr_ (c_boot_prefix_soft).
const char* const c_boot_prefix_hard = "tas_hr_";
const char* const c_boot_prefix_soft = "tas_sr_";
void SaveMakeBootName(LPCSTR script_key, string128& out, LPCSTR prefix = c_boot_prefix_hard);
bool SaveIsBootName(LPCSTR name);                                       // the name starts with tas_hr_ or tas_sr_ (any case)
bool SaveMakePrivate(LPCSTR name);                                      // a boot save just written: the fixed old file time of a project save (P11), its picture removed when it comes; FALSE: the time was not set
bool SaveCopy(LPCSTR source, LPCSTR target, string256& out_error, bool engine_written = false);      // .sav and .dds, fixed old file time on the target, rescan; refuses a source SaveNameIsRefused names; through temporary files and renames: whole or not at all; engine_written: the source is the user's quicksave or autosave that a start-state job of a reload type made the engine write and copied aside first (TasEdJobs.cpp): the refusal of SaveNameIsRefused does not apply
bool SaveCurrentGameAs(LPCSTR target, string256& out_error);            // refreshes the actor's server entity, saves, reads back, compares the position (spec P4); over a save that exists the engine writes another name first; a failure removes what the engine wrote
bool SaveDelete(LPCSTR name, string256& out_error);                     // only names starting with tas_; the picture only with its save; a picture the engine is still to write for it is not followed any more
bool SaveKeepAside(LPCSTR name, LPCSTR suffix, string128& out_kept, string256& out_error);  // copies <saves>\<name>.sav to <name><suffix>.sav (<name><suffix>_<n>.sav when that exists; .sav only, nothing replaced); out_kept: the name without .sav (assign_save's .before_adopt, plan 2026-12-03-tas-loot-live-vs-true W3)
bool SaveBytesHash(LPCSTR name, unsigned& out_hash);                           // FNV-1a over the bytes of <saves>\<name>.sav as the file is now; false when it cannot be read
bool FilesSameBytes(LPCSTR path_a, LPCSTR path_b);                      // both files read whole, in pieces, and equal byte for byte (SaveCopy's read-back, a job's way back)
void SaveForget(LPCSTR name);                                           // drops the cached reading of a save: every writer of a tas_ save calls it, since project saves share one file time
void SaveRescan();                                                      // the file system's index of the saves folder is read again
void SavesOnFrame();                                                    // every frame (JobsOnFrame): the picture the engine writes after a save is kept, moved or removed as its save was; followed for 10 s of frames at most, and not once its save is copied over or deleted

}
