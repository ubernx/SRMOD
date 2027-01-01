// Preview page "timeline_wide" of the timeline (see timeline_common.h): the whole path, an item horizon with its button, the simulation's front running.
#define _CRT_SECURE_NO_WARNINGS
#include "timeline_common.h"

TAS_PREVIEW_PAGE(timeline_wide) { timeline_scene::Render(c, timeline_scene::eVariantWide); }
