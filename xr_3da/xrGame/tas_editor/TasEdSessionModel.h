#pragma once

// The editing session as the front end's model (core/TasEdModel.h; spec 9.5 to 9.7, 11.4, X4): the
// session's script as a document, undoable edits that go to the simulation once a frame, the save
// with its check and verification (TasEdSessionSave.cpp) and the recovery copy. The session
// (TasEdSession.h) calls the hooks ModelOnOpen, ModelOnFrame, ModelPending and ModelOnShutdown.
//
// A file that includes this header needs the include directory of xr_3da (the front-end headers
// include a bare "TASScriptGrammar.h").

#include "core/TasEdModel.h"

namespace tased {

// A throw of a live run that is only compared (Verify), with the live flight track of its object (design
// 2026-11-27-tas-fire-zoom-prediction, 5.6): the object's position at every live sample from the throw's sample on,
// until the object is gone or 30 s passed (track[k] belongs to live sample t.index + k). A test aid: not drawn.
// CSession::LiveThrows (TasEdSession.h) hands them out.
struct SLiveThrow { SThrow t; std::vector<SVec> track; bool tracking; };

class CSessionModel : public IEditorModel {
public:
	CSessionModel();

	// IEditorModel
	virtual const SDocument& Document() const;
	virtual unsigned DocumentRevision() const;
	virtual bool Apply(const SEdit& edit, std::string* out_error = 0);
	virtual void BeginEditGroup();
	virtual void EndEditGroup();
	virtual void CancelGroup();
	virtual bool Undo();
	virtual bool Redo();
	virtual bool CanUndo() const;
	virtual bool CanRedo() const;
	virtual bool Dirty() const;
	virtual bool Save(std::string* out_error = 0);
	virtual size_t SampleCount() const;
	virtual const SSample& Sample(size_t tick) const;
	virtual size_t SimulatedTo() const;
	virtual size_t LiveSampleCount() const;
	virtual const SSample& LiveSample(size_t tick) const;
	virtual unsigned PathRevision() const;
	virtual void Status(SStatusView& out) const;
	virtual void Info(SInfoView& out) const;
	virtual int TokenTick(int item) const;
	virtual unsigned Playhead() const;
	virtual bool Playing() const;
	virtual float PlaySpeed() const;
	virtual void Seek(unsigned tick);
	virtual void Step(int ticks);
	virtual void Play(float speed);
	virtual void Pause();
	virtual void LiveRun(int pace);
	virtual void Verify();
	virtual void ResetByReload();
	virtual bool ActorAtPlayhead() const;
	virtual void SetInteractive(bool on);
	virtual void SetWorkEnd(unsigned tick);
	virtual unsigned WorkEnd() const;
	virtual size_t LevelChangerCount() const;
	virtual void LevelChanger(size_t index, SLevelChangerView& out) const;
	virtual bool TakeToast(std::string& out_text, int& out_kind);
	virtual void Close(int how);
	virtual int AmbientStrafebot() const;
	virtual bool CompareLoad(const char* script_key, std::string* out_error);
	virtual void CompareClear();
	virtual size_t CompareSampleCount() const;
	virtual const SSample& CompareSample(size_t tick) const;
	virtual const char* CompareName() const;
	virtual unsigned StartHash() const;
	virtual unsigned CompareStartHash() const;
	virtual int CompareFinishTick() const;
	virtual size_t ProjectCount() const;
	virtual const char* ProjectKey(size_t index) const;
	virtual int SettingCount() const;
	virtual void SettingGet(int index, SSettingView& out) const;
	virtual void SettingSet(int index, int choice);
	virtual bool LiveRunning() const;
	virtual bool SaveVerifying() const;
	virtual void SetPlaySpeed(float speed);
	virtual int FinishTick() const;
	virtual void Advance(int node, unsigned tick);
	virtual unsigned WorldEpochTick() const;
	virtual void SetLivePrediction(bool on);
	virtual bool LivePrediction() const;
	virtual bool OutsideChanged() const;
	virtual bool SaveOver(std::string* out_error = 0);
	virtual int LiveChangerTick() const;
	virtual size_t BotJumpCount() const;
	virtual bool BotJump(size_t index, SBotJumpView& out) const;
	virtual size_t ThrowCount() const;
	virtual bool ThrowAt(size_t i, SThrowView& out) const;
	virtual std::string MovedObjectName(unsigned tick) const;
	virtual bool MarkerZonesText(std::string& out_text, std::string& out_path) const;
	virtual bool ExportLookup(const std::string& name, SExportView& out) const;
	virtual bool Export(const std::string& name, bool overwrite, std::string* out_error = 0);
	virtual bool ReplaceScriptText(const std::string& bytes, std::string* out_error = 0);

