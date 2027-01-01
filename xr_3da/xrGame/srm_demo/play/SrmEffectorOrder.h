#pragma once

#include "../../../srm_demo/SrmEffectors.h"

namespace srmd {

// World reflections read the finished colour of the preceding layer, even
// when GI is immediately below them. Both passes share the same ray map.
struct FxStep {
	FxLayer layer;
	bool diffuse, specular;
	bool IsRay() const { return layer == FxLayerGI || layer == FxLayerReflection; }
};

struct FxOrder {
	FxStep steps[FxLayerCount];
	int count, early;
	bool lateRays;

	explicit FxOrder(const SEffectors& settings) : count(0), early(0), lateRays(false)
	{
		const float* v = settings.v;
		if (settings.Rays() && v[rayDebug]) {
			steps[count++] = {FxLayerGI, false, false};
			return;
		}
		const bool worldSpec = v[reflOn] && v[reflStrength] > 0;
		const bool giSpec = !worldSpec && v[giOn] && v[giSpecQuality];
		const bool diffuse = v[giOn] && v[giQuality];
		const bool enabled[] = {diffuse || giSpec, worldSpec, v[aoOn] != 0, v[hdrOn] != 0, v[curveOn] != 0};
		for (int i = 0; i < FxLayerCount; ++i) {
			const FxLayer layer = FxLayerAt(settings, i);
			if (!enabled[layer]) continue;
			FxStep& step = steps[count++];
			step = {layer, layer == FxLayerGI && diffuse, layer == FxLayerReflection || (layer == FxLayerGI && giSpec)};
			// Only the leading ray passes can run before R2 draws particles.
			if (step.IsRay()) {
				if (early == count-1) ++early;
				else lateRays = true;
			}
		}
	}
};

} // namespace srmd
