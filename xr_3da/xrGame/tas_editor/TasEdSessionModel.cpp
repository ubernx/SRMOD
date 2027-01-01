#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdSession.h"
#include "TasEdSessionModel.h"
#include "TasEdView.h"
#include "core/TasEdStats.h"
#include "core/TasEdPathCache.h"
#include "TasEdProjects.h"
#include "TasEdSaves.h"
#include "../../TASLockstep.h"
#include "TasEdWorld.h"
#include "core/TasEdStartWorld.h"
#include <map>

extern int g_tas_editor_predict_grenades;    // tas_editor_predict_grenades (TasFrozenWindows.cpp)

// The editing session as the front end's model (spec 9.5 to 9.7, 11.4, X4). The document is parsed
// from the session's text at the open; every applied edit records history and marks the text, and
// the first PlanFrame after it gives the text of all edits of that frame to the simulation at once.
// Two seconds after the last change a recovery copy "<file>.autosave" is written next to the file a
// save would write. The save itself is in TasEdSessionSave.cpp.

int g_tas_editor_verify_on_save = 1;
u32 g_tas_editor_verify_pace = 0;
float g_tas_editor_grid_step = 0.5f;
float g_tas_editor_angle_step = 5.f;

namespace tased {

namespace {
	const char* const	c_log_prefix		= "[tas_editor]";
	const u32			c_recovery_idle_ms	= 2000;
	const char* const	c_recovery_suffix	= ".autosave";
	const char* const	c_found_suffix		= ".autosave.found";
	const int			c_found_max			= 64;

	// The warning of a start that the autostart would not pick: decided once per open and again after a
	// save (which refreshes the library), never per call of Info (the library's script info opens the
	// script file for writing to fill "writable").
	std::string			s_start_save;
	bool				s_start_mismatch	= false;

	CSessionModel		s_model;
	SSample				s_empty_sample;

	// The last write time of a file, FALSE when it does not exist.
	bool file_time(LPCSTR path, ULARGE_INTEGER& out)
	{
		WIN32_FILE_ATTRIBUTE_DATA	data;
		if (!GetFileAttributesExA(path, GetFileExInfoStandard, &data))
			return false;
		out.LowPart		= data.ftLastWriteTime.dwLowDateTime;
		out.HighPart	= data.ftLastWriteTime.dwHighDateTime;
		return true;
	}

	// The name of found copy number index (1 to c_found_max): "<file>.autosave.found", then
	// "<file>.autosave.found2" and so on.
	std::string found_name(const std::string& target, int index)
	{
		std::string		name	= target + c_found_suffix;
		if (index > 1)
		{
			string16	number;
			sprintf_s	(number, sizeof(number), "%d", index);
			name		+= number;
		}
		return name;
	}

	// Moves a recovery copy to the first free found name of the target; FALSE when no found name is free
	// or the move fails (the copy then stays where it is).
	bool move_to_found(const std::string& target, const std::string& copy)
	{
		for (int i = 1; i <= c_found_max; ++i)
		{
			const std::string found	= found_name(target, i);
			if (GetFileAttributesA(found.c_str()) == INVALID_FILE_ATTRIBUTES)
				return !!MoveFileExA(copy.c_str(), found.c_str(), MOVEFILE_WRITE_THROUGH);
		}
		return false;
	}

