#pragma once

#include "SrmRayShared.h"

namespace srmd {

// Only used when the Win32 driver cannot run DXR. As in the film encoder,
// inherit just the IPC handles and a synchronize-only handle to the parent.
class RayClient {
	HANDLE mapping = nullptr, request = nullptr, reply = nullptr, process = nullptr, job = nullptr;
	RayExchange* block = nullptr;
	unsigned viewBytes = 0;
	unsigned previous = 0;

	bool mapView(unsigned bytes)
	{
		if (block && viewBytes >= bytes) return true;
		if (block) UnmapViewOfFile(block);
		block = static_cast<RayExchange*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, bytes));
		viewBytes = block ? bytes : 0;
		return block != nullptr;
	}

	bool start(const wchar_t* exe, HANDLE parent)
	{
		HANDLE handles[] = {mapping, request, reply, parent};
		wchar_t args[128];
		swprintf_s(args, L"srm_rays.exe %lx %lx %lx %lx", HandleToUlong(mapping),
			HandleToUlong(request), HandleToUlong(reply), HandleToUlong(parent));
		STARTUPINFOEXW info = {};
		info.StartupInfo.cb = sizeof(info);
		info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
		SIZE_T bytes = 0;
		InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
		auto storage = std::unique_ptr<BYTE[]>(new (std::nothrow) BYTE[bytes]);
		info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.get());
		if (!storage || !InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &bytes)) return false;
		PROCESS_INFORMATION child = {};
		for (HANDLE h : handles) SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
		bool started = UpdateProcThreadAttribute(info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
			handles, sizeof(handles), nullptr, nullptr) &&
			CreateProcessW(exe, args, nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
				nullptr, nullptr, &info.StartupInfo, &child);
		for (HANDLE h : handles) SetHandleInformation(h, HANDLE_FLAG_INHERIT, 0);
		DeleteProcThreadAttributeList(info.lpAttributeList);
		if (!started) return false;
		CloseHandle(child.hThread);
		process = child.hProcess;
		// The parent wait covers ordinary exits. Also cover a driver hang
		// inside a request if the host permits nested jobs.
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
		limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		job = CreateJobObjectW(nullptr, nullptr);
		if (job && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
			AssignProcessToJobObject(job, process);
		return true;
	}

	bool send(unsigned command)
	{
		block->ok = 0;
		block->command = command;
		HANDLE wait[] = {reply, process};
		const DWORD done = SetEvent(request) ? WaitForMultipleObjects(2, wait, FALSE, 30000) : WAIT_FAILED;
		if (done == WAIT_OBJECT_0) {
			if (block->ok) return true;
			reason = block->message[0] ? block->message : "srm_rays.exe refused the request";
		} else if (done == WAIT_OBJECT_0 + 1) {
			DWORD code = 0;
			GetExitCodeProcess(process, &code);
			// Helpers up to version 13 exit with 1 on a mismatch.
			reason = code == RayExchange::OtherVersion || (code == 1 && command == RayExchange::Build) ?
				"srm_rays.exe is from another build" : "srm_rays.exe stopped";
		} else reason = done == WAIT_TIMEOUT ? "srm_rays.exe gave no answer in 30 s" : "srm_rays.exe cannot be reached";
		return false;
	}

public:
	// Why build or trace failed. It can point into the mapping, so copy it
	// before the client goes.
	const char* reason = "srm_rays.exe cannot be used";

	~RayClient()
	{
		if (process) {
			if (block) {
				block->command = RayExchange::Stop;
				SetEvent(request);
			}
			if (!block || WaitForSingleObject(process, 2000) == WAIT_TIMEOUT) TerminateProcess(process, ERROR_TIMEOUT);
			CloseHandle(process);
		}
		if (job) CloseHandle(job);
		if (block) UnmapViewOfFile(block);
		if (reply) CloseHandle(reply);
		if (request) CloseHandle(request);
		if (mapping) CloseHandle(mapping);
	}

	bool build(const std::vector<FxTri>& tris, const std::vector<unsigned>& atlas, char (&message)[256])
	{
		if (tris.empty() || tris.size() > kFxTriangleLimit || atlas.size() > kFxMaxTiles * kFxTilePixels)
			return false;
		wchar_t exe[MAX_PATH];
		DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
		if (!n || n >= MAX_PATH) return false;
		wchar_t* slash = wcsrchr(exe, L'\\');
		if (!slash || exe + MAX_PATH - slash < sizeof(L"\\srm_rays.exe")/sizeof(wchar_t)) return false;
		wcscpy_s(slash, exe + MAX_PATH - slash, L"\\srm_rays.exe");
		if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES) {
			reason = "srm_rays.exe is missing";
			return false;
		}
		reason = "not enough memory for the helper";
		const DWORD bytes = RayExchange::bytes(unsigned(tris.size()), unsigned(atlas.size()));
		mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, bytes, nullptr);
		if (!mapping) return false;
		// Keep the Win32 view at the original 1080p size until a larger map is requested.
		if (!mapView(RayExchange::bytes(unsigned(tris.size()), unsigned(atlas.size()), 1920, 1080))) return false;
		request = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		reply = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		if (!block || !request || !reply) return false;
		reason = "srm_rays.exe cannot be started";
		HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, GetCurrentProcessId());
		if (!parent) return false;
		bool started = start(exe, parent);
		CloseHandle(parent);
		if (!started) return false;
		block->version = RayExchange::Version;
		block->headerBytes = sizeof(RayExchange);
		block->triangles = unsigned(tris.size());
		block->texels = unsigned(atlas.size());
		auto data = reinterpret_cast<FxTri*>(block + 1);
		memcpy(data, tris.data(), tris.size() * sizeof(FxTri));
		if (!atlas.empty()) memcpy(data + tris.size(), atlas.data(), atlas.size() * sizeof(unsigned));
		if (!send(RayExchange::Build)) return false;
		_snprintf_s(message, _TRUNCATE, "%.230s (x64 helper)", block->message);
		return true;
	}

	bool trace(const FxCamera& camera, const FxWorld& world, const SEffectors& settings,
		unsigned width, unsigned height, FxRayMap& map, unsigned& revision, char (&error)[256],
		unsigned mapWidth, unsigned mapHeight, FxSceneInput source, unsigned subframe)
	{
		if (!RayExchange::validDimensions(width, height, mapWidth, mapHeight)) {
			strcpy_s(error, "Invalid DXR helper ray dimensions");
			return false;
		}
		const bool projected = FxProjected(settings);
		if (!mapView(sizeof(RayExchange) + FxRayBytes(mapWidth, mapHeight, projected))) {
			strcpy_s(error, "Unable to map DXR helper ray output");
			return false;
		}
		block->camera = camera;
		block->world = world;
		block->settings = settings;
		block->width = width;
		block->height = height;
		block->mapWidth = mapWidth;
		block->mapHeight = mapHeight;
		block->sourceWidth = source.width;
		block->sourceHeight = source.height;
		block->subframe = subframe;
		if (source.pixels)
			memcpy(block->source,source.pixels,source.width*source.height*sizeof(FxTexel));
		block->message[0] = 0;
		if (!send(RayExchange::Trace)) {
			strcpy_s(error, reason);
			return false;
		}
		if (previous != block->revision) ++revision;
		previous = block->revision;
		map = {reinterpret_cast<const FxTexel*>(block + 1), mapWidth, mapHeight, revision, projected};
		return true;
	}
};

} // namespace srmd
