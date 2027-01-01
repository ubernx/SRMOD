#pragma once

// The checkpoint policy of the editing session (spec 7.5, amendments K6, K7): from which tick a
// changed text must be simulated anew, and which stored checkpoint a run restores so that it proves
// itself on recorded data before it reaches the tick it must be correct from. Standard library only;
// the session (TasEdCheckpoints.cpp) and the standalone tests use it.

#include <climits>
#include <vector>
#include "TasEdPath.h"

namespace tased {

// The tick on which the old run reached cell index first_different (cell_begin/cell_end/ip per tick from the samples); for an index equal to
// the old program's size that is the tick the old program finished; UINT_MAX when the old run never got there.
// A cell is reached on the tick whose dispatch ran it; a wait cell runs on the tick the wait is armed. The
// program finished on the tick whose dispatch ran its last cell.
// The samples are given as count samples from first (the session's path, read in place: no copy per call).
inline unsigned ChangedTick(const SSample* first, size_t count, unsigned old_program_size, int first_different_cell)
{
	if (first_different_cell < 0)
		return UINT_MAX;
	const unsigned index = (unsigned)first_different_cell;
	for (size_t i = 0; i < count; ++i) {
		const SSample& s = first[i];
		if (s.cell_begin >= s.cell_end)
			continue;
		if (index < old_program_size ? (s.cell_begin <= index && index < s.cell_end) : (s.cell_end >= old_program_size))
			return (unsigned)i;
	}
	return UINT_MAX;
}

inline unsigned ChangedTick(const std::vector<SSample>& old_samples, unsigned old_program_size, int first_different_cell)
{
	return ChangedTick(old_samples.empty() ? 0 : &old_samples[0], old_samples.size(), old_program_size, first_different_cell);
}

// Which stored checkpoint to restore for a run that must be correct from target_tick on (a seek's target, a changed tick) and must
// prove itself on recorded data first: the last checkpoint at or before target that has another stored checkpoint between it and
// target, so that a state is compared at least once; "between" includes a checkpoint at the target itself. Without one, only the
// start capture (a checkpoint at tick 0) is used, which needs no overlap (fix round 2 of Task 12, M9); -1 when none is usable: the
// reload does the work. checkpoint_ticks is in ascending order. The result is an index into it.
inline int PickCheckpoint(const std::vector<unsigned>& checkpoint_ticks, unsigned target_tick)
{
	int last = -1;                                   // the last checkpoint at or before the target
	for (size_t i = 0; i < checkpoint_ticks.size() && checkpoint_ticks[i] <= target_tick; ++i)
		last = (int)i;
	if (last < 0)
		return -1;
	if (last >= 1)
		return last - 1;
	return checkpoint_ticks[0] == 0 ? 0 : -1;
}

// The epoch rule (plan 2026-12-03-tas-loot-live-vs-true, A3a). With tas_editor_predict_loot the frozen prediction runs the
// game's own loot transfer and inventory moves (each reject, take, to-slot, to-belt, to-ruck is one operation). A
// checkpoint holds no ownership state, so a restore is only correct in a world that has run exactly the operations the
// checkpoint's run had run at its tick: the epoch of a world (operations run since its boot) must equal the checkpoint's.
// Given the checkpoint a restore would use (picked, an index into the ascending epochs of the stored checkpoints, -1 none)
// and the world's epoch:
//   eEpochNone     no checkpoint was picked: the request goes as it went before (reload or nothing), not for this rule;
//   eEpochDirect   the picked checkpoint's epoch is the world's: restore it;
//   eEpochForward  the world's epoch is lower: restore the last checkpoint of the world's epoch at or before the picked one
//                  (index) and simulate forward through the operations;
//   eEpochReboot   the world's epoch is higher (or no checkpoint of the world's epoch lies before the target): the
//                  session's reboot (reload the save and replay), then forward.
// strict (the strict form): a world with epoch > 0 never restores; every request reboots.
// target_epoch: the epoch of the picked checkpoint (the world's for eEpochNone).
enum EEpochRestore { eEpochNone = 0, eEpochDirect, eEpochForward, eEpochReboot };
struct SEpochDecision { EEpochRestore kind; int index; unsigned target_epoch; };

inline SEpochDecision EpochRestoreDecision(const std::vector<unsigned>& epochs, int picked, unsigned world_epoch, bool strict)
{
	SEpochDecision d;
	d.kind = eEpochNone;
	d.index = -1;
	d.target_epoch = world_epoch;
	if (picked < 0 || (size_t)picked >= epochs.size())
		return d;
	d.target_epoch = epochs[picked];
	if (strict && world_epoch > 0) {
		d.kind = eEpochReboot;
		return d;
	}
	if (epochs[picked] == world_epoch) {
		d.kind = eEpochDirect;
		d.index = picked;
		return d;
	}
	if (epochs[picked] > world_epoch) {
		for (int i = picked; i >= 0; --i)
			if (epochs[i] == world_epoch) {
				d.kind = eEpochForward;
				d.index = i;
				return d;
			}
	}
	d.kind = eEpochReboot;
	return d;
}

// Which stored checkpoints to drop when their blobs together exceed bytes_max (ticks ascending, sizes the
// bytes of each blob, playhead the session's): one pass drops every second checkpoint of those that may
// go (the second, the fourth, ... counted among them), so that the store keeps an even spacing; the
// first (checkpoint 0) and the two nearest to the playhead never go. Passes repeat while the rest still
// exceeds bytes_max and a pass drops something. The result: indices into ticks, ascending.
inline std::vector<size_t> ThinCheckpoints(const std::vector<unsigned>& ticks, const std::vector<unsigned>& sizes, unsigned bytes_max, unsigned playhead)
{
	std::vector<size_t> dropped;
	const size_t count = ticks.size() < sizes.size() ? ticks.size() : sizes.size();
	unsigned long long total = 0;
	for (size_t i = 0; i < count; ++i)
		total += sizes[i];
	size_t near_a = count, near_b = count;           // the two nearest to the playhead
	unsigned dist_a = UINT_MAX, dist_b = UINT_MAX;
	for (size_t i = 0; i < count; ++i) {
		const unsigned d = ticks[i] > playhead ? ticks[i] - playhead : playhead - ticks[i];
		if (d < dist_a)			{ near_b = near_a; dist_b = dist_a; near_a = i; dist_a = d; }
		else if (d < dist_b)	{ near_b = i; dist_b = d; }
	}
	std::vector<bool> gone(count, false);
	while (total > bytes_max) {
		bool any = false;
		bool drop = false;                           // the first that may go stays, the second goes, ...
		for (size_t i = 1; i < count; ++i) {
			if (gone[i] || i == near_a || i == near_b)
				continue;
			if (drop) {
				gone[i] = true;
				total -= sizes[i];
				any = true;
			}
			drop = !drop;
		}
		if (!any)
			break;
	}
	for (size_t i = 0; i < count; ++i)
		if (gone[i])
			dropped.push_back(i);
	return dropped;
}

}