	// The session's side.
	void OnOpen();
	void OnFrame();
	bool Pending() const;
	bool EditsSettled() const { return m_group_depth == 0 && !m_text_pending; }   // no drag open, no edit waiting for its flush
	void OnShutdown();
	bool Recover(std::string& out_error);              // tas_editor_recover: the offered found recovery copy (the newest) becomes the document, as an edit, and is removed
	bool DiscardRecovery(std::string& out_error);      // tas_editor_recover discard: the offered found recovery copy is removed
	bool LoadText(const std::string& bytes, std::string& out_error);   // tas_editor_load_text: a script text becomes the document as one undoable edit
	void PushToast(const std::string& text, int kind);
	void TakeSessionToasts();                          // the session's toasts (CSession::TakeToast) into the one queue
	void DiscardOnClose();                             // tas_editor_close discard: the session's recovery copy goes at the end (OnShutdown)

	// The save (TasEdSessionSave.cpp).
	bool SaveNow(bool verify, std::string& out_error);
	void StartVerification();                          // the live run of a verification at the pace tas_editor_verify_pace names, with its log line
	std::string SaveTarget(std::string* out_error) const;   // the file a save writes: the script's own when it lies under the application-data root, else its override; "" when none
	bool ChangeQuietlyAsStep(const SEdit& edit, std::string* out_error = 0);   // ChangeQuietly that is an undo step of its own (a camera bookmark); inside an open group it is no step
	bool ChangeQuietly(const SEdit& edit, std::string* out_error = 0);   // a change of the header or of [editor] that leaves the program as it is: no history, no new run; FALSE (with the reason) when the document refuses it

	// Statistics and the comparison (plan 3 Task 8, TasEdSessionSave.cpp for the files).
	std::string CacheFile(LPCSTR script_key) const;    // where the path cache of that script lives; "" when it is not in the library
	bool PathSettled() const;                          // the path is complete for Session().Text(): it may be stored
	bool WriteCache();                                 // the path cache of this project, for Session().Text()
	std::string Snapshot();                            // tas_editor_snapshot: the current path kept as "snapshot_<n>"; its name
	const CPath& ComparePath() const { return m_cmp_path; }

private:
	void Record(const SDocument& before);
	void DocumentChanged(bool simulate);
	void Flush();
	bool SameProgram(const std::string& a, const std::string& b) const;   // the replayer runs the same program from both texts (Flush: no new text)
	bool WriteRecovery();                              // TRUE when the session's own copy now holds the document
	void RemoveRecovery();
	void OfferRecovery();                              // the newest found recovery copy becomes the offered one, with its log line and toast
	std::string KeepFoundCopy(const std::string& bytes);   // the bytes as the first free found copy of the save target; its path, "" when none could be written
	void CheckStoredVerification();
	void FinishVerification();
	void StoreVerification();                          // the verified_ keys of the current path (hash, ticks, finish, environment, pace, script, save), as quiet changes
	void SaveVerificationKeys();                       // SaveNow: keeps, writes or empties the verified_ keys, so that they belong to the saved text
	bool ClearVerificationKeys();                      // empties the verified_ keys that have a value, as quiet changes; TRUE when one had
	void SaveStartWorldKeys();                         // SaveNow (plan 2026-12-03-tas-loot-live-vs-true, W1): writes the start_* keys of a prediction, or empties stale ones
	bool ClearStartWorldKeys();                        // empties the start_* keys that have a value, as quiet changes; TRUE when one had
	bool StartEnvMatches() const;                      // the file's start_env is absent or equals this boot's (a stored verification holds only then)
	bool ReplaceDocument(const std::string& bytes, std::string& out_error);   // bytes that parse as an editable script become the document, one undo step
	std::string Environment() const;
	std::string VerificationPace() const;              // "fast" or "real": the pace of the current verdict, as verified_pace stores it
	std::string ScriptTokens() const;                  // the token texts of the document's [script_event] in order, one per line: the program as SameProgram compares it
	void NoteVerifiedScript();                         // m_verified_script for the document as read or written now
	std::string ScriptTokensHash() const;              // the hash of ScriptTokens that verified_script stores
	std::string SaveHashText() const;                  // the hash of the project's save as verified_save stores it, "" when the save could not be read