	// The token texts of a script's [script_event], in the replayer's order (CSession::ApplyTextTokens).
	void token_texts(const std::string& text, LPCSTR script_path, std::vector<std::string>& out)
	{
		tasg::SParsedFile				parsed;
		tasg::ParseScriptText			(text, ScriptBaseName(script_path), parsed);
		tasg::SProgram					program;
		std::vector<tasg::STokenInfo>	tokens;
		tasg::CompileTokens				(parsed.event_source, ScriptFileName(script_path), 0, program, 0, &tokens, 0);
		out.clear						();
		for (size_t i = 0; i < tokens.size(); ++i)
			out.push_back				(tokens[i].text);
	}
}

std::string editor_value(const SDocument& doc, const char* key)
{
	for (size_t i = 0; i < doc.editor.size(); ++i)
		if (!_stricmp(doc.editor[i].first.c_str(), key))
			return doc.editor[i].second;
	return std::string();
}

CSessionModel& SessionModelImpl()	{ return s_model; }
IEditorModel& SessionModel()		{ return s_model; }

void ModelOnOpen()		{ s_model.OnOpen(); }
void ModelOnFrame()		{ s_model.OnFrame(); }
bool ModelPending()		{ return s_model.Pending(); }
void ModelOnShutdown()	{ s_model.OnShutdown(); }

int NodeItem(const SDocument& doc, int node, int index)
{
	std::vector<SNode>	nodes;
	BuildNodes			(doc, nodes);
	if (node < 0 || node >= (int)nodes.size())
		return -1;
	if (index == -1)
		return node > 0 ? nodes[node].wait_item : -1;
	if (index < 0)
		return -1;
	const int item		= nodes[node].first_item + index;
	return item < nodes[node].end_item ? item : -1;
}

CSessionModel::CSessionModel() :
	m_doc_revision(0), m_group_depth(0), m_text_pending(false), m_text_held(false), m_outside_changed(false), m_save_over(false), m_dirty_revision(u32(-1)), m_dirty(false),
	m_recovery_due(false), m_own_copy(false), m_foreign_copy(false), m_last_change_ms(0), m_stored_checked(false), m_stored_first(false), m_verify_wait(false), m_verify_live_runs(0), m_verify_live_refusals(0), m_interactive(false), m_discard_recovery(false),
	m_cache_due(false), m_cache_written(false), m_cache_script_hash(0), m_cache_path_hash(0), m_save_hash(0), m_save_hash_ok(false), m_open_start_hash(kStartHashUnknown), m_cmp_hash(kStartHashUnknown), m_cmp_finish(-1), m_projects_valid(false),
	m_throw_revision(u32(-1)), m_throw_path_end(UINT_MAX), m_strafe_valid(false), m_strafe_used(false), m_strafe_doc_revision(0), m_strafe_path_revision(0), m_strafe_ambient(-1)
{
	ZeroMemory(&s_empty_sample, sizeof(s_empty_sample));
}

// ---------------------------------------------------------------------------------------------
// The session's side.

void CSessionModel::OnOpen()
{
	const CSession& s		= Session();
	// The flights of a session before belong to its own throw records and tracks.
	m_throw_views.clear		();
	m_throw_stamps.clear	();
	m_throw_track_sizes.clear	();
	m_throw_revision		= u32(-1);
	m_doc					= SDocument();
	if (!ParseScript(s.Text(), ScriptBaseName(s.Info().script_path), m_doc) && !m_doc.read_only)
	{
		m_doc.read_only			= true;
		m_doc.read_only_reason	= "not a script";
	}
	m_saved_bytes			= s.Text();
	m_outside_changed		= false;
	m_save_over				= false;
	NoteVerifiedScript		();
	++m_doc_revision;
	m_history.Clear			();
	m_group_depth			= 0;
	m_text_pending			= false;
	m_text_held				= false;
	m_recovery_due			= false;
	m_recovery_found.clear	();
	m_toasts.clear			();
	m_stored_checked		= false;
	m_stored_first			= true;
	m_verify_wait			= false;
	m_interactive			= false;
	m_discard_recovery		= false;
	m_cache_due				= false;
	m_cache_written			= false;
	m_projects_valid		= false;
	s_start_save.clear		();
	m_snapshots.clear		();
	CompareClear			();
	// The bytes of the project's save, once per open (spec X15, the start hash).
	m_save_hash				= 0;
	m_open_start_hash		= kStartHashUnknown;
	m_save_hash_ok			= s.Info().save_name[0] && SaveBytesHash(s.Info().save_name, m_save_hash);
	if (s.Info().save_name[0] && !m_save_hash_ok)
		Msg					("%s the save %s cannot be read for the start hash", c_log_prefix, s.Info().save_name);
	if (m_doc.read_only)
	{
		Msg					("%s read-only: %s", c_log_prefix, m_doc.read_only_reason.c_str());
		PushToast			("Read-only: " + m_doc.read_only_reason, 2);
	}
	// The opening run's progress is told against the stored path of the script, when it has one (play
	// test P15); an older path only makes the estimate rougher. Its header gives the length.
	{
		const std::string	file	= CacheFile(s.Info().script_key);
		SPathCacheHeader	header;
		if (!file.empty() && ReadPathCacheHeader(file, header) && header.sample_count)
			Session().SetKnownHorizon(header.sample_count - 1);
	}

	// A recovery copy at the open (spec 11.4) was left by a session that ended without the user's
	// decision. It is judged by its bytes, never by its time (the project operations of the browser and
	// a hand edit rewrite the script after it): a copy whose bytes are the script's holds nothing to lose
	// and is removed; any other is moved to a found name of its own, "<file>.autosave.found",
	// "<file>.autosave.found2" and so on (the replayer collects only ".ltx" files), the first one that
	// is free, so that neither this session's own copy nor a later found one replaces it. Every found
	// copy is kept until the user takes or discards it: they are offered newest first, at every open
	// while one exists; tas_editor_recover loads the offered one and removes it, "tas_editor_recover
	// discard" removes it, and nothing else does. A copy that cannot be moved (no found name is free)
	// stays under its name, and this session never replaces or removes it (m_own_copy).
	m_own_copy				= false;
	m_foreign_copy			= false;
	std::string				no_target;
	const std::string target	= SaveTarget(&no_target);
	if (target.empty() && !m_doc.read_only)
	{
		// The document can be edited but no save will be taken (a file at the override path that the
		// library did not take, a file that cannot be written): said now, not at the first save.
		Msg					("%s this script cannot be saved: %s", c_log_prefix, no_target.c_str());
		PushToast			("This script cannot be saved, and no recovery copy is written: " + no_target, 2);
	}
	if (!target.empty())
	{
		const std::string copy	= target + c_recovery_suffix;
		if (GetFileAttributesA(copy.c_str()) != INVALID_FILE_ATTRIBUTES)
		{
			std::string		bytes;
			if (ReadFileBytes(copy.c_str(), bytes) && bytes == s.Text())
			{
				if (DeleteFileA(copy.c_str()))
					Msg			("%s recovery copy removed: it equals the script", c_log_prefix);
			}
			else if (!move_to_found(target, copy))
			{
				m_foreign_copy	= true;
				Msg				("%s error: the recovery copy %s cannot be moved to a found name", c_log_prefix, copy.c_str());
				PushToast		("A recovery copy cannot be moved aside (no found name is free): it stays as " + copy.substr(copy.find_last_of('\\') + 1)
					+ ", and this session writes no recovery copy until the found copies are taken or discarded (tas_editor_recover)", 2);
			}
		}
		OfferRecovery		();
	}
	FlushLog				();
}

// The newest found copy is the one offered; the count is logged with it.
void CSessionModel::OfferRecovery()
{
	m_recovery_found.clear	();
	const std::string target	= SaveTarget(0);
	if (target.empty())
		return;
	int						copies	= 0;
	ULARGE_INTEGER			newest;
	newest.QuadPart			= 0;
	for (int i = 1; i <= c_found_max; ++i)
	{
		const std::string found	= found_name(target, i);
		ULARGE_INTEGER		time;
		if (!file_time(found.c_str(), time))
			continue;
		++copies;
		if (m_recovery_found.empty() || time.QuadPart > newest.QuadPart)
		{
			m_recovery_found	= found;
			newest			= time;
		}
	}
	if (!copies)
		return;
	Msg						("%s recovery copy found for %s copies=%d", c_log_prefix, Session().Info().script_key, copies);
	FlushLog				();
	PushToast				("A recovery copy of this script exists: Recover (tas_editor_recover) loads it, tas_editor_recover discard removes it", 2);
}

void CSessionModel::OnFrame()
{
	TakeSessionToasts		();
	Flush					();
	CheckStoredVerification	();
	FinishVerification		();
	// The path cache of a save, once its path belongs to the saved text and is complete.
	if (m_cache_due && PathSettled() && Session().State() == eStateEdit && !Session().OwnRequestsPending())
	{
		m_cache_due			= false;
		WriteCache			();
	}
	// Two seconds after the last change: the copy holds the unsaved text, and once the edits are undone
	// back to the saved text the session's copy goes (a crash then offers nothing taken back).
	if (m_recovery_due && GetTickCount() - m_last_change_ms >= c_recovery_idle_ms)
	{
		if (Dirty())
			WriteRecovery	();
		else
		{
			m_recovery_due	= false;
			RemoveRecovery	();
		}
	}
}

bool CSessionModel::Pending() const
{
	return m_text_pending || m_verify_wait;
}

void CSessionModel::OnShutdown()
{
	m_group_depth			= 0;
	m_text_pending			= false;
	m_text_held				= false;
	m_verify_wait			= false;
	// The path cache is written at the close too, when the path is complete for the text it ran, the
	// session is in Edit with nothing of its own pending, and the document has no unsaved edits.
	m_cache_due				= false;
	if (PathSettled() && Session().State() == eStateEdit && !Session().OwnRequestsPending())
		WriteCache			();
	CompareClear			();
	m_snapshots.clear		();
	// A session closed without changes leaves no recovery copy; one with changes keeps it, and writes
	// it once more when the last changes are younger than the copy. An explicit discard (Close with
	// kCloseDiscard) removes the copy this session wrote; recovery copies found at the open
	// ("<file>.autosave.found") are never touched here, and a session that ends without the user's
	// decision (the game quits, a disconnect, a failed load) keeps its copy.
	if (!Dirty() || m_discard_recovery)
		RemoveRecovery		();
	else if (m_recovery_due)
		WriteRecovery		();
	m_discard_recovery		= false;
}

// The edits of a frame go to the simulation together: one text, one request. A text equal to the one
// the session runs next (an undo and a redo in one frame) needs no request. A text whose program is
// the program of the session's next text (SameProgram: a split or a reference point of [editor], a
// label, a header value, a comment or a layout change, and the undo and redo of each) is no new text
// (spec X3): it replaces the session's text without a run, and the path, the last live run and the
// verification stay, as for the quiet changes of a save.
void CSessionModel::Flush()
{
	if (!m_text_pending)
		return;
	const std::string text	= WriteScript(m_doc);
	if (text != Session().NextText() && SameProgram(text, Session().NextText()))
	{
		m_text_pending		= false;
		Session().ReplaceTextSameProgram(text);
		Msg					("%s text replaced, same program bytes=%u", c_log_prefix, (u32)text.size());
		FlushLog			();
		return;
	}
	// A reload ends a drag in progress (InputCancelDrag), and the shell cancels a drag ended from
	// outside whole: while an interactive group (a drag) is open and the session would re-run its text
	// by reload (no checkpoint serves the change, in either start mode), the text waits and goes to the
	// simulation once the group has ended. Where a checkpoint serves it, every change of the drag
	// re-simulates at once. A reload during a drag is then never the drag's own.
	// While it waits the chips say so (Status: SStatusView::held).
	m_text_held				= m_interactive && m_group_depth > 0 && text != Session().NextText() && Session().TextGoesByReload(text);
	if (m_text_held)
		return;
	m_text_pending			= false;
	if (text == Session().NextText())
		return;
	Session().RequestSetText(text);
	Msg						("%s simulate request", c_log_prefix);
	FlushLog				();
}

// The replayer runs the same program from both texts: both compile, their cells are equal (the test of
// the save's check E6, TASEdFirstDifferentCell) and their tokens are the same texts in the same order,
// so that the session's token tables of the one text hold for the other. The replayer ignores
// [editor], comments and the layout; a header value changes no cell.
bool CSessionModel::SameProgram(const std::string& a, const std::string& b) const
{
	LPCSTR path				= Session().Info().script_path;
	LPCSTR file_name		= strrchr(path, '\\');
	file_name				= file_name ? file_name + 1 : path;
	const TASProgramId first	= TASEdCompileText(a.data(), (u32)a.size(), file_name);
	const TASProgramId second	= first ? TASEdCompileText(b.data(), (u32)b.size(), file_name) : 0;
	const bool cells		= first && second && TASEdFirstDifferentCell(first, second) == -1;
	if (first)				TASEdReleaseProgram(first);
	if (second)				TASEdReleaseProgram(second);
	if (!cells)
		return false;
	std::vector<std::string>	tokens_a, tokens_b;
	token_texts				(a, path, tokens_a);
	token_texts				(b, path, tokens_b);
	return tokens_a == tokens_b;
}

// The first prediction after the open, and the first after every change of the text: a stored
// verification (spec X4) whose hash and environment equal this prediction's gives VERIFIED (stored),
// and only for the tokens the keys were read or saved with (m_verified_script) and for the save they
// were verified from (verified_save, the hash of the save's bytes): the hash covers the movement
// alone, and an edit that leaves it equal (an input that acts on the living world, the inventory, a
// console value outside the environment) or another save with the actor in the same pose was never
// run by a live run. An edit taken back gives that text again, and with it the stored verdict (P30).
void CSessionModel::CheckStoredVerification()
{
	const CSession& s		= Session();
	if (m_stored_checked || m_text_pending || s.State() != eStateEdit || !s.Path().Size() || s.OwnRequestsPending()
		|| &s.NextText() != &s.Text())
		return;
	m_stored_checked		= true;
	const bool first		= m_stored_first;
	m_stored_first			= false;
	const std::string hash	= editor_value(m_doc, "verified_hash");
	if (hash.empty())
		return;
	string16				current;
	sprintf_s				(current, sizeof(current), "%08X", s.Path().Hash());
	SStatus					status;
	s.GetStatus				(status);
	// Which part of the stored verification is not this prediction's (core/TasEdStartWorld.h): the tokens, the save, the
	// start environment (start_env, when the file has it: plan 2026-12-03-tas-loot-live-vs-true, W1), the environment,
	// the path.
	SStoredVerifyCheck		check;
	check.stored_hash		= hash;
	check.hash				= current;
	check.stored_env		= editor_value(m_doc, "verified_env");
	check.env				= Environment();
	check.stored_start_env	= editor_value(m_doc, "start_env");
	check.start_env			= s.StartCapture().valid ? s.StartCapture().env : std::string();
	check.stored_save		= editor_value(m_doc, "verified_save");
	check.save				= SaveHashText();
	check.tokens_match		= !m_verified_script.empty() && ScriptTokens() == m_verified_script;
	const std::string other	= StoredVerificationDiffers(check);
	if (!other.empty())
	{
		// E2: a stored verification of another prediction says so once (the first compare of the open) instead of a
		// silent NOT VERIFIED.
		if (first && status.verify == eVerifyNever && (status.status == eStatusPredicted || status.status == eStatusPredictedTo))
		{
			const std::string note	= "the stored verification belongs to another prediction (" + other + "): verify again";
			Msg				("%s %s", c_log_prefix, note.c_str());
			FlushLog		();
			Session().SetVerifyNote(note.c_str());
			PushToast		("The stored verification belongs to another prediction: verify again", 2);
		}
		return;
	}
	if (status.verify == eVerifyNever && (status.status == eStatusPredicted || status.status == eStatusPredictedTo))
	{
		// A stored verification without its pace was made before the pace was a setting: at the fast pace.
		Session().SetVerifyStored(editor_value(m_doc, "verified_pace") != "real");
		Msg					("%s verification stored and recognised: %s", c_log_prefix, current);
		FlushLog			();
	}
}

// The verification of a save: VERIFIED or VERIFIED (alone) is stored in [editor] and saved once more,
// without verifying again; any other verdict empties verified_ keys the file holds and saves it once
// more (a stopped run under VERIFIED (stored) leaves the file as saved). An edit after the save ends the
// wait (DocumentChanged), and the document must still be the saved one: the second save never writes
// text the user did not save.
void CSessionModel::FinishVerification()
{
	const CSession& s		= Session();
	if (!m_verify_wait || s.State() != eStateEdit || s.OwnRequestsPending())
		return;
	if (s.LiveRuns() == m_verify_live_runs)
	{
		// The live run was refused at its start (its save is gone, CSession::SaveForReload): nothing is
		// verified, and the file stays as saved.
		if (s.LiveRefusals() != m_verify_live_refusals)
		{
			m_verify_wait	= false;
			Msg				("%s verification not made: the live run was refused", c_log_prefix);
			FlushLog		();
			PushToast		("Saved, not verified", 2);
		}
		return;
	}
	m_verify_wait			= false;
	SStatus					status;
	s.GetStatus				(status);
	if ((status.verify == eVerifyVerifiedStored || status.verify == eVerifyVerifiedStoredLockstepOnly) && WriteScript(m_doc) == m_saved_bytes)
	{
		// The live run proved nothing new (it was stopped): the stored verification, which the save
		// kept in the file, stands.
		PushToast			("Saved, the stored verification stands", 1);
		return;
	}
	if (WriteScript(m_doc) != m_saved_bytes)
	{
		PushToast			("Saved, not verified", 2);
		return;
	}
	std::string				error;
	// A verdict within blast spread (design 2026-12-08-tas-grenade-prediction, N18) is not stored: the stored verification and
	// the run check promise a bit-equal path, which no run after a blast meets. The keys are emptied as for a save without a
	// verification.
	if (status.verify_blast && (status.verify == eVerifyVerified || status.verify == eVerifyVerifiedAlone || status.verify == eVerifyVerifiedLockstepOnly))
	{
		if (ClearVerificationKeys() && !SaveNow(false, error))
		{
			Msg				("%s error: the save without the verification failed: %s", c_log_prefix, error.c_str());
			FlushLog		();
		}
		Msg					("%s verification within blast spread: not stored", c_log_prefix);
		FlushLog			();
		PushToast			("Saved, verified within blast spread (not stored)", 2);
		return;
	}
	if (status.verify != eVerifyVerified && status.verify != eVerifyVerifiedAlone && status.verify != eVerifyVerifiedLockstepOnly)
	{
		// The save's own live run did not verify this path: verified_ keys the save kept or wrote before
		// it are emptied and the file is saved once more, so that it never says "verified" for a path a
		// live run found to differ.
		if (ClearVerificationKeys() && !SaveNow(false, error))
		{
			Msg				("%s error: the save without the verification failed: %s", c_log_prefix, error.c_str());
			FlushLog		();
		}
		PushToast			("Saved, not verified", 2);
		return;
	}
	StoreVerification		();
	if (SaveNow(false, error))
		PushToast			("Saved and verified", 1);
	else
	{
		Msg					("%s error: the save of the verification failed: %s", c_log_prefix, error.c_str());
		FlushLog			();
		PushToast			("Verified, the second save failed: " + error, 3);
	}
}

// The verification of the current path in [editor] (spec X4): hash, ticks, the finish tick, the
// environment and the pace of the live run that verified it, as quiet changes. verified_finish is a tick; the project browser turns it into seconds
// with the tick length of verified_env.
void CSessionModel::StoreVerification()
{
	const CSession& s		= Session();
	string64				text;
	sprintf_s				(text, sizeof(text), "verified_hash=%08X", s.Path().Hash());
	ChangeQuietly			(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, text));
	sprintf_s				(text, sizeof(text), "verified_ticks=%u", (u32)s.Path().Size());
	ChangeQuietly			(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, text));
	// The finish the statistics show (FinishTick), so that the browser and the statistics agree.
	const int finish		= FinishTick();
	sprintf_s				(text, sizeof(text), "verified_finish=%d", finish);
	ChangeQuietly			(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, text));
	const std::string env	= Environment();
	ChangeQuietly			(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "verified_env=" + env));
	const std::string pace	= VerificationPace();
	ChangeQuietly			(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "verified_pace=" + pace));
	// The tokens the keys belong to (NoteVerifiedScript): a hand edit of a token outside the editor
	// that leaves the movement's hash equal does not read VERIFIED (stored) at the next open.
	ChangeQuietly			(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "verified_script=" + ScriptTokensHash()));
	// The save the live run started from: the stored verification holds for that save only (another save
	// with the actor in the same pose predicts the same movement and was never run).
	ChangeQuietly			(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "verified_save=" + SaveHashText()));
	Msg						("%s verification stored hash=%08X ticks=%u finish=%d env=%s pace=%s", c_log_prefix, s.Path().Hash(), (u32)s.Path().Size(),
							 finish, env.c_str(), pace.c_str());
	FlushLog				();
}

