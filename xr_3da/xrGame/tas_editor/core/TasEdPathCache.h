#pragma once

// The last path of a project, stored next to its script as <script file>.path, so that the editor
// can show it again without a run (spec 13). Definitions are in TasEdPathCache.inl.
//
// File layout: the 8 bytes "TASPATH" and a 0 byte, an SPathCacheHeader, then sample_count SSample
// records, all in the machine's binary layout (the file is a cache, not an interchange format).
// Each record is sizeof(SSample) bytes; bytes past sample_used (none in this layout) are written as
// 0. ReadPathCache returns FALSE, and leaves its outputs alone, for a missing file, a file whose
// magic, version, record size or field count differs from this build's, and a file whose length is
// not exactly the magic plus the header plus sample_count records, or whose sample_used differs, or
// whose finish_tick is neither -1 nor one of its samples, and a file with a sample that cannot be a
// sample of a path (a position, velocity, view, body position or condition that is not finite, a
// cell range that ends before it begins, a flag this build does not write). A file of another
// version than kPathCacheVersion is refused: its path is predicted again.
// ReadPathCacheHeader makes the same checks of the header and the length without reading the
// samples (the open learns a path's length from it). WritePathCache writes
// to <file>.tmp, moves the old cache to <file>.old, moves the new one to <file> and then removes
// <file>.old; when a step fails the old cache stays as <file> or is moved back there from
// <file>.old, and <file>.tmp is removed. If moving it back fails as well, the old cache is left as
// <file>.old and nothing is at <file>.
//
// A change of SSample (a field added, removed or retyped) must raise kPathCacheVersion and set
// kSampleFields, kSampleSize and kSampleUsedBytes to the new layout. The static_asserts here and
// in the .inl see only sizeof(SSample) and the offset at which bag ends; they do not see a
// field retyped or reordered without a change of these (C++ has no way to list a struct's members). SSample has 4 bytes
// of tail padding now (132 used of 136, its alignment is 8): a field added after bag fills it without growing sizeof,
// which fails the assert on kSampleUsedBytes in the .inl.

#include <string>
#include "TasEdPath.h"

namespace tased {

enum { kPathCacheVersion = 21 };        // 21: the frozen world models the held grenade item, a take at the actor's origin (design 2026-12-11-tas-cnpp-pipe-climb, A9; old caches hold the hand take); 20: tas_grenade_stable: the bit 30 object <section>|stable and the fragment class s (design 2026-12-09-tas-grenade-stable, S13); 19: the frozen world predicts grenades, notice bits 30 and 31 (design 2026-12-08-tas-grenade-prediction, N16; old caches hold paths cut at the first throw, without the type switch and the blasts); 18: a thrown bolt wakes the predicted electras (design 2026-12-07-tas-electra-bolt, B6; old caches hold paths whose electras never saw the bolt); 17: the frozen world runs medkits and bandages (design 2026-12-07-tas-eat-prediction, M6; old caches hold paths with the eat left out); 16: the frozen world runs the electras, notice bit 29 (design 2026-12-06-tas-electra-prediction; old caches hold paths without the strikes); 15: a restrictor whose logic is dead raises no scripted-zone notice (design 2026-12-05-tas-editor-hardreload-boot, H5; old caches hold paths with that notice); 14: the frozen world predicts reloads (design 2026-12-05-tas-reload-prediction, R7; old caches hold paths with a reload left out); 13: the frozen world predicts drops (design 2026-12-05-tas-drop-prediction, D7; old caches hold paths cut at a drop); 12: notice bits 26-28, the switch-0 UI notices (plan 2026-12-03-tas-loot-live-vs-true, D; old caches hold paths without them); 11: SSample's judge fields weight, items, belt, inv_hash, bag (plan 2026-12-03-tas-loot-live-vs-true, E1); 10: dead bodies settle in the frozen world; notice bit 24 (design 2026-12-01-tas-corpse-ragdoll-prediction); 9: the frozen world simulates touched physics objects and thrown projectiles (design 2026-11-27-tas-physics-prediction; notice bit 23, old caches hold paths without them); 8: a prediction goes on past fire and zoom (old caches hold paths cut at one); 7: SSample::item, and a prediction goes on past every pulse (old caches hold paths cut at one); 6: the rejected mark and the stall reason of a levelchange(1) gate changed what a path holds; 5: two more notice bits (level change approved/rejected); 4: the header stores the path's finish (finish_tick)
enum { kSampleFields = 31 };            // the scalar values of SSample, array elements counted one by one
enum { kSampleSize = 136 };             // sizeof(SSample), 132 bytes in use, 4 bytes of tail padding
enum { kSampleUsedBytes = 132 };        // the offset just past SSample's last named field, stored as sample_used
static_assert(sizeof(SSample) == kSampleSize, "changed SSample: raise kPathCacheVersion and set kSampleSize, kSampleFields and kSampleUsedBytes");

// finish_tick: the sample of the tick on which the path's program finished (IEditorModel::FinishTick),
// -1 when it did not; the comparison's End row reads it (IEditorModel::CompareFinishTick).
struct SPathCacheHeader { unsigned version; unsigned script_hash; unsigned start_hash; float tick_seconds; unsigned sample_count; unsigned sample_size; unsigned sample_fields; unsigned sample_used; int finish_tick; };
bool WritePathCache(const std::string& file, unsigned script_hash, unsigned start_hash, float tick_seconds, const CPath& path, int finish_tick = -1);
bool ReadPathCache(const std::string& file, SPathCacheHeader& out_header, CPath& out_path);    // FALSE for a missing, truncated, foreign or other-layout file, or one with an impossible sample
bool ReadPathCacheHeader(const std::string& file, SPathCacheHeader& out_header);               // the header alone, with the checks of ReadPathCache but for the samples
unsigned ScriptHash(const std::string& event_source);                                            // FNV-1a of the joined event text

}
