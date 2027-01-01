#pragma once

// The values that the three overlays of the game (speedrun timer, speedometer, position) are drawn from, shared by the
// live game and by the demo player (design 6.1).
//
// Pure: standard library only, nothing throws, nothing allocates.

#include <stdint.h>

namespace srmd {

enum { kOverlayMaxSplits = 64, kOverlaySplitWindow = 10, kOverlayText = 128 };

// SPS_UNKNOWN: made before the take.
enum ESplitShown : uint8_t { SPS_PENDING = 0, SPS_DONE = 1, SPS_SKIPPED = 2, SPS_UNKNOWN = 3 };

// The console variables of the timer panel, as they are read (the drawing clamps size and precision). Colours are ARGB.
struct STimerLook
{
	bool on, real_time, run_time, map_time, splits, splits_absolute;
	int x, y, precision;
	float size;
	uint32_t heading, run_idle, run_active, map_idle, map_active, real_idle, real_active, splits_maps, splits_times,
		total_label, total_time;
};

// In draw order.
enum ESpeedLine
{
	SL_HORIZONTAL, SL_ACCEL, SL_JERK, SL_VERTICAL, SL_AVERAGE, SL_DISTANCE, SL_MAX, SL_JUMP_MAX, SL_JUMP_GAP,
	SL_JUMP_SPEED, SL_COUNT
};

struct SSpeedLook { bool on, labels, line[SL_COUNT]; int x, y; float size; };
struct SPositionLook { bool on; int x, y; float size; };

struct STimerSplitDef
{
	char id[kOverlayText];		// the name that is shown
	char text[kOverlayText];	// the reference as the configuration writes it: shown when it is no time
	bool has_ref;
	double ref_s;				// read at 53 bits only (SSrmPrecise)
};
struct STimerTable { char category[kOverlayText]; uint32_t count; STimerSplitDef split[kOverlayMaxSplits]; };

// One split of a run as a demo knows it. run_ticks counts QPC ticks of the recording and is valid only when known.
struct SOverlaySplit { uint8_t state; bool known; uint64_t run_ticks; };	// state: ESplitShown

// yaw and pitch are degrees as they are shown (OverlayDegrees). level NULL: "<not loaded>".
struct SPositionValues { bool actor; float position[3], yaw, pitch; const char* level; };

// The engine's g_current_font_scale.
struct SFontScale { float x, y; };

}	// namespace srmd
