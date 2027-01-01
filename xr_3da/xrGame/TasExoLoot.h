#pragma once

// tas_radar_exo_loot (alife_simulator_script.cpp TasRadarExoLootApply): what other modules need of the fixed exo set.
// The header holds no engine type, so the pure pair rule is tested on its own (xr_3da/tests/tas_exo_pair_test.cpp).

// X2 (plan 2026-12-03-tas-loot-live-vs-true): the boxes of one ammo section of the set. Given the ids the boxes got (in
// spawn order) and their round counts, the counts are handed out again so that a higher id holds at least as many rounds
// as a lower one: the larger count goes to the higher id. The inventory windows sort same-section items by id, higher
// first (InventoryUtilities::GreaterRoomInRuck), so the boxes are always taken and shown larger first, whatever ids the
// generator gave. The multiset of counts is kept; equal ids keep the spawn order. n <= 8 (larger n is left as it is).
inline void TasExoPairCounts(const unsigned short* ids, const int* counts, unsigned n, int* out)
{
	if (n > 8)
	{
		for (unsigned i = 0; i < n; ++i)
			out[i] = counts[i];
		return;
	}
	int sorted_counts[8];
	unsigned order[8];
	for (unsigned i = 0; i < n; ++i)
	{
		sorted_counts[i] = counts[i];
		order[i] = i;
	}
	// counts descending
	for (unsigned i = 1; i < n; ++i)
		for (unsigned j = i; j > 0 && sorted_counts[j - 1] < sorted_counts[j]; --j)
		{
			const int t = sorted_counts[j - 1]; sorted_counts[j - 1] = sorted_counts[j]; sorted_counts[j] = t;
		}
	// box indices by id descending (stable: the earlier spawn first among equal ids)
	for (unsigned i = 1; i < n; ++i)
		for (unsigned j = i; j > 0 && ids[order[j - 1]] < ids[order[j]]; --j)
		{
			const unsigned t = order[j - 1]; order[j - 1] = order[j]; order[j] = t;
		}
	for (unsigned k = 0; k < n; ++k)
		out[order[k]] = sorted_counts[k];
}

// The weapons of the set whose condition is random per run (AK and Walther; the user's choice for tas_radar_exo_loot 1,
// decision U2): the ids and sections of the last applies in this process (the frozen world's and the live one's; the last 8
// weapons). Firing one in a frozen tick gets the not-predicted notice (TasEdWorldFire). Id and section must both match.
bool TasExoRandomConditionWeapon(unsigned short id, const char* section);
