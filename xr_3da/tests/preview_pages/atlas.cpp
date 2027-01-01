// Preview page "atlas": the texture itself, white on dark, one texel per pixel.
#include "../tas_ui_preview.h"

using namespace tas_preview;

TAS_PREVIEW_PAGE(atlas)
{
	const SAtlas& atlas = *c.atlas;
	c.width = atlas.width; c.height = atlas.height;
	c.pixels.resize(atlas.pixels.size());
	for (size_t i = 0; i < atlas.pixels.size(); ++i) c.pixels[i] = Mix(kOnAccent, kWhite, (float)(atlas.pixels[i] >> 24) / 255.f);
}
