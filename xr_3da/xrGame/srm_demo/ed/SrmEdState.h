#pragma once

// What the demo editor remembers between frames (spec H.10.2, H.10.3). Pure data: CEdShell owns the one object, the
// panels read it, commands change it. Start from "SEdState s = {};".
//
// A drag: the part under the pointer fills SEdState::drag at the press ("before" is the project as it is then) and emits
// commands while it moves. The shell ends it. On release it gives "before" to the undo list if "changed" is set; on Esc it
// puts "before" back. Then drag = SEdDrag().

#include "SrmEdTypes.h"
#include "../../srm_ui/SrmUiTimelineMath.h"

namespace srmd { namespace ed {

enum EEdSel    { eSelNone = 0, eSelShot, eSelKeys, eSelSpeed, eSelRange, eSelBookmark };
enum EEdViewId { eViewNone = 0, eViewFree, eViewFollow, eViewFirst, eViewThird, eViewPath };                  // the keys 1 to 5 (H.4)
enum EEdDrag   { eDragNone = 0, eDragPlayhead, eDragKeys, eDragSpeedKey, eDragRangeIn, eDragRangeOut, eDragHandle, eDragNumber };
enum EEdDialog { eDialogNone = 0, eDialogRender, eDialogCheck, eDialogMenu, eDialogHelp };

// shot belongs to the kinds 1 and 2, keys (ascending) to 2, index to 3, 4 and 5.
struct SEdSelection { int kind; int shot; std::vector<int> keys; int index; };       // kind: 0 none, 1 shot, 2 keys, 3 speed key, 4 range, 5 bookmark
struct SEdView      { int active; float free_pos[3], free_yaw, free_pitch, free_roll, free_fov, fly_speed;
                      float follow_yaw, follow_pitch, follow_dist, follow_lag; bool chase; int last_view;   // last_view: where CMD_PATH_VIEW goes back to
                      float roll_speed;                                              // degrees per second, of the eased roll (EdFreeCamStep)
                      float third_yaw, third_pitch, third_dist, third_height, third_lag; };   // the third person view (H.4): offsets about the recorded direction
// frozen: the model shows frozen_us, not t_us, because a freeze shot holds the world in the path view (extra K.2).
struct SEdPlay      { bool playing; int direction; float speed; int64_t t_us, return_us; bool loop; int loop_range; bool frozen; int64_t frozen_us; };   // direction: 1 or -1
struct SEdDrag      { int kind; int index, axis; float start[4]; int64_t start_t; bool changed; SEdProject before; };
// One tick of map is a millisecond, counted from map_origin_us, which moves with the view (H.3).
struct SEdState     { SEdView view; SEdPlay play; SEdSelection sel; SEdDrag drag; srmui::STimelineMap map; int64_t map_origin_us;
                      bool show_outline, show_inspector, grid, hud; int dialog; unsigned focus_field;
                      bool effects_open, effects_bypass;
                      bool trail;                                                    // the actor's way in the world view (extra K.3)
                      bool plugin, plugin_open, plugin_wide; };                      // a plug-in is loaded (SrmEdPlugin.h); its panel is shown, in the right column; it is wide

}}
