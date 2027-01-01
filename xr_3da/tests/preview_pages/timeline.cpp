// Preview page "timeline" of the timeline (see timeline_common.h): eight seconds from tick 0, no live path, the first jump selected.
#define _CRT_SECURE_NO_WARNINGS
#include "timeline_common.h"

TAS_PREVIEW_PAGE(timeline) { timeline_scene::Render(c, timeline_scene::eVariantPlain); }
