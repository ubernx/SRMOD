#include "stdafx.h"
#pragma hdrstop

#include "TASLevelReload.h"

BOOL g_tas_hardreload_entry_poses = TRUE;   // tas_hardreload_entry_poses (plan 2026-12-05, 3.1)
BOOL g_tas_save_entry_poses = FALSE;        // the one-shot save flag (plan 2026-12-05, 3.3)

// TASLevelReload.h. One record per process.
namespace
{
	tasreload::SSaveRecord& record()
	{
		static tasreload::SSaveRecord s_record;
		static bool s_init = false;
		if (!s_init) {
			tasreload::ResetRecord(s_record);
			s_init = true;
		}
		return s_record;
	}
}

ENGINE_API void TASSaveTrackStamp(LPCSTR name, tasreload::SFileStamp& out)
{
	tasreload::ResetStamp(out);
	if (!name || !name[0])
		return;
	string_path relative, path;
	strconcat(relative, name, ".sav");
	FS.update_path(path, "$game_saves$", relative);
	WIN32_FILE_ATTRIBUTE_DATA data;
	if (!GetFileAttributesExA(path, GetFileExInfoStandard, &data) || (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
		return;
	out.exists = true;
	out.size = data.nFileSizeHigh ? 0xFFFFFFFFu : data.nFileSizeLow;
	out.time_low = data.ftLastWriteTime.dwLowDateTime;
	out.time_high = data.ftLastWriteTime.dwHighDateTime;
}

ENGINE_API void TASSaveTrackWritten(LPCSTR file_name)
{
	tasreload::SSaveRecord& r = record();
	tasreload::NormaliseName(r.name, file_name);
	++r.serial;
	TASSaveTrackStamp(r.name, r.stamp);
	r.entry = tasreload::eEntryNone;
	r.level[0] = 0;
}

ENGINE_API void TASSaveTrackEntry(int entry, LPCSTR level_name)
{
	tasreload::SSaveRecord& r = record();
	r.entry = entry;
	strncpy_s(r.level, sizeof(r.level), level_name ? level_name : "", _TRUNCATE);
}

ENGINE_API void TASSaveTrackLast(tasreload::SSaveRecord& out)
{
	out = record();
}

ENGINE_API void TASSaveTrackRestore(const tasreload::SSaveRecord& r)
{
	record() = r;
}
