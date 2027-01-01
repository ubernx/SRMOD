#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include <string>
#include <vector>
#include "TasEdProjects.h"
#include "TasEdJobs.h"
#include "../../TASEditorHost.h"
#include "../../TASLockstep.h"
#include "../../TASReplayer.h"
#include "core/TasEdDocument.h"
#include "core/TasEdScriptText.h"
#include "core/TasEdStartWorld.h"

namespace tased {

bool ProjectReadFile(LPCSTR path, std::string& out)
{
	out.clear							();
	FILE* f								= fopen(path, "rb");
	if (!f)
		return false;
	char								buffer[4096];
	size_t								got;
	while ((got = fread(buffer, 1, sizeof(buffer), f)) > 0)
		out.append						(buffer, got);
	fclose								(f);
	return true;
}

namespace {
	const float		c_fix_half_extent	= 0.1f;		// the fixed start zone is a box of 0.2 m around the save's position

	// The whole file is written under a temporary name next to it and moved over the old one, then
	// read back.
	bool write_file(LPCSTR path, const std::string& text)
	{
		string_path						temporary;
		_snprintf_s				(temporary, sizeof(temporary), _TRUNCATE, "%s.tas_editor_tmp", path);
		FILE* f							= fopen(temporary, "wb");
		if (!f)
			return false;
		const size_t written			= text.empty() ? 0 : fwrite(text.data(), 1, text.size(), f);
		const bool closed				= fclose(f) == 0;
		if (written != text.size() || !closed || !MoveFileExA(temporary, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			DeleteFileA					(temporary);
			return false;
		}
		std::string						back;
		return ProjectReadFile(path, back) && back == text;
	}

	bool find_script(LPCSTR script_key, STASEdScriptInfo& out, string256& out_error)
	{
		const int index					= TASEdFindScript(script_key ? script_key : "");
		if (index < 0 || !TASEdScriptInfo(u32(index), out))
		{
			_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "script '%s' not found", script_key ? script_key : "");
			return false;
		}
		return true;
	}

	LPCSTR base_name(LPCSTR path)
	{
		LPCSTR slash					= strrchr(path, '\\');
		return slash ? slash + 1 : path;
	}

	// One script of one operation: the file that is written for it and the text the file has now (the
	// bytes it is put back to when a later file of the operation fails).
	struct SStaged {
		std::string						path;
		std::string						text;
		std::string						old_text;
		bool							existed;
	};

	void make_folders(const std::string& file_path)
	{
		for (size_t i = 3; i < file_path.size(); ++i)
		{
			if (file_path[i] != '\\')
				continue;
			const std::string folder		= file_path.substr(0, i);
			if (GetFileAttributesA(folder.c_str()) == INVALID_FILE_ATTRIBUTES)
				CreateDirectoryA			(folder.c_str(), NULL);
		}
	}

