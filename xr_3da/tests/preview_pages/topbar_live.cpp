// Preview page "topbar_live": the scene of topbar_outline with the live prediction (plan 3 Task 9): the
// prediction chip starts with LIVE. Run at 1920 by 1080 and at 1280 by 720.
#define _CRT_SECURE_NO_WARNINGS
#include "panels_common.h"

TAS_PREVIEW_PAGE(topbar_live)
{
	panels_scene::Render(c, false, true);
}
