#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include <string>
#include <vector>
#include <map>
#include "TasEdJobs.h"
#include "TasEdSession.h"
#include "TasEdBrowser.h"
#include "TasEdProjects.h"
#include "TasEdSaves.h"
#include "../../TASLockstep.h"
#include "../../TASReplayer.h"
#include "../../TASLevelReload.h"
#include "../../SpeedrunTimer.h"
#include "../../xr_ioconsole.h"
#include "../ai_space.h"
#include "../alife_simulator.h"
#include "../Actor.h"
#include "../CharacterPhysicsSupport.h"
#include "../PHMovementControl.h"
#include "../Level.h"
#include "../MainMenu.h"
#include "../xrMessages.h"
#include "../../SrmPure.h"

// Start-state jobs (spec 10.3, 21.8 P1, P4 to P7; TasEdJobs.h). A job is a session of a second kind:
// it borrows what an editing session borrows (the replayer, lockstep, the real-input block, the
// speedrun timer, the replayer's session flag and observer, the frame loop's host) and gives it back
// when it ends. It asks the frame loop for normal (Pass) frames only, so the game runs as it would;
// it does its work in PlanFrame, which runs on the main thread before the frame's FrameMove, and in
// OnAutostartPoint, the replayer's decision point after every load, which it answers with "nothing", and in OnLiveSavePoint,
// right after a scheduler pass that ran unpaused with the actor (a level_reload job's save, plan 2026-11-30-level-reload-timing).
//
// How a job ends, and where the user's files it copied aside are put back:
// - done: right after the engine's file was copied to the project save, before the script is written;
// - failed (a load that did not reach a ready level, a dead actor, no rest, a save that failed): in Finish;
// - "quit", "disconnect" or the application's end (OnAppEnd): JobOnQuit, then Finish;
// - a load typed by the user ("load"): JobOnForeignLoad, then Finish;
// - a level destroyed when the job did not unload it: JobOnLevelDestroy, then Finish;
// - the game killed or crashed: JobRestoreBackups at the next game start (CGamePersistent::OnAppStart),
//   which destroys nothing: a file that lies under the user's name by then is moved aside first;
// - a way back that fails inside the process: its entry stays and is tried again on the next frames
//   (TasEdJobsOnFrame) and at the job's end, and the job's last status says so;
// - a level changer touched or the change-level dialog confirmed: nothing is sent; JobOnLevelChange, then Finish;
// - a second job or an editing session requested: refused while a job runs, nothing is copied twice;
// - "tas_editor_job cancel" while the job waits for the actor or for acceptance: in End (Finish's common part).
//
// After the actor was brought to its start (typed coordinates, an arrival, the current position) the
// world runs in lockstep ticks, live and without input, until the actor rests on the ground (P7, fix
// round 2 of Task 5). The job then shows the settled position, holds the world and saves only on
// "tas_editor_job accept"; an actor that was at rest where it stood (the current position) is saved
// at once.

namespace tased {

namespace {
	const char* const	c_log_prefix		= "[tas_editor]";
	const char* const	c_backup_suffix		= ".tas_backup";     // a copy of the user's file: the name does not end in .sav
	const char* const	c_absent_suffix		= ".tas_absent";     // the user had no such file: the job's file is removed again
	const char* const	c_replaced_suffix	= ".tas_replaced";   // at game start: a file that lay under the user's name, kept (then numbered)
	const u32			c_replaced_max		= 99;                // ".tas_replaced" up to ".tas_replaced99"
	const u32			c_retry_ms			= 1000;              // a failed way back is tried again on the next frame, then once a second
	const char* const	c_new_game_level	= "l01_escape";      // where a new game starts
	const float			c_load_limit_s		= 300.f;             // a load (or a level change) that takes longer fails the job
	const u32			c_rest_ticks		= 50;                // ticks in a row at rest on the ground that count as rest (P7)
	const u32			c_rest_tick_limit	= 2000;              // the actor must come to rest within this many ticks
	const float			c_rest_epsilon		= 0.001f;            // per tick, of position and velocity: the replayer's settle test (TASReplayer.cpp)
	const char* const	c_no_rest			= "the actor did not come to rest";
	bool				s_restless			= false;             // "tas_editor_dev job_restless 1": the rest test never passes (a test aid)
	bool				s_putback_fails		= false;             // "tas_editor_dev job_putback_fail 1": every way back in the process fails (a test aid)
	const float			c_zone_half_extent	= 0.1f;              // the start zone is a box of 0.2 m

	enum EJobState { eJobIdle = 0, eJobLoading, eJobChanging, eJobMove, eJobArrived, eJobResting, eJobAccepting, eJobPicture };

	// The path of a file in the saves folder.
	void saves_path(LPCSTR file_name, string_path& out)
	{
		FS.update_path					(out, "$game_saves$", file_name);
	}

	bool file_stamp(LPCSTR path, u32& size, u64& time)
	{
		WIN32_FILE_ATTRIBUTE_DATA		data;
		if (!GetFileAttributesExA(path, GetFileExInfoStandard, &data) || (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
			return false;
		size							= data.nFileSizeLow;
		time							= (u64(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
		return true;
	}

	bool file_exists(LPCSTR path)
	{
		u32 size; u64 time;
		return file_stamp(path, size, time);
	}

	// The part of a path after its last backslash.
	LPCSTR file_part(LPCSTR path)
	{
		LPCSTR slash					= strrchr(path, '\\');
		return slash ? slash + 1 : path;
	}

	// The reason the system gives for an error, in English when the system has that text, on one line
	// and without its closing full stop.
	void system_reason(u32 error, string256& out)
	{
		out[0]							= 0;
		DWORD length					= FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, error,
											MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), out, sizeof(out), NULL);
		if (!length)
			length						= FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, error, 0, out, sizeof(out), NULL);
		if (!length)
		{
			strcpy_s					(out, sizeof(out), "the system gives no text for it");
			return;
		}
		out[sizeof(out) - 1]			= 0;
		for (char* p = out; *p; ++p)
			if (*p == '\r' || *p == '\n')
				*p						= ' ';
		size_t end						= xr_strlen(out);
		while (end && (out[end - 1] == ' ' || out[end - 1] == '.'))
			out[--end]					= 0;
	}

	// Moves the file at path to "<path>.tas_replaced", or to "<path>.tas_replaced2" and on, the first
	// name that is free: never over a file (no MOVEFILE_REPLACE_EXISTING). A rename keeps the file's
	// bytes and attributes and works on a read-only file too. A move that fails (another program holds
	// the file, every name is taken) names nothing: out_aside is empty, and the system's error is kept.
	bool move_aside_numbered(LPCSTR path, string_path& out_aside)
	{
		for (u32 n = 1; n <= c_replaced_max; ++n)
		{
			if (n == 1)
				_snprintf_s				(out_aside, sizeof(out_aside), _TRUNCATE, "%s%s", path, c_replaced_suffix);
			else
				_snprintf_s				(out_aside, sizeof(out_aside), _TRUNCATE, "%s%s%u", path, c_replaced_suffix, n);
			if (GetFileAttributesA(out_aside) != INVALID_FILE_ATTRIBUTES)
				continue;
			if (MoveFileExA(path, out_aside, MOVEFILE_WRITE_THROUGH))
				return true;
			const DWORD error			= GetLastError();
			if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS)
			{
				out_aside[0]			= 0;
				SetLastError			(error);
				return false;
			}
		}
		out_aside[0]					= 0;
		SetLastError					(ERROR_FILE_EXISTS);
		return false;
	}

	// Puts the copy aside back under the user's name, over the file the job's engine wrote there. A
	// user's file with the read-only attribute (the engine could not write it, so it is intact) cannot
	// be replaced by MoveFileEx (error 5): its attribute is lifted for the move. The copy was made by
	// CopyFile, which keeps the attributes, so the file put back is read-only again.
	bool put_back(LPCSTR aside, LPCSTR path)
	{
		if (MoveFileExA(aside, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
			return true;
		DWORD error						= GetLastError();
		const DWORD attributes			= GetFileAttributesA(path);
		if (error == ERROR_ACCESS_DENIED && attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY)
			&& SetFileAttributesA(path, attributes & ~FILE_ATTRIBUTE_READONLY))
		{
			if (MoveFileExA(aside, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
				return true;
			error						= GetLastError();
			SetFileAttributesA			(path, attributes);
		}
		SetLastError					(error);
		return false;
	}

	// The last byte comparison of a way back that is tried again once a second: while neither file changed
	// (size and time), its answer stands and nothing is read again.
	struct SCompare {
		bool		valid, same;
		u32			size_a, size_b;
		u64			time_a, time_b;
	};

	bool same_bytes_cached(LPCSTR a, LPCSTR b, SCompare* cache)
	{
		u32 size_a = 0, size_b = 0; u64 time_a = 0, time_b = 0;
		if (!file_stamp(a, size_a, time_a) || !file_stamp(b, size_b, time_b))
			return false;
		if (cache && cache->valid && cache->size_a == size_a && cache->size_b == size_b && cache->time_a == time_a && cache->time_b == time_b)
			return cache->same;
		const bool same					= FilesSameBytes(a, b);
		if (cache)
		{
			cache->valid				= true;
			cache->same					= same;
			cache->size_a				= size_a;
			cache->size_b				= size_b;
			cache->time_a				= time_a;
			cache->time_b				= time_b;
		}
		return same;
	}

	// The copy aside can be renamed now: opened the way a rename opens it (delete access, every sharing
	// allowed), so that a copy another program holds is found before the user's file is moved aside, and
	// a retry once a second does not rename the user's file aside and back again and again.
	bool can_rename(LPCSTR path)
	{
		HANDLE handle					= CreateFileA(path, DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
		if (handle == INVALID_HANDLE_VALUE)
			return false;
		CloseHandle						(handle);
		return true;
	}

	// Removes a file that may be read-only (a copy aside: CopyFile keeps the attributes of the user's file).
	bool remove_file(LPCSTR path)
	{
		const DWORD attributes			= GetFileAttributesA(path);
		if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY))
			SetFileAttributesA			(path, attributes & ~FILE_ATTRIBUTE_READONLY);
		if (DeleteFileA(path))
			return true;
		const DWORD error				= GetLastError();
		if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY))
			SetFileAttributesA			(path, attributes);
		SetLastError					(error);
		return false;
	}

