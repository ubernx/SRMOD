// Preview page "timeline_zoomed" of the timeline (see timeline_common.h): a second and a bit around the second jump, a live path, the pointer on a pip (tooltip).
#define _CRT_SECURE_NO_WARNINGS
#include "timeline_common.h"

TAS_PREVIEW_PAGE(timeline_zoomed) { timeline_scene::Render(c, timeline_scene::eVariantZoomed); }
