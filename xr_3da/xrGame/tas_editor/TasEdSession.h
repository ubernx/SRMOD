#pragma once

// The editing session of the TAS editor (spec 6.2, 7.2, 7.6, 7.9, 16, amendments F5, F12, F13, R3,
// R4, R9, W5, K11). A session opens a script of the library, boots the save the script names,
// takes the script's start over at the replayer's autostart point, runs it with the world frozen up
// to the horizon and holds there. It is the frame loop's host and the replayer's observer while it
// exists. TasEdSession.cpp holds the state, the recording and the horizon; TasEdSessionBoot.cpp the
// opening, the boots and the end of a session; TasEdConsole.cpp the console commands.
//
// This header brings the C++ standard library (through the replayer's editor interface), so the
// engine's hooks in files of the precompiled-header chain declare their entry points themselves.

#include "../../TASEditorHost.h"
#include "../../TASReplayerEditor.h"
#include "core/TasEdPath.h"
#include "core/TasEdStatus.h"
#include "core/TasEdLiveBlast.h"
#include "../../TASStartWorld.h"

struct STasEdTickWorld;      // TasEdWorld.h

namespace tased {

enum ESessionState { eStateIdle = 0, eStateBooting, eStateFirstRun, eStateEdit, eStateSimulating, eStatePlaying, eStateLiveBoot, eStateLive, eStateClosing };
struct SStatus { EPathStatus status; u32 tick; EHorizon horizon; string256 reason;      // tick: the horizon tick
                 u32 unvouched_from;                                                     // first tick with a notice that ends trust (spec W6, W9), u32(-1) when none
                 EVerifyStatus verify; u32 verify_tick; string256 verify_reason; u32 simulated_percent;
                 BOOL verify_fast;                                                       // the verdict came from a live run at the fast pace
                 // A VERIFIED kind that held only within blast spread (design 2026-12-08-tas-grenade-prediction, N18): some
                 // live sample after the first blast hit was not bit-equal and the tolerance passed it. FALSE for every other
                 // verdict and for a stored verification. pos (m), vel (m/s): the largest accepted differences; tick: where
                 // the largest position distance was (-1 none).
                 BOOL verify_blast; float verify_blast_pos, verify_blast_vel; int verify_blast_tick;
                 // The three limits the last live compare was judged with (the console values at the verdict; 0 before one).
                 float verify_blast_lim_pos, verify_blast_lim_vel; int verify_blast_lim_ticks; };
// Shared by TasEdSession.cpp and TasEdSessionTime.cpp: the safety slice of a batch of real-time ticks
// (play at a speed above 0, the live run's real-time pace) and the reason of a text the replayer refused.
const float c_realtime_slice_ms			= 80.f;
const char* const c_refused_text_reason	= "the replayer does not accept it as a script";
struct SOpenInfo { string128 script_key; string_path script_path; string128 save_name; string64 level_name; int script_type; BOOL early_start; int lockstep;
                   BOOL lockstep_outside;      // lockstep_outside: the user's values at the open make the game outside replay this script in lockstep (tas_lockstep 1 to 4 or tas_lockstep_auto)
                   BOOL lockstep_fixed_outside; };   // tas_lockstep is 1 to 4 at the open: the game outside keeps lockstep after the script's last cell (the automatic mode gives it back, review B-18)
// The strafebot's own summary of one jump of the predicted path (spec 13 Jumps): the path indices of its first
// and last steered tick, its side and its statistics (SStrafebotJumpSummary of Strafebot.h).
struct SBotJump { u32 index_start, index_end; int side; u32 kicks, mismatches; float max_velocity_error; };
// The throws of a session (design 2026-11-27-tas-fire-zoom-prediction, 5.1, 5.6): SThrow is core/TasEdProjectile.h's,
// SLiveThrow is defined in TasEdSessionModel.h. Neither is complete here: the front end's headers need an include
// directory that not every file of the session has, so the throws are kept in SSessionThrows, which only
// TasEdSessionModel.cpp defines and works on.
struct SThrow;
struct STrack;
struct SLiveThrow;
struct SSessionThrows;

// What an editing session and a start-state job (TasEdJobs.cpp) borrow from the user's game and give
// back, the same for both (spec 7.9, K11; plan 3 P1); TasEdSessionBoot.cpp. BorrowGame stops a program
// of the user's that runs, keeps the replayer, lockstep and real-input values in out_saved and sets
// the editor's (lockstep 1 to 4), suspends the speedrun timer, sets the replayer's session flag, its
// observer and the frame loop's host. GiveBackGame undoes it; saved is NULL when nothing was kept.
// LoadGameSave loads a save, or starts a new game into it, as the engine would: from the main menu
// with "start", from a running level with disconnect and start.
struct SBorrowedGame { BOOL replayer; int lockstep; BOOL block_input; };
void BorrowGame(ITASEdObserver* observer, ITASEditorHost* host, int lockstep, SBorrowedGame& out_saved);
void GiveBackGame(const SBorrowedGame* saved);
void LoadGameSave(LPCSTR save_name, bool new_game);

class CSession : public ITASEditorHost, public ITASEdObserver {
public:
	CSession();

