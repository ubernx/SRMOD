#pragma once

// One table for the controls, file validation, defaults and GPU parameter indices.
// The frame host is zero-filled, so a zero setting block always bypasses every pass.
namespace srmd {

enum FxGroup { FxTrace, FxBounce, FxReflection, FxSurface, FxOcclusion, FxHDR, FxCurve, FxGroups };
enum FxLayer { FxLayerGI, FxLayerReflection, FxLayerAO, FxLayerHDR, FxLayerCurves, FxLayerCount };
enum FxKey {
#define SRM_FX(group, key, title, low, high, step, initial, items) key,
#include "SrmEffectorParams.inl"
#undef SRM_FX
	FxCount
};
struct FxParam {
	FxGroup group;
	const char *name, *label;
	float low, high, step, initial;
	const char* items; // pipe separated choices, or empty for a number
};
inline const FxParam& FxInfo(int i)
{
	static const FxParam table[] = {
#define SRM_FX(group, key, title, low, high, step, initial, items) { group, #key, title, low, high, step, initial, items },
#include "SrmEffectorParams.inl"
#undef SRM_FX
	};
	return table[i];
}
struct SEffectors {
	float v[FxCount];
	unsigned char order[FxLayerCount]; // first applied to last applied
	bool Rays() const { return v[giOn] || v[reflOn]; }
	bool Any() const { return Rays() || v[aoOn] || v[hdrOn] || v[curveOn]; }
};
inline bool FxOrderValid(const SEffectors& s)
{
	unsigned seen = 0;
	for (int i = 0; i < FxLayerCount; ++i) {
		const unsigned layer = s.order[i];
		if (layer >= FxLayerCount || (seen & (1u << layer))) return false;
		seen |= 1u << layer;
	}
	return true;
}
inline FxLayer FxLayerAt(const SEffectors& s, int index)
{
	return FxLayer(FxOrderValid(s) ? s.order[index] : index);
}
inline bool FxOrderDefault(const SEffectors& s)
{
	for (int i = 0; i < FxLayerCount; ++i)
		if (FxLayerAt(s, i) != i) return false;
	return true;
}
inline SEffectors FxDefaults()
{
	SEffectors s;
	for (int i = 0; i < FxCount; ++i) s.v[i] = FxInfo(i).initial;
	for (int i = 0; i < FxLayerCount; ++i) s.order[i] = (unsigned char)i;
	return s;
}

} // namespace srmd
