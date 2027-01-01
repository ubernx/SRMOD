// The image sequence of a render job (SrmSink.h, spec I.8). No engine header and no precompiled header.

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "SrmSink.h"
#include "SrmTga.h"

namespace srmd
{

void SinkFileError(char (&out)[160], const char* what)
{
	const DWORD code = GetLastError();
	wchar_t wide[256] = L"";
	char text[160] = "";
	DWORD length = code ? FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, wide, 256, NULL) : 0;
	while (length && wide[length - 1] <= L' ')
		wide[--length] = 0;
	// It is short enough for text in any language; what does not fit leaves the number alone.
	if (!WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, sizeof(text), NULL, NULL))
		text[0] = 0;
	if (code)
		_snprintf_s(out, _TRUNCATE, "%s: error %lu %s", what, code, text);
	else
		_snprintf_s(out, _TRUNCATE, "%s (is the disk full?)", what);
}

EEncPoll CSrmSinkSeq::Open(const SSinkSetup& setup)
{
	m_setup		= setup;
	m_bytes		= 0;
	m_error[0]	= 0;
	wchar_t path[kEncPathChars + 16];
	swprintf_s(path, L"%s.wav", setup.path);
	SetLastError(0);
	if (setup.wav_rate && !m_wav.Open(path, setup.wav_rate, 2))
	{
		SinkFileError(m_error, "the WAV file cannot be written");
		return ENC_POLL_FAILED;
	}
	return ENC_POLL_WAIT;
}

bool CSrmSinkSeq::Sound(const short* stereo, enc_u32 frames)
{
	SetLastError(0);
	if (!m_setup.wav_rate || m_wav.Write(stereo, frames))
		return true;
	SinkFileError(m_error, "the WAV file cannot be written");
	return false;
}

bool CSrmSinkSeq::Picture(const unsigned char* bytes, enc_u32 stride, enc_u32 index)
{
	wchar_t path[kEncPathChars + 32];
	swprintf_s(path, L"%s_%06u.tga", m_setup.path, index + 1);
	SetLastError(0);
	if (!WriteTga24(path, bytes, (int)stride, (int)m_setup.settings.width, (int)m_setup.settings.height))
	{
		char what[64];
		sprintf_s(what, "picture %u cannot be written", index + 1);
		SinkFileError(m_error, what);
		return false;
	}
	m_bytes += 18 + (enc_u64)m_setup.settings.width * m_setup.settings.height * 3;
	return true;
}

EEncPoll CSrmSinkSeq::Closed()
{
	SetLastError(0);
	if (!m_setup.wav_rate || m_wav.Close())
		return ENC_POLL_DONE;
	SinkFileError(m_error, "the WAV file is not complete");
	return ENC_POLL_FAILED;
}

} // namespace srmd
