// Test tool of the srm demo render job: decodes a video with the Media Foundation source reader and says what is in it.
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_mp4_probe ../srm_demo/dev/SrmColour.cpp ../srm_demo/dev/SrmTga.cpp /O2"
//   srm_mp4_probe.exe <full path of the video> [<number of a picture> <file.tga>]
//
// One line: "video <w>x<h>, <n> pictures, first at <t>, steps <smallest> to <largest>, duration <d>, <m> equal to the one
// before", times in units of 100 ns. With a number the picture is written as a TGA file. Exit code 0 when the video opens
// and the picture was there. Not a test by itself; the scenarios call it.
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <vector>

#include "srm_demo/dev/SrmColour.h"
#include "srm_demo/dev/SrmTga.h"

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

static int Probe(const wchar_t* path, int wanted_picture, const wchar_t* tga)
{
	const DWORD stream = (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM;
	ComPtr<IMFSourceReader> reader;
	ComPtr<IMFMediaType> native, wanted;
	if (FAILED(MFCreateSourceReaderFromURL(path, NULL, &reader)) || FAILED(reader->GetNativeMediaType(stream, 0, &native)))
	{
		printf("the video does not open\n");
		return 1;
	}
	PROPVARIANT duration;
	PropVariantInit(&duration);
	reader->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &duration);
	UINT32 w = 0, h = 0;
	MFGetAttributeSize(native.Get(), MF_MT_FRAME_SIZE, &w, &h);
	MFCreateMediaType(&wanted);
	wanted->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
	wanted->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
	if (FAILED(reader->SetCurrentMediaType(stream, NULL, wanted.Get())))
	{
		printf("no decoder\n");
		return 1;
	}
	UINT32 pitch = w, rows = h;
	int pictures = 0, equal = 0;
	long long first = -1, before = 0, smallest = 1LL << 60, largest = 0;
	bool written = tga == NULL;
	std::vector<unsigned char> last;
	for (DWORD flags = 0; !(flags & MF_SOURCE_READERF_ENDOFSTREAM);)
	{
		LONGLONG stamp = 0;
		ComPtr<IMFSample> sample;
		if (FAILED(reader->ReadSample(stream, 0, NULL, &flags, &stamp, &sample)) || (flags & MF_SOURCE_READERF_ERROR))
		{
			printf("the decoder stops at picture %d\n", pictures);
			return 1;
		}
		if (!pictures || (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED))
		{
			ComPtr<IMFMediaType> type;
			reader->GetCurrentMediaType(stream, &type);
			MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &pitch, &rows);
		}
		if (!sample)
			continue;
		ComPtr<IMFMediaBuffer> buffer;
		BYTE* data = NULL;
		DWORD length = 0;
		sample->ConvertToContiguousBuffer(&buffer);
		buffer->Lock(&data, NULL, &length);
		const unsigned plane = length / 3 * 2 / pitch;			// rows of luma in the buffer
		if (plane < h || pitch < w)
		{
			printf("a buffer of %lu bytes does not fit %ux%u\n", length, w, h);
			return 1;
		}
		if (last.size() == length && !memcmp(&last[0], data, length))
			equal++;
		last.assign(data, data + length);
		if (first < 0)
			first = stamp;
		else
		{
			smallest	= std::min(smallest, (long long)stamp - before);
			largest		= std::max(largest, (long long)stamp - before);
		}
		before = stamp;
		if (tga && pictures == wanted_picture)
		{
			std::vector<unsigned char> bgra((size_t)w * h * 4);
			srmd::Nv12ToBgra(data, (int)pitch, data + (size_t)pitch * plane, (int)pitch, (int)w, (int)h, &bgra[0], (int)w * 4, false);
			written = srmd::WriteTga24(tga, &bgra[0], (int)w * 4, (int)w, (int)h);
		}
		buffer->Unlock();
		pictures++;
	}
	printf("video %ux%u, %d pictures, first at %lld, steps %lld to %lld, duration %lld, %d equal to the one before\n", w, h, pictures, first, smallest, largest,
		   (long long)duration.uhVal.QuadPart, equal);
	return written ? 0 : 1;
}

// A second line for a file with a sound track: "sound <rate> Hz, <n> samples, first at <t>, loudest <level>, from <sample>", decoded to
// 16 bit. The last number is the first sample above 1/128 of full scale, -1 for a silent track.
static void ProbeSound(const wchar_t* path)
{
	const DWORD stream = (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM;
	ComPtr<IMFSourceReader> reader;
	ComPtr<IMFMediaType> type;
	if (FAILED(MFCreateSourceReaderFromURL(path, NULL, &reader)) || FAILED(MFCreateMediaType(&type)))
		return;
	type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
	type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
	type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
	if (FAILED(reader->SetCurrentMediaType(stream, NULL, type.Get())))
		return;
	ComPtr<IMFMediaType> given;
	UINT32 rate = 0, channels = 2;
	reader->GetCurrentMediaType(stream, &given);
	given->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
	given->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels);
	long long first = -1, samples = 0, from = -1;
	int loudest = 0;
	for (DWORD flags = 0; !(flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR));)
	{
		LONGLONG stamp = 0;
		ComPtr<IMFSample> sample;
		ComPtr<IMFMediaBuffer> buffer;
		if (FAILED(reader->ReadSample(stream, 0, NULL, &flags, &stamp, &sample)))
			break;
		if (!sample || FAILED(sample->ConvertToContiguousBuffer(&buffer)))
			continue;
		BYTE* data = NULL;
		DWORD length = 0;
		buffer->Lock(&data, NULL, &length);
		const DWORD count = length / 2 / channels;
		for (DWORD i = 0; i < count * channels; ++i)
		{
			const int level = abs(((const short*)data)[i]);
			loudest = std::max(loudest, level);
			if (from < 0 && level > 256)
				from = samples + i / channels;
		}
		buffer->Unlock();
		if (first < 0)
			first = stamp;
		samples += count;
	}
	printf("sound %u Hz, %lld samples, first at %lld, loudest %d, from %lld\n", rate, samples, first, loudest, from);
}

int wmain(int argc, wchar_t** argv)
{
	if (argc != 2 && argc != 4)
	{
		printf("usage: srm_mp4_probe <video> [<picture> <file.tga>]\n");
		return 2;
	}
	CoInitializeEx(NULL, COINIT_MULTITHREADED);
	if (FAILED(MFStartup(MF_VERSION)))
		return 3;
	const int result = Probe(argv[1], argc == 4 ? _wtoi(argv[2]) : -1, argc == 4 ? argv[3] : NULL);
	ProbeSound(argv[1]);
	MFShutdown();
	return result;
}
