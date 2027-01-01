// Standalone test of the encoder process srm_encode.exe and of its client (spec I.8a), 32 bit.
//
//   xr_3da\srm_encode\build.bat
//   build_srm_test.bat srm_encode_test ../srm_demo/dev/SrmEncClient.cpp /O2
//
// srm_encode_test.exe [part of a test name]. The videos go to <folder of the exe>\demos\renders\ and are deleted.
// The whole run takes some minutes; one test waits for the real limit of 10 seconds.
//
// The program starts itself in two other roles: "game <path>" is a game that dies during a job, and with SRM_FAKE_HELPER
// in the environment it is a broken helper.
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <float.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <emmintrin.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>
#include "srm_demo/dev/SrmEncClient.h"

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

using namespace srmd;
using Microsoft::WRL::ComPtr;

static int g_checks = 0, g_failed = 0;

#define CHECK(cond) \
	do { g_checks++; if (!(cond)) { g_failed++; printf("  FAILED line %d: %s\n", __LINE__, #cond); } } while (0)

static std::wstring g_exe, g_self, g_folder;

static double Seconds()
{
	LARGE_INTEGER now, rate;
	QueryPerformanceCounter(&now);
	QueryPerformanceFrequency(&rate);
	return (double)now.QuadPart / (double)rate.QuadPart;
}

static bool Has(const char* text, const char* part)
{
	if (strstr(text, part))
		return true;
	printf("  text is \"%s\", expected \"%s\"\n", text, part);
	return false;
}

static bool Exists(const std::wstring& path)		{ return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }
static std::wstring Target(const std::wstring& name)	{ return g_folder + name; }
static std::wstring Part(const std::wstring& path)	{ return path.substr(0, path.size() - 4) + L".part.mp4"; }

static void Put(const std::wstring& path, const void* data = NULL, size_t size = 0)
{
	HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
	DWORD put = 0;
	if (size)
		WriteFile(file, data, (DWORD)size, &put, NULL);
	CloseHandle(file);
}

static bool ReadAll(const std::wstring& path, std::vector<char>& out)
{
	HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return false;
	LARGE_INTEGER size = {};
	GetFileSizeEx(file, &size);
	out.resize((size_t)size.QuadPart);
	DWORD got = 0;
	const bool good = ReadFile(file, out.data(), (DWORD)out.size(), &got, NULL) && got == out.size();
	CloseHandle(file);
	return good;
}

// ---- test picture and sound (from the spike S3) --------------------------------------------------------------------

const unsigned kBits = 24, kBit = 16, kMargin = 256;

static unsigned Hash(unsigned x, unsigned y, unsigned s)
{
	unsigned h = x * 374761393u + y * 668265263u + s * 2246822519u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return (h ^ (h >> 16)) & 255;
}

static unsigned Noise(unsigned x, unsigned y)
{
	unsigned sum = 0;
	for (unsigned octave = 0; octave < 5; octave++)
	{
		const unsigned shift = 6 - octave, size = 1u << shift;
		const unsigned cx = x >> shift, cy = y >> shift, fx = x & (size - 1), fy = y & (size - 1);
		const unsigned a = Hash(cx, cy, octave) * (size - fx) + Hash(cx + 1, cy, octave) * fx;
		const unsigned b = Hash(cx, cy + 1, octave) * (size - fx) + Hash(cx + 1, cy + 1, octave) * fx;
		sum += ((a * (size - fy) + b * fy) >> (2 * shift)) >> (octave + 1);
	}
	return sum;
}

// A texture that scrolls, with new grain in every picture and the picture's number in cells at the top left.
struct SPicture
{
	unsigned					width, height, pitch, rows;
	std::vector<unsigned char>	canvas, grain;

	SPicture(unsigned w, unsigned h) : width(w), height(h), pitch(w + kMargin), rows(h + kMargin)
	{
		canvas.resize((size_t)pitch * rows * 3 / 2);
		grain.resize(8192 + 16384);
		for (size_t i = 0; i < grain.size(); i++)
			grain[i] = (unsigned char)(Hash((unsigned)i, 0, 77) & 7);
		for (unsigned y = 0; y < rows; y++)
			for (unsigned x = 0; x < pitch; x++)
				canvas[(size_t)pitch * y + x] = (unsigned char)(16 + Noise(x, y) * 212 / 255);
		for (unsigned y = 0; y < rows / 2; y++)
			for (unsigned x = 0; x < pitch; x++)
				canvas[(size_t)pitch * (rows + y) + x] = (unsigned char)(118 + 4 * (x & 1) + (Hash(x >> 5, y >> 4, 9 + (x & 1)) & 15));
	}
	static unsigned Triangle(unsigned n)
	{
		n %= 2 * kMargin;
		return n < kMargin ? n : 2 * kMargin - 1 - n;
	}
	size_t Bytes() const { return (size_t)width * height * 3 / 2; }
	void Draw(unsigned n, unsigned char* out) const
	{
		const unsigned ox = Triangle(n * 4) & ~1u, oy = Triangle(n * 2) & ~1u;
		for (unsigned y = 0; y < height; y++)
		{
			const unsigned char* from = &canvas[(size_t)pitch * (y + oy) + ox];
			const unsigned char* noise = &grain[Hash(n, y, 5) * 31 % 8192];
			unsigned char* to = out + (size_t)width * y;
			unsigned x = 0;
			for (; x + 16 <= width; x += 16)
				_mm_storeu_si128((__m128i*)(to + x), _mm_adds_epu8(_mm_loadu_si128((const __m128i*)(from + x)), _mm_loadu_si128((const __m128i*)(noise + x))));
			for (; x < width; x++)
				to[x] = from[x];
		}
		for (unsigned y = 0; y < height / 2; y++)
			memcpy(out + (size_t)width * (height + y), &canvas[(size_t)pitch * (rows + y + oy / 2) + ox], width);
		for (unsigned bit = 0; bit < Cells(width); bit++)
			for (unsigned y = 0; y < kBit; y++)
				memset(out + (size_t)width * y + (size_t)bit * kBit, ((n >> bit) & 1) ? 235 : 16, kBit);
	}
	// Lowest bit first, because 320 pixels do not hold 24 cells.
	static unsigned Cells(unsigned width) { return std::min(kBits, width / kBit); }
	static unsigned Counter(const unsigned char* luma, unsigned stride, unsigned width)
	{
		unsigned value = 0;
		for (unsigned bit = 0; bit < Cells(width); bit++)
			value |= (luma[(size_t)stride * (kBit / 2) + bit * kBit + kBit / 2] > 125 ? 1u : 0u) << bit;
		return value;
	}
};

// A quiet tone and a click of 10 ms at every full second.
static short Tone(long long n, unsigned rate, unsigned channel)
{
	const long long in_second = n % rate;
	double v = 2000.0 * sin(6.283185307179586 * (channel ? 660.0 : 440.0) * (double)in_second / rate);
	if (in_second < rate / 100)
	{
		unsigned h = (unsigned)(in_second / 2) * 2654435761u;
		h = (h ^ (h >> 15)) * 2246822519u;
		v += (double)((h >> 16) & 0x7FFF) - 16384.0;
	}
	return (short)v;
}

// ---- other processes -----------------------------------------------------------------------------------------------

static std::vector<DWORD> Children(DWORD parent)
{
	std::vector<DWORD> found;
	HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	PROCESSENTRY32W entry = { sizeof(entry) };
	for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
		if (entry.th32ParentProcessID == parent && !_wcsicmp(entry.szExeFile, L"srm_encode.exe"))
			found.push_back(entry.th32ProcessID);
	CloseHandle(snapshot);
	return found;
}

static HANDLE OpenHelper(DWORD parent = GetCurrentProcessId())
{
	const std::vector<DWORD> found = Children(parent);
	return found.size() == 1 ? OpenProcess(PROCESS_ALL_ACCESS, FALSE, found[0]) : NULL;
}

static bool NoHelperLeft()
{
	return Children(GetCurrentProcessId()).empty();
}

static double PeakMiB(HANDLE process)
{
	// 64 bit helper, 32 bit caller: the figures are far below 4 GiB
	PROCESS_MEMORY_COUNTERS memory = { sizeof(memory) };
	GetProcessMemoryInfo(process, &memory, sizeof(memory));
	return (double)memory.PeakPagefileUsage / 1048576.0;
}

static void Suspend(HANDLE process)
{
	typedef LONG (NTAPI* TSuspend)(HANDLE);
	((TSuspend)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSuspendProcess"))(process);
}

// ---- jobs ----------------------------------------------------------------------------------------------------------

static SEncSettings Settings(unsigned w, unsigned h, unsigned num, unsigned den, unsigned rate = 48000)
{
	SEncSettings s = {};
	s.width			= w;
	s.height		= h;
	s.fps_num		= num;
	s.fps_den		= den;
	s.codec			= ENC_H264;
	s.container		= ENC_MP4;
	s.rate_mode		= ENC_QUALITY;
	s.qp			= 20;
	s.gop_frames	= 2 * num / den;
	s.profile		= 100;
	s.audio_rate	= rate;
	s.audio_kbps	= 192;
	return s;
}

static bool SendSound(CSrmEncClient& enc, const SEncSettings& s, unsigned n)
{
	static std::vector<short> sound;
	const enc_u64 begin = EncSamplesUpTo(s, n), end = EncSamplesUpTo(s, n + 1);
	sound.resize((size_t)(end - begin) * 2);
	for (enc_u64 i = begin; i < end; i++)
		for (unsigned c = 0; c < 2; c++)
			sound[(size_t)(i - begin) * 2 + c] = Tone((long long)i, s.audio_rate, c);
	return enc.Audio(sound.data(), (enc_u32)(end - begin));
}

// Writes the pictures first..last - 1. The result is the number of pictures the client has taken in the whole job.
static unsigned Feed(CSrmEncClient& enc, const SEncSettings& s, const SPicture& picture, unsigned first, unsigned last, double* drawing = NULL)
{
	std::vector<unsigned char> frame(picture.Bytes());
	for (unsigned n = first; n < last; n++)
	{
		const double start = Seconds();
		picture.Draw(n, frame.data());
		if (drawing)
			*drawing += Seconds() - start;
		if ((s.audio_rate && !SendSound(enc, s, n)) || !enc.Video(frame.data(), s.width, n))
			return n;
	}
	return last;
}

struct SDecoded
{
	bool		opened;
	unsigned	width, height, frames, wrong_order, sound_rate;
	long long	worst_time, first_time, duration, sound_samples;
	int			shift_low, shift_high;					// sound against the original, at every click, in samples
	double		correlation, psnr_min;
	double		start_gain;								// decoded against original, 11 to 16 ms
};

static void DecodeSound(const std::wstring& path, SDecoded& d)
{
	const DWORD stream = (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM;
	ComPtr<IMFSourceReader> reader;
	ComPtr<IMFMediaType> wanted, type;
	if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), NULL, &reader)))
		return;
	MFCreateMediaType(&wanted);
	wanted->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
	wanted->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
	wanted->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
	if (FAILED(reader->SetCurrentMediaType(stream, NULL, wanted.Get())))
		return;
	reader->GetCurrentMediaType(stream, &type);
	d.sound_rate = MFGetAttributeUINT32(type.Get(), MF_MT_AUDIO_SAMPLES_PER_SECOND, 0);
	reader->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
	reader->SetStreamSelection(stream, TRUE);
	std::vector<short> left;
	LONGLONG first = -1;
	for (DWORD flags = 0; !(flags & MF_SOURCE_READERF_ENDOFSTREAM);)
	{
		LONGLONG stamp = 0;
		ComPtr<IMFSample> sample;
		if (FAILED(reader->ReadSample(stream, 0, NULL, &flags, &stamp, &sample)))
			break;
		if (!sample)
			continue;
		if (first < 0)
			first = stamp;
		ComPtr<IMFMediaBuffer> buffer;
		BYTE* data = NULL;
		DWORD length = 0;
		sample->ConvertToContiguousBuffer(&buffer);
		buffer->Lock(&data, NULL, &length);
		for (DWORD i = 0; i + 4 <= length; i += 4)
			left.push_back(*(const short*)(data + i));
		buffer->Unlock();
	}
	d.sound_samples = (long long)left.size();
	double product = 0, square = 1;
	for (size_t i = d.sound_rate * 11 / 1000; i < d.sound_rate * 16 / 1000 && i < left.size(); i++)
	{
		const double original = Tone((long long)i, d.sound_rate, 0);
		product += original * left[i];
		square += original * original;
	}
	d.start_gain = product / square;
	// The clicks, found again by correlation. The start time of the track counts as a shift.
	const int window = (int)d.sound_rate / 100, range = 2048, lead = (int)(first * d.sound_rate / 10000000);
	d.shift_low = 1 << 30;
	d.shift_high = -(1 << 30);
	d.correlation = 1;
	for (long long second = 1; second * d.sound_rate + range + window < d.sound_samples; second++)
	{
		double best = -2;
		int best_shift = 0;
		for (int shift = -range; shift <= range; shift++)
		{
			const size_t start = (size_t)(second * d.sound_rate + shift);
			double ab = 0, aa = 0, bb = 0;
			for (int i = 0; i < window; i++)
			{
				const double a = Tone(second * d.sound_rate + i, d.sound_rate, 0), b = left[start + i];
				ab += a * b;
				aa += a * a;
				bb += b * b;
			}
			const double c = ab / sqrt(aa * bb + 1);
			if (c > best)
			{
				best = c;
				best_shift = shift;
			}
		}
		d.shift_low		= std::min(d.shift_low, best_shift + lead);
		d.shift_high	= std::max(d.shift_high, best_shift + lead);
		d.correlation	= std::min(d.correlation, best);
	}
}

static SDecoded Decode(const std::wstring& path, const SEncSettings& s, const SPicture* picture)
{
	SDecoded d = {};
	d.psnr_min = 99;
	d.first_time = -1;
	const DWORD stream = (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM;
	{
		ComPtr<IMFSourceReader> reader;
		ComPtr<IMFMediaType> native, wanted;
		if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), NULL, &reader)) || FAILED(reader->GetNativeMediaType(stream, 0, &native)))
			return d;
		PROPVARIANT duration;
		PropVariantInit(&duration);
		reader->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &duration);
		d.duration = (long long)duration.uhVal.QuadPart;
		MFGetAttributeSize(native.Get(), MF_MT_FRAME_SIZE, &d.width, &d.height);
		// An HEVC picture is coded with 1088 rows and cut to 1080 by a window; players and this test look at the window.
		MFVideoArea area = {};
		if (SUCCEEDED(native->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, (UINT8*)&area, sizeof(area), NULL)))
		{
			printf("  coded %ux%u, window %ldx%ld\n", d.width, d.height, area.Area.cx, area.Area.cy);
			d.width		= (unsigned)area.Area.cx;
			d.height	= (unsigned)area.Area.cy;
		}
		MFCreateMediaType(&wanted);
		wanted->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
		wanted->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
		if (FAILED(reader->SetCurrentMediaType(stream, NULL, wanted.Get())))
			return d;
		d.opened = true;
		UINT32 surface_width = d.width, surface_height = d.height;
		std::vector<unsigned char> original(picture ? picture->Bytes() : 0);
		for (DWORD flags = 0; !(flags & MF_SOURCE_READERF_ENDOFSTREAM);)
		{
			LONGLONG stamp = 0;
			ComPtr<IMFSample> sample;
			if (FAILED(reader->ReadSample(stream, 0, NULL, &flags, &stamp, &sample)) || (flags & MF_SOURCE_READERF_ERROR))
				break;
			if (!d.frames || (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED))
			{
				ComPtr<IMFMediaType> type;
				reader->GetCurrentMediaType(stream, &type);
				MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &surface_width, &surface_height);
			}
			if (!sample)
				continue;
			ComPtr<IMFMediaBuffer> buffer;
			BYTE* data = NULL;
			DWORD length = 0;
			sample->ConvertToContiguousBuffer(&buffer);
			buffer->Lock(&data, NULL, &length);
			// The buffer can have more rows than the type says (HEVC), and then the chroma plane starts further down.
			const unsigned pitch = surface_width, plane = length / 3 * 2 / pitch;
			if (length % (pitch * 3) || plane < d.height)
				break;
			if (SPicture::Counter(data, pitch, d.width) != d.frames)
				d.wrong_order++;
			if (d.first_time < 0)
				d.first_time = stamp;
			d.worst_time = std::max(d.worst_time, (long long)_abs64(stamp - (LONGLONG)EncPictureTime(s, d.frames)));
			if (picture && d.width == picture->width && d.height == picture->height && d.frames % 60 == 7)
			{
				picture->Draw(d.frames, original.data());
				double error = 0;
				for (unsigned y = 0; y < d.height * 3 / 2; y++)
				{
					const unsigned char* a = data + (size_t)pitch * (y < d.height ? y : plane + y - d.height);
					const unsigned char* b = &original[(size_t)d.width * y];
					unsigned line = 0;
					for (unsigned x = 0; x < d.width; x++)
						line += (unsigned)((a[x] - b[x]) * (a[x] - b[x]));
					error += line;
				}
				d.psnr_min = std::min(d.psnr_min, error ? 10 * log10(65025.0 * d.width * d.height * 1.5 / error) : 99.0);
			}
			buffer->Unlock();
			d.frames++;
		}
	}
	if (s.audio_rate)
		DecodeSound(path, d);
	return d;
}