	// Reads the script into a document that can be changed and written back. A script of the game's
	// config folder is read from its own file and written as its override (ProjectWriteTarget).
	bool open_document(const STASEdScriptInfo& info, SDocument& doc, std::string& out_target, string256& out_error)
	{
		if (g_tas_editor_session)
		{
			strcpy_s					(out_error, sizeof(out_error), "a project cannot be changed while an editing session is open");
			return false;
		}
		std::string						why;
		if (!ProjectWriteTarget(info, out_target, &why))
		{
			strncpy_s					(out_error, sizeof(out_error), why.c_str(), _TRUNCATE);
			return false;
		}
		std::string						text;
		if (!ProjectReadFile(info.path, text))
		{
			_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "script '%s' cannot be read", info.key);
			return false;
		}
		if (!ParseScript(text, base_name(info.path), doc) || doc.read_only)
		{
			_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "script '%s' cannot be changed by the editor: %s", info.key, doc.read_only_reason.c_str());
			return false;
		}
		return true;
	}

	bool set_header(const STASEdScriptInfo& info, SDocument& doc, int key, const std::string& value, string256& out_error)
	{
		std::string						error;
		if (!ApplyEdit(doc, MakeEdit(eEditSetHeader, key, 0, 0, 0.f, value), &error))
		{
			_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "script '%s' cannot be changed: %s", info.key, error.c_str());
			return false;
		}
		return true;
	}

	// The keys of a stored verification (CSessionModel::StoreVerification). A save replaced under a
	// script leaves none of them behind: they would name another save. The start world keys
	// (core/TasEdStartWorld.h: start_world, start_obj_<i>, start_actor, start_env) go with them.
	const char* const	c_verification_keys[]	= { "verified_hash", "verified_ticks", "verified_finish", "verified_env", "verified_pace", "verified_script", "verified_save" };

	// Empties every key of the stored verification that has a value; out_changed is set when one had.
	// out_reset, when given, gets the name of every key emptied.
	bool clear_verification(const STASEdScriptInfo& info, SDocument& doc, bool& out_changed, string256& out_error, std::vector<std::string>* out_reset = 0)
	{
		for (size_t k = 0; k < sizeof(c_verification_keys) / sizeof(c_verification_keys[0]); ++k)
			for (size_t i = 0; i < doc.editor.size(); ++i)
			{
				if (_stricmp(doc.editor[i].first.c_str(), c_verification_keys[k]) || doc.editor[i].second.empty())
					continue;
				std::string				error;
				if (!ApplyEdit(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, std::string(c_verification_keys[k]) + "="), &error))
				{
					_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "script '%s' cannot be changed: %s", info.key, error.c_str());
					return false;
				}
				out_changed				= true;
				if (out_reset)
					out_reset->push_back(c_verification_keys[k]);
				break;
			}
		std::vector<std::string>		start;
		for (size_t i = 0; i < doc.editor.size(); ++i)
			if (tased::IsStartWorldKey(doc.editor[i].first) && !doc.editor[i].second.empty())
				start.push_back			(doc.editor[i].first);
		for (size_t k = 0; k < start.size(); ++k)
		{
			std::string					error;
			if (!ApplyEdit(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, start[k] + "="), &error))
			{
				_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "script '%s' cannot be changed: %s", info.key, error.c_str());
				return false;
			}
			out_changed					= true;
			if (out_reset)
				out_reset->push_back	(start[k]);
		}
		return true;
	}

	void stage(xr_vector<SStaged>& out, const std::string& target, const SDocument& doc)
	{
		SStaged							s;
		s.path							= target;
		s.text							= WriteScript(doc);
		s.existed						= ProjectReadFile(target.c_str(), s.old_text);
		out.push_back					(s);
	}

	// Writes every staged file or none: first each one's text under a temporary name (a failure there
	// removes the temporary files and leaves every script as it was), then the renames and a read back;
	// a failure in that part puts the files already replaced back to the text they had.
	bool commit_files(const xr_vector<SStaged>& files, string256& out_error)
	{
		xr_vector<std::string>			temporaries(files.size());
		bool							ok = true;
		u32								failed = 0;
		for (u32 i = 0; i < files.size() && ok; ++i)
		{
			make_folders				(files[i].path);
			temporaries[i]				= files[i].path + ".tas_editor_tmp";
			FILE* f						= fopen(temporaries[i].c_str(), "wb");
			ok							= f != NULL;
			if (f)
			{
				const size_t written	= files[i].text.empty() ? 0 : fwrite(files[i].text.data(), 1, files[i].text.size(), f);
				const bool closed		= fclose(f) == 0;
				ok						= written == files[i].text.size() && closed;
			}
			if (!ok)
				failed					= i;
		}
		if (!ok)
		{
			for (u32 i = 0; i < files.size(); ++i)
				if (!temporaries[i].empty())
					DeleteFileA			(temporaries[i].c_str());
			_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "cannot write %s", files[failed].path.c_str());
			return false;
		}
		u32								done = 0;
		for (; done < files.size(); ++done)
			if (!MoveFileExA(temporaries[done].c_str(), files[done].path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
			{
				ok						= false;
				failed					= done;
				break;
			}
		u32								replaced = done;
		if (ok)
			for (u32 i = 0; i < files.size() && ok; ++i)
			{
				std::string				back;
				ok						= ProjectReadFile(files[i].path.c_str(), back) && back == files[i].text;
				if (!ok)
					failed				= i;
			}
		if (ok)
			return true;
		for (u32 i = done; i < files.size(); ++i)
			DeleteFileA					(temporaries[i].c_str());
		std::string						not_restored;
		for (u32 i = 0; i < replaced; ++i)
		{
			const bool restored			= files[i].existed ? write_file(files[i].path.c_str(), files[i].old_text) : !!DeleteFileA(files[i].path.c_str());
			if (!restored && not_restored.empty())
				not_restored			= files[i].path;
		}
		// The file that could not be put back matters most: it comes first, and both are logged in full.
		if (not_restored.empty())
			_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "cannot replace %s", files[failed].path.c_str());
		else
		{
			Msg							("[tas_editor] not put back: %s, after a failed replace of %s", not_restored.c_str(), files[failed].path.c_str());
			_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "%s could not be put back after a failed replace of %s", not_restored.c_str(), files[failed].path.c_str());
		}
		return false;
	}

	// Where the script starts: the actor of its save when the save can be read, else the centre of its start zone.
	bool start_point(const SProject& project, float out[3])
	{
		if (project.save.valid)
		{
			out[0] = project.save.position.x; out[1] = project.save.position.y; out[2] = project.save.position.z;
			return true;
		}
		if (project.script.has_start_zone)
		{
			out[0] = project.script.start_zone.center.x; out[1] = project.script.start_zone.center.y; out[2] = project.script.start_zone.center.z;
			return true;
		}
		return false;
	}

	// Another active level script of the same level that the autostart would pick from this start.
	bool also_starts(const SProject& project, const SProject& other, const float start[3])
	{
		return &project != &other && other.active && other.script.type == tasg::eScriptLevel && other.script.has_start_zone
			&& !xr_strcmp(other.script.level_key, project.script.level_key) && TASEdZoneContains(other.script.start_zone, start);
	}

	// Every file of the two script roots that can name a save (save_name lives in [script_stats]): the
	// collected scripts, the files the library rejected (they have [script_stats] too), and the file of
	// the game's config folder that an override hides.
	void every_script_file(std::vector<std::string>& out)
	{
		out.clear						();
		for (u32 i = 0, count = TASEdScriptCount(); i < count; ++i)
		{
			STASEdScriptInfo			info;
			if (!TASEdScriptInfo(i, info))
				continue;
			out.push_back				(info.path);
			if (info.overrides)
				out.push_back			(std::string(TASEdScriptRoot(0)) + info.key + ".ltx");
		}
		for (u32 i = 0, count = TASEdRejectedCount(); i < count; ++i)
		{
			STASEdRejectedInfo			info;
			if (TASEdRejectedInfo(i, info))
				out.push_back			(info.path);
		}
	}

	// Another script file whose save_name is this save (names compared without case): any file
	// every_script_file lists, not only the collected scripts, so that a save a rejected file or a hidden
	// config file names is never taken for this script's alone.
	bool named_elsewhere(const STASEdScriptInfo& self, const std::string& save)
	{
		std::vector<std::string>		files;
		every_script_file				(files);
		for (size_t i = 0; i < files.size(); ++i)
		{
			std::string					text, name;
			if (!_stricmp(files[i].c_str(), self.path) || !ProjectReadFile(files[i].c_str(), text))
				continue;
			if (FindStatsValue(text, "save_name", name) && !_stricmp(name.c_str(), save.c_str()))
				return true;
		}
		return false;
	}

	void derive(SProject& p)
	{
		std::string						text;
		SDocument						doc;
		const bool readable				= ProjectReadFile(p.script.path, text);
		const bool parsed				= readable && ParseScript(text, base_name(p.script.path), doc) && !doc.read_only;
		int								finish_tick = -1, lockstep = 0;
		std::string						stored_save;
		if (readable)
		{
			std::vector<SNode>			nodes;
			BuildNodes					(doc, nodes);
			p.node_count				= parsed ? u32(nodes.size()) : 0;
			// The stored verification (spec X4): verified_finish is the finish tick, verified_env starts with
			// the tick length in steps; the finish time is shown only with a stored hash. It holds only for
			// the save it was verified from (verified_save, compared with the save's bytes below).
			for (size_t i = 0; i < doc.editor.size(); ++i)
			{
				if (doc.editor[i].first == "verified_hash" && !doc.editor[i].second.empty())
					p.has_stored_verify	= true;
				else if (doc.editor[i].first == "verified_save")
					stored_save			= doc.editor[i].second;
				else if (doc.editor[i].first == "verified_finish" && !doc.editor[i].second.empty())
					finish_tick			= atoi(doc.editor[i].second.c_str());
				else if (doc.editor[i].first == "verified_env")
				{
					lockstep			= atoi(doc.editor[i].second.c_str());
					// The environment ends with " nolockstep" when the game outside replays without lockstep
					// (CSessionModel::Environment).
					const std::string& env	= doc.editor[i].second;
					const char* const suffix	= " nolockstep";
					const size_t length	= strlen(suffix);
					p.stored_lockstep_only	= env.size() >= length && env.compare(env.size() - length, length, suffix) == 0;
				}
			}
		}
		std::string						save;
		const bool has_save				= readable && FindStatsValue(text, "save_name", save) && !save.empty();
		if (has_save)
			SaveRead					(save.c_str(), p.save);
		if (p.has_stored_verify)
		{
			string16					hash;
			sprintf_s					(hash, sizeof(hash), "%08X", p.save.bytes_hash);
			p.has_stored_verify			= has_save && p.save.hashed && !_stricmp(stored_save.c_str(), hash);
		}
		if (p.has_stored_verify && finish_tick >= 0 && lockstep > 0)
			p.stored_finish_seconds		= float(finish_tick) * g_tas_lockstep_step_sec * float(lockstep);
		const bool level				= p.script.type == tasg::eScriptLevel;
		if (!readable)
		{
			p.status					= eProjReadOnlySyntax;
			_snprintf_s					(p.status_text, sizeof(p.status_text), _TRUNCATE, "view only: the file cannot be read");
		}
		else if (!has_save && !parsed)
		{
			// The editor cannot change it (Assign save would refuse it): it is view only, as spec 10.1 says.
			p.status					= eProjReadOnlySyntax;
			_snprintf_s					(p.status_text, sizeof(p.status_text), _TRUNCATE, "view only: %s", doc.read_only_reason.c_str());
		}
		else if (!has_save)
		{
			p.status					= eProjNoSave;
			_snprintf_s					(p.status_text, sizeof(p.status_text), _TRUNCATE, "script '%s' has no save_name", p.script.key);
		}
		else if (SaveNameIsRefused(save.c_str()))
		{
			p.status					= eProjSaveInvalid;
			SaveRefusedSentence			(save.c_str(), p.status_text);
		}
		else if (!SaveExists(save.c_str()))
		{
			p.status					= eProjSaveMissing;
			_snprintf_s					(p.status_text, sizeof(p.status_text), _TRUNCATE, "save '%s' not found", save.c_str());
		}
		else if (!p.save.valid)
		{
			p.status					= eProjSaveInvalid;
			_snprintf_s					(p.status_text, sizeof(p.status_text), _TRUNCATE, "save '%s' cannot be used: %s", save.c_str(), p.save.problem);
		}
		else if (level && tasg::NormalizeLevelKey(p.save.level_name) != std::string(p.script.level_key))
		{
			p.status					= eProjWrongLevel;
			_snprintf_s					(p.status_text, sizeof(p.status_text), _TRUNCATE, "save '%s' is on level '%s', the script is for '%s'", save.c_str(), p.save.level_name, p.script.level_name);
		}
		else if (!parsed)
		{
			p.status					= eProjReadOnlySyntax;
			_snprintf_s					(p.status_text, sizeof(p.status_text), _TRUNCATE, "view only: %s", doc.read_only_reason.c_str());
		}
		else
		{
			const float position[3]		= { p.save.position.x, p.save.position.y, p.save.position.z };
			if (level && p.script.has_start_zone && !TASEdZoneContains(p.script.start_zone, position))
			{
				p.status				= eProjStartMismatch;
				_snprintf_s				(p.status_text, sizeof(p.status_text), _TRUNCATE, "the actor in save '%s' stands outside start_zone", save.c_str());
			}
		}
		// An override is flagged when the file it hides is newer: the user changed that file by hand after
		// the editor saved, and the game still runs the override (spec 21.8, P10).
		if (p.script.overrides)
		{
			_snprintf_s					(p.hidden_path, sizeof(p.hidden_path), _TRUNCATE, "%s%s.ltx", TASEdScriptRoot(0), p.script.key);
			WIN32_FILE_ATTRIBUTE_DATA	mine, hidden;
			if (GetFileAttributesExA(p.script.path, GetFileExInfoStandard, &mine) && GetFileAttributesExA(p.hidden_path, GetFileExInfoStandard, &hidden)
				&& CompareFileTime(&mine.ftLastWriteTime, &hidden.ftLastWriteTime) < 0)
			{
				p.override_older		= true;
				if (!p.status_text[0])
					_snprintf_s			(p.status_text, sizeof(p.status_text), _TRUNCATE, "older than the file it hides: %s", p.hidden_path);
			}
		}
	}
}

