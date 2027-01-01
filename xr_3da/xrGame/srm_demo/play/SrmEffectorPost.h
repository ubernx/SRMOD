#pragma once

#include <d3d9.h>
#include "SrmEffectorRays.h"

namespace srmd
{
// Borrowed only for one synchronous draw. The exposure texture can be
// overwritten by R2 before it returns for the forward pass.
struct FxSkyInput
{
    IDirect3DBaseTexture9 *cubes[2], *exposure;
    float color[3], weight, rotation, fogColor[3];
};
struct FxPostInput
{
    IDirect3DDevice9* device;
    IDirect3DSurface9* target;
    IDirect3DSurface9* depth;
    IDirect3DTexture9 *position, *normal;
    IDirect3DTexture9 *diffuse, *accumulator;
    unsigned stage; // 0 single pass, 1 R2 opaque, 2 R2 forward and post
    unsigned width, height;
    float projX, projY, dt;
    float fogNear, invFogRange;
    bool cut, moving;
    FxRayGrid grid;
    FxRayMap map;
    FxCamera camera;
    const FxSkyInput* sky;
    // Both endpoints of the sky gradient already included in the ray map.
    float traceAmbient[3], traceSky[3];
    void setTraceGradient(const FxWorld& world, const SEffectors& settings)
    {
        // The tracer uses default bounce settings when GI is disabled.
        const float gain=.55f*(settings.v[giOn] ? settings.v[giSky] : FxInfo(giSky).initial);
        for(unsigned i=0;i<3;++i) {
            traceAmbient[i]=world.ambient[i]*gain;
            traceSky[i]=world.sky[i]*gain;
        }
    }
};
// Packed pixels remain valid until the next capture, release or device change.
bool EffectorCapture(const FxPostInput& in, bool srgb, FxSceneInput& scene, char (&error)[256]);
bool EffectorPost(const FxPostInput&, const SEffectors&, char (&error)[256]);
void EffectorPostRelease();
}
