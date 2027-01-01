#pragma once

// Film time (spec H.7): speed keys in demo time, the film time they give, its inverse, and the times of
// the output frames. Definitions are in SrmSpeedMap.inl.
//
// Everything is integer arithmetic on microseconds. In the game the x87 unit computes with 24 bits, also
// in double; the integers give the same film time there, in the tests and in any tool, over any take.

#include <stdint.h>
#include <vector>

namespace srmui {

const int64_t kCamMaxTime = 864000000000LL;       // 10 days in microseconds: the limit of every time here and in SrmCamPath.h
const int kSpeedMaxKeys = 1024;
const int kSpeedCells = 256;                      // table entries per key interval
const float kSpeedMin = 0.05f, kSpeedMax = 8.f;

struct SSpeedKey { int64_t t_us; float v; };      // demo time, demo seconds per film second

// a * b / c rounded down, with the product in 128 bits. a, b >= 0, 0 < c < 2^62, and the result fits.
int64_t MulDivFloor(int64_t a, int64_t b, int64_t c);

class CSpeedMap {
public:
	CSpeedMap() {}                                         // no keys: film time is demo time
	// Keys at 0 to kCamMaxTime, strictly ascending, v from kSpeedMin to kSpeedMax. False (and the map is as
	// without keys) if a key breaks a rule. Allocates 4 KiB per pair of neighbours with different speeds.
	bool    Build(const SSpeedKey* key, int count);
	float   SpeedAt(int64_t demo_us) const;                // smoothstep between keys, the nearest key outside
	// The integral of dt / v from demo time 0, rounded down. Never falls. Where v is at most 1 it rises with
	// every microsecond; where v is above 1 several demo times share one microsecond of film.
	int64_t FilmOfDemo(int64_t demo_us) const;
	// The first demo time whose film time reaches film_us. Where v <= 1 DemoOfFilm(FilmOfDemo(t)) == t,
	// where v >= 1 FilmOfDemo(DemoOfFilm(f)) == f.
	int64_t DemoOfFilm(int64_t film_us) const;
	// Film time of frame n >= 0 at num / den frames per second, from frame 0 and not from the frame before:
	// no drift. With s sub-frames, sub-frame k of frame n is FrameTime(n * s + k, num * s, den).
	static int64_t FrameTime(int64_t n, uint32_t fps_num, uint32_t fps_den);

private:
	// Film time at the start of a cell: whole microseconds and the rest in 1 / 2^24. slow: 1 / v there, Q24.
	struct SNode { int64_t film_us; uint32_t rest; uint32_t slow; };
	struct SKey  { int64_t t_us; int64_t speed; int64_t film_us; uint32_t rest; int table; };   // speed: Q28; table: first node of the interval after the key, -1: constant speed
	int64_t FilmAfter(const SKey& k, int64_t dt, uint32_t& rest) const;
	std::vector<SKey>  m_key;
	std::vector<SNode> m_node;
};

}
