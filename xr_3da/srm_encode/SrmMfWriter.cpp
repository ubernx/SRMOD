#include "SrmMfWriter.h"

#include <mferror.h>
#include <mftransform.h>
#include <strmif.h>
#include <codecapi.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace srmd;

namespace
{

const UINT32	kFramesInFlight	= 4;
const UINT32	kFadeInMs		= 20;		// the AAC encoder destroys the first 11 ms, a fade hides it

} // namespace

std::string Format(const char* text, ...)
{
	char buffer[1024];
	va_list args;
	va_start(args, text);
	vsnprintf(buffer, sizeof(buffer), text, args);
	va_end(args);
	return buffer;
}

std::string SystemMessage(HRESULT hr)
{
	wchar_t wide[512] = {};
	DWORD length = 0;
	if (HMODULE module = LoadLibraryExW(L"mferror.dll", nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_SEARCH_SYSTEM32))
	{
		length = FormatMessageW(FORMAT_MESSAGE_FROM_HMODULE | FORMAT_MESSAGE_IGNORE_INSERTS, module, static_cast<DWORD>(hr), 0, wide, 512, nullptr);
		FreeLibrary(module);
	}
	if (!length)
		length = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, static_cast<DWORD>(hr), 0, wide, 512, nullptr);
	while (length && wide[length - 1] <= L' ')
		wide[--length] = 0;
	char utf8[2048] = {};
	WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, sizeof(utf8) - 1, nullptr, nullptr);
	return utf8;
}

// ---- frame buffers that bound the memory -------------------------------------------------------------------------
// The Sink Writer lets more than 300 MB of raw frames pile up in front of a software encoder. Here a fixed number of
// buffers goes round: Acquire waits until the encoder has released one.

class CFramePool
{
public:
				CFramePool	(DWORD bytes) : m_bytes(bytes)	{ m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr); }
				CFramePool	(const CFramePool&) = delete;
	CFramePool&	operator=	(const CFramePool&) = delete;

	HRESULT		Acquire		(IMFMediaBuffer** out);
	void		GiveBack	(BYTE* data);
	void		AddRef		()			{ InterlockedIncrement(&m_refs); }
	void		Release		()			{ if (!InterlockedDecrement(&m_refs)) delete this; }
	DWORD		Size		() const	{ return m_bytes; }

private:
				~CFramePool	()
	{
		for (BYTE* data : m_free)
			VirtualFree(data, 0, MEM_RELEASE);
		CloseHandle(m_event);
	}
	BYTE*		Take		();

	volatile LONG		m_refs		= 1;
	std::mutex			m_mutex;
	std::vector<BYTE*>	m_free;
	HANDLE				m_event;
	DWORD				m_bytes;
	UINT32				m_limit		= kFramesInFlight, m_buffers = 0;
};

namespace
{

class CPooledBuffer final : public IMFMediaBuffer
{
public:
	CPooledBuffer(CFramePool* pool, BYTE* data) : m_pool(pool), m_data(data) { m_pool->AddRef(); }
	CPooledBuffer(const CPooledBuffer&) = delete;
	CPooledBuffer& operator=(const CPooledBuffer&) = delete;

	STDMETHODIMP QueryInterface(REFIID iid, void** out) override
	{
		if (!out)
			return E_POINTER;
		*out = nullptr;
		if (iid != __uuidof(IUnknown) && iid != __uuidof(IMFMediaBuffer))
			return E_NOINTERFACE;
		*out = static_cast<IMFMediaBuffer*>(this);
		AddRef();
		return S_OK;
	}
	STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_refs)); }
	STDMETHODIMP_(ULONG) Release() override
	{
		const LONG left = InterlockedDecrement(&m_refs);
		if (!left)
			delete this;
		return static_cast<ULONG>(left);
	}
	STDMETHODIMP Lock(BYTE** data, DWORD* capacity, DWORD* length) override
	{
		if (!data)
			return E_POINTER;
		*data = m_data;
		if (capacity)
			*capacity = m_pool->Size();
		if (length)
			*length = m_length;
		return S_OK;
	}
	STDMETHODIMP Unlock() override { return S_OK; }
	STDMETHODIMP GetCurrentLength(DWORD* length) override { return length ? (*length = m_length, S_OK) : E_POINTER; }
	STDMETHODIMP SetCurrentLength(DWORD length) override { return length <= m_pool->Size() ? (m_length = length, S_OK) : E_INVALIDARG; }
	STDMETHODIMP GetMaxLength(DWORD* length) override { return length ? (*length = m_pool->Size(), S_OK) : E_POINTER; }

private:
	~CPooledBuffer()
	{
		m_pool->GiveBack(m_data);
		m_pool->Release();
	}

	volatile LONG	m_refs = 1;
	CFramePool*		m_pool;
	BYTE*			m_data;
	DWORD			m_length = 0;
};

} // namespace