	// The way back that destroys nothing: the game's start, and every way back inside the process once the
	// job has ended (from then on the user has the game, and what lies under the name cannot be shown to be
	// the job's). For a copy aside: a file under the name that equals the copy byte for byte stays and the
	// copy is removed; any other file there is moved to "<name>.tas_replaced[N]" (never over a file) and the
	// copy is moved back without replacing anything; when that last move fails, the file moved aside goes
	// back under its name. For a marker: the marker goes first (a marker that cannot be removed must not
	// move a file aside again and again), then the file under the name is moved aside the same way.
	// io_marker_gone: the marker was removed by an earlier attempt, only the move aside is left.
	// out_replaced names the file moved aside, empty when none was. When every numbered name is taken
	// (move_aside_numbered, error 80), nothing is moved and nothing is replaced: the copy stays aside and
	// the way back waits; the browser's line and the start's line say so (JobSetAsideNotice).
	// cache: the last byte comparison of this way back (a retry), or NULL.
	bool restore_keeping(LPCSTR path, LPCSTR aside, bool marker, bool& io_marker_gone, string_path& out_replaced, u32& out_error, SCompare* cache)
	{
		out_replaced[0]					= 0;
		out_error						= 0;
		bool ok							= true;
		if (!marker)
		{
			if (file_exists(path) && same_bytes_cached(path, aside, cache))
			{
				ok						= remove_file(aside);
				if (!ok)
					out_error			= u32(GetLastError());
				return ok;
			}
			if (file_exists(path))
				ok						= can_rename(aside) && move_aside_numbered(path, out_replaced);
			if (ok && !MoveFileExA(aside, path, MOVEFILE_WRITE_THROUGH))
			{
				ok						= false;
				out_error				= u32(GetLastError());
				if (out_replaced[0] && MoveFileExA(out_replaced, path, MOVEFILE_WRITE_THROUGH))
					out_replaced[0]		= 0;
			}
		}
		else
		{
			if (!io_marker_gone)
			{
				// A marker that cannot be deleted as it is (read-only, held) stays, and so does the file.
				ok						= !!DeleteFileA(aside);
				io_marker_gone			= ok;
			}
			if (ok && file_exists(path))
				ok						= move_aside_numbered(path, out_replaced);
		}
		if (!ok && !out_error)
			out_error					= u32(GetLastError());
		return ok;
	}

	// One of the user's files that the engine will write during the job.
	struct SBackup {
		string64	file_name;      // in the saves folder, with .sav
		bool		existed;        // the user had the file: it was copied to <file>.tas_backup
		bool		marker_gone;    // a way back after the job's end removed the marker; the move aside of the file is left
		SCompare	compare;        // the last byte comparison of the file under the name with the copy (a retry)
		u32			size;
		u64			time;
		u32			failures;       // ways back that failed so far: the entry stays and is tried again
		u32			error;          // the system's error of the last failure
	};

	bool level_present(LPCSTR level_name, string64& out_name)
	{
		xr_vector<SLevelInfo>			levels;
		LevelList						(levels);
		for (u32 i = 0; i < levels.size(); ++i)
			if (!_stricmp(levels[i].name, level_name) && levels[i].present_on_disk)
			{
				strcpy_s				(out_name, sizeof(out_name), levels[i].name);
				return true;
			}
		return false;
	}

	bool same_level(LPCSTR a, LPCSTR b)
	{
		return tasg::NormalizeLevelKey(a ? a : "") == tasg::NormalizeLevelKey(b ? b : "");
	}

	bool game_running(string256& out_error)
	{
		if (!g_pGameLevel || !g_actor || !ai().get_alife())
		{
			strcpy_s					(out_error, sizeof(out_error), "no game is running");
			return false;
		}
		if (!Actor()->g_Alive())
		{
			strcpy_s					(out_error, sizeof(out_error), "the actor is dead");
			return false;
		}
		return true;
	}

	// The game a start without a base save uses: the user's running game, never the level a session
	// left under the browser (spec W5).
	bool running_game(string256& out_error)
	{
		if (BrowserHoldsSessionLevel())
		{
			strcpy_s					(out_error, sizeof(out_error), "the level left by an editing session is not a running game: choose a save");
			return false;
		}
		return game_running(out_error);
	}

	// A save the job may load or copy: it exists, is not the quicksave or the autosave, and the editor's reader takes it.
	bool usable_save(LPCSTR name, SSaveInfo& info, string256& out_error)
	{
		// The quicksave and the autosave are the user's own and are never the base of a project's save.
		if (name && SaveNameIsRefused(name))
		{
			SaveRefusedSentence			(name, out_error);
			return false;
		}
		SaveRescan						();
		if (!name || !name[0] || !SaveExists(name))
		{
			_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "save '%s' not found", name ? name : "");
			return false;
		}
		if (!SaveRead(name, info))
		{
			_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "save '%s' cannot be used: %s", name, info.problem);
			return false;
		}
		return true;
	}

	LPCSTR type_text(int type, int reload)
	{
		if (type == tasg::eScriptLevel && reload == tasg::eReloadHard)
			return "level_hardreload";
		if (type == tasg::eScriptLevel && reload == tasg::eReloadSoft)
			return "level_reload";
		return type == tasg::eScriptLevel ? "level" : (type == tasg::eScriptDefault ? "default" : "extended");
	}

	// <user>_quicksave in lower case with the extension given ("" for the save's name).
	void quicksave_name(LPCSTR extension, string64& out)
	{
		_snprintf_s					(out, sizeof(out), _TRUNCATE, "%s_quicksave%s", Core.UserName, extension);
		_strlwr						(out);
	}
}

// ---------------------------------------------------------------------------------------------
// The job.

class CJob : public ITASEditorHost, public ITASEdObserver {
public:
	CJob() : m_state(eJobIdle), m_active(false), m_ended(false), m_saving(false), m_expect_unload(false), m_borrowed(false), m_accept(false)
	{
		m_soft_armed = false;
		m_project_save_early = false;
		strcpy_s(m_status, sizeof(m_status), "idle");
		ZeroMemory(&m_request, sizeof(m_request));
		m_project_save[0] = 0;
		m_requested.set(0.f, 0.f, 0.f);
		m_settled.set(0.f, 0.f, 0.f);
		m_settled_yaw_deg = m_moved = 0.f;
		m_retry_ms = 0;
		m_end_status[0] = 0;
		m_restored_later = false;
	}

	bool Active() const		{ return m_active; }
	bool Ended() const		{ return m_ended; }
	// the job's own save
	bool Saving() const		{ return m_saving; }
	bool WaitsForAcceptance() const	{ return m_active && m_state == eJobAccepting && !m_accept; }
	bool AcceptanceFacts(string128 out_lines[4]) const;
	LPCSTR Status() const	{ return m_status; }

	bool Start(const SNewProject& request, string256& out_error);
	void Fail(LPCSTR reason);
	void Refuse(LPCSTR reason);
	void OnLevelDestroy();
	bool Accept(string256& out_error);
	bool Cancel(string256& out_error);
	void RetryRestore();

