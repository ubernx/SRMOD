#pragma once

// The elevator zone highlight's host (spec 9, 10, 11, 12, 14): the console flag, the hooks the engine
// calls, the zone cache of the current level and the development commands. With the flag off every
// hook tests it (and frees a cache that is left) and returns. The callers declare the hooks themselves
// (Level.cpp, GamePersistent.cpp), as they do TasEdRenderLevelTail.

extern BOOL g_tas_highlight_elevator_zone;	// console_commands.cpp, "tas_highlight_elevator_zone"

void TasLiftZoneRenderPostProcess();	// GamePersistent.cpp, OnRenderPPUI_main: the depth-tested world pass
void TasLiftZoneRenderLevelTail();	// Level.cpp, CLevel::OnRender: the same pass when the first hook did not run this frame
void TasLiftZoneLevelDestroy();		// Level.cpp, ~CLevel: the level's zones are dropped

namespace tased {

class CWorldDrawList;
struct SVec;

// Builds what is due (the cache on the first call, then candidates of buckets near the eye within the frame's work)
// and appends the zones around the eye's plan position x, z to list (fill and outline in the depth-tested
// pass; with see_through_outline the outline also faint in the see-through pass). False with the flag
// off or without a level (or a level whose static mesh is empty).
bool LiftZoneCollect(CWorldDrawList& list, float x, float z, bool see_through_outline);
// "tas_editor_dev zone [<x> <y> <z>]": "zone pos=<x>,<y>,<z> in=<0|1> tri=<id> exact=<0|1> drawn=<0|1>"
// from the point rule at the first non-passable upward triangle under at (the actor's position when at
// is NULL); drawn: the position lies in a fill triangle of what the cache draws there: the zone of the hit
// triangle or of a candidate of the small box query at the position that is a copy of it (SameFace) or an exactly
// flat upward triangle at its float height whose plan holds the position (a plane twin; the overlap is drawn by the
// smaller id). Each is built on the spot as the cache builds it, with the cache's copy flag, so a candidate whose
// lower copy draws keeps none (the cache is not used, so it works with the flag off). No triangle:
// "zone pos=<x>,<y>,<z> in=0 tri=none exact=0 drawn=0".
void LiftZoneDevZone(const Fvector* at);
// "tas_editor_dev zonestats": "zonestats flag=<0|1> cache=<none|level> candidates=<n> buckets=<built>/<all>
// pieces=<n> dropped=<n> path=<none|world|editor> frame_tris=<n> frame_lines=<n> near=<built>/<n> cut=<0|1> copies=<n>".
// pieces counts convex pieces; near: n buckets lie within 80 m in plan of the eye, built of them are built (the eye
// the zones were last built around when that list was handed to the renderer in the last two device frames, else
// the device's camera position);
// cut is 1 when the last emit stopped at a budget and left out zones of built buckets within 80 m.
// copies counts the built candidates that keep no zone because a copy of them with a smaller id draws it (spec 7.2,
// step 7).
void LiftZoneDevStats();
// "tas_editor_dev zonebuild": "zonebuild frames=<n> units=<total> ms=<total> max_ms=<worst frame> max_units=<largest
// frame work> max_cand_units=<largest candidate> max_cand_ms=<slowest single candidate>" since the cache was created;
// frames counts the frames that built at least one candidate, the maxima are plain maxima (units: the largest work of
// one frame, the largest units of one candidate), the times come from QueryPerformanceCounter, called directly inside
// the build step (no CTimer), at 0.01 ms. No cache: "zonebuild cache=none".
void LiftZoneDevBuild();
// The editor's call before RenderSetFrame (TasEdFrame.cpp, spec 13): with the flag off it returns world
// untouched (the shell's list, or NULL). Otherwise it fills a list this file keeps: a copy of world when
// there is one (NULL in first person: the shell draws no world layer there), then the zones around eye (the
// editor camera's position in the free, follow and top views; NULL in first person: the device's camera position,
// the actor's camera) with the faint see-through outline, and returns that list (zonestats path=editor).
const CWorldDrawList* LiftZoneEditorWorld(const CWorldDrawList* world, const SVec* eye);

}
