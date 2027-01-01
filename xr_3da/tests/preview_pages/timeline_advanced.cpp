// Preview page "timeline_advanced" of the timeline (see timeline_common.h): an advanced world, the epoch's marker with the pointer on it.
#define _CRT_SECURE_NO_WARNINGS
#include "timeline_common.h"

TAS_PREVIEW_PAGE(timeline_advanced) { timeline_scene::Render(c, timeline_scene::eVariantAdvanced); }
