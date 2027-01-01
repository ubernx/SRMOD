// One mp4 file through the Media Foundation Sink Writer. One thread. Every function that returns false leaves the
// reason in Error() and Result().
//
// The order of the settings and the limits in here were measured;
// most of them fail silently when they are done in another way.
#pragma once

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <string>
#include "SrmEncShared.h"

class CFramePool;

class CSrmMfWriter
{
public:
				CSrmMfWriter	();
				~CSrmMfWriter	();				// without Finish: the file stays as it is, without an index
				CSrmMfWriter	(const CSrmMfWriter&) = delete;
	CSrmMfWriter& operator=		(const CSrmMfWriter&) = delete;

	// Loads Media Foundation. False on a Windows without it (N editions).
	static bool	Startup			(std::string& error, HRESULT& result);

	// path: a file that does not exist yet. NULL: a temporary file that Windows deletes when the writer goes.
	bool		Open			(const srmd::SEncSettings& settings, const wchar_t* path);
	// After a failed Open: the file was created.
	bool		HasFile			() const		{ return m_stream != nullptr; }
	// Copies the picture into a buffer of the writer. May wait for the encoder.
	bool		CopyPicture		(const BYTE* nv12);
	// Hands the copied picture to the encoder as picture number index.
	bool		WritePicture	(srmd::enc_u64 index);
	// The next count frames of the sound track.
	bool		WriteSound		(const short* samples, UINT32 count);
	bool		Finish			();

	const char*	Encoder			() const		{ return m_encoder.c_str(); }
	UINT64		BytesWritten	();
	const char*	Error			() const		{ return m_error.c_str(); }
	HRESULT		Result			() const		{ return m_result; }

private:
	bool		Good			(HRESULT hr, const char* step);
	bool		CreateWriter	(const wchar_t* path);
	bool		AddVideo		();
	bool		AddAudio		();
	bool		FindEncoder		();
	void		SetGeometry		(IMFMediaType* type) const;
	bool		Write			(DWORD stream, IMFMediaBuffer* buffer, UINT64 begin, UINT64 end, const char* step);

	srmd::SEncSettings						m_settings;
	CFramePool*								m_pool;
	Microsoft::WRL::ComPtr<IMFSinkWriter>	m_writer;
	Microsoft::WRL::ComPtr<IMFByteStream>	m_stream;
	Microsoft::WRL::ComPtr<IMFMediaBuffer>	m_picture;
	DWORD									m_video, m_audio;
	UINT64									m_sound_frames;
	std::string								m_encoder, m_error;
	HRESULT									m_result;
};

std::string		Format			(const char* text, ...);
std::string		SystemMessage	(HRESULT hr);