	// ITASEditorHost
	virtual ETASEdFramePlan PlanFrame();
	virtual BOOL AfterTick()								{ return FALSE; }
	virtual BOOL RenderCamera(STASEdRenderCamera&)			{ return FALSE; }
	virtual void AfterRender()								{}
	// ITASEdObserver
	virtual TASProgramId OnAutostartPoint(BOOL early);
	virtual int AutostartPointTiming();
	virtual void OnTick(const STASEdTick&)					{}
	virtual void OnSample(const STASTraceRecord&)			{}
	virtual void OnProgramStopped(BOOL)						{}
	virtual void OnLoadingTitle()							{}
	virtual void OnLiveSavePoint();

private:
	bool Validate(const SNewProject& request, string256& out_error);
	bool MakeBackup(LPCSTR file_name, string256& out_error);
	bool RestoreBackups();
	void AddFailures(std::string& io_text) const;
	void LateStatus();
	void Borrow();
	void GiveBack();
	void SetStatus(LPCSTR text);
	void StartLoad(LPCSTR save_name, bool new_game);
	void SendLevelChange();
	bool EngineWrote(LPCSTR file_name);
	void TakeEngineSave(LPCSTR file_name, LPCSTR what);
	void SoftSave(bool hard_reload);
	void TakeQuicksave();
	void PictureWait();
	void BeginRest(const Fvector& requested);
	void Rest();
	void Settled();
	void Save();
	void Complete();
	void Finish(bool ok, LPCSTR text);
	void End(LPCSTR status);

	EJobState				m_state;
	bool					m_active, m_ended, m_saving, m_expect_unload, m_borrowed;
	bool					m_accept;              // "tas_editor_job accept": the next frame saves
	bool					m_soft_armed;         // a level_reload job's quicksave waits for the live save point (OnLiveSavePoint)
	bool					m_project_save_early;   // a reload-type job wrote the project save before Complete: End deletes it unless Complete took it over
	string256				m_status;
	SNewProject				m_request;
	string128				m_project_save;
	std::vector<SBackup>	m_backups;
	CTimer					m_clock;          // the current phase's time limit
	Fvector					m_requested;      // where the job put the actor: the moved distance is measured from it
	Fvector					m_settled;        // where the actor rested, its camera yaw in degrees and the distance moved (the acceptance page)
	float					m_settled_yaw_deg, m_moved;
	Fvector					m_last_position, m_last_velocity;
	bool					m_have_sample;
	u32						m_rest_ticks, m_wait_ticks;
	bool					m_change_after_load;   // an arrival from a loaded base game: the level change follows the load
	SBorrowedGame			m_saved;
	u32						m_retry_ms;            // when a failed way back was last tried
	string256				m_end_status;          // the status End set, before a note on a way back that failed
	std::string				m_gone;                // the user's files whose copy aside was gone at the way back: nothing was put back
	std::string				m_gone_later;          // the same, found by a way back after the job's end
	std::string				m_late_kept;           // after the job's end: the files found under a user's name and moved aside
	bool					m_restored_later;      // a way back after the job's end put a file back
};

namespace {
	CJob	s_job;
}

void CJob::SetStatus(LPCSTR text)
{
	// Cut to the buffer: a status joins file names and errors and may be longer.
	strncpy_s						(m_status, sizeof(m_status), text ? text : "", _TRUNCATE);
	Msg								("%s job status: %s", c_log_prefix, m_status);
	FlushLog						();
}

bool CJob::Validate(const SNewProject& r, string256& out_error)
{
	if (m_active)
	{
		strcpy_s					(out_error, sizeof(out_error), "a job is already running");
		return false;
	}
	if (!m_backups.empty())
	{
		// A way back of the last job failed and is tried again: a new job waits until it worked.
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "the user's file %s of the last job is not put back yet (error %u)", m_backups[0].file_name, m_backups[0].error);
		return false;
	}
	if (g_tas_editor_session || SessionActive() || Session().RequestsPending())
	{
		strcpy_s					(out_error, sizeof(out_error), "an editing session is open");
		return false;
	}
	if (!ProjectNameIsValid(r.name, out_error))
		return false;
	if (r.script_type != tasg::eScriptLevel && r.script_type != tasg::eScriptDefault && r.script_type != tasg::eScriptExtended)
	{
		strcpy_s					(out_error, sizeof(out_error), "the script type is level, level_hardreload, level_reload, default or extended");
		return false;
	}
	const bool level				= r.script_type == tasg::eScriptLevel;
	string64						level_name;
	level_name[0]					= 0;
	if (level && !level_present(r.level_name, level_name))
	{
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "level '%s' is not a level of the game that is present on the disk", r.level_name);
		return false;
	}
	// Default and extended scripts start from a save or the current position (spec 10.3).
	if (!level && r.start != eStartExistingSave && r.start != eStartCurrentPosition)
	{
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "a %s script starts from an existing save or the current position", type_text(r.script_type, r.reload));
		return false;
	}
	// The reload types (plan 2026-11-27-tas-level-reload-types, 3): a level script that starts from an arrival point (hard), or
	// from an arrival point or a new game (soft). Before the switch: every case of it returns (ruling L2).
	if (r.reload != tasg::eReloadNone && !level)
	{
		strcpy_s					(out_error, sizeof(out_error), "a reload type is a level script");
		return false;
	}
	if (r.reload == tasg::eReloadHard && r.start != eStartArrival)
	{
		strcpy_s					(out_error, sizeof(out_error), "a level_hardreload script starts from an arrival point");
		return false;
	}
	if (r.reload == tasg::eReloadSoft && r.start != eStartArrival && r.start != eStartNewGame)
	{
		strcpy_s					(out_error, sizeof(out_error), "a level_reload script starts from an arrival point or a new game");
		return false;
	}
	SSaveInfo						save;
	switch (r.start)
	{
	case eStartArrival:
		if (!same_level(r.arrival.level_name, level_name))
		{
			_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "the arrival leads into '%s', not into '%s'", r.arrival.level_name, level_name);
			return false;
		}
		{
			// W0 (plan 2026-12-03-tas-loot-live-vs-true, 2): the project save of level_hardreload and level_reload is a real
			// entry's reloaded state, so their base stands on another level; a plain level script is made as before, with a
			// warning, since objects online in its base keep their state where a real entry builds them anew.
			string128				base;
			LPCSTR base_level		= 0;
			if (!r.base_save[0])
			{
				if (!running_game(out_error))
					return false;
				strcpy_s			(base, sizeof(base), "the running game");
				base_level			= *Level().name();
			}
			else if (!xr_strcmp(r.base_save, "*new"))
			{
				strcpy_s			(base, sizeof(base), "a new game");
				base_level			= c_new_game_level;
			}
			else
			{
				if (!usable_save(r.base_save, save, out_error))
					return false;
				_snprintf_s			(base, sizeof(base), _TRUNCATE, "base save '%s'", r.base_save);
				base_level			= save.level_name;
			}
			if (base_level && same_level(base_level, level_name))
			{
				if (r.reload != tasg::eReloadNone)
				{
					_snprintf_s		(out_error, sizeof(out_error), _TRUNCATE, "%s is already on '%s': an arrival starts on another level; use a save from before the level changer", base, level_name);
					return false;
				}
				Msg					("%s warning: %s is already on '%s': objects that are online in it keep their state; a real entry from another level builds them anew", c_log_prefix, base, level_name);
				FlushLog			();
			}
			return true;
		}
	case eStartExistingSave:
		if (SaveNameIsRefused(r.base_save))
		{
			SaveRefusedSentence		(r.base_save, out_error);
			return false;
		}
		if (!usable_save(r.base_save, save, out_error))
			return false;
		if (level && !same_level(save.level_name, level_name))
		{
			_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "save '%s' is on level '%s', not on '%s'", r.base_save, save.level_name, level_name);
			return false;
		}
		return true;
	case eStartCoordinates:
		if (!_valid(r.position) || !_valid(r.yaw_deg))
		{
			strcpy_s				(out_error, sizeof(out_error), "the coordinates are not numbers");
			return false;
		}
		// Spec 10.3: typed coordinates start from a save of the level. The user's own running game is
		// never moved: its actor's place could not be given back after a cancel or a failure.
		if (!r.base_save[0])
		{
			strcpy_s				(out_error, sizeof(out_error), "a start by coordinates needs a base save of the level: choose a save, the running game is never moved");
			return false;
		}
		if (!usable_save(r.base_save, save, out_error))
			return false;
		if (!same_level(save.level_name, level_name))
		{
			_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "save '%s' is on level '%s', not on '%s'", r.base_save, save.level_name, level_name);
			return false;
		}
		return true;
	case eStartCurrentPosition:
		if (!running_game(out_error))
			return false;
		if (level && !same_level(*Level().name(), level_name))
		{
			_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "the running game is on level '%s', not on '%s'", *Level().name(), level_name);
			return false;
		}
		return true;
	case eStartNewGame:
		if (!same_level(c_new_game_level, level_name))
		{
			_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "a new game starts on '%s', not on '%s'", c_new_game_level, level_name);
			return false;
		}
		return true;
	}
	strcpy_s						(out_error, sizeof(out_error), "unknown start state");
	return false;
}

