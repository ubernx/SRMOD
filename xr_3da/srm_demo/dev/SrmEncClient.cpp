// No engine header and no precompiled header: the engine asks for the Windows 2000 interface, and the list of
// inherited handles came with Vista.
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "SrmEncClient.h"

namespace srmd
{

namespace
{

const enc_u32	kAbortMs		= 2000;

// Milliseconds without the time the PC sleeps: a sleep in the middle of a wait must not end a good job.
enc_u64 Now()
{
	ULONGLONG time = 0;
	QueryUnbiasedInterruptTime(&time);
	return time / 10000;
}

enc_u64 ReadCounter(volatile __int64* from)
{
	return (enc_u64)InterlockedCompareExchange64(from, 0, 0);		// 64 bits in one piece, also in a 32 bit process
}

// Text from the mapping: the helper may write while this copies, there may be no end, and it may be no UTF-8.
void CopyText(char* out, const char* from, size_t size)
{
	for (size_t i = 0; i < size; i++)
		out[i] = ((const volatile char*)from)[i];
	out[size - 1] = 0;
	size_t length = strlen(out);
	// A cut may have split the last character.
	if (length == size - 1)
	{
		while (length && ((unsigned char)out[length - 1] & 0xC0) == 0x80)
			length--;
		if (length && (unsigned char)out[length - 1] >= 0xC0)
			length--;
		out[length] = 0;
	}
	const bool utf8 = !length || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, out, (int)length, NULL, 0) > 0;
	for (size_t i = 0; i < length; i++)
		if ((unsigned char)out[i] < ' ' || out[i] == 0x7F || (!utf8 && (unsigned char)out[i] >= 0x80))
			out[i] = '?';
}

void Close(void*& handle)
{
	if (handle)
		CloseHandle(handle);
	handle = NULL;
}

} // namespace

CSrmEncClient::CSrmEncClient()
	: m_settings(), m_block(NULL), m_mapping(NULL), m_command(NULL), m_reply(NULL), m_data(NULL), m_room(NULL), m_process(NULL), m_job(NULL),
	  m_pictures(0), m_sound(0), m_sound_read(0), m_written(0), m_bytes(0), m_deadline(0), m_room_since(0),
	  m_slot_ms(10000), m_room_ms(30000), m_reply_ms(60000), m_result(0), m_seq(0), m_open(false), m_opening(false)
{
	m_error[0] = m_encoder[0] = 0;
	m_part[0] = 0;
}

CSrmEncClient::~CSrmEncClient()
{
	Abort();
}

void CSrmEncClient::SetLimits(enc_u32 slot_ms, enc_u32 reply_ms)
{
	m_slot_ms	= m_room_ms = slot_ms;
	m_reply_ms	= reply_ms;
}

enc_u64 CSrmEncClient::PicturesWritten() const
{
	const enc_u64 n = m_block ? ReadCounter(&m_block->frames_written) : m_written;
	return n < m_pictures ? n : m_pictures;
}

enc_u64 CSrmEncClient::BytesWritten() const
{
	return m_block ? ReadCounter(&m_block->bytes_written) : m_bytes;
}

// ---- the process -------------------------------------------------------------------------------------------------

void CSrmEncClient::Release(bool kill)
{
	m_open = m_opening = false;
	if (m_process && kill)
	{
		TerminateProcess(m_process, 1);
		WaitForSingleObject(m_process, kAbortMs);					// then its file is closed
	}
	if (m_block)
	{
		m_written	= PicturesWritten();
		m_bytes		= BytesWritten();
		UnmapViewOfFile(m_block);
		m_block		= NULL;
	}
	Close(m_process);
	Close(m_job);
	Close(m_command);
	Close(m_reply);
	Close(m_data);
	Close(m_room);
	Close(m_mapping);
}

bool CSrmEncClient::Fail(const char* text, enc_u32 result)
{
	strncpy_s(m_error, text, _TRUNCATE);
	m_result = result;
	Release(true);
	return false;
}

bool CSrmEncClient::HelperFailed()
{
	char text[kEncErrorChars];
	CopyText(text, m_block->error, sizeof(text));
	return Fail(text[0] ? text : "the encoder process failed without a reason", m_block->hresult);
}

