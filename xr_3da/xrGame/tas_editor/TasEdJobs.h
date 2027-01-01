#pragma once

// Start-state jobs and project files (spec 10.3, 21.8 P1, P4 to P7, P10, P12).
//
// A job makes a new project: it validates every answer first, then brings a game to the chosen start
// (an arrival point, an existing save, typed coordinates, the current position or a new game), waits
// until the actor rests, writes the project save (spec P2 name) and a new script in the
// application-data root, made by NewScript with start_zone a 0.2 m box around the actor of that save.
// A job that needs a running game is a session of a second kind (P1): it borrows and gives back what
// an editing session does, is the frame loop's host (Pass frames only) and the replayer's observer,
// answers the autostart decision point with "nothing" and takes it as its "level is ready" signal.
//
// The user's saves are never changed (plan 3, first global constraint): a job that makes the engine
// write <user>_autosave (a level change) or all.sav (a new game) first copies that file to
// "<name>.sav.tas_backup" (or writes "<name>.sav.tas_absent" when there was none) and puts it back
// when the job ends in any way; JobRestoreBackups puts back what a killed game left, at game start,
// and destroys nothing there: a file under the user's name is moved to "<name>.sav.tas_replaced"
// (numbered, never written over) first, unless it equals the copy byte for byte. A way back inside the
// process that fails is tried again on the next frames and at the job's end, and the job's last status
// says so; only while the job runs may it replace or delete, from the job's end on it goes the start's
// way. The browser and every game start tell from the disk while a ".tas_replaced" file lies there, while
// a save has every numbered name taken (nothing is moved then, the way back waits), and while a copy or a
// marker waits to be put back.
//
// ProjectDuplicate, ProjectRename and ProjectDelete write only script files under the
// application-data root and saves whose names start with "tas_".

#include "TasEdArrivals.h"

namespace tased {

enum EStartKind { eStartArrival = 0, eStartExistingSave, eStartCoordinates, eStartCurrentPosition, eStartNewGame };
struct SNewProject { string128 name; int script_type; string64 level_name; EStartKind start; SArrival arrival; string128 base_save; /* "" = running game, "*new" = new game */
                     Fvector position; float yaw_deg;
                     int reload;   /* tasg::EScriptReload of a level script: 0 none, 1 level_hardreload, 2 level_reload */ };

bool ProjectNameIsValid(LPCSTR name, string256& out_why);         // a-z, 0-9, _ ; 1 to 40 characters; no existing key
bool JobStart(const SNewProject& request, string256& out_error);  // validates everything first; then runs as a session of kind job
bool JobActive(); void JobStatus(string256& out_text);            // "loading base game", "changing level", "waiting for the actor to rest", "waiting for acceptance: ...", "saving", "done", "failed: ...", "cancelled"
bool ProjectDuplicate(LPCSTR script_key, LPCSTR new_name, string256& out_error);   // script and save copied, autostart off; on success out_error is empty or a note (the copy names a save it could not copy)
bool ProjectRename(LPCSTR script_key, LPCSTR new_name, string256& out_error);      // spec P10
bool ProjectDelete(LPCSTR script_key, string256& out_error);                       // script file and its project save; only modifiable files

// The engine's hooks and the guards of the editor's console (TasEdSession.cpp, TasEdConsole.cpp,
// GamePersistent.cpp, TasEdSaves.cpp).
bool JobEnded();                     // a job ran in this process and has ended (done or failed): "@wait editor job_done"
bool JobSaving();                    // the job itself saves the running game now: the guard of "save" lets it through
void JobOnQuit();                    // quit, disconnect or the application's end: the job fails and gives everything back
void JobOnForeignLoad();             // a load the job did not start
void JobOnLevelChange(LPCSTR changer_name);   // a level change requested while a job runs: not sent, the job fails
void JobRefused(LPCSTR reason);      // a "tas_editor_new" the console could not parse: the status when no job runs
void JobOnLevelDestroy();            // first statement of CLevel::~CLevel
bool JobSkipsIntro();                // the new game a job starts plays no intro video
void JobRestoreBackups();            // at game start, before anything else: puts back the user's files a job copied aside
bool JobSetAsideNotice(string1024& out_text);    // read from the disk: "<name>.sav.tas_replaced[N]" files lie in the saves folder, a save has all 99 numbered names taken, or (no job running) a copy or marker waits; the browser's line
void JobsOnFrame();                  // every frame: a way back that failed is tried again; the pictures of saves are followed (SavesOnFrame)
bool JobWaitsForAcceptance();        // the job shows the settled position and holds the world: "@wait editor job_accept"
bool JobAccept(string256& out_error);   // "tas_editor_job accept": the job saves the settled state
bool JobCancel(string256& out_error);   // "tas_editor_job cancel": the job ends without a save and gives everything back
void JobDevRestless(bool restless);  // "tas_editor_dev job_restless <0|1>": the rest test never passes (a test aid)
void JobDevPutBackFails(bool fails); // "tas_editor_dev job_putback_fail <0|1>": every way back inside the process fails (a test aid)

}