// Copies the user's file aside before the engine overwrites it (P5, P6). A file the user does not
// have gets a marker, so that the engine's new file is removed again.
bool CJob::MakeBackup(LPCSTR file_name, string256& out_error)
{
	SBackup							b;
	ZeroMemory						(&b, sizeof(b));
	strcpy_s						(b.file_name, sizeof(b.file_name), file_name);
	string_path						path, aside;
	saves_path						(file_name, path);
	b.existed						= file_stamp(path, b.size, b.time);
	_snprintf_s						(aside, sizeof(aside), _TRUNCATE, "%s%s", path, b.existed ? c_backup_suffix : c_absent_suffix);
	if (file_exists(aside))
	{
		// A copy of an earlier job that was not put back (the restore at game start failed): it is the
		// user's file, never overwritten.
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "an earlier copy of '%s' was not put back: %s", file_name, aside);
		return false;
	}
	bool ok							= false;
	if (b.existed)
		ok							= !!CopyFileA(path, aside, TRUE);
	else
	{
		FILE* f						= fopen(aside, "wb");
		ok							= f && fclose(f) == 0;
	}
	if (!ok)
	{
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "cannot copy '%s' aside (error %u)", file_name, u32(GetLastError()));
		DeleteFileA					(aside);
		return false;
	}
	m_backups.push_back				(b);
	Msg								("%s job copied %s aside", c_log_prefix, file_name);
	return true;
}

// The way back inside the process. While the job runs (right after the engine wrote, and at the job's
// end, which calls this before the job stops being active) the file under the user's name is the job's
// own: the engine has just written it and the guards keep every other writer out (TasEdSessionExists),
// so it may be replaced or deleted. Before the job ran (a refused start) and from the job's end on, the
// user may have written that name again: the way back then destroys nothing (restore_keeping, as at the
// game's start). A way back that fails keeps its entry: it is tried again on the next frames
// (RetryRestore), the job's last status names it. A copy or a marker that is gone (another game start
// put it back) leaves nothing to do: the file under the user's name is then not touched, and the job's
// last status says so. Returns whether something was put back, moved, found gone or failed for the first time.
bool CJob::RestoreBackups()
{
	const bool keeping				= !m_active;
	bool changed					= false;    // something was put back, moved, found gone or failed for the first time
	std::vector<SBackup>			left;
	for (u32 i = 0; i < m_backups.size(); ++i)
	{
		SBackup b					= m_backups[i];
		string_path					path, aside, replaced;
		replaced[0]					= 0;
		saves_path					(b.file_name, path);
		_snprintf_s					(aside, sizeof(aside), _TRUNCATE, "%s%s", path, b.existed ? c_backup_suffix : c_absent_suffix);
		if (!b.marker_gone && GetFileAttributesA(aside) == INVALID_FILE_ATTRIBUTES)
		{
			Msg						("%s error: the copy of %s aside is gone (%s): nothing was put back", c_log_prefix, b.file_name, aside);
			m_gone					+= (m_gone.empty() ? "" : ", ") + std::string(b.file_name);
			if (keeping && m_ended)
				m_gone_later		+= (m_gone_later.empty() ? "" : ", ") + std::string(b.file_name);
			changed					= true;
		}
		else
		{
			bool ok					= true;
			u32 error				= 0;
			const bool marker_was_gone	= b.marker_gone;
			if (s_putback_fails)
			{
				ok					= false;
				error				= ERROR_SHARING_VIOLATION;
			}
			else if (keeping)
				ok					= restore_keeping(path, aside, !b.existed, b.marker_gone, replaced, error, &b.compare);
			else if (b.existed)
				ok					= put_back(aside, path);
			else
			{
				if (file_exists(path))
					ok				= !!DeleteFileA(path);
				if (ok)
					DeleteFileA		(aside);
			}
			if (!ok && !error)
				error				= u32(GetLastError());
			// The marker went while the move aside of the file under the name failed: the status named the
			// marker, and is written again once so that it names no file that is gone (AddFailures).
			if (b.marker_gone && !marker_was_gone)
				changed				= true;
			// A move aside that failed names nothing (move_aside_numbered); the kept list holds only files
			// that exist.
			if (replaced[0] && file_exists(replaced))
			{
				Msg					("%s moved %s aside as %s", c_log_prefix, b.file_name, file_part(replaced));
				m_late_kept			+= std::string(m_late_kept.empty() ? "" : ", ") + b.file_name + " as " + file_part(replaced);
				changed				= true;
			}
			if (ok)
			{
				Msg					("%s restored %s%s", c_log_prefix, b.file_name, b.failures ? " (tried again)" : "");
				if (keeping && m_ended)
					m_restored_later	= true;
				changed				= true;
			}
			else
			{
				// A failure is said once, with the reason the system gives, and again only when the reason
				// changes; a repetition is otherwise said only at the job's end (End logs the status).
				const bool new_reason	= !b.failures || b.error != error;
				b.error				= error;
				++b.failures;
				if (new_reason)
				{
					string256		reason;
					system_reason	(b.error, reason);
					Msg				("%s error: cannot put back %s (error %u: %s): it is tried again", c_log_prefix, b.file_name, b.error, reason);
					changed			= true;
				}
				left.push_back		(b);
			}
		}
		string64					forget;
		strcpy_s					(forget, sizeof(forget), b.file_name);
		if (char* dot = strrchr(forget, '.'))
			*dot					= 0;
		SaveForget					(forget);    // the save cache is keyed by the name without .sav
	}
	m_backups						= left;
	m_retry_ms						= Device.dwTimeGlobal;
	// A retry that changed nothing (the failure lasts with the same reason, also when the user's file is
	// held and cannot be moved aside) reads no folder and writes no log: no hitch once a second. Its byte
	// comparison is not repeated while neither file changed (SCompare), and a copy that cannot be renamed
	// is found before the user's file is moved aside (can_rename).
	if (!changed)
		return false;
	SaveRescan						();
	FlushLog						();
	return true;
}

// The ways back that still fail, for the job's status: per file, the error and where its copy lies. A
// marker that a late way back has already removed is named nowhere: only the move aside of the file
// under the name is left.
void CJob::AddFailures(std::string& io_text) const
{
	for (u32 i = 0; i < m_backups.size(); ++i)
	{
		const SBackup& b			= m_backups[i];
		string256					part;
		if (b.marker_gone)
			_snprintf_s				(part, sizeof(part), _TRUNCATE, "; %s: the file the job wrote under the name could not be moved aside (error %u) and is tried again",
										b.file_name, b.error);
		else
			_snprintf_s				(part, sizeof(part), _TRUNCATE, "; %s could not be put back (error %u): its copy lies aside as %s%s and is tried again",
										b.file_name, b.error, b.file_name, b.existed ? c_backup_suffix : c_absent_suffix);
		io_text						+= part;
	}
}

// The job's last status after a way back that ran after the job's end changed something: End's status,
// then the copies found gone later, the files put back later with the files kept from under their names,
// and the ways back that still fail.
void CJob::LateStatus()
{
	std::string text				= m_end_status;
	if (!m_gone_later.empty())
		text						+= "; the copy of " + m_gone_later + " aside was gone later: nothing was put back";
	if (m_restored_later)
		text						+= "; the user's files were put back later";
	if (!m_late_kept.empty())
		text						+= std::string(m_restored_later ? ", " : "; ") + "the file found under the name kept: " + m_late_kept;
	AddFailures						(text);
	SetStatus						(text.c_str());
}

// A way back that failed is tried again on the next frame and then once a second, also after the job
// ended (then without destroying anything, see RestoreBackups). When it changes something after the
// job's end, the job's last status says so (LateStatus).
void CJob::RetryRestore()
{
	// After any way back the list holds only entries that failed (RestoreBackups keeps no other).
	bool failed						= false, first_retry = false;
	for (u32 i = 0; i < m_backups.size(); ++i)
	{
		failed						= failed || m_backups[i].failures > 0;
		first_retry					= first_retry || m_backups[i].failures == 1;
	}
	if (!failed || (!first_retry && Device.dwTimeGlobal - m_retry_ms < c_retry_ms))
		return;
	if (RestoreBackups() && !m_active && m_end_status[0])
		LateStatus					();
}

// The editing session's borrow and give-back (TasEdSessionBoot.cpp), without the session's own parts
// (the strafebot's values, the editor's input, the same-level quick load).
void CJob::Borrow()
{
	BorrowGame						(this, this, g_tas_lockstep, m_saved);
	m_borrowed						= true;
}

void CJob::GiveBack()
{
	if (!m_borrowed)
		return;
	GiveBackGame					(&m_saved);
	m_borrowed						= false;
}

void CJob::StartLoad(LPCSTR save_name, bool new_game)
{
	m_state							= eJobLoading;
	m_expect_unload					= true;
	m_clock.Start					();
	SetStatus						("loading base game");
	LoadGameSave					(save_name, new_game);
}

// The engine's own level-change request for the chosen arrival point (research map 07, section 5.2):
// the server writes <user>_autosave with the actor at the arrival and the client boots from it.
void CJob::SendLevelChange()
{
	string256						error;
	if (!game_running(error))
	{
		Fail						(error);
		return;
	}
	m_state							= eJobChanging;
	m_expect_unload					= true;
	m_clock.Start					();
	SetStatus						("changing level");
	NET_Packet						p;
	p.w_begin						(M_CHANGE_LEVEL);
	u16 game_vertex					= m_request.arrival.game_vertex;
	u32 level_vertex				= m_request.arrival.level_vertex;
	p.w								(&game_vertex, sizeof(game_vertex));
	p.w								(&level_vertex, sizeof(level_vertex));
	p.w_vec3						(m_request.arrival.position);
	p.w_vec3						(m_request.arrival.angles);
	Level().Send					(p, net_flags(TRUE));
}