// A save writes the verified_ keys only for the text it saves (spec X4). The save's text is the
// current one when no edit of the document waits for its flush and the session's next run is the
// document's text. Then a verification of this path (VERIFIED, VERIFIED (alone), VERIFIED (stored))
// whose stored hash and environment are the current path's keeps the keys; a VERIFIED or VERIFIED
// (alone) of another stored path, a verification run by hand after an edit, writes the four keys of
// the current path. In every other case the four keys are emptied, so that a file never says
// "verified" for a text that was not.
void CSessionModel::SaveVerificationKeys()
{
	const CSession& s		= Session();
	const bool current		= !m_text_pending && &s.NextText() == &s.Text() && s.NextText() == WriteScript(m_doc);
	SStatus					status;
	s.GetStatus				(status);
	const bool stored		= status.verify == eVerifyVerifiedStored || status.verify == eVerifyVerifiedStoredLockstepOnly;
	// A verdict within blast spread is not a verification to store (N18): treated as not verified.
	const bool verified		= (status.verify == eVerifyVerified || status.verify == eVerifyVerifiedAlone || stored
		|| status.verify == eVerifyVerifiedLockstepOnly) && !(status.verify_blast && !stored);
	if (current && verified && s.Path().Size())
	{
		string16			hash;
		sprintf_s			(hash, sizeof(hash), "%08X", s.Path().Hash());
		// The stored keys stand when they name this path; a fresh verdict of another pace than the stored
		// one is written instead. Both stored verdicts (VERIFIED (stored) and its lockstep-only form) are
		// the file's own keys, kept as they are: a file without verified_pace reads as fast. Keys that
		// name other tokens (a fresh verdict after an edit of a token that left the path's hash) are
		// written again, so that verified_script names the tokens the verdict speaks of.
		const std::string script	= editor_value(m_doc, "verified_script");
		const std::string save		= SaveHashText();
		if (!_stricmp(editor_value(m_doc, "verified_hash").c_str(), hash) && editor_value(m_doc, "verified_env") == Environment()
			&& StartEnvMatches() && (stored || editor_value(m_doc, "verified_pace") == VerificationPace())
			&& (script.empty() || !_stricmp(script.c_str(), ScriptTokensHash().c_str()))
			&& !save.empty() && !_stricmp(editor_value(m_doc, "verified_save").c_str(), save.c_str()))
			return;
		if (!stored)
		{
			StoreVerification	();
			return;
		}
	}
	ClearVerificationKeys	();
}

bool CSessionModel::ClearVerificationKeys()
{
	const char* const keys[]	= { "verified_hash", "verified_ticks", "verified_finish", "verified_env", "verified_pace", "verified_script", "verified_save" };
	bool					cleared	= false;
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i)
		if (!editor_value(m_doc, keys[i]).empty())
		{
			ChangeQuietly	(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, std::string(keys[i]) + "="));
			cleared			= true;
		}
	return cleared;
}

// The start_* keys (plan 2026-12-03-tas-loot-live-vs-true, W1, keys in core/TasEdStartWorld.h), at every save: a save
// of the text the session predicted, with a path and the boot's capture, writes them (the objects the predictions used,
// as captured at boot; the actor at tick 0; start_env); any other save empties keys that name another save or other
// tokens. They are not tied to a verification: a verdict that differs leaves them.
void CSessionModel::SaveStartWorldKeys()
{
	const CSession& s		= Session();
	const bool current		= !m_text_pending && &s.NextText() == &s.Text() && s.NextText() == WriteScript(m_doc);
	const CSession::SStartCapture& capture	= s.StartCapture();
	const std::string save	= SaveHashText();
	if (!current || !s.Path().Size() || !capture.valid || save.empty())
	{
		SStartWorldHeader	stored;
		const std::string tokens	= ScriptTokensHash();
		if (!editor_value(m_doc, "start_world").empty() && (!ParseStartWorld(editor_value(m_doc, "start_world"), stored)
			|| _stricmp(StartHex(true, stored.save_hash).c_str(), save.c_str()) || _stricmp(StartHex(true, stored.token_hash).c_str(), tokens.c_str())))
			ClearStartWorldKeys();
		return;
	}
	std::vector<SStartCaptured>	captured;
	for (size_t i = 0; i < capture.objects.size(); ++i)
	{
		const STASStartObject& o	= capture.objects[i];
		SStartCaptured		c;
		c.name				= o.name;
		c.runtime			= o.runtime;
		c.duplicate			= o.duplicate;
		c.has_pose			= o.has_pose;
		c.pose				= o.pose;
		c.has_shell			= o.has_shell;
		c.shell				= o.shell;
		captured.push_back	(c);
	}
	std::vector<SStartObj>	listed;
	unsigned				skipped = 0;
	StartListObjects		(captured, s.StartUsedNames(), listed, skipped);
	SStartWorldHeader		header;
	header.version			= kStartWorldVersion;
	header.save_hash		= (unsigned)strtoul(save.c_str(), 0, 16);
	header.token_hash		= (unsigned)strtoul(ScriptTokensHash().c_str(), 0, 16);
	header.count			= (unsigned)listed.size();
	header.skipped			= skipped;
	SStartActor				actor;
	actor.weight			= capture.actor.weight;
	actor.items				= capture.actor.items;
	actor.inv_hash			= capture.actor.inv_hash;
	actor.power				= capture.actor.power;
	std::vector<std::pair<std::string, std::string> >	keys;
	keys.push_back			(std::make_pair(std::string("start_world"), FormatStartWorld(header)));
	for (size_t i = 0; i < listed.size(); ++i)
		keys.push_back		(std::make_pair(StartObjKey(i), FormatStartObj(listed[i])));
	keys.push_back			(std::make_pair(std::string("start_actor"), capture.actor.valid ? FormatStartActor(actor) : std::string()));
	keys.push_back			(std::make_pair(std::string("start_env"), capture.env));
	// R (core/TasEdRunCheck.h): the run check's keys of the same prediction, its trace records [0, finish) (what a true run
	// records before its program finishes) and the E1 fields of the last of them. Empty while the prediction has no finish.
	std::string				run_hash, run_extra, run_blocks;
	const CPath&			path = s.Path();
	const int				finish = s.FinishTick();
	if (finish > 0 && (size_t)finish <= path.Size())
	{
		SRunHash			rh;
		std::vector<unsigned>	prefix;
		rh.hash				= path.HashPrefix((size_t)finish, kRunBlockSize, prefix);
		rh.records			= (unsigned)finish;
		rh.token_hash		= header.token_hash;
		rh.save_hash		= header.save_hash;
		for (int i = 0; i < finish && rh.unvouched < 0; ++i)
			if (path.At((size_t)i).notices & kNoticesUnvouching)
				rh.unvouched	= i;
		const SSample&		last = path.At((size_t)finish - 1);
		SRunExtra			extra;
		extra.weight		= last.weight;
		extra.items			= last.items;
		extra.belt			= last.belt;
		extra.inv_hash		= last.inv_hash;
		extra.bag			= last.bag;
		run_hash			= FormatRunHash(rh);
		run_extra			= FormatRunExtra(extra);
		run_blocks			= FormatRunBlocks(kRunBlockSize, prefix);
	}
	keys.push_back			(std::make_pair(std::string("run_hash"), run_hash));
	keys.push_back			(std::make_pair(std::string("run_extra"), run_extra));
	keys.push_back			(std::make_pair(std::string("run_blocks"), run_blocks));
	for (size_t i = 0; i < keys.size(); ++i)
		if (editor_value(m_doc, keys[i].first.c_str()) != keys[i].second)
			ChangeQuietly	(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, keys[i].first + "=" + keys[i].second));
	// start_obj_<i> of an earlier save beyond this one's count are emptied.
	for (size_t i = 0; i < m_doc.editor.size(); ++i)
	{
		const std::string& key	= m_doc.editor[i].first;
		if (!IsStartWorldKey(key) || m_doc.editor[i].second.empty() || _strnicmp(key.c_str(), "start_obj_", 10))
			continue;
		if (strtoul(key.c_str() + 10, 0, 10) >= listed.size())
			ChangeQuietly	(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, key + "="));
	}
	Msg						("%s start world stored: %s objects=%u skipped=%u", c_log_prefix, FormatStartWorld(header).c_str(), (u32)listed.size(), skipped);
	Msg						("%s run check keys stored: run_hash=%s run_extra=%s", c_log_prefix, run_hash.empty() ? "-" : run_hash.c_str(), run_extra.empty() ? "-" : run_extra.c_str());
	FlushLog				();
}

bool CSessionModel::ClearStartWorldKeys()
{
	std::vector<std::string>	keys;
	for (size_t i = 0; i < m_doc.editor.size(); ++i)
		if (IsStartWorldKey(m_doc.editor[i].first) && !m_doc.editor[i].second.empty())
			keys.push_back	(m_doc.editor[i].first);
	for (size_t i = 0; i < keys.size(); ++i)
		ChangeQuietly		(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, keys[i] + "="));
	return !keys.empty();
}

bool CSessionModel::StartEnvMatches() const
{
	const std::string stored	= editor_value(m_doc, "start_env");
	const CSession::SStartCapture& capture	= Session().StartCapture();
	// StartEnvDifference, not ==: a stored text without a later switch (StartEnvMissingValue) still matches.
	return stored.empty() || (capture.valid && StartEnvDifference(capture.env, stored).empty());
}

// The pace of the current verdict as the file stores it: "fast" or "real".
std::string CSessionModel::VerificationPace() const
{
	SStatus					status;
	Session().GetStatus		(status);
	return status.verify_fast ? "fast" : "real";
}

// The token texts of the document's [script_event] in the replayer's order, each followed by a line
// break: the part of the program that SameProgram compares beside the cells. The verified_ keys belong
// to it, so that what keeps the program (a label, a comment, the layout, a header value, [editor], and
// the header operations of the project browser) never parts the keys from their script, and a token
// edited by hand outside the editor still does.
std::string CSessionModel::ScriptTokens() const
{
	std::vector<std::string>	tokens;
	token_texts				(WriteScript(m_doc), Session().Info().script_path, tokens);
	std::string				out;
	for (size_t i = 0; i < tokens.size(); ++i)
		out					+= tokens[i] + "\n";
	return out;
}

// The hash of ScriptTokens as verified_script stores it: FNV-1a, eight hexadecimal digits.
std::string CSessionModel::ScriptTokensHash() const
{
	const std::string part	= ScriptTokens();
	unsigned				hash = 2166136261u;
	for (size_t i = 0; i < part.size(); ++i)
	{
		hash				^= (unsigned char)part[i];
		hash				*= 16777619u;
	}
	string16				text;
	sprintf_s				(text, sizeof(text), "%08X", hash);
	return text;
}

// The hash of the project's save as verified_save stores it: the FNV-1a of its bytes read at the open,
// eight hexadecimal digits; "" when the save could not be read (then no stored verification holds).
std::string CSessionModel::SaveHashText() const
{
	if (!m_save_hash_ok)
		return std::string();
	string16				text;
	sprintf_s				(text, sizeof(text), "%08X", m_save_hash);
	return text;
}

// At the open and after every save: the verified_ keys the file holds belong to its tokens, unless
// their verified_script names others (a token was edited outside the editor after the keys were
// written). A file without verified_script (written before the key existed) is taken as before.
void CSessionModel::NoteVerifiedScript()
{
	const std::string script	= editor_value(m_doc, "verified_script");
	const bool belongs		= !editor_value(m_doc, "verified_hash").empty() && (script.empty() || !_stricmp(script.c_str(), ScriptTokensHash().c_str()));
	m_verified_script		= belongs ? ScriptTokens() : std::string();
}

