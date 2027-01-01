#pragma once

// The editor's interface state that is not part of the document: selection, which panels are
// shown, snapping, camera mode, timeline pan and zoom, the palette's armed tile and option strip
// (spec X5, X6), loop playback (X11) and the opening glide (X1). The shell owns one SViewState;
// panels read and change it. Definitions are in TasEdViewState.inl.

#include <vector>
#include "TasEdCamera.h"

namespace tased {

enum ESnapMode { eSnapOff = 0, eSnapPath, eSnapGround, eSnapGrid };
struct SViewState {
	std::vector<int> selected_nodes; int hot_node;
	bool show_outline, show_inspector, show_palette, show_stats, panels_hidden;
	ESnapMode snap; bool snap_on; float grid_step, angle_step;
	ECameraMode camera;
	float timeline_first_tick, timeline_ticks_visible;      // pan and zoom
	int palette_tab;
	bool menu_open;
	int armed_element; bool armed_sticky;                    // spec X5: a tile that was clicked and waits for its target; -1 none
	// spec X15: the ruler, armed from the palette's Ruler tile; the first click in the world sets point a,
	// the second point b (ruler_points 0, 1, 2); Esc or arming something else clears it.
	bool ruler_on; int ruler_points; float ruler_a[3], ruler_b[3];
	int jump_keys; int jump_side; bool jump_keys_this_jump_only;   // spec X6: option strip of the Macros tab; keys 0 none, 1 W, 2 W+A, 3 W+D, 4 A, 5 D; side 0 auto, 1 left, 2 right
	bool loop_selection; unsigned play_started_at;           // spec X11
	float intro_time;                                        // spec X1: seconds since the session's first frame in Edit, drives the opening camera glide
	bool settings_open;                                      // spec 11.1: the menu's panel shows the settings page instead of its items (while menu_open)
};

// Nothing selected, outline, inspector and palette shown, snap to the path, free camera, eight
// seconds of 10 ms ticks visible from tick 0, the Triggers tab, nothing armed.
void DefaultViewState(SViewState& out);

}