// The engine wrote a new version of that file of the user's since the job copied it aside.
bool CJob::EngineWrote(LPCSTR file_name)
{
	for (u32 i = 0; i < m_backups.size(); ++i)
	{
		const SBackup& b			= m_backups[i];
		if (xr_strcmp(b.file_name, file_name))
			continue;
		string_path					path;
		saves_path					(file_name, path);
		u32 size; u64 time;
		if (!file_stamp(path, size, time))
			return false;
		return !b.existed || time != b.time || size != b.size;
	}
	return false;
}

// The save the engine wrote (the new game's all.sav; an arrival settles and saves instead) becomes the project
// save; the user's file is put back at once (P5, P6). The picture of the user's file is not the
// project's: the project save has none.
void CJob::TakeEngineSave(LPCSTR file_name, LPCSTR what)
{
	string64						name;
	strcpy_s						(name, sizeof(name), file_name);
	if (char* dot = strrchr(name, '.'))
		*dot						= 0;
	if (!EngineWrote(file_name))
	{
		string256					reason;
		_snprintf_s					(reason, sizeof(reason), _TRUNCATE, "the engine did not write %s", what);
		Fail						(reason);
		return;
	}
	SetStatus						("saving");
	string256						error;
	const bool copied				= SaveCopy(name, m_project_save, error);
	string_path						picture, picture_file;
	_snprintf_s						(picture_file, sizeof(picture_file), _TRUNCATE, "%s.dds", m_project_save);
	saves_path						(picture_file, picture);
	DeleteFileA						(picture);
	RestoreBackups					();
	if (!copied)
	{
		Fail						(error);
		return;
	}
	Complete						();
}

// A reload-type job at the point where the replay's start writes its quicksave (plan 2026-11-30-level-reload-timing, R3): the user's
// files the engine wrote go back, the user's quicksave and its picture are copied aside, and the engine's quicksave becomes the
// project save. level_hardreload (hard_reload): at the arrival's early decision, before that frame's scheduler pass, the dead
// quicksave the replay's in-place hard reload writes (R1); it carries the arrival's map-switch stamina credit, as the replay's does.
// level_reload: at the live save point right after the first live scheduler pass (OnLiveSavePoint, R2).
void CJob::SoftSave(bool hard_reload)
{
	RestoreBackups					();
	string64						sav, dds;
	quicksave_name					(".sav", sav);
	quicksave_name					(".dds", dds);
	string256						error;
	if (!MakeBackup(sav, error) || !MakeBackup(dds, error))
	{
		Fail						(error);
		return;
	}
	if (hard_reload)
		Msg							("%s job: level_hardreload dead quicksave at the autostart point, precache %u", c_log_prefix, Device.dwPrecacheFrame);
	else
		Msg							("%s job: level_reload quicksave at the autostart point, precache %u", c_log_prefix, Device.dwPrecacheFrame);
	m_saving						= true;
	// Plan 2026-12-05 (level_hardreload keeps the entry save's poses, 3.3): the hard job saves as the replay's in-place reload does.
	if (hard_reload)
		g_tas_save_entry_poses		= g_tas_hardreload_entry_poses;
	Console->Execute				("quicksave");
	g_tas_save_entry_poses			= FALSE;
	m_saving						= false;
	TakeQuicksave					();
}

// The engine's quicksave (the reloaded entry state) becomes the project save; the user's files go back once its picture came.
void CJob::TakeQuicksave()
{
	string64						base, sav;
	quicksave_name					("", base);
	quicksave_name					(".sav", sav);
	if (!EngineWrote(sav))
	{
		Fail						("the engine did not write the quicksave");
		return;
	}
	SetStatus						("saving");
	string256						error;
	if (!SaveCopy(base, m_project_save, error, true))
	{
		Fail						(error);
		return;
	}
	m_project_save_early			= true;
	string_path						picture, picture_file;
	_snprintf_s						(picture_file, sizeof(picture_file), _TRUNCATE, "%s.dds", m_project_save);
	saves_path						(picture_file, picture);
	DeleteFileA						(picture);
	m_state							= eJobPicture;
	m_clock.Start					();
	PictureWait						();
}

// The engine writes a save's picture a frame or more after the save: the user's picture goes back only after it, or after 10 s.
void CJob::PictureWait()
{
	string64						dds;
	quicksave_name					(".dds", dds);
	if (!EngineWrote(dds))
	{
		if (m_clock.GetElapsed_sec() <= 10.f)
			return;
		Msg							("%s job: the picture of the quicksave did not come within 10 s", c_log_prefix);
	}
	RestoreBackups					();
	Complete						();
}

// The actor stands where the job brought it: from now on the world runs in lockstep ticks, live and
// without input (the job's frames are Pass frames, the real input is blocked), until it rests.
void CJob::BeginRest(const Fvector& requested)
{
	string256						error;
	if (!game_running(error))
	{
		Fail						(error);
		return;
	}
	m_state							= eJobResting;
	m_requested						= requested;
	m_rest_ticks					= 0;
	m_wait_ticks					= 0;
	m_have_sample					= false;
	m_accept						= false;
	m_clock.Start					();
	SetStatus						("waiting for the actor to rest");
}

// One sample per lockstep tick: the actor rests when it is not in the air and its position and its
// velocity stay within the replayer's settle test (bit-equal samples pass it too) for c_rest_ticks
// ticks in a row.
void CJob::Rest()
{
	if (!g_pGameLevel || !g_actor)
		return;
	if (!Actor()->g_Alive())
	{
		Fail						("the actor is dead");
		return;
	}
	if (Device.dwPrecacheFrame)
		return;
	if (!TASLockstepActive() || !TASLockstepAdvancedThisFrame())
	{
		// No tick since the last frame (a paused game): the time limit of a load is the last guard.
		if (m_clock.GetElapsed_sec() > c_load_limit_s)
			Fail					(c_no_rest);
		return;
	}
	CCharacterPhysicsSupport* support	= Actor()->character_physics_support();
	CPHMovementControl* movement	= support ? support->movement() : 0;
	const Fvector position			= Actor()->Position();
	Fvector velocity;
	velocity.set					(0.f, 0.f, 0.f);
	if (movement)
		velocity					= movement->GetVelocity();
	const bool on_ground			= movement && movement->Environment() != CPHMovementControl::peInAir;
	const bool still				= m_have_sample && on_ground && !s_restless
									&& position.similar(m_last_position, c_rest_epsilon) && velocity.similar(m_last_velocity, c_rest_epsilon);
	m_have_sample					= true;
	m_last_position					= position;
	m_last_velocity					= velocity;
	++m_wait_ticks;
	m_rest_ticks					= still ? m_rest_ticks + 1 : 0;
	if (m_rest_ticks >= c_rest_ticks)
	{
		Settled						();
		return;
	}
	if (m_wait_ticks >= c_rest_tick_limit)
	{
		Msg							("%s job: no rest within %u ticks, at %.3f %.3f %.3f, velocity %.3f %.3f %.3f, %s", c_log_prefix, c_rest_tick_limit,
										position.x, position.y, position.z, velocity.x, velocity.y, velocity.z, on_ground ? "not in the air" : "in the air");
		Fail						(c_no_rest);
	}
}

// The settled position is shown before the save is accepted (P7); the world is held from now on.
// An actor that was at rest where it stood (the current position) moved nothing and is saved at once.
void CJob::Settled()
{
	const Fvector position			= Actor()->Position();
	const float moved				= position.distance_to(m_requested);
	const float camera_yaw			= Actor()->get_camera_yaw();
	Msg								("%s job settled at %.3f %.3f %.3f camera_yaw=%.4f after %u ticks", c_log_prefix, position.x, position.y, position.z, camera_yaw, m_wait_ticks);
	if (m_request.start == eStartCurrentPosition && moved <= c_rest_epsilon)
	{
		Save						();
		return;
	}
	m_state							= eJobAccepting;
	m_settled						= position;
	m_settled_yaw_deg				= rad2deg(angle_normalize_signed(camera_yaw));
	m_moved							= moved;
	string256						status;
	_snprintf_s						(status, sizeof(status), _TRUNCATE, "waiting for acceptance: settled at %.3f,%.3f,%.3f yaw %.3f, moved %.3f m from the requested point",
										position.x, position.y, position.z, rad2deg(angle_normalize_signed(camera_yaw)), moved);
	SetStatus						(status);
}

void CJob::Save()
{
	string256						error;
	if (!game_running(error))
	{
		Fail						(error);
		return;
	}
	SetStatus						("saving");
	m_saving						= true;
	const bool saved				= SaveCurrentGameAs(m_project_save, error);
	m_saving						= false;
	if (!saved)
	{
		Fail						(error);
		return;
	}
	Complete						();
}

