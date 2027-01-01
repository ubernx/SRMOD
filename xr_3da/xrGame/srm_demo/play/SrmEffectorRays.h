#pragma once

#include "../../../srm_demo/SrmEffectors.h"
#include <vector>

namespace srmd {

// Pripyat, the largest stock level, needs 3,092,706 triangles.
enum { kFxTriangleLimit = 3200000, kFxMaxWidth = 3840, kFxMaxHeight = 2160 };

struct FxRayGrid {
	unsigned width, height;       // primary rays
	unsigned mapWidth, mapHeight; // filtered result sent to D3D9
};
// In Fast movement the wide filter shares one diffuse sample per receiver.
// Leave inspection, paused shots, exports and unfiltered previews untouched.
inline SEffectors FxTraceSettings(SEffectors settings, bool moving)
{
	if (moving && settings.v[rayPreview]==0 && settings.v[giFilter] && !settings.v[rayDebug]
		&& settings.v[giOn] && settings.v[giQuality]>1)
		settings.v[giQuality]=1;
	return settings;
}

inline FxRayGrid FxGrid(unsigned frameWidth, unsigned frameHeight, const SEffectors& settings, bool moving)
{
	static const unsigned rows[] = {180,270,450,720,1080,1440,kFxMaxHeight};
	const unsigned scale = unsigned(settings.v[rayScale]);
	if (!frameWidth || !frameHeight || scale>=sizeof(rows)/sizeof(rows[0])) return {};
	unsigned h = rows[scale];
	// Legacy projects keep their frame-size ceiling. The two higher choices
	// explicitly opt into tracing subpixels, even on a smaller monitor.
	if (moving && settings.v[rayPreview]!=1) {
		const unsigned cap = settings.v[rayPreview]==0 ? 270 : 450;
		if (h>cap) h=cap;
	}
	if (h<=1080 && h>frameHeight) h=frameHeight;
	// Preserve the original width cap on wide monitors. Projection follows
	// the camera independently of sample spacing on either axis.
	const unsigned maxWidth = h<=1080 ? 1920 : kFxMaxWidth;
	unsigned w = (frameWidth*h + frameHeight/2)/frameHeight;
	if (w>maxWidth) w=maxWidth;
	if (!w) w=1;
	return {w,h,w>frameWidth ? frameWidth : w,h>frameHeight ? frameHeight : h};
}

// Rows of one submission, a multiple of the eight rows of a tile unless all of
// them fit. A submission must stay far below the two seconds of the driver
// watchdog, so the budget counts rays and not only pixels. Up to eight rays per
// pixel fit a whole 1080p grid with DXR, which holds for the defaults.
inline unsigned FxStripRows(const SEffectors& settings, unsigned width, unsigned height, bool dxr)
{
	const float* v = settings.v;
	const unsigned diffuse = v[giOn] && v[giQuality] ? 1u<<(unsigned(v[giQuality])-1) : 0;
	const unsigned specular = v[reflOn] && v[reflStrength]>0 ? unsigned(v[reflSamples]) :
		v[giOn] && v[giSpecQuality] ? 1u<<(unsigned(v[giSpecQuality])-1) : 0;
	const unsigned rays = 1+diffuse*(v[giExtend]>0 ? 2 : 1)+specular;
	const unsigned limit = 1920u*(dxr ? 1080u : 64u)*8/(rays>8 ? rays : 8)/width;
	if (height<=limit) return height;
	return limit<8 ? 8 : limit/8*8;
}

// CPU and HLSL share these layouts. All directions and distances are world-space
// (metres), except for the guide which matches the R2 view-space G-buffer.
// The low three bits hold the surface class. Bit 7 selects a texture tile in
// bits 8..17 instead of a constant sRGB colour. Bit 6 enables a separate
// coverage tile indexed by bits 18..27. UVs are two signed 16-bit
// components per vertex, normally in the level's 1/1024 tile units.
enum { kFxCutout = 64, kFxTextured = 128, kFxTile = 64, kFxTilePixels = kFxTile*kFxTile, kFxMaxTiles = 1024 };
enum { kFxMaskSize = kFxTile*4, kFxMaskShift = 18 };
// Opaque blended terrain can reuse the mask index for the road channel.
// Each word holds eight consecutive 4-bit weights, lowest nibble first.
enum { kFxRoadBlend = 8, kFxRoadSize = 1024, kFxRoadTiles = kFxRoadSize*kFxRoadSize/(8*kFxTilePixels) };
// One terrain texture can cover a whole level. For textured materials only,
// bit 28 selects a larger, contiguous colour image at the same tile address.
enum { kFxTerrainColor = 1u<<28, kFxTerrainSize = 512, kFxTerrainTiles = kFxTerrainSize*kFxTerrainSize/kFxTilePixels };
// In-range terrain UVs use four extra fraction bits (1/16384 tile).
enum { kFxFineUV = 1u<<29 };
// The surface preset and the render pass are independent. Solid R2 window
// textures write depth. Blended panes have coverage but no shadow pass.
enum { kFxOpaqueGlass = 16, kFxThinGlass = 32 };
inline unsigned FxColorTile(unsigned material) { return (material>>8)&(kFxMaxTiles-1); }
inline unsigned FxMaskTile(unsigned material) { return (material>>kFxMaskShift)&(kFxMaxTiles-1); }
// Curved receivers carry three world-space normals as 0xffRRGGBB.
// Zero keeps the true geometric plane on flat faces and collision meshes.
struct FxTri { float a[3], b[3], c[3]; unsigned material, uv[3], normal[3]; };
struct FxLight { float pos[3], range, color[3], cosCone, direction[3], indirectOnly; };
// The spatial sort moves indices with the actor. A bulb supplies a luminous
// surface for mirrors, while its parent ellipsoid still casts the shadow.
// Posed actors use the box as a broad phase only.
// Every actor can have a pose. The shader constants then just fit in 64 KiB.
enum { kFxMaxActors=96, kFxEllipsoid=0, kFxBulbOnly=1, kFxPoseBase=2, kFxMaxPoses=kFxMaxActors, kFxMaxLimbs=18 };
// The low byte of FxActor::shape selects the shape. The upper three bytes hold
// the average texture colour as 0xRRGGBB for reflections, zero if unknown.
inline unsigned FxShape(unsigned shape) { return shape&255; }
struct FxActor { float center[3]; unsigned bulb; float extent[3]; unsigned shape; };
struct FxBulb {
	float center[3], radius;
	// Subtract axis * dot(axis, v) to map the posed long axis to the
	// short radius. A zero axis describes a spherical light cover.
	float axis[3];
	unsigned tint;
};
// A solid box or cylinder of a prop takes kFxSolidLimbs consecutive limbs with
// radius -1. Their axes are the unit axes of the solid, each divided by its half
// size (at least 1 cm). The first limb holds the centre, and pad 1 marks a
// cylinder along the third axis.
enum { kFxSolidLimbs=3, kFxMaxSolids=kFxMaxLimbs/kFxSolidLimbs };
struct FxLimb {
	float center[3], radius;
	float axis[3], pad; // same contraction as FxBulb
};
struct FxWorld {
	float sunDir[3], rain, sunColor[3], deferred, sky[3], projectHits, ambient[3], fogNear;
	FxLight lights[64];
	FxActor actors[kFxMaxActors];
	FxBulb bulbs[kFxMaxActors]; // actor.bulb is a one-based index, zero means none
	// Each (shape - kFxPoseBase) owns kFxMaxLimbs slots. Zero radius ends a pose.
	FxLimb limbs[kFxMaxPoses*kFxMaxLimbs];
	unsigned lightCount, actorCount;
};
struct FxCamera {
	float origin[3], sx, right[3], sy, up[3], jitterX, forward[3], jitterY;
};
// D3D9 samples pixel i at its corner, at NDC 2*i/width-1. The ray grid uses
// pixel centres. The size is the one of the picture, not of the ray grid.
inline void FxRasterJitter(FxCamera& camera, float projX, float projY, unsigned width, unsigned height)
{
	camera.jitterX = projX + 1.f/width;
	camera.jitterY = projY - 1.f/height;
}
// Level meshes load first, then solid props stored as trees, then leaves. If a
// level exceeds the triangle limit, it loses foliage and no walls or vehicles.
enum { kFxGeometryPasses=3 };
inline unsigned FxGeometryPass(bool tree, unsigned kind) { return !tree ? 0 : kind!=1 ? 1 : 2; }
// GPU readback starts with three contiguous A16B16G16R16F planes, already in the
// format consumed by D3D9. The guide stores class + 1 in the normal length.
// Optional fourth plane stores hit NDC xy, view depth and signed clarity.
// A negative clarity reserves highlight range for a matched lamp mesh.
// Depth is positive for geometry, zero for fallback and -1 for visible sky.
// At -2, XY encodes a verified off-screen sky direction stereographically
// as .5 + .5 * direction.xz / (1 + direction.y).
// In [-3,-2), XY uses the same encoding for partially visible sky.
// The open fraction is -2 - Z and W is 1 - roughness.
// Below -3 a solid object stopped the ray beyond its shading range.
// The distance through fog is -3 - Z. Never project these as clear sky.
// For this tag only, |W| = 2 * round(32 * covered fraction) + clarity.
// With positive Z, W = 2 + clarity marks a moving body. Its proxy lies up to
// 30 cm behind the visible skin.
inline bool FxProjected(const SEffectors& settings)
{
	return settings.v[reflOn] && settings.v[reflStrength]>0 && settings.v[rayDebug]==0;
}
struct FxTexel { unsigned short rgba[4]; };
// Compact opaque image before GI. Each half-float stores an exact integer
// (8 bits of colour, 3 of view normal). Alpha is positive view depth.
enum { kFxSceneWidth=480, kFxSceneHeight=270 };
struct FxSceneInput {
	const FxTexel* pixels;
	unsigned width, height;
};
struct FxRayMap {
	const FxTexel* pixels;
	unsigned width, height, revision;
	bool projected;
	const FxTexel* plane(unsigned i) const { return pixels + i*width*height; }
};
constexpr unsigned FxRayBytes(unsigned w,unsigned h,bool projected)
{
	return (projected ? 4u : 3u)*w*h*sizeof(FxTexel);
}

// Called only for demo world frames. The view of readback memory expires on
// the next trace or release. A backend switch or level change drops the scene.
// subframe is the index inside one film frame. It moves the ray pattern, so the
// sub-frames of a film average the noise. A preview always passes zero.
bool EffectorBuild(std::vector<FxTri>& geometry, bool compute, char (&message)[256],
	const std::vector<unsigned>& atlas = {});
bool EffectorTrace(const FxCamera&, const FxWorld&, const SEffectors&, unsigned width,
	unsigned height, FxRayMap& map, char (&error)[256], unsigned mapWidth=0, unsigned mapHeight=0,
	FxSceneInput source={}, unsigned subframe=0);
void EffectorRaysRelease();

namespace play {
// What the user should know about a scene that was built with restrictions.
enum { kFxNoteLimit=1, kFxNoteCollision=2 };
bool EffectorGeometry(std::vector<FxTri>& tris, std::vector<unsigned>& atlas, unsigned& notes);
void EffectorWorld(FxWorld& out, bool reflections);
}
}
