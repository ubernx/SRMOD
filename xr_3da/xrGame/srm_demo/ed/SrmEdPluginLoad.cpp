// The plug-in of the demo editor as a DLL (SrmEdPlugin.h, srm_demo/SRMEditorPlugin.h): found beside the game, checked,
// loaded behind the opening of a demo and freed with it. Part of SrmGameUnitEd.cpp. Main thread only.

#include "SrmEdHost.h"
#include "SrmEdPlugin.h"
#include "../../../x_ray.h"
#include "../../../srm_demo/SRMDemoFacts.h"
#include "../../../srm_demo/SRMDemoVerify.h"
#include "../../../srm_demo/SRMFrameHost.h"

#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

namespace srmd { namespace ed { namespace plugin_detail {

const char* const	c_log	= "srm plug-in:";
const u32			c_path	= MAX_PATH * 2;

HMODULE				s_dll	= NULL;
HANDLE				s_file	= INVALID_HANDLE_VALUE;		// open as long as the DLL is loaded: nobody writes, renames or deletes the file or a folder of s_path
wchar_t				s_path[c_path];						// the real path of s_file, without a link that could be turned

void log(const char* text)
{
	Msg("%s %.500s", c_log, text);
}

// The clipboard of the system: Unicode with "\r\n" there, Windows-1251 with '\n' here. A test game never writes the
// clipboard of the person at the machine: with -srm_test the text goes to the log.
void clipboard_set(const std::string& text)
{
	if (SRMTestFlag())
	{
		Msg("%s copied %u characters: %.60s", c_log, u32(text.size()), text.substr(0, text.find('\n')).c_str());
		return;
	}
	std::string crlf;
	for (size_t i = 0; i < text.size(); ++i)
	{
		if (text[i] == '\n')
			crlf += '\r';
		crlf += text[i];
	}
	const int n = MultiByteToWideChar(1251, 0, crlf.c_str(), int(crlf.size()), NULL, 0);
	HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, size_t(n + 1) * sizeof(wchar_t));
	wchar_t* wide = mem ? (wchar_t*)GlobalLock(mem) : NULL;
	if (wide)
	{
		if (n > 0)
			MultiByteToWideChar(1251, 0, crlf.c_str(), int(crlf.size()), wide, n);
		wide[n] = 0;
		GlobalUnlock(mem);
		if (OpenClipboard(NULL))
		{
			EmptyClipboard();
			if (SetClipboardData(CF_UNICODETEXT, mem))
				mem = NULL;							// it belongs to the system now
			CloseClipboard();
		}
	}
	if (mem)
		GlobalFree(mem);
}

void clipboard_copy(const char* text)	{ clipboard_set(text); }

bool clipboard_get(std::string& out)
{
	out.clear();
	if (!OpenClipboard(NULL))
		return false;
	HANDLE const h = GetClipboardData(CF_UNICODETEXT);
	if (const wchar_t* wide = h ? (const wchar_t*)GlobalLock(h) : NULL)
	{
		const int n = WideCharToMultiByte(1251, 0, wide, -1, NULL, 0, NULL, NULL);
		if (n > 1)
		{
			out.resize(size_t(n));
			WideCharToMultiByte(1251, 0, wide, -1, &out[0], n, NULL, NULL);
			out.resize(size_t(n - 1));
		}
		GlobalUnlock(h);
	}
	CloseClipboard();
	return !out.empty();
}

// The folder of XR_3DA.exe, from its module path only; false: it does not fit.
bool exe_folder(wchar_t (&out)[c_path])
{
	const DWORD n = GetModuleFileNameW(NULL, out, c_path);
	wchar_t* const slash = n && n < c_path ? wcsrchr(out, L'\\') : NULL;
	if (slash)
		*slash = 0;
	return slash != NULL;
}

// Opens the file and leaves its real path in s_path. false: there is none (silent), or it may not be loaded (told).
bool find(const wchar_t* folder)
{
	static const wchar_t* const places[] = { L"..\\verificator\\srm_verificator.dll", L"verificator\\srm_verificator.dll" };
	for (u32 i = 0; i < 2; ++i)
	{
		wchar_t raw[c_path];
		if (_snwprintf_s(raw, _TRUNCATE, L"%ls\\%ls", folder, places[i]) < 0)
			continue;
		const DWORD n = GetFullPathNameW(raw, c_path, s_path, NULL);
		if (!n || n >= c_path)
			continue;
		s_file = CreateFileW(s_path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
		if (s_file != INVALID_HANDLE_VALUE)
		{
			LPCSTR const refused = SRMDemoPluginRefused(s_file, s_path, c_path);
			if (!refused)
				return true;
			Msg("! %s srm_verificator.dll is not loaded: %s", c_log, refused);
			CloseHandle(s_file);
			s_file = INVALID_HANDLE_VALUE;
			return false;
		}
		const DWORD error = GetLastError();
		if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
		{
			Msg("! %s srm_verificator.dll cannot be opened (error %u)", c_log, u32(error));
			return false;
		}
	}
	return false;
}

bool open(const wchar_t* folder, const wchar_t* demo_path, const IEdModel& m)
{
	const SrmPluginPanel* panel = NULL;
	{
		SEdFpuKeep keep;
		SrmPluginEntry const entry = (SrmPluginEntry)GetProcAddress(s_dll, SRM_PLUGIN_ENTRY);
		if (entry)
			panel = entry(SRM_PLUGIN_VERSION);
	}
	SEdInfo info = {};
	m.Info(info);
	wchar_t game[c_path], policy[c_path + 32], root[c_path], file[c_path];
	const DWORD whole = GetFullPathNameW(demo_path, c_path, file, NULL);	// the data folder of the game may be a relative one
	if (!MultiByteToWideChar(CP_ACP, 0, FS.path_exist("$fs_root$") ? FS.get_path("$fs_root$")->m_Path : "", -1, root, c_path))
		root[0] = 0;
	const DWORD n = GetFullPathNameW(root[0] ? root : L".", c_path, game, NULL);
	if (!n || n >= c_path)
		game[0] = 0;
	const size_t length = wcslen(game);
	if (length > 3 && game[length - 1] == L'\\')
		game[length - 1] = 0;
	_snwprintf_s(policy, _TRUNCATE, L"%ls\\srm_demo_policy", folder);
	const DWORD attributes = GetFileAttributesW(policy);
	if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
		policy[0] = 0;

	SrmPluginDemo demo = {};
	demo.size			= sizeof(demo);
	demo.path			= whole && whole < c_path ? file : demo_path;
	demo.game_folder	= game;
	demo.policy_folder	= policy;
	demo.length_us		= m.FileOfDemo(info.length_us);
	CopyMemory(demo.take_id, info.take_id, sizeof(demo.take_id));
	const SEdPluginSystem system = { log, clipboard_copy };
	return EditorShell().PluginOpen(panel, demo, system);
}

}	// namespace plugin_detail

void PluginLoad(const wchar_t* demo_path, const IEdModel& m)
{
	using namespace plugin_detail;
	PluginFree();
	wchar_t folder[c_path];
	if (!exe_folder(folder) || !find(folder))
		return;
	// Before the first instruction of it runs. From now on this process records no take (SrmTakeMachine.h, TE_PLUGIN).
	SRMDemoNoteFeature(SRMD_FEATURE_PLUGIN, "srm_verificator.dll");
	{
		SEdFpuKeep keep;
		const UINT mode = SetErrorMode(SEM_FAILCRITICALERRORS);		// no message box for a file that is no DLL
		SetErrorMode(mode | SEM_FAILCRITICALERRORS);
		s_dll = LoadLibraryExW(s_path, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
		const DWORD error = s_dll ? 0 : GetLastError();
		SetErrorMode(mode);
		if (!s_dll)
			Msg("! %s srm_verificator.dll cannot be loaded (error %u)", c_log, u32(error));
	}
	if (s_dll && open(folder, demo_path, m))
	{
		srmui::ui::SetClipboardHooks(clipboard_get, clipboard_set);
		Msg("%s '%s' loaded%s", c_log, EditorShell().Plugin().Title(), EditorShell().Plugin().Refused() ? ", it refuses this demo" : "");
		return;
	}
	if (s_dll)
		Msg("! %s srm_verificator.dll was made for another version of the editor", c_log);
	PluginFree();
}

void PluginFree()
{
	using namespace plugin_detail;
	EditorShell().PluginClose();
	srmui::ui::SetClipboardHooks(NULL, NULL);
	if (s_dll)
	{
		{
			SEdFpuKeep keep;
			FreeLibrary(s_dll);
		}
		s_dll = NULL;
		Msg(GetModuleHandleW(s_path) ? "! %s srm_verificator.dll is still in the process after the demo was closed" : "%s freed", c_log);
	}
	if (s_file != INVALID_HANDLE_VALUE)
		CloseHandle(s_file);
	s_file = INVALID_HANDLE_VALUE;
}

}}