void ProjectNamedSaves(std::vector<std::string>& out)
{
	out.clear							();
	std::vector<std::string>			files;
	every_script_file					(files);
	for (size_t i = 0; i < files.size(); ++i)
	{
		std::string						text, name;
		if (!ProjectReadFile(files[i].c_str(), text) || !FindStatsValue(text, "save_name", name) || name.empty())
			continue;
		for (size_t c = 0; c < name.size(); ++c)
			name[c]						= (char)tolower((unsigned char)name[c]);
		out.push_back					(name);
	}
}

bool ProjectWriteTarget(const STASEdScriptInfo& info, std::string& out_path, std::string* out_error)
{
	out_path.clear						();
	if (info.root == 1)
	{
		// A file of the editor's own folder (an override as well) is written in place.
		if (!info.writable)
		{
			if (out_error)
				*out_error				= std::string("script '") + info.key + "' is in a file that cannot be written: " + info.path;
			return false;
		}
		out_path						= info.path;
		return true;
	}
	// A script of the game's config folder is the user's file: the editor keeps its changes in the
	// file of the same key under its own root, which the replayer prefers (TASEdScriptRoot creates nothing).
	out_path							= TASEdScriptRoot(1);
	out_path							+= info.key;
	out_path							+= ".ltx";
	// Any file at that path is refused here: an override the library lists is a script of root 1, so a
	// file there now is one the library did not take (a broken override, or one that appeared since the
	// last refresh). Writing "the original plus the change" over it would lose the user's work in it.
	DWORD attributes					= GetFileAttributesA(out_path.c_str());
	if (attributes != INVALID_FILE_ATTRIBUTES)
	{
		if (out_error)
		{
			if (attributes & FILE_ATTRIBUTE_READONLY)
				*out_error				= std::string("the override of script '") + info.key + "' cannot be written: " + out_path;
			else
				*out_error				= std::string("the override of script '") + info.key + "' is not a script the editor can read and is kept as it is (remove or repair it): " + out_path;
		}
		out_path.clear					();
		return false;
	}
	return true;
}

LPCSTR ProjectStatusName(EProjectStatus status)
{
	switch (status)
	{
	case eProjReady:			return "ready";
	case eProjStartMismatch:	return "start_mismatch";
	case eProjWrongLevel:		return "wrong_level";
	case eProjNoSave:			return "no_save";
	case eProjSaveMissing:		return "save_missing";
	case eProjSaveInvalid:		return "save_invalid";
	case eProjReadOnlySyntax:	return "read_only_syntax";
	}
	return "?";
}

