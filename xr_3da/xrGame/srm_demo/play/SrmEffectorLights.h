#pragma once

#include "SrmEffectorRays.h"
#include <cmath>

namespace srmd { namespace play { namespace effector_world {

inline float lightRoot(float x)
{
#ifdef XRCORE_API
    return _sqrt(x);
#else
    return std::sqrt(x);
#endif
}

// Match Light_DB::Update and R2's combine pass. The tracer stores the
// direction *towards* the sun. R2A folds its static sun into the combine
// pass even when the dynamic shadow pass is switched off.
inline void applyR2Environment(FxWorld& out, bool staticSun, bool dynamicSun,
                               float solar, float hemi, float ambient)
{
    const float x=out.sunDir[0], y=out.sunDir[1]+.75f, z=out.sunDir[2];
    const float length=lightRoot(x*x+y*y+z*z);
    if(length>.001f) {
        out.sunDir[0]=x/length;
        out.sunDir[1]=y/length;
        out.sunDir[2]=z/length;
    }
    if((!staticSun && !dynamicSun) || solar<0) solar=0;
    for(unsigned i=0;i<3;++i) {
        out.sunColor[i]*=solar;
        out.sky[i]*=hemi;
        out.ambient[i]*=ambient;
    }
}

inline void insertLight(FxWorld& out, const FxLight& light, float (&dist)[64], float cameraDistance)
{
    float d=cameraDistance>light.range ? cameraDistance-light.range : 0.f;
    unsigned i=0;
    while(i<out.lightCount && dist[i]<=d) ++i;
    if(i>=64) return;
    if(out.lightCount<64) ++out.lightCount;
    for(unsigned k=out.lightCount-1;k>i;--k)
    { out.lights[k]=out.lights[k-1]; dist[k]=dist[k-1]; }
    out.lights[i]=light; dist[i]=d;
}

// Slots go to what looks largest from the camera. The floor keeps small
// props near the camera ahead of distant people. A lit lamp counts as 1 m
// wide, because its reflection stays visible much farther than its shape.
inline float FxActorRank(float distance, float radius, bool lit=false)
{
    const float least=lit ? 1.f : .35f;
    const float d=distance>radius ? distance-radius : 0.f;
    return d/(radius>least ? radius : least);
}

// R1 does not label emissive shader passes. These single-part stock
// covers have an emissive counterpart in R2. Never infer it from a
// generic glass suffix or from the shape of the parent fixture.
inline bool r1LightCover(const char* visual)
{
    if(!visual) return false;
    auto matches=[visual](const char* path) {
        const char* text=visual;
        while(*path) {
            char c=*text++;
            if(!c && *path=='.') return true; // optional .ogf extension
            if(c>='A' && c<='Z') c=char(c+'a'-'A');
            if((c=='/' ? '\\' : c)!=*path++) return false;
        }
        return !*text;
    };
    return matches("physics\\light\\new_light\\light_alarm_glass.ogf") ||
           matches("physics\\light\\new_light\\light_white_glass.ogf");
}

// Store a box, or a cylinder along its third axis, as kFxSolidLimbs limbs.
// The axes are the posed axes of the shape, still with the scale of its matrix,
// and half holds the unscaled half sizes. Each row maps a world offset to -1..1.
// reach receives the half size of the enclosing world box.
inline void solidLimbs(const float (&axes)[3][3], const float (&half)[3], const float (&center)[3],
                       bool cylinder, FxLimb* limbs, float (&reach)[3])
{
    for(float& r : reach) r=0;
    for(unsigned k=0;k<kFxSolidLimbs;++k) {
        const float* a=axes[k];
        const float scale=lightRoot(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]);
        const float size=half[k]*scale>.01f ? half[k]*scale : .01f;
        FxLimb& limb=limbs[k];
        limb={};
        limb.radius=-1;
        for(unsigned i=0;i<3;++i) {
            const float unit=a[i]/scale;
            limb.axis[i]=unit/size;
            reach[i]+=(unit<0 ? -unit : unit)*size;
        }
    }
    for(unsigned i=0;i<3;++i) limbs[0].center[i]=center[i];
    limbs[0].pad=cylinder ? 1.f : 0.f;
}

// Match the lamp bone before merging level lights. Two nearby recorded
// sources are ambiguous regardless of their camera-distance ordering.
inline unsigned bulbTint(const FxWorld& world, const float* pos)
{
    const FxLight* match=nullptr;
    float peak=0;
    for(unsigned i=0;i<world.lightCount;++i) {
        const FxLight& lamp=world.lights[i];
        if(lamp.indirectOnly || lamp.range<=0 || !std::isfinite(lamp.range)) continue;
        const float x=lamp.pos[0]-pos[0], y=lamp.pos[1]-pos[1], z=lamp.pos[2]-pos[2];
        if(!(x*x+y*y+z*z<=.03f*.03f)) continue;
        float brightest=0;
        for(float c:lamp.color) {
            if(!std::isfinite(c)) { brightest=0; break; }
            if(c>brightest) brightest=c;
        }
        if(brightest==0) continue;
        if(match) return 0;
        match=&lamp;
        peak=brightest>.5f ? brightest : .5f;
    }
    if(!match) return 0;
    unsigned rgb=0;
    for(float c:match->color) {
        const unsigned byte=c>0 ? unsigned(255.f*lightRoot(c/peak)+.5f) : 0u;
        rgb=(rgb<<8)|(byte>255u ? 255u : byte);
    }
    return rgb;
}

inline void selectLevelLights(FxWorld& out, const std::vector<FxLight>& lamps, bool allowR1,
                              float (&dist)[64], float (*cameraDistance)(const float*))
{
    // Disabled lamps must never compete with recorded lights for a slot.
    if(out.deferred && !allowR1) return;
    for(const FxLight& lamp : lamps)
        insertLight(out,lamp,dist,cameraDistance(lamp.pos));
}

}}} // namespace srmd::play::effector_world
