// Definitions of SrmFilm.h. No precompiled header.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "SrmFilm.h"

namespace srmd { namespace play {

using srmui::MulDivFloor;

bool CFilm::Build(int64_t t_in, int64_t t_out, const srmui::SSpeedKey* speed, int speeds, const SFilmCut* cut, int cuts,
				  uint32_t fps_num, uint32_t fps_den, int shutter_deg)
{
	m_piece.clear();
	m_length = m_frames = 0;
	m_num = fps_num;
	m_den = fps_den;
	m_shutter = shutter_deg;
	if (t_in < 0 || t_out <= t_in || t_out > srmui::kCamMaxTime || !fps_num || !fps_den || fps_num > 1000000 || fps_den > 1000000 ||
		shutter_deg < 0 || shutter_deg > 360 || !m_speed.Build(speed, speeds))
		return false;
	int64_t t = t_in;
	for (int i = 0; i <= cuts && t < t_out; ++i)
	{
		const int64_t end = i < cuts && cut[i].t0_us < t_out ? cut[i].t0_us : t_out;
		if (end > t)
		{
			const SFilmPiece piece = { t, end, m_length };
			m_piece.push_back(piece);
			m_length += m_speed.FilmOfDemo(end) - m_speed.FilmOfDemo(t);
		}
		if (i < cuts && cut[i].t1_us > t)
			t = cut[i].t1_us;
	}
	if (m_piece.empty())
		return false;
	// The frames that begin inside the film; a piece shorter than a microsecond of film still shows one.
	m_frames = MulDivFloor(m_length, m_num, (int64_t)m_den * 1000000);
	if (FilmTime(m_frames, 0, 1) < m_length || !m_frames)
		++m_frames;
	return true;
}

int64_t CFilm::FilmTime(int64_t frame, int k, int n) const
{
	return MulDivFloor(frame * n * 360 + (int64_t)k * m_shutter, (int64_t)m_den * 1000000, (int64_t)m_num * n * 360);
}

SFilmPlace CFilm::At(int64_t film_us) const
{
	int lo = 0, hi = (int)m_piece.size() - 1;
	while (lo < hi)									// the last piece that begins at or before it
	{
		const int mid = (lo + hi + 1) / 2;
		if (m_piece[mid].film_us <= film_us)
			lo = mid;
		else
			hi = mid - 1;
	}
	const SFilmPiece& p = m_piece[lo];
	int64_t t = film_us <= p.film_us ? p.t0_us : m_speed.DemoOfFilm(m_speed.FilmOfDemo(p.t0_us) + film_us - p.film_us);
	if (t < p.t0_us)								// above speed 1 several demo times share one microsecond of film
		t = p.t0_us;
	const SFilmPlace place = { t < p.t1_us ? t : p.t1_us - 1, lo };
	return place;
}

int64_t CFilm::Step(int64_t frame) const
{
	const int64_t film = MulDivFloor(1000000, m_den, m_num);
	const int64_t speed = (int64_t)(SpeedAt(At(FilmTime(frame, 0, 1)).t_us) * 65536.f + 0.5f);
	return MulDivFloor(film, speed, 65536);
}

int64_t CFilm::SampleTime(int64_t s, uint32_t rate) const
{
	const int64_t way = s < 0 ? -s : s, film = MulDivFloor(way, 1000000, rate);
	const int64_t rest = ((way % rate) * 1000000 % rate) * 65536 / rate;		// of a microsecond
	const int64_t t = At(s < 0 ? 0 : film).t_us;
	const int64_t speed = (int64_t)(SpeedAt(t) * 65536.f + 0.5f);
	if (s < 0)
		return t * 65536 - (film * speed + rest * speed / 65536);
	return t * 65536 + rest * speed / 65536;
}

int SubframesFor(const SFilmCamera& open, const SFilmCamera& close, int height, float fov_y_deg, int least, int most, float* move)
{
	// The angle between two orientations from the length of the difference of their matrices, 2 sqrt(2) sin(theta / 2):
	// unlike the cosine it keeps its digits for a small angle.
	float sum = 0.f, way = 0.f;
	for (int i = 0; i < 3; ++i)
	{
		const float a = close.dir[i] - open.dir[i], b = close.top[i] - open.top[i], c = close.right[i] - open.right[i], p = close.pos[i] - open.pos[i];
		sum += a * a + b * b + c * c;
		way += p * p;
	}
	const float half = sqrtf(sum) / 2.828427f;
	const float theta = 2.f * asinf(half < 1.f ? half : 1.f);
	const float focal = (float)height * 0.5f / tanf(fov_y_deg * 0.5f * 0.017453292f);
	const float pixels = theta * focal + sqrtf(way) * focal * 0.5f;
	if (move)
		*move = pixels;
	if (least <= 1 || most <= least)
		return least < 1 ? 1 : least;
	// Compared before it becomes an integer: a cut of the camera or a broken number gives anything.
	if (!(pixels < (float)most * 4.f))
		return most;
	const int n = (int)ceilf(pixels / 4.f);
	return n < least ? least : n;
}

static float Halton(int i, int base)
{
	float f = 1.f, r = 0.f;
	for (; i > 0; i /= base)
	{
		f /= (float)base;
		r += f * (float)(i % base);
	}
	return r;
}

void SubframeJitter(int k, float& x, float& y)
{
	x = Halton(k + 1, 2) - 0.5f;
	y = Halton(k + 1, 3) - 0.5f;
}

bool FilmName(const char* demo, const char* range, int width, int height, uint32_t fps_num, uint32_t fps_den, int blur, int number,
			  char* out, size_t size)
{
	char fps[32], sub[16] = "";
	if (fps_num % fps_den == 0)
		_snprintf_s(fps, _TRUNCATE, "%u", fps_num / fps_den);
	else
	{
		const uint32_t hundredths = (uint32_t)(((uint64_t)fps_num * 100 + fps_den / 2) / fps_den);
		_snprintf_s(fps, _TRUNCATE, "%u.%02u", hundredths / 100, hundredths % 100);
	}
	if (blur > 1)
		_snprintf_s(sub, _TRUNCATE, "_b%d", blur);
	return _snprintf_s(out, size, _TRUNCATE, "%s_%s_%dx%d_%s%s_%03d", demo, range, width, height, fps, sub, number) > 0;
}

}}