// The facts the user judges before Accept, one per line of the job page (P10): the point the job asked
// for, where the actor rested, its yaw and the distance between the two.
bool CJob::AcceptanceFacts(string128 out_lines[4]) const
{
	if (!WaitsForAcceptance())
		return false;
	_snprintf_s						(out_lines[0], sizeof(out_lines[0]), _TRUNCATE, "Requested point: %.3f, %.3f, %.3f", m_requested.x, m_requested.y, m_requested.z);
	_snprintf_s						(out_lines[1], sizeof(out_lines[1]), _TRUNCATE, "Settled at: %.3f, %.3f, %.3f", m_settled.x, m_settled.y, m_settled.z);
	_snprintf_s						(out_lines[2], sizeof(out_lines[2]), _TRUNCATE, "Yaw: %.3f degrees", m_settled_yaw_deg);
	_snprintf_s						(out_lines[3], sizeof(out_lines[3]), _TRUNCATE, "Moved: %.3f m from the requested point", m_moved);
	return true;
}

bool CJob::Accept(string256& out_error)
{
	if (!WaitsForAcceptance())
	{
		strcpy_s					(out_error, sizeof(out_error), "no start-state job waits for acceptance");
		return false;
	}
	m_accept						= true;
	Msg								("%s job accepted", c_log_prefix);
	return true;
}

// Ends a job that waits for the actor or for acceptance: nothing is saved, everything is given back.
bool CJob::Cancel(string256& out_error)
{
	if (!m_active || (m_state != eJobResting && m_state != eJobAccepting) || m_accept)
	{
		strcpy_s					(out_error, sizeof(out_error), "no start-state job waits for the actor or for acceptance");
		return false;
	}
	End								("cancelled");
	return true;
}

// The project save is written: the script follows.
void CJob::Complete()
{
	// From here Complete owns the project save: it keeps it, or deletes it when the script cannot be written.
	m_project_save_early			= false;
	// What the project save holds, read back: the camera's yaw is the stored torso yaw negated, the
	// value yaw() of a script sets (in radians).
	SSaveInfo						saved;
	if (SaveRead(m_project_save, saved))
		Msg							("%s job save %s pos=%.3f,%.3f,%.3f torso_yaw=%.5f camera_yaw=%.5f", c_log_prefix, m_project_save,
										saved.position.x, saved.position.y, saved.position.z, saved.yaw, angle_normalize_signed(-saved.yaw));
	string256						error;
	if (!ProjectCreateScript(m_request.name, m_request.script_type, m_request.level_name, m_project_save, error, m_request.reload))
	{
		string256					reason;
		_snprintf_s					(reason, sizeof(reason), _TRUNCATE, "the script cannot be written: %s", error);
		string256					ignored;
		SaveDelete					(m_project_save, ignored);
		Finish						(false, reason);
		return;
	}
	Finish							(true, "");
}

void CJob::Refuse(LPCSTR reason)
{
	m_ended							= true;
	string256						status;
	_snprintf_s						(status, sizeof(status), _TRUNCATE, "refused: %s", reason);
	SetStatus						(status);
}

void CJob::Fail(LPCSTR reason)
{
	if (!m_active)
		return;
	Finish							(false, reason);
}

void CJob::Finish(bool ok, LPCSTR text)
{
	string256						status;
	if (ok)
		strcpy_s					(status, sizeof(status), "done");
	else
		_snprintf_s					(status, sizeof(status), _TRUNCATE, "failed: %s", text);
	End								(status);
}

void CJob::End(LPCSTR status)
{
	// A reload-type job that ends before Complete leaves no project save without a script, as the other jobs do.
	if (m_project_save_early)
	{
		m_project_save_early		= false;
		string256					ignored;
		SaveDelete					(m_project_save, ignored);
	}
	RestoreBackups					();
	GiveBack						();
	m_state							= eJobIdle;
	m_active						= false;
	m_ended							= true;
	m_expect_unload					= false;
	m_saving						= false;
	m_soft_armed					= false;
	m_accept						= false;
	// A copy aside that was gone (another game's start took it) is part of the status like a failure:
	// the file under the user's name was left as it was.
	string256						base;
	if (m_gone.empty())
		strncpy_s					(base, sizeof(base), status ? status : "", _TRUNCATE);
	else
		_snprintf_s					(base, sizeof(base), _TRUNCATE, "%s; the copy of %s aside was gone: nothing was put back", status, m_gone.c_str());
	strncpy_s						(m_end_status, sizeof(m_end_status), base, _TRUNCATE);
	// A way back that failed is part of the job's last status: the file, the error and where the copy lies.
	std::string text				= base;
	AddFailures						(text);
	SetStatus						(text.c_str());
}

bool CJob::Start(const SNewProject& request, string256& out_error)
{
	out_error[0]					= 0;
	if (!Validate(request, out_error))
	{
		// A refusal while no job runs is the job's status, so that "@wait editor job_done" answers with
		// it and not with an earlier job's; the running job's status stays.
		if (!m_active)
			Refuse					(out_error);
		return false;
	}
	// The demo editor holds the game: no job borrows it then (design 2026-12-14-srm-demos, C.3 point 4).
	// A job from an existing save only copies a file and borrows nothing, so it may still run; under srm_pure 1 no job does.
	if (request.start != eStartExistingSave || SrmPureOn())
	{
		if (LPCSTR srm_owner = TASEditorOtherOwner())
		{
			_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "%s holds the game", srm_owner);
			Refuse					(out_error);
			return false;
		}
	}
	m_request						= request;
	if (m_request.script_type == tasg::eScriptLevel)
		level_present				(request.level_name, m_request.level_name);
	SaveMakeProjectName				(m_request.name, m_project_save);
	m_ended							= false;
	m_end_status[0]					= 0;
	m_gone.clear					();
	m_gone_later.clear				();
	m_late_kept.clear				();
	m_restored_later				= false;
	m_project_save_early			= false;
	Msg								("%s job %s %s level=%s start=%d base=%s save=%s", c_log_prefix, m_request.name, type_text(m_request.script_type, m_request.reload),
										m_request.level_name[0] ? m_request.level_name : "-", int(m_request.start), m_request.base_save[0] ? m_request.base_save : "-", m_project_save);

	// An existing save is copied: no game is needed.
	if (m_request.start == eStartExistingSave)
	{
		m_active					= true;
		SetStatus					("saving");
		if (!SaveCopy(m_request.base_save, m_project_save, out_error))
		{
			Finish					(false, out_error);
			return true;
		}
		Complete					();
		return true;
	}

	// The user's files the engine is going to write are copied aside before anything else.
	const bool new_game				= m_request.start == eStartNewGame || (m_request.start == eStartArrival && !xr_strcmp(m_request.base_save, "*new"));
	string64						autosave;
	_snprintf_s						(autosave, sizeof(autosave), _TRUNCATE, "%s_autosave.sav", Core.UserName);
	_strlwr							(autosave);
	if ((new_game && !MakeBackup("all.sav", out_error)) || (m_request.start == eStartArrival && !MakeBackup(autosave, out_error)))
	{
		RestoreBackups				();
		Refuse						(out_error);
		return false;
	}

	// Every other start loads a game or changes the level: the level a session left under the browser
	// is replaced, so the browser forgets it and its watch leaves the job's own load alone.
	BrowserDropSessionLevel			();
	m_active						= true;
	m_accept						= false;
	m_change_after_load				= false;
	Borrow							();
	switch (m_request.start)
	{
	case eStartArrival:
		if (new_game)
		{
			m_change_after_load		= true;
			StartLoad				("all", true);
		}
		else if (m_request.base_save[0])
		{
			m_change_after_load		= true;
			StartLoad				(m_request.base_save, false);
		}
		else
		{
			m_state					= eJobChanging;   // the request is sent from the next frame
			m_expect_unload			= false;
			m_clock.Start			();
		}
		break;
	case eStartNewGame:
		StartLoad					("all", true);
		break;
	case eStartCoordinates:
		StartLoad					(m_request.base_save, false);   // Validate wants a base save
		break;
	default:
		BeginRest					(Actor()->Position());
		break;
	}
	return true;
}

