#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <memory>
#include <emmintrin.h>
#include "SrmEffectorPost.h"
#include "SrmEffectorOrder.h"
#include "../../../srm_demo/dev/SrmFramePass.h"

namespace srmd
{
namespace
{
#include "FxPS_captureScene.h"
#include "FxPS_rays.h"
#include "FxPS_diffuseRays.h"
#include "FxPS_diffuseDetail.h"
#include "FxPS_worldRays.h"
#include "FxPS_worldDetail.h"
#include "FxPS_skyRays.h"
#include "FxPS_reflectionSource.h"
#include "FxPS_reflectionBlend.h"
#include "FxPS_worldBlended.h"
#include "FxPS_ao.h"
#include "FxPS_aoApply.h"
#include "FxPS_hdrInverse.h"
#include "FxPS_bloom.h"
#include "FxPS_blur.h"
#include "FxPS_adapt.h"
#include "FxPS_hdrOutput.h"
#include "FxPS_curves.h"


template<class T> void Drop(T*& ptr) { if(ptr) ptr->Release(); ptr=NULL; }

struct Target
{
    IDirect3DTexture9* texture;
    IDirect3DSurface9* surface;
    unsigned w,h;
    D3DFORMAT fmt;
    Target():texture(NULL),surface(NULL),w(0),h(0),fmt(D3DFMT_UNKNOWN){}
    void Release() { Drop(surface); Drop(texture); w=h=0; }
    bool Ensure(IDirect3DDevice9* device,unsigned width,unsigned height,D3DFORMAT format)
    {
        if(texture && w==width && h==height && fmt==format) return true;
        Release();
        if(!SrmCreateTarget(device,width,height,format,&texture,&surface)) return false;
        w=width; h=height; fmt=format;
        return true;
    }
};

enum Shader { Rays, WorldRays, AO, AOApply, HDRInverse, Bloom, Blur, Adapt, HDROutput, Curves, DiffuseRays, CaptureScene, WorldDetail, DiffuseDetail, SkyRays,
    ReflectionSource, ReflectionBlend, WorldBlended, ShaderCount };
const BYTE* const code[] = {
    fx_rays, fx_worldRays, fx_ao, fx_aoApply, fx_hdrInverse, fx_bloom, fx_blur, fx_adapt, fx_hdrOutput, fx_curves, fx_diffuseRays, fx_captureScene, fx_worldDetail, fx_diffuseDetail, fx_skyRays,
    fx_reflectionSource, fx_reflectionBlend, fx_worldBlended
};
bool Enlarge(const FxPostInput& in)
{
    return in.map.width<in.width || in.map.height<in.height;
}
Shader RayShader(const FxStep& step,const FxPostInput& in,const float* v)
{
    if(step.layer==FxLayerReflection) {
        if(v[reflBlend]>0) return WorldBlended;
        return Enlarge(in) && v[reflFilter]<=.5f ? WorldDetail : WorldRays;
    }
    if(step.specular) return Rays;
    return Enlarge(in) && v[giFilter]>.5f ? DiffuseDetail : DiffuseRays;
}
const D3DFORMAT kFloat=D3DFMT_A16B16G16R16F;

// Most rows have no forward receivers or sky hits. Read the signs from
// the source in batches. The destination may be a write-combined lock.
template<unsigned channel>
bool TaggedRow(const FxRayMap& map,const FxTexel* row,unsigned base,bool sse2)
{
    for(unsigned x=0;x<map.width;) {
        unsigned end=map.width;
        if(sse2 && x+8<=end) {
            const __m128i* p=reinterpret_cast<const __m128i*>(row+x);
            const __m128i a=_mm_or_si128(_mm_loadu_si128(p),_mm_loadu_si128(p+1));
            const __m128i b=_mm_or_si128(_mm_loadu_si128(p+2),_mm_loadu_si128(p+3));
            const int signs=_mm_movemask_epi8(_mm_or_si128(a,b));
            // The high byte of each packed half is at 2*channel+1,
            // repeated eight bytes later for the other texel in the pair.
            if(!(signs & (0x101<<(2*channel+1)))) { x+=8; continue; }
            if constexpr(channel==2) return true;
            else end=x+8;
        }
        for(;x<end;++x) if(row[x].rgba[channel]&0x8000) {
            if constexpr(channel==2) return true; // Negative projection depth needs weather.
            else {
                // An unlit pane with no reflection needs no forward pass.
                const unsigned k=base+x;
                const unsigned short* light=map.plane(1)[k].rgba;
                if(light[0] || light[1] || light[2] || light[3]!=0x3c00 || map.plane(2)[k].rgba[3])
                    return true;
            }
        }
    }
    return false;
}

struct Post
{
    CSrmQuad quad;
    IDirect3DPixelShader9* shaders[ShaderCount];
    IDirect3DTexture9* maps[4];
    bool dynamic[4], hasForward;
    unsigned mapW,mapH,revision;
    Target input,ping,pong,ao,hdr,bloom,temp,broad,adapt[2],lateDiffuse;
    Target capture,sky,reflection[2];
    bool hasSky=false, skyReady=false;
    IDirect3DSurface9* staging=NULL;
    std::unique_ptr<FxTexel[]> pixels;
    bool adaptValid;
    unsigned adaptIndex,adaptSource;
    Post():hasForward(false),mapW(0),mapH(0),revision(0),adaptValid(false),adaptIndex(0),adaptSource(0)
    { memset(shaders,0,sizeof(shaders)); memset(maps,0,sizeof(maps)); }