	// Requests may come at any time on the main thread; they are queued and applied in PlanFrame, one tick boundary later at most.
	bool  RequestOpen(LPCSTR script_key, string256& out_error);   // validates at once (errors below); the boot starts with the next frame
	// to (fix round 2 of Task 14, M3): 0 where the session came from (the browser for a session it
	// opened, else the main menu), 1 the project browser, 2 the main menu.
	void  RequestClose(bool stay_in_level, int to = 0);
	void  RequestSetText(const std::string& file_bytes);          // compiles, resets and simulates the new text to the horizon
	void  RequestSeek(u32 tick);                                  // ticks are indices into Path(): 0 is the takeover point with no tick run; the world then stands at that tick (see Playhead)
	void  RequestStep(int ticks);                                 // a seek relative to the playhead, clamped to the path
	void  RequestPlay(float speed);                               // times real time; 0 means as fast as possible
	void  RequestPause();
	void  SetPlaySpeed(float speed);                              // the pace of play (the speed chip): stored now, starts nothing; play under way goes on at it
	void  RequestReset();                                         // reload the save and re-run to the playhead
	void  RequestSetLimit(u32 tick);                              // work-range end, u32(-1) removes it
	void  RequestLive(int pace);                                  // 0 real time (wall-clock accumulator), 1 as outside (Pass frames), 2 fast (tick batches without rendering)
	bool  WithdrawLive();                                         // a live request that has not started is dropped; TRUE when there was one
	void  OnLevelChangeRejected(LPCSTR changer_name, u16 changer_id);            // the replayer answered No to a level changer while a session exists: the run goes on, the warp follows at the next frame top
	void  OnLevelChangeRequested(LPCSTR changer_name);            // a level changer asks for a level change while a session exists: nothing is sent, a live run ends there
	void  SetPerturb(u32 tick, bool every);                       // test aid: the next run (live or a frozen re-run) adds 0.001 rad to the actor's camera yaw once, after the sample of that tick; every: each run, 0.001 rad times its number
	void  SetForeignStop(u32 tick);                               // test aid: the next frozen run stops the replayer's program after the sample of that tick, as a stop the session did not ask for
	bool  RequestsPending() const;
	void  SetSimRender(bool render);                              // every simulated tick a rendered frame; fast (false) is the default
	void  OnQuitRequested();                                      // quit or disconnect typed while a session exists: the program stops and everything is given back while the level still exists
	void  OnForeignLoad();                                        // a load the editor did not start: the session ends with its message
	void  RequestStateSelftest(bool corrupt = false);             // the round trip of the actor savestate (TasEdSessionState.cpp): a reset by reload with captures, then restores, re-runs and comparisons; corrupt: restores of damaged copies of a capture, each refused
	void  SetLift(u32 tick, float metres);                        // test aid: every run moves the actor up by that many metres after the sample of that tick; 0 metres removes it
	void  SetZoomAid(u32 from, u32 to);                           // test aid: every run zooms the active weapon in after the sample of tick from, out after that of tick to; from == to removes it (TasEdSessionState.cpp)
	// Checkpoints (TasEdCheckpoints.cpp): seeks and re-simulations restore a savestate instead of loading the save.
	bool  CheckpointsEnabled() const;                             // FALSE after the second checkpoint mismatch of the session
	void  SetCheckpointsEnabled(bool on);                         // tas_editor_checkpoints (tests): off drops them all, on lets runs capture again
	void  SetInteractive(bool on);                                // preview mode while a drag changes values (spec K12); off: the last text once more, checked
	bool  TextGoesByReload(const std::string& text) const;        // a re-run of this text asked now would load the save again (no checkpoint serves it); FALSE also when it joins a boot under way or does not compile
	bool  ActorAtPlayhead() const;                                // FALSE while the real actor is somewhere else than the playhead (simulating, a seek in progress)
	bool  TakeToast(std::string& out_text, int& out_kind);        // a message for the front end, once: 0 info, 1 success, 2 warning, 3 error
	bool  LookToast(std::string& out_text, int& out_kind);        // the tests: the next toast raised since the last look, taken or not
	void  LogCheckpoints() const;                                 // "[tas_editor] checkpoints count=<n> bytes=<b> mismatches=<m> enabled=<0|1>": the store and the session's mismatches (spec K13)
	void  RequestEditorSelftest(int kind, LPCSTR file);           // TasEdSelftest.cpp: 0 quick, 1 full, 2 interactive (file: a text in $app_data_root$\tas_tests with @YAW@)
	// Past the horizon (TasEdAdvance.cpp; spec 7.6, 7.7, W7, W9, W10). An advance runs the world live at the
	// fast pace from a reload until the wait of that node (numbered as in the dump, 1 the first) resolves
	// or the world stands at that tick (one of the two, the other -1), freezes it there, takes a checkpoint
	// and predicts on frozen. The live prediction makes every run from a reload a live run, without checkpoints.
	void  RequestAdvance(int node, u32 tick);
	u32   WorldEpochTick() const;                                 // the tick the world was frozen at by the last advance; 0: the frozen world of the start
	void  SetLivePrediction(bool on);
	bool  LivePrediction() const;