ETASEdFramePlan CJob::PlanFrame()
{
	if (!m_active)
		return eTASEdPass;
	// A job works in the game: the main menu (opened when the command was typed) is closed first.
	if (g_pGameLevel && MainMenu() && MainMenu()->IsActive() && m_state != eJobLoading)
	{
		Console->Execute			("main_menu off");
		return eTASEdPass;
	}
	// An armed level_reload job waits for the live save point (OnLiveSavePoint): nothing else runs meanwhile (an arrival's
	// eJobChanging would otherwise send the level change again).
	if (m_soft_armed)
	{
		if (m_clock.GetElapsed_sec() > c_load_limit_s)
		{
			m_soft_armed			= false;
			Fail					("the engine did not write the quicksave");
		}
		return eTASEdPass;
	}
	switch (m_state)
	{
	case eJobLoading:
		if (m_clock.GetElapsed_sec() > c_load_limit_s)
			Fail					("the base game did not load");
		break;
	case eJobChanging:
		if (!m_expect_unload)
			SendLevelChange			();
		else if (m_clock.GetElapsed_sec() > c_load_limit_s)
			Fail					("the level change did not end in a loaded level");
		break;
	case eJobMove:
		if (g_pGameLevel && g_actor && !Device.dwPrecacheFrame)
		{
			if (!Actor()->g_Alive())
			{
				Fail				("the actor is dead");
				break;
			}
			// yaw(), as the script takes it: the camera's yaw in degrees (P7). MoveActor takes the
			// torso's yaw, which is the camera's negated.
			const float camera_yaw	= angle_normalize_signed(deg2rad(m_request.yaw_deg));
			Fvector direction;
			direction.set			(0.f, -camera_yaw, 0.f);
			Actor()->MoveActor		(m_request.position, direction);
			Msg						("%s job moved the actor to %.3f %.3f %.3f yaw=%.3f", c_log_prefix, m_request.position.x, m_request.position.y, m_request.position.z, m_request.yaw_deg);
			BeginRest				(m_request.position);
		}
		break;
	case eJobArrived:
		if (g_pGameLevel && g_actor && !Device.dwPrecacheFrame)
			BeginRest				(m_request.arrival.position);
		break;
	case eJobResting:
		Rest						();
		break;
	case eJobAccepting:
		if (m_accept)
			Save					();
		break;
	case eJobPicture:
		PictureWait					();
		break;
	default:
		break;
	}
	// While the settled position waits for acceptance the world is held: the save is the state shown.
	return (m_active && m_state == eJobAccepting) ? eTASEdHold : eTASEdPass;
}

// The replayer's decision point after a load: the job's "level is ready" signal (P1). Nothing starts.
TASProgramId CJob::OnAutostartPoint(BOOL)
{
	if (!m_active)
		return TAS_PROGRAM_NOTHING;
	if (m_state == eJobLoading)
	{
		m_expect_unload				= false;
		if (m_request.start == eStartNewGame && m_request.reload == tasg::eReloadSoft)
		{
			// Plan 2026-11-30-level-reload-timing, R3: armed here, saved at the live save point (OnLiveSavePoint).
			m_soft_armed			= true;
			m_clock.Start			();
		}
		else if (m_request.start == eStartNewGame)
			TakeEngineSave			("all.sav", "all.sav for the new game");
		else if (m_change_after_load)
		{
			m_state					= eJobChanging;   // the request is sent from the next frame
			m_clock.Start			();
		}
		else
			m_state					= eJobMove;
	}
	else if (m_state == eJobChanging && m_expect_unload)
	{
		m_expect_unload				= false;
		string64					autosave;
		_snprintf_s					(autosave, sizeof(autosave), _TRUNCATE, "%s_autosave.sav", Core.UserName);
		_strlwr						(autosave);
		// The level change wrote the user's autosave: it is put back at once, and the actor settles
		// from the arrival in the running world before the save (fix round 2).
		if (!EngineWrote(autosave))
			Fail					("the engine did not write the autosave of the level change");
		else if (m_request.reload == tasg::eReloadHard && g_tas_live_pass)
			Fail					("a live scheduler pass ran before the dead quicksave");   // the replay would take its quickhardload fallback
		else if (m_request.reload == tasg::eReloadHard)
			SoftSave				(true);   // plan 2026-11-30-level-reload-timing, R3: the replay's dead quicksave, here
		else if (m_request.reload == tasg::eReloadSoft)
		{
			// Plan 2026-11-30-level-reload-timing, R3: armed here, saved at the live save point (OnLiveSavePoint).
			m_soft_armed			= true;
			m_clock.Start			();
		}
		else
		{
			RestoreBackups			();
			m_state					= eJobArrived;
		}
	}
	return TAS_PROGRAM_NOTHING;
}

// The live save point (TASReplayerEditor.h): an armed level_reload job writes its quicksave where the replay's armed level_reload
// start writes it (plan 2026-11-30-level-reload-timing, R2, R3).
void CJob::OnLiveSavePoint()
{
	if (!m_active || !m_soft_armed)
		return;
	m_soft_armed					= false;
	SoftSave						(false);
}

// The timing of the replayer's decision point (TASReplayerEditor.h): a reload-type job decides where the replay's start decides,
// at the early point (plan 2026-11-30-level-reload-timing, R3). The level_hardreload job saves there; the level_reload job arms
// there and saves at the live save point.
int CJob::AutostartPointTiming()
{
	if (!m_active || m_request.reload == tasg::eReloadNone)
		return TASED_TIMING_USUAL;
	if (m_state == eJobChanging && m_expect_unload)
		return TASED_TIMING_EARLY;
	if (m_request.reload == tasg::eReloadSoft && m_state == eJobLoading && m_request.start == eStartNewGame)
		return TASED_TIMING_EARLY;
	return TASED_TIMING_USUAL;
}

void CJob::OnLevelDestroy()
{
	if (m_active && m_expect_unload && m_state == eJobChanging)
	{
		// The server has written the level change's autosave before the level goes (job_recovery
		// ends the game at this line, with the user's file aside).
		Msg							("%s job: the level is unloaded for the level change", c_log_prefix);
		FlushLog					();
	}
	if (!m_active || m_expect_unload)
		return;
	Fail							("the level was unloaded");
}

// ---------------------------------------------------------------------------------------------
// The interface.

bool JobStart(const SNewProject& request, string256& out_error)	{ return s_job.Start(request, out_error); }
bool JobActive()													{ return s_job.Active(); }
bool JobEnded()														{ return s_job.Ended(); }
bool JobSaving()													{ return s_job.Saving(); }
void JobOnLevelDestroy()											{ BrowserOnLevelDestroy(); s_job.OnLevelDestroy(); }
bool JobWaitsForAcceptance()										{ return s_job.WaitsForAcceptance(); }
bool JobAcceptanceFacts(string128 out_lines[4])						{ return s_job.AcceptanceFacts(out_lines); }
LPCSTR JobNewGameLevel()											{ return c_new_game_level; }
bool JobAccept(string256& out_error)								{ return s_job.Accept(out_error); }
bool JobCancel(string256& out_error)								{ return s_job.Cancel(out_error); }
void JobDevRestless(bool restless)									{ s_restless = restless; }
void JobDevPutBackFails(bool fails)									{ s_putback_fails = fails; }

void JobStatus(string256& out_text)
{
	strcpy_s						(out_text, sizeof(out_text), s_job.Status());
}

void JobOnQuit()
{
	s_job.Fail						("the game was closed");
}

void JobRefused(LPCSTR reason)
{
	if (!s_job.Active())
		s_job.Refuse				(reason);
}

// A level changer touched, or the change-level dialog's OK, while a job runs (TasEdSessionLevelChange):
// nothing is sent, the job fails and puts the user's files back.
void JobOnLevelChange(LPCSTR changer_name)
{
	Msg								("%s level change not sent: level changer '%s' (a job runs)", c_log_prefix, changer_name);
	string256						reason;
	_snprintf_s						(reason, sizeof(reason), _TRUNCATE, "the actor touched the level changer %s", changer_name);
	s_job.Fail						(reason);
}

void JobOnForeignLoad()
{
	s_job.Fail						("a load the job did not start");
}

// Only while a job starts a new game: the stock menu's new game plays the intro as before.
bool JobSkipsIntro()
{
	if (!s_job.Active())
		return false;
	Msg								("%s job: intro skipped", c_log_prefix);
	return true;
}

namespace {
	// Msg cuts a line at 1023 characters: a longer text goes on in further lines ("<head> (continued): "),
	// each cut at a space, so that the log keeps the whole text.
	void log_long(LPCSTR head, LPCSTR text)
	{
		const u32 limit					= 900;
		bool first						= true;
		for (LPCSTR p = text; *p; first = false)
		{
			u32 n						= xr_strlen(p);
			if (n > limit)
			{
				n						= limit;
				while (n > limit / 2 && p[n] != ' ')
					--n;
				if (p[n] != ' ')
					n					= limit;
			}
			Msg							("%s %s%s: %.*s", c_log_prefix, head, first ? "" : " (continued)", int(n), p);
			p							+= n;
			while (*p == ' ')
				++p;
		}
	}
}