// The environment a verification holds for: tick length in steps, early start, the two strafebot margins,
// " nolockstep" when the game outside the editor replays the script without lockstep (a verification
// stored under one of the two settings is not taken for valid under the other), and " nofrontback" when
// tas_strafebot_nofrontback is on (it changes which jumps the bot steers; off keeps the stored strings valid).
std::string CSessionModel::Environment() const
{
	const CSession& s		= Session();
	const std::string& nfb	= s.BorrowedStrafebot(4);
	const bool nofrontback	= nfb == "on" || nfb == "1" || nfb == "true";
	string256				text;
	_snprintf_s				(text, sizeof(text), _TRUNCATE, "%d %d %s %s%s%s", s.Info().lockstep, s.Info().early_start ? 1 : 0,
		s.BorrowedStrafebot(2).c_str(), s.BorrowedStrafebot(3).c_str(), s.Info().lockstep_outside ? "" : " nolockstep",
		nofrontback ? " nofrontback" : "");
	return text;
}

void CSessionModel::PushToast(const std::string& text, int kind)
{
	m_toasts.push_back		(std::make_pair(text, kind));
}

bool CSessionModel::Recover(std::string& out_error)
{
	if (!SessionActive())
	{
		out_error			= "no session";
		return false;
	}
	if (m_recovery_found.empty())
	{
		out_error			= "no recovery copy was found at the open";
		return false;
	}
	if (m_doc.read_only)
	{
		out_error			= "the document is read-only: " + m_doc.read_only_reason;
		return false;
	}
	std::string				bytes;
	if (!ReadFileBytes(m_recovery_found.c_str(), bytes))
	{
		out_error			= "cannot read " + m_recovery_found;
		return false;
	}
	std::string				error;
	if (!ReplaceDocument(bytes, error))
	{
		out_error			= "the recovery copy is not a script that can be edited: " + error;
		return false;
	}
	// The found copy is taken: its text is the document now, and undo gives the text before it back.
	// The session's own copy holds that text before the found one goes, so that a crash in between
	// loses nothing. When the session writes no copy (one that is not its own sits under its name and
	// no found name is free) the found copy stays and is offered again. An older found copy is offered
	// next.
	if (!WriteRecovery())
		Msg					("%s the recovery copy %s stays: no copy of this session holds its text", c_log_prefix, m_recovery_found.c_str());
	else if (!DeleteFileA(m_recovery_found.c_str()))
		Msg					("%s error: the recovery copy %s cannot be removed", c_log_prefix, m_recovery_found.c_str());
	OfferRecovery			();
	return true;
}

bool CSessionModel::DiscardRecovery(std::string& out_error)
{
	if (!SessionActive())
	{
		out_error			= "no session";
		return false;
	}
	if (m_recovery_found.empty())
	{
		out_error			= "no recovery copy was found at the open";
		return false;
	}
	if (!DeleteFileA(m_recovery_found.c_str()) && GetFileAttributesA(m_recovery_found.c_str()) != INVALID_FILE_ATTRIBUTES)
	{
		out_error			= "cannot remove " + m_recovery_found;
		return false;
	}
	// An older found copy is offered next.
	OfferRecovery			();
	return true;
}

// tas_editor_load_text (a test command): a text that parses as an editable script becomes the
// document, one undoable edit, and takes the normal path to the simulation. Any other text is not
// put beside the document: one the replayer refuses goes to the session, which refuses it as well
// (STALE with the reason, the path kept); one the replayer would take but the document does not is
// refused here.
bool CSessionModel::LoadText(const std::string& bytes, std::string& out_error)
{
	if (!SessionActive())
	{
		out_error			= "no session";
		return false;
	}
	if (ReplaceDocument(bytes, out_error))
		return true;
	LPCSTR file_name		= strrchr(Session().Info().script_path, '\\');
	file_name				= file_name ? file_name + 1 : Session().Info().script_path;
	const TASProgramId probe	= TASEdCompileText(bytes.data(), (u32)bytes.size(), file_name);
	if (probe)
	{
		TASEdReleaseProgram	(probe);
		out_error			= "the document does not take this text: " + out_error;
		return false;
	}
	Session().RequestSetText(bytes);
	out_error.clear			();
	return true;
}

bool CSessionModel::ReplaceDocument(const std::string& bytes, std::string& out_error)
{
	if (m_doc.read_only)
	{
		out_error			= "the document is read-only: " + m_doc.read_only_reason;
		return false;
	}
	SDocument				replaced;
	if (!ParseScript(bytes, ScriptBaseName(Session().Info().script_path), replaced) || replaced.read_only)
	{
		out_error			= replaced.read_only_reason.empty() ? std::string("not a script") : replaced.read_only_reason;
		return false;
	}
	Record					(m_doc);
	m_doc					= replaced;
	DocumentChanged			(true);
	return true;
}

// ---------------------------------------------------------------------------------------------
// The recovery copy.

// A text that must not be lost (the outside text a save writes over) becomes a found copy, as a
// recovery copy found at the open does: it is offered until the user takes or discards it.
std::string CSessionModel::KeepFoundCopy(const std::string& bytes)
{
	const std::string target	= SaveTarget(0);
	if (target.empty())
		return std::string();
	for (int i = 1; i <= c_found_max; ++i)
	{
		const std::string found	= found_name(target, i);
		if (GetFileAttributesA(found.c_str()) != INVALID_FILE_ATTRIBUTES)
			continue;
		std::string			error;
		if (WriteFileReplacing(found.c_str(), bytes, error))
			return found;
		Msg					("%s error: %s", c_log_prefix, error.c_str());
		return std::string();
	}
	return std::string();
}

// The session writes and removes only a copy of its own: a copy under its name that it did not write
// (one that could not be moved aside at the open, one that appeared since) is moved to a found name
// first, and when that is not possible no copy is written.
bool CSessionModel::WriteRecovery()
{
	m_recovery_due			= false;
	const std::string target	= SaveTarget(0);
	if (target.empty())
		return false;
	const std::string copy	= target + c_recovery_suffix;
	if (!m_own_copy && GetFileAttributesA(copy.c_str()) != INVALID_FILE_ATTRIBUTES)
	{
		if (!move_to_found(target, copy))
		{
			if (!m_foreign_copy)
				Msg			("%s error: the recovery copy %s is not this session's and cannot be moved to a found name: no copy written", c_log_prefix, copy.c_str());
			m_foreign_copy	= true;
			FlushLog		();
			return false;
		}
		m_foreign_copy		= false;
		OfferRecovery		();
	}
	std::string				error;
	const bool written		= WriteFileReplacing(copy.c_str(), WriteScript(m_doc), error);
	if (written)
	{
		m_own_copy			= true;
		Msg					("%s recovery copy written %s", c_log_prefix, copy.c_str());
	}
	else
		Msg					("%s error: recovery copy: %s", c_log_prefix, error.c_str());
	FlushLog				();
	return written;
}

void CSessionModel::RemoveRecovery()
{
	if (!SessionActive())
		return;
	const std::string target	= SaveTarget(0);
	if (target.empty())
		return;
	const std::string copy	= target + c_recovery_suffix;
	if (!m_own_copy)
		return;
	m_own_copy				= false;
	if (GetFileAttributesA(copy.c_str()) != INVALID_FILE_ATTRIBUTES && DeleteFileA(copy.c_str()))
	{
		Msg					("%s recovery copy removed", c_log_prefix);
		FlushLog			();
	}
}

// ---------------------------------------------------------------------------------------------
// The document and its history (CHistory of core/TasEdDocument.h, the one the document's tests run).
// A group records one step, at its first change; a cancelled group leaves neither an undo nor a redo
// step, and the redo history is again the one from before it.

void CSessionModel::Record(const SDocument& before)
{
	m_history.Record		(before);
}

void CSessionModel::DocumentChanged(bool simulate)
{
	++m_doc_revision;
	if (simulate)
	{
		m_text_pending		= true;
		// The stored verification is compared with the path of the new text once it is predicted: an edit
		// taken back (undo, the deletion of what was added) gives the stored path again, and with it the
		// stored verdict (play test P30).
		m_stored_checked	= false;
		// A change of the program after a save: the verification it waits for no longer belongs to the
		// saved bytes, so the wait ends here. The save's live run is withdrawn while it has not started,
		// so that no live run starts on unsaved text; one that runs already ends at once when the text
		// reaches the session (CSession::EndLiveForText), and its result is not stored.
		if (m_verify_wait)
		{
			m_verify_wait	= false;
			PushToast		("Saved, not verified", 2);
			Msg				("%s verification of the save abandoned: the document changed", c_log_prefix);
			if (Session().WithdrawLive())
				Msg			("%s live run of the save withdrawn", c_log_prefix);
			FlushLog		();
		}
	}
	m_recovery_due			= true;
	m_last_change_ms		= GetTickCount();
}

// A quiet change that is a step of its own: the document before it is recorded, so that an undo takes
// back this change and nothing else (without the record an undo of the step before it restores that
// step's document and the quiet change goes with it). Nothing is recorded for a change that leaves the
// bytes as they are, nor inside an open group (one step is being made there).
bool CSessionModel::ChangeQuietlyAsStep(const SEdit& edit, std::string* out_error)
{
	const SDocument before	= m_doc;
	if (!ChangeQuietly(edit, out_error))
		return false;
	if (m_group_depth == 0 && WriteScript(m_doc) != WriteScript(before))
		Record				(before);
	return true;
}

bool CSessionModel::ChangeQuietly(const SEdit& edit, std::string* out_error)
{
	std::string				error;
	if (!ApplyEdit(m_doc, edit, &error))
	{
		Msg					("%s error: %s", c_log_prefix, error.c_str());
		if (out_error)		*out_error = error;
		return false;
	}
	// The document a cancelled group goes back to has the change too: it is no part of the group's
	// edits (a cancel would lose it from the document while the file or the session has it).
	if (m_group_depth > 0)
		ApplyEdit			(m_group_doc, edit);
	DocumentChanged			(false);
	if (!m_text_pending)
		Session().ReplaceTextSameProgram(WriteScript(m_doc));
	return true;
}

// The script text window's Save: the same replacement as tas_editor_load_text makes, except that a text
// the document refuses is not offered to the session (the window shows the reason and stays open).
bool CSessionModel::ReplaceScriptText(const std::string& bytes, std::string* out_error)
{
	std::string				error;
	if (!SessionActive())
		error				= "no session";
	else if (m_group_depth > 0)
		error				= "an edit is in progress";
	else if (bytes == WriteScript(m_doc))
		return true;
	else if (ReplaceDocument(bytes, error))
		return true;
	if (out_error)			*out_error = error;
	return false;
}

const SDocument& CSessionModel::Document() const	{ return m_doc; }
unsigned CSessionModel::DocumentRevision() const	{ return m_doc_revision; }

bool CSessionModel::Apply(const SEdit& edit, std::string* out_error)
{
	if (!SessionActive())
	{
		if (out_error)		*out_error = "no session";
		return false;
	}
	SDocument before		= m_doc;
	if (!ApplyEdit(m_doc, edit, out_error))
		return false;
	// An edit that changes no byte (a value set to the one it has) is no step and no new run.
	if (WriteScript(m_doc) == WriteScript(before))
		return true;
	Record					(before);
	DocumentChanged			(true);
	return true;
}

void CSessionModel::BeginEditGroup()
{
	if (m_group_depth++ == 0)
		m_group_doc			= m_doc;
	m_history.BeginGroup	();
}

void CSessionModel::EndEditGroup()
{
	if (m_group_depth <= 0)
		return;
	--m_group_depth;
	m_history.EndGroup		();
}

// A group that recorded nothing leaves the document as it is. A quiet change made while the group was
// open (the verified_ keys of a save) survives the cancel either way: ChangeQuietly makes it in the
// document of the group's begin too.
void CSessionModel::CancelGroup()
{
	if (m_group_depth <= 0)
		return;
	m_group_depth			= 0;
	if (!m_history.CancelGroup())
		return;
	m_doc					= m_group_doc;
	DocumentChanged			(true);
}

