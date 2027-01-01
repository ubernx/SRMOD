// srm_encode.exe: writes the mp4 files of the srm demo render job, in a process of its own (spec I.8a).
//
//   srm_encode.exe <mapping> <command> <reply> <data> <room> <game>
//
// The arguments are inherited handles as hexadecimal numbers: the shared memory, four events and the process of the
// game. Everything else comes through the shared memory (SrmEncShared.h). The program ends when the game ends.
#include "SrmMfWriter.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <new>
#include <vector>

using namespace srmd;

namespace
{

const UINT32		kProbeFrames	= 8;
const DWORD			kRenameTries	= 40;			// 50 ms apart: virus scanners hold a new file for a moment

// The free disk space a job needs at its start and during the job. The second one has to hold what comes until the next
// look, one second of film later (about 22 MB at 3840x2160 and QP 20), and the index of a plain mp4. The test looks for
// the tag in a copy of the program and changes the numbers behind it, therefore volatile.
const volatile struct SDiskLimits
{
	char		tag[8];
	ULONGLONG	start, run;
} kDiskLimits = {"SRMDISK", 512ull << 20, 256ull << 20};

struct STarget
{
	wchar_t	final_path[kEncPathChars];
	wchar_t	part_path[kEncPathChars];				// <name>.part.mp4, renamed when the file is complete
	wchar_t	folder[kEncPathChars];
};

// ---- the path ----------------------------------------------------------------------------------------------------

bool IsFolder(const wchar_t* path)
{
	const DWORD attributes = GetFileAttributesW(path);
	return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

// A disk that does not tell counts as good.
bool HasSpace(const wchar_t* folder, ULONGLONG bytes)
{
	ULARGE_INTEGER free_bytes = {};
	return !GetDiskFreeSpaceExW(folder, &free_bytes, nullptr, nullptr) || free_bytes.QuadPart >= bytes;
}

// NULL when the path is good, else the reason. Media Foundation never returns when it has to create a file where a
// folder is, and writes into an alternate data stream when there is a colon in the name.
const char* CheckPath(const wchar_t* path, STarget& out)
{
	const size_t given = wcsnlen(path, kEncPathChars);
	if (!given || given == kEncPathChars)
		return "the file path is empty or too long";
	wchar_t* full = out.final_path;
	wchar_t* name = nullptr;
	const DWORD length = GetFullPathNameW(path, kEncPathChars, full, &name);
	if (!length || length + 6 > MAX_PATH)			// ".part" and the zero; longer paths do not open without a manifest
		return "the file path is too long";
	const bool drive = iswalpha(path[0]) && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/') && full[1] == L':';
	const bool share = path[0] == L'\\' && path[1] == L'\\' && path[2] != L'?' && path[2] != L'.' && full[0] == L'\\' && full[2] != L'.' && full[2] != L'?';
	if (!drive && !share)
		return "the file path is not a full path";
	if (IsFolder(full))
		return "the file path is a folder";
	if (wcschr(full + 2, L':'))
		return "':' is not allowed in the file name";
	if (!name || wcslen(name) <= 4 || _wcsicmp(name + wcslen(name) - 4, L".mp4"))
		return "the file name must end in .mp4";
	std::vector<wchar_t> lower(full, full + length + 1);
	_wcslwr_s(lower.data(), lower.size());
	if (!wcsstr(lower.data(), L"\\demos\\renders\\"))
		return "the file must lie in demos\\renders";
	if (GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES)
		return "a file with this name is already there";

	const size_t stem = static_cast<size_t>(length) - 4;
	wcsncpy_s(out.part_path, full, stem);
	wcscat_s(out.part_path, L".part.mp4");
	if (IsFolder(out.part_path))
		return "there is a folder with the name of the .part.mp4 file";
	// What a crash has left may be a video that can be played.
	if (GetFileAttributesW(out.part_path) != INVALID_FILE_ATTRIBUTES)
		return "an unfinished video with this name (.part.mp4) is already there";

	wcsncpy_s(out.folder, full, static_cast<size_t>(name - full));
	if (!IsFolder(out.folder))
		return "the folder of the file does not exist";
	if (!HasSpace(out.folder, kDiskLimits.start))
		return "there is not enough space on the disk";
	return nullptr;
}

// ---- the helper --------------------------------------------------------------------------------------------------

class CHelper
{
public:
	bool			Attach		(HANDLE mapping, HANDLE command, HANDLE reply, HANDLE data, HANDLE room);
	int				Run			();
	void			Publish		(HRESULT hr, const char* text);			// the job has failed

private:
	bool			Execute		(UINT32 cmd);							// false: quit
	void			Open		(UINT32 cmd);
	void			Probe		();
	void			Finish		();
	bool			Pump		();										// false: nothing to do
	bool			PumpSound	();
	bool			FailWriter	();
	bool			DiskFull	();
	void			SetEncoder	();

	SEncBlock*					m_block		= nullptr;
	BYTE*						m_view		= nullptr;
	SIZE_T						m_view_size	= 0;
	HANDLE						m_command	= nullptr, m_reply = nullptr, m_data = nullptr, m_room = nullptr;
	std::unique_ptr<CSrmMfWriter> m_writer;
	SEncSettings				m_settings	= {};							// our copy, checked
	STarget						m_target	= {};
	UINT64						m_pictures	= 0;							// written so far, the index of the next one
	UINT64						m_sound		= 0;							// frames read from the ring
	std::vector<short>			m_samples;
	bool						m_failed	= false;
};

bool CHelper::Attach(HANDLE mapping, HANDLE command, HANDLE reply, HANDLE data, HANDLE room)
{
	m_view = static_cast<BYTE*>(MapViewOfFile(mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 0));
	MEMORY_BASIC_INFORMATION info = {};
	// The size that counts is the one Windows reports, not the one in the block.
	if (!m_view || !VirtualQuery(m_view, &info, sizeof(info)) || info.RegionSize < kEncBlockSize)
		return false;
	m_view_size = info.RegionSize;
	m_block		= reinterpret_cast<SEncBlock*>(m_view);
	m_command	= command;
	m_reply		= reply;
	m_data		= data;
	m_room		= room;
	return m_block->magic == kEncMagic;
}

void CHelper::Publish(HRESULT hr, const char* text)
{
	if (!m_block || m_failed)
		return;
	m_failed = true;
	strncpy_s(m_block->error, text, _TRUNCATE);
	m_block->hresult = static_cast<UINT32>(hr);
	InterlockedExchange(&m_block->result, ENC_FAILED);
	SetEvent(m_room);
}

// The part file stays: a fragmented one can be played up to here.
bool CHelper::FailWriter()
{
	Publish(m_writer->Result(), m_writer->Error());
	m_writer.reset();
	return false;
}

// Ends the job while there is still room for the index: a plain mp4 without it is lost.
bool CHelper::DiskFull()
{
	if (!m_writer->Finish())
		return FailWriter();
	m_writer.reset();
	Publish(HRESULT_FROM_WIN32(ERROR_DISK_FULL), "the disk is nearly full; the unfinished video (.part.mp4) is good up to here");
	return false;
}

void CHelper::SetEncoder()
{
	strncpy_s(m_block->encoder, m_writer->Encoder(), _TRUNCATE);
}

void CHelper::Open(UINT32 cmd)
{
	m_settings = m_block->settings;
	if (const char* wrong = EncSettingsError(m_settings))
		return Publish(E_INVALIDARG, wrong);
	if (cmd == ENC_CMD_PROBE)
		return Probe();
	if (m_view_size < EncMappingSize(m_settings) || m_block->size < EncMappingSize(m_settings))
		return Publish(E_INVALIDARG, "the shared memory is too small for this picture size");
	wchar_t path[kEncPathChars];
	memcpy(path, m_block->path, sizeof(path));
	if (const char* wrong = CheckPath(path, m_target))
		return Publish(E_INVALIDARG, wrong);

	m_pictures = m_sound = 0;
	m_writer = std::make_unique<CSrmMfWriter>();
	if (m_writer->Open(m_settings, m_target.part_path))
		return SetEncoder();
	// Nothing was written, so do not leave an empty file behind. When the file could not be created, it is not ours.
	const bool created = m_writer->HasFile();
	FailWriter();
	if (created)
		DeleteFileW(m_target.part_path);
}

// Opens a writer on a temporary file and runs some grey pictures and silence through it: many settings are refused
// only there.
void CHelper::Probe()
{
	m_writer = std::make_unique<CSrmMfWriter>();
	bool good = m_writer->Open(m_settings, nullptr);
	if (good)
	{
		SetEncoder();
		std::vector<BYTE> grey(EncFrameBytes(m_settings), static_cast<BYTE>(128));
		for (UINT32 n = 0; good && n < kProbeFrames; n++)
		{
			const UINT32 count = static_cast<UINT32>(EncSamplesUpTo(m_settings, n + 1) - EncSamplesUpTo(m_settings, n));
			const std::vector<short> silence(static_cast<size_t>(count) * 2);
			good = m_writer->CopyPicture(grey.data()) && m_writer->WritePicture(n) && (!count || m_writer->WriteSound(silence.data(), count));
		}
		good = good && m_writer->Finish();
	}
	if (good)
		m_writer.reset();
	else
		FailWriter();
}

void CHelper::Finish()
{
	if (!m_writer)
		return Publish(E_UNEXPECTED, "there is no open file");
	for (UINT32 i = 0; i < kEncSlots && Pump(); i++)
		;
	if (!m_writer)
		return;
	if (!m_pictures)
	{
		Publish(E_ABORT, "no picture was written");
		m_writer.reset();
		DeleteFileW(m_target.part_path);
		return;
	}
	if (!m_writer->Finish())
	{
		FailWriter();
		return;
	}
	m_writer.reset();							// closes the file
	for (DWORD i = 0; !MoveFileW(m_target.part_path, m_target.final_path); i++)
	{
		const DWORD error = GetLastError();
		if (i == kRenameTries || (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION))
		{
			const HRESULT hr = HRESULT_FROM_WIN32(error);
			return Publish(hr, Format("cannot rename the .part.mp4 file: 0x%08lX %s", static_cast<unsigned long>(hr), SystemMessage(hr).c_str()).c_str());
		}
		Sleep(50);
	}
	WIN32_FILE_ATTRIBUTE_DATA info = {};
	if (GetFileAttributesExW(m_target.final_path, GetFileExInfoStandard, &info))
		InterlockedExchange64(&m_block->bytes_written, static_cast<LONG64>((static_cast<UINT64>(info.nFileSizeHigh) << 32) | info.nFileSizeLow));
}

bool CHelper::Execute(UINT32 cmd)
{
	if (cmd == ENC_CMD_QUIT)
		return false;
	if (cmd == ENC_CMD_ABORT)
	{
		if (m_writer)
		{
			m_writer.reset();
			DeleteFileW(m_target.part_path);
		}
		return true;
	}
	if (m_failed)								// the first error stays in the block
		return true;
	if (m_block->version != kEncVersion)
		Publish(E_INVALIDARG, "srm_encode.exe does not belong to this version of the game");
	else if (cmd == ENC_CMD_FINISH)
		Finish();
	else if (cmd != ENC_CMD_PROBE && cmd != ENC_CMD_OPEN)
		Publish(E_INVALIDARG, "unknown command");
	else if (m_writer)
		Publish(E_UNEXPECTED, "a file is open already");
	else
		Open(cmd);
	return true;
}

// Feeds the sound up to the end of the picture just written, so that the tracks are never further apart than that:
// beyond 1.5 seconds Media Foundation blocks for ever.
bool CHelper::PumpSound()
{
	SEncAudio* ring = reinterpret_cast<SEncAudio*>(m_view + EncAudioOffset(m_settings));
	const short* samples = reinterpret_cast<const short*>(ring + 1);
	const UINT32 capacity = EncAudioCapacity(m_settings);
	const UINT64 written = static_cast<UINT64>(InterlockedCompareExchange64(&ring->written, 0, 0));
	const UINT64 until = EncSamplesUpTo(m_settings, m_pictures + 1);
	if (written < until || written - m_sound > capacity)
	{
		Publish(E_INVALIDARG, "the sound does not fit the pictures");
		m_writer.reset();
		return false;
	}
	const UINT32 count = static_cast<UINT32>(until - m_sound);
	if (!count)
		return true;
	m_samples.resize(static_cast<size_t>(count) * 2);
	const UINT32 at = static_cast<UINT32>(m_sound % capacity), first = count < capacity - at ? count : capacity - at;
	memcpy(m_samples.data(), samples + static_cast<size_t>(at) * 2, static_cast<size_t>(first) * kEncAudioFrameBytes);
	memcpy(m_samples.data() + static_cast<size_t>(first) * 2, samples, static_cast<size_t>(count - first) * kEncAudioFrameBytes);
	m_sound = until;
	InterlockedExchange64(&ring->read, static_cast<LONG64>(m_sound));
	SetEvent(m_room);
	return m_writer->WriteSound(m_samples.data(), count) || FailWriter();
}

bool CHelper::Pump()
{
	if (!m_writer)
		return false;
	SEncSlot* slot = reinterpret_cast<SEncSlot*>(m_view + EncSlotOffset(m_settings, static_cast<UINT32>(m_pictures % kEncSlots)));
	if (InterlockedCompareExchange(&slot->state, ENC_SLOT_TAKEN, ENC_SLOT_FILLED) != ENC_SLOT_FILLED)
		return false;
	if (slot->index != m_pictures)
	{
		Publish(E_INVALIDARG, "the pictures do not come in order");
		m_writer.reset();
		return false;
	}
	// Before the picture and not after it, so that a film that ends here is complete.
	const UINT64 second = (static_cast<UINT64>(m_settings.fps_num) + m_settings.fps_den - 1) / m_settings.fps_den;
	if (m_pictures && m_pictures % second == 0 && !HasSpace(m_target.folder, kDiskLimits.run))
		return DiskFull();
	if (!m_writer->CopyPicture(reinterpret_cast<const BYTE*>(slot + 1)))
		return FailWriter();
	InterlockedExchange(&slot->state, ENC_SLOT_FREE);
	SetEvent(m_room);
	if (!m_writer->WritePicture(m_pictures))
		return FailWriter();
	if (m_settings.audio_rate && !PumpSound())
		return false;
	m_pictures++;
	InterlockedExchange64(&m_block->bytes_written, static_cast<LONG64>(m_writer->BytesWritten()));
	InterlockedExchange64(&m_block->frames_written, static_cast<LONG64>(m_pictures));
	return true;
}

int CHelper::Run()
{
	std::string error;
	HRESULT hr = S_OK;
	if (!CSrmMfWriter::Startup(error, hr))
		Publish(hr, error.c_str());

	const HANDLE wake[] = {m_command, m_data};
	for (LONG done = 0;;)
	{
		const LONG seq = InterlockedCompareExchange(&m_block->cmd_seq, 0, 0);
		if (seq != done)
		{
			done = seq;
			if (!Execute(m_block->cmd))
				return 0;
			InterlockedExchange(&m_block->reply_seq, seq);
			SetEvent(m_reply);
			continue;
		}
		if (!Pump() && WaitForMultipleObjects(2, wake, FALSE, INFINITE) == WAIT_FAILED)
			return 4;
	}
}

DWORD WINAPI WatchGame(void* game)
{
	// Any end of the wait means there is no game to work for. The main thread may be stuck in an encoder, so no
	// orderly way out.
	WaitForSingleObject(game, INFINITE);
	TerminateProcess(GetCurrentProcess(), 3);
	return 0;
}

bool ParseHandle(const wchar_t* text, HANDLE& out)
{
	wchar_t* end = nullptr;
	const unsigned long value = wcstoul(text, &end, 16);
	out = LongToHandle(static_cast<long>(value));		// handles have 32 significant bits in every process
	return value && value != ULONG_MAX && end != text && !*end;
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	HANDLE handles[6] = {};
	bool good = argc == 7;
	for (int i = 0; good && i < 6; i++)
		good = ParseHandle(argv[i + 1], handles[i]);
	if (!good)
	{
		printf("srm_encode.exe is a part of the demo render job and is started by the game.\n");
		return 2;
	}
	if (!CreateThread(nullptr, 0, WatchGame, handles[5], 0, nullptr))
		return 4;

	CHelper helper;
	if (!helper.Attach(handles[0], handles[1], handles[2], handles[3], handles[4]))
		return 2;
	int code = 4;
	try
	{
		code = helper.Run();
	}
	catch (const std::exception&)						// only memory can run out
	{
		helper.Publish(E_OUTOFMEMORY, "the encoder process is out of memory");
	}
	// Not through the unloading of every DLL: an encoder driver that hangs there would keep the process.
	TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
	return code;
}