CSrmEncClient::EWait CSrmEncClient::Wait(void* event, enc_u64 deadline)
{
	HANDLE handles[2] = { event, m_process };
	for (;;)
	{
		const enc_u64 now = Now();
		if (now >= deadline)
			return WAIT_LATE;
		const DWORD result = WaitForMultipleObjects(2, handles, FALSE, (DWORD)(deadline - now));
		// The wait of Windows 7 goes on while the PC sleeps, so only our clock says that it is late.
		if (result != WAIT_TIMEOUT)
			return result == WAIT_OBJECT_0 ? WAIT_EVENT : WAIT_DEAD;
	}
}

bool CSrmEncClient::NoAnswer(EWait why, const char* what)
{
	// It may have said why before it ended.
	if (InterlockedCompareExchange(&m_block->result, 0, 0) != ENC_OK)
		return HelperFailed();
	char text[kEncErrorChars];
	DWORD code = 0;
	if (why == WAIT_DEAD && GetExitCodeProcess(m_process, &code))
	{
		sprintf_s(text, "the encoder process ended by itself (code 0x%08lX)", code);
		return Fail(text, code);
	}
	sprintf_s(text, "the encoder process does not answer (%s)", what);
	return Fail(text, (enc_u32)HRESULT_FROM_WIN32(ERROR_TIMEOUT));
}

void CSrmEncClient::Send(enc_u32 cmd)
{
	m_block->cmd	= cmd;
	m_deadline		= Now() + (cmd == ENC_CMD_ABORT ? kAbortMs : m_reply_ms);
	m_seq			= InterlockedIncrement(&m_block->cmd_seq);
	SetEvent(m_command);
}

EEncPoll CSrmEncClient::Answer()
{
	// Looked at before the reply: the answer may have come just before the end.
	const bool dead = WaitForSingleObject(m_process, 0) == WAIT_OBJECT_0, late = Now() >= m_deadline;
	if (InterlockedCompareExchange(&m_block->reply_seq, 0, 0) == m_seq)
		return InterlockedCompareExchange(&m_block->result, 0, 0) == ENC_OK || HelperFailed() ? ENC_POLL_DONE : ENC_POLL_FAILED;
	if (!dead && !late)
		return ENC_POLL_WAIT;
	NoAnswer(dead ? WAIT_DEAD : WAIT_LATE, m_block->cmd == ENC_CMD_FINISH ? "closing the file" : m_block->cmd == ENC_CMD_ABORT ?
		"dropping the file" : "starting the encoder");
	return ENC_POLL_FAILED;
}

bool CSrmEncClient::Command(enc_u32 cmd)
{
	Send(cmd);
	for (;;)
	{
		const EEncPoll answer = Answer();
		if (answer != ENC_POLL_WAIT)
			return answer == ENC_POLL_DONE;
		Wait(m_reply, m_deadline);
	}
}

// Handles: the mapping, the four events and the game's process, nothing else of the game reaches the helper.
bool CSrmEncClient::Spawn(const wchar_t* exe, void* game)
{
	HANDLE handles[6] = { m_mapping, m_command, m_reply, m_data, m_room, game };
	wchar_t line[128];
	swprintf_s(line, L"srm_encode.exe %lx %lx %lx %lx %lx %lx", HandleToUlong(handles[0]), HandleToUlong(handles[1]),
			   HandleToUlong(handles[2]), HandleToUlong(handles[3]), HandleToUlong(handles[4]), HandleToUlong(handles[5]));

	STARTUPINFOEXW info;
	PROCESS_INFORMATION process;
	ZeroMemory(&info, sizeof(info));
	ZeroMemory(&process, sizeof(process));
	info.StartupInfo.cb			= sizeof(info);
	info.StartupInfo.dwFlags	= STARTF_USESTDHANDLES;				// none: the list forbids them anyway
	SIZE_T size = 0;
	InitializeProcThreadAttributeList(NULL, 1, 0, &size);
	info.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)HeapAlloc(GetProcessHeap(), 0, size);
	DWORD error = ERROR_OUTOFMEMORY;
	if (info.lpAttributeList && InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &size))
	{
		// Inheritable only during the call: another thread of the game may start a process of its own.
		for (int i = 0; i < 6; i++)
			SetHandleInformation(handles[i], HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
		const bool started =
			UpdateProcThreadAttribute(info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), NULL, NULL) &&
			CreateProcessW(exe, line, NULL, NULL, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, NULL, NULL, &info.StartupInfo, &process);
		error = started ? ERROR_SUCCESS : GetLastError();
		for (int i = 0; i < 6; i++)
			SetHandleInformation(handles[i], HANDLE_FLAG_INHERIT, 0);
		DeleteProcThreadAttributeList(info.lpAttributeList);
	}
	if (info.lpAttributeList)
		HeapFree(GetProcessHeap(), 0, info.lpAttributeList);
	if (error != ERROR_SUCCESS)
	{
		char text[128];
		sprintf_s(text, "srm_encode.exe cannot be started (Windows error %lu)", error);
		return Fail(text, (enc_u32)HRESULT_FROM_WIN32(error));
	}
	CloseHandle(process.hThread);
	m_process = process.hProcess;
	// The helper watches the game itself, but not while it is suspended. The last handle of the job goes with the game,
	// and then Windows ends the helper. Not a must: Windows 7 refuses it when the game is in a job already.
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits;
	ZeroMemory(&limits, sizeof(limits));
	limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	m_job = CreateJobObjectW(NULL, NULL);
	if (m_job && SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
		AssignProcessToJobObject(m_job, m_process);
	return true;
}

