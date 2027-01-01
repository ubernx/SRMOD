#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include <io.h>
#include "TasEdSession.h"
#include "TasEdSessionModel.h"
#include "TasEdProjects.h"
#include "core/TasEdStats.h"
#include "core/TasEdPathCache.h"

// The save of an editing session's document (spec 8.3, 9.5, X4, E6). The bytes of WriteScript go to
// the script's own file when it lies under the application-data root, otherwise (the game's config
// folder, which is never written) to the same key under that root, where the file overrides the original; always through a temporary file and a rename. The
// library is refreshed, the file as written is compiled and compared with the program the session
// simulates, and a verification follows when the preference tas_editor_verify_on_save asks for it.

namespace tased {

void SessionStartRecheck();				// TasEdSessionModel.cpp: the start-mismatch warning is decided again

namespace {
	const char* const	c_log_prefix	= "[tas_editor]";

	// Creates the folders of a file's path that do not exist yet.
	void make_folders(const std::string& file_path)
	{
		for (size_t i = 3; i < file_path.size(); ++i)
		{
			if (file_path[i] != '\\')
				continue;
			const std::string folder	= file_path.substr(0, i);
			if (GetFileAttributesA(folder.c_str()) == INVALID_FILE_ATTRIBUTES)
				CreateDirectoryA	(folder.c_str(), NULL);
		}
	}

	// The export folder, $app_data_root$\tas_exports\ (with its trailing backslash).
	std::string export_folder()
	{
		string_path		folder;
		FS.update_path	(folder, "$app_data_root$", "tas_exports");
		return std::string(folder) + "\\";
	}