static void CheckDecoded(const std::wstring& path, const SEncSettings& s, const SPicture* picture, unsigned frames)
{
	const SDecoded d = Decode(path, s, picture);
	printf("  decoded: %ux%u, %u pictures, %u out of order, first %lld, worst time error %lld x 100 ns, duration %.4f s, PSNR >= %.1f dB\n",
		   d.width, d.height, d.frames, d.wrong_order, d.first_time, d.worst_time, (double)d.duration / 1e7, d.psnr_min);
	CHECK(d.opened && d.width == s.width && d.height == s.height);
	CHECK(d.frames == frames && !d.wrong_order);
	CHECK(d.first_time == 0);
	// The file counts in 1 / (1000 x rate), rounded, and corrects the rest with single ticks.
	CHECK(d.worst_time <= 500);
	CHECK(!picture || d.psnr_min > 36);
	if (!s.audio_rate)
		return;
	const long long expected = (long long)EncSamplesUpTo(s, frames);
	printf("  sound: %lld samples for %lld, shift %d..%d samples, correlation >= %.3f, gain at 11 to 16 ms %.2f\n", d.sound_samples, expected, d.shift_low, d.shift_high, d.correlation, d.start_gain);
	CHECK(d.sound_rate == s.audio_rate);
	// The fade-in over 20 ms: 0.68 in the mean of this window. Everything before 11 ms the AAC encoder destroys anyway.
	CHECK(d.start_gain > 0.5 && d.start_gain < 0.85);
	CHECK(d.sound_samples >= expected && d.sound_samples < expected + 2048);
	if (expected > 2 * (long long)s.audio_rate)
		CHECK(d.shift_low == 0 && d.shift_high == 0 && d.correlation > 0.9);
}