	// State. Read it between frames only: from PlanFrame, AfterRender, render and UI code, and console handlers.
	ESessionState      State() const;
	const SOpenInfo&   Info() const;
	const std::string& Text() const;                              // the script file's bytes the session simulates
	const std::string& NextText() const;                          // the bytes the next run simulates: a requested text that waits, else Text()
	const CPath&       Path() const;                              // predicted path
	const CPath*       LivePath() const;                          // last live run or NULL
	const std::string& AlsoAutostarts() const;                    // keys of the scripts that would start with this one outside the editor, separated by spaces (set by a live run)
	// The tick the world stands at. The world "stands at tick T" when ticks 0 to T-1 have run to completion
	// and tick T is the next to run; tick 0 is the takeover point with no tick run, and at the last sample
	// the world stands at that tick, not one past it. Position, velocity, body position and the conditions
	// of the actor then equal sample T (a sample is taken before its tick moves the actor). View angles and
	// the wishful movement state are those the dispatch of tick T-1 left: sample T shows the ones the
	// dispatch of tick T will set. That difference is by definition; tas_editor_sample and the panels show
	// the sample. Right after a run that ended at its horizon the world stands one tick past the last sample
	// (the playhead is the last sample); a seek to it reloads.
	u32                Playhead() const;
	bool               WorldAtPlayhead() const;                   // the world stands at Playhead(), or one tick past it after a horizon (FALSE after a re-run by reload that kept the playhead, and in the early start mode's opening); TasEdCheckpoints.cpp
	u32                UserPlayhead() const;                      // the tick the user's playhead has (the front end's): a waiting seek, a seek run's target, the return after a re-simulation, 0 in the first run, else Playhead() (TasEdCheckpoints.cpp)
	// The tick up to which the present run's samples and node ticks hold: every sample before it and every
	// token tick before it belong to the current text, the samples from it on to an older one or to none.
	// 0 while a new text waits for its run; during a re-simulation by checkpoint the tick the run has
	// reached (CkKnownTo: the samples beyond it are the text before, the token ticks beyond the restored
	// tick are not known yet); otherwise the number of samples of Path().
	u32                SimulatedTo() const;
	// The index of the sample the current tick pushes (the run's cursor): the tick the notices of a pulse dispatched
	// now carry. The loot window mirror's log lines use it (TasEdSessionRunTick).
	u32                RunCursor() const                          { return m_cursor; }
	// A blast of the actor's own explosive on the actor in a live world (TasEdLiveBlastOutcome, TasEdLiveBlast.h; design
	// 2026-12-09-tas-grenade-stable, A1 to A3): 0 nothing done (not a run that pushes samples into the path), 1 the
	// outcome recorded for the cursor and item, 2 the recorded outcome of this tick written into centre and effect.
	int                LiveBlastOutcome(u16 item, Fvector& centre, float& effect);
	u32                RerunDiffers() const;                      // first tick at which a re-run left the recorded path, u32(-1) when none
	u32                Limit() const;                             // work-range end, u32(-1) when none
	void               GetStatus(SStatus& out) const;
	int                TokenTick(int token_ordinal) const;        // a wait token: the tick on which the wait resolved, the tick on which the node's items ran, -1 while it has not resolved; any other token: the tick on which its first cell ran, -1 if it never ran
	int                TokenBeginTick(int token_ordinal) const;   // the tick on which the first cell of that token ran (for a wait: the wait was first reached); -1 if it never ran
	u32                Revision() const;                          // grows whenever path, status or playhead changed
	TASProgramId       Program() const;
	bool               ExportTrace(LPCSTR name, bool live, string256& out_error);   // $logs$\tas_trace_<name>.txt, records from the start tick up to, not including, the tick the program finished
	void               Shutdown();                                // gives everything back at once; used at application end and when the level is destroyed under the session
	bool               TicksOffRealTime() const;                  // ticks run at a pace other than real time: the first run, a simulation, play at a speed other than 1, a fast live run (spec F10)

	// The editing session's document (TasEdSessionModel.cpp, TasEdSessionSave.cpp; spec 9.5 to 9.7, X4).
	bool               SaveDocument(string256& out_error);        // writes the document to the script's file or its override, checks it (E6), verifies when the preference asks
	u32                PathRevision() const;                      // grows with every change of the samples of Path()
	const CPath&       LiveRunPath() const;                       // the samples of the live run under way or the last one
	u32                LiveRejectTick() const;                    // the tick on which that live run was answered No at a level changer, u32(-1) when it was not
	bool               LiveRejectStays() const;                   // that No had no reject point (the actor stayed)
	u32                LiveChangerTick() const;                   // the tick on which that live run met a level changer and ended (its last), u32(-1) when it did not
	float              PlaySpeed() const;
	int                FinishTick() const;                        // the sample of the tick on which the program finished, -1 before
	const std::vector<SBotJump>& BotJumps() const;                // the strafebot's summaries of the predicted path's jumps, by their first tick
	const std::vector<SThrow>& Throws() const;                    // the throws of the predicted path, sorted by their sample index (design 2026-11-27-tas-fire-zoom-prediction, 5.1)
	u32                ThrowsRevision() const;                    // grows with every change of Throws() and of ThrowTracks()
	// The simulated track of each record of Throws(), in its order (design 2026-11-27-tas-physics-prediction, 6.1): the
	// latched ghost samples of a frozen run, the object's position for a throw of a live part. ThrowTrackStamps: per
	// record, a number that changes whenever its track does (the model's flight cache).
	const std::vector<STrack>& ThrowTracks() const;
	const std::vector<u32>& ThrowTrackStamps() const;
	// The name of the object whose move by the prediction sample index's notice bit 23 reports (the latch's object name
	// of that tick, design 2026-11-27-tas-physics-prediction 6.3), NULL when the sample has none.
	const char*        MovedObjectName(u32 index) const;
	const std::vector<SLiveThrow>& LiveThrows() const;            // the throws of the last live run that was only compared, with their tracks (5.6)
	u32                LiveRuns() const;                          // number of live runs ended so far (FinishLive), also those without a sample
	u32                LiveRefusals() const;                      // number of live runs refused at their start (the save to load is gone)
	bool               OwnRequestsPending() const;                // the session's own requests, without the document's
	int                AmbientStrafebot() const;                  // the user's strafebot state outside the script: -1 unknown, else on + 2 * side
	const std::string& BorrowedStrafebot(int index) const;        // Status() text of tas_strafebot, _side, _kick_margin, _band_margin, _nofrontback at the session's start
	void               ReplaceTextSameProgram(const std::string& file_bytes);   // a change outside [script_event] that compiles to the same cells: no new run
	void               SetScriptPath(LPCSTR path);                // the file in use after a save to an override
	void               MarkStale(LPCSTR reason);                  // the prediction is not trusted any more (a saved text that compiles differently)
	void               SetVerifyStored(bool fast);                // VERIFIED (stored), spec X4; fast: the stored one was made at the fast pace
	void               SetKnownHorizon(u32 tick);                 // the open: the last tick of the stored path, until the first run has its own horizon
	// E2 (plan 2026-12-03-tas-loot-live-vs-true): the reason beside NOT VERIFIED (verify_reason) while no verdict is shown.
	void               SetVerifyNote(LPCSTR note);
	// The start world (plan 2026-12-03-tas-loot-live-vs-true, W1): captured at the top of OnAutostartPoint of every
	// prediction boot (TasStartWorldCapture: every online object with a server entity, its P and S; the actor at tick 0;
	// start_env with the user's borrowed strafebot and lockstep values), so that no game save of the session reaches P.
	// StartUsedNames: the names of the objects the predictions of this open used (shells that joined the frozen world,
	// the targets of a use), in the order they were first used; a Save lists the captured ones among them.
	struct SStartCapture { bool valid; std::vector<STASStartObject> objects; STASStartActor actor; std::string env; };
	const SStartCapture& StartCapture() const;
	const std::vector<std::string>& StartUsedNames() const;