void ProjectList(xr_vector<SProject>& out)
{
	out.clear							();
	SaveRescan							();
	TASEdRefreshLibrary					();
	const u32 count						= TASEdScriptCount();
	out.resize							(count);
	for (u32 i = 0; i < count; ++i)
	{
		SProject& p						= out[i];
		ZeroMemory						(&p, sizeof(p));
		p.stored_finish_seconds			= -1.f;
		if (!TASEdScriptInfo(i, p.script))
			continue;
		p.status						= eProjReady;
		p.active						= p.script.autostart != FALSE;
		derive							(p);
	}
	for (u32 i = 0; i < count; ++i)
	{
		SProject& p						= out[i];
		float start[3];
		if (!p.active || p.script.type != tasg::eScriptLevel || !start_point(p, start))
			continue;
		std::string						names;
		for (u32 j = 0; j < count; ++j)
			if (also_starts(p, out[j], start))
				names					+= (names.empty() ? "" : ",") + std::string(out[j].script.key);
		strcpy_s						(p.other_active, sizeof(p.other_active), names.substr(0, sizeof(p.other_active) - 1).c_str());
	}
	// The scripts that would start with each one outside the editor (spec 7.7, R10).
	for (u32 i = 0; i < count; ++i)
	{
		SProject& p						= out[i];
		float start[3];
		if (!start_point(p, start))
			continue;
		const std::string level_key		= p.script.type == tasg::eScriptLevel ? std::string(p.script.level_key) : tasg::NormalizeLevelKey(p.save.valid ? p.save.level_name : "");
		std::string						names;
		p.also_starts_count				= ProjectAlsoAutostarts(p.script.key, p.script.type, level_key.c_str(), start, names);
		strcpy_s						(p.also_starts, sizeof(p.also_starts), names.substr(0, sizeof(p.also_starts) - 1).c_str());
	}
}

u32 ProjectAlsoAutostarts(LPCSTR own_key, int own_type, LPCSTR level_key, const float start[3], std::string& out_names)
{
	// Every active level script of the level whose start zone contains the start when
	// tas_replayer_level_scripts is on, and the one default script the replayer adds (main, else the
	// first active default script; TASReplayer FindDefaultScript) to a level script when
	// tas_replayer_saveloaded_default is on.
	out_names.clear						();
	const u32 count						= TASEdScriptCount();
	int default_index					= -1;
	for (int pass = 0; pass < 2 && default_index < 0; ++pass)
		for (u32 i = 0; i < count && default_index < 0; ++i)
		{
			STASEdScriptInfo			info;
			if (!TASEdScriptInfo(i, info) || !info.autostart || info.type != tasg::eScriptDefault)
				continue;
			// The replayer takes the main.ltx of a root, not one in a subfolder (it compares the relative name).
			if (pass == 1 || !_stricmp(info.key, "main"))
				default_index			= (int)i;
		}
	u32 found							= 0;
	for (u32 i = 0; i < count; ++i)
	{
		STASEdScriptInfo				info;
		if (!TASEdScriptInfo(i, info) || !info.autostart || !xr_strcmp(info.key, own_key))
			continue;
		bool starts						= false;
		if (info.type == tasg::eScriptLevel)
			starts						= g_tas_replayer_level_scripts && info.has_start_zone && !xr_strcmp(level_key, info.level_key)
											&& TASEdZoneContains(info.start_zone, start);
		else if (info.type == tasg::eScriptDefault)
			starts						= g_tas_replayer_saveloaded_default && own_type == tasg::eScriptLevel && (int)i == default_index;
		if (!starts)
			continue;
		out_names						+= (out_names.empty() ? "" : " ") + std::string(info.key);
		++found;
	}
	return found;
}

bool ProjectAssignSave(LPCSTR script_key, LPCSTR source_save, string256& out_error)
{
	out_error[0]						= 0;
	STASEdScriptInfo					info;
	SDocument							doc;
	std::string							write_path;
	const LPCSTR source					= source_save ? source_save : "";
	if (SaveNameIsRefused(source))
	{
		SaveRefusedSentence				(source, out_error);
		return false;
	}
	TASEdRefreshLibrary					();
	if (!find_script(script_key, info, out_error) || !open_document(info, doc, write_path, out_error))
		return false;
	// A save of another level is refused (plan 2026-12-03-tas-loot-live-vs-true, W3): the script would never open with it.
	SSaveInfo							source_info;
	if (!SaveRead(source, source_info))
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "save '%s' cannot be used: %s", source, source_info.problem);
		return false;
	}
	if (info.type == tasg::eScriptLevel && tasg::NormalizeLevelKey(source_info.level_name) != std::string(info.level_key))
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "save '%s' is on level '%s', the script '%s' is for '%s'", source, source_info.level_name, info.key, info.level_name);
		return false;
	}
	// The project save's name is built once and kept (P2): a save_name that already names a project
	// save is reused, unless another collected script names that save too (a copied script, a shared
	// test save): then this script gets a save of its own.
	string128							target;
	const std::string& current			= doc.header.save_name;
	if (!strncmp(current.c_str(), "tas_", 4) && current.size() < sizeof(target) && !named_elsewhere(info, current))
		strcpy_s						(target, sizeof(target), current.c_str());
	else
		SaveMakeProjectName				(info.key, target);
	const bool copy						= xr_strcmp(target, source) != 0;
	// A save under a new name is the operation's own: it goes again when the script cannot name it.
	const bool new_save					= copy && current != target && !SaveExists(target);
	// The project save this copy replaces stays as <save>.before_adopt.sav (W3): an adopted start world is undone by hand.
	string128							kept;
	kept[0]								= 0;
	if (copy && !new_save && SaveExists(target) && !SaveKeepAside(target, ".before_adopt", kept, out_error))
		return false;
	if (copy && !SaveCopy(source, target, out_error))
		return false;
	struct SNewSave {
		LPCSTR name; bool armed;
		~SNewSave() { if (armed) { string256 ignored; SaveDelete(name, ignored); } }
	} made								= { target, new_save };
	SSaveInfo							check;
	if (!SaveRead(target, check))
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "save '%s' cannot be used: %s", target, check.problem);
		return false;
	}
	// A new save under the script: its stored verification belonged to the save before (spec X4,
	// verified_save) and goes, also when the save's name stays.
	bool changed						= false;
	if (current != target)
	{
		if (!set_header(info, doc, 3, target, out_error))
			return false;
		changed							= true;
	}
	std::vector<std::string>			reset;
	if (copy && !clear_verification(info, doc, changed, out_error, &reset))
		return false;
	// start_hash names the save before (W3): it goes too, and so does the path cache made from that save.
	if (copy)
		for (size_t i = 0; i < doc.editor.size(); ++i)
		{
			if (_stricmp(doc.editor[i].first.c_str(), "start_hash") || doc.editor[i].second.empty())
				continue;
			std::string					error;
			if (!ApplyEdit(doc, MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "start_hash="), &error))
			{
				_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "script '%s' cannot be changed: %s", info.key, error.c_str());
				return false;
			}
			changed						= true;
			reset.push_back				("start_hash");
			break;
		}
	if (changed)
	{
		xr_vector<SStaged>				files;
		stage							(files, write_path, doc);
		if (!commit_files(files, out_error))
			return false;
		TASEdRefreshLibrary				();
	}
	made.armed							= false;
	if (copy)
	{
		bool							cache = false;
		const std::string				caches[2] = { write_path + ".path", std::string(info.path) + ".path" };
		for (int i = 0; i < 2; ++i)
			if (GetFileAttributesA(caches[i].c_str()) != INVALID_FILE_ATTRIBUTES && DeleteFileA(caches[i].c_str()))
				cache					= true;
		if (cache)
			reset.push_back				("path cache");
	}
	// The start_obj_<i> keys are named once with their count.
	std::string							reset_text;
	u32									objs = 0;
	for (size_t i = 0; i < reset.size(); ++i)
	{
		if (!_strnicmp(reset[i].c_str(), "start_obj_", 10))
		{
			++objs;
			continue;
		}
		reset_text						+= (reset_text.empty() ? "" : " ") + reset[i];
	}
	if (objs)
	{
		string32						n;
		sprintf_s						(n, sizeof(n), " start_obj_* (%u)", objs);
		reset_text						+= n;
	}
	Msg									("[tas_editor] assigned save %s to %s from %s", target, info.key, source);
	Msg									("[tas_editor] assign %s: reset %s; the script now uses save %s%s%s%s", info.key, reset_text.empty() ? "nothing" : reset_text.c_str(), target,
										current != target ? " (was " : "", current != target ? (current.empty() ? "none" : current.c_str()) : "", current != target ? ")" : "");
	if (kept[0])
		Msg								("[tas_editor] assign %s: the replaced project save is kept as %s", info.key, kept);
	return true;
}