    void Release()
    {
        for(int i=0;i<ShaderCount;i++) Drop(shaders[i]);
        for(int i=0;i<4;i++) Drop(maps[i]);
        input.Release();ping.Release();pong.Release();ao.Release();hdr.Release();
        lateDiffuse.Release();
        sky.Release(); hasSky=skyReady=false;
        for(auto& target:reflection) target.Release();
        capture.Release(); Drop(staging);
        pixels.reset();
        bloom.Release();temp.Release();broad.Release();adapt[0].Release();adapt[1].Release();
        quad.Release(); mapW=mapH=revision=0; adaptValid=hasForward=false; adaptIndex=0;
    }

    // R2 can reuse rt_Color as a post-processing target before EffectorFrame.
    // Preserve its original albedo/gloss only for rays moved after a post effect.
    bool SaveDiffuse(const FxPostInput& in)
    {
        D3DSURFACE_DESC desc;
        if(FAILED(in.diffuse->GetLevelDesc(0,&desc)) ||
            !lateDiffuse.Ensure(in.device,desc.Width,desc.Height,desc.Format)) return false;
        IDirect3DSurface9* source=NULL;
        if(FAILED(in.diffuse->GetSurfaceLevel(0,&source))) return false;
        const HRESULT result=in.device->StretchRect(source,NULL,lateDiffuse.surface,NULL,D3DTEXF_NONE);
        Drop(source);
        return SUCCEEDED(result);
    }