bool CSessionModel::Undo()
{
	if (m_group_depth > 0 || !m_history.Undo(m_doc))
		return false;
	DocumentChanged			(true);
	return true;
}

bool CSessionModel::Redo()
{
	if (m_group_depth > 0 || !m_history.Redo(m_doc))
		return false;
	DocumentChanged			(true);
	return true;
}

bool CSessionModel::CanUndo() const	{ return m_history.CanUndo(); }
bool CSessionModel::CanRedo() const	{ return m_history.CanRedo(); }

bool CSessionModel::Dirty() const
{
	if (m_dirty_revision != m_doc_revision)
	{
		m_dirty_revision	= m_doc_revision;
		m_dirty				= WriteScript(m_doc) != m_saved_bytes;
	}
	return m_dirty;
}

bool CSessionModel::OutsideChanged() const		{ return m_outside_changed; }

// The save of tas_editor_save over and of the menu's "Save over the outside change" (SaveNow keeps the
// outside text as a found copy first).
bool CSessionModel::SaveOver(std::string* out_error)
{
	m_save_over				= true;
	const bool ok			= Save(out_error);
	m_save_over				= false;
	return ok;
}

bool CSessionModel::Save(std::string* out_error)
{
	string256				error;
	error[0]				= 0;
	const bool ok			= Session().SaveDocument(error);
	if (!ok && out_error)	*out_error = error;
	return ok;
}

// ---------------------------------------------------------------------------------------------
// The path, the status and time: the session's own answers.

size_t CSessionModel::SampleCount() const			{ return Session().Path().Size(); }
const SSample& CSessionModel::Sample(size_t tick) const	{ return tick < Session().Path().Size() ? Session().Path().At(tick) : s_empty_sample; }
// While an edit waits for its flush, or its text for its run, no sample belongs to the document's text.
size_t CSessionModel::SimulatedTo() const
{
	const CSession& s		= Session();
	return (m_text_pending || &s.NextText() != &s.Text()) ? 0 : s.SimulatedTo();
}
size_t CSessionModel::LiveSampleCount() const		{ return Session().LiveRunPath().Size(); }
const SSample& CSessionModel::LiveSample(size_t tick) const	{ return tick < Session().LiveRunPath().Size() ? Session().LiveRunPath().At(tick) : s_empty_sample; }
unsigned CSessionModel::PathRevision() const		{ return Session().PathRevision(); }

void CSessionModel::Status(SStatusView& out) const
{
	SStatus					st;
	Session().GetStatus		(st);
	out.status				= st.status;
	out.tick				= st.tick;
	out.horizon				= st.horizon;
	out.reason				= st.reason;
	out.simulated_percent	= st.simulated_percent;
	out.unvouched_from		= st.unvouched_from == u32(-1) ? UINT_MAX : st.unvouched_from;
	out.verify				= st.verify;
	out.verify_tick			= st.verify_tick == u32(-1) ? UINT_MAX : st.verify_tick;
	out.verify_reason		= st.verify_reason;
	out.verify_fast			= !!st.verify_fast;
	out.verify_blast		= !!st.verify_blast;
	const u32 changer		= Session().LiveChangerTick();
	out.live_changer_tick	= changer == u32(-1) ? -1 : (int)changer;
	const u32 rejected		= Session().LiveRejectTick();
	out.live_reject_tick	= rejected == u32(-1) ? -1 : (int)rejected;
	out.live_reject_stays	= Session().LiveRejectStays();
	out.held				= m_text_pending && m_text_held;
	// The reason of the first unvouching notice, in words (spec W6, plan 3 Task 24).
	out.unvouched_reason.clear();
	const CPath& path		= Session().Path();
	if (out.unvouched_from != UINT_MAX && out.unvouched_from < path.Size())
		out.unvouched_reason	= NoticeReasonItem(path.At(out.unvouched_from).notices, out.unvouched_from, 0, path.At(out.unvouched_from).item,
								  Session().MovedObjectName(out.unvouched_from));
}

void CSessionModel::Info(SInfoView& out) const
{
	const SOpenInfo& i		= Session().Info();
	out.script_key			= i.script_key;
	out.level_name			= i.level_name;
	out.save_name			= i.save_name;
	out.script_type			= i.script_type;
	out.early_start			= !!i.early_start;
	out.lockstep			= i.lockstep;
	out.tick_seconds		= g_tas_lockstep_step_sec * float(i.lockstep);
	out.read_only			= m_doc.read_only;
	out.warnings.clear		();
	out.tail_covered		= !!i.lockstep_fixed_outside;
	// Spec R9: an extended script has no start of its own outside the editor; its path starts where the
	// editor starts it, and the replay outside the editor does not apply to it.
	if (i.script_type == tasg::eScriptExtended)
		out.warnings.push_back("start tick defined by the editor: an extended script has no start of its own outside it");
	if (!Session().AlsoAutostarts().empty())
		out.warnings.push_back("also autostarts: " + Session().AlsoAutostarts());
	// The session simulates and verifies in lockstep; with tas_lockstep 0 and tas_lockstep_auto 0 the game
	// outside replays the script in legacy frames (SOpenInfo::lockstep_outside).
	if (!i.lockstep_outside)
		out.warnings.push_back("outside the editor this script replays without lockstep");
	// The autostart picks a level script from the actor's position in the loaded save (spec 10.1): a
	// start zone that does not hold that position is never picked outside the editor.
	if (i.script_type == tasg::eScriptLevel && i.save_name[0])
	{
		if (s_start_save != i.save_name)
		{
			SSaveInfo			save;
			s_start_save		= i.save_name;
			s_start_mismatch	= false;
			const int index		= TASEdFindScript(i.script_key);
			STASEdScriptInfo	info;
			if (SaveRead(i.save_name, save) && save.valid && index >= 0 && TASEdScriptInfo((u32)index, info)
				&& info.type == tasg::eScriptLevel && info.has_start_zone)
			{
				const float position[3] = { save.position.x, save.position.y, save.position.z };
				s_start_mismatch	= !TASEdZoneContains(info.start_zone, position);
			}
		}
		if (s_start_mismatch)
			out.warnings.push_back("start mismatch: the autostart would not pick this script from its save");
	}
	// Spec 11.5: the strafebot is exact only at tick length 1.
	if (i.lockstep != 1 && UsesStrafebot())
	{
		char text[96];
		sprintf_s			(text, sizeof(text), "tick length %d: the strafebot is exact only at tick length 1", i.lockstep);
		out.warnings.push_back(text);
	}
}

// TasEdSessionSave.cpp after a save refreshed the library: the start zone may have changed.
void SessionStartRecheck()
{
	s_start_save.clear		();
}

// The script uses the strafebot when the state of a node of the document has it on, when a node runs
// with the ambient state and that is on, or when a sample of the path has the steering flag. Worked
// out again only when the document, the path or the ambient state changed.
bool CSessionModel::UsesStrafebot() const
{
	const int ambient		= AmbientStrafebot();
	const unsigned path_rev	= PathRevision();
	if (m_strafe_valid && m_strafe_doc_revision == m_doc_revision && m_strafe_path_revision == path_rev && m_strafe_ambient == ambient)
		return m_strafe_used;
	bool used				= false;
	std::vector<SNode>		nodes;
	std::vector<SNodeState>	states;
	BuildNodes				(m_doc, nodes);
	DeriveStates			(m_doc, nodes, states);
	const bool ambient_on	= ambient >= 0 && (ambient & 1);
	for (size_t n = 0; n < states.size() && !used; ++n)
		used				= states[n].strafebot == 1 || (states[n].strafebot < 0 && ambient_on);
	for (size_t t = 0, count = SampleCount(); t < count && !used; ++t)
		used				= (Sample(t).flags & kSampleFlagBotSteers) != 0;
	m_strafe_valid			= true;
	m_strafe_used			= used;
	m_strafe_doc_revision	= m_doc_revision;
	m_strafe_path_revision	= path_rev;
	m_strafe_ambient		= ambient;
	return used;
}

// The item index is the token ordinal (the document's items are the replayer's tokens in order). A
// wait: the tick on which it resolved (the tick on which its node's items ran), -1 while it has not
// resolved; any other item: the tick on which its first cell ran, -1 if it never ran. The session's
// TokenTick answers exactly that; its TokenBeginTick (the tick a wait was first reached) is not it.
int CSessionModel::TokenTick(int item) const		{ return Session().TokenTick(item); }
// The user's playhead, not the tick the world stands at while a run simulates elsewhere
// (CSession::UserPlayhead): the timeline, the read-out, the ghost and the follow camera stay at it.
unsigned CSessionModel::Playhead() const			{ return Session().UserPlayhead(); }
bool CSessionModel::Playing() const					{ return Session().State() == eStatePlaying; }
float CSessionModel::PlaySpeed() const				{ return Session().PlaySpeed(); }
// While a live run is under way (LiveRunning) every transport request but Pause is dropped here:
// the session keeps a request for after the run, and nothing asked during it is carried out later.
// (The session's own live request is not cleared as a whole: a save's verification posts it too.)
void CSessionModel::Seek(unsigned tick)				{ if (!LiveRunning()) Session().RequestSeek(tick); }
// A step counts from the user's playhead: during a re-simulation, or after a seek that waits, it
// chains from that tick. The seek is clamped to the path when it is applied (the path of a
// re-simulation is shorter than the user's tick until the run has passed it).
void CSessionModel::Step(int ticks)
{
	if (LiveRunning() || !Session().Path().Size())
		return;
	int tick				= (int)Playhead() + ticks;
	if (tick < 0)			tick = 0;
	Session().RequestSeek	((u32)tick);
}
void CSessionModel::Play(float speed)				{ if (!LiveRunning()) Session().RequestPlay(speed); }
void CSessionModel::Pause()							{ Session().RequestPause(); }      // ends a live run ("stopped by request")
void CSessionModel::LiveRun(int pace)				{ if (!LiveRunning()) Session().RequestLive(pace); }
void CSessionModel::Verify()						{ if (!LiveRunning()) StartVerification(); }

// A verification runs at the game's own pace unless the user asks for the fast one (play test P2: the
// living world at another pace is another world, and a fast verdict can be wrong both ways).
void CSessionModel::StartVerification()
{
	const bool fast			= g_tas_editor_verify_pace == 1;
	Msg						("%s verify pace=%s", c_log_prefix, fast ? "fast" : "real");
	FlushLog				();
	Session().RequestLive	(fast ? 2 : 0);
}
void CSessionModel::ResetByReload()					{ if (!LiveRunning()) Session().RequestReset(); }
bool CSessionModel::LiveRunning() const
{
	const ESessionState state	= Session().State();
	return state == eStateLiveBoot || state == eStateLive;
}

// The session's answers (plan 1 Task 12, TasEdCheckpoints.cpp). In a live run the real actor is the
// one to watch (IEditorModel::LiveRunning): its body is shown in every view. In Edit the world may stand
// elsewhere with nothing pending: after a text re-run by reload the playhead stays at the user's tick
// and the actor at the path's end (CSession::WorldAtPlayhead).
bool CSessionModel::ActorAtPlayhead() const
{
	if (LiveRunning())
		return true;
	if (Session().State() == eStateEdit && !Session().WorldAtPlayhead())
		return false;
	return Session().ActorAtPlayhead();
}

// A drag's edits are interactive: while its group is open, Flush holds its text back where the
// session would re-run it by reload. The session's own preview mode (spec K12, CSession::SetInteractive)
// follows it.
void CSessionModel::SetInteractive(bool on)
{
	m_interactive			= on;
	Session().SetInteractive(on);
}
// Dropped during a live run as the transport requests are (spec X19; C-M9 of the whole-branch review).
void CSessionModel::SetWorkEnd(unsigned tick)		{ if (!LiveRunning()) Session().RequestSetLimit(tick == UINT_MAX ? u32(-1) : tick); }
unsigned CSessionModel::WorkEnd() const				{ return Session().Limit() == u32(-1) ? UINT_MAX : Session().Limit(); }