// After the save itself was written again (tas_editor_save_game on a project's save): every script of
// the editor's own folder that names it loses a stored verification that does not name the save's
// bytes now (verified_save). A script of the game's config folder is not written for this: its keys
// name another save, so they are not taken for a verification anywhere.
void ProjectsForgetVerification(LPCSTR save_name)
{
	SSaveInfo							save;
	SaveForget							(save_name);
	SaveRead							(save_name, save);
	string16							hash;
	sprintf_s							(hash, sizeof(hash), "%08X", save.bytes_hash);
	TASEdRefreshLibrary					();
	bool								any = false;
	for (u32 i = 0, count = TASEdScriptCount(); i < count; ++i)
	{
		STASEdScriptInfo				info;
		std::string						text, name;
		if (!TASEdScriptInfo(i, info) || info.root != 1 || !info.writable || !ProjectReadFile(info.path, text)
			|| !FindStatsValue(text, "save_name", name) || _stricmp(name.c_str(), save_name))
			continue;
		SDocument						doc;
		if (!ParseScript(text, base_name(info.path), doc) || doc.read_only)
			continue;
		std::string						stored;
		for (size_t k = 0; k < doc.editor.size(); ++k)
			if (!_stricmp(doc.editor[k].first.c_str(), "verified_save"))
				stored					= doc.editor[k].second;
		if (save.hashed && !_stricmp(stored.c_str(), hash))
			continue;
		bool							changed = false;
		string256						error;
		error[0]						= 0;
		xr_vector<SStaged>				files;
		if (clear_verification(info, doc, changed, error) && changed)
		{
			stage						(files, info.path, doc);
			if (commit_files(files, error))
			{
				Msg						("[tas_editor] stored verification of %s emptied: its save %s was written again", info.key, save_name);
				any						= true;
				continue;
			}
		}
		if (error[0])
			Msg							("[tas_editor] error: the stored verification of %s stays: %s", info.key, error);
	}
	if (any)
		TASEdRefreshLibrary				();
	FlushLog							();
}

bool ProjectFixStartZone(LPCSTR script_key, string256& out_error)
{
	out_error[0]						= 0;
	STASEdScriptInfo					info;
	SDocument							doc;
	std::string							write_path;
	TASEdRefreshLibrary					();
	if (!find_script(script_key, info, out_error))
		return false;
	if (info.type != tasg::eScriptLevel)
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "script '%s' is not a level script", info.key);
		return false;
	}
	if (!open_document(info, doc, write_path, out_error))
		return false;
	SSaveInfo							save;
	if (doc.header.save_name.empty() || !SaveRead(doc.header.save_name.c_str(), save))
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "script '%s' has no save that can be read", info.key);
		return false;
	}
	if (tasg::NormalizeLevelKey(save.level_name) != std::string(info.level_key))
	{
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "script '%s' is for level '%s', its save '%s' is on level '%s'", info.key, info.level_name, save.name, save.level_name);
		return false;
	}
	tasg::SZone							zone;
	ZeroMemory							(&zone, sizeof(zone));
	zone.center.x						= save.position.x;
	zone.center.y						= save.position.y;
	zone.center.z						= save.position.z;
	zone.extents.x = zone.extents.y = zone.extents.z = c_fix_half_extent;
	xr_vector<SStaged>					files;
	if (!set_header(info, doc, 2, tasg::FormatZoneText(zone), out_error))
		return false;
	stage								(files, write_path, doc);
	if (!commit_files(files, out_error))
		return false;
	TASEdRefreshLibrary					();
	Msg									("[tas_editor] start zone of %s moved to %s", info.key, tasg::FormatZoneText(zone).c_str());
	return true;
}

bool ProjectSetActive(LPCSTR script_key, string256& out_error)
{
	out_error[0]						= 0;
	STASEdScriptInfo					info;
	if (!find_script(script_key, info, out_error))
		return false;
	xr_vector<SProject>					projects;
	ProjectList							(projects);
	const SProject* self				= 0;
	for (u32 i = 0; i < projects.size(); ++i)
		if (!xr_strcmp(projects[i].script.key, info.key))
			self						= &projects[i];
	if (!self)
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "script '%s' not found", info.key);
		return false;
	}
	// Every file is checked before the first one is written.
	xr_vector<const SProject*>			off;
	float								start[3];
	if (self->script.type == tasg::eScriptLevel && start_point(*self, start))
	{
		SProject						as_active = *self;
		as_active.active				= true;
		for (u32 i = 0; i < projects.size(); ++i)
			if (&projects[i] != self && also_starts(as_active, projects[i], start))
				off.push_back			(&projects[i]);
	}
	xr_vector<SDocument>				docs(off.size() + 1);
	xr_vector<std::string>				targets(off.size() + 1);
	if (!open_document(self->script, docs[0], targets[0], out_error))
		return false;
	for (u32 i = 0; i < off.size(); ++i)
		if (!open_document(off[i]->script, docs[i + 1], targets[i + 1], out_error))
			return false;
	// The files of the operation are written together: all of them or none. The renames go in the order
	// of staging, and the "off" files come first: a process that ends between two renames leaves at most
	// one active script of the start, never two that both replay.
	xr_vector<SStaged>					files;
	for (u32 i = 0; i < off.size(); ++i)
	{
		if (!set_header(off[i]->script, docs[i + 1], 4, "off", out_error))
			return false;
		stage							(files, targets[i + 1], docs[i + 1]);
	}
	if (!self->active)
	{
		if (!set_header(self->script, docs[0], 4, "on", out_error))
			return false;
		stage							(files, targets[0], docs[0]);
	}
	if (!files.empty() && !commit_files(files, out_error))
		return false;
	TASEdRefreshLibrary					();
	for (u32 i = 0; i < off.size(); ++i)
		Msg								("[tas_editor] autostart off for %s", off[i]->script.key);
	Msg									("[tas_editor] active %s", info.key);
	return true;
}