bool CSrmEncClient::Start(const wchar_t* exe, const SEncSettings& settings, const wchar_t* path)
{
	if (m_open || m_opening)
	{
		strcpy_s(m_error, "a render job is open already");			// and it goes on
		return false;
	}
	Release(true);
	m_error[0] = m_encoder[0] = 0;
	m_pictures = m_sound = m_sound_read = m_written = m_bytes = 0;
	m_result	= 0;
	m_settings	= settings;
	if (const char* wrong = EncSettingsError(settings))
		return Fail(wrong);
	if (path && (!*path || wcsnlen(path, kEncPathChars) == kEncPathChars))
		return Fail("the file path is empty or too long");
	const DWORD attributes = exe ? GetFileAttributesW(exe) : INVALID_FILE_ATTRIBUTES;
	if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY))
		return Fail("srm_encode.exe is missing", (enc_u32)HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));

	// The probe uses pictures of its own, so it needs no rings.
	const enc_u32 size = path ? EncMappingSize(settings) : kEncBlockSize;
	HANDLE game = NULL;
	// It stops at the first call that fails: the next one would overwrite the error. The helper may wait for the game's
	// end and nothing more.
	if ((m_mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, size, NULL)) == NULL ||
		(m_block = (SEncBlock*)MapViewOfFile(m_mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, size)) == NULL ||
		(m_command = CreateEventW(NULL, FALSE, FALSE, NULL)) == NULL ||
		(m_reply = CreateEventW(NULL, FALSE, FALSE, NULL)) == NULL ||
		(m_data = CreateEventW(NULL, FALSE, FALSE, NULL)) == NULL ||
		(m_room = CreateEventW(NULL, FALSE, FALSE, NULL)) == NULL ||
		!DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &game, SYNCHRONIZE, FALSE, 0))
	{
		const DWORD error = GetLastError();
		char text[128];
		sprintf_s(text, "no memory for the pictures on their way to the encoder (%u MiB, Windows error %lu)", size >> 20, error);
		return Fail(text, (enc_u32)HRESULT_FROM_WIN32(error));
	}
	m_block->magic		= kEncMagic;
	m_block->version	= kEncVersion;
	m_block->size		= size;
	m_block->settings	= settings;
	if (path)
		wcscpy_s(m_block->path, path);

	const bool started = Spawn(exe, game);
	CloseHandle(game);
	return started;
}

void CSrmEncClient::Quit()
{
	m_block->cmd = ENC_CMD_QUIT;
	InterlockedIncrement(&m_block->cmd_seq);
	SetEvent(m_command);
	const bool gone = WaitForSingleObject(m_process, kAbortMs) == WAIT_OBJECT_0;
	Release(!gone);
}

// ---- the job -----------------------------------------------------------------------------------------------------

bool CSrmEncClient::Probe(const wchar_t* exe, const SEncSettings& settings)
{
	if (!Start(exe, settings, NULL) || !Command(ENC_CMD_PROBE))
		return false;
	CopyText(m_encoder, m_block->encoder, sizeof(m_encoder));
	Quit();
	return true;
}

