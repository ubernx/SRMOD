// Definitions of core/TasEdViewState.h.

#include "TasEdViewState.h"

namespace tased {

void DefaultViewState(SViewState& out)
{
	out.selected_nodes.clear(); out.hot_node = -1;
	out.show_outline = true; out.show_inspector = true; out.show_palette = true; out.show_stats = false; out.panels_hidden = false;
	out.snap = eSnapPath; out.snap_on = true; out.grid_step = 0.5f; out.angle_step = 5.f;
	out.camera = eCameraFree;
	out.timeline_first_tick = 0.f; out.timeline_ticks_visible = 800.f;
	out.palette_tab = 0;
	out.menu_open = false;
	out.armed_element = -1; out.armed_sticky = false;
	out.ruler_on = false; out.ruler_points = 0;
	for (int k = 0; k < 3; ++k) out.ruler_a[k] = out.ruler_b[k] = 0.f;
	out.jump_keys = 0; out.jump_side = 0; out.jump_keys_this_jump_only = false;
	out.loop_selection = false; out.play_started_at = 0;
	out.intro_time = 0.f;
	out.settings_open = false;
}

}