// One whole job with figures.
static bool Job(const SEncSettings& s, const SPicture& picture, const std::wstring& path, unsigned frames, double* peak = NULL)
{
	CSrmEncClient enc;
	const double opening = Seconds();
	if (!enc.Open(g_exe.c_str(), s, path.c_str()))
	{
		printf("  open: %s\n", enc.Error());
		return false;
	}
	HANDLE helper = OpenHelper();
	double drawing = 0;
	const double start = Seconds();
	const unsigned done = Feed(enc, s, picture, 0, frames, &drawing);
	const double helper_mib = PeakMiB(helper);
	if (peak)
		*peak = helper_mib;
	const bool good = done == frames && enc.Finish();
	const double end = Seconds();
	if (!good)
		printf("  after %u pictures: %s\n", done, enc.Error());
	printf("  %ux%u %u/%u %s: open %.2f s, %u pictures in %.2f s = %.1f fps (%.1f without drawing), %.1f Mbit/s, peak memory helper %.0f MiB, this process %.0f MiB + %u MiB shared\n",
		   s.width, s.height, s.fps_num, s.fps_den, enc.Encoder(), start - opening, frames, end - start, frames / (end - start),
		   frames / (end - start - drawing), (double)enc.BytesWritten() * 8 * s.fps_num / s.fps_den / frames / 1e6, helper_mib, PeakMiB(GetCurrentProcess()), EncMappingSize(s) >> 20);
	CHECK(!good || (enc.PicturesWritten() == frames && enc.BytesWritten() > 0));
	CHECK(WaitForSingleObject(helper, 0) == WAIT_OBJECT_0);
	CloseHandle(helper);
	return good;
}

// ---- tests: good jobs ----------------------------------------------------------------------------------------------

static void TestProbe()
{
	CSrmEncClient enc;
	SEncSettings s = Settings(1920, 1080, 60, 1);
	CHECK(enc.Probe(g_exe.c_str(), s));
	CHECK(Has(enc.Encoder(), "software H.264 (mfh264enc.dll)") && !*enc.Error());
	CHECK(NoHelperLeft());

	// What an encoder cannot do is an error with a reason, and the next probe works again.
	s = Settings(4096, 4096, 30, 1);
	CHECK(!enc.Probe(g_exe.c_str(), s) && Has(enc.Error(), "the encoder does not take this size, rate or setting: 0xC00D36B4") && enc.Result() == 0xC00D36B4);
	s = Settings(3840, 2160, 120, 1);
	CHECK(!enc.Probe(g_exe.c_str(), s) && Has(enc.Error(), "0xC00D36B4"));

	const unsigned sizes[][4] = { {320, 240, 24000, 1001}, {1280, 720, 30, 1}, {1080, 1920, 60, 1}, {2560, 1440, 120, 1}, {3840, 2160, 60, 1},
								  {4096, 2304, 24, 1}, {320, 240, 120, 1}, {1920, 1080, 4, 1} };
	for (const unsigned (&z)[4] : sizes)
		for (unsigned container = ENC_MP4; container <= ENC_FRAGMENTED_MP4; container++)
		{
			s = Settings(z[0], z[1], z[2], z[3]);
			s.container = container;
			const bool good = enc.Probe(g_exe.c_str(), s);
			printf("  software %ux%u %u/%u container %u: %s\n", z[0], z[1], z[2], z[3], container, good ? "yes" : enc.Error());
			CHECK(good);
		}
	for (unsigned rate : {44100u, 48000u})
		for (unsigned kbps : {96u, 128u, 160u, 192u})
		{
			s = Settings(1280, 720, 60, 1, rate);
			s.audio_kbps = kbps;
			CHECK(enc.Probe(g_exe.c_str(), s));
		}
	// Hardware depends on the PC: the result is printed, and a "yes" must not be the silent fallback.
	for (unsigned codec = ENC_H264; codec <= ENC_HEVC; codec++)
		for (unsigned i = 0; i < 5; i++)
		{
			s = Settings(sizes[i][0], sizes[i][1], sizes[i][2], sizes[i][3]);
			s.codec = codec;
			s.hardware = 1;
			const bool good = enc.Probe(g_exe.c_str(), s);
			printf("  hardware codec %u %ux%u: %s\n", codec, s.width, s.height, good ? enc.Encoder() : enc.Error());
			CHECK(good ? !strncmp(enc.Encoder(), "hardware ", 9) : *enc.Error() != 0);
		}
	CHECK(NoHelperLeft());
}

static void Test1080()
{
	const SPicture picture(1920, 1080);
	const unsigned rates[][2] = { {60, 1}, {60000, 1001} };
	for (const unsigned (&rate)[2] : rates)
	{
		const std::wstring path = Target(L"a1080.mp4");
		const SEncSettings s = Settings(1920, 1080, rate[0], rate[1]);
		CHECK(Job(s, picture, path, 300));
		CHECK(!Exists(Part(path)));
		CheckDecoded(path, s, &picture, 300);
		// BT.709 primaries, transfer and matrix, limited range
		std::vector<char> bytes;
		const char tags[] = "colrnclx\0\1\0\1\0\1\0";
		CHECK(ReadAll(path, bytes) && std::search(bytes.begin(), bytes.end(), tags, tags + sizeof(tags) - 1) != bytes.end());
		DeleteFileW(path.c_str());
	}
}

static void Test2160()
{
	const std::wstring path = Target(L"a2160.mp4");
	const SEncSettings s = Settings(3840, 2160, 60, 1);
	{
		const SPicture picture(3840, 2160);
		double peak = 0;
		CHECK(Job(s, picture, path, 120, &peak));
		// 470 MiB. Without the frame pool or without low latency mode (S3) it is more than 1600 MiB and nothing else shows it.
		CHECK(peak > 100 && peak < 700);
	}
	CheckDecoded(path, s, NULL, 120);
	DeleteFileW(path.c_str());
}

static void TestHardware()
{
	const SPicture picture(1920, 1080);
	for (unsigned codec = ENC_H264; codec <= ENC_HEVC; codec++)
		for (unsigned mode = ENC_MEAN_BITRATE; mode <= ENC_QUALITY; mode++)
		{
			SEncSettings s = Settings(1920, 1080, 60, 1);
			s.codec = codec;
			s.hardware = 1;
			s.rate_mode = mode;
			s.bitrate_kbps = 40000;
			CSrmEncClient enc;
			if (!enc.Probe(g_exe.c_str(), s))
			{
				printf("  not on this PC: %s\n", enc.Error());
				continue;
			}
			const std::wstring path = Target(L"hw.mp4");
			CHECK(Job(s, picture, path, 300));
			CheckDecoded(path, s, &picture, 300);
			DeleteFileW(path.c_str());
		}
}

// Other rates, sizes, containers and switches; no sound track; a name that is not ASCII; a stride; big sound pieces.
static void TestVariants()
{
	const SPicture picture(1280, 720);
	CSrmEncClient enc;

	SEncSettings s = Settings(1280, 720, 24000, 1001, 44100);
	s.container = ENC_FRAGMENTED_MP4;
	s.profile = 77;
	std::wstring path = Target(L"\x0417\x043E\x043D\x0430 \x00FC 1.mp4");
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && Feed(enc, s, picture, 0, 120) == 120 && enc.Finish());
	CheckDecoded(path, s, &picture, 120);
	DeleteFileW(path.c_str());

	s = Settings(1280, 720, 30, 1, 0);
	s.rate_mode = ENC_MEAN_BITRATE;
	s.bitrate_kbps = 10000;
	path = Target(L"silent.mp4");
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()));
	std::vector<unsigned char> frame(picture.Bytes()), wide((size_t)1300 * 1080, (unsigned char)0xEE);
	bool good = true;
	for (unsigned n = 0; good && n < 150; n++)
	{
		picture.Draw(n, frame.data());
		for (unsigned y = 0; y < 1080; y++)
			memcpy(&wide[(size_t)1300 * y], &frame[(size_t)1280 * y], 1280);
		good = enc.Video(wide.data(), 1300, n);
	}
	CHECK(good && enc.Finish());
	printf("  mean bit rate %.1f of 10.0 Mbit/s\n", (double)enc.BytesWritten() * 8 / 5 / 1e6);
	CHECK(enc.BytesWritten() * 8 / 5 > 5000000 && enc.BytesWritten() * 8 / 5 < 16000000);
	CheckDecoded(path, s, NULL, 150);
	DeleteFileW(path.c_str());

	// One second and a half of sound at a time, and more at the end than there are pictures.
	s = Settings(1280, 720, 60, 1);
	path = Target(L"pieces.mp4");
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()));
	std::vector<short> sound(72000 * 2);
	good = true;
	for (unsigned n = 0; good && n < 270; n++)
	{
		if (n % 90 == 0)
		{
			for (unsigned i = 0; i < 72000; i++)
				sound[i * 2] = sound[i * 2 + 1] = Tone((long long)n * 800 + i, 48000, 0);
			good = enc.Audio(sound.data(), 72000);
		}
		picture.Draw(n, frame.data());
		good = good && enc.Video(frame.data(), 1280, n);
	}
	CHECK(good && enc.Audio(sound.data(), 48000) && enc.Finish());
	CheckDecoded(path, s, &picture, 270);
	DeleteFileW(path.c_str());
}