	SDocument                m_doc;
	unsigned                 m_doc_revision;
	CHistory                 m_history;            // undo and redo, groups and their cancel (core/TasEdDocument.h)
	int                      m_group_depth;        // the model's own: no undo or redo while a group is open
	SDocument                m_group_doc;          // the document at the outer BeginEditGroup
	bool                     m_text_pending;       // an edit of this frame waits for Flush
	bool                     m_text_held;          // Flush held the pending text back for an open drag (SStatusView::held)
	std::string              m_saved_bytes;        // the bytes of the file as last read or written
	bool                     m_outside_changed;    // the last save was refused: the file is not m_saved_bytes any more (OutsideChanged)
	bool                     m_save_over;          // SaveOver's save: an outside change is kept as a found copy and written over
	mutable unsigned         m_dirty_revision;
	mutable bool             m_dirty;
	bool                     m_recovery_due;       // a change since the last recovery copy
	bool                     m_own_copy;           // "<file>.autosave" is this session's own: written by it and not removed since (only such a copy is replaced or removed)
	bool                     m_foreign_copy;       // a copy under that name is not this session's and could not be moved to a found name: no copy is written
	u32                      m_last_change_ms;
	std::string              m_recovery_found;     // path of the offered found recovery copy, the newest of "<file>.autosave.found", "<file>.autosave.found2" and so on, while one exists
	std::vector<std::pair<std::string, int> > m_toasts;
	bool                     m_stored_checked;     // the first prediction was compared with the stored verification
	bool                     m_stored_first;       // E2: the first compare of this open is still to come (only it says "verify again")
	std::string              m_verified_script;    // the token texts (ScriptTokens) the file's verified_ keys belong to, as last read or written; "" without keys
	bool                     m_verify_wait;        // a save waits for its verification
	u32                      m_verify_live_runs;
	u32                      m_verify_live_refusals;
	bool                     m_interactive;
	bool                     m_discard_recovery;   // the user discarded the edits (Close with kCloseDiscard): the session's recovery copy goes at the end
	bool                     m_cache_due;          // a save waits for its path to settle to write the cache
	bool                     m_cache_written;      // the last cache write of this open: its script hash and path hash, to skip an equal write
	u32                      m_cache_script_hash, m_cache_path_hash;
	u32                      m_save_hash;          // FNV-1a of the project's save file, read once at the open (the start hash's part)
	bool                     m_save_hash_ok;       // m_save_hash was read: the save exists and could be read
	mutable u32              m_open_start_hash;    // the start hash this open last worked out (StartHash while the path has no sample), kStartHashUnknown before
	CPath                    m_cmp_path;           // the comparison: the other path, its name, start hash and finish (-1 none)
	std::string              m_cmp_name;
	u32                      m_cmp_hash;
	int                      m_cmp_finish;
	mutable bool             m_projects_valid;     // the projects of this level, worked out on first use
	mutable std::vector<std::string> m_projects;
	struct SSnapshot { std::string name; CPath path; u32 start_hash; int finish; };
	std::vector<SSnapshot>   m_snapshots;
	void SyncThrows() const;                           // m_throw_views for the session's throws: only new or changed records and tracks are made again (design 2026-11-27-tas-physics-prediction, 6.2)
	mutable std::vector<SThrowView> m_throw_views;     // the flights of Session().Throws(), one per record, in its order
	mutable std::vector<u32> m_throw_stamps;           // per view: the stamp of the track it was made from (CSession::ThrowTrackStamps)
	mutable std::vector<size_t> m_throw_track_sizes;   // per view: the length of that track
	mutable u32              m_throw_revision;         // Session().ThrowsRevision() they were made for, u32(-1) before
	mutable unsigned         m_throw_path_end;         // the path's last sample they were made for, UINT_MAX for none (a cut flight depends on it)
	bool UsesStrafebot() const;                        // the script uses the strafebot (Info's tick length warning)
	mutable bool             m_strafe_valid, m_strafe_used;     // UsesStrafebot's answer for these revisions and this ambient state
	mutable unsigned         m_strafe_doc_revision, m_strafe_path_revision;
	mutable int              m_strafe_ambient;
};

CSessionModel& SessionModelImpl();
IEditorModel& SessionModel();                          // valid while a session is open

// The flight of a throw of the last live run that was only compared, from its live flight track (design
// 2026-11-27-tas-physics-prediction, 6.1, 6.4): the console's "tas_editor_projectiles live".
void LiveThrowFlight(const SLiveThrow& lt, SFlight& out);

// For the console: the item index of item <index> of node <node> (among the items that run when the
// node's wait resolves), -1 when there is none. Index -1 is the node's own wait (node above 0; -1 when it
// has none): tas_editor_item_set <node> -1 <token> replaces the wait, as the inspector does.
int NodeItem(const SDocument& doc, int node, int index);

// File helpers of the session (TasEdSessionSave.cpp).
bool WriteFileReplacing(LPCSTR path, const std::string& bytes, std::string& out_error);   // through "<path>.tmp" and a rename
bool ReadFileBytes(LPCSTR path, std::string& out);    // the whole file; false when it cannot be opened
std::string editor_value(const SDocument& doc, const char* key);   // the value of a key of [editor], "" when it is not there

}

extern int g_tas_editor_verify_on_save;                // tas_editor_verify_on_save: a preference, saved in the configuration
extern u32 g_tas_editor_verify_pace;                   // tas_editor_verify_pace real|fast (0, 1): the pace of Verify and of a save's verification; saved in the configuration
extern float g_tas_editor_grid_step;                   // tas_editor_grid_step: metres of grid snapping, one of c_tas_editor_grid_steps; saved in the configuration
extern float g_tas_editor_angle_step;                  // tas_editor_angle_step: degrees of angle snapping, one of c_tas_editor_angle_steps; saved in the configuration
static const float c_tas_editor_grid_steps[]	= { 0.1f, 0.25f, 0.5f, 1.f };
static const float c_tas_editor_angle_steps[]	= { 1.f, 5.f, 15.f };