// The level changers of the level (TasEdView.h, made once per boot and read in place).
size_t CSessionModel::LevelChangerCount() const
{
	return ViewLevelChangers().size();
}
void CSessionModel::LevelChanger(size_t index, SLevelChangerView& out) const
{
	const xr_vector<SLevelChangerView>& changers	= ViewLevelChangers();
	if (index < changers.size())	out = changers[index];
	else							out = SLevelChangerView();
}

// One queue, in order: the session's toasts (a checkpoint mismatch) join the model's own as they come,
// once a frame (OnFrame) and before every take.
void CSessionModel::TakeSessionToasts()
{
	std::string				text;
	int						kind = 0;
	while (Session().TakeToast(text, kind))
		PushToast			(text, kind);
}

bool CSessionModel::TakeToast(std::string& out_text, int& out_kind)
{
	TakeSessionToasts		();
	if (m_toasts.empty())
		return false;
	out_text				= m_toasts.front().first;
	out_kind				= m_toasts.front().second;
	m_toasts.erase			(m_toasts.begin());
	return true;
}

// how & 3: 0 exit to the browser, 1 the main menu, 2 stay in the level (CSession::RequestClose's to:
// 1 the browser, 2 the main menu); kCloseDiscard: the edits are discarded, the recovery copy goes.
void CSessionModel::Close(int how)
{
	const int where			= how & 3;
	if (how & kCloseDiscard)
		m_discard_recovery	= true;
	Session().RequestClose	(where == 2, where == 0 ? 1 : (where == 1 ? 2 : 0));
}
bool CSessionModel::SaveVerifying() const			{ return m_verify_wait; }
void CSessionModel::SetPlaySpeed(float speed)		{ if (!LiveRunning()) Session().SetPlaySpeed(speed); }
void CSessionModel::DiscardOnClose()				{ m_discard_recovery = true; }
int CSessionModel::AmbientStrafebot() const			{ return Session().AmbientStrafebot(); }

// ---------------------------------------------------------------------------------------------
// The start hash and the comparison (plan 3 Task 8, spec 13, X15).

// The start of the path as a number (spec X15). This replaces the normalized state hash of the spec
// (StateNormalizedHash of the start capture): that hash was seen to differ between two opens of one
// project, because it covers padding and uninitialised members of the captured classes (Task 8
// report). It is an FNV-1a hash of (a) the bytes of the project's save file, read once at the open,
// (b) the early-start flag and the lockstep value (the tick length in steps), and (c) the fields of
// path sample 0, the takeover point before any input, that describe the actor (position, velocity,
// view, movement state, body, conditions). Two projects that start from byte-equal saves in the same
// mode have equal hashes; another save, another mode or another actor state gives another.
unsigned CSessionModel::StartHash() const
{
	const CSession& s		= Session();
	if (!SessionActive() || !s.Path().Size())
	{
		// While the path has no sample (a reload): the hash this open worked out already, else the stored one.
		if (SessionActive() && m_open_start_hash != kStartHashUnknown)
			return m_open_start_hash;
		const std::string stored	= editor_value(m_doc, "start_hash");
		return stored.empty() ? kStartHashUnknown : (unsigned)strtoul(stored.c_str(), 0, 16);
	}
	const SSample& o		= s.Path().At(0);
	unsigned				hash = 2166136261u;
	struct SPart { const void* p; size_t size; };
	const int early			= s.Info().early_start ? 1 : 0;
	const int lockstep		= s.Info().lockstep;
	const SPart parts[]		= { { &m_save_hash, sizeof(m_save_hash) }, { &early, sizeof(early) }, { &lockstep, sizeof(lockstep) },
								{ o.pos, sizeof(o.pos) }, { o.vel, sizeof(o.vel) }, { &o.yaw, sizeof(o.yaw) }, { &o.pitch, sizeof(o.pitch) },
								{ &o.mstate, sizeof(o.mstate) }, { &o.mstate_wishful, sizeof(o.mstate_wishful) }, { &o.airborne, sizeof(o.airborne) },
								{ o.body, sizeof(o.body) }, { &o.health, sizeof(o.health) }, { &o.power, sizeof(o.power) }, { &o.contact, sizeof(o.contact) } };
	for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); ++i)
		for (size_t k = 0; k < parts[i].size; ++k)
		{
			hash			^= ((const unsigned char*)parts[i].p)[k];
			hash			*= 16777619u;
		}
	m_open_start_hash		= hash == kStartHashUnknown ? 1u : hash;
	return m_open_start_hash;
}

// The path is complete for the text the session simulates: no edit waits, every sample belongs to
// that text, and the run reached its horizon.
bool CSessionModel::PathSettled() const
{
	const CSession& s		= Session();
	if (m_text_pending || !s.Path().Size() || s.SimulatedTo() != s.Path().Size() || s.NextText() != s.Text())
		return false;
	SStatus					status;
	s.GetStatus				(status);
	return status.status == eStatusPredicted || status.status == eStatusPredictedTo;
}

std::string CSessionModel::Snapshot()
{
	SSnapshot				shot;
	char					name[32];
	sprintf_s				(name, sizeof(name), "snapshot_%u", (u32)m_snapshots.size() + 1);
	shot.name				= name;
	shot.path				= Session().Path();
	shot.start_hash			= StartHash();
	shot.finish				= FinishTick() >= 0 && (size_t)FinishTick() < shot.path.Size() ? FinishTick() : -1;
	m_snapshots.push_back	(shot);
	return shot.name;
}

bool CSessionModel::CompareLoad(const char* script_key, std::string* out_error)
{
	CompareClear			();
	std::string				error;
	const std::string key	= script_key ? script_key : "";
	if (!SessionActive())
		error				= "no session";
	else if (key.empty())
		error				= "no project named";
	if (error.empty())
	{
		// A snapshot of this session.
		for (size_t i = 0; i < m_snapshots.size(); ++i)
			if (!_stricmp(m_snapshots[i].name.c_str(), key.c_str()))
			{
				m_cmp_path	= m_snapshots[i].path;
				m_cmp_name	= m_snapshots[i].name;
				m_cmp_hash	= m_snapshots[i].start_hash;
				m_cmp_finish	= m_snapshots[i].finish;
				return true;
			}
		const int index		= TASEdFindScript(key.c_str());
		STASEdScriptInfo	info;
		bool				same_level = false;
		if (index < 0 || !TASEdScriptInfo((u32)index, info))
			error			= key + " is not a script of the library";
		else
		{
			for (size_t i = 0; i < ProjectCount(); ++i)
				if (!_stricmp(ProjectKey(i), info.key))
					same_level	= true;
			if (!same_level)
				error		= std::string(info.key) + " is not a project of this level";
		}
		if (error.empty())
		{
			// The cache belongs to the script's text as it is on disk now (its event text), else it is stale.
			std::string			bytes;
			tasg::SParsedFile	parsed;
			if (!ReadFileBytes(info.path, bytes))
				error			= std::string("cannot read ") + info.path;
			else
			{
				tasg::ParseScriptText	(bytes, ScriptBaseName(info.path), parsed);
				const std::string file	= CacheFile(info.key);
				SPathCacheHeader	header;
				CPath				path;
				if (GetFileAttributesA(file.c_str()) == INVALID_FILE_ATTRIBUTES)
					error		= std::string(info.key) + " has no stored path: open it in the editor once";
				else if (!ReadPathCache(file, header, path))
					error		= std::string("the stored path of ") + info.key + " cannot be read (cut, or written by another version)";
				else if (header.script_hash != ScriptHash(parsed.event_source))
					error		= std::string("the stored path of ") + info.key + " belongs to an older version of the script";
				else if (_abs(header.tick_seconds - g_tas_lockstep_step_sec * float(Session().Info().lockstep)) > 1e-6f)
				{
					// Compared tick for tick, a path of another tick length (another physics step or
					// lockstep) is another time scale (the start hash does not hold the step length).
					string128	text;
					sprintf_s	(text, sizeof(text), " ran at %.4f s a tick, this session at %.4f s", header.tick_seconds, g_tas_lockstep_step_sec * float(Session().Info().lockstep));
					error		= std::string("the stored path of ") + info.key + text;
				}
				else
				{
					m_cmp_path	= path;
					m_cmp_name	= info.key;
					m_cmp_hash	= header.start_hash;
					m_cmp_finish	= header.finish_tick;
				}
			}
		}
	}
	if (!error.empty())
	{
		if (out_error)		*out_error = error;
		return false;
	}
	return true;
}

void CSessionModel::CompareClear()
{
	m_cmp_path.Clear		();
	m_cmp_name.clear		();
	m_cmp_hash				= kStartHashUnknown;
	m_cmp_finish			= -1;
}

size_t CSessionModel::CompareSampleCount() const	{ return m_cmp_path.Size(); }
int CSessionModel::CompareFinishTick() const		{ return m_cmp_finish; }
const SSample& CSessionModel::CompareSample(size_t tick) const	{ return tick < m_cmp_path.Size() ? m_cmp_path.At(tick) : s_empty_sample; }
const char* CSessionModel::CompareName() const		{ return m_cmp_name.c_str(); }
unsigned CSessionModel::CompareStartHash() const	{ return m_cmp_hash; }

// The projects of the session's level (this one included): a level script by its level, any other
// by the level of its save. Worked out on first use and after a save.
size_t CSessionModel::ProjectCount() const
{
	if (!m_projects_valid)
	{
		m_projects_valid		= true;
		m_projects.clear		();
		if (SessionActive())
		{
			const std::string level	= tasg::NormalizeLevelKey(Session().Info().level_name);
			xr_vector<SProject>	projects;
			ProjectList			(projects);
			for (u32 i = 0; i < projects.size(); ++i)
			{
				const SProject& p	= projects[i];
				const std::string own	= p.script.type == tasg::eScriptLevel ? std::string(p.script.level_key) : tasg::NormalizeLevelKey(p.save.level_name);
				if (!level.empty() && own == level)
					m_projects.push_back(p.script.key);
			}
		}
	}
	return m_projects.size();
}

const char* CSessionModel::ProjectKey(size_t index) const
{
	ProjectCount			();
	return index < m_projects.size() ? m_projects[index].c_str() : "";
}

// The settings page's settings (spec 11.1, 11.4, X4), backed by the console values the game saves
// with its configuration: tas_editor_grid_step, tas_editor_angle_step, tas_editor_verify_on_save,
// tas_editor_verify_pace.
// The choices' texts are UTF-8 (the degree sign is U+00B0).
namespace {
	const u32 c_grid_count		= sizeof(c_tas_editor_grid_steps) / sizeof(c_tas_editor_grid_steps[0]);
	const u32 c_angle_count		= sizeof(c_tas_editor_angle_steps) / sizeof(c_tas_editor_angle_steps[0]);

	int nearest(const float* values, u32 count, float value)
	{
		int best				= 0;
		for (u32 i = 1; i < count; ++i)
			if (_abs(values[i] - value) < _abs(values[best] - value))
				best			= int(i);
		return best;
	}
}

int CSessionModel::SettingCount() const				{ return 4; }

void CSessionModel::SettingGet(int index, SSettingView& out) const
{
	out.id.clear			();
	out.label.clear			();
	out.choices.clear		();
	out.current				= -1;
	char text[32];
	switch (index)
	{
	case 0:
		out.id				= "grid_step";
		out.label			= "Grid step";
		for (u32 i = 0; i < c_grid_count; ++i)
		{
			sprintf_s		(text, sizeof(text), "%g m", c_tas_editor_grid_steps[i]);
			out.choices.push_back(text);
		}
		out.current			= nearest(c_tas_editor_grid_steps, c_grid_count, g_tas_editor_grid_step);
		break;
	case 1:
		out.id				= "angle_step";
		out.label			= "Angle step";
		for (u32 i = 0; i < c_angle_count; ++i)
		{
			sprintf_s		(text, sizeof(text), "%g\xC2\xB0", c_tas_editor_angle_steps[i]);
			out.choices.push_back(text);
		}
		out.current			= nearest(c_tas_editor_angle_steps, c_angle_count, g_tas_editor_angle_step);
		break;
	case 2:
		out.id				= "verify_on_save";
		out.label			= "Verify on save";
		out.choices.push_back("on");
		out.choices.push_back("off");
		out.current			= g_tas_editor_verify_on_save ? 0 : 1;
		break;
	case 3:
		out.id				= "verify_pace";
		out.label			= "Verify pace";
		out.choices.push_back("real time");
		out.choices.push_back("fast");
		out.current			= g_tas_editor_verify_pace == 1 ? 1 : 0;
		break;
	}
}

