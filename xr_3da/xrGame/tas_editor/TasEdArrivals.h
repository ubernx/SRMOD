#pragma once

// The list of levels and the arrival points into a level (spec 10.3, 4.2; research map 07,
// sections 4 and 5.3). Both are read-only views: nothing here writes a file or changes game state.
// They work in the main menu, where no level and no ALife simulator exist: the levels come from
// the game graph, which the engine loads at application start, and the arrival points from the
// spawn file, read once per process through the file system and kept.

namespace tased {

struct SLevelInfo { string64 name; u32 id; bool present_on_disk; };
struct SArrival { string64 level_name; string64 from_level; string128 changer_name; u16 game_vertex; u32 level_vertex; Fvector position; Fvector angles; bool silent; };

void LevelList(xr_vector<SLevelInfo>& out);                       // from the game graph; works in the main menu
void ArrivalList(LPCSTR level_name, xr_vector<SArrival>& out);    // one per level changer that leads into the level; read once per process from the spawn file through the file system

}