BYTE* CFramePool::Take()
{
	const std::lock_guard<std::mutex> lock(m_mutex);
	if (m_free.empty())
		return nullptr;
	BYTE* data = m_free.back();
	m_free.pop_back();
	return data;
}

void CFramePool::GiveBack(BYTE* data)
{
	{
		const std::lock_guard<std::mutex> lock(m_mutex);
		m_free.push_back(data);
	}
	SetEvent(m_event);
}

HRESULT CFramePool::Acquire(IMFMediaBuffer** out)
{
	BYTE* data = Take();
	while (!data && m_buffers >= m_limit)
	{
		// An encoder that wants more frames before it gives one back would wait for ever: lift the limit.
		if (WaitForSingleObject(m_event, 2000) == WAIT_TIMEOUT)
			m_limit++;
		data = Take();
	}
	if (!data)
	{
		data = static_cast<BYTE*>(VirtualAlloc(nullptr, m_bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
		if (!data)
			return E_OUTOFMEMORY;
		m_buffers++;
	}
	*out = new (std::nothrow) CPooledBuffer(this, data);
	if (*out)
		return S_OK;
	GiveBack(data);
	return E_OUTOFMEMORY;
}

// ---- the writer --------------------------------------------------------------------------------------------------

CSrmMfWriter::CSrmMfWriter()
	: m_settings(), m_pool(nullptr), m_video(0), m_audio(0), m_sound_frames(0), m_result(S_OK)
{
}

CSrmMfWriter::~CSrmMfWriter()
{
	m_picture.Reset();
	m_writer.Reset();
	// The byte stream is ours, so the file is closed for sure from here on.
	if (m_stream)
		m_stream->Close();
	m_stream.Reset();
	if (m_pool)
		m_pool->Release();
}

bool CSrmMfWriter::Startup(std::string& error, HRESULT& result)
{
	// The two DLLs are linked with delayed loading and loaded here: without them there is a message and not a process
	// that does not start. Only the system folder is searched, so no DLL beside the exe can take their place.
	for (const wchar_t* name : {L"mfplat.dll", L"mfreadwrite.dll"})
		if (!LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
		{
			result = HRESULT_FROM_WIN32(GetLastError());
			error = "Windows Media Foundation is not installed (Windows N needs the Media Feature Pack)";
			return false;
		}
	HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED | COINIT_DISABLE_OLE1DDE);
	if (SUCCEEDED(hr))
		hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
	if (SUCCEEDED(hr))
		return true;
	result = hr;
	error = Format("Windows Media Foundation does not start: 0x%08lX %s", static_cast<unsigned long>(hr), SystemMessage(hr).c_str());
	return false;
}

bool CSrmMfWriter::Good(HRESULT hr, const char* step)
{
	if (SUCCEEDED(hr))
		return true;
	m_result = hr;
	m_error = Format("%s: 0x%08lX %s", step, static_cast<unsigned long>(hr), SystemMessage(hr).c_str());
	return false;
}

bool CSrmMfWriter::CreateWriter(const wchar_t* path)
{
	ComPtr<IMFAttributes> attributes;
	if (!Good(MFCreateAttributes(&attributes, 4), "MFCreateAttributes"))
		return false;
	attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, m_settings.hardware ? TRUE : FALSE);
	attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE, m_settings.container == ENC_FRAGMENTED_MP4 ? MFTranscodeContainerType_FMPEG4 : MFTranscodeContainerType_MPEG4);
	if (!m_settings.hardware)
		attributes->SetUINT32(MF_LOW_LATENCY, TRUE);
	const HRESULT hr = path ? MFCreateFile(MF_ACCESSMODE_READWRITE, MF_OPENMODE_FAIL_IF_EXIST, MF_FILEFLAGS_NONE, path, &m_stream)
							: MFCreateTempFile(MF_ACCESSMODE_READWRITE, MF_OPENMODE_DELETE_IF_EXIST, MF_FILEFLAGS_NONE, &m_stream);
	return Good(hr, "cannot create the file") &&
		   Good(MFCreateSinkWriterFromURL(nullptr, m_stream.Get(), attributes.Get(), &m_writer), "MFCreateSinkWriterFromURL");
}