// A game that was killed during a job left the user's files aside: they are put back first. At the
// game's start nothing under a user's name is destroyed, because what lies there cannot be shown to be
// the job's (a way back that failed in the process while the user played on, another game that shares
// the folder): a file under the name is moved to "<name>.sav.tas_replaced" (numbered, never written
// over) before the copy is moved back, and a marker moves that file aside the same way instead of
// deleting it. A file under the name that equals the copy byte for byte stays, and only the copy goes.
// The log says what was moved where; the browser's line and one log line at every start tell from the
// disk while such a file lies in the folder (JobSetAsideNotice).
void JobRestoreBackups()
{
	string_path						folder, mask;
	FS.update_path					(folder, "$game_saves$", "");
	const char* suffixes[2]			= { c_backup_suffix, c_absent_suffix };
	bool any						= false;
	for (int k = 0; k < 2; ++k)
	{
		_snprintf_s					(mask, sizeof(mask), _TRUNCATE, "%s*%s", folder, suffixes[k]);
		WIN32_FIND_DATAA			found;
		HANDLE find					= FindFirstFileA(mask, &found);
		if (find == INVALID_HANDLE_VALUE)
			continue;
		std::vector<std::string>	names;
		do
			if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
				names.push_back		(found.cFileName);
		while (FindNextFileA(find, &found));
		FindClose					(find);
		for (u32 i = 0; i < names.size(); ++i)
		{
			const std::string original	= names[i].substr(0, names[i].size() - xr_strlen(suffixes[k]));
			string_path				aside, path, replaced;
			_snprintf_s				(aside, sizeof(aside), _TRUNCATE, "%s%s", folder, names[i].c_str());
			_snprintf_s				(path, sizeof(path), _TRUNCATE, "%s%s", folder, original.c_str());
			u32 error				= 0;
			bool marker_gone		= false;
			const bool ok			= restore_keeping(path, aside, k == 1, marker_gone, replaced, error, NULL);
			if (replaced[0] && file_exists(replaced))
				Msg					("%s moved %s aside as %s", c_log_prefix, original.c_str(), file_part(replaced));
			if (ok)
				Msg					("%s restored %s", c_log_prefix, original.c_str());
			else
			{
				string256			reason;
				system_reason		(error, reason);
				Msg					("%s error: cannot put back %s (error %u: %s)", c_log_prefix, original.c_str(), error, reason);
			}
			any						= true;
		}
	}
	// The file system's index of the saves folder was built before this start: it is read again.
	if (any)
		SaveRescan					();
	// At every start while a file set aside lies in the folder: one line with the browser's words.
	string1024						notice;
	const bool set_aside			= JobSetAsideNotice(notice);
	if (set_aside)
		log_long					("set aside", notice);
	if (any || set_aside)
		FlushLog					();
}

namespace {
	// The names (lower case) of the files of the saves folder that the find mask "<folder><pattern>" takes.
	void list_files(LPCSTR folder, LPCSTR pattern, std::vector<std::string>& out)
	{
		string_path					mask;
		_snprintf_s					(mask, sizeof(mask), _TRUNCATE, "%s%s", folder, pattern);
		WIN32_FIND_DATAA			found;
		HANDLE find					= FindFirstFileA(mask, &found);
		if (find == INVALID_HANDLE_VALUE)
			return;
		do
			if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
			{
				string_path			name;
				strncpy_s			(name, sizeof(name), found.cFileName, _TRUNCATE);
				_strlwr				(name);
				out.push_back		(name);
			}
		while (FindNextFileA(find, &found));
		FindClose					(find);
	}
}

// Read from the disk each time, for the browser's line and the line of every game start:
// - the files "<name>.sav.tas_replaced" and "<name>.sav.tas_replaced<N>" of the saves folder. Which of
//   them is the job's own leftover and which a newer save of the user's cannot be told: no test exists
//   that cannot be wrong (both are the engine's saves under the same name, and a game killed during a job
//   leaves no record of which write was the job's), so one wording serves both;
// - the saves for which every numbered name is taken (".tas_replaced" up to ".tas_replaced99"): nothing
//   more is set aside for them; while no job runs, the way back of such a save whose copy or marker lies
//   in the folder waits (restore_keeping). A running job's way back at its end replaces or deletes and
//   does not wait, so while a job runs no full save is said to wait;
// - while no job runs, the copies and markers a job left (".tas_backup", ".tas_absent"): a way back that
//   waits, also one that failed at the game's start without moving anything aside.
bool JobSetAsideNotice(string1024& out_text)
{
	out_text[0]						= 0;
	string_path						folder;
	FS.update_path					(folder, "$game_saves$", "");
	std::vector<std::string>		names;
	string32						pattern;
	_snprintf_s						(pattern, sizeof(pattern), _TRUNCATE, "*%s*", c_replaced_suffix);
	list_files						(folder, pattern, names);
	u32 count						= 0;
	std::map<std::string, u32>		numbered;    // "<name>.sav": how many of its numbered names are taken
	const u32 suffix_length			= xr_strlen(c_replaced_suffix);
	for (u32 i = 0; i < names.size(); ++i)
	{
		// "<name>.sav" + ".tas_replaced" + nothing or digits: the find mask also takes other names.
		const char* name			= names[i].c_str();
		const char* at				= NULL;
		for (const char* p = strstr(name, ".sav.tas_replaced"); p; p = strstr(p + 1, ".sav.tas_replaced"))
			at						= p;
		if (!at || at == name)
			continue;
		const char* digits			= at + 4 + suffix_length;
		const char* tail			= digits;
		while (*tail >= '0' && *tail <= '9')
			++tail;
		if (*tail)
			continue;
		++count;
		const u32 n					= digits == tail ? 1 : (tail - digits <= 3 && *digits != '0' ? u32(atoi(digits)) : 0);
		if (n == 1 ? digits == tail : (n >= 2 && n <= c_replaced_max))
			++numbered[std::string(name, at + 4 - name)];
	}
	// While no job runs, a full save whose copy or marker lies in the folder has a way back that waits; another
	// full save only cannot have anything more set aside. A running job's own copy does not wait: its way
	// back at the job's end replaces or deletes (CJob::RestoreBackups).
	const bool job_runs				= JobActive();
	std::string full, full_waits;
	for (std::map<std::string, u32>::const_iterator it = numbered.begin(); it != numbered.end(); ++it)
		if (it->second >= c_replaced_max)
		{
			string_path				copy, marker;
			_snprintf_s				(copy, sizeof(copy), _TRUNCATE, "%s%s%s", folder, it->first.c_str(), c_backup_suffix);
			_snprintf_s				(marker, sizeof(marker), _TRUNCATE, "%s%s%s", folder, it->first.c_str(), c_absent_suffix);
			const bool waits		= !job_runs && (GetFileAttributesA(copy) != INVALID_FILE_ATTRIBUTES || GetFileAttributesA(marker) != INVALID_FILE_ATTRIBUTES);
			std::string& list		= waits ? full_waits : full;
			list					+= (list.empty() ? "" : ", ") + it->first;
		}
	std::string waiting;
	if (!job_runs)
	{
		const char* suffixes[2]		= { c_backup_suffix, c_absent_suffix };
		for (int k = 0; k < 2; ++k)
		{
			std::vector<std::string>	left;
			string32				mask;
			_snprintf_s				(mask, sizeof(mask), _TRUNCATE, "*%s", suffixes[k]);
			list_files				(folder, mask, left);
			const size_t length		= xr_strlen(suffixes[k]);
			for (u32 i = 0; i < left.size(); ++i)
				if (left[i].size() > length && !left[i].compare(left[i].size() - length, length, suffixes[k]))
					waiting			+= (waiting.empty() ? "" : ", ") + left[i].substr(0, left[i].size() - length)
										+ (k == 0 ? " (its copy " : " (the marker ") + left[i] + ")";
		}
	}
	if (!count && waiting.empty())
		return false;
	// The folder as the user finds it: a path of the file system's table can be relative to the game's folder.
	string_path						full_path;
	if (!GetFullPathNameA(folder, sizeof(full_path), full_path, NULL))
		strncpy_s					(full_path, sizeof(full_path), folder, _TRUNCATE);
	std::string text;
	if (count)
	{
		string512					part;
		_snprintf_s					(part, sizeof(part), _TRUNCATE, "%u save%s set aside by a job lie%s in %s as *.sav.tas_replaced (%s a job's leftover or a newer save of yours): rename %s to .sav to load it, or delete it.",
										count, count == 1 ? "" : "s", count == 1 ? "s" : "", full_path, count == 1 ? "either" : "each", count == 1 ? "it" : "one");
		text						= part;
	}
	string32						number;
	_snprintf_s						(number, sizeof(number), _TRUNCATE, "%u", c_replaced_max);
	if (!full_waits.empty())
		text						+= std::string(" The saves folder holds too many files set aside for ") + full_waits + " (all " + number
										+ " numbered names are taken): its way back waits until some of them are removed.";
	if (!full.empty())
		text						+= std::string(" The saves folder holds too many files set aside for ") + full + " (all " + number
										+ " numbered names are taken): nothing more can be set aside for it until some of them are removed.";
	if (!waiting.empty())
		text						+= std::string(text.empty() ? "" : " ") + "A job's way back waits" + (count ? "" : std::string(" in ") + full_path)
										+ " for " + waiting + ".";
	strncpy_s						(out_text, sizeof(out_text), text.c_str(), _TRUNCATE);
	return true;
}

// Every frame (CGamePersistent::OnFrame): a way back that failed is tried again, and the pictures that
// the engine writes two frames after a save are followed (TasEdSaves.h).
void JobsOnFrame()
{
	s_job.RetryRestore				();
	SavesOnFrame					();
}

}

// GamePersistent.cpp, declared there alone like the session's hooks.
void TasEdJobRestoreBackups()
{
	tased::JobRestoreBackups();
}

bool TasEdJobSkipsIntro()
{
	return tased::JobSkipsIntro();
}

void TasEdJobsOnFrame()
{
	tased::JobsOnFrame();
}