	// Engine hooks.
	void               OnLevelDestroy();                          // first statement of CLevel::~CLevel
	// The wait tokens of Text() in order: their token ordinals and texts (node i + 1 of the dump is entry i).
	u32                NodeCount() const;
	int                NodeToken(u32 node) const;
	const std::string& NodeText(u32 node) const;
	u32                NoticesAll() const;
	int                FirstNoticeTick() const;

	// ITASEditorHost
	virtual ETASEdFramePlan PlanFrame();
	ETASEdFramePlan PlanFrameBody();                              // PlanFrame without the frozen game cursor's swap (TasFrozenWindows.cpp)
	virtual BOOL AfterTick();
	virtual BOOL RenderCamera(STASEdRenderCamera& out);
	virtual void AfterRender();
	// ITASEdObserver
	virtual TASProgramId OnAutostartPoint(BOOL early);
	virtual int AutostartPointTiming();                           // TASED_TIMING_EARLY while a boot's hard reload phase waits (m_hr_phase) and no live scheduler pass ran, or while a soft reload phase waits to arm (m_sr_phase), else USUAL
	virtual void OnLiveSavePoint();                               // after every live scheduler pass: an armed soft reload boot (m_sr_armed) writes its live save here
	virtual void OnTick(const STASEdTick& tick);
	virtual void OnSample(const STASTraceRecord& record);
	virtual void OnProgramStopped(BOOL finished);
	virtual void OnLoadingTitle();
	virtual BOOL OnFrozenPulse(int opcode);
	// A fire or zoom hold's mouse button pressed while the loot window mirror is open: the notice of a loot click
	// (design 2026-12-01-tas-corpse-use-prediction, 6; TasEdLootHoldClick). right: MOUSE_2.
	void OnLootHoldClick(bool right);
	void OnLootClick(u16 owner_id, bool right);                   // the loot click's notice for a click in the loot window of owner_id

private:
	// What a session borrows from the user's game (spec 7.9, K11) and gives back.
	struct SBorrowed {
		SBorrowedGame game;
		std::string strafebot[5];        // Status() text of tas_strafebot, _side, _kick_margin, _band_margin, _nofrontback
	};