    bool Upload(const FxPostInput& in)
    {
        if(!in.map.pixels || !in.map.width || !in.map.height) return true;
        // An empty map drops the projected plane but keeps the revision.
        if(revision && revision==in.map.revision && (!in.map.projected || maps[3])) return true;
        const int planes=in.map.projected?4:3;
        if(mapW!=in.map.width || mapH!=in.map.height)
        {
            for(int i=0;i<4;i++) Drop(maps[i]);
            mapW=in.map.width;mapH=in.map.height;
        }
        hasForward=hasSky=skyReady=false;
        const unsigned rowBytes=mapW*sizeof(FxTexel);
        const bool sse2=IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE)!=FALSE;
        for(int i=0;i<planes;i++)
        {
            if(!maps[i]) {
                dynamic[i]=SUCCEEDED(in.device->CreateTexture(mapW,mapH,1,D3DUSAGE_DYNAMIC,kFloat,D3DPOOL_DEFAULT,&maps[i],NULL));
                if(!dynamic[i] && FAILED(in.device->CreateTexture(mapW,mapH,1,0,kFloat,D3DPOOL_MANAGED,&maps[i],NULL)))
                    return false;
            }
            D3DLOCKED_RECT lock;
            if(FAILED(maps[i]->LockRect(0,&lock,NULL,dynamic[i]?D3DLOCK_DISCARD:0))) return false;
            for(unsigned y=0;y<mapH;y++)
            {
                const FxTexel* row=in.map.plane(i)+y*mapW;
                memcpy((char*)lock.pBits+y*lock.Pitch,row,rowBytes);
                if(i==3 && !hasSky) hasSky=TaggedRow<2>(in.map,row,y*mapW,sse2);
                if(i==0 && !hasForward) hasForward=TaggedRow<3>(in.map,row,y*mapW,sse2);
            }
            if(FAILED(maps[i]->UnlockRect(0))) return false;
        }
        revision=in.map.revision;
        return true;
    }
};

Post post;

void Set(IDirect3DDevice9* d,unsigned reg,float x=0,float y=0,float z=0,float w=0)
{
    const float v[]={x,y,z,w};d->SetPixelShaderConstantF(reg,v,1);
}
void Sampler(IDirect3DDevice9* d,unsigned i,bool linear)
{
    d->SetSamplerState(i,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);
    d->SetSamplerState(i,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
    d->SetSamplerState(i,D3DSAMP_MINFILTER,linear?D3DTEXF_LINEAR:D3DTEXF_POINT);
    d->SetSamplerState(i,D3DSAMP_MAGFILTER,linear?D3DTEXF_LINEAR:D3DTEXF_POINT);
    d->SetSamplerState(i,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
    d->SetSamplerState(i,D3DSAMP_SRGBTEXTURE,FALSE);
}
bool Draw(const FxPostInput& in,Shader shader,const Target& source,const Target& dest,IDirect3DTexture9* aux=NULL)
{
    Set(in.device,2,1.f/dest.w,1.f/dest.h,in.projX,in.projY);
    const CSrmQuad::SDraw draw={post.shaders[shader],source.texture,source.w,source.h,aux,dest.surface,0,0,dest.w,dest.h,1,false};
    return post.quad.Draw(draw);
}

bool SkyAvailable(const FxPostInput& in)
{
    const FxSkyInput* sky=in.sky;
    if(!sky || !in.map.projected || in.stage==2) return false;
    for(auto* cube:sky->cubes)
        if(!cube || cube->GetType()!=D3DRTYPE_CUBETEXTURE) return false;
    return sky->exposure ? sky->exposure->GetType()==D3DRTYPE_TEXTURE : in.stage==0;
}

bool RenderSky(const FxPostInput& in)
{
    const FxSkyInput& sky=*in.sky;
    IDirect3DDevice9* d=in.device;
    if(!post.sky.Ensure(d,post.mapW,post.mapH,kFloat)) return false;
    Set(d,4,2*sky.color[0],2*sky.color[1],2*sky.color[2],sky.weight);
    Set(d,5,cosf(sky.rotation),sinf(sky.rotation),sky.exposure?1.f:0.f);
    Set(d,6,sky.fogColor[0],sky.fogColor[1],sky.fogColor[2]);
    Set(d,7,in.fogNear,in.invFogRange);
    Set(d,13,in.traceAmbient[0],in.traceAmbient[1],in.traceAmbient[2]);
    Set(d,14,in.traceSky[0],in.traceSky[1],in.traceSky[2]);
    const FxCamera& cam=in.camera;
    float basis[3][4]={};
    for(int i=0;i<3;i++) {
        basis[0][i]=cam.right[i]*cam.sx;
        basis[1][i]=cam.up[i]*cam.sy;
        basis[2][i]=cam.forward[i]-basis[0][i]*cam.jitterX-basis[1][i]*cam.jitterY;
    }
    d->SetPixelShaderConstantF(8,basis[0],3);
    Sampler(d,11,false);
    for(unsigned i=14;i<16;++i) {
        Sampler(d,i,true);
        d->SetSamplerState(i,D3DSAMP_ADDRESSW,D3DTADDRESS_CLAMP);
        d->SetSamplerState(i,D3DSAMP_MIPFILTER,D3DTEXF_LINEAR);
        d->SetSamplerState(i,D3DSAMP_MAXMIPLEVEL,0);
        d->SetSamplerState(i,D3DSAMP_MIPMAPLODBIAS,0);
    }
    const bool ready=SUCCEEDED(d->SetTexture(7,sky.exposure?sky.exposure:post.maps[2])) &&
        SUCCEEDED(d->SetTexture(11,post.maps[3])) && SUCCEEDED(d->SetTexture(14,sky.cubes[0])) &&
        SUCCEEDED(d->SetTexture(15,sky.cubes[1])) && Draw(in,SkyRays,post.input,post.sky);
    d->SetTexture(7,NULL); d->SetTexture(11,NULL);
    d->SetTexture(14,NULL); d->SetTexture(15,NULL);
    return ready;
}

bool Ensure(const FxPostInput& in,const SEffectors& settings,SrmPassError& error,D3DFORMAT picture)
{
    if(post.quad.Device()!=in.device) { post.Release(); if(!post.quad.Create(in.device,error)) return false; }
    const bool map=in.map.pixels && in.map.width && in.map.height;
    const bool ray=settings.Rays() && map;
    const bool native=in.position && in.normal;
    const bool aoNeeded=settings.v[aoOn] && (native || map);
    const bool hdrNeeded=settings.v[hdrOn]!=0;
    bool needed[ShaderCount]={false,false,aoNeeded,aoNeeded,hdrNeeded,hdrNeeded,hdrNeeded,hdrNeeded,hdrNeeded,settings.v[curveOn]!=0};
    if(ray) {
        const FxOrder order(settings);
        needed[SkyRays]=settings.v[reflOn] && SkyAvailable(in);
        for(int i=0;i<order.count;i++)
            if(order.steps[i].IsRay()) needed[RayShader(order.steps[i],in,settings.v)]=true;
        needed[ReflectionSource]=needed[ReflectionBlend]=needed[WorldBlended];
    }
    if(!needed[WorldBlended]) for(auto& target:post.reflection) target.Release();
    for(int i=0;i<ShaderCount;i++)
        if(needed[i] && !post.shaders[i] &&
            FAILED(in.device->CreatePixelShader(reinterpret_cast<const DWORD*>(code[i]),&post.shaders[i])))
        {
            sprintf_s(error,"The card refused demo pixel shader %d",i);
            return false;
        }
    unsigned w=in.width,h=in.height;
    // R2 alternates between its RGBA opaque target and an often XRGB
    // backbuffer. A single RGBA chain keeps alpha and avoids reallocation.
    if(picture==D3DFMT_X8R8G8B8) picture=D3DFMT_A8R8G8B8;
    if(!post.input.Ensure(in.device,w,h,picture) || !post.ping.Ensure(in.device,w,h,picture)
        || !post.pong.Ensure(in.device,w,h,picture)) return false;
    if(map && !post.Upload(in)) return false;
    if(!in.map.projected) Drop(post.maps[3]);
    if(aoNeeded)
    {
        unsigned rate=1u<<((unsigned)settings.v[aoRate]);
        if(!post.ao.Ensure(in.device,(w+rate-1)/rate,(h+rate-1)/rate,D3DFMT_A8R8G8B8)) return false;
    }
    if(hdrNeeded)
    {
        if(!post.hdr.Ensure(in.device,w,h,kFloat)
            || !post.bloom.Ensure(in.device,(w+1)/2,(h+1)/2,kFloat)
            || !post.temp.Ensure(in.device,(w+1)/2,(h+1)/2,kFloat)
            || !post.broad.Ensure(in.device,(w+1)/2,(h+1)/2,kFloat)
            || !post.adapt[0].Ensure(in.device,1,1,kFloat)
            || !post.adapt[1].Ensure(in.device,1,1,kFloat)) return false;
    }
    else post.adaptValid=false;
    return true;
}

bool RenderHDR(const FxPostInput& in,const float* v,const Target& src,const Target& dst)
{
    IDirect3DDevice9* d=in.device;
    Set(d,4,v[hdrInverse],v[hdrIn]);
    if(!Draw(in,HDRInverse,src,post.hdr))return false;
    Set(d,4,v[hdrBrightness],v[hdrSat]);
    if(!Draw(in,Bloom,post.hdr,post.bloom))return false;
    for(unsigned wide=0;wide<2;++wide)
    {
        const float size=(.5f+v[hdrBlur]*(wide?9.f:2.5f))*(.5f+v[hdrBase])*(in.height/1080.f);
        const float sigma=fminf(10.f,fmaxf(.45f,size));
        const float radius=ceilf(3.f*sigma);
        const float falloff=.7213475f/(sigma*sigma);
        Set(d,4,1.f/post.bloom.w,0,falloff,radius);
        if(!Draw(in,Blur,post.bloom,post.temp))return false;
        Set(d,4,0,1.f/post.bloom.h,falloff,radius);
        if(!Draw(in,Blur,post.temp,wide?post.broad:post.bloom))return false;
    }
    const unsigned next=post.adaptIndex^1;
    float delta=(!post.adaptValid||in.cut||v[hdrDelay]<=0)?1.f:1.f-expf(-in.dt/v[hdrDelay]);
    Set(d,4,v[hdrFocus],v[hdrPrecision],v[hdrSensitivity],delta);
    Set(d,5,v[hdrMin],v[hdrMax]>v[hdrMin]?v[hdrMax]:v[hdrMin],v[hdrFocusY]);
    d->SetTexture(7,post.adaptValid?post.adapt[post.adaptIndex].texture:NULL);
    if(!Draw(in,Adapt,post.hdr,post.adapt[next]))return false;
    if(FAILED(d->SetRenderTarget(0,dst.surface)) || FAILED(d->SetTexture(7,post.adapt[next].texture))) return false;
    post.adaptValid=true;post.adaptIndex=next;
    Set(d,4,v[hdrTone],v[hdrOut],v[hdrBloom],v[hdrBlend]);
    Set(d,5,v[hdrBase],v[hdrDebug]);
    Sampler(d,8,false);
    if(FAILED(d->SetTexture(8,post.broad.texture)))return false;
    Set(d,6,1.f/post.bloom.w,1.f/post.bloom.h,v[hdrFocus],v[hdrFocusY]);
    if(!Draw(in,HDROutput,post.hdr,dst,post.bloom.texture))return false;
    d->SetTexture(8,NULL);
    d->SetTexture(7,NULL);
    return true;
}

bool RenderAO(const FxPostInput& in,const float* v,const Target& src,const Target& dst)
{
    IDirect3DDevice9* d=in.device;
    static const float counts[]={4,8,12,16,24,32,48};
    Set(d,4,v[aoRadius],v[aoGrow],counts[(unsigned)v[aoQuality]]);
    Set(d,5,0,v[aoFade]);
    if(!Draw(in,AO,src,post.ao))return false;
    Set(d,4,0,0,v[aoAmount],v[aoDebug]);
    Set(d,5,v[aoFilter],0,1.f/post.ao.w,1.f/post.ao.h);
    if(!Draw(in,AOApply,src,dst,post.ao.texture))return false;
    return true;
}

// Resolve visible colours and hidden emitters at ray resolution. Reuse two
// float targets, leaving the cached ray map and the weather pass untouched.
bool BlendReflections(const FxPostInput& in,float level,const Target& src,const Target& dst)
{
    IDirect3DDevice9* d=in.device;
    for(auto& target:post.reflection)
        if(!target.Ensure(d,post.mapW,post.mapH,kFloat)) return false;
    if(!Draw(in,ReflectionSource,src,post.reflection[0])) return false;
    unsigned current=0;
    auto pass=[&](float stride,float amount) {
        Set(d,15,stride,amount);
        if(!Draw(in,ReflectionBlend,post.reflection[current],post.reflection[current^1])) return false;
        current^=1;
        return true;
    };
    if(!pass(1,fminf(1,level/3))) return false;
    if(level>3 && !pass(2,fminf(1,(level-3)/9))) return false;
    if(level>12 && !pass(4,(level-12)/20)) return false;
    return SUCCEEDED(d->SetRenderTarget(0,dst.surface)) &&
        SUCCEEDED(d->SetTexture(6,post.reflection[current].texture));
}

bool RenderRays(const FxPostInput& in,const float* v,const Target& src,const Target& dst,
                const FxStep& step,bool late,IDirect3DTexture9* highlights)
{
    IDirect3DDevice9* d=in.device;
    const unsigned stage=late?0:in.stage;
    Sampler(d,9,false); Sampler(d,10,false);
    d->SetTexture(9,late?post.lateDiffuse.texture:in.stage==1?in.diffuse:post.input.texture);
    d->SetTexture(10,in.accumulator);
    // The coverage resolve has already filtered multiple subpixels.
    // Narrow the final denoiser while retaining enough support for noise.
    const float support=fmaxf(.70f,sqrtf(float(in.map.height)/in.grid.height));
    Set(d,4,v[rayDebug],1.f-v[metalRough],(.75f+.80f*v[giSmooth])*support,
        step.layer==FxLayerReflection?1.f:v[giSRGB]);
    // View-space XY at unit depth. Use the same sub-frame projection
    // as the tracer and leave the pixel shader a multiply-add per tap.
    const float ix=in.projX ? 1.f/in.projX : 0;
    const float iy=in.projY ? 1.f/in.projY : 0;
    Set(d,12,2*ix,-2*iy,-ix*(1+in.camera.jitterX),iy*(1-in.camera.jitterY));
    Set(d,5,v[reflFilter],v[reflAccept]/100.f,step.diffuse,post.skyReady?0.f:-65504.f);
    // Match the sign of the ray depth. Zero accepts both types in R1
    // and in a late R2 layer that handles both receivers together.
    Set(d,6,stage==2?-1.f:float(stage),v[reflDetail],v[giDetail],Enlarge(in)?1.f:0.f);
    // R2's common.h scales the second target by 1/def_hdr. Use the
    // conservative 3x range even with stock packs that store more.
    Set(d,7,in.fogNear,in.invFogRange,(stage==1 || late)?1.f:0,highlights?3.f:0);
    const bool world=step.layer==FxLayerReflection;
    // Narrow reconstruction already uses the four surrounding samples.
    // Resolve each independently before blending, without a second kernel.
    const float filter=v[reflFilter];
    const bool point=world && (filter==0 || (v[reflBlend]>0 && Enlarge(in) && filter<=.5f));
    Set(d,11,fminf(2.6f,filter*.65f+.55f)*support,point?0.f:filter>1.25f?2.f:1.f,
        1.25f-1.14f*fminf(.5f,filter),fmaxf(1,filter*.4f));
    if(world) {
        // The preceding layer may have just rendered into src. Detach it
        // before binding a second, bilinear view of that scene texture.
        Sampler(d,11,false); Sampler(d,12,true); Sampler(d,13,true);
        if(!in.map.projected || FAILED(d->SetRenderTarget(0,dst.surface)) ||
            FAILED(d->SetTexture(11,post.maps[3])) || FAILED(d->SetTexture(12,src.texture)) ||
            FAILED(d->SetTexture(13,highlights?highlights:src.texture))) return false;
        if(v[reflBlend]>0 && !BlendReflections(in,v[reflBlend],src,dst)) return false;
    }
    if(!Draw(in,RayShader(step,in,v),src,dst))return false;
    if(world) { d->SetTexture(11,NULL); d->SetTexture(12,NULL); d->SetTexture(13,NULL); }
    d->SetTexture(9,NULL); d->SetTexture(10,NULL);
    return true;
}

bool Render(const FxPostInput& in,const SEffectors& s,IDirect3DTexture9* highlights)
{
    IDirect3DDevice9* d=in.device;
    const bool map=in.map.pixels && in.map.width && in.map.height;
    const bool native=in.position && in.normal;
    const float* v=s.v;
    const FxOrder order(s);
    // R2 can overwrite the exposure texture during forward rendering.
    // Resolve weather now, even when the user moved reflections after HDR.
    if(in.stage!=2) post.skyReady=false;
    const bool sky=map && post.hasSky && v[reflOn] && SkyAvailable(in);
    if(in.stage==1) {
        if(order.lateRays && !post.SaveDiffuse(in)) return false;
        if(!order.early && !sky) return true;
    }
    const int count=in.stage==1?order.early:order.count;
    // R2's opaque picture is normally a texture. Sample it in the first
    // layer and let a second layer draw back into it. The quad detaches
    // its source before changing render targets. A single layer still
    // needs a separate destination, as do non-texture backbuffers.
    struct OpaqueView : Target {
        ~OpaqueView() { Drop(texture); } // The surface belongs to R2.
    } picture;
    if(in.stage==1 && count && map &&
       SUCCEEDED(in.target->GetContainer(__uuidof(IDirect3DTexture9),(void**)&picture.texture))) {
        D3DSURFACE_DESC info;
        if(FAILED(picture.texture->GetLevelDesc(0,&info)) ||
           info.Width!=in.width || info.Height!=in.height || info.Format!=post.input.fmt)
            Drop(picture.texture);
        picture.surface=in.target;
        picture.w=in.width;
        picture.h=in.height;
    }
    if(count && !picture.texture && FAILED(d->StretchRect(in.target,NULL,post.input.surface,NULL,D3DTEXF_NONE)))
        return false;
    for(unsigned i=0;i<16;i++) d->SetTexture(i,NULL);
    d->SetDepthStencilSurface(NULL);
    for(unsigned i=1;i<4;i++) d->SetRenderTarget(i,NULL);
    Set(d,3,map?1.f/in.map.width:0,map?1.f/in.map.height:0,native?1.f:0,map?1.f:0);
    for(unsigned i=2;i<8;i++) Sampler(d,i,false);
    if(native) { d->SetTexture(2,in.position);d->SetTexture(3,in.normal); }
    else if(map && FAILED(d->SetTexture(2,post.maps[0]))) return false;
    if(map) { for(unsigned i=0;i<3;i++) d->SetTexture(i+4,post.maps[i]); }
    if(sky) {
        post.skyReady=RenderSky(in);
        if(FAILED(d->SetRenderTarget(0,in.target))) return false;
    }
    if(!count) return true;
    if(map && post.skyReady && FAILED(d->SetTexture(6,post.sky.texture))) return false;
    const Target* src=picture.texture ? &picture : &post.input;
    Target* dst=&post.ping;
    unsigned sourceKey=0;
    for(int i=0;i<count;++i)
    {
        const FxStep& step=order.steps[i];
        // Count opaque layers even on frames with no glass or water.
        // A four-bit digit identifies the pass and whether it owns specular.
        const unsigned prior=sourceKey;
        sourceKey=sourceKey*16+1+step.layer+(step.specular?8:0);
        bool inspect=false;
        if(step.IsRay()) {
            const bool late=in.stage==2 && i>=order.early;
            if(!map || (in.stage==2 && !late && !post.hasForward)) continue;
            if(picture.texture && i+1==count && src!=&picture) dst=&picture;
            if(!RenderRays(in,v,*src,*dst,step,late,highlights)) return false;
            inspect=v[rayDebug]!=0;
        } else if(step.layer==FxLayerAO) {
            if(!native && !map) continue;
            if(!RenderAO(in,v,*src,*dst)) return false;
            inspect=v[aoDebug]!=0;
        } else if(step.layer==FxLayerHDR) {
            // In a paused preview dt can be zero. Re-meter when a layer
            // moves across HDR instead of keeping exposure from the old stack.
            if(post.adaptSource!=prior) post.adaptValid=false;
            post.adaptSource=prior;
            if(!RenderHDR(in,v,*src,*dst)) return false;
            inspect=v[hdrDebug]!=0;
        } else {
            Set(d,4,v[curveMode],v[curveShape],v[curveContrast]);
            if(!Draw(in,Curves,*src,*dst)) return false;
        }
        src=dst;
        dst=dst==&post.ping?&post.pong:&post.ping;
        if(inspect) break;
    }
    return src==&picture || SUCCEEDED(d->StretchRect(src->surface,NULL,in.target,NULL,D3DTEXF_NONE));
}
} // namespace

bool EffectorCapture(const FxPostInput& in,bool srgb,FxSceneInput& scene,char (&error)[256])
{
    scene={};
    IDirect3DDevice9* d=in.device;
    const unsigned w=in.grid.mapWidth<kFxSceneWidth ? in.grid.mapWidth : kFxSceneWidth;
    const unsigned h=in.grid.mapHeight<kFxSceneHeight ? in.grid.mapHeight : kFxSceneHeight;
    strcpy_s(error,"invalid opaque scene input");
    if(!d || !in.target || !in.normal || !in.position || !w || !h || !in.width || !in.height) return false;
    if(post.quad.Device()!=d) { post.Release(); if(!post.quad.Create(d,error)) return false; }
    strcpy_s(error,"cannot allocate opaque scene capture");
    Target& target=post.capture;
    if(target.w!=w || target.h!=h) Drop(post.staging);
    if(!target.Ensure(d,w,h,kFloat)) return false;
    if(!post.staging && FAILED(d->CreateOffscreenPlainSurface(w,h,kFloat,D3DPOOL_SYSTEMMEM,&post.staging,NULL))) return false;
    if(!post.shaders[CaptureScene] && FAILED(d->CreatePixelShader(
        reinterpret_cast<const DWORD*>(code[CaptureScene]),&post.shaders[CaptureScene]))) return false;
    if(!post.pixels) post.pixels.reset(new(std::nothrow) FxTexel[kFxSceneWidth*kFxSceneHeight]);
    if(!post.pixels) return false;

    // D3DSBT_ALL excludes render targets and depth. The actual bindings may
    // differ from the combined opaque surface that we want to sample.
    strcpy_s(error,"cannot capture opaque scene");
    D3DCAPS9 caps;
    if(FAILED(d->GetDeviceCaps(&caps)) || caps.NumSimultaneousRTs>4) return false;
    Target source;
    source.w=in.width; source.h=in.height;
    if(FAILED(in.target->GetContainer(__uuidof(IDirect3DTexture9),(void**)&source.texture))) return false;
    IDirect3DSurface9* saved[4]={}, *depth=NULL;
    HRESULT z=d->GetDepthStencilSurface(&depth);
    bool ok=SUCCEEDED(z) || z==D3DERR_NOTFOUND;
    for(unsigned i=0;ok && i<caps.NumSimultaneousRTs;++i) {
        HRESULT hr=d->GetRenderTarget(i,&saved[i]);
        ok=SUCCEEDED(hr) || (i && hr==D3DERR_NOTFOUND);
    }
    ok=ok && post.quad.Begin();
    if(ok) {
        for(unsigned i=1;i<caps.NumSimultaneousRTs;++i) d->SetRenderTarget(i,NULL);
        Sampler(d,2,false); Sampler(d,3,false);
        const bool direct=srgb && in.diffuse && in.accumulator;
        if(direct) {
            Sampler(d,9,false); Sampler(d,10,false);
            ok=SUCCEEDED(d->SetTexture(9,in.diffuse)) && SUCCEEDED(d->SetTexture(10,in.accumulator));
        }
        Set(d,4,direct?1.f:0.f);
        ok=ok && SUCCEEDED(d->SetDepthStencilSurface(NULL)) && SUCCEEDED(d->SetRenderTarget(0,target.surface))
            && SUCCEEDED(d->SetTexture(2,in.position)) && SUCCEEDED(d->SetTexture(3,in.normal))
            && Draw(in,CaptureScene,source,target);
        d->SetTexture(2,NULL); d->SetTexture(3,NULL);
        if(direct) { d->SetTexture(9,NULL); d->SetTexture(10,NULL); }
        for(unsigned i=0;i<caps.NumSimultaneousRTs;++i)
            if(FAILED(d->SetRenderTarget(i,saved[i]))) ok=false;
        if(FAILED(d->SetDepthStencilSurface(depth))) ok=false;
        post.quad.End();
    }
    for(auto& rt:saved) Drop(rt);
    Drop(depth); source.Release();
    if(!ok || FAILED(d->GetRenderTargetData(target.surface,post.staging))) return false;
    D3DLOCKED_RECT lock;
    if(FAILED(post.staging->LockRect(&lock,NULL,D3DLOCK_READONLY))) return false;
    for(unsigned y=0;y<h;++y)
        memcpy(post.pixels.get()+y*w,(const char*)lock.pBits+y*lock.Pitch,w*sizeof(FxTexel));
    if(FAILED(post.staging->UnlockRect())) return false;
    scene={post.pixels.get(),w,h};
    error[0]=0;
    return true;
}

bool EffectorPost(const FxPostInput& in,const SEffectors& settings,char (&error)[256])
{
    error[0]=0;
    if(!settings.Any()) { post.adaptValid=false;return true; }
    if(in.stage==2 && !post.hasForward && !settings.v[aoOn] && !settings.v[hdrOn] && !settings.v[curveOn]) return true;
    if(!in.device||!in.target||!in.width||!in.height) { strcpy_s(error,"invalid effector target");return false; }
    D3DSURFACE_DESC desc;
    if(FAILED(in.target->GetDesc(&desc))) { strcpy_s(error,"cannot query effector target");return false; }
    if(!Ensure(in,settings,error,desc.Format))
    {
        if(!error[0]) strcpy_s(error,"cannot allocate effector resources");
        post.Release();return false;
    }
    if(!post.quad.Begin()) { strcpy_s(error,"cannot capture effector state");return false; }
    // At the opaque callback R2 still has the unclipped highlight image
    // in MRT1. Render detaches it before sampling. Never write into it or
    // retain it for the forward pass, where R2 reuses it for distortion.
    IDirect3DTexture9* highlights=NULL;
    if(in.stage==1 && settings.v[reflOn]) {
        IDirect3DSurface9* high=NULL;
        if(SUCCEEDED(in.device->GetRenderTarget(1,&high)) && high) {
            high->GetContainer(__uuidof(IDirect3DTexture9),(void**)&highlights);
            Drop(high);
        }
    }
    const bool result=Render(in,settings,highlights);
    Drop(highlights);
    for(unsigned i=0;i<16;i++) in.device->SetTexture(i,NULL);
    const HRESULT rt=in.device->SetRenderTarget(0,in.target);
    const HRESULT depth=in.device->SetDepthStencilSurface(in.depth);
    post.quad.End();
    if(!result || FAILED(rt) || FAILED(depth)) { strcpy_s(error,"effector render pass failed");post.adaptValid=false;return false; }
    return true;
}
void EffectorPostRelease() { post.Release(); }
}