void CSessionModel::SettingSet(int index, int choice)
{
	if (index == 0 && choice >= 0 && u32(choice) < c_grid_count)
		g_tas_editor_grid_step		= c_tas_editor_grid_steps[choice];
	else if (index == 1 && choice >= 0 && u32(choice) < c_angle_count)
		g_tas_editor_angle_step		= c_tas_editor_angle_steps[choice];
	else if (index == 2 && (choice == 0 || choice == 1))
		g_tas_editor_verify_on_save	= choice == 0 ? 1 : 0;
	else if (index == 3 && (choice == 0 || choice == 1))
		g_tas_editor_verify_pace	= (u32)choice;
}

// The older replayer's zone file of the script's level ($app_data_root$\tas_markers\<level key>.zones.txt,
// the replayer's build_marker_zone_file_path), only read (plan 3 Task 24).
bool CSessionModel::MarkerZonesText(std::string& out_text, std::string& out_path) const
{
	out_text.clear			();
	out_path.clear			();
	const std::string key	= tasg::NormalizeLevelKey(Session().Info().level_name);
	if (key.empty())
		return false;
	string_path				relative, path;
	sprintf_s				(relative, sizeof(relative), "tas_markers\\%s.zones.txt", key.c_str());
	FS.update_path			(path, "$app_data_root$", relative);
	out_path				= path;
	return ReadFileBytes	(path, out_text);
}

int CSessionModel::LiveChangerTick() const
{
	const u32 changer		= Session().LiveChangerTick();
	return changer == u32(-1) ? -1 : (int)changer;
}

size_t CSessionModel::BotJumpCount() const
{
	return Session().BotJumps().size();
}

bool CSessionModel::BotJump(size_t index, SBotJumpView& out) const
{
	const std::vector<SBotJump>& jumps	= Session().BotJumps();
	if (index >= jumps.size())
		return false;
	const SBotJump& j		= jumps[index];
	out.tick_start			= j.index_start;
	out.tick_end			= j.index_end;
	out.side				= j.side;
	out.kicks				= j.kicks;
	out.mismatches			= j.mismatches;
	out.max_velocity_error	= j.max_velocity_error;
	return true;
}

// The predicted path's last sample, UINT_MAX for an empty path: a flight whose track reaches it without an end is cut
// there (design 2026-11-27-tas-physics-prediction, 6.2). It is read from the data alone, so the flights read the same in
// every session state: a play, a seek or a reset over the finished path (compare runs that keep the recorded tracks)
// see the cut that Edit sees.
static unsigned PathLastSample()
{
	const size_t size		= Session().Path().Size();
	return size ? (unsigned)(size - 1) : UINT_MAX;
}

// The flights are cached per throw record, keyed on its bytes (its index among them) and on its track's length and
// stamp, not on PathRevision, which grows with every pushed sample: a record whose track stays as it was keeps its
// flight, a new or changed one is made again from its track (BuildFlight), one that is gone is dropped. When the
// path's last sample moves, the records whose track ends on the old or the new last sample are made again (a cut
// depends on it).
void CSessionModel::SyncThrows() const
{
	const CSession& s		= Session();
	const unsigned path_end	= PathLastSample();
	if (m_throw_revision == s.ThrowsRevision() && m_throw_path_end == path_end)
		return;
	const unsigned old_end	= m_throw_path_end;
	m_throw_revision		= s.ThrowsRevision();
	m_throw_path_end		= path_end;
	const std::vector<SThrow>& throws	= s.Throws();
	const std::vector<STrack>& tracks	= s.ThrowTracks();
	const std::vector<u32>& stamps		= s.ThrowTrackStamps();
	if (m_throw_views.size() > throws.size())
	{
		m_throw_views.resize	(throws.size());
		m_throw_stamps.resize	(throws.size());
		m_throw_track_sizes.resize	(throws.size());
	}
	for (size_t i = 0; i < throws.size(); ++i)
	{
		const STrack& track	= tracks[i];
		const unsigned track_last	= track.points.empty() ? UINT_MAX : throws[i].index + (unsigned)(track.points.size() - 1);
		const bool at_end	= old_end != path_end && !track.points.empty() && (track_last == old_end || track_last == path_end);
		if (!at_end && i < m_throw_views.size() && 0 == memcmp(&m_throw_views[i].t, &throws[i], sizeof(SThrow))
			&& m_throw_stamps[i] == stamps[i] && m_throw_track_sizes[i] == track.points.size())
			continue;
		SThrowView			view;
		view.t				= throws[i];
		BuildFlight			(view.t, track, path_end, view.f);
		if (i < m_throw_views.size())
		{
			m_throw_views[i]		= view;
			m_throw_stamps[i]		= stamps[i];
			m_throw_track_sizes[i]	= track.points.size();
		}
		else
		{
			m_throw_views.push_back		(view);
			m_throw_stamps.push_back	(stamps[i]);
			m_throw_track_sizes.push_back	(track.points.size());
		}
	}
}

size_t CSessionModel::ThrowCount() const
{
	SyncThrows				();
	return m_throw_views.size();
}

std::string CSessionModel::MovedObjectName(unsigned tick) const
{
	const char* name		= Session().MovedObjectName((u32)tick);
	return name ? std::string(name) : std::string();
}

bool CSessionModel::ThrowAt(size_t i, SThrowView& out) const
{
	SyncThrows				();
	if (i >= m_throw_views.size())
		return false;
	out						= m_throw_views[i];
	return true;
}

void LiveThrowFlight(const SLiveThrow& lt, SFlight& out)
{
	// The live flight track as a simulated one (design 2026-11-27-tas-physics-prediction, 6.1): active while the object
	// exists; once it is gone (tracking ended) its last point is the end. A track still being taken that reaches the live
	// run's last sample is cut there.
	STrack					track;
	for (size_t k = 0; k < lt.track.size(); ++k)
	{
		STrackPoint			p;
		p.pos				= lt.track[k];
		p.flags				= kTrackActive;
		track.points.push_back	(p);
	}
	if (!lt.tracking && !track.points.empty())
		track.points.back().flags	|= kTrackEnded;
	const CPath* live		= Session().LivePath();
	BuildFlight				(lt.t, track, live && live->Size() ? (unsigned)(live->Size() - 1) : UINT_MAX, out);
}

// ---------------------------------------------------------------------------------------------
// The session's throws (design 2026-11-27-tas-fire-zoom-prediction, 5.1, 5.6). They are the session's state, kept
// here because this file knows the throw records (core/TasEdProjectile.h, TasEdSession.h).

struct SSessionThrows {
	std::vector<SThrow>		path;			// the throws of the predicted path, sorted by index
	u32						revision;		// grows with every change of path or tracks
	// The simulated track of each record of path, in its order (m_throw_tracks of design 2026-11-27-tas-physics-prediction,
	// 6.1), and per record a stamp that changes with its track (from stamp_next).
	std::vector<STrack>		tracks;
	std::vector<u32>		track_stamps;
	u32						stamp_next;
	// The names of the moved objects of the path's samples that carry notice bit 23, by sample index (design 6.3).
	std::map<u32, std::string>	moved_names;
	std::vector<SThrow>		pending;		// the throws of the sample being pushed, their index not set yet
	std::vector<STasEdGhostSample>	pending_ghosts;	// the ghost samples of the sample being pushed
	std::string				pending_moved;	// the moved object's name of the sample being pushed, empty for none
	std::vector<SLiveThrow>	live;			// the throws of the last live run that was only compared
	std::vector<SLiveThrow>	live_copy;		// KeepLiveThrowsCopy
	SSessionThrows() : revision(0), stamp_next(0) {}
};

SSessionThrows& CSession::Thr() const
{
	if (!m_thr)
		m_thr			= xr_new<SSessionThrows>();
	return *m_thr;
}

const std::vector<SThrow>& CSession::Throws() const				{ return Thr().path; }
u32 CSession::ThrowsRevision() const							{ return Thr().revision; }
const std::vector<STrack>& CSession::ThrowTracks() const		{ return Thr().tracks; }
const std::vector<u32>& CSession::ThrowTrackStamps() const		{ return Thr().track_stamps; }

const char* CSession::MovedObjectName(u32 index) const
{
	const std::map<u32, std::string>& names	= Thr().moved_names;
	std::map<u32, std::string>::const_iterator it	= names.find(index);
	return it == names.end() ? 0 : it->second.c_str();
}
const std::vector<SLiveThrow>& CSession::LiveThrows() const		{ return Thr().live; }

// The throws of a tick and its stop request arrive with the latch of the sample that takes them (OnSample), before
// PushSample decides about the sample. Like the dispatch they are provisional until then: the sample pushed takes
// them at its index (CommitThrows), a sample compared equal keeps the recorded ones (KeepRecordedThrows), a refused
// one drops them (DiscardThrows). Whatever PushSample decides, nothing stays pending after it.
// The track flags of the core (core/TasEdProjectile.h) are the ghost flags of the latch (design
// 2026-11-27-tas-physics-prediction, 6.1).
typedef char c_track_flags_check[(kTrackActive == eTasGhostActive && kTrackContact == eTasGhostContact && kTrackAsleep == eTasGhostAsleep
	&& kTrackEnded == eTasGhostEnded && kTrackFuseEdge == eTasGhostFuseEdge) ? 1 : -1];

void CSession::TakeTickThrows(const STasEdTickWorld& world)
{
	SSessionThrows& thr	= Thr();
	DiscardThrows		();
	for (u32 k = 0; k < world.throw_count && k < c_tas_throws_per_tick; ++k)
	{
		const STasEdThrow& w	= world.throws[k];
		SThrow			t;
		ZeroMemory		(&t, sizeof(t));     // the padding too: the model and KeepRecordedThrows compare records by their bytes
		t.kind			= w.kind;
		CopyMemory		(t.section, w.section, sizeof(t.section));
		t.section[sizeof(t.section) - 1]	= 0;
		for (int c = 0; c < 3; ++c)
		{
			t.pos[c]	= w.pos[c];
			t.dir[c]	= w.dir[c];
			t.vel[c]	= w.vel[c];
		}
		t.force			= w.force;
		t.gravity		= w.gravity;
		t.air_k			= w.air_k;
		t.mass			= w.mass;
		t.radius		= w.radius;
		t.bounce		= w.bounce;
		t.bounce_vel	= w.bounce_vel;
		t.friction		= w.friction;
		t.bounceable	= w.bounceable;
		t.fuse_ms		= w.fuse_ms;
		t.blast_r		= w.blast_r;
		t.frags_r		= w.frags_r;
		t.live			= w.live;
		t.object_id		= w.object_id;
		t.ghost			= w.ghost;
		thr.pending.push_back	(t);
	}
	// The ghosts' samples of the tick and the name of the object the moved notice names (design
	// 2026-11-27-tas-physics-prediction, 6.1, 6.3): the latch keeps it apart from the tick's first named notice.
	for (u32 k = 0; k < world.ghost_count && k < c_tas_ghosts_max; ++k)
		thr.pending_ghosts.push_back	(world.ghosts[k]);
	if ((world.notices & (eNoticeObjectMoved | eNoticeSettlingContact | eNoticeNotPredicted | eNoticeUiDoubleClick | eNoticeUiDoubleClickRealTime | eNoticeScriptZone | eNoticeZoneStrike
		| (u32)eNoticeBlast | (u32)eNoticeBlastHit)) && world.moved_name[0])
		thr.pending_moved.assign	(world.moved_name, strnlen(world.moved_name, sizeof(world.moved_name)));
	if (world.stop_reason[0])
		m_tick_stop.assign	(world.stop_reason, strnlen(world.stop_reason, sizeof(world.stop_reason)));
}

