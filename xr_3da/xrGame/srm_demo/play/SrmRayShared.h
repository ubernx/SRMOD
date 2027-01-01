#pragma once

#include "SrmEffectorRays.h"

namespace srmd {

// One private mapping per scene, one request in flight. Initially the payload
// contains triangles then texture pixels. After Build it holds the ray map.
// No native pointers, handles or size_t cross the Win32/x64 boundary here.
struct RayExchange {
	enum : unsigned { Version = 15, Build = 1, Trace, Stop };
	// Exit codes. OtherVersion: a helper that was built from another version of
	// this file. Never 1, which helpers up to version 13 return for a mismatch.
	enum { OtherVersion = 3, Failed = 4 };
	unsigned version, headerBytes, command, ok;
	unsigned triangles, texels, width, height, mapWidth, mapHeight, revision;
	FxCamera camera;
	FxWorld world;
	SEffectors settings;
	char message[256];
	// Separate from the output so a cached trace can reuse its last map.
	unsigned sourceWidth, sourceHeight, subframe;
	FxTexel source[kFxSceneWidth*kFxSceneHeight];

	static constexpr unsigned bytes(unsigned triangles, unsigned texels,
		unsigned width = kFxMaxWidth, unsigned height = kFxMaxHeight)
	{
		const unsigned input = triangles * sizeof(FxTri) + texels * sizeof(unsigned);
		const unsigned output = FxRayBytes(width, height, true);
		return sizeof(RayExchange) + (input > output ? input : output);
	}

	static bool validDimensions(unsigned width, unsigned height, unsigned mapWidth, unsigned mapHeight)
	{
		return width && height && width <= kFxMaxWidth && height <= kFxMaxHeight &&
			mapWidth && mapHeight && mapWidth <= width && mapHeight <= height;
	}
};

static_assert(sizeof(RayExchange) + 1ull*kFxTriangleLimit*sizeof(FxTri)
	+ 1ull*kFxMaxTiles*kFxTilePixels*sizeof(unsigned) <= 0xffffffffull, "Scene mapping exceeds DWORD");
static_assert(sizeof(RayExchange) + 9ull*kFxMaxWidth*kFxMaxHeight*sizeof(FxTexel) <= 0xffffffffull,
	"Ray mapping or UAV with resolve and scratch exceeds DWORD");

} // namespace srmd