static void TestTwoJobs()
{
	const SPicture picture(1280, 720), little(640, 480);
	const SEncSettings s = Settings(1280, 720, 60, 1), other = Settings(640, 480, 30, 1, 44100);
	CSrmEncClient enc;
	const std::wstring a = Target(L"one.mp4"), b = Target(L"two.mp4");
	CHECK(enc.Open(g_exe.c_str(), s, a.c_str()) && Feed(enc, s, picture, 0, 90) == 90);
	// A call in the wrong place does not harm the job that runs.
	CHECK(!enc.Open(g_exe.c_str(), other, b.c_str()) && Has(enc.Error(), "open already") && enc.IsOpen());
	CHECK(!enc.Probe(g_exe.c_str(), other) && enc.IsOpen());
	CHECK(enc.Finish() && !enc.IsOpen() && !*enc.Error());
	CHECK(!enc.Finish());
	CHECK(enc.Open(g_exe.c_str(), other, b.c_str()) && Feed(enc, other, little, 0, 100) == 100 && enc.Finish());
	CHECK(enc.PicturesWritten() == 100);
	CheckDecoded(a, s, &picture, 90);
	CheckDecoded(b, other, &little, 100);
	CHECK(NoHelperLeft());
	DeleteFileW(a.c_str());
	DeleteFileW(b.c_str());
}

// ---- tests: the end of a job in the middle -------------------------------------------------------------------------

static void TestCancel()
{
	const SPicture picture(1920, 1080);
	const SEncSettings s = Settings(1920, 1080, 60, 1);
	const std::wstring path = Target(L"cancel.mp4");
	CSrmEncClient enc;
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && Feed(enc, s, picture, 0, 77) == 77);
	CHECK(Exists(Part(path)) && !Exists(path));
	double start = Seconds();
	CHECK(enc.Finish());
	printf("  finish in %.2f s\n", Seconds() - start);
	CheckDecoded(path, s, &picture, 77);
	DeleteFileW(path.c_str());

	// Before the first picture there is nothing to keep.
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && !enc.Finish() && Has(enc.Error(), "no picture was written"));
	CHECK(!Exists(path) && !Exists(Part(path)) && NoHelperLeft());

	// Abort drops the file.
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && Feed(enc, s, picture, 0, 30) == 30);
	start = Seconds();
	enc.Abort();
	CHECK(Seconds() - start < 2.5);
	CHECK(!enc.IsOpen() && !Exists(path) && !Exists(Part(path)) && NoHelperLeft());
}

static void TestKilled()
{
	const SPicture picture(1920, 1080);
	const std::wstring path = Target(L"killed.mp4");
	for (unsigned container = ENC_MP4; container <= ENC_FRAGMENTED_MP4; container++)
	{
		SEncSettings s = Settings(1920, 1080, 60, 1);
		s.container = container;
		CSrmEncClient enc;
		CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && Feed(enc, s, picture, 0, 200) == 200);
		HANDLE helper = OpenHelper();
		CHECK(helper != NULL);
		TerminateProcess(helper, 0x77);
		CloseHandle(helper);
		const double start = Seconds();
		const unsigned done = Feed(enc, s, picture, 200, 300);
		printf("  %u more pictures, then after %.2f s: %s\n", done - 200, Seconds() - start, enc.Error());
		CHECK(done < 204 && Seconds() - start < 2 && Has(enc.Error(), "ended by itself (code 0x00000077)"));
		CHECK(!enc.IsOpen() && !enc.Video(NULL, 0, 0) && !enc.Finish());
		CHECK(Exists(Part(path)) && !Exists(path));
		const SDecoded d = Decode(Part(path), s, NULL);
		printf("  the part file: %s, %u pictures\n", d.opened ? "opens" : "does not open", d.frames);
		CHECK(container == ENC_MP4 || (d.frames > 60 && !d.wrong_order));
		CHECK(DeleteFileW(Part(path).c_str()));
	}

	const SEncSettings s = Settings(1920, 1080, 60, 1);
	CSrmEncClient enc;
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && Feed(enc, s, picture, 0, 5) == 5);
	HANDLE helper = OpenHelper();
	TerminateProcess(helper, 1);
	CloseHandle(helper);
	CHECK(!enc.Finish() && Has(enc.Error(), "ended by itself"));
	DeleteFileW(Part(path).c_str());
}

static void TestSuspended()
{
	const SPicture picture(1280, 720);
	const SEncSettings s = Settings(1280, 720, 60, 1);
	const std::wstring path = Target(L"stuck.mp4");
	CSrmEncClient enc;
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && Feed(enc, s, picture, 0, 20) == 20);
	HANDLE helper = OpenHelper();
	Suspend(helper);
	double start = Seconds();
	const unsigned done = Feed(enc, s, picture, 20, 100);
	double taken = Seconds() - start;
	printf("  real limit: %u more pictures, then after %.2f s: %s\n", done - 20, taken, enc.Error());
	CHECK(done < 24 && taken > 9.5 && taken < 11.5 && Has(enc.Error(), "does not answer (no room for a picture)"));
	CHECK(WaitForSingleObject(helper, 0) == WAIT_OBJECT_0);			// the client has ended it
	CloseHandle(helper);
	CHECK(DeleteFileW(Part(path).c_str()));

	// The other waits, with short limits.
	enc.SetLimits(700, 1500);
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && Feed(enc, s, picture, 0, 20) == 20);
	helper = OpenHelper();
	Suspend(helper);
	start = Seconds();
	CHECK(!enc.Finish() && Has(enc.Error(), "does not answer (closing the file)"));
	taken = Seconds() - start;
	CHECK(taken > 1.4 && taken < 3);
	CloseHandle(helper);
	DeleteFileW(Part(path).c_str());

	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && Feed(enc, s, picture, 0, 20) == 20);
	helper = OpenHelper();
	Suspend(helper);
	start = Seconds();
	enc.Abort();
	taken = Seconds() - start;
	printf("  abort of a stuck helper: %.2f s\n", taken);
	CHECK(taken < 4.5 && !enc.IsOpen() && NoHelperLeft());
	CHECK(!Exists(Part(path)) && !Exists(path));
	CloseHandle(helper);
}

// The polled forms: no call waits, also when the helper is stuck or dead.
static EEncPoll Ask(CSrmEncClient& enc, EEncPoll (CSrmEncClient::*what)(), double& longest)
{
	for (;;)
	{
		const double start = Seconds();
		const EEncPoll answer = (enc.*what)();
		longest = std::max(longest, Seconds() - start);
		if (answer != ENC_POLL_WAIT)
			return answer;
		Sleep(1);
	}
}