	// TasEdSessionBoot.cpp
	void Borrow();
	void GiveBack();
	void ApplyStrafebotValues();
	void CaptureStartWorld();                 // W1: m_start_capture at the top of OnAutostartPoint of a prediction boot
	void NoteStartUsed(u16 id);               // W1: the object's name into m_start_used (once)
	void StartBoot(bool stay);
	bool SaveForReload(bool original = false);   // the save still exists for a reset by reload, a live run or a close in the level; else a refusal with a toast; original: the project's own save (a close in the level), else the boot's (m_boot_save or the project's)
	bool HardReloadBoot();                    // OnAutostartPoint in m_hr_phase: the dead save written and its load issued (TRUE: nothing more at this point); FALSE: this boot goes on without the reload (a live pass ends the reload for the session)
	bool HardReloadFails(LPCSTR what);        // HardReloadBoot's save failed: no reload for the session any more; TRUE: the project save is loaded again (no early start)
	void HardReloadDrop();                    // Shutdown: the private boot save deleted, the engine's last-save record put back
	void SoftReloadSave();                    // OnLiveSavePoint while m_sr_armed: the live save written and its load issued, or SoftReloadFails
	void SoftReloadFails(LPCSTR what);        // the live save failed or did not come in time: no soft reload for the session any more; the project save is loaded again
	void SoftReloadWait();                    // PlanFrameBody: an armed soft reload boot whose live save point does not come in time fails (S4)
	void SoftReloadDrop();                    // Shutdown: the private live save deleted (as HardReloadDrop)
	void ApplyClose();
	void EndSession(LPCSTR message);
	// TasEdSession.cpp
	void ResetRun();
	void ResolveLastCellWait(int tick);       // a wait that is the program's last cell resolves on the finish tick
	void StopProgram();                       // the session's own stop of the replayer's program; any other stop ends the prediction (CheckHorizon)
	void HoldDispatch();                       // OnTick, OnProgramStopped: a compare run's token ticks and finish are provisional until its sample is judged
	bool ScriptPause() const;                  // the device is paused by the script (a pause pulse or the menu mirror), not by the window or the real main menu (design 2026-11-25-tas-pulses-keep-prediction, 4)
	void PausedFrame();                        // AfterTick: a frame on which no tick ran under ScriptPause
	void LivePausedFrame();                    // AfterLiveTick: a frame of a live run on which no tick ran under ScriptPause (design 2026-11-25-tas-pulses-keep-prediction, 10)
	void ReleaseProgramPause();                // the menu mirror closed and a script pause lifted: a restore or a reload starts from a running game
	void FinishForeignStop(u32 last);          // CheckHorizon, PausedFrame: the run ends because the program was stopped from outside
	void ClearItemNotes();                     // the pulse notes collected for the next sample are dropped
	void StripEndNotes();                      // a run goes on past the sample that carries the end notes: they come off it
	void RederiveNotices();                    // m_notices_all, m_first_notice and unvouched_from from the path's samples
	void ClearEndNotes();                      // the end-of-run notes of the paused span are forgotten (the path they belong to is gone)
	void KeepDispatch();                       // PushSample: the sample is accepted (pushed, or compared equal)
	void DropDispatch();                       // PushSample: the sample is refused: the recorded path's token ticks and finish are put back
	// The throws and the stop request of the sample being pushed (OnSample), provisional like the dispatch: committed to
	// the path at the push site, the recorded ones kept on a compare-equal sample, discarded on a refused one
	// (TasEdSessionModel.cpp, which knows the throw records).
	SSessionThrows& Thr() const;
	void TakeTickThrows(const STasEdTickWorld& world);   // OnSample: the tick's throws, ghost samples, moved object's name and stop request become the pending ones
	void CommitThrows(u32 index);              // PushSample, after TruncateFrom: they belong to sample index of the path (the tracks gain their points there)
	void KeepRecordedThrows(u32 index);        // PushSample: sample index compared equal: the recorded throws and tracks stay (a re-run's differing throw is logged)
	void AppendTrackPoints(u32 index, bool missing_only);   // the pending ghost samples and the live-part objects' positions into the tracks at sample index
	void DiscardThrows();                      // CkPushSample's recorded data, DropDispatch: nothing of them is kept
	void ClearThrows();                        // ResetRun, the open: the path's throws and its stop request go
	void TruncateThrows(u32 index);            // TruncateFrom: the throws of samples from index on, and their stop request, go
	void TakeLiveThrows(u32 index);            // OnSample of a live run: the pending throws join the live run's at live sample index, and every tracked object's position is taken there
	void ClearLiveThrows();                    // with m_live
	void KeepLiveThrowsCopy();                 // the editor's self-test (TasEdSelftest.cpp): a copy of the live run's throws, put back with m_live
	void PutBackLiveThrowsCopy();
	// TasEdSessionTime.cpp
	void ApplyTimeRequests();
	void StartReset(u32 target, bool text_changed, bool after_difference = false);
	void RecordTickTokens(const STASEdTick& tick, int index);
	TASProgramId TakeOver();
	void RunTo(u32 target, ESessionState state);
	void StopRun();
	bool TargetReached();
	void TruncateFrom(u32 index);
	void ContinueAfterHorizon();
	bool PlayTickDue() const;
	float NextTickMs() const;
	// The live run (TasEdSessionTime.cpp).
	void StartLive(int pace);
	TASProgramId TakeOverLive();
	ETASEdFramePlan PlanLive();
	BOOL AfterLiveTick();
	void PushLiveSample(const SSample& sample);
	void ApplyPerturb(u32 index);
	void ApplyLift(u32 index);                 // the lift of the test aid (TasEdSessionState.cpp)
	void EndLive(const std::string& reason);
	void FinishLive();
	void EndLiveForText();                     // a text during a live run or its boot ends the run at once; the text joins its reload (C-M8)
	void CompareLive();
	void FindAlsoAutostarts();
	float NextLiveTickMs() const;
	// The round trip of the actor savestate (TasEdSessionState.cpp).
	void SelftestPlan();
	void StateCorruptSelftest();
	void SelftestStartPoint();
	void SelftestAfterTick();
	bool SelftestSampleDiffers(LPCSTR field);
	void SelftestDrop();                       // the state self-test and its request dropped (CkSessionReset)
	void SimRandomSeed();                     // in a frozen world: ::Random seeded from the tick the world stands at (TasEdSessionState.cpp)
	void ApplyTextTokens(const std::string& text);
	bool PrepareProgram(bool live);
	void SetBreakCell(bool live, u32 from);   // the break cell of m_program: the first stop item from cell from on (PrepareProgram, an advanced world)
	void PushSample(const SSample& sample);
	void ApplyJumpSummaries();
	bool CheckHorizon();
	void CountWaitSample();                    // the wait bookkeeping of the last sample, once per sample (CheckHorizon, a stop boundary)
	void FinishRun(EHorizon horizon, u32 tick, const std::string& reason);
	std::string WaitTokenText() const;
	std::string LevelChangeStallReason(const std::string& generic) const;
	void Changed();
	// Checkpoints (TasEdCheckpoints.cpp) and the editor's self-test (TasEdSelftest.cpp).
	struct SCheckpoints& Ck() const;
	void CkOnBoot();                           // StartBoot: every boot drops all checkpoints
	void CkStartPoint(bool at_start_point = true);   // the autostart point of a frozen run: checkpoint 0; FALSE: the clock was already put back (a return to tick 0)
	bool CkAfterTick();                        // AfterTick: captures, state checks, the preview window; TRUE ends the batch
	void CkFresh();                            // AfterTick, after CheckHorizon: the bookkeeping of a checkpoint captured on this boundary
	bool CkPushSample();                       // PushSample: TRUE when the sample was taken as recorded data
	bool CkSampleDiffers(LPCSTR field);        // PushSample: a sample differs; TRUE when it was handled here
	bool CkSeek(u32 tick);                     // a seek by checkpoint; FALSE: by reload
	int CkSeekIndex(u32 tick) const;           // the checkpoint CkSeek restores for tick; -1: reload only
	int CkSeekPick(u32 tick) const;            // the same before the epoch rule (plan 2026-12-03-tas-loot-live-vs-true A3a)
	void CkEpochReboot(u32 world_epoch, u32 target_epoch, u32 tick, LPCSTR why);  // the epoch rule's reboot: its line and count
	bool CkText();                             // a text change by checkpoint (m_text is the new text, m_program the old one); FALSE: by reload
	bool CkTextGate() const;                   // the tests of CkText before it compiles the text; FALSE: by reload
	u32 CkTextChanged(TASProgramId next) const;    // the tick from which the program next must be correct; UINT_MAX: no tick, by reload
	int CkResimIndex(u32 changed, bool interactive) const;  // the checkpoint CkResim restores for changed; -1: none
	int CkResimPick(u32 changed, bool interactive) const;   // the same before the epoch rule
	bool CkResimServes(u32 changed, bool interactive) const; // CkResim can serve changed by that checkpoint; FALSE: by reload
	void CkAfterHorizon();                     // FinishRun
	void CkReturn();                           // CkAfterHorizon, CkPlan: the actor returns to the checkpoint layer's return_to
	void CkPlan();                             // PlanFrame, after the time requests
	bool CkPending() const;
	bool CkFallbackDue() const;                // AfterTick: a checkpoint fallback is due on this boundary; it comes before a foreign stop's horizon
	u32 CkKnownTo() const;                     // SimulatedTo: a run from a restore for a text that has not passed its changed tick yet: that run's tick, else u32(-1)
	bool CkHoldText() const;                   // a preview window runs: a newer text waits for its end
	float CkSliceMs() const;
	bool CkForceLevelBoot();                   // StartBoot: this boot goes by disconnect and start
	void CkCapture(bool at_start_point);
	void CkDropFrom(u32 tick);
	u32 CkDropInteraction();                   // CkPlan, before an interaction's re-check: the checkpoints its unchecked runs captured
	bool CkRestore(u32 index, string128& out_error);
	bool CkResim(u32 changed, bool interactive);
	void CkFallback(bool reload);              // a mismatch: reported, all checkpoints dropped; reload: the request carried out by reload
	void CkMismatch(u32 tick, LPCSTR field);
	void CkRebuildTokens(u32 upto);
	void CkToast(LPCSTR text, int kind);
	void CkPlainRun();                         // ApplyTimeRequests: a seek forward or play, not from a restore
	bool CkFromRestore() const;                // R1: the world descends from a restore (until the next boot)
	SSample CkProvenance(const SSample& sample) const;   // R2: the sample to push, with kSampleFlagFromRestore in such a world
	bool CkPredictionDiffers(LPCSTR field);    // R5: PushSample, a reload differs from a sample predicted from a checkpoint: TRUE when counted as a mismatch
	void CkVouch();                            // PushSample: a reloaded world found the sample equal: it loses the provenance bit (fix round 4, I-B)
	void CkSuspect(u32 tick, LPCSTR field);    // R3: a restored world differs beyond the checked stretch
	void CkSuspectFallback();                  // R3: the reload that decides (R4)
	void CkSuspicionUndecided(LPCSTR why);     // R4: a boot, a restore or a stand in Edit ends a decision without a count, with its line
	void CkCountMismatch(u32 tick, LPCSTR field, LPCSTR where, LPCSTR toast_text);   // a mismatch of K13: line, toast, count
	void CkSessionReset();                     // RequestOpen and Shutdown: everything of the checkpoints and self-tests that belongs to one session
	void EdSelftestDrop();                     // the editor's self-tests dropped, the render mode put back
	void EdSelftestPlan();
	bool EdSelftestSampleDiffers(LPCSTR field);
	void EdSelftestStateDiffers(LPCSTR field);
	void EdSelftestAfterHorizon();
	mutable struct SCheckpoints* m_ck;
	// What OnFrozenPulse collected for the next sample (OnSample puts it there): the notice bits and the opcode of the pulse they name.
	u32                 m_item_notices;
	int                 m_item_opcode;
	u32                 m_paused_frames;       // frames in a row under ScriptPause on which no tick ran, for the prediction (PausedFrame) and the live run (LivePausedFrame)
	// Advancing the world and the live prediction (TasEdAdvance.cpp); the state is the file's own, one session.
	bool AdvTakeOverLive();                    // TakeOver: this run keeps the world live (an advance, an advanced world before its epoch, the live prediction)
	bool AdvAfterTick();                       // CkAfterTick: the end of a run's live part is decided; TRUE: the run ended (a level changer)
	bool AdvFreezeDue() const;                 // CkSliceMs: the batch ends on this boundary
	bool AdvPending() const;                   // CkPending: an advance waits, or its freeze
	void AdvPlan();                            // PlanFrame, before the time requests: the freeze, a pending advance
	void AdvSessionReset();                    // CkSessionReset
	bool AdvSeekLeaves(u32 tick);              // ApplyTimeRequests: a seek before the epoch tick leaves the advanced world
	bool AdvTextLeaves();                      // CkText: an edit before the epoch tick leaves it
	bool AdvRuleLeaves(u32 return_tick);       // CkFallback, CkSuspectFallback: what a reload carries out leaves it
	void AdvAfterHorizon();                    // CkAfterHorizon
	int  AdvCheckpointIndex(u32 tick) const;   // CkSeekIndex, CkResimIndex in an advanced world: the epoch checkpoint is its start capture
	void AdvOnLevelChange(LPCSTR name);        // OnLevelChangeRequested in a run whose world is live
	void AdvStart();
	void AdvFreeze();
	void AdvLeave(u32 return_tick, LPCSTR why);
	void AdvSetBreakCell();
	void AdvApplyMode();                       // AdvPlan: a switch of the prediction mode, carried out by a reload (a leave in an advanced world)
	bool AdvNodeToken(int node, int& out_token) const;   // the wait token of a node of the current text; FALSE with an error line
	bool AdvTextBeforeEpoch(string128& why) const;       // m_text changes the program before the epoch tick (or has no changed tick)
	bool AdvTextByReloadLeaves();              // CkText: a text after the epoch tick no checkpoint serves leaves the advanced world
	void AdvBootText();                        // ApplyTimeRequests: a text that joins a boot under way
	void AdvLeaveState(LPCSTR why);            // AdvLeave, AdvBootText: the line and the state of a leave
	bool AdvLiveRuns() const;                  // CkSeekIndex, CkTextGate: the mode the runs from a reload use
	// A change of tas_grenade_stable in an open session (design 2026-12-09-tas-grenade-stable, S12, round 2 rulings 3, 10).
	bool EnvGrenadeStableDiffers() const;      // the switch is not the value the recorded path was made with (m_env_grenade_stable)
	void EnvApplyGrenadeStable();              // AdvPlan (TasEdAdvance.cpp), in Edit, play or a simulation: the path simulated anew from a reload (a leave in an advanced world)
	void EnvTakeOverGrenadeStable();           // TakeOver of a boot that would keep the path: the boot records it anew (TasEdAdvance.cpp)
	void EnvDropLive();                        // the kept live run goes and the verification is NEVER (it was made with the other value)