bool CSrmEncClient::OpenStart(const wchar_t* exe, const SEncSettings& settings, const wchar_t* path)
{
	if (!Start(exe, settings, path ? path : L""))
		return false;
	// As the helper does it. Not read from the shared memory: this file is deleted by Abort.
	const DWORD length = GetFullPathNameW(path, kEncPathChars, m_part, NULL);
	if (length > 4 && length + 6 <= kEncPathChars)
		wcscpy_s(m_part + length - 4, kEncPathChars - (length - 4), L".part.mp4");
	else
		m_part[0] = 0;
	// One of an earlier job: the helper refuses the path, and the file is not ours to delete.
	if (m_part[0] && GetFileAttributesW(m_part) != INVALID_FILE_ATTRIBUTES)
		m_part[0] = 0;
	m_room_since	= 0;
	m_opening		= true;
	Send(ENC_CMD_OPEN);
	return true;
}

EEncPoll CSrmEncClient::Opened()
{
	if (!m_opening)
		return m_open ? ENC_POLL_DONE : ENC_POLL_FAILED;
	const EEncPoll answer = Answer();
	if (answer == ENC_POLL_DONE)
	{
		CopyText(m_encoder, m_block->encoder, sizeof(m_encoder));
		m_opening	= false;
		m_open		= true;
	}
	else if (answer == ENC_POLL_FAILED && m_part[0])
		DeleteFileW(m_part);						// a file that never opened has nothing in it
	return answer;
}

bool CSrmEncClient::Open(const wchar_t* exe, const SEncSettings& settings, const wchar_t* path)
{
	if (!OpenStart(exe, settings, path))
		return false;
	for (;;)
	{
		const EEncPoll answer = Opened();
		if (answer != ENC_POLL_WAIT)
			return answer == ENC_POLL_DONE;
		Wait(m_reply, m_deadline);
	}
}

EEncPoll CSrmEncClient::Room()
{
	if (!m_open)
		return ENC_POLL_FAILED;
	if (InterlockedCompareExchange(&m_block->result, 0, 0) != ENC_OK)
	{
		HelperFailed();
		return ENC_POLL_FAILED;
	}
	const bool dead = WaitForSingleObject(m_process, 0) == WAIT_OBJECT_0;
	SEncSlot* slot = (SEncSlot*)((char*)m_block + EncSlotOffset(m_settings, (enc_u32)(m_pictures % kEncSlots)));
	bool room = InterlockedCompareExchange(&slot->state, 0, 0) == ENC_SLOT_FREE;
	if (const enc_u32 capacity = EncAudioCapacity(m_settings))
	{
		const enc_u64 wanted = EncSamplesUpTo(m_settings, m_pictures + 1);
		const SEncAudio* ring = (const SEncAudio*)((const char*)m_block + EncAudioOffset(m_settings));
		const enc_u64 read = ReadCounter((volatile __int64*)&ring->read);
		room = room && (wanted <= read || wanted - read <= capacity);			// a wrong number is found by Audio
	}
	if (room && !dead)
	{
		m_room_since = 0;
		return ENC_POLL_DONE;
	}
	const enc_u64 now = Now();
	if (!m_room_since)
		m_room_since = now;
	if (!dead && now - m_room_since < m_room_ms)
		return ENC_POLL_WAIT;
	NoAnswer(dead ? WAIT_DEAD : WAIT_LATE, "no room for a picture");
	return ENC_POLL_FAILED;
}

bool CSrmEncClient::Audio(const short* samples, enc_u32 frames)
{
	if (!m_open)
		return false;
	if (InterlockedCompareExchange(&m_block->result, 0, 0) != ENC_OK)
		return HelperFailed();
	if (!frames)
		return true;
	const enc_u32 capacity = EncAudioCapacity(m_settings);
	if (!capacity || !samples)
		return Fail("sound for a file without a sound track");
	// The helper takes the sound together with the pictures; more than the ring holds would never find room.
	if (frames > capacity || m_sound + frames > EncSamplesUpTo(m_settings, m_pictures) + capacity)
		return Fail("the sound runs too far ahead of the pictures");

	SEncAudio* ring = (SEncAudio*)((char*)m_block + EncAudioOffset(m_settings));
	const enc_u64 deadline = Now() + m_slot_ms;
	for (;;)
	{
		const enc_u64 read = ReadCounter(&ring->read);
		if (read < m_sound_read || read > m_sound)
			return Fail("the encoder process sent wrong numbers");
		m_sound_read = read;
		if (m_sound + frames - read <= capacity)
			break;
		const EWait wait = Wait(m_room, deadline);
		if (InterlockedCompareExchange(&m_block->result, 0, 0) != ENC_OK)
			return HelperFailed();
		if (wait != WAIT_EVENT)
			return NoAnswer(wait, "no room for sound");
	}
	char* target = (char*)(ring + 1);
	const enc_u32 at = (enc_u32)(m_sound % capacity), first = frames < capacity - at ? frames : capacity - at;
	memcpy(target + at * kEncAudioFrameBytes, samples, first * kEncAudioFrameBytes);
	memcpy(target, samples + first * 2, (frames - first) * kEncAudioFrameBytes);
	m_sound += frames;
	InterlockedExchange64(&ring->written, (__int64)m_sound);
	return true;
}

