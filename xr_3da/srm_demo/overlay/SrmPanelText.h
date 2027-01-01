#pragma once

// Reads the texts of the overlays back out of a recorded 2D list (design
// 6.5 with D7, D8 and D9), so that a demo shows the recorded digits and knows the splits of its run. The list
// comes from a file: every command is checked before it is read.
//
// Pure: standard library only, nothing throws, nothing allocates.

#include <stdint.h>

#include "../format/SrmRecordsWorld.h"
#include "SrmOverlayTypes.h"

namespace srmd {

struct SPanelTime
{
	bool has;				// the row is there and its text is a time
	char text[kOverlayText];
	uint64_t us;
	uint32_t decimals;
};

struct SPanelRow
{
	char name[kOverlayText];
	char time[kOverlayText];	// may be empty
	char delta[kOverlayText];	// "(+1.5)", empty without one
	uint32_t delta_colour;
};

struct SPanelText
{
	char category[kOverlayText];
	SPanelTime rta, igt, map, total;
	uint32_t row_count;
	SPanelRow row[kOverlaySplitWindow];
};

// The timer panel of group 11: the last copy. False without the title line; 'out' is then empty.
bool ReadPanel(const S2DList& list, SPanelText& out);

struct SSpeedText
{
	bool has[SL_COUNT];								// lines with a label
	char text[SL_COUNT][kOverlayText];				// the whole line as recorded
	uint32_t unlabelled_count;						// lines without labels, top to bottom; 0 when there are labels
	char unlabelled[SL_COUNT][kOverlayText];
};

// Group 12, or without it the part of group 11 that is no timer panel. False: no line.
bool ReadSpeed(const S2DList& list, SSpeedText& out);

struct SPositionText { bool has[4]; char text[4][kOverlayText]; };	// pos, yaw, pitch, level

// Group 13, or as ReadSpeed. False: no line.
bool ReadPosition(const S2DList& list, SPositionText& out);

// "%.3f" with at most 12 digits before the point, and nothing else.
bool IsNumberLine(const char* s);
// The number of a recorded speed line with the label of line 'which' (ESpeedLine), NULL when it is not one.
const char* SpeedLineNumber(const char* line, uint32_t which);

// A crosshair that was not recorded: false for a list in which the game had hidden the HUD, or that has a loading
// picture or a picture of a sequence over most of it. The texts of a tutorial do not count.
bool CrossMayBeMade(const S2DList& list);
// The first line under the crosshair (the distance) in a picture of this size: where the game puts it
// (HUDTarget.cpp, OutSetI(0, 0.05); GameFont.cpp, DI2PX and DI2PY), floored, in single precision as the game computes it.
void CrossTextPlace(uint32_t width, uint32_t height, float& x, float& y);
// The class of a section whose item in the hand has a crosshair: a weapon, not binoculars.
bool CrosshairClass(const char* cls);

// The recorded commands without the statistics of rs_stats, which a demo shows from the present variable only: the
// group 16 texts of the font of the FPS line. Returns how many stay; out NULL: only counted, else room for that many.
uint32_t CopyWithoutStatistics(const S2DList& list, S2DCmd* out);

// us moved into the times that the recorded text names (M:SS.fff stands for one unit of its last digit). An unreadable
// text leaves us as it is.
uint64_t HoldInside(uint64_t us, const char* shown);

// Takes what one panel says into the table of a run. 'done': splits made at that list; 'absolute': the recorded
// srm_timer_splits_absolute; 'splits': 'done' entries (at most kOverlayMaxSplits are read); 'frequency': QPC ticks per
// second of the recording; 'seen' has kOverlayMaxSplits entries, zero at first: 1 name seen, 2 reference seen pending.
// A pending row wins over anything computed from a done one.
void MergePanel(const SPanelText& panel, uint32_t done, bool absolute, const SOverlaySplit* splits, uint64_t frequency,
                STimerTable& table, uint8_t* seen);

// Completes the table of a run that has split_count splits: rows that no panel showed come from the configuration of
// this game when it has as many splits and agrees with every name seen, else "?".
void FillUnseen(STimerTable& table, uint32_t split_count, const STimerTable& game, const uint8_t* seen);

}	// namespace srmd