	ESessionState       m_state;
	bool                m_req_open, m_req_close, m_req_close_stay;
	int                 m_req_close_to;        // RequestClose's to
	SOpenInfo           m_info;
	std::string         m_text;
	SBorrowed           m_borrowed;
	bool                m_borrowed_valid;
	SStartCapture       m_start_capture;       // W1, see StartCapture
	std::vector<std::string> m_start_used;     // W1, see StartUsedNames; emptied at the open

	// Boot.
	bool                m_boot_title_seen;     // the first loading title of this boot was announced: Pass frames from now on
	bool                m_boot_stay;           // the boot of "tas_editor_close stay": the autostart is suppressed and the session ends there
	bool                m_boot_level_change;   // this boot unloads the level (disconnect and start)
	// The hard reload boot of a level_hardreload project (plan 2026-12-05 tas-editor-hardreload-boot, H1 to H4, H6).
	bool                m_hr_needed;           // set at the open: the script is level_hardreload and its save has no dead restrictor
	bool                m_hr_phase;            // the boot under way loads the project save to write the dead save at its early autostart point
	bool                m_hr_reloaded;         // the load of the dead save was issued: its autostart point logs the takeover
	// The soft reload boot of a level_reload project (design 2026-12-06-tas-editor-softreload-boot, S1 to S8).
	bool                m_sr_needed;           // set at the open: the script is level_reload and its save is a raw level-change autosave
	bool                m_sr_phase;            // the boot under way loads the project save to arm the soft reload at its early autostart point
	bool                m_sr_armed;            // armed at that point: the next live save point writes the live save (m_sr_clock bounds the wait)
	bool                m_sr_reloaded;         // the load of the live save was issued: its autostart point logs the takeover
	CTimer              m_sr_clock;            // started when armed
	string128           m_sr_name;             // tas_sr_<key> (SaveMakeBootName), set at the open of a level_reload script
	string128           m_hr_name;             // tas_hr_<key> (SaveMakeBootName), set at the open when m_hr_needed
	string128           m_boot_save;           // the save a boot loads instead of m_info.save_name (the dead or live save once written), empty when none
	// The map-switch stamina credit of a boot from a raw level-change autosave (design 2026-12-05-tas-editor-entry-credit, S2, S3).
	bool                m_credit_entry;        // set at the open: the project save is a raw level-change autosave (SSaveInfo::level_change_entry); a boot that loads it arms the credit