bool CSrmEncClient::Video(const void* nv12, enc_u32 stride, enc_u64 index)
{
	if (!m_open)
		return false;
	if (InterlockedCompareExchange(&m_block->result, 0, 0) != ENC_OK)
		return HelperFailed();
	if (!nv12 || stride < m_settings.width || index != m_pictures)
		return Fail("the pictures do not come in order");
	if (m_settings.audio_rate && m_sound < EncSamplesUpTo(m_settings, m_pictures + 1))
		return Fail("the sound of this picture is missing");

	SEncSlot* slot = (SEncSlot*)((char*)m_block + EncSlotOffset(m_settings, (enc_u32)(m_pictures % kEncSlots)));
	const enc_u64 deadline = Now() + m_slot_ms;
	for (;;)
	{
		const long state = InterlockedCompareExchange(&slot->state, 0, 0);
		if (state == ENC_SLOT_FREE)
			break;
		if (state != ENC_SLOT_FILLED && state != ENC_SLOT_TAKEN)
			return Fail("the encoder process sent wrong numbers");
		const EWait wait = Wait(m_room, deadline);
		if (InterlockedCompareExchange(&m_block->result, 0, 0) != ENC_OK)
			return HelperFailed();
		if (wait != WAIT_EVENT)
			return NoAnswer(wait, "no room for a picture");
	}
	const char* from = (const char*)nv12;
	char* to = (char*)(slot + 1);
	const enc_u32 width = m_settings.width, rows = m_settings.height / 2 * 3;
	if (stride == width)
		memcpy(to, from, (size_t)width * rows);
	else
		for (enc_u32 y = 0; y < rows; y++)
			memcpy(to + (size_t)width * y, from + (size_t)stride * y, width);
	slot->index = index;
	InterlockedExchange(&slot->state, ENC_SLOT_FILLED);
	SetEvent(m_data);
	m_pictures++;
	return true;
}

bool CSrmEncClient::FinishStart()
{
	if (!m_open)
		return false;
	if (m_block->cmd != ENC_CMD_FINISH)				// else it is closing the file already
		Send(ENC_CMD_FINISH);
	return true;
}

EEncPoll CSrmEncClient::Finished()
{
	if (!m_open)
		return ENC_POLL_FAILED;
	const EEncPoll answer = Answer();
	if (answer != ENC_POLL_DONE)
		return answer;
	if (ReadCounter(&m_block->frames_written) != m_pictures)
	{
		Fail("the encoder process lost pictures");
		return ENC_POLL_FAILED;
	}
	Quit();
	m_error[0] = 0;
	return ENC_POLL_DONE;
}

bool CSrmEncClient::Finish(enc_u32 limit_ms)
{
	if (!FinishStart())
		return false;
	if (limit_ms && m_deadline > Now() + limit_ms)
		m_deadline = Now() + limit_ms;
	for (;;)
	{
		const EEncPoll answer = Finished();
		if (answer != ENC_POLL_WAIT)
			return answer == ENC_POLL_DONE;
		Wait(m_reply, m_deadline);
	}
}

void CSrmEncClient::Abort()
{
	if (m_opening)
	{
		Release(true);
		if (m_part[0])
			DeleteFileW(m_part);
	}
	else if (m_open)
	{
		// An error on the way out is of no interest; the text of the last call stays.
		char error[kEncErrorChars];
		memcpy(error, m_error, sizeof(error));
		const enc_u32 result = m_result;
		Command(ENC_CMD_ABORT);
		memcpy(m_error, error, sizeof(error));
		m_result = result;
		Release(true);
		// A helper that was stuck or has failed leaves it behind.
		if (m_part[0])
			DeleteFileW(m_part);
	}
	Release(true);
}

} // namespace srmd
