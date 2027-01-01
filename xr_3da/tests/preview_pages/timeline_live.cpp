// Preview page "timeline_live" of the timeline (see timeline_common.h): the demo with a live path, notices and the work range's end.
#define _CRT_SECURE_NO_WARNINGS
#include "timeline_common.h"

TAS_PREVIEW_PAGE(timeline_live) { timeline_scene::Render(c, timeline_scene::eVariantLive); }