	// The program and its tokens.
	TASProgramId        m_program;
	std::vector<int>    m_cell_token;          // per cell of the program: the ordinal of its token
	std::vector<int>    m_token_tick;          // per token ordinal: TokenBeginTick
	std::vector<int>    m_token_resolve;       // per token ordinal: the tick on which a wait resolved, -1
	std::vector<int>    m_token_wait_cell;     // per token ordinal: the last cell of a wait token, -1 for other tokens
	std::vector<int>    m_node_token;          // the wait tokens: ordinals
	std::vector<std::string> m_node_text;      // and texts
	std::vector<std::string> m_token_text;     // per token ordinal: the token as written
	std::vector<std::string> m_logged_warnings; // compile warnings logged since the project opened (ruling S-63), each once
	u32                 m_break_cell;
	std::string         m_break_reason;

	// The run.
	CPath               m_path;
	STASTraceHeader     m_trace_header;
	STASEdTick          m_tick;                // the replayer's dispatch of the tick being recorded
	bool                m_tick_valid;
	bool                m_program_running;
	bool                m_own_stop;            // StopProgram is stopping the program: OnProgramStopped knows the session asked for it
	bool                m_foreign_stop;        // a run's program was stopped by something else: CheckHorizon ends the prediction there
	std::string         m_foreign_stop_reason; // TASEdStopReason() at that stop (a lift token that cannot go on, ruling S-62); empty for any other
	u32                 m_foreign_stop_aid;    // SetForeignStop: the tick after whose sample the test aid stops the program, u32(-1) when none
	int                 m_finish_index;        // the sample of the tick on which the program finished, -1 before
	// What a compare run's dispatch found before its sample was judged (HoldDispatch): the recorded path's
	// token ticks and finish, put back when the sample is refused (fix round 4 of Task 12, I-A).
	struct SHeldDispatch {
		bool				held;
		u32					cursor;
		int					finish;
		std::vector<int>	token_tick, token_resolve;
		SHeldDispatch() : held(false), cursor(0), finish(-1) {}
	};
	SHeldDispatch       m_held;
	// The throws of the predicted path, the provisional ones of the sample being pushed and the live run's
	// (SSessionThrows, TasEdSessionModel.cpp). m_stop_index: the sample whose tick asked the frozen run to end
	// (TasEdWorldStopRun: the last grenade of its section was thrown), u32(-1) when none; CheckHorizon ends the run
	// there. m_tick_stop: the request of the sample being pushed, provisional like its throws.
	mutable struct SSessionThrows* m_thr;
	u32                 m_stop_index;
	std::string         m_stop_reason;
	std::string         m_tick_stop;
	u32                 m_wait_since;          // the sample since which the current wait is pending
	u32                 m_wait_ip;
	int                 m_wait_kind;
	u32                 m_rest_ticks;          // samples in a row without movement and without a cell
	u32                 m_notices_all;
	int                 m_first_notice;
	// What the end of a run in the paused span put on the last sample (PausedFrame): its index, the notice bits and
	// whether the item was added. A compare run builds that sample without them; PushSample compares without them.
	u32                 m_end_index;
	u32                 m_end_notices;
	bool                m_end_item;
	int                 m_end_item_was;     // the item the sample had before the end note replaced it
	CTimer              m_slice;               // real time used in this frame's batch of ticks

	SStatus             m_status;
	u32                 m_playhead;
	u32                 m_revision;
	u32                 m_path_revision;
	u32                 m_live_runs;
	u32                 m_live_refusals;

