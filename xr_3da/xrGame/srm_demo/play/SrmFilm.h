#pragma once

// The arithmetic of a render job (design H.7, I.4, I.10): which demo time
// each sub-frame and each sound sample of a film shows, how many sub-frames an output frame gets, and the name of the
// file. Pure: standard library and the toolkit's speed map. All times are 64-bit integers: the x87 unit has 24 bits in
// the game.
//
// A film is made of pieces of the demo: the range without the parts that are cut out. Film time runs through them without
// a gap; inside a piece it is the film time of the speed map.

#include <stdint.h>
#include <vector>
#include "../../srm_ui/SrmSpeedMap.h"

namespace srmd { namespace play {

struct SFilmCut		{ int64_t t0_us, t1_us; };					// [t0, t1) of the demo is left out
struct SFilmPiece	{ int64_t t0_us, t1_us, film_us; };			// film_us: film time of its first microsecond
struct SFilmPlace	{ int64_t t_us; int piece; };

class CFilm
{
public:
						CFilm		() : m_length(0), m_num(0), m_den(1), m_shutter(0) {}
	// cut: sorted by t0, they may touch and reach beyond the range. shutter_deg: 0 to 360. False: nothing is left of the
	// range, or a number is out of its range; the film is then empty.
	bool				Build		(int64_t t_in, int64_t t_out, const srmui::SSpeedKey* speed, int speeds, const SFilmCut* cut, int cuts,
									 uint32_t fps_num, uint32_t fps_den, int shutter_deg);
	int64_t				Frames		() const	{ return m_frames; }
	int64_t				Length		() const	{ return m_length; }		// film microseconds
	int					Pieces		() const	{ return (int)m_piece.size(); }
	const SFilmPiece&	Piece		(int i) const	{ return m_piece[i]; }
	float				SpeedAt		(int64_t t_us) const	{ return m_speed.SpeedAt(t_us); }

	// Film time of sub-frame k of n of an output frame: the sub-frames lie evenly over the time that the shutter is open.
	// k = n is the instant at which it closes.
	int64_t				FilmTime	(int64_t frame, int k, int n) const;
	// Where that film time lies in the demo. Before the film: its first instant; behind it: its last one.
	SFilmPlace			At			(int64_t film_us) const;
	// Demo time of one output frame at this one: the step of everything that sums over time.
	int64_t				Step		(int64_t frame) const;
	// Demo time of output sample s in 1/65536 microseconds. Negative samples go back from the first frame at its speed, the
	// result may lie before the demo.
	int64_t				SampleTime	(int64_t s, uint32_t rate) const;

private:
	srmui::CSpeedMap	m_speed;
	std::vector<SFilmPiece>	m_piece;
	int64_t				m_length, m_frames = 0;
	uint32_t			m_num, m_den;
	int					m_shutter;
};

// The time from one shown picture to the next (I.4): what the renderer moves by between them.
class CShownStep
{
public:
					CShownStep	() : m_last(-1)	{}
	void			Cut			()				{ m_last = -1; }		// nothing before it counts
	int64_t			To			(int64_t t_us) const	{ return m_last < 0 || t_us < m_last ? 0 : t_us - m_last; }
	void			Shown		(int64_t t_us)	{ m_last = t_us; }		// its picture has come
private:
	int64_t			m_last;
};

// The camera at one instant, as far as the count of sub-frames asks: unit vectors.
struct SFilmCamera { float pos[3], dir[3], top[3], right[3]; };

// How many sub-frames an output frame gets (I.4): least, or more up to most, so that a thing far away or 2 m away moves at
// most 4 pixels from one to the next. open, close: the camera as the shutter opens and closes; height in pixels,
// fov_y_deg the true vertical angle. With least 1 (no blur) always 1. move: the pixels between open and close.
int SubframesFor(const SFilmCamera& open, const SFilmCamera& close, int height, float fov_y_deg, int least, int most, float* move = 0);

// Place of sub-frame k inside the pixel, from -0.5 to 0.5 (Halton 2, 3).
void SubframeJitter(int k, float& x, float& y);

// <demo>_<range>_<W>x<H>_<fps>[_b<N>]_<nnn> without an extension (I.10). demo and range: reduced to a-z 0-9 _ - by the caller.
// blur: the least count of sub-frames. False: it does not fit.
bool FilmName(const char* demo, const char* range, int width, int height, uint32_t fps_num, uint32_t fps_den, int blur, int number,
			  char* out, size_t size);

}}