// ---------------------------------------------------------------------------------------------
// Creating, duplicating, renaming and deleting projects (plan 3 Task 5, spec 10.3, P10, P12).

namespace {
	const u32		c_max_name			= 40;

	// A name Windows reserves for a device (con, prn, aux, nul, com1 to com9, lpt1 to lpt9): a file of that
	// name with any extension is the device, not a file.
	bool device_name(LPCSTR name)
	{
		static const char* const		devices[] = { "con", "prn", "aux", "nul" };
		for (u32 i = 0; i < sizeof(devices) / sizeof(devices[0]); ++i)
			if (!xr_strcmp(name, devices[i]))
				return true;
		return xr_strlen(name) == 4 && (!strncmp(name, "com", 3) || !strncmp(name, "lpt", 3)) && name[3] >= '1' && name[3] <= '9';
	}

	bool name_chars_ok(LPCSTR name)
	{
		const u32 length				= name ? xr_strlen(name) : 0;
		if (!length || length > c_max_name)
			return false;
		for (u32 i = 0; i < length; ++i)
			if (!((name[i] >= 'a' && name[i] <= 'z') || (name[i] >= '0' && name[i] <= '9') || name[i] == '_'))
				return false;
		return !device_name(name);
	}

	bool path_exists(LPCSTR path)
	{
		return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
	}

	// The file of a new script of that key in the application-data root.
	void new_script_path(LPCSTR name, string_path& out)
	{
		_snprintf_s						(out, sizeof(out), _TRUNCATE, "%s%s.ltx", TASEdAppDataScriptRoot(), name);
	}

	// Nothing changes a project while an editing session or a job owns the game.
	bool no_session(string256& out_error)
	{
		if (!g_tas_editor_session)
			return true;
		strcpy_s						(out_error, sizeof(out_error), "a project cannot be changed while an editing session or a job is open");
		return false;
	}

	// A script the editor may move or remove: in the application-data root and in a file that can be written.
	bool modifiable(const STASEdScriptInfo& info, string256& out_error)
	{
		if (info.root != 1)
		{
			_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "script '%s' is in the game's config folder, which the editor does not write: %s", info.key, info.path);
			return false;
		}
		if (!info.writable)
		{
			_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "script '%s' is in a file that cannot be written: %s", info.key, info.path);
			return false;
		}
		return true;
	}

	// Writes a file that must not exist yet.
	bool write_new_file(LPCSTR path, const std::string& text, LPCSTR key, string256& out_error)
	{
		if (path_exists(path))
		{
			_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "the file %s exists already", path);
			return false;
		}
		if (!write_file(path, text))
		{
			DeleteFileA					(path);
			_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "script '%s' cannot be written: %s", key, path);
			return false;
		}
		return true;
	}

	// Temporary files that a write of the script or of its path cache can leave beside it when the
	// process ends in the middle (WriteFileReplacing, write_file, WritePathCache).
	void remove_leftovers(LPCSTR script_path)
	{
		const char* const				suffixes[] = { ".tmp", ".tas_editor_tmp", ".path.tmp", ".path.old" };
		for (u32 i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); ++i)
		{
			string_path					file;
			_snprintf_s					(file, sizeof(file), _TRUNCATE, "%s%s", script_path, suffixes[i]);
			DeleteFileA					(file);
		}
	}

	// The recovery copies a script can have beside it (TasEdSessionModel.cpp): the one an editing
	// session writes (index 0, ".autosave") and the ones found at an open, kept until the user takes or
	// discards them (index n: ".autosave.found", then ".autosave.found2" up to the session model's
	// c_found_max, 64).
	const u32 c_found_max					= 64;
	const u32 c_recovery_count				= 1 + c_found_max;

	void recovery_path(LPCSTR script_path, u32 index, string_path& out)
	{
		if (index == 0)
			_snprintf_s					(out, sizeof(out), _TRUNCATE, "%s.autosave", script_path);
		else if (index == 1)
			_snprintf_s					(out, sizeof(out), _TRUNCATE, "%s.autosave.found", script_path);
		else
			_snprintf_s					(out, sizeof(out), _TRUNCATE, "%s.autosave.found%u", script_path, index);
	}

	// Moves the recovery copies of the script at "from" to the script at "to", none or all: when one
	// cannot be moved, those moved already are put back and the error names it. "moved" receives the
	// indices moved; "only", when given, limits the move to those indices (a roll-back moves back what
	// the forward call moved, never a copy the target had before).
	bool move_recovery_copies(LPCSTR from, LPCSTR to, LPCSTR key, string256& out_error, bool* moved, const bool* only = NULL)
	{
		for (u32 i = 0; i < c_recovery_count; ++i)
			moved[i]					= false;
		for (u32 i = 0; i < c_recovery_count; ++i)
		{
			if (only && !only[i])
				continue;
			string_path					old_path, new_path;
			recovery_path				(from, i, old_path);
			recovery_path				(to, i, new_path);
			if (!path_exists(old_path))
				continue;
			if (MoveFileA(old_path, new_path))
			{
				moved[i]				= true;
				continue;
			}
			const u32 error				= GetLastError();
			for (u32 j = 0; j < i; ++j)
			{
				if (!moved[j])
					continue;
				recovery_path			(from, j, old_path);
				recovery_path			(to, j, new_path);
				MoveFileA				(new_path, old_path);
			}
			recovery_path				(from, i, old_path);
			recovery_path				(to, i, new_path);
			// Two full paths do not fit the error: the log has both, the error the copy that stayed.
			Msg							("[tas_editor] recovery copy %s not moved to %s (error %u)", old_path, new_path, error);
			_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "the recovery copy of script '%s' cannot be moved (error %u): %s", key, error, old_path);
			return false;
		}
		return true;
	}
}