void CSrmMfWriter::SetGeometry(IMFMediaType* type) const
{
	MFSetAttributeSize(type, MF_MT_FRAME_SIZE, m_settings.width, m_settings.height);
	MFSetAttributeRatio(type, MF_MT_FRAME_RATE, m_settings.fps_num, m_settings.fps_den);
	MFSetAttributeRatio(type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
	type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
	// Only the tags on the output type reach the file, and only its colr box.
	type->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
	type->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
	type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
	type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
	type->SetUINT32(MF_MT_VIDEO_CHROMA_SITING, MFVideoChromaSubsampling_MPEG2);
}

bool CSrmMfWriter::AddVideo()
{
	const SEncSettings& s = m_settings;
	const bool h264 = s.codec == ENC_H264;
	// The encoder wants a mean bit rate in the type in quality mode too, where it does not steer anything.
	const UINT32 bitrate = s.rate_mode == ENC_MEAN_BITRATE ? s.bitrate_kbps * 1000
														   : static_cast<UINT32>(static_cast<UINT64>(s.width) * s.height * s.fps_num / s.fps_den / 6);
	ComPtr<IMFMediaType> encoded, raw;
	ComPtr<IMFAttributes> encoding;
	if (!Good(MFCreateMediaType(&encoded), "MFCreateMediaType") || !Good(MFCreateMediaType(&raw), "MFCreateMediaType") ||
		!Good(MFCreateAttributes(&encoding, 8), "MFCreateAttributes"))
		return false;

	encoded->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
	encoded->SetGUID(MF_MT_SUBTYPE, h264 ? MFVideoFormat_H264 : MFVideoFormat_HEVC);
	encoded->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
	if (h264)
		encoded->SetUINT32(MF_MT_MPEG2_PROFILE, s.profile);
	SetGeometry(encoded.Get());
	if (!Good(m_writer->AddStream(encoded.Get(), &m_video), "AddStream(video)"))
		return false;

	raw->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
	raw->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
	raw->SetUINT32(MF_MT_DEFAULT_STRIDE, s.width);
	raw->SetUINT32(MF_MT_SAMPLE_SIZE, EncFrameBytes(s));
	raw->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE);
	raw->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
	SetGeometry(raw.Get());

	// Codec properties work only as plain attributes of SetInputMediaType. A property store and ICodecAPI are
	// accepted and ignored. The rate control mode must always be there; without it the bit rate can double.
	encoding->SetUINT32(CODECAPI_AVEncCommonRateControlMode, s.rate_mode);
	if (s.rate_mode == ENC_QUALITY)
		encoding->SetUINT64(CODECAPI_AVEncVideoEncodeQP, s.qp);
	else
		encoding->SetUINT32(CODECAPI_AVEncCommonMeanBitRate, bitrate);
	encoding->SetUINT32(CODECAPI_AVEncMPVGOPSize, s.gop_frames);
	encoding->SetUINT32(CODECAPI_AVEncMPVDefaultBPictureCount, 0);		// with one the picture is a frame late against the sound
	if (h264)
		encoding->SetUINT32(CODECAPI_AVEncH264CABACEnable, 1);
	if (!s.hardware)
		encoding->SetUINT32(CODECAPI_AVLowLatencyMode, 1);				// 460 MB instead of 1650 MB at 3840x2160
	// CODECAPI_AVEncCommonQualityVsSpeed stays unset: 100 gives a broken stream.
	return Good(m_writer->SetInputMediaType(m_video, raw.Get(), encoding.Get()), "the encoder does not take this size, rate or setting");
}

bool CSrmMfWriter::AddAudio()
{
	const SEncSettings& s = m_settings;
	if (!s.audio_rate)
		return true;
	ComPtr<IMFMediaType> encoded, raw;
	if (!Good(MFCreateMediaType(&encoded), "MFCreateMediaType") || !Good(MFCreateMediaType(&raw), "MFCreateMediaType"))
		return false;
	for (IMFMediaType* type : {encoded.Get(), raw.Get()})
	{
		type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
		type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
		type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, s.audio_rate);
		type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
	}
	encoded->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
	encoded->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, s.audio_kbps * 1000 / 8);
	raw->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
	raw->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, kEncAudioFrameBytes);
	raw->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, s.audio_rate * kEncAudioFrameBytes);
	return Good(m_writer->AddStream(encoded.Get(), &m_audio), "AddStream(audio)") &&
		   Good(m_writer->SetInputMediaType(m_audio, raw.Get(), nullptr), "the sound encoder does not take this rate");
}

