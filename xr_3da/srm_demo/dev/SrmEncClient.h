// The game's side of srm_encode.exe, the process that writes the mp4 files of the srm demo render job (spec I.8a).
//
// Pure Win32: no engine header, no precompiled header, no C++ library. One thread. No function waits longer than its
// limit (SetLimits), whatever the helper does; a helper that is dead, stuck or wrong ends in false and a text.
//
//   CSrmEncClient enc;
//   if (!enc.Open(exe, settings, path)) message(enc.Error());
//   for every picture n: enc.Audio(samples of picture n), then enc.Video(nv12, stride, n)
//   enc.Finish();				// also for "cancel": the file is good with what it has
//
// After false from Audio, Video or Finish the job is over and the helper is gone; nothing has to be called. What was
// written stays as <name>.part.mp4. The client holds the helper only during a job: every Probe and every Open starts
// a process.
#pragma once

#include "../../srm_encode/SrmEncShared.h"

namespace srmd
{

enum EEncPoll { ENC_POLL_WAIT, ENC_POLL_DONE, ENC_POLL_FAILED };		// WAIT: ask again; FAILED: Error says why, the job is over

class CSrmEncClient
{
public:
					CSrmEncClient	();
					~CSrmEncClient	();				// Abort

	// Opens an encoder with these settings and writes a few pictures into a temporary file. No job may be open.
	bool			Probe			(const wchar_t* exe, const SEncSettings& settings);
	// path: the full path of a new .mp4 file in demos\renders; the folder must exist. Neither this file nor
	// <name>.part.mp4 may be there: what an earlier job left is never overwritten.
	bool			Open			(const wchar_t* exe, const SEncSettings& settings, const wchar_t* path);
	// Stereo, 16 bit. All sound up to the end of picture n (EncSamplesUpTo) has to come before picture n. It may run up
	// to two seconds ahead; what is longer than the pictures at the end is dropped. The helper fades in the first
	// 20 ms, so the caller does not.
	bool			Audio			(const short* samples, enc_u32 frames);
	// NV12: height rows of luma, then height / 2 rows of chroma, all with the same stride. index counts from 0.
	bool			Video			(const void* nv12, enc_u32 stride, enc_u64 index);
	// limit_ms: at most so long, 0: the limit of a reply. After it the helper is ended and the .part.mp4 file stays.
	bool			Finish			(enc_u32 limit_ms = 0);
	// Drops the job and deletes the unfinished file. At once as a rule, about four seconds when the helper is stuck.
	void			Abort			();

	bool			IsOpen			() const	{ return m_open; }
	// Why the last call failed, UTF-8, "" after a success.
	const char*		Error			() const	{ return m_error; }
	// The HRESULT behind it, 0 when there is none.
	enc_u32			Result			() const	{ return m_result; }
	// For example "software H.264 (mfh264enc.dll)", after Probe or Open.
	const char*		Encoder			() const	{ return m_encoder; }
	// The same without waiting, for a caller that keeps a window alive. OpenStart, then Opened until it does not say WAIT.
	// Room before every picture: DONE when neither its Audio nor its Video will wait. FinishStart, then Finished.
	bool			OpenStart		(const wchar_t* exe, const SEncSettings& settings, const wchar_t* path);
	EEncPoll		Opened			();
	EEncPoll		Room			();
	bool			FinishStart		();
	EEncPoll		Finished		();

	// Progress of the helper; after Finish the size of the file.
	enc_u64			PicturesWritten	() const;
	enc_u64			BytesWritten	() const;

	// Milliseconds; 10 s for a free slot inside Video (30 s of asking Room), 60 s for a reply. For tests.
	void			SetLimits		(enc_u32 slot_ms, enc_u32 reply_ms);

private:
					CSrmEncClient	(const CSrmEncClient&);
	CSrmEncClient&	operator=		(const CSrmEncClient&);

	enum EWait		{ WAIT_EVENT, WAIT_DEAD, WAIT_LATE };

	bool			Start			(const wchar_t* exe, const SEncSettings& settings, const wchar_t* path);
	bool			Spawn			(const wchar_t* exe, void* game);
	void			Send			(enc_u32 cmd);
	EEncPoll		Answer			();
	bool			Command			(enc_u32 cmd);
	EWait			Wait			(void* event, enc_u64 deadline);
	bool			HelperFailed	();
	bool			NoAnswer		(EWait why, const char* what);
	bool			Fail			(const char* text, enc_u32 result = 0);
	void			Quit			();
	void			Release			(bool kill);

	SEncSettings	m_settings;
	SEncBlock*		m_block;
	void			*m_mapping, *m_command, *m_reply, *m_data, *m_room, *m_process, *m_job;
	enc_u64			m_pictures, m_sound;		// handed over so far
	enc_u64			m_sound_read;				// the last good value from the helper
	enc_u64			m_written, m_bytes;			// kept when the mapping is gone
	enc_u64			m_deadline, m_room_since;	// of the reply; since when there is no room, 0: there is
	enc_u32			m_slot_ms, m_room_ms, m_reply_ms, m_result;
	long			m_seq;						// of the last command
	bool			m_open, m_opening;
	wchar_t			m_part[kEncPathChars];		// <name>.part.mp4 of this job, "" when it is not ours
	char			m_error[kEncErrorChars];
	char			m_encoder[kEncEncoderChars];
};

} // namespace srmd