static void TestPolled()
{
	const SPicture picture(1280, 720);
	const SEncSettings s = Settings(1280, 720, 60, 1);
	const std::wstring path = Target(L"polled.mp4");
	CSrmEncClient enc;
	double longest = 0, room = 0;
	CHECK(enc.Room() == ENC_POLL_FAILED && enc.Opened() == ENC_POLL_FAILED && !enc.FinishStart() && enc.Finished() == ENC_POLL_FAILED);
	CHECK(enc.OpenStart(g_exe.c_str(), s, path.c_str()) && !enc.OpenStart(g_exe.c_str(), s, path.c_str()) && Has(enc.Error(), "open already"));
	CHECK(Ask(enc, &CSrmEncClient::Opened, longest) == ENC_POLL_DONE && enc.IsOpen() && *enc.Encoder());
	bool good = true;
	for (unsigned n = 0; good && n < 300; n++)
	{
		good = Ask(enc, &CSrmEncClient::Room, longest) == ENC_POLL_DONE;
		const double start = Seconds();
		good = good && Feed(enc, s, picture, n, n + 1) == n + 1;
		room = std::max(room, Seconds() - start);
	}
	CHECK(good && enc.FinishStart());
	CHECK(Ask(enc, &CSrmEncClient::Finished, longest) == ENC_POLL_DONE && !enc.IsOpen() && NoHelperLeft());
	printf("  longest question %.1f ms, longest picture after it %.1f ms\n", longest * 1000, room * 1000);
	CHECK(longest < 0.5 && room < 0.1);
	CheckDecoded(path, s, &picture, 300);
	DeleteFileW(path.c_str());

	// Stuck: Room says WAIT until its limit, then why. Dead: at once.
	for (int dead = 0; dead < 2; dead++)
	{
		enc.SetLimits(1000, 1500);
		CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && Feed(enc, s, picture, 0, 20) == 20);
		HANDLE helper = OpenHelper();
		dead ? (void)TerminateProcess(helper, 0x77) : Suspend(helper);
		if (dead)
			WaitForSingleObject(helper, 2000);
		const double start = Seconds();
		unsigned n = 20;
		while (n < 100 && Ask(enc, &CSrmEncClient::Room, longest) == ENC_POLL_DONE && Feed(enc, s, picture, n, n + 1) == n + 1)
			n++;
		const double taken = Seconds() - start;
		printf("  %s: %u more pictures, then after %.2f s: %s\n", dead ? "dead" : "stuck", n - 20, taken, enc.Error());
		CHECK(n < 24 && (dead ? taken < 0.5 && Has(enc.Error(), "ended by itself") : taken > 0.9 && taken < 2 && Has(enc.Error(), "no room for a picture")));
		CloseHandle(helper);
		CHECK(!enc.IsOpen() && NoHelperLeft() && DeleteFileW(Part(path).c_str()));
	}

	// A job that ends while the file is being opened leaves nothing, whenever it comes.
	enc.SetLimits(10000, 60000);
	int left = 0;
	for (int i = 0; i < 12; i++)
	{
		CHECK(enc.OpenStart(g_exe.c_str(), s, path.c_str()));
		Sleep(i * 25);
		enc.Abort();
		left += Exists(Part(path)) || Exists(path);
		DeleteFileW(Part(path).c_str());
	}
	printf("  %d of 12 jobs that end while the file opens leave one\n", left);
	CHECK(!left && NoHelperLeft());
	// But the file of an earlier job stays, also when nobody waits for the refusal.
	Put(Part(path), "old", 3);
	CHECK(enc.OpenStart(g_exe.c_str(), s, path.c_str()));
	enc.Abort();
	CHECK(Exists(Part(path)));
	CHECK(!enc.Open(g_exe.c_str(), s, path.c_str()) && Has(enc.Error(), "already there") && Exists(Part(path)));
	DeleteFileW(Part(path).c_str());

	// Finish with a limit of its own, also when the file is being closed already: a stuck helper holds nobody for a minute.
	for (int closing = 0; closing < 2; closing++)
	{
		CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && Feed(enc, s, picture, 0, 20) == 20);
		HANDLE helper = OpenHelper();
		Suspend(helper);
		CHECK(!closing || enc.FinishStart());
		const double start = Seconds();
		CHECK(!enc.Finish(1000) && Has(enc.Error(), "does not answer"));
		CHECK(Seconds() - start < 2 && !enc.IsOpen() && Exists(Part(path)));
		CloseHandle(helper);
		DeleteFileW(Part(path).c_str());
	}
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && Feed(enc, s, picture, 0, 20) == 20 && enc.FinishStart() && enc.Finish(5000) && Exists(path));
	DeleteFileW(path.c_str());
}

// The role "game": opens a job and writes until it is ended from outside.
static int PlayGame(const wchar_t* path)
{
	const SPicture picture(1280, 720);
	const SEncSettings s = Settings(1280, 720, 60, 1);
	CSrmEncClient enc;
	if (!enc.Open(g_exe.c_str(), s, path))
		return 1;
	Feed(enc, s, picture, 0, 1000000);
	return 2;
}

static void GameDies(bool stuck)
{
	const std::wstring path = Target(L"orphan.mp4");
	std::wstring line = L"\"" + g_self + L"\" game \"" + path + L"\"";
	STARTUPINFOW info = { sizeof(info) };
	PROCESS_INFORMATION game = {};
	CHECK(CreateProcessW(g_self.c_str(), &line[0], NULL, NULL, FALSE, 0, NULL, NULL, &info, &game));
	HANDLE helper = NULL;
	for (int i = 0; i < 100 && !(helper && Exists(Part(path))); i++)
	{
		Sleep(50);
		if (!helper)
			helper = OpenHelper(game.dwProcessId);
	}
	CHECK(helper != NULL);
	Sleep(500);
	if (stuck)
		Suspend(helper);
	TerminateProcess(game.hProcess, 9);
	const double start = Seconds();
	CHECK(WaitForSingleObject(helper, 5000) == WAIT_OBJECT_0);
	printf("  the %shelper ended %.3f s after the game\n", stuck ? "suspended " : "", Seconds() - start);
	TerminateProcess(helper, 1);
	WaitForSingleObject(helper, 5000);
	CloseHandle(helper);
	CloseHandle(game.hThread);
	CloseHandle(game.hProcess);
	CHECK(DeleteFileW(Part(path).c_str()));
}

static void TestGameDies()
{
	GameDies(false);
	GameDies(true);
}

// ---- tests: wrong input --------------------------------------------------------------------------------------------

static void TestPaths()
{
	CSrmEncClient enc;
	const SEncSettings s = Settings(320, 240, 30, 1);
	const std::wstring outside = g_folder.substr(0, g_folder.size() - wcslen(L"renders\\"));
	CreateDirectoryW(Target(L"folder.mp4").c_str(), NULL);
	CreateDirectoryW(Target(L"p.part.mp4").c_str(), NULL);
	Put(Target(L"there.mp4"));
	const std::wstring taken = Target(L"busy.part.mp4");
	HANDLE busy = CreateFileW(taken.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);

	const struct { std::wstring path; const char* text; } cases[] = {
		{L"", "empty"},
		{L"a.mp4", "not a full path"},
		{L"\\a.mp4", "not a full path"},
		{L"C:a.mp4", "not a full path"},
		{L"\\\\?\\" + Target(L"a.mp4"), "not a full path"},
		{L"\\\\.\\pipe\\demos\\renders\\a.mp4", "not a full path"},
		{Target(L"folder.mp4"), "is a folder"},
		{Target(L"folder.mp4\\"), "is a folder"},
		{g_folder, "is a folder"},
		{Target(L"p.mp4"), "there is a folder with the name"},
		{Target(L"there.mp4"), "already there"},
		{Target(L"a:b.mp4"), "':' is not allowed"},
		{Target(L"a.mp4:b.mp4"), "':' is not allowed"},
		{Target(L"a.exe"), "must end in .mp4"},
		{Target(L".mp4"), "must end in .mp4"},
		{outside + L"a.mp4", "must lie in demos\\renders"},
		{Target(L"..\\a.mp4"), "must lie in demos\\renders"},
		{Target(L"..\\..\\..\\a.mp4"), "must lie in demos\\renders"},
		{Target(L"missing\\a.mp4"), "does not exist"},
		{L"Q:\\demos\\renders\\a.mp4", "does not exist"},
		{Target(std::wstring(255, L'x') + L".mp4"), "too long"},
		{L"C:\\demos\\renders\\" + std::wstring(600, L'x') + L".mp4", "too long"},
		{Target(L"a?b.mp4"), "cannot create the file: 0x8007007B"},
		{Target(L"busy.mp4"), "an unfinished video with this name (.part.mp4) is already there"},
	};
	for (const auto& c : cases)
	{
		const double start = Seconds();
		CHECK(!enc.Open(g_exe.c_str(), s, c.path.c_str()) && Has(enc.Error(), c.text));
		CHECK(Seconds() - start < 5 && !enc.IsOpen());
	}
	CHECK(!enc.Open(g_exe.c_str(), s, NULL) && Has(enc.Error(), "empty"));
	CloseHandle(busy);
	DeleteFileW(taken.c_str());
	DeleteFileW(Target(L"there.mp4").c_str());
	RemoveDirectoryW(Target(L"folder.mp4").c_str());
	RemoveDirectoryW(Target(L"p.part.mp4").c_str());

	// A part file of an earlier crash may be a video that can be played: it is never touched, whatever the settings.
	const SPicture picture(320, 240);
	const std::wstring path = Target(L"again.mp4");
	const SEncSettings refused = Settings(4096, 4096, 30, 1);
	std::vector<char> bytes;
	Put(Part(path), "old", 3);
	CHECK(!enc.Open(g_exe.c_str(), s, path.c_str()) && Has(enc.Error(), "unfinished video"));
	CHECK(!enc.Open(g_exe.c_str(), refused, path.c_str()) && Has(enc.Error(), "unfinished video"));
	enc.Abort();
	CHECK(ReadAll(Part(path), bytes) && bytes.size() == 3 && !memcmp(bytes.data(), "old", 3));
	DeleteFileW(Part(path).c_str());
	// Settings that only the encoder refuses leave nothing behind.
	CHECK(!enc.Open(g_exe.c_str(), refused, path.c_str()) && Has(enc.Error(), "0xC00D36B4") && !Exists(Part(path)));

	// A file that appears during the job is not overwritten.
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && Feed(enc, s, picture, 0, 10) == 10);
	Put(path);
	CHECK(!enc.Finish() && Has(enc.Error(), "cannot rename the .part.mp4 file: 0x800700B7"));
	CHECK(Decode(Part(path), s, NULL).frames == 10);
	DeleteFileW(Part(path).c_str());
	DeleteFileW(path.c_str());
	CHECK(NoHelperLeft());
}

