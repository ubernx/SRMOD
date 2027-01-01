#pragma once

// When a take starts, ends and is saved (spec D.1, D.6, D.7), and which held takes are deleted (R1 F18).
//
// Pure: standard library types only, no clock, no file, no allocation, nothing throws. The recorder calls On on
// the main thread for every event, with the settings as they are at that moment, and carries out the returned
// actions in the order in which TA_ lists them.

#include <stdint.h>

namespace srmd {

enum ETakeEvent
{
	TE_PROCESS_START,		// also when the consent that was missing then is given
	TE_RECORD_ON,			// srm_demos_record 1
	TE_RECORD_OFF,			// srm_demos_record 0
	TE_TIMER_START,
	TE_TIMER_RESET,			// also a reload of the timer's configuration; facts as they were before the reset
	TE_QUIT,				// clean end of the process; nothing is recorded afterwards
	TE_EDITOR_OPEN,
	TE_EDITOR_CLOSED,
	TE_TAS_SESSION,
	TE_TAS_SESSION_CLOSED,
	TE_DISK_LOW,
	TE_WRITE_ERROR,
	TE_SIZE_LIMIT,
	TE_SAVECURRENT,
	TE_DISCARD,
	TE_PLUGIN				// a plug-in of the demo editor is loaded: no take in the rest of this process
};

// Menus, level changes, quick loads, deaths and the final split have no event here: they never change the take.

enum ETakeAction
{
	TA_END = 1,				// close the running take with end_reason; it becomes a held take
	TA_SAVE_ENDED = 4,		// move the take that TA_END closed to the demos folder
	TA_START = 2,			// open a new take, after the two above and in the same frame
	TA_SNAPSHOT = 8,		// copy the running take as it is now to the demos folder; recording goes on
	TA_MOVE_HELD = 16,		// save the newest held take of this process
	TA_MOVE_OLD = 32,		// save the newest take of an earlier process
	TA_DELETE_HELD = 64,	// delete the newest held take of this process
	TA_RECORDING_OFF = 128,	// tell the player: nothing is recorded until srm_demos_record 1
	TA_NOTHING_TO_SAVE = 256,	// no demo to save, or for TE_DISCARD none to discard
	TA_DELETE_OLD = 512,	// delete the newest take of an earlier process
	TA_RESTART_FIRST = 1024	// tell the player: a take would start now, but only a new process records (TE_PLUGIN)
};

// The reason byte of the END block (spec E.8).
enum ETakeEndReason
{
	TER_NONE = 0,
	TER_STOP = 1,
	TER_QUIT = 2,
	TER_TIMER = 3,
	TER_EDITOR = 4,
	TER_DISK = 5,
	TER_WRITE_ERROR = 6,
	TER_SNAPSHOT = 7,
	TER_SIZE = 8,
	TER_TAS_SESSION = 9
};

struct STakeSettings
{
	int termination;			// 0, 1, 2; anything else counts as 1
	bool autorecord;
	uint32_t autosave_min_s;
};

struct STakeMachineFacts
{
	bool timer_running;			// a run is under way, also while the timer is paused or suspended
	bool timer_finished;
	uint64_t run_rta_us;		// only read when one of the two above is true
	// A take that this process ended, neither saved nor discarded nor deleted. It counts from the TA_END on, even
	// while the writer is still closing the file.
	bool held_take_exists;
	bool old_file_exists;		// a file of an earlier process in demos\_unsaved
};

// What one take holds of the run. In mode 0 a take can hold several runs: rta_us is the longest.
struct STakeRun
{
	bool has_run;				// the timer was running or finished at the start of the take, or started in it
	bool finished;				// a run reached its final split
	uint64_t rta_us;
};

struct STakeDecision
{
	uint32_t actions;			// TA_ bits
	uint8_t end_reason;			// for TA_END and TA_SNAPSHOT, else TER_NONE
	STakeRun run;				// of the take that TA_END or TA_SNAPSHOT is about, else empty
};

class CTakeMachine
{
public:
	CTakeMachine();
	STakeDecision On(ETakeEvent e, const STakeSettings& s, const STakeMachineFacts& f);
	bool Recording() const { return m_recording; }
	bool TakeHasRun() const { return m_run.has_run; }

private:
	void Note(const STakeMachineFacts& f);
	void End(STakeDecision& d, uint8_t reason, const STakeSettings& s);
	bool Start(STakeDecision& d);

	bool m_recording;
	bool m_off;				// stopped by hand, by the disk or by an error: only TE_RECORD_ON starts again
	bool m_quit;
	bool m_editor;			// no recording inside either editor
	bool m_tas_session;
	bool m_plugin;			// for good
	STakeRun m_run;			// of the running take
	bool m_finish_seen;		// the final split in the facts is no news: it was noted, or is older than the take
	bool m_finish_unsaved;	// a run finished in the running take and no snapshot was made since
};

// ---------------------------------------------------------------------------------------------
// The exclusive owner (C.3 point 4)
// ---------------------------------------------------------------------------------------------

enum EOwnerChange
{
	OC_REFUSED,				// another owner is set
	OC_QUIET,				// allowed; the takes do not notice
	OC_EVENT				// allowed, and an event for CTakeMachine
};

// What a change of the owner name means; nullptr: free. Two names are known: "srm_demos_browser", the browser of the
// demos, is neutral (a running take goes on), and "srm_demos_editor" is the editor with an open demo. The browser's
// owner may become the editor's without being freed first; every other set owner has to be freed. Any other name is a
// TAS session. 'e' is written for OC_EVENT only.
EOwnerChange OwnerChange(const char* from, const char* to, ETakeEvent& e);

// ---------------------------------------------------------------------------------------------
// Retention
// ---------------------------------------------------------------------------------------------

struct SHeldFile
{
	const wchar_t* path;	// only for the order of files with equal times; not null
	uint64_t bytes;
	uint64_t mtime;
	bool run_finished;
	uint32_t run_s;			// longest run in the take
	bool is_current;		// the newest held take of this process: never deleted
};

// Fills remove[i] for the files to delete when a new take starts. The running file must not be in the list.
// A take with a finished run or a run of at least min_s and one second is valuable. Of the others the newest
// keep_short stay (the current one counts among them). If the rest is larger than max_bytes, the oldest go
// first, every other take before a valuable one. Quadratic in count.
void Retention(const SHeldFile* files, int count, int keep_short, uint64_t max_bytes, uint32_t min_s, bool* remove);

}
