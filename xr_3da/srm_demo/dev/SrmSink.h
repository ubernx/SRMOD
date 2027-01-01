#pragma once

// Where the pictures and the sound of a render job go (design I.8, I.8a).
// Pure Win32: no engine header. No call waits for long: opening, room for a picture and closing are asked for again and
// again, because the window of the game stays alive meanwhile.
//
//   sink.Open(setup);  Opened() until it is not WAIT
//   for every picture n: Room() until it is not WAIT;  Sound(the samples of picture n);  Picture(n)
//   sink.Close();  Closed() until it is not WAIT
// After FAILED the job is over and Error says why. Drop ends it, after a few seconds at the latest; what is written stays as it is.

#include "SrmEncClient.h"
#include "../../../xrSound/SrmMixer.h"

namespace srmd
{

struct SSinkSetup
{
	SEncSettings		settings;			// size and rate count for both sinks; audio_rate 0: no sound track in the mp4
	enc_u32				wav_rate;			// 0: no WAV file beside the video or the pictures
	bool				try_hardware;		// when the encoder of the settings refuses them, the hardware one is asked
	wchar_t				encoder[kEncPathChars];	// srm_encode.exe
	wchar_t				path[kEncPathChars];	// full path without an extension; nothing of that name is there
};

struct ISrmSink
{
	virtual bool		Nv12		() const = 0;				// NV12 or BGRA pictures
	virtual EEncPoll	Open		(const SSinkSetup& setup) = 0;
	virtual EEncPoll	Opened		() = 0;
	virtual EEncPoll	Room		() = 0;
	virtual bool		Sound		(const short* stereo, enc_u32 frames) = 0;
	virtual bool		Picture		(const unsigned char* bytes, enc_u32 stride, enc_u32 index) = 0;
	virtual void		Close		() = 0;
	virtual EEncPoll	Closed		() = 0;
	virtual void		Drop		() = 0;
	virtual const char*	Error		() const = 0;				// UTF-8
	virtual const char*	What		() const = 0;				// the encoder, for the log
	virtual enc_u64		Bytes		() const = 0;				// on the disk so far
protected:
	~ISrmSink() {}
};

// what, then the reason of Windows from GetLastError. Put SetLastError(0) before the call that can fail.
void SinkFileError(char (&out)[160], const char* what);

// <path>_000001.tga, 24 bit, and <path>.wav.
class CSrmSinkSeq : public ISrmSink
{
public:
						CSrmSinkSeq	() : m_setup(), m_bytes(0)	{ m_error[0] = 0; }
	virtual bool		Nv12		() const	{ return false; }
	virtual EEncPoll	Open		(const SSinkSetup& setup);
	virtual EEncPoll	Opened		()			{ return ENC_POLL_DONE; }
	virtual EEncPoll	Room		()			{ return ENC_POLL_DONE; }
	virtual bool		Sound		(const short* stereo, enc_u32 frames);
	virtual bool		Picture		(const unsigned char* bytes, enc_u32 stride, enc_u32 index);
	virtual void		Close		()			{}
	virtual EEncPoll	Closed		();
	virtual void		Drop		()			{ m_wav.Close(); }
	virtual const char*	Error		() const	{ return m_error; }
	virtual const char*	What		() const	{ return "TGA files"; }
	virtual enc_u64		Bytes		() const	{ return m_bytes + m_wav.DataBytes(); }
private:
	SSinkSetup			m_setup;
	CSrmWavWriter		m_wav;
	enc_u64				m_bytes;
	char				m_error[160];
};

// <path>.mp4 through srm_encode.exe, and <path>.wav when the setup asks for it.
class CSrmSinkEnc : public ISrmSink
{
public:
						CSrmSinkEnc	() : m_setup(), m_pictures(0)	{ m_error[0] = 0; }
	virtual bool		Nv12		() const	{ return true; }
	virtual EEncPoll	Open		(const SSinkSetup& setup);
	virtual EEncPoll	Opened		();
	virtual EEncPoll	Room		()			{ return m_enc.Room(); }
	virtual bool		Sound		(const short* stereo, enc_u32 frames);
	virtual bool		Picture		(const unsigned char* bytes, enc_u32 stride, enc_u32 index);
	virtual void		Close		();
	virtual EEncPoll	Closed		();
	virtual void		Drop		();
	virtual const char*	Error		() const	{ return m_error[0] ? m_error : m_enc.Error(); }
	virtual const char*	What		() const	{ return m_enc.Encoder(); }
	virtual enc_u64		Bytes		() const	{ return m_enc.BytesWritten(); }
private:
	bool				Start		(enc_u32 hardware);
	SSinkSetup			m_setup;
	CSrmEncClient		m_enc;
	CSrmWavWriter		m_wav;
	enc_u32				m_pictures;
	char				m_error[160];
};

} // namespace srmd
