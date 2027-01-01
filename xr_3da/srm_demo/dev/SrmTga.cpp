#include "SrmTga.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

namespace srmd
{

namespace
{

const int	kHeaderSize		= 18;
const int	kMaxSide		= 65535;
const int	kTopDown		= 0x20;			// descriptor bit: the first row is the top one

} // namespace

bool WriteTga24(const wchar_t* path, const unsigned char* bgra, int stride, int w, int h)
{
	if (!path || !bgra || w < 1 || h < 1 || w > kMaxSide || h > kMaxSide || stride < w * 4)
		return false;

	const size_t row_size = (size_t)w * 3;
	unsigned char* row = (unsigned char*)malloc(row_size);
	if (!row)
		return false;
	FILE* file = NULL;
	if (_wfopen_s(&file, path, L"wb") != 0 || !file)
	{
		free(row);
		return false;
	}

	unsigned char header[kHeaderSize] = {};
	header[2]	= 2;							// uncompressed true colour
	header[12]	= (unsigned char)(w & 0xFF);
	header[13]	= (unsigned char)(w >> 8);
	header[14]	= (unsigned char)(h & 0xFF);
	header[15]	= (unsigned char)(h >> 8);
	header[16]	= 24;
	bool ok = fwrite(header, 1, kHeaderSize, file) == (size_t)kHeaderSize;
	for (int line = h - 1; ok && line >= 0; line--)
	{
		const unsigned char* src = bgra + (ptrdiff_t)line * stride;
		unsigned char* dst = row;
		for (int x = 0; x < w; x++, src += 4, dst += 3)
		{
			dst[0] = src[0];
			dst[1] = src[1];
			dst[2] = src[2];
		}
		ok = fwrite(row, 1, row_size, file) == row_size;
	}
	// A full disk can show up as late as here.
	if (fclose(file) != 0)
		ok = false;
	free(row);
	if (!ok)
		_wremove(path);
	return ok;
}

unsigned char* ReadTga24(const wchar_t* path, int* w, int* h)
{
	if (!path || !w || !h)
		return NULL;
	FILE* file = NULL;
	if (_wfopen_s(&file, path, L"rb") != 0 || !file)
		return NULL;

	unsigned char* out = NULL;
	unsigned char header[kHeaderSize];
	if (fread(header, 1, kHeaderSize, file) == (size_t)kHeaderSize && header[1] == 0 && header[2] == 2
		&& header[16] == 24 && (header[17] & ~kTopDown) == 0)
	{
		const int width		= header[12] | (header[13] << 8);
		const int height	= header[14] | (header[15] << 8);
		const long long start		= kHeaderSize + header[0];
		const long long data_size	= (long long)width * height * 3;
		const long long memory		= (long long)width * height * 4;
		// The file has to hold the picture before memory is taken for it; 1 GiB is more than this process can give.
		const bool sane = width > 0 && height > 0 && memory <= 0x40000000LL && _fseeki64(file, 0, SEEK_END) == 0
			&& _ftelli64(file) >= start + data_size && _fseeki64(file, start, SEEK_SET) == 0;
		if (sane)
			out = (unsigned char*)malloc((size_t)memory);
		for (int line = 0; out && line < height; line++)
		{
			const int target = (header[17] & kTopDown) ? line : height - 1 - line;
			unsigned char* dst = out + (size_t)target * (size_t)width * 4;
			// The packed row goes to the end of its place and is spread out from there.
			const unsigned char* src = dst + width;
			if (fread(dst + width, 3, (size_t)width, file) != (size_t)width)
			{
				free(out);
				out = NULL;
				break;
			}
			for (int x = 0; x < width; x++, src += 3)
			{
				const unsigned char b = src[0], g = src[1], r = src[2];
				dst[x * 4]		= b;
				dst[x * 4 + 1]	= g;
				dst[x * 4 + 2]	= r;
				dst[x * 4 + 3]	= 255;
			}
		}
		if (out)
		{
			*w = width;
			*h = height;
		}
	}
	fclose(file);
	return out;
}

void FreeTga(unsigned char* bgra)
{
	free(bgra);
}

} // namespace srmd