bool ProjectNameIsValid(LPCSTR name, string256& out_why)
{
	out_why[0]							= 0;
	if (!name_chars_ok(name))
	{
		if (name && device_name(name))
			_snprintf_s					(out_why, sizeof(out_why), _TRUNCATE, "the name '%s' is a name Windows keeps for a device", name);
		else
			_snprintf_s					(out_why, sizeof(out_why), _TRUNCATE, "the name '%s' must have 1 to %u characters of a-z, 0-9 and _", name ? name : "", c_max_name);
		return false;
	}
	TASEdRefreshLibrary					();
	string_path							path;
	new_script_path						(name, path);
	if (TASEdFindScript(name) >= 0 || path_exists(path))
	{
		_snprintf_s						(out_why, sizeof(out_why), _TRUNCATE, "a script named '%s' exists already", name);
		return false;
	}
	// A file of that key in the game's config folder that is no collected script (a config file, a
	// rejected script) would make the new project its override.
	string_path							config;
	_snprintf_s							(config, sizeof(config), _TRUNCATE, "%s%s.ltx", TASEdScriptRoot(0), name);
	if (path_exists(config))
	{
		_snprintf_s						(out_why, sizeof(out_why), _TRUNCATE, "the game's config folder has a file named '%s.ltx'", name);
		return false;
	}
	return true;
}

bool ProjectCreateScript(LPCSTR name, int script_type, LPCSTR level_name, LPCSTR save_name, string256& out_error, int reload)
{
	out_error[0]						= 0;
	SSaveInfo							save;
	if (!SaveRead(save_name, save))
	{
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "save '%s' cannot be read back: %s", save_name, save.problem);
		return false;
	}
	tasg::SZone							zone;
	ZeroMemory							(&zone, sizeof(zone));
	zone.center.x						= save.position.x;
	zone.center.y						= save.position.y;
	zone.center.z						= save.position.z;
	zone.extents.x = zone.extents.y = zone.extents.z = c_fix_half_extent;
	const bool level					= script_type == tasg::eScriptLevel;
	// Autostart is on unless an active level script of the level already starts from there (R10).
	std::string							other;
	if (level)
	{
		TASEdRefreshLibrary				();
		const float position[3]			= { save.position.x, save.position.y, save.position.z };
		const std::string key			= tasg::NormalizeLevelKey(level_name ? level_name : "");
		for (u32 i = 0, count = TASEdScriptCount(); i < count && other.empty(); ++i)
		{
			STASEdScriptInfo			info;
			if (TASEdScriptInfo(i, info) && info.autostart && info.type == tasg::eScriptLevel && info.has_start_zone
				&& key == info.level_key && TASEdZoneContains(info.start_zone, position))
				other					= info.key;
		}
	}
	const char* type_word				= !level ? (script_type == tasg::eScriptDefault ? "default" : "extended")
										: (reload == tasg::eReloadHard ? "level_hardreload" : (reload == tasg::eReloadSoft ? "level_reload" : "level"));
	SDocument doc						= NewScript(type_word, level ? level_name : "", &zone, save_name, 0);
	if (!other.empty())
	{
		std::string						error;
		if (!ApplyEdit(doc, MakeEdit(eEditSetHeader, 4, 0, 0, 0.f, "off"), &error))
		{
			_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "autostart cannot be set: %s", error.c_str());
			return false;
		}
	}
	string_path							path;
	new_script_path						(name, path);
	if (!write_new_file(path, WriteScript(doc), name, out_error))
		return false;
	TASEdRefreshLibrary					();
	if (TASEdFindScript(name) < 0)
	{
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "the replayer does not collect the new script %s", path);
		DeleteFileA						(path);
		TASEdRefreshLibrary				();
		return false;
	}
	Msg									("[tas_editor] created %s save=%s start_zone=%s autostart=%s%s%s", name, save_name, tasg::FormatZoneText(zone).c_str(),
											other.empty() ? "on" : "off", other.empty() ? "" : " active=", other.c_str());
	return true;
}

bool ProjectDuplicate(LPCSTR script_key, LPCSTR new_name, string256& out_error)
{
	out_error[0]						= 0;
	STASEdScriptInfo					info;
	if (!no_session(out_error) || !ProjectNameIsValid(new_name, out_error) || !find_script(script_key, info, out_error))
		return false;
	std::string							text;
	SDocument							doc;
	if (!ProjectReadFile(info.path, text))
	{
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "script '%s' cannot be read", info.key);
		return false;
	}
	if (!ParseScript(text, base_name(info.path), doc) || doc.read_only)
	{
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "script '%s' cannot be changed by the editor: %s", info.key, doc.read_only_reason.c_str());
		return false;
	}
	// The copy gets a save of its own (P2) when the original's save exists and can be read; else (a save
	// that is missing or cannot be read) it names the same save, and the log says which. A quicksave or an
	// autosave is refused by the copy itself (SaveCopy), with the refusal's sentence.
	string128							copy_save;
	copy_save[0]						= 0;
	const std::string save				= doc.header.save_name;
	SSaveInfo							original;
	const bool exists					= !save.empty() && SaveExists(save.c_str());
	const bool refused					= exists && SaveNameIsRefused(save.c_str());
	const bool readable					= exists && SaveRead(save.c_str(), original);
	if (!save.empty() && !readable && !refused)
		Msg								("[tas_editor] duplicate of %s: its save '%s' %s%s: the copy names the same save", info.key, save.c_str(),
											exists ? "cannot be read: " : "does not exist", exists ? original.problem : "");
	if (readable || refused)
	{
		SaveMakeProjectName				(new_name, copy_save);
		if (!SaveCopy(save.c_str(), copy_save, out_error) || !set_header(info, doc, 3, copy_save, out_error))
		{
			string256					ignored;
			SaveDelete					(copy_save, ignored);
			return false;
		}
	}
	string_path							path;
	new_script_path						(new_name, path);
	if (!set_header(info, doc, 4, "off", out_error) || !write_new_file(path, WriteScript(doc), new_name, out_error))
	{
		if (copy_save[0])
		{
			string256					ignored;
			SaveDelete					(copy_save, ignored);
		}
		return false;
	}
	TASEdRefreshLibrary					();
	Msg									("[tas_editor] duplicated %s as %s save=%s autostart=off", info.key, new_name, copy_save[0] ? copy_save : (save.empty() ? "-" : save.c_str()));
	// On success out_error carries a note for the browser's status when the copy shares a save it could
	// not copy (F1-M18): the caller shows it beside "was copied".
	if (!save.empty() && !readable && !refused)
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "the copy names the same save '%s', which %s%s", save.c_str(),
											exists ? "cannot be read: " : "does not exist", exists ? original.problem : "");
	return true;
}

