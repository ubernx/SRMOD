// Preview page "topbar_outline": the top bar with the transport and the status chips, the outline
// with the first jump row selected, two toasts, and the other panels as empty glass, over a
// stand-in world. The data is the fake model's demo script.
#define _CRT_SECURE_NO_WARNINGS
#include "panels_common.h"

TAS_PREVIEW_PAGE(topbar_outline)
{
	panels_scene::Render(c, false);
}