void CSession::CommitThrows(u32 index)
{
	SSessionThrows& thr	= Thr();
	for (size_t k = 0; k < thr.pending.size(); ++k)
	{
		SThrow t		= thr.pending[k];
		t.index			= index;
		// The path's throws stay sorted by index; a throw of the same sample goes after the ones already there.
		size_t at		= thr.path.size();
		while (at > 0 && thr.path[at - 1].index > index)
			--at;
		thr.path.insert	(thr.path.begin() + at, t);
		thr.tracks.insert	(thr.tracks.begin() + at, STrack());
		thr.track_stamps.insert	(thr.track_stamps.begin() + at, ++thr.stamp_next);
	}
	if (!thr.pending.empty())
		++thr.revision;
	AppendTrackPoints	(index, false);
	if (!thr.pending_moved.empty())
		thr.moved_names[index]	= thr.pending_moved;
	if (!m_tick_stop.empty() && (m_stop_index == u32(-1) || index < m_stop_index))
	{
		m_stop_index	= index;
		m_stop_reason	= m_tick_stop;
	}
	DiscardThrows		();
}

// The tracks of the path's records at sample index (design 2026-11-27-tas-physics-prediction, 6.1): each pending ghost
// sample goes to the record that ghost flies (its serial counts per freeze, so the latest record with it whose track has
// not ended), and each throw of a live part whose object is not gone yet gets the object's position (active while it
// exists, ended when it is gone; contact and sleep are not known of it). Point k of a track is the sample
// record.index + k. With missing_only (a sample compared equal) the recorded tracks stay: only a point the track lacks
// at its end is added.
void CSession::AppendTrackPoints(u32 index, bool missing_only)
{
	SSessionThrows& thr	= Thr();
	bool changed		= false;
	auto ended			= [](const STrack& tr) { return !tr.points.empty() && (tr.points.back().flags & kTrackEnded) != 0; };
	auto put			= [&](size_t r, const STrackPoint& p)
	{
		STrack& tr		= thr.tracks[r];
		const u32 k		= index - thr.path[r].index;
		if (missing_only && tr.points.size() != k)
			return;
		if (tr.points.size() > k)
			tr.points.resize	(k);
		// A sample that latched nothing for it (never expected) repeats the point before, without its contact.
		while (tr.points.size() < k)
		{
			STrackPoint		fill;
			if (tr.points.empty())
			{
				fill.pos.x	= thr.path[r].pos[0]; fill.pos.y = thr.path[r].pos[1]; fill.pos.z = thr.path[r].pos[2];
				fill.flags	= 0;
			}
			else
			{
				fill		= tr.points.back();
				fill.flags	&= ~(unsigned)kTrackContact;
			}
			tr.points.push_back	(fill);
		}
		tr.points.push_back	(p);
		thr.track_stamps[r]	= ++thr.stamp_next;
		changed			= true;
	};
	for (size_t g = 0; g < thr.pending_ghosts.size(); ++g)
	{
		const STasEdGhostSample& gs	= thr.pending_ghosts[g];
		if (!gs.ghost)
			continue;
		size_t r		= thr.path.size();
		while (r > 0 && (thr.path[r - 1].ghost != gs.ghost || thr.path[r - 1].index > index || ended(thr.tracks[r - 1])))
			--r;
		if (!r)
			continue;
		STrackPoint		p;
		p.pos.x			= gs.pos[0]; p.pos.y = gs.pos[1]; p.pos.z = gs.pos[2];
		p.flags			= gs.flags;
		put				(r - 1, p);
	}
	const u32 tick_ms	= TASLockstepTickMs() ? TASLockstepTickMs() : 10;
	for (size_t r = 0; r < thr.path.size(); ++r)
	{
		const SThrow& t	= thr.path[r];
		if (!t.live || t.object_id == 0xffff || t.index > index || ended(thr.tracks[r]))
			continue;
		STrackPoint		p;
		float pos[3];
		// At most 30 s, as the live flight track (design 2026-11-27-tas-fire-zoom-prediction, 5.6).
		if ((index - t.index) * tick_ms <= 30000 && TasEdWorldObjectPos(t.object_id, pos))
		{
			p.pos.x		= pos[0]; p.pos.y = pos[1]; p.pos.z = pos[2];
			p.flags		= kTrackActive;
		}
		else
		{
			// Gone: the track ends where the object was last seen, as an active point (R16), so the flight ends there,
			// not at the release point; with no point yet it ends at the start.
			const STrack& tr	= thr.tracks[r];
			if (tr.points.empty())
			{
				p.pos.x	= t.pos[0]; p.pos.y = t.pos[1]; p.pos.z = t.pos[2];
				p.flags	= kTrackEnded;
			}
			else
			{
				p.pos	= tr.points.back().pos;
				p.flags	= (tr.points.back().flags & kTrackActive) | kTrackEnded;
			}
		}
		put				(r, p);
	}
	if (changed)
		++thr.revision;
}

void CSession::KeepRecordedThrows(u32 index)
{
	// The recorded throws of this sample stay; a re-run whose throws differ from them says so (the sample itself
	// compared equal, so the difference lies in the throw's own values).
	SSessionThrows& thr	= Thr();
	size_t first		= 0;
	while (first < thr.path.size() && thr.path[first].index < index)
		++first;
	size_t end			= first;
	while (end < thr.path.size() && thr.path[end].index == index)
		++end;
	// A live record's object_id is the server's id of one boot: a re-run by reload gives the same throw another id. It
	// is no part of the comparison, and an equal record takes the run's id, so that its track follows the object of
	// this world (D1).
	bool same			= end - first == thr.pending.size();
	for (size_t k = 0; same && k < thr.pending.size(); ++k)
	{
		SThrow t		= thr.pending[k];
		SThrow r		= thr.path[first + k];
		t.index			= index;
		t.object_id		= r.object_id;
		same			= 0 == memcmp(&t, &r, sizeof(t));
	}
	if (same)
		for (size_t k = 0; k < thr.pending.size(); ++k)
			thr.path[first + k].object_id	= thr.pending[k].object_id;
	if (!same)
	{
		Msg				("%s re-run throw differs at tick %u: recorded=%u run=%u (the recorded throws stay)", c_log_prefix, index, (u32)(end - first), (u32)thr.pending.size());
		FlushLog		();
	}
	// The recorded tracks stay too (design 2026-11-27-tas-physics-prediction, 6.1); a point one lacks at its end is
	// added, and so is a moved object's name the recorded sample lacks.
	AppendTrackPoints	(index, true);
	if (!thr.pending_moved.empty() && thr.moved_names.find(index) == thr.moved_names.end())
		thr.moved_names[index]	= thr.pending_moved;
	// A stop the recorded sample did not ask for is this run's all the same: the world the run goes on in has used
	// up the last grenade of its section.
	if (!m_tick_stop.empty() && (m_stop_index == u32(-1) || index < m_stop_index))
	{
		m_stop_index	= index;
		m_stop_reason	= m_tick_stop;
	}
	DiscardThrows		();
}

void CSession::DiscardThrows()
{
	SSessionThrows& thr	= Thr();
	thr.pending.clear	();
	thr.pending_ghosts.clear	();
	thr.pending_moved.clear	();
	m_tick_stop.clear	();
}

void CSession::ClearThrows()
{
	SSessionThrows& thr	= Thr();
	thr.path.clear		();
	thr.tracks.clear	();
	thr.track_stamps.clear	();
	thr.moved_names.clear	();
	++thr.revision;
	m_stop_index		= u32(-1);
	m_stop_reason.clear	();
	DiscardThrows		();
}

void CSession::TruncateThrows(u32 index)
{
	SSessionThrows& thr	= Thr();
	if (!thr.path.empty() && thr.path.back().index >= index)
	{
		while (!thr.path.empty() && thr.path.back().index >= index)
		{
			thr.path.pop_back	();
			thr.tracks.pop_back	();
			thr.track_stamps.pop_back	();
		}
		++thr.revision;
	}
	// The points of the samples from index on leave the tracks that stay (design 2026-11-27-tas-physics-prediction, 6.1).
	for (size_t r = 0; r < thr.path.size(); ++r)
	{
		const u32 keep	= index - thr.path[r].index;
		if (thr.tracks[r].points.size() > keep)
		{
			thr.tracks[r].points.resize	(keep);
			thr.track_stamps[r]	= ++thr.stamp_next;
			++thr.revision;
		}
	}
	thr.moved_names.erase	(thr.moved_names.lower_bound(index), thr.moved_names.end());
	if (m_stop_index != u32(-1) && m_stop_index >= index)
	{
		m_stop_index	= u32(-1);
		m_stop_reason.clear	();
	}
}

// A live run that is only compared (Verify): its throws are not the path's. Each joins the live run's at the live
// sample that takes it, and the live flight track of design 5.6 takes every tracked object's position at this
// sample, until the object is gone or 30 s of flight have passed. A live world asks for no stop.
// A grenade's track with tas_editor_predict_grenades 1 (design 2026-12-08-tas-grenade-prediction, N4): the sample that
// finds the object gone inside the 30 s (TasEdWorldObjectPos is false from the frame its explosive explodes) takes the
// last position once more, so the live flight ends on the explosion's sample as the predicted one does (its Ended
// sample), not one sample before it. A bolt, the 30 s limit and the switch 0 end the track as before.
void CSession::TakeLiveThrows(u32 index)
{
	SSessionThrows& thr	= Thr();
	for (size_t k = 0; k < thr.pending.size(); ++k)
	{
		SLiveThrow		lt;
		lt.t			= thr.pending[k];
		lt.t.index		= index;
		lt.tracking		= lt.t.object_id != 0xffff;
		thr.live.push_back	(lt);
	}
	DiscardThrows		();
	const u32 tick_ms	= TASLockstepTickMs() ? TASLockstepTickMs() : 10;
	for (size_t k = 0; k < thr.live.size(); ++k)
	{
		SLiveThrow& lt	= thr.live[k];
		if (!lt.tracking)
			continue;
		float pos[3];
		if (index < lt.t.index || (index - lt.t.index) * tick_ms > 30000)
		{
			lt.tracking	= false;
			continue;
		}
		if (!TasEdWorldObjectPos(lt.t.object_id, pos))
		{
			if (g_tas_editor_predict_grenades && lt.t.kind == eTasEdThrowGrenade && !lt.track.empty())
				lt.track.push_back	(lt.track.back());
			lt.tracking	= false;
			continue;
		}
		const SVec p	= { pos[0], pos[1], pos[2] };
		lt.track.push_back	(p);
	}
}

void CSession::ClearLiveThrows()			{ Thr().live.clear(); }
void CSession::KeepLiveThrowsCopy()			{ Thr().live_copy = Thr().live; }
void CSession::PutBackLiveThrowsCopy()		{ Thr().live = Thr().live_copy; }

// The one finish of the predicted path: what the statistics show and what StoreVerification writes.
int CSessionModel::FinishTick() const
{
	return Session().FinishTick();
}

// Past the horizon (plan 3 Task 9, TasEdAdvance.cpp). An advance is a run from a reload like a reset:
// dropped during a live run, as the transport is.
void CSessionModel::Advance(int node, unsigned tick)
{
	if (!LiveRunning())
		Session().RequestAdvance(node, tick == UINT_MAX ? u32(-1) : (u32)tick);
}
unsigned CSessionModel::WorldEpochTick() const		{ return Session().WorldEpochTick(); }
void CSessionModel::SetLivePrediction(bool on)		{ Session().SetLivePrediction(on); }
bool CSessionModel::LivePrediction() const			{ return Session().LivePrediction(); }

}