static void TestExe()
{
	CSrmEncClient enc;
	const SEncSettings s = Settings(320, 240, 30, 1);
	const std::wstring path = Target(L"a.mp4"), bad = g_folder + L"bad.exe";
	CHECK(!enc.Open((g_folder + L"srm_encode.exe").c_str(), s, path.c_str()) && Has(enc.Error(), "srm_encode.exe is missing"));
	CHECK(!enc.Probe(g_folder.c_str(), s) && Has(enc.Error(), "is missing"));
	CHECK(!enc.Probe(NULL, s) && Has(enc.Error(), "is missing"));

	Put(bad, "this is no program", 18);
	CHECK(!enc.Probe(bad.c_str(), s) && Has(enc.Error(), "cannot be started (Windows error "));

	// Windows N: a copy that looks for a Media Foundation that is not there.
	std::vector<char> bytes;
	const wchar_t name[] = L"mfplat.dll";
	const char* key = (const char*)name;
	CHECK(ReadAll(g_exe, bytes));
	const auto at = std::search(bytes.begin(), bytes.end(), key, key + sizeof(name));
	CHECK(at != bytes.end());
	if (at != bytes.end())
	{
		at[4] = 'X';
		Put(bad, bytes.data(), bytes.size());
		CHECK(!enc.Probe(bad.c_str(), s) && Has(enc.Error(), "Media Foundation is not installed (Windows N"));
		printf("  %s, 0x%08X\n", enc.Error(), enc.Result());
	}
	for (int i = 0; i < 40 && !DeleteFileW(bad.c_str()); i++)
		Sleep(50);
	CHECK(NoHelperLeft() && !Exists(path) && !Exists(Part(path)));
}

static void TestSettings()
{
	CSrmEncClient enc;
	typedef void (*TChange)(SEncSettings&);
	const struct { TChange change; const char* text; } cases[] = {
		{[](SEncSettings& s) { s.width = 0; }, "picture size"},
		{[](SEncSettings& s) { s.width = 1922; }, "picture size"},
		{[](SEncSettings& s) { s.width = 0x80000000u; }, "picture size"},
		{[](SEncSettings& s) { s.height = 1081; }, "picture size"},
		{[](SEncSettings& s) { s.height = 4098; }, "picture size"},
		{[](SEncSettings& s) { s.fps_den = 0; }, "frame rate"},
		{[](SEncSettings& s) { s.fps_num = 3; }, "frame rate"},
		{[](SEncSettings& s) { s.fps_num = 0xFFFFFFFFu; s.fps_den = 0xFFFFFFFu; }, "frame rate"},
		{[](SEncSettings& s) { s.codec = 3; }, "codec"},
		{[](SEncSettings& s) { s.codec = ENC_HEVC; }, "hardware encoders only"},
		{[](SEncSettings& s) { s.hardware = 2; }, "encoder choice"},
		{[](SEncSettings& s) { s.container = 0; }, "container"},
		{[](SEncSettings& s) { s.rate_mode = 0; }, "rate control"},
		{[](SEncSettings& s) { s.qp = 51; }, "QP"},
		{[](SEncSettings& s) { s.rate_mode = ENC_MEAN_BITRATE; s.bitrate_kbps = 0xFFFFFFFFu; }, "bit rate"},
		{[](SEncSettings& s) { s.gop_frames = 0; }, "key frame"},
		{[](SEncSettings& s) { s.profile = 110; }, "profile"},
		{[](SEncSettings& s) { s.audio_rate = 96000; }, "sound rate"},
		{[](SEncSettings& s) { s.audio_kbps = 256; }, "sound bit rate"},
	};
	for (const auto& c : cases)
	{
		SEncSettings s = Settings(1920, 1080, 60, 1);
		c.change(s);
		CHECK(!enc.Probe(g_exe.c_str(), s) && Has(enc.Error(), c.text));
	}

	// Calls in the wrong order.
	const SEncSettings s = Settings(320, 240, 30, 1);
	const std::wstring path = Target(L"order.mp4");
	std::vector<unsigned char> frame(320 * 240 * 3 / 2);
	std::vector<short> sound(200000);
	CHECK(!enc.Audio(sound.data(), 1600) && !enc.Video(frame.data(), 320, 0) && !enc.Finish());
	enc.Abort();
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && !enc.Video(frame.data(), 320, 0) && Has(enc.Error(), "sound of this picture is missing"));
	CHECK(DeleteFileW(Part(path).c_str()));
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && enc.Audio(sound.data(), 1600) && !enc.Video(frame.data(), 320, 1) && Has(enc.Error(), "in order"));
	CHECK(DeleteFileW(Part(path).c_str()));
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && enc.Audio(sound.data(), 96000) && !enc.Audio(sound.data(), 1) && Has(enc.Error(), "too far ahead"));
	CHECK(DeleteFileW(Part(path).c_str()));
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && !enc.Audio(sound.data(), 0xFFFFFFFFu) && Has(enc.Error(), "too far ahead"));
	CHECK(DeleteFileW(Part(path).c_str()));
	CHECK(enc.Open(g_exe.c_str(), s, path.c_str()) && enc.Audio(sound.data(), 1600) && !enc.Video(frame.data(), 319, 0));
	CHECK(DeleteFileW(Part(path).c_str()));
	CHECK(NoHelperLeft());

	// The maths of both processes, far behind every real length.
	const SEncSettings ntsc = Settings(320, 240, 60000, 1001);
	CHECK(EncPictureTime(ntsc, 60000) == 10010000000ull && EncPictureTime(ntsc, 1) == 166833 && EncPictureTime(ntsc, 2) == 333667);
	CHECK(EncPictureTime(ntsc, 60000ull * 1000000 + 1) == 10010000000ull * 1000000 + 166833);
	CHECK(EncSamplesUpTo(ntsc, 1) == 800 && EncSamplesUpTo(ntsc, 5) == 4004 && EncSamplesUpTo(ntsc, 60000ull * 1000000) == 48048000ull * 1000000);
}

// ---- tests: a broken game ------------------------------------------------------------------------------------------

// The protocol by hand, so that it can be broken.
struct SRaw
{
	HANDLE			mapping, events[4], process;		// command, reply, data, room
	unsigned char*	view;
	SEncBlock*		block;

	// end: something to wait for in place of the process of the game
	explicit SRaw(unsigned size, const wchar_t* arguments = NULL, unsigned magic = kEncMagic, HANDLE end = GetCurrentProcess())
	{
		SECURITY_ATTRIBUTES inherit = { sizeof(inherit), NULL, TRUE };
		mapping	= CreateFileMappingW(INVALID_HANDLE_VALUE, &inherit, PAGE_READWRITE, 0, size, NULL);
		view	= (unsigned char*)MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0);
		block	= (SEncBlock*)view;
		for (HANDLE& event : events)
			event = CreateEventW(&inherit, FALSE, FALSE, NULL);
		HANDLE game = NULL;
		DuplicateHandle(GetCurrentProcess(), end, GetCurrentProcess(), &game, SYNCHRONIZE, TRUE, 0);
		block->magic	= magic;
		block->version	= kEncVersion;
		block->size		= size;
		wchar_t line[200];
		if (arguments)
			swprintf_s(line, L"x %s", arguments);
		else
			swprintf_s(line, L"x %lx %lx %lx %lx %lx %lx", HandleToUlong(mapping), HandleToUlong(events[0]), HandleToUlong(events[1]),
					   HandleToUlong(events[2]), HandleToUlong(events[3]), HandleToUlong(game));
		STARTUPINFOW info = { sizeof(info) };
		PROCESS_INFORMATION started = {};
		CreateProcessW(g_exe.c_str(), line, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &info, &started);
		CloseHandle(started.hThread);
		CloseHandle(game);
		process = started.hProcess;
	}
	~SRaw()
	{
		TerminateProcess(process, 1);
		WaitForSingleObject(process, 5000);
		CloseHandle(process);
		UnmapViewOfFile(view);
		CloseHandle(mapping);
		for (HANDLE event : events)
			CloseHandle(event);
	}
	// 1: good, 0: refused, -1: no answer, -2: the helper ended
	int Command(unsigned cmd)
	{
		block->cmd = cmd;
		const long seq = InterlockedIncrement(&block->cmd_seq);
		SetEvent(events[0]);
		HANDLE both[2] = { events[1], process };
		for (;;)
		{
			const DWORD result = WaitForMultipleObjects(2, both, FALSE, 20000);
			if (block->reply_seq == seq)
				return block->result == ENC_OK ? 1 : 0;
			if (result != WAIT_OBJECT_0)
				return result == WAIT_TIMEOUT ? -1 : -2;
		}
	}
	bool Fails()										// the helper reports an error without being asked
	{
		for (int i = 0; i < 100 && block->result == ENC_OK; i++)
			WaitForSingleObject(events[3], 50);
		return block->result != ENC_OK;
	}
	int Exit()
	{
		DWORD code = 0;
		return WaitForSingleObject(process, 10000) == WAIT_OBJECT_0 && GetExitCodeProcess(process, &code) ? (int)code : -1;
	}
};

