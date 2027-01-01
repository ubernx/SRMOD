// The mp4 file of a render job (SrmSink.h, spec I.8a). No engine header and no precompiled header.

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "SrmSink.h"

namespace srmd
{

// The window stands while Drop waits for the last pictures; a helper that needs longer is stuck.
const enc_u32 kDropMs = 5000;

bool CSrmSinkEnc::Start(enc_u32 hardware)
{
	wchar_t path[kEncPathChars + 16];
	swprintf_s(path, L"%s.mp4", m_setup.path);
	m_setup.settings.hardware = hardware;
	return m_enc.OpenStart(m_setup.encoder, m_setup.settings, path);
}

EEncPoll CSrmSinkEnc::Open(const SSinkSetup& setup)
{
	m_setup		= setup;
	m_pictures	= 0;
	m_error[0]	= 0;
	wchar_t path[kEncPathChars + 16];
	swprintf_s(path, L"%s.wav", setup.path);
	SetLastError(0);
	if (setup.wav_rate && !m_wav.Open(path, setup.wav_rate, 2))
	{
		SinkFileError(m_error, "the WAV file cannot be written");
		return ENC_POLL_FAILED;
	}
	return Start(setup.settings.hardware) ? ENC_POLL_WAIT : ENC_POLL_FAILED;
}

EEncPoll CSrmSinkEnc::Opened()
{
	const EEncPoll answer = m_enc.Opened();
	if (answer != ENC_POLL_FAILED || !m_setup.try_hardware)
		return answer;
	// "auto" (I.1): the software encoder has refused this size and rate.
	m_setup.try_hardware = false;
	return Start(1) ? ENC_POLL_WAIT : ENC_POLL_FAILED;
}

bool CSrmSinkEnc::Sound(const short* stereo, enc_u32 frames)
{
	SetLastError(0);
	if (m_setup.wav_rate && !m_wav.Write(stereo, frames))
	{
		SinkFileError(m_error, "the WAV file cannot be written");
		return false;
	}
	return !m_setup.settings.audio_rate || m_enc.Audio(stereo, frames);
}

bool CSrmSinkEnc::Picture(const unsigned char* bytes, enc_u32 stride, enc_u32 index)
{
	if (!m_enc.Video(bytes, stride, index))
		return false;
	m_pictures = index + 1;
	return true;
}

void CSrmSinkEnc::Close()
{
	m_wav.Close();
	if (m_pictures)
		m_enc.FinishStart();
	else
		m_enc.Abort();				// a file without a picture is none
}

EEncPoll CSrmSinkEnc::Closed()
{
	return m_pictures ? m_enc.Finished() : ENC_POLL_DONE;
}

void CSrmSinkEnc::Drop()
{
	m_wav.Close();
	if (m_enc.IsOpen() && m_pictures)
		m_enc.Finish(kDropMs);
	else
		m_enc.Abort();
}

} // namespace srmd
