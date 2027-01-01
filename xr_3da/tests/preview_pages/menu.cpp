// Preview page "menu": the main menu open under the top bar's menu button, the pointer on its
// fourth item, over the same scene as topbar_outline.
#define _CRT_SECURE_NO_WARNINGS
#include "panels_common.h"

TAS_PREVIEW_PAGE(menu)
{
	panels_scene::Render(c, true);
}