static void TestBrokenGame()
{
	const SEncSettings s = Settings(320, 240, 30, 1);
	const unsigned size = EncMappingSize(s);
	const std::wstring path = Target(L"raw.mp4");
	const auto open = [&](SRaw& raw) {
		DeleteFileW(Part(path).c_str());				// of the case before
		raw.block->settings = s;
		wcscpy_s(raw.block->path, path.c_str());
		return raw.Command(ENC_CMD_OPEN) == 1;
	};
	const auto slot0 = [&](SRaw& raw) { return (SEncSlot*)(raw.view + EncSlotOffset(s, 0)); };
	const auto sound = [&](SRaw& raw) { return (SEncAudio*)(raw.view + EncAudioOffset(s)); };
	const auto fill = [&](SRaw& raw, unsigned index, long long samples) {
		sound(raw)->written = samples;
		slot0(raw)->index = index;
		InterlockedExchange(&slot0(raw)->state, ENC_SLOT_FILLED);
		SetEvent(raw.events[2]);
	};

	for (const wchar_t* arguments : {L"", L"1 2 3 4 5", L"1 2 3 4 5 6 7", L"x y z 1 2 3", L"ffffffff ffffffff ffffffff ffffffff ffffffff ffffffff",
									 L"123456789abcdef0 4 4 4 4 4", L"7ffffff0 7ffffff4 7ffffff8 7ffffffc 7fffffe0 7fffffe4"})
	{
		SRaw raw(size, arguments);
		const int code = raw.Exit();
		CHECK(code == 2 || code == 3);
	}
	{
		SRaw raw(size, NULL, 0x12345678);
		CHECK(raw.Exit() == 2);
	}
	{
		// The watch of the helper itself, without the job object of the client.
		HANDLE end = CreateEventW(NULL, TRUE, FALSE, NULL);
		SRaw raw(size, NULL, kEncMagic, end);
		CHECK(open(raw));
		SetEvent(end);
		CHECK(raw.Exit() == 3);
		CloseHandle(end);
	}
	{
		SRaw raw(size);
		CHECK(open(raw) && raw.Command(99) == 0 && Has(raw.block->error, "unknown command"));
		CHECK(raw.Command(ENC_CMD_QUIT) == -2 && raw.Exit() == 0);
	}
	{
		SRaw raw(size);
		raw.block->version = 2;
		CHECK(raw.Command(ENC_CMD_PROBE) == 0 && Has(raw.block->error, "does not belong to this version"));
		CHECK(raw.Command(ENC_CMD_ABORT) == 0 && raw.Command(ENC_CMD_QUIT) == -2);
	}
	{
		SRaw raw(size);
		CHECK(raw.Command(ENC_CMD_FINISH) == 0 && Has(raw.block->error, "no open file"));
	}
	{
		SRaw raw(size);
		CHECK(raw.Command(ENC_CMD_OPEN) == 0 && Has(raw.block->error, "picture size"));		// all settings zero
	}
	{
		// The block claims more memory than there is.
		SRaw raw(size);
		raw.block->size = 0xFFFFFFFFu;
		raw.block->settings = Settings(4096, 2304, 30, 1);
		wcscpy_s(raw.block->path, path.c_str());
		CHECK(raw.Command(ENC_CMD_OPEN) == 0 && Has(raw.block->error, "shared memory is too small"));
	}
	{
		SRaw raw(size);
		raw.block->settings = s;
		for (wchar_t& c : raw.block->path)			// no end
			c = L'a';
		CHECK(raw.Command(ENC_CMD_OPEN) == 0 && Has(raw.block->error, "too long"));
	}
	{
		SRaw raw(size);
		CHECK(open(raw));
		fill(raw, 5, 1600);
		CHECK(raw.Fails() && Has(raw.block->error, "in order") && raw.Command(ENC_CMD_FINISH) == 0 && Has(raw.block->error, "in order"));
	}
	for (const long long samples : {0ll, 1599ll, 96001ll, -1ll, 0x7FFFFFFFFFFFFFFFll})
	{
		SRaw raw(size);
		CHECK(open(raw));
		fill(raw, 0, samples);
		CHECK(raw.Fails() && Has(raw.block->error, "the sound does not fit the pictures"));
	}
	{
		// The settings change under a job, a slot has an unknown state: the helper works with its copy.
		SRaw raw(size);
		CHECK(open(raw));
		memset(&raw.block->settings, 0xFF, sizeof(raw.block->settings));
		slot0(raw)->state = 77;
		SetEvent(raw.events[2]);
		Sleep(100);
		CHECK(raw.block->result == ENC_OK && slot0(raw)->state == 77);
		fill(raw, 0, 1600);
		CHECK(raw.Command(ENC_CMD_FINISH) == 1 && raw.block->frames_written == 1 && sound(raw)->read == 1600 && slot0(raw)->state == ENC_SLOT_FREE);
		CHECK(Exists(path));
		DeleteFileW(path.c_str());
	}
	{
		// Several commands in one process: probe, two files, an open in an open job.
		SRaw raw(size);
		raw.block->settings = s;
		CHECK(raw.Command(ENC_CMD_PROBE) == 1 && strstr(raw.block->encoder, "software"));
		for (int i = 0; i < 2; i++)
		{
			CHECK(open(raw));
			fill(raw, 0, 1600);
			CHECK(raw.Command(ENC_CMD_FINISH) == 1 && Exists(path));
			DeleteFileW(path.c_str());
		}
		CHECK(open(raw) && raw.Command(ENC_CMD_OPEN) == 0 && Has(raw.block->error, "open already"));
	}
	DeleteFileW(Part(path).c_str());
	CHECK(NoHelperLeft());
}

// ---- tests: a broken helper ----------------------------------------------------------------------------------------

// The role of the helper, by the number in SRM_FAKE_HELPER.
static int FakeHelper(int mode, char** argv)
{
	HANDLE handles[6];
	for (int i = 0; i < 6; i++)
		handles[i] = LongToHandle((long)strtoul(argv[i + 1], NULL, 16));
	unsigned char* view = (unsigned char*)MapViewOfFile(handles[0], FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 0);
	SEncBlock* block = (SEncBlock*)view;
	WaitForSingleObject(handles[1], 5000);
	const SEncSettings s = block->settings;
	const auto reply = [&] { InterlockedExchange(&block->reply_seq, block->cmd_seq); SetEvent(handles[2]); };
	switch (mode)
	{
	case 1:												// gone at once
		return 5;
	case 2:												// silent
		Sleep(INFINITE);
		return 0;
	case 3:												// wakes the client all the time and answers something else
		for (;;)
		{
			block->reply_seq = block->cmd_seq + 1;
			SetEvent(handles[2]);
			SetEvent(handles[4]);
		}
	case 4:												// rubbish everywhere, then an error
		memset(view, 0xFF, kEncBlockSize);
		InterlockedExchange(&block->reply_seq, 1);
		SetEvent(handles[2]);
		Sleep(INFINITE);
		return 0;
	case 5:												// an error without a text
		block->result = ENC_FAILED;
		reply();
		Sleep(INFINITE);
		return 0;
	case 6:												// dies in the job
		reply();
		WaitForSingleObject(handles[3], INFINITE);
		TerminateProcess(GetCurrentProcess(), 0xC0000005);
		return 0;
	case 11:											// says why it ends, but does not answer
		strcpy(block->error, "out of memory");
		block->result = ENC_FAILED;
		return 4;
	case 7:												// an impossible state in the slots
	case 8:												// the counter of the sound runs ahead
	case 9:												// never takes a picture, but signals all the time
		memset(block->encoder, 'e', sizeof(block->encoder));
		for (enc_u32 i = 0; mode == 7 && i < kEncSlots; i++)
			((SEncSlot*)(view + EncSlotOffset(s, i)))->state = -7;
		if (mode == 8)
			((SEncAudio*)(view + EncAudioOffset(s)))->read = 0x7000000000000000ll;
		reply();
		for (;;)
			SetEvent(handles[4]);
	case 10:											// says yes to everything and does nothing
		for (;;)
		{
			for (enc_u32 i = 0; i < kEncSlots; i++)
				((SEncSlot*)(view + EncSlotOffset(s, i)))->state = ENC_SLOT_FREE;
			SetEvent(handles[4]);
			reply();
			WaitForSingleObject(handles[1], 10);
		}
	}
	return 1;
}