// The Sink Writer falls back from a hardware encoder to the software one without a word, so look at what it took.
bool CSrmMfWriter::FindEncoder()
{
	wchar_t file[MAX_PATH] = L"";
	ComPtr<IMFSinkWriterEx> extended;
	if (SUCCEEDED(m_writer.As(&extended)))
		for (DWORD i = 0;; i++)
		{
			GUID category = {};
			ComPtr<IMFTransform> transform;
			if (FAILED(extended->GetTransformForStream(m_video, i, &category, &transform)))
				break;
			if (category != MFT_CATEGORY_VIDEO_ENCODER)
				continue;
			// Most encoders give no name; the DLL that holds the object always tells.
			HMODULE module = nullptr;
			if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
								   *reinterpret_cast<LPCWSTR*>(transform.Get()), &module))
				GetModuleFileNameW(module, file, MAX_PATH);
			break;
		}
	const wchar_t* slash = wcsrchr(file, L'\\');
	const wchar_t* name = slash ? slash + 1 : file;
	const bool software = !*name || !_wcsnicmp(name, L"mfh26", 5);		// mfh264enc.dll, mfH265Enc.dll
	m_encoder = Format("%s %s (%ls)", software ? "software" : "hardware", m_settings.codec == ENC_H264 ? "H.264" : "HEVC", *name ? name : L"?");
	if (m_settings.hardware && software)
	{
		m_result = MF_E_TOPO_CODEC_NOT_FOUND;
		m_error = "there is no hardware encoder for this codec and size";
		return false;
	}
	return true;
}

bool CSrmMfWriter::Open(const SEncSettings& settings, const wchar_t* path)
{
	m_settings = settings;
	m_pool = new CFramePool(EncFrameBytes(settings));
	return CreateWriter(path) && AddVideo() && AddAudio() && Good(m_writer->BeginWriting(), "BeginWriting") && FindEncoder();
}

bool CSrmMfWriter::CopyPicture(const BYTE* nv12)
{
	BYTE* target = nullptr;
	if (!Good(m_pool->Acquire(&m_picture), "frame buffer") || !Good(m_picture->Lock(&target, nullptr, nullptr), "Lock"))
		return false;
	memcpy(target, nv12, EncFrameBytes(m_settings));
	m_picture->Unlock();
	return Good(m_picture->SetCurrentLength(EncFrameBytes(m_settings)), "SetCurrentLength");
}

bool CSrmMfWriter::WritePicture(enc_u64 index)
{
	// The writer must hold the only reference, or the buffer never comes back to the pool.
	ComPtr<IMFMediaBuffer> picture;
	picture.Swap(m_picture);
	return Write(m_video, picture.Get(), EncPictureTime(m_settings, index), EncPictureTime(m_settings, index + 1), "writing a picture");
}

bool CSrmMfWriter::WriteSound(const short* samples, UINT32 count)
{
	const DWORD bytes = count * kEncAudioFrameBytes;
	ComPtr<IMFMediaBuffer> buffer;
	BYTE* target = nullptr;
	if (!Good(MFCreateMemoryBuffer(bytes, &buffer), "MFCreateMemoryBuffer") || !Good(buffer->Lock(&target, nullptr, nullptr), "Lock"))
		return false;
	memcpy(target, samples, bytes);
	const UINT32 fade = m_settings.audio_rate * kFadeInMs / 1000;
	short* out = reinterpret_cast<short*>(target);
	for (UINT32 i = 0; i < count && m_sound_frames + i < fade; i++)
	{
		const int gain = static_cast<int>(m_sound_frames) + static_cast<int>(i);
		for (UINT32 c = 0; c < 2; c++)
			out[i * 2 + c] = static_cast<short>(out[i * 2 + c] * gain / static_cast<int>(fade));
	}
	buffer->Unlock();
	buffer->SetCurrentLength(bytes);
	const UINT64 rate = m_settings.audio_rate;
	const auto stamp = [rate](UINT64 frame) { return frame / rate * 10000000 + (frame % rate * 10000000 + rate / 2) / rate; };
	const UINT64 begin = stamp(m_sound_frames);
	m_sound_frames += count;
	return Write(m_audio, buffer.Get(), begin, stamp(m_sound_frames), "writing the sound");
}

bool CSrmMfWriter::Write(DWORD stream, IMFMediaBuffer* buffer, UINT64 begin, UINT64 end, const char* step)
{
	ComPtr<IMFSample> sample;
	return Good(MFCreateSample(&sample), "MFCreateSample") && Good(sample->AddBuffer(buffer), "AddBuffer") &&
		   Good(sample->SetSampleTime(static_cast<LONGLONG>(begin)), "SetSampleTime") &&
		   Good(sample->SetSampleDuration(static_cast<LONGLONG>(end - begin)), "SetSampleDuration") &&
		   Good(m_writer->WriteSample(stream, sample.Get()), step);
}

bool CSrmMfWriter::Finish()
{
	return Good(m_writer->Finalize(), "closing the file");
}

UINT64 CSrmMfWriter::BytesWritten()
{
	MF_SINK_WRITER_STATISTICS video = {}, audio = {};
	video.cb = audio.cb = sizeof(video);
	if (FAILED(m_writer->GetStatistics(m_video, &video)) || (m_settings.audio_rate && FAILED(m_writer->GetStatistics(m_audio, &audio))))
		return 0;
	return video.qwByteCountProcessed + audio.qwByteCountProcessed;
}
