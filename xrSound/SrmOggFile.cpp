// See SrmOggFile.h.

#include "SrmOggFile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xmmintrin.h>

#pragma warning(push)
#pragma warning(disable:4244 4505)
#include <vorbis/vorbisfile.h>
#pragma warning(pop)

namespace srmd {

CSrmOggFile::CSrmOggFile() : m_data(0), m_bytes(0), m_at(0), m_ogg(0), m_frames(0), m_rate(0) {}

CSrmOggFile::~CSrmOggFile()
{
	if (m_ogg) ov_clear(m_ogg);
	free(m_ogg);
}

size_t CSrmOggFile::OnRead(void* to, size_t size, size_t count, void* self)
{
	CSrmOggFile*	f = (CSrmOggFile*)self;
	if (!size) return 0;
	const size_t	room = (f->m_bytes - f->m_at) / size;
	if (count > room) count = room;
	memcpy(to, f->m_data + f->m_at, count * size);
	f->m_at += (uint32_t)(count * size);
	return count;
}

int CSrmOggFile::OnSeek(void* self, int64_t offset, int from)
{
	CSrmOggFile*	f = (CSrmOggFile*)self;
	const int64_t	at = offset + (from == SEEK_CUR ? f->m_at : from == SEEK_END ? f->m_bytes : 0);
	if (at < 0 || at > f->m_bytes) return -1;
	f->m_at = (uint32_t)at;
	return 0;
}

long CSrmOggFile::OnTell(void* self) { return (long)((CSrmOggFile*)self)->m_at; }

int CSrmOggFile::OnClose(void*) { return 0; }		// the library calls it without a test

bool CSrmOggFile::Open(const void* data, uint32_t bytes)
{
	if (m_ogg || !data || !bytes || bytes > 0x7FFFFFFF) return false;
	m_data	= (const uint8_t*)data;
	m_bytes	= bytes;
	m_at	= 0;
	OggVorbis_File* ogg = (OggVorbis_File*)calloc(1, sizeof(OggVorbis_File));
	if (!ogg) return false;
	ov_callbacks calls = { OnRead, OnSeek, OnClose, OnTell };
	if (ov_open_callbacks(this, ogg, 0, 0, calls) < 0)
	{
		free(ogg);						// the library has cleared it
		return false;
	}
	m_ogg = ogg;
	const vorbis_info*	info = ov_info(ogg, -1);
	const int64_t		total = ov_pcm_total(ogg, -1);
	if (!info || info->channels != 1 || info->rate <= 0 || total <= 0 || total > 0x3FFFFFFF) return false;
	m_frames	= (uint32_t)total;
	m_rate		= (uint32_t)info->rate;
	return true;
}

// floor(x * 32768), limited, as CSoundRender_Source::i_decompress_fr
static short to_short(float x)
{
	const __m128 v = _mm_min_ss(_mm_max_ss(_mm_mul_ss(_mm_set_ss(x), _mm_set_ss(32768.f)), _mm_set_ss(-32768.f)), _mm_set_ss(32767.f));
	int i = _mm_cvttss_si32(v);
	if (_mm_comilt_ss(v, _mm_cvtsi32_ss(_mm_setzero_ps(), i))) --i;
	return (short)i;
}

uint32_t CSrmOggFile::Read(uint32_t first, uint32_t count, short* out)
{
	if (!m_frames || first >= m_frames) return 0;
	if (count > m_frames - first) count = m_frames - first;
	if (ov_pcm_tell(m_ogg) != (ogg_int64_t)first && ov_pcm_seek(m_ogg, first)) return 0;
	uint32_t	done = 0;
	int			holes = 0;
	while (done < count)
	{
		float**		pcm = 0;
		int			link = 0;
		const long	got = ov_read_float(m_ogg, &pcm, (int)(count - done), &link);
		if (got == OV_HOLE && ++holes < 1000) continue;
		if (got <= 0) break;
		for (long i = 0; i < got; ++i) out[done + i] = to_short(pcm[0][i]);
		done += (uint32_t)got;
	}
	return done;
}

} // namespace srmd