	std::string file_name_of(const std::string& path)
	{
		const size_t slash	= path.find_last_of('\\');
		return slash == std::string::npos ? path : path.substr(slash + 1);
	}
}

bool ReadFileBytes(LPCSTR path, std::string& out)
{
	out.clear();
	FILE* f			= fopen(path, "rb");
	if (!f)
		return false;
	char			buffer[4096];
	size_t			got;
	while ((got = fread(buffer, 1, sizeof(buffer), f)) > 0)
		out.append	(buffer, got);
	fclose			(f);
	return true;
}

std::string ScriptFileName(LPCSTR path)
{
	LPCSTR slash		= strrchr(path, '\\');
	std::string name	= slash ? slash + 1 : path;
	for (size_t i = 0; i < name.size(); ++i)
		name[i]			= (char)tolower((unsigned char)name[i]);
	return name;
}

std::string ScriptBaseName(LPCSTR path)
{
	const std::string name	= ScriptFileName(path);
	return name.substr(0, name.find_last_of('.'));
}

// Writes the bytes to "<path>.tmp" and renames that file onto the path: the file is either the old
// one or the new one, never a part. Missing folders are created.
bool WriteFileReplacing(LPCSTR path, const std::string& bytes, std::string& out_error)
{
	const std::string target	= path;
	const std::string temporary	= target + ".tmp";
	make_folders				(target);
	FILE* f						= fopen(temporary.c_str(), "wb");
	if (!f)
	{
		out_error				= "cannot write " + temporary;
		return false;
	}
	const bool written			= bytes.empty() || fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
	// The bytes reach the disk before the rename: a power loss never leaves an empty file under the name.
	const bool flushed			= fflush(f) == 0 && _commit(_fileno(f)) == 0;
	const bool closed			= fclose(f) == 0;
	if (!written || !flushed || !closed)
	{
		DeleteFileA				(temporary.c_str());
		out_error				= "cannot write " + temporary;
		return false;
	}
	if (!MoveFileExA(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		DeleteFileA				(temporary.c_str());
		out_error				= "cannot replace " + target;
		return false;
	}
	return true;
}

bool CSession::SaveDocument(string256& out_error)
{
	out_error[0]				= 0;
	std::string					error;
	if (SessionModelImpl().SaveNow(g_tas_editor_verify_on_save != 0, error))
		return true;
	strncpy_s					(out_error, sizeof(out_error), error.c_str(), _TRUNCATE);
	return false;
}

// The file a save writes: the script's own file under the application-data root when it can be
// written, else (a script of the game's config folder) its key under that root: an override.
std::string CSessionModel::SaveTarget(std::string* out_error) const
{
	const CSession& s			= Session();
	const int index				= TASEdFindScript(s.Info().script_key);
	STASEdScriptInfo			info;
	if (index < 0 || !TASEdScriptInfo((u32)index, info))
	{
		if (out_error)			*out_error = std::string("script '") + s.Info().script_key + "' is not in the library";
		return std::string();
	}
	// The same rule as the project operations (ProjectWriteTarget): the editor never writes into the
	// game's config folder; a script there is saved as its override.
	std::string target;
	if (!ProjectWriteTarget(info, target, out_error))
		return std::string();
	return target;
}

bool CSessionModel::ExportLookup(const std::string& name, SExportView& out) const
{
	out					= SExportView();
	out.folder			= export_folder();
	if (!ExportFileName(name, out.file, out.error))
		return false;
	out.path			= out.folder + out.file;
	const DWORD				attributes	= GetFileAttributesA(out.path.c_str());
	out.exists			= attributes != INVALID_FILE_ATTRIBUTES;
	if (out.exists && (attributes & FILE_ATTRIBUTE_DIRECTORY))
	{
		out.error		= out.file + " is a folder in " + out.folder;
		return false;
	}
	return true;
}

bool CSessionModel::Export(const std::string& name, bool overwrite, std::string* out_error)
{
	std::string				error;
	SExportView				view;
	if (!SessionActive())
		error			= "no session";
	else if (!ExportLookup(name, view))
		error			= view.error;
	else if (view.exists && !overwrite)
		error			= view.file + " exists already in " + view.folder;
	else if (WriteFileReplacing(view.path.c_str(), ExportScriptText(m_doc, WriteScript(m_doc) == m_saved_bytes, Session().Info().save_name), error))
	{
		Msg				("%s exported %s%s", c_log_prefix, view.path.c_str(), view.exists ? " over the file that was there" : "");
		FlushLog		();
		return true;
	}
	if (out_error)
		*out_error		= error;
	return false;
}

bool CSessionModel::SaveNow(bool verify, std::string& out_error)
{
	CSession& s					= Session();
	if (!SessionActive())
	{
		out_error				= "no session";
		return false;
	}
	if (m_doc.read_only)
	{
		out_error				= "the document is read-only: " + m_doc.read_only_reason;
		return false;
	}
	// The target first: a refused save leaves the document as it is.
	const std::string target	= SaveTarget(&out_error);
	if (target.empty())
		return false;
	// The file as it is now. A change made to it outside the editor since the session read or wrote it
	// is never written over without the user being told: the save is refused, and the way on is
	// tas_editor_save over (the menu's "Save over the outside change"), which first keeps the outside
	// text as a found copy, as the recovery copies are kept, so that nothing is lost.
	std::string					kept;
	if (GetFileAttributesA(target.c_str()) != INVALID_FILE_ATTRIBUTES)
	{
		std::string				on_disk;
		if (!ReadFileBytes(target.c_str(), on_disk))
		{
			out_error			= "cannot read " + target + " to compare it with the text the session read";
			return false;
		}
		if (on_disk != m_saved_bytes)
		{
			if (!m_save_over)
			{
				m_outside_changed	= true;
				out_error		= "the file was changed outside the editor since it was read: tas_editor_save over (the menu's Save over the outside change) writes over it and keeps the outside text as a found copy";
				return false;
			}
			kept				= KeepFoundCopy(on_disk);
			if (kept.empty())
			{
				out_error		= "the outside text of " + target + " cannot be kept as a found copy (no found name is free or it cannot be written): nothing was saved";
				return false;
			}
			Msg					("%s outside text kept as %s", c_log_prefix, kept.c_str());
			FlushLog			();
		}
	}
	// The attached save goes into the file when it is missing (spec 9.5), before the verification keys.
	if (m_doc.header.save_name.empty() && s.Info().save_name[0])
		ChangeQuietly			(MakeEdit(eEditSetHeader, 3, 0, 0, 0.f, s.Info().save_name));
	// The stored verification belongs to the saved text or is emptied (spec X4).
	SaveVerificationKeys		();
	// The start world of the prediction (plan 2026-12-03-tas-loot-live-vs-true, W1): after the verified_ keys, which compare
	// the start_env the file held before this save.
	SaveStartWorldKeys			();
	// The start hash of this open goes into [editor] (spec 13, X15) only by a save that changes the file
	// anyway (edits, the added save_name, the verification keys): a save without a change leaves the
	// file's bytes alone.
	if (WriteScript(m_doc) != m_saved_bytes && StartHash() != kStartHashUnknown)
	{
		string32				value;
		sprintf_s				(value, sizeof(value), "%08X", StartHash());
		if (_stricmp(editor_value(m_doc, "start_hash").c_str(), value))
			ChangeQuietly		(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, std::string("start_hash=") + value));
	}
	const std::string bytes		= WriteScript(m_doc);
	if (!WriteFileReplacing(target.c_str(), bytes, out_error))
		return false;
	m_saved_bytes				= bytes;
	m_outside_changed			= false;
	NoteVerifiedScript			();		// the keys SaveVerificationKeys kept or wrote belong to this text
	m_dirty_revision			= u32(-1);
	TASEdRefreshLibrary			();
	// The session's recovery copy belongs to the unsaved state (a found copy stays until the user
	// takes or discards it). After the refresh: at the first save of a config-folder script the library
	// lists the override only now, and before it the save's target is refused (ProjectWriteTarget).
	RemoveRecovery				();
	// The outside text a save over kept is offered as the found copies are (tas_editor_recover loads it).
	if (!kept.empty())
	{
		PushToast				("Saved over the outside change: the outside text is kept as " + file_name_of(kept), 2);
		OfferRecovery			();
	}
	SessionStartRecheck			();
	const int index				= TASEdFindScript(s.Info().script_key);
	STASEdScriptInfo			info;
	if (index >= 0 && TASEdScriptInfo((u32)index, info) && _stricmp(info.path, s.Info().script_path))
		s.SetScriptPath			(info.path);

	// E6: the file as written compiles to the program the session simulates. While edits of this
	// frame wait for their flush, that is the document's text; else the text of the session's next run
	// (a requested text that waits, which may also come from tas_editor_load_text, or the current one).
	std::string					written;
	const std::string name		= file_name_of(target);
	const std::string simulated	= m_text_pending ? WriteScript(m_doc) : s.NextText();
	const TASProgramId saved	= ReadFileBytes(target.c_str(), written) ? TASEdCompileText(written.data(), (u32)written.size(), name.c_str()) : 0;
	const TASProgramId program	= TASEdCompileText(simulated.data(), (u32)simulated.size(), name.c_str());
	const int cell				= (saved && program) ? TASEdFirstDifferentCell(saved, program) : 0;
	if (saved)					TASEdReleaseProgram(saved);
	if (program)				TASEdReleaseProgram(program);
	if (cell != -1)
	{
		string256				reason;
		if (!saved)
			strcpy_s			(reason, sizeof(reason), "the saved text does not compile");
		else if (!program)
			strcpy_s			(reason, sizeof(reason), "the simulated text does not compile");
		else
			sprintf_s			(reason, sizeof(reason), "saved text compiles differently at cell %d", cell);
		// The caller reports the error (the console prints it once).
		s.MarkStale				(reason);
		out_error				= reason;
		return false;
	}
	Msg							("%s saved %s", c_log_prefix, target.c_str());
	FlushLog					();
	m_cache_due					= true;
	m_projects_valid			= false;
	if (!verify)
	{
		// The second save after a verification has its own toast. Without verify on save the toast reads
		// the verdict the file now holds: SaveVerificationKeys kept or wrote the keys of a verified path.
		if (!g_tas_editor_verify_on_save)
		{
			if (editor_value(m_doc, "verified_hash").empty())
				PushToast		("Saved, not verified", 2);
			else
				PushToast		("Saved, verified", 1);
		}
		return true;
	}
	m_verify_wait				= true;
	m_verify_live_runs			= s.LiveRuns();
	m_verify_live_refusals		= s.LiveRefusals();
	StartVerification			();				// at the pace tas_editor_verify_pace names
	return true;
}

// The path cache of a script (spec 13): "<script file>.path" for a script under the application-data
// root; for one in the config folder, which is never written, the same name under the
// application-data root by its key (the file the override of that script has).
std::string CSessionModel::CacheFile(LPCSTR script_key) const
{
	const int index				= TASEdFindScript(script_key);
	STASEdScriptInfo			info;
	if (index < 0 || !TASEdScriptInfo((u32)index, info))
		return std::string();
	if (info.root == 1)
		return std::string(info.path) + ".path";
	std::string file			= TASEdScriptRoot(1);    // creates nothing; WriteCache makes the folder
	file						+= info.key;
	file						+= ".ltx.path";
	return file;
}

// Writes the path of the session's text with the hash of that text's events and the start hash. The
// caller checks PathSettled. Only for the text that is in the file, as far as the replayer runs it: the
// event text of the session's text and of the saved bytes hash alike (the test CompareLoad makes; the
// rest of the file, [editor] for one, may differ). A path of unsaved edits of the program is never
// stored (it could only be refused later), and an equal write of this open is skipped.
bool CSessionModel::WriteCache()
{
	const CSession& s			= Session();
	const std::string file		= CacheFile(s.Info().script_key);
	if (file.empty())
	{
		Msg						("%s path cache not written: %s is not in the library", c_log_prefix, s.Info().script_key);
		FlushLog				();
		return false;
	}
	tasg::SParsedFile			parsed, saved;
	tasg::ParseScriptText		(s.Text(), ScriptBaseName(s.Info().script_path), parsed);
	tasg::ParseScriptText		(m_saved_bytes, ScriptBaseName(s.Info().script_path), saved);
	const unsigned script_hash	= ScriptHash(parsed.event_source);
	if (script_hash != ScriptHash(saved.event_source))
	{
		Msg						("%s path cache not written: the text is not the saved one", c_log_prefix);
		FlushLog				();
		return false;
	}
	const unsigned path_hash	= s.Path().Hash();
	if (m_cache_written && m_cache_script_hash == script_hash && m_cache_path_hash == path_hash)
		return true;
	SInfoView					view;
	Info						(view);
	make_folders				(file);
	if (!WritePathCache(file, script_hash, StartHash(), view.tick_seconds, s.Path(), s.FinishTick()))
	{
		Msg						("%s error: cannot write the path cache %s", c_log_prefix, file.c_str());
		FlushLog				();
		return false;
	}
	m_cache_written				= true;
	m_cache_script_hash			= script_hash;
	m_cache_path_hash			= path_hash;
	Msg							("%s path cache written %s ticks=%u script_hash=%08X start_hash=%08X", c_log_prefix, file.c_str(),
								 (u32)s.Path().Size(), script_hash, StartHash());
	FlushLog					();
	return true;
}

}