	// Time control by reload (TasEdSessionTime.cpp).
	bool                m_req_reset, m_req_seek, m_req_play, m_req_pause, m_req_text, m_req_limit;
	u32                 m_req_seek_tick;
	float               m_req_play_speed;
	std::string         m_req_text_bytes;
	u32                 m_req_limit_tick;
	u32                 m_cursor;              // samples of m_path the current run has reached: the actor stands at m_cursor - 1
	u32                 m_target;              // where the current run stops, u32(-1): at the horizon
	bool                m_rerun;               // the boot under way is a reset of this session
	bool                m_text_changed;        // that reset runs a new text: the path is recorded anew
	bool                m_compare;             // re-run samples are compared with the recorded ones
	u32                 m_rerun_differs;
	u32                 m_return_to;           // after a difference: the tick the re-run was going to, reached again after the horizon
	u32                 m_text_return;         // a text re-run by reload (no checkpoint served it): the user's playhead before it, kept after its horizon
	                                           // At most one of m_text_return and SCheckpoints::return_to holds a tick: each is noted only while the other is u32(-1) (Task 18 of plan 2)
	bool                m_after_difference;    // this run returns to that tick: a second difference ends it (STALE), no further reload
	bool                m_armed;               // the world stands at tick 0 with the program prepared, not started: the next run arms its start
	bool                m_hold_rest;           // the takeover frame of a return to tick 0 is held from the autostart point on
	bool                m_text_refused;        // the last text the user gave was refused: the status stays STALE
	bool                m_extend;              // the work-range end moved: the simulation goes on from the end of the path
	bool                m_limit_moved;         // a work-range request was taken: whether the path grows is decided when the session stands in Edit (ApplyTimeRequests)
	u32                 m_limit;
	u32                 m_known_horizon;       // the horizon tick of the last run (or of the stored path at the open), 0 when unknown: the progress of a run
	STASTraceRecord     m_run_origin;          // the first record of the current run, raw
	SSample             m_path_origin;         // sample 0 of the path: re-run samples are rebased onto it
	bool                m_sim_render;
	float               m_play_speed;
	float               m_play_due_ms;         // the wall-clock accumulator of play
	CTimer              m_play_clock;

	// The live run.
	bool                m_req_live;
	int                 m_req_live_pace;
	int                 m_live_pace;           // 0 real time, 1 as outside, 2 fast
	CPath               m_live;                // the samples of the last live run, rebased onto sample 0 of the path
	bool                m_live_valid;          // m_live belongs to the current text
	int                 m_live_finish;         // the sample of the tick on which the live program finished, -1 before
	bool                m_live_ended;          // the end is decided: later samples are not recorded
	std::string         m_live_end_reason;
	u32                 m_live_return;         // the playhead before the live run: Edit returns there
	float               m_live_due_ms;         // the wall-clock accumulator of the real-time pace
	CTimer              m_live_clock;
	u32                 m_perturb_tick;        // u32(-1) when none
	bool                m_perturb_every;       // every run is perturbed, by 0.001 rad times m_perturb_count
	u32                 m_perturb_count;
	int                 m_live_end_kind;       // ELiveEnd (core/TasEdPath.h) of the last live run
	u32                 m_live_reject_tick;    // the live tick on which the last live run was answered No at a level changer (OnLevelChangeRejected), u32(-1) none
	bool                m_live_reject_stays;   // that No had no reject point
	u32                 m_live_changer_tick;   // the live tick on which the last live run met a level changer (OnLevelChangeRequested), u32(-1) none
	std::vector<SBotJump> m_bot_jumps;         // the strafebot's summaries of the predicted path (ApplyJumpSummaries), sorted by index_start
	std::string         m_also_autostarts;
	float               m_open_start[3];       // the actor of the save at the open: the start of FindAlsoAutostarts until the path has a sample
	bool                m_rejudge_due;         // a run replaced predicted samples or its horizon shortened the path: the kept live run is judged again
	CTimer              m_live_wall;           // wall time of the paced part of the live run, from the takeover or the last precache frame
	u32                 m_live_paced_from;     // the live samples before the paced part (precache frames)
	CTimer              m_play_wall;           // wall time of the current play
	u32                 m_play_from;           // the playhead where it started

	// The live blasts on the actor of the runs that record or compare the path (design 2026-12-09-tas-grenade-stable, A1, A2):
	// in the session only, not in a checkpoint, the path cache or the project. m_run_serial: the run number of CLiveBlasts,
	// raised at every takeover of a prediction boot (TakeOver, the first boot's in OnAutostartPoint).
	CLiveBlasts         m_live_blasts;
	u32                 m_run_serial;
	// S12: the value of tas_grenade_stable the recorded path was made with, noted where the path is recorded anew (ResetRun;
	// the open and the constructor set it to the switch); m_env_refused: a value whose reload was refused (the save is
	// gone; AdvPlan does not try it again every frame), -1 none.
	BOOL                m_env_grenade_stable;
	int                 m_env_refused;

	// The round trip of the actor savestate (TasEdSessionState.cpp).
	u32                 m_req_selftest;        // 0 none, 1 state, 2 state_corrupt
	struct SStateSelftest* m_selftest;
	u32                 m_lift_tick;           // u32(-1) when none
	float               m_lift_metres;
};

CSession& Session();
bool SessionActive();     // State() != eStateIdle
bool SessionSaving();     // the session's own save (the dead save of a level_hardreload boot, CSession::HardReloadBoot, or the live save of a level_reload boot, CSession::SoftReloadSave) is under way: the console's save guard lets it through

// The document of the session (TasEdSessionModel.cpp), called by the session at these points.
void ModelOnOpen();       // the session was opened: the text becomes the document; a recovery copy is looked for
void ModelOnFrame();      // first thing of every PlanFrame of an open session: the edits of the frame go to the simulation
bool ModelPending();      // edits not yet given to the simulation, or a save waits for its verification
void ModelOnShutdown();   // the session ends: the recovery copy goes when nothing was changed

// The editor's frame (TasEdFrame.cpp), called by the session at these points.
void FrameRun(bool loading);   // every PlanFrame of an open session after its requests: input, shell, view, renderers; loading: input dropped, nothing drawn
void FrameSessionEnd();        // the session ends: nothing drawn any more, the shell lets the model go

// The name of a script file (TasEdSessionSave.cpp), one computation for the document and the session's tokens.
std::string ScriptFileName(LPCSTR path);   // the file name of a script path, lower case, with its extension
std::string ScriptBaseName(LPCSTR path);   // the same without the extension: the name a script is parsed with

}

// Console commands of the editor, the test driver's "@wait editor <state>" (TasEdConsole.cpp).
void TasEdRegisterConsoleCommands();