static void TestBrokenHelper()
{
	const SEncSettings s = Settings(320, 240, 30, 1);
	const SPicture picture(320, 240);
	const std::wstring path = Target(L"fake.mp4");
	const struct { int mode; bool opens; const char* text; double seconds; } cases[] = {
		{1, false, "ended by itself (code 0x00000005)", 1},
		{2, false, "does not answer (starting the encoder)", 2},
		{3, false, "does not answer (starting the encoder)", 2},
		{4, false, "????", 1},
		{5, false, "failed without a reason", 1},
		{6, true, "ended by itself (code 0xC0000005)", 1},
		{7, true, "wrong numbers", 1},
		{8, true, "wrong numbers", 1},
		{9, true, "does not answer (no room for a picture)", 2},
		{10, true, "lost pictures", 1},
		{11, false, "out of memory", 1},
	};
	for (const auto& c : cases)
	{
		wchar_t number[8];
		swprintf_s(number, L"%d", c.mode);
		SetEnvironmentVariableW(L"SRM_FAKE_HELPER", number);
		CSrmEncClient enc;
		enc.SetLimits(1000, 1500);
		const double start = Seconds();
		const bool opened = enc.Open(g_self.c_str(), s, path.c_str());
		if (opened && Feed(enc, s, picture, 0, 20) == 20)
			CHECK(!enc.Finish());
		const double taken = Seconds() - start;
		printf("  %d: %.2f s, \"%.60s\" 0x%08X\n", c.mode, taken, enc.Error(), enc.Result());
		CHECK(opened == c.opens && Has(enc.Error(), c.text) && taken < c.seconds + 0.5 && !enc.IsOpen());
		CHECK(strlen(enc.Encoder()) < kEncEncoderChars && strlen(enc.Error()) < kEncErrorChars);
		CHECK(enc.PicturesWritten() <= 20);
		if (c.mode == 9)
		{
			// The destructor (an abort) does not hang either.
			const double leaving = Seconds();
			{
				CSrmEncClient other;
				CHECK(other.Open(g_self.c_str(), s, path.c_str()));
			}
			CHECK(Seconds() - leaving < 3);
		}
	}
	SetEnvironmentVariableW(L"SRM_FAKE_HELPER", NULL);
}

// A copy of the helper with other limits for the free disk space: the tag is in SrmEncodeMain.cpp, behind it are the
// limit at the start and the one during the job.
static bool PutDiskLimits(const std::wstring& exe, int which)
{
	std::vector<char> bytes;
	const char tag[8] = "SRMDISK";
	if (!ReadAll(g_exe, bytes))
		return false;
	const auto at = std::search(bytes.begin(), bytes.end(), tag, tag + 8);
	if (bytes.end() - at < 24)
		return false;
	const unsigned __int64 huge = 1ull << 60;
	memcpy(&at[8 + 8 * which], &huge, 8);
	Put(exe, bytes.data(), bytes.size());
	return true;
}

static void TestDisk()
{
	const SPicture picture(1280, 720);
	const std::wstring path = Target(L"full.mp4"), start_exe = g_folder + L"start.exe", run_exe = g_folder + L"run.exe";
	SEncSettings s = Settings(1280, 720, 60, 1);
	CSrmEncClient enc;
	CHECK(PutDiskLimits(start_exe, 0) && PutDiskLimits(run_exe, 1));
	CHECK(!enc.Open(start_exe.c_str(), s, path.c_str()) && Has(enc.Error(), "there is not enough space on the disk") && !Exists(Part(path)));

	// After a second of film the helper closes the file, so a plain mp4 can be played too.
	const unsigned rates[][3] = { {60, 1, 60}, {60000, 1001, 60}, {24000, 1001, 24} };
	for (unsigned container = ENC_MP4; container <= ENC_FRAGMENTED_MP4; container++)
		for (const unsigned (&rate)[3] : rates)
		{
			s = Settings(1280, 720, rate[0], rate[1]);
			s.container = container;
			CHECK(enc.Open(run_exe.c_str(), s, path.c_str()));
			const unsigned done = Feed(enc, s, picture, 0, 300);
			printf("  after %u pictures: %s\n", done, enc.Error());
			CHECK(done >= rate[2] && done <= rate[2] + 4 && Has(enc.Error(), "the disk is nearly full") && enc.Result() == 0x80070070 && !enc.IsOpen());
			CHECK(enc.PicturesWritten() == rate[2] && !Exists(path));
			CheckDecoded(Part(path), s, &picture, rate[2]);
			CHECK(DeleteFileW(Part(path).c_str()));
		}
	// A film that ends there is complete and no error.
	s = Settings(1280, 720, 60, 1);
	CHECK(enc.Open(run_exe.c_str(), s, path.c_str()) && Feed(enc, s, picture, 0, 60) == 60 && enc.Finish());
	CHECK(DeleteFileW(path.c_str()));
	for (const std::wstring& exe : {start_exe, run_exe})
		for (int i = 0; i < 40 && !DeleteFileW(exe.c_str()); i++)
			Sleep(50);
}

// No piece of address space is left that holds the pictures: the likely failure at 4K in the game.
static void TestNoMemory()
{
	std::vector<void*> blocks;
	while (void* block = VirtualAlloc(NULL, 16 << 20, MEM_RESERVE, PAGE_NOACCESS))
		blocks.push_back(block);
	CSrmEncClient enc;
	const SEncSettings s = Settings(3840, 2160, 60, 1);
	const bool opened = enc.Open(g_exe.c_str(), s, Target(L"a.mp4").c_str());
	for (void* block : blocks)
		VirtualFree(block, 0, MEM_RELEASE);
	printf("  %s\n", enc.Error());
	CHECK(!opened && Has(enc.Error(), "no memory for the pictures on their way to the encoder (35 MiB, Windows error 8)") && enc.Result() == 0x80070008);
	CHECK(enc.Probe(g_exe.c_str(), s));
}

// Only the handles of the list reach the helper, not everything of the game that can be inherited; and none is lost.
static void TestHandles()
{
	const std::wstring path = Target(L"handles.mp4"), lock = Target(L"lock.txt");
	const SEncSettings s = Settings(320, 240, 30, 1);
	SECURITY_ATTRIBUTES inherit = { sizeof(inherit), NULL, TRUE };
	DWORD before = 0, after = 0;
	HANDLE file = CreateFileW(lock.c_str(), GENERIC_WRITE, 0, &inherit, CREATE_ALWAYS, 0, NULL);
	{
		CSrmEncClient enc;
		CHECK(enc.Open(g_exe.c_str(), s, path.c_str()));
		CloseHandle(file);
		CHECK(DeleteFileW(lock.c_str()) && !Exists(lock));			// nobody else holds it
	}
	// The first job also opens some handles of Windows that stay.
	GetProcessHandleCount(GetCurrentProcess(), &before);
	for (int i = 0; i < 10; i++)
	{
		CSrmEncClient enc;
		CHECK(enc.Open(g_exe.c_str(), s, path.c_str()));
	}
	GetProcessHandleCount(GetCurrentProcess(), &after);
	printf("  handles of this process: %lu after one job, %lu after 11 jobs\n", before, after);
	CHECK(after <= before + 1);
	CHECK(!Exists(Part(path)));
}

int main(int argc, char** argv)
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	wchar_t self[MAX_PATH], exe[MAX_PATH];
	GetModuleFileNameW(NULL, self, MAX_PATH);
	g_self = self;
	const std::wstring home = g_self.substr(0, g_self.rfind(L'\\') + 1);
	GetFullPathNameW((home + L"..\\..\\..\\binaries\\Release\\srm_encode.exe").c_str(), MAX_PATH, exe, NULL);
	g_exe = exe;

	const char* fake = getenv("SRM_FAKE_HELPER");
	if (fake && argc == 7)
		return FakeHelper(atoi(fake), argv);
	if (argc == 3 && !strcmp(argv[1], "game"))
	{
		wchar_t path[MAX_PATH];
		MultiByteToWideChar(CP_ACP, 0, argv[2], -1, path, MAX_PATH);
		return PlayGame(path);
	}

	setvbuf(stdout, NULL, _IONBF, 0);
	CreateDirectoryW((home + L"demos").c_str(), NULL);
	g_folder = home + L"demos\\renders\\";
	CreateDirectoryW(g_folder.c_str(), NULL);
	if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED)) || FAILED(MFStartup(MF_VERSION)))
		return 3;

	const struct { const char* name; void (*run)(); } tests[] = {
		{"settings", TestSettings}, {"exe", TestExe}, {"paths", TestPaths}, {"handles", TestHandles}, {"disk", TestDisk}, {"no memory", TestNoMemory}, {"broken helper", TestBrokenHelper},
		{"broken game", TestBrokenGame}, {"probe", TestProbe}, {"1080p", Test1080}, {"2160p", Test2160}, {"hardware", TestHardware},
		{"variants", TestVariants}, {"two jobs", TestTwoJobs}, {"cancel", TestCancel}, {"killed", TestKilled}, {"suspended", TestSuspended}, {"polled", TestPolled},
		{"game dies", TestGameDies},
	};
	for (const auto& test : tests)
	{
		if (argc > 1 && !strstr(test.name, argv[1]))
			continue;
		printf("%s\n", test.name);
		const int failed = g_failed;
		const double start = Seconds();
		test.run();
		printf("%s %s (%.1f s)\n", failed == g_failed ? "ok  " : "FAIL", test.name, Seconds() - start);
	}
	// Everything the tests wrote is gone, or this fails.
	CHECK(RemoveDirectoryW(g_folder.c_str()));
	RemoveDirectoryW((home + L"demos").c_str());
	printf("%s: %d of %d checks failed\n", g_failed ? "FAILED" : "PASSED", g_failed, g_checks);
	MFShutdown();
	return g_failed ? 1 : 0;
}
