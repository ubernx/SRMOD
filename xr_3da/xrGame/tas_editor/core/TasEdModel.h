#pragma once

// The editor model: everything the front end (panels, world layer, shell) reads and asks of an
// editing session, as an abstract interface. The game module implements it on the session; the
// standalone tests and the preview tool implement it on a fake (xr_3da/tests/tas_fake_model.h).
// Ticks are indices into the predicted path: 0 is the start tick. Statuses follow spec 11.6 and
// amendment X3 (two chips: prediction and verification).

#include <climits>
#include <string>
#include <vector>
#include "TasEdDocument.h"
#include "TasEdPath.h"
#include "TasEdProjectile.h"
#include "TasEdStatus.h"

namespace tased {

struct SStatusView { EPathStatus status; unsigned tick; EHorizon horizon; std::string reason; unsigned simulated_percent; unsigned unvouched_from; /* UINT_MAX when none */
                     EVerifyStatus verify; unsigned verify_tick; std::string verify_reason;
                     bool verify_fast = false;        // the verdict came from a live run at the fast pace (shown as "(fast pace)")
                     bool verify_blast = false;       // a VERIFIED kind within blast spread (shown as "(within blast spread)"; design 2026-12-08-tas-grenade-prediction, N18)
                     // The document's text waits for a drag's end before it runs (a drag the session would
                     // re-run by reload): no sample and no verdict belongs to it, whatever the rest says.
                     // The chips say that the path waits for the drag's end, and what they said before comes
                     // back with the run.
                     bool held = false;
                     // The live tick on which the last live run met a level changer and ended there (its last
                     // sample), -1 when it did not or no live run is kept. The live samples carry no changer
                     // notice: this is the live contact of spec X14 (ChangerContact).
                     int live_changer_tick = -1;
                     // The live tick on which the last live run was answered No at a level changer (-1 none) and
                     // whether that changer had no reject point. A live sample carries no notice, so the statistics
                     // tile reads these.
                     int live_reject_tick = -1; bool live_reject_stays = false;
                     std::string unvouched_reason; }; // the reason of the notice at unvouched_from in words (NoticeReason, core/TasEdPath.h), UTF-8; empty when none
// tail_covered: FALSE when the game outside the editor gives lockstep back after the script's last cell
// (tas_lockstep 0 with tas_lockstep_auto, or no lockstep at all): the path after FinishTick() is then
// not a path the game outside replays, and the verification does not cover it (spec R13, review B-18).
struct SInfoView { std::string script_key, level_name, save_name; int script_type; bool early_start; int lockstep; float tick_seconds; bool read_only;
                   std::vector<std::string> warnings;          // for example "also autostarts: bar_route_b"
                   bool tail_covered = true; };
// The file an export name stands for (IEditorModel::ExportLookup): folder is the export folder (with its
// trailing backslash), file the file name ExportFileName made of the name, path folder + file; exists: a
// file, or a folder (then refused), of that name is there already; error: why the name is refused ("" when
// it is not).
struct SExportView { std::string folder, file, path; bool exists = false; std::string error; };
// The longest stem (the name without its ".ltx") an export file name has.
const int kExportStemMax = 60;
// The file name an export name stands for: spaces at both ends dropped, ".ltx" appended unless the name
// ends in it (any case, kept as typed); the stem has 1 to kExportStemMax characters of A-Z a-z 0-9 _ - .,
// does not begin or end with a dot, and its part before the first dot is not a name Windows keeps for a
// device. FALSE with the reason in out_error (and out_file empty) when the name is refused. No IO.
inline bool ExportFileName(const std::string& typed, std::string& out_file, std::string& out_error)
{
	out_file.clear();
	out_error.clear();
	size_t b = 0, e = typed.size();
	while (b < e && typed[b] == ' ') ++b;
	while (e > b && typed[e - 1] == ' ') --e;
	std::string name = typed.substr(b, e - b);
	if (name.empty()) { out_error = "the name is empty"; return false; }
	std::string stem = name;
	bool has_ext = false;
	if (name.size() >= 4)
	{
		std::string tail = name.substr(name.size() - 4);
		for (size_t i = 0; i < tail.size(); ++i) tail[i] = (char)tolower((unsigned char)tail[i]);
		has_ext = tail == ".ltx";
	}
	if (has_ext) stem = name.substr(0, name.size() - 4);
	bool chars_ok = !stem.empty() && stem.size() <= (size_t)kExportStemMax;
	for (size_t i = 0; chars_ok && i < stem.size(); ++i)
	{
		const char ch = stem[i];
		chars_ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
	}
	if (!chars_ok) { out_error = "the name must have 1 to " + std::to_string((long long)kExportStemMax) + " characters of A-Z, a-z, 0-9, _, - and . before .ltx"; return false; }
	if (stem[0] == '.' || stem[stem.size() - 1] == '.') { out_error = "the name must not begin or end with a dot"; return false; }
	std::string base = stem.substr(0, stem.find('.'));
	for (size_t i = 0; i < base.size(); ++i) base[i] = (char)tolower((unsigned char)base[i]);
	bool device = base == "con" || base == "prn" || base == "aux" || base == "nul";
	if (base.size() == 4 && (base.compare(0, 3, "com") == 0 || base.compare(0, 3, "lpt") == 0) && base[3] >= '1' && base[3] <= '9') device = true;
	if (device) { out_error = "'" + base + "' is a name Windows keeps for a device"; return false; }
	out_file = has_ext ? name : name + ".ltx";
	return true;
}
// The default export name for a level: the level name lower-cased, every character ExportFileName
// refuses replaced by '_', "script" when empty, then "-export.ltx".
inline std::string ExportDefaultName(const std::string& level_name)
{
	std::string stem;
	for (size_t i = 0; i < level_name.size(); ++i)
	{
		const char ch = (char)tolower((unsigned char)level_name[i]);
		const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
		stem += ok ? ch : '_';
	}
	if (stem.empty()) stem = "script";
	return stem + "-export.ltx";
}
// The strafebot's own summary of one jump of the predicted path (spec 13 Jumps): the ticks it steered
// (indices into the path), its side and its statistics.
struct SBotJumpView { unsigned tick_start, tick_end; int side; unsigned kicks, mismatches; float max_velocity_error; };
// One throw of the predicted path (design 2026-11-27-tas-fire-zoom-prediction, 5.3): its record and its flight, which
// the model makes once per record and track length from the record's simulated track (core/TasEdProjectile.h,
// BuildFlight; design 2026-11-27-tas-physics-prediction, 6.2).
struct SThrowView { SThrow t; SFlight f; };
struct SSettingView { std::string id, label; std::vector<std::string> choices; int current; };   // one setting of IEditorModel::SettingGet
// One shape of a level changer in world space, as the game's contact test (CCF_Shape::ContactSphere)
// places it: a box is its centre and three half-axis vectors (radius 0); a sphere is its centre and
// radius, with the axes the radius along the world axes (the cube around it).
struct SLevelChangerShape { bool sphere; float center[3], axis_x[3], axis_y[3], axis_z[3]; float radius; };
// A level changer: its name, the level it leads to and every shape of it (at least one).
struct SLevelChangerView { std::string name, destination; std::vector<SLevelChangerShape> shapes; };

// The revisions, which the front end's caches rest on (the world layer's row facts, path index,
// jump pills, level changer views and disc layout; the panels' rows):
// - DocumentRevision changes with every change of Document(): an edit, undo, redo, a recovery copy
//   taken, and a quiet change (the header or [editor] values a save writes, a camera bookmark). The
//   model does not watch the script file: a change made to it outside the editor is found by the next
//   save, which is then refused (OutsideChanged) until the user saves over it (SaveOver).
// - PathRevision changes with every change of the predicted samples (SampleCount, Sample).
// - The live path only grows during a run; a new run starts again from its first sample (the front
//   end tells it by LiveSampleCount and that sample).
// - LevelChanger(i) stays the same while LevelChangerCount and PathRevision do.
// - Status, Playhead and Playing are read every frame and need no revision.
// A model that breaks this promise gets stale drawing, never a crash: cached items and ticks are
// checked against the document and the path before they are used.
// CShellModel (ui/TasEdShell.h) forwards every function of this interface by hand, so a function added here must be forwarded there.
class IEditorModel {
public:
	virtual ~IEditorModel() {}
	virtual const SDocument& Document() const = 0;
	virtual unsigned DocumentRevision() const = 0;
	virtual bool Apply(const SEdit& edit, std::string* out_error = 0) = 0;       // undoable; triggers re-simulation
	virtual void BeginEditGroup() = 0; virtual void EndEditGroup() = 0;          // a drag: one undo step
	// Ends the open group and puts the document back to the state at its BeginEditGroup. Required of
	// every model: the cancelled group leaves neither an undo step nor a redo step, and the redo
	// history is again the one from before the group. The shell's selection of every history step
	// (CShellModel) is right only then; ending the group and undoing it is not enough, because that
	// leaves the cancelled changes as the one redo step. Called only for a group that changed the
	// document (one that changed nothing is ended with EndEditGroup).
	virtual void CancelGroup() = 0;
	virtual bool Undo() = 0; virtual bool Redo() = 0; virtual bool CanUndo() const = 0; virtual bool CanRedo() const = 0;
	virtual bool Dirty() const = 0; virtual bool Save(std::string* out_error = 0) = 0;
	virtual size_t SampleCount() const = 0; virtual const SSample& Sample(size_t tick) const = 0;     // predicted path; index 0 is the start tick
	// The tick up to which the present run's samples and node ticks hold, in every kind of run (a run
	// by reload, a re-simulation by checkpoint with its overlap, a path cut at the front, a work range):
	// samples at or beyond it belong to an older text (drawn dimmed) or are not there yet, and a wait
	// that resolves at or beyond it reads -1 from TokenTick. SampleCount() when the path is complete.
	virtual size_t SimulatedTo() const = 0;
	virtual size_t LiveSampleCount() const = 0; virtual const SSample& LiveSample(size_t tick) const = 0;
	virtual unsigned PathRevision() const = 0;
	virtual void Status(SStatusView& out) const = 0;
	virtual void Info(SInfoView& out) const = 0;
	virtual int TokenTick(int item) const = 0;                                   // a wait: the tick on which it resolved, -1 while pending; any other item: the tick on which its first cell ran, -1 if never
	virtual unsigned Playhead() const = 0; virtual bool Playing() const = 0; virtual float PlaySpeed() const = 0;
	virtual void Seek(unsigned tick) = 0; virtual void Step(int ticks) = 0; virtual void Play(float speed) = 0; virtual void Pause() = 0;
	virtual void LiveRun(int pace) = 0;                                          // 0 real time, 1 as outside, 2 fast
	virtual void Verify() = 0;                                                   // live run and comparison, at the pace of the settings (real time unless the user asks for fast)
	virtual void ResetByReload() = 0;
	virtual bool ActorAtPlayhead() const = 0;                                    // FALSE while simulating or seeking: the shell then draws a ghost at the playhead
	virtual void SetInteractive(bool on) = 0;                                    // preview mode while a drag changes values (spec K12)
	virtual void SetWorkEnd(unsigned tick) = 0; virtual unsigned WorkEnd() const = 0;   // UINT_MAX: none (spec X10)
	virtual size_t LevelChangerCount() const = 0; virtual void LevelChanger(size_t index, SLevelChangerView& out) const = 0;
	virtual bool TakeToast(std::string& out_text, int& out_kind) = 0;            // 0 info (saved, path updated), 1 success (path verified), 2 warning, 3 error
	virtual void Close(int how) = 0;                                             // 0 exit to the browser, 1 main menu, 2 stay in the level; | kCloseDiscard: the user discards the edits
	virtual int AmbientStrafebot() const = 0;   // -1 unknown, otherwise on + 2 * side: the strafebot state the game has outside the script (SEdit::d)
	// The comparison (spec 13 Compare, X15): the cached last path of another project of the same
	// level (<script>.path, core/TasEdPathCache.h), loaded by its script key. FALSE with a reason when
	// it has no cached path; the comparison is then cleared. CompareName is "" while nothing is loaded.
	// Start hashes are the normalized C0 hashes stored in [editor] (kStartHashUnknown when there is
	// none); two paths are comparable when they are equal (core/TasEdStats.h, Comparable).
	virtual bool CompareLoad(const char* script_key, std::string* out_error) = 0;
	virtual void CompareClear() = 0;
	virtual size_t CompareSampleCount() const = 0;
	virtual const SSample& CompareSample(size_t tick) const = 0;
	virtual const char* CompareName() const = 0;
	virtual unsigned StartHash() const = 0;
	virtual unsigned CompareStartHash() const = 0;
	// The finish (FinishTick) of the loaded path, stored with it in the cache and in a snapshot: -1 when
	// it has none (its program did not finish) and while nothing is loaded.
	virtual int CompareFinishTick() const = 0;
	virtual size_t ProjectCount() const = 0;                    // the projects of the same level, this one included (the picker leaves it out)
	virtual const char* ProjectKey(size_t index) const = 0;
	// The editor's settings (spec 11.1, 11.4, X4), which the settings page of the menu shows without
	// knowing any of them by name: SettingGet fills id, label (UTF-8), the choices' texts (UTF-8) and
	// the index of the current one; SettingSet makes choice the current one (an index out of range
	// changes nothing). The settings are preferences of the user, not of the project.
	virtual int SettingCount() const = 0;
	virtual void SettingGet(int index, SSettingView& out) const = 0;
	virtual void SettingSet(int index, int choice) = 0;
	// A live run is under way, from its boot to its end (a save's verification too). Pause ends it, and
	// the playhead returns to the tick it started from; every other transport request (Seek, Step,
	// Play, LiveRun, Verify, ResetByReload) is dropped while it runs and never carried out later.
	// Playing() stays FALSE in it. ActorAtPlayhead() is TRUE in it: the real actor is the one to watch.
	virtual bool LiveRunning() const = 0;
	// A save waits for its verification (verify on save): TRUE from the Save that started it until its
	// verdict is stored in the file (or the wait ends without one). "Save and exit" waits for it.
	virtual bool SaveVerifying() const = 0;
	// The pace of quick play (the speed chip): stored, nothing starts; play under way goes on at it.
	// Dropped during a live run.
	virtual void SetPlaySpeed(float speed) = 0;
	// The finish of the predicted path: the sample of the tick on which the script's program
	// finished, -1 when it did not (the path stops at a horizon before the end). The statistics show
	// it and a verification stores it (verified_finish, which the project browser shows): one value.
	virtual int FinishTick() const = 0;
	// Past the horizon (spec 7.6, 7.7, W7): Advance runs the world live from a reload until the wait of
	// the node (a row of the outline, 1 the first node after the start) resolves, or until the world
	// stands at the tick (one of the two; the other -1, the tick as UINT_MAX), freezes it there and
	// predicts on from that epoch. WorldEpochTick is that tick, 0 while the world is the frozen world of
	// the start; the samples before it are the live world's (kSampleFlagLive). A seek or an edit before
	// it goes back to the frozen world of the start. Dropped during a live run, like the transport.
	virtual void Advance(int node, unsigned tick) = 0;
	virtual unsigned WorldEpochTick() const = 0;
	// The live prediction: every re-simulation is a live run at the fast pace from a reload, without
	// checkpoints. A mode of the session, not a preference: every session opens frozen.
	virtual void SetLivePrediction(bool on) = 0;
	virtual bool LivePrediction() const = 0;
	// The last save was refused because the script file was changed outside the editor since the
	// session read or wrote it: the menu then offers "Save over the outside change". SaveOver saves
	// anyway, after it has kept the outside text as a found copy (nothing is lost). A model without a
	// file answers FALSE and saves over as it saves.
	virtual bool OutsideChanged() const { return false; }
	virtual bool SaveOver(std::string* out_error = 0) { return Save(out_error); }
	// The tick on which the last live run met a level changer, the trigger tick that is the script's
	// finish (spec X14, F14), -1 when the last live run did not end at a changer or there was none.
	virtual int LiveChangerTick() const { return -1; }
	// The strafebot's summaries of the jumps of the predicted path, in the order of their ticks.
	virtual size_t BotJumpCount() const { return 0; }
	virtual bool BotJump(size_t index, SBotJumpView& out) const { (void)index; (void)out; return false; }
	// The throws of the predicted path with their flights, in the order of their sample index.
	virtual size_t ThrowCount() const { return 0; }
	virtual bool ThrowAt(size_t i, SThrowView& out) const { (void)i; (void)out; return false; }
	// The name of the object whose move by the prediction the notice bit 23 of sample `tick` reports (design
	// 2026-11-27-tas-physics-prediction, 6.3), empty when the sample has none or the name is not known (NoticeReason
	// then says "an object").
	virtual std::string MovedObjectName(unsigned tick) const { (void)tick; return std::string(); }
	// A change of the document that leaves the program as it is and makes no undo step of its own (a
	// camera bookmark in [editor]): no new run, the path and the verdict stay; FALSE with the reason
	// when the document refuses it (a read-only script). A model without that distinction applies it.
	virtual bool ChangeQuietly(const SEdit& edit, std::string* out_error = 0) { return Apply(edit, out_error); }
	// The same change as ChangeQuietly (no new run, the path and the verdict stay), but an undo step of its
	// own (a camera bookmark, play test 2 Q8): one undo takes back this change only, the step before it
	// stays. A change that leaves every byte as it is makes no step. A model without a history makes it
	// as ChangeQuietly does.
	virtual bool ChangeQuietlyAsStep(const SEdit& edit, std::string* out_error = 0) { return ChangeQuietly(edit, out_error); }
	// The text of the zone file of the older replayer's markers for the level of the script (spec 6.6,
	// $app_data_root$\tas_markers\<level key>.zones.txt), read and never written; out_path names the
	// file also when it cannot be read. FALSE when there is no such file (or no level).
	virtual bool MarkerZonesText(std::string& out_text, std::string& out_path) const { out_text.clear(); out_path.clear(); return false; }
	// The export of the document's text as it is now (ExportScriptText, unsaved edits included) into the
	// export folder, $app_data_root$\tas_exports\ (outside tas_scripts: the script library never lists an
	// export). An export is no save: the session's file, its saved bytes, Dirty(), the recovery copy, the
	// undo history and the verdict stay as they are. The text is the document as it is now: with unsaved
	// edits it carries no verification (the stored verdict speaks of the saved text), and it names the
	// attached save when the file does not yet. ExportLookup: TRUE when the name is accepted (out.exists
	// says whether the file is there already; a folder of that name is refused); FALSE with out.error when
	// it is refused; out.folder is set whatever the result. Export: FALSE with the reason when the name is
	// refused, when the file exists and overwrite is FALSE, or when it cannot be written. A model without
	// files cannot export.
	virtual bool ExportLookup(const std::string& name, SExportView& out) const { (void)name; out = SExportView(); out.error = "this model cannot export"; return false; }
	virtual bool Export(const std::string& name, bool overwrite, std::string* out_error = 0) { (void)name; (void)overwrite; if (out_error) *out_error = "this model cannot export"; return false; }
	// The script text window's Save: bytes (UTF-8, the text of a whole script) replace the document as if
	// the script had been reloaded from them. TRUE when they are the document (no step) or became it as
	// one undo step; FALSE with the reason when they are refused (not a script, a read-only document, an
	// edit in progress), the document untouched. A model without script text refuses.
	virtual bool ReplaceScriptText(const std::string& bytes, std::string* out_error = 0) { (void)bytes; if (out_error) *out_error = "this model cannot take script text"; return false; }
};

// Close(how | kCloseDiscard): an explicit discard of the edits ("Discard and exit", "Discard and
// leave", tas_editor_close discard): the session's own recovery copy is removed too.
const int kCloseDiscard = 4;

class IWorldQuery {
public:
	virtual ~IWorldQuery() {}
	virtual bool RayLevel(const float origin[3], const float direction[3], float max_distance, float& out_distance, float out_normal[3]) = 0;   // static level geometry
	// The same without passable faces (bushes, foliage), as the game's own camera sees the level; a
	// query that does not tell them apart answers RayLevel.
	virtual bool RaySolid(const float origin[3], const float direction[3], float max_distance, float& out_distance, float out_normal[3]) { return RayLevel(origin, direction, max_distance, out_distance, out_normal); }
};

}
