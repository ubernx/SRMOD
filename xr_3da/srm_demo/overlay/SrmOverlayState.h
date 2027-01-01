#pragma once

// What a demo knows about the three overlays at one time (design
// 6.7 with D2, D5 and D23). COverlayTrack (dev/SrmOverlayTrack.h) fills it.
//
// Pure: standard library only, types only.

#include "SrmOverlayTypes.h"

namespace srmd {

struct SOverlayState
{
	bool level;						// the actor stands in a ready level: the position and speed values are of him
	bool actor;						// the same as level: without him the overlay shows n/a and "<not loaded>" (D8)
	float position[3], yaw, pitch;	// yaw and pitch in degrees, as the overlay shows them
	uint32_t actor_flags, real_state;
	uint8_t zoom, dialog;
	uint32_t active_item;			// dictionary section, 0: none
	const char* level_name;			// NULL: "<not loaded>"; owned by the reader
	double speed[SL_COUNT];

	uint8_t timer_state;			// ETimerState bits of format/SrmRecords.h
	bool counting;					// P::Counting() (D2)
	bool show_total;
	uint64_t frequency;				// QPC ticks per second of the recording; 0: no timer values
	uint64_t rta_ticks, igt_ticks, map_ticks, finished_ticks;	// seconds only for the text (D23)
	uint32_t split_count;			// splits of the configuration that recorded
	uint32_t done;					// entries of split
	SOverlaySplit split[kOverlayMaxSplits];
};

}	// namespace srmd