bool ProjectRename(LPCSTR script_key, LPCSTR new_name, string256& out_error)
{
	out_error[0]						= 0;
	STASEdScriptInfo					info;
	TASEdRefreshLibrary					();
	if (!no_session(out_error) || !find_script(script_key, info, out_error) || !modifiable(info, out_error))
		return false;
	// An override keeps the key of the file it hides: under another name that file would be listed and
	// start again with its own autostart. Said before the name is looked at.
	if (info.overrides)
	{
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "script '%s' is the override of a file of the game's config folder and keeps its name; Duplicate makes a copy under another name", info.key);
		return false;
	}
	if (!name_chars_ok(new_name))
	{
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "the name '%s' must have 1 to %u characters of a-z, 0-9 and _", new_name ? new_name : "", c_max_name);
		return false;
	}
	// The new file stays in the folder of the old one: a key in a subfolder keeps its folder.
	string_path							folder, path;
	strcpy_s							(folder, sizeof(folder), info.path);
	char* slash							= strrchr(folder, '\\');
	if (slash)
		slash[1]						= 0;
	else
		folder[0]						= 0;
	_snprintf_s							(path, sizeof(path), _TRUNCATE, "%s%s.ltx", folder, new_name);
	std::string							new_key = info.key;
	const size_t key_slash				= new_key.rfind('\\');
	new_key								= (key_slash == std::string::npos ? std::string() : new_key.substr(0, key_slash + 1)) + new_name;
	if (TASEdFindScript(new_key.c_str()) >= 0)
	{
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "a script named '%s' exists already", new_key.c_str());
		return false;
	}
	// A file of that key in the game's config folder would make the renamed script its override.
	string_path							config;
	_snprintf_s							(config, sizeof(config), _TRUNCATE, "%s%s.ltx", TASEdScriptRoot(0), new_key.c_str());
	if (path_exists(config))
	{
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "the game's config folder has a file named '%s.ltx'", new_key.c_str());
		return false;
	}
	// P10: the new file is written and verified, then the old one is deleted; save_name is kept.
	std::string							text;
	if (!ProjectReadFile(info.path, text))
	{
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "script '%s' cannot be read", info.key);
		return false;
	}
	if (!write_new_file(path, text, new_key.c_str(), out_error))
		return false;
	// The recovery copies go with the script; one that cannot be moved fails the whole rename.
	bool moved[c_recovery_count];
	if (!move_recovery_copies(info.path, path, info.key, out_error, moved))
	{
		DeleteFileA						(path);
		return false;
	}
	if (!DeleteFileA(info.path))
	{
		const u32 error					= GetLastError();
		string256						back;
		bool							back_moved[c_recovery_count];
		if (!move_recovery_copies(path, info.path, new_key.c_str(), back, back_moved, moved))
		{
			// The copies stay beside the new file, which is kept with them: nothing is lost.
			Msg							("[tas_editor] script '%s' not removed from %s (error %u), and %s", info.key, info.path, error, back);
			_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "script '%s' cannot be removed (error %u), and %s", info.key, error, back);
			return false;
		}
		DeleteFileA						(path);
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "script '%s' cannot be removed (error %u): %s", info.key, error, info.path);
		return false;
	}
	// The path cache goes with the script (a missing one only makes the next open slower); temporary
	// files a write left beside the old file go.
	string_path							old_cache, new_cache;
	_snprintf_s							(old_cache, sizeof(old_cache), _TRUNCATE, "%s.path", info.path);
	_snprintf_s							(new_cache, sizeof(new_cache), _TRUNCATE, "%s.path", path);
	if (path_exists(old_cache) && !MoveFileExA(old_cache, new_cache, MOVEFILE_REPLACE_EXISTING))
		Msg								("[tas_editor] path cache %s not moved (error %u)", old_cache, u32(GetLastError()));
	remove_leftovers					(info.path);
	TASEdRefreshLibrary					();
	Msg									("[tas_editor] renamed %s to %s", info.key, new_key.c_str());
	return true;
}

bool ProjectDelete(LPCSTR script_key, string256& out_error)
{
	out_error[0]						= 0;
	STASEdScriptInfo					info;
	TASEdRefreshLibrary					();
	if (!no_session(out_error) || !find_script(script_key, info, out_error) || !modifiable(info, out_error))
		return false;
	std::string							text, save;
	ProjectReadFile						(info.path, text);
	FindStatsValue						(text, "save_name", save);
	// The project save goes with the script, unless it is not a project save or another script file names
	// it too: a collected script, a rejected file, or the file of the config folder an override hides
	// (which is listed again once its override is gone).
	const bool delete_save				= !strncmp(save.c_str(), "tas_", 4) && !named_elsewhere(info, save);
	if (!DeleteFileA(info.path))
	{
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "script '%s' cannot be deleted: %s (error %u)", info.key, info.path, u32(GetLastError()));
		return false;
	}
	// The path cache and temporary files of writes go with it: a new project of that name never takes
	// the old path for its opening estimate.
	string_path							cache;
	_snprintf_s							(cache, sizeof(cache), _TRUNCATE, "%s.path", info.path);
	DeleteFileA							(cache);
	remove_leftovers					(info.path);
	// The recovery copies go with the script (a duplicate, made from the saved text, takes none).
	string256							copy_error;
	copy_error[0]						= 0;
	for (u32 i = 0; i < c_recovery_count; ++i)
	{
		string_path						copy;
		recovery_path					(info.path, i, copy);
		if (!path_exists(copy) || DeleteFileA(copy))
			continue;
		// Every copy that stays is logged; the error names the first.
		const u32 error					= GetLastError();
		Msg								("[tas_editor] recovery copy kept %s (error %u)", copy, error);
		if (!copy_error[0])
			_snprintf_s					(copy_error, sizeof(copy_error), _TRUNCATE, "script '%s' was deleted, its recovery copy was not (error %u): %s", info.key, error, copy);
	}
	TASEdRefreshLibrary					();
	string256							save_error;
	save_error[0]						= 0;
	if (delete_save && !SaveDelete(save.c_str(), save_error))
	{
		_snprintf_s						(out_error, sizeof(out_error), _TRUNCATE, "script '%s' was deleted, its save '%s' was not: %s", info.key, save.c_str(), save_error);
		if (copy_error[0])
			Msg							("[tas_editor] also: %s", copy_error);
		return false;
	}
	if (copy_error[0])
	{
		strcpy_s						(out_error, sizeof(out_error), copy_error);
		return false;
	}
	Msg									("[tas_editor] deleted %s save=%s%s", info.key, save.empty() ? "-" : save.c_str(), delete_save ? " (deleted)" : " (kept)");
	return true;
}

}
