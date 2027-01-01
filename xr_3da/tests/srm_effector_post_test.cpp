// After a Win32 Release xrGame build, use the generated pixel shaders:
// Set LIB to include 3rd party/dxsdk/Lib, then run
// xr_3da\tests\build_srm_test.bat srm_effector_post_test /I../../intermediate/Release/xrGame /I"../../3rd party/dxsdk/Include" ../xrGame/srm_demo/play/SrmEffectorPost.cpp ../srm_demo/dev/SrmFramePass.cpp
// Exercises the real D3D9 compositor on a hidden device with synthetic ray maps.
#include <windows.h>
#include <d3dx9math.h>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include "xrGame/srm_demo/play/SrmEffectorPost.h"
#include "srm_demo/dev/SrmFramePass.h"

#pragma comment(lib,"d3d9.lib")
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"legacy_stdio_definitions.lib")

using namespace srmd;

static const unsigned w=8,h=8,count=w*h;
static IDirect3DDevice9* device;

static FxTexel half4(float x,float y,float z,float a)
{
	const float src[]={x,y,z,a};
	D3DXFLOAT16 half[4];
	D3DXFloat32To16Array(half,src,4);
	FxTexel result;
	memcpy(&result,half,sizeof(result));
	return result;
}

static void copyRows(const D3DLOCKED_RECT& lock,void* data,unsigned bytes,bool upload)
{
	for(unsigned y=0;y<h;++y) {
		void* row=(char*)lock.pBits+y*lock.Pitch;
		void* src=(char*)data+y*w*bytes;
		if(upload) memcpy(row,src,w*bytes);
		else memcpy(src,row,w*bytes);
	}
}

struct NativeTexture {
	IDirect3DTexture9* texture;
	NativeTexture(D3DFORMAT format,void* data,unsigned bytes)
	{
		assert(SUCCEEDED(device->CreateTexture(w,h,1,0,format,D3DPOOL_MANAGED,&texture,NULL)));
		D3DLOCKED_RECT lock;
		assert(SUCCEEDED(texture->LockRect(0,&lock,NULL,0)));
		copyRows(lock,data,bytes,true);
		assert(SUCCEEDED(texture->UnlockRect(0)));
	}
	~NativeTexture() { texture->Release(); }
};

struct Picture {
	IDirect3DTexture9* texture;
	IDirect3DSurface9 *target,*memory;
	Picture()
	{
		assert(SrmCreateTarget(device,w,h,D3DFMT_A8R8G8B8,&texture,&target));
		assert(SUCCEEDED(device->CreateOffscreenPlainSurface(w,h,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&memory,NULL)));
	}
	~Picture() { memory->Release();target->Release();texture->Release(); }
	void put(DWORD* pixels)
	{
		D3DLOCKED_RECT lock;
		assert(SUCCEEDED(memory->LockRect(&lock,NULL,0)));
		copyRows(lock,pixels,sizeof(DWORD),true);
		assert(SUCCEEDED(memory->UnlockRect()));
		assert(SUCCEEDED(device->UpdateSurface(memory,NULL,target,NULL)));
	}
	void get(DWORD* pixels)
	{
		assert(SUCCEEDED(device->GetRenderTargetData(target,memory)));
		D3DLOCKED_RECT lock;
		assert(SUCCEEDED(memory->LockRect(&lock,NULL,D3DLOCK_READONLY)));
		copyRows(lock,pixels,sizeof(DWORD),false);
		assert(SUCCEEDED(memory->UnlockRect()));
	}
};

static FxTexel hit(unsigned x,unsigned y,float z)
{
	return half4((x+.5f)*2/w-1,1-(y+.5f)*2/h,z,1);
}

static void checkColor(const char* label,DWORD actual,DWORD expected,unsigned tolerance=0)
{
	for(unsigned shift=0;shift<32;shift+=8) {
		const int off=int((actual>>shift)&255)-int((expected>>shift)&255);
		if(abs(off)>int(shift==24?0:tolerance)) {
			printf("%s: expected %08lx, got %08lx\n",label,expected,actual);
			abort();
		}
	}
}

static DWORD withAlpha(DWORD rgb,DWORD from)
{
	return (rgb&0xffffff)|(from&0xff000000);
}

static DWORD fallback(DWORD base)
{
	const float rgb[]={.25f,.0625f,.125f}; // blue, green, red
	DWORD result=base&0xff000000;
	for(unsigned i=0;i<3;++i) {
		const float c=std::pow(rgb[i],1.f/2.2f);
		result|=DWORD(c*255+.5f)<<(8*i);
	}
	return result;
}

static DWORD halfMix(DWORD base,DWORD reflected)
{
	DWORD result=base&0xff000000;
	for(unsigned i=0;i<24;i+=8)
		result|=((((base>>i)&255)+((reflected>>i)&255)+1)/2)<<i;
	return result;
}

static void test(Picture& picture,bool native,bool srgb,bool gi,bool reflectFirst=false,bool wide=false)
{
	const unsigned row=5*w,source=2*w+5,blocked=2*w+6,disoccluded=2*w+4;
	const DWORD base=D3DCOLOR_ARGB(77,200,50,12),lit=D3DCOLOR_ARGB(219,32,125,201);
	DWORD colors[count],out[count];
	FxTexel rays[4*count]={},positions[count]={},normals[count]={};
	for(unsigned i=0;i<count;++i) {
		colors[i]=base;
		rays[count+i]=half4(0,0,0,1);
	}
	colors[source]=lit;
	colors[blocked]=D3DCOLOR_ARGB(255,244,240,12);
	colors[disoccluded]=D3DCOLOR_ARGB(255,180,4,50);
	rays[source]=half4(0,0,-3,4);
	// Only the wall receives a bounce. The floor must reflect that light
	// exactly once, and only if GI precedes Reflect.
	rays[count+source]=half4(.45f,.13f,.08f,1);
	rays[blocked]=half4(0,0,-3,native?4.f:2.f);
	rays[disoccluded]=half4(0,0,-3,native?4.f:0.f);
	positions[source]=half4(0,0,4,1);
	positions[blocked]=half4(0,0,2,1);
	normals[source]=normals[blocked]=half4(0,0,-1,0);
	for(unsigned x=0;x<w;++x) {
		const unsigned i=row+x;
		rays[i]=half4(0,0,-6,2);
		positions[i]=half4(0,0,2,1);
		normals[i]=half4(0,0,-1,0);
		const float weight=x==4?.5f:x==5?0.f:1.f;
		rays[2*count+i]=half4(.125f,.0625f,.25f,weight);
		rays[3*count+i]=hit(5,2,4);
	}
	rays[3*count+row+1]=hit(6,2,4); // closer occluder
	rays[3*count+row+2]=hit(4,2,4); // missing depth
	rays[3*count+row+3]=half4(0,0,0,1); // off-screen world fallback
	positions[row+6]=half4(0,0,1,1); // R2 receiver disocclusion
	// R2 pushes the G-buffer position 25 mm along the camera-facing normal.
	const unsigned nearWall=2*w+2;
	colors[nearWall]=lit;
	rays[nearWall]=half4(0,0,-3,2);
	positions[nearWall]=half4(0,0,1.975f,1);
	normals[nearWall]=half4(0,0,-1,0);
	rays[3*count+row+7]=hit(2,2,2);
	if(wide) {
		// All four diagonal filter taps land on bright foreground geometry.
		for(unsigned i:{source-w-1,source-w+1,source+w-1,source+w+1}) {
			colors[i]=D3DCOLOR_ARGB(255,255,255,0);
			rays[i]=half4(0,0,-3,1);
			positions[i]=half4(0,0,1,1);
			normals[i]=half4(0,0,-1,0);
		}
	}

	NativeTexture position(D3DFMT_A16B16G16R16F,positions,sizeof(FxTexel));
	NativeTexture normal(D3DFMT_A16B16G16R16F,normals,sizeof(FxTexel));
	NativeTexture diffuse(D3DFMT_A8R8G8B8,colors,sizeof(DWORD));
	SEffectors settings=FxDefaults();
	if(reflectFirst) { settings.order[0]=FxLayerReflection;settings.order[1]=FxLayerGI; }
	settings.v[giOn]=gi?1.f:0.f;
	settings.v[reflOn]=settings.v[reflStrength]=1;
	settings.v[metalRough]=settings.v[reflFilter]=0;
	if(wide) settings.v[reflFilter]=.5f+1.f/.6f; // one pixel offset
	settings.v[giSRGB]=srgb?1.f:0.f;
	static unsigned revision=0;
	FxPostInput in={};
	in.device=device;in.target=picture.target;in.width=w;in.height=h;
	in.projX=in.projY=1;
	in.grid={w,h,w,h};in.map={rays,w,h,++revision,true};
	if(native) {
		in.stage=1;
		in.position=position.texture;in.normal=normal.texture;
		in.diffuse=diffuse.texture;in.accumulator=diffuse.texture;
	}
	picture.put(colors);
	assert(SUCCEEDED(device->SetRenderTarget(0,picture.target)));
	assert(SUCCEEDED(device->BeginScene()));
	char error[256];
	if(!EffectorPost(in,settings,error)) { printf("EffectorPost: %s\n",error);abort(); }
	assert(SUCCEEDED(device->EndScene()));
	picture.get(out);
	if(wide) {
		checkColor("filtered foreground rejection",out[row],withAlpha(lit,base),2);
		return;
	}
	if(!gi) checkColor("near wall depth",out[row+7],withAlpha(lit,base),2);
	printf("%s, sRGB %d, GI %d, reflection first %d\n",native?"R2":"R1",srgb,gi,reflectFirst);
	if(gi) assert(out[source]!=lit);
	else checkColor("source preserved",out[source],lit);
	const DWORD expected=reflectFirst?lit:out[source];
	checkColor("visible LDR copy",out[row],withAlpha(expected,base),1);
	// GI's input transfer setting never changes the fallback atlas.
	const DWORD estimate=fallback(base);
	checkColor("closer occluder",out[row+1],estimate,1);
	checkColor("missing depth",out[row+2],estimate,1);
	checkColor("offscreen fallback",out[row+3],estimate,1);
	checkColor("display-space partial weight",out[row+4],halfMix(base,expected),1);
	checkColor("zero weight",out[row+5],base);
	checkColor("receiver depth",out[row+6],native?base:withAlpha(expected,base),1);
	checkColor("unaffected pixel",out[0],base);
}

static void checkOddMapTags(Picture& picture,FxPostInput in,const SEffectors& settings,DWORD* colors)
{
	// A 19-texel stride shifts every other row by eight bytes. The only
	// active pane follows inert glass and carries the only sky tag.
	const unsigned width=19,plane=width*h;
	FxTexel rays[4*plane]={};
	DWORD out[count];
	in.grid={width,h,width,h};
	in.map={rays,width,h,400,true};
	for(unsigned i=0;i<plane;++i) {
		rays[i]=half4(0,0,-7,-1);
		rays[plane+i]=half4(0,0,0,1);
	}
	// Pixel centres select columns 1, 8, 13 and 17 (scalar tail).
	for(unsigned x:{0u,3u,5u,7u}) {
		const unsigned k=width+(2*x+1)*width/(2*w);
		rays[2*plane+k]=half4(0,0,0,1);
		rays[3*plane+k]=half4(.5f,.5f,-2,1);
		++in.map.revision;
		picture.put(colors);
		assert(SUCCEEDED(device->SetRenderTarget(0,picture.target)));
		for(in.stage=1;in.stage<=2;++in.stage) {
			assert(SUCCEEDED(device->BeginScene()));
			char error[256];
			assert(EffectorPost(in,settings,error));
			assert(SUCCEEDED(device->EndScene()));
			picture.get(out);
			assert((out[w+x]>>24)==(colors[w+x]>>24));
			if(in.stage==1) checkColor("glass waits for forward pass",out[w+x],colors[w+x]);
			else assert((out[w+x]&255)>20); // blue sky, attenuated by reconstruction
		}
		rays[2*plane+k]=rays[3*plane+k]=FxTexel{};
	}
}

static void checkSky(Picture& picture)
{
	struct Cube {
		IDirect3DCubeTexture9* texture;
		Cube(bool second) {
			assert(SUCCEEDED(device->CreateCubeTexture(4,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture,NULL)));
			for(unsigned i=0;i<6;++i) {
				const auto face=D3DCUBEMAP_FACES(i);
				const DWORD c=second ? D3DCOLOR_XRGB(96+8*i,16,104) : D3DCOLOR_XRGB(32+16*i,80,40);
				D3DLOCKED_RECT lock;
				assert(SUCCEEDED(texture->LockRect(face,0,&lock,NULL,0)));
				for(unsigned y=0;y<4;++y) for(unsigned x=0;x<4;++x)
					((DWORD*)((char*)lock.pBits+y*lock.Pitch))[x]=c;
				assert(SUCCEEDED(texture->UnlockRect(face,0)));
			}
		}
		~Cube() { texture->Release(); }
	} first(false),second(true);
	FxTexel rays[4*count]={},pos[count],norm[count],scale[count];
	DWORD colors[count],out[count];
	for(unsigned i=0;i<count;++i) {
		colors[i]=D3DCOLOR_ARGB(77,0,0,0);
		pos[i]=half4(0,0,2,1);
		norm[i]=half4(0,0,-1,0);
		scale[i]=half4(.5f,0,0,0);
		rays[i]=half4(0,0,-6,2);
		rays[count+i]=half4(0,0,0,1);
		rays[2*count+i]=half4(.125f,.0625f,.25f,1);
		rays[3*count+i]=half4(.5f,.5f,-2,1); // zenith
	}
	rays[3*count+1]=half4(.9f,.5f,-2,1); // +X
	rays[3*count+2]=half4(0,0,0,1); // ordinary hidden geometry
	NativeTexture position(D3DFMT_A16B16G16R16F,pos,sizeof(FxTexel));
	NativeTexture normal(D3DFMT_A16B16G16R16F,norm,sizeof(FxTexel));
	NativeTexture exposure(D3DFMT_A16B16G16R16F,scale,sizeof(FxTexel));
	NativeTexture diffuse(D3DFMT_A8R8G8B8,colors,sizeof(DWORD));
	FxSkyInput sky={{first.texture,second.texture},NULL,{.5f,.25f,.5f},.25f,0};
	FxPostInput in={};
	in.device=device;in.target=picture.target;in.width=w;in.height=h;
	in.projX=in.projY=1;in.sky=&sky;
	// A red wire (.25 linear) shades part of the footprint. At zenith
	// only the integrated blue sky estimate is replaced by live weather.
	FxWorld world={};
	world.sky[2]=.125f/(.55f*FxInfo(giSky).initial);
	rays[2*count+3]=half4(.0625f,0,.75f*.125f,1);
	rays[3*count+3]=half4(.5f,.5f,-2.75f,1);
	rays[2*count+4]=half4(.125f,0,.5f*.125f*(1-.83f*.375f),1);
	rays[3*count+4]=half4(.5f,.5f,-2.5f,.625f); // roughness .375, clarity .475
	// No cubemap: a low-gloss road must use the same clarity on both
	// sides of a partial-sky edge. Smoothness .5 gives clarity .01274.
	rays[9]=rays[10]=half4(0,0,-4,2);
	rays[3*count+9]=half4(0,0,0,.01274f);
	rays[3*count+10]=half4(.5f,.5f,-2.5f,.5f);
	// The same bright ordinary estimate with and without a little sky.
	rays[2*count+11]=half4(4,1,0,1);
	rays[3*count+11]=half4(0,0,0,1);
	rays[2*count+12]=half4(4,1,.03125f,1);
	rays[3*count+12]=half4(.5f,.5f,-2.25f,1);
	// Quarter fog coverage (2*8+1). Only the negative tag identifies a lamp.
	rays[2*count+13]=rays[2*count+14]=rays[2*count+11];
	rays[3*count+13]=half4(.5f,.5f,-63,17);
	rays[3*count+14]=half4(.5f,.5f,-63,-17);
	in.camera.right[0]=in.camera.up[1]=in.camera.forward[2]=in.camera.sx=in.camera.sy=1;
	in.grid={w,h,w,h};in.map={rays,w,h,301,true};
	SEffectors settings=FxDefaults();
	settings.v[giOn]=settings.v[metalRough]=settings.v[reflFilter]=0;
	settings.v[reflOn]=settings.v[reflStrength]=1;
	auto draw=[&](DWORD up,DWORD side) {
		in.setTraceGradient(world,settings);
		picture.put(colors);
		assert(SUCCEEDED(device->SetRenderTarget(0,picture.target)));
		assert(SUCCEEDED(device->BeginScene()));
		char error[256];
		assert(EffectorPost(in,settings,error));
		assert(SUCCEEDED(device->EndScene()));
		picture.get(out);
		checkColor("sky zenith",out[0],up,2);
		checkColor("sky azimuth",out[1],side,2);
		checkColor("ordinary fallback",out[2],fallback(colors[2]),1);
	};
	draw(D3DCOLOR_ARGB(77,76,32,56),D3DCOLOR_ARGB(77,48,32,56));
	checkColor("wire over 75% sky",out[3],D3DCOLOR_ARGB(77,95,28,49),2);
	checkColor("rough wire over 50% sky",out[4],D3DCOLOR_ARGB(77,105,17,53),2);
	for(float level:{0.f,1.f}) {
		settings.v[giSky]=level;
		draw(D3DCOLOR_ARGB(77,76,32,56),D3DCOLOR_ARGB(77,48,32,56));
		checkColor("disabled sky slider",out[3],D3DCOLOR_ARGB(77,95,28,49),2);
	}
	sky.cubes[1]=NULL;
	draw(fallback(colors[0]),fallback(colors[1]));
	checkColor("road gloss without cubes",out[10],out[9],1);
	sky.cubes[1]=second.texture;
	auto blackWeather=[&]() {
		const auto saved=sky;
		sky.color[0]=sky.color[1]=sky.color[2]=0;
		sky.fogColor[0]=sky.fogColor[1]=sky.fogColor[2]=0;
		in.fogNear=10; in.invFogRange=.01f;
		draw(colors[0],colors[1]);
		checkColor("bright wire against black sky",out[12],out[11],2);
		checkColor("bright wire against black fog",out[13],out[12],2);
		checkColor("lamp against black fog",out[14],D3DCOLOR_ARGB(77,255,255,0),2);
		in.fogNear=in.invFogRange=0;
		sky=saved;
	};
	blackWeather();
	// Change weather without retracing. Inverse quarter turn maps +X to +Z.
	sky.rotation=1.5707963f;
	sky.cubes[0]=second.texture;sky.cubes[1]=first.texture;sky.color[1]=.5f;
	draw(D3DCOLOR_ARGB(77,100,32,88),D3DCOLOR_ARGB(77,120,32,88));
	checkColor("wire after weather change",out[3],D3DCOLOR_ARGB(77,110,28,77),2);
	in.stage=1;in.position=position.texture;in.normal=normal.texture;
	in.diffuse=in.accumulator=diffuse.texture;
	draw(fallback(colors[0]),fallback(colors[1])); // R2 needs its exposure
	sky.exposure=exposure.texture;
	blackWeather();
	draw(D3DCOLOR_ARGB(77,50,16,44),D3DCOLOR_ARGB(77,60,16,44));
	checkColor("wire under R2 exposure",out[3],D3DCOLOR_ARGB(77,82,14,39),2);
	checkColor("rough wire under R2 exposure",out[4],D3DCOLOR_ARGB(77,101,8,50),2);
	sky.cubes[1]=NULL;
	draw(fallback(colors[0]),fallback(colors[1]));
	checkColor("wire without cubemap",out[3],D3DCOLOR_ARGB(77,72,0,87),2);
	checkColor("rough wire without cubemap",out[4],D3DCOLOR_ARGB(77,99,0,61),2);
	// Quarter-strength mirrors retain a fourfold exposed sky. A camera
	// occluder at the on-screen coordinate must take the same fallback.
	sky.cubes[1]=first.texture;
	for(auto& t:scale) t=half4(4,0,0,0);
	NativeTexture bright(D3DFMT_A16B16G16R16F,scale,sizeof(FxTexel));
	sky.exposure=bright.texture;
	for(int i:{0,1,3}) rays[2*count+i]=half4(.125f,.0625f,.25f,.25f);
	rays[3*count+3]=half4(0,.9f,-1,1);
	++in.map.revision;
	draw(D3DCOLOR_ARGB(77,100,32,88),D3DCOLOR_ARGB(77,120,32,88));
	checkColor("hidden sky behind foreground",out[3],D3DCOLOR_ARGB(77,90,32,88),2);
	// At half fog density R2 lets a quarter of the sky through, including
	// below the horizon. An intervening wire still contributes its colour.
	sky.exposure=exposure.texture;
	sky.fogColor[0]=.5f; sky.fogColor[1]=.25f; sky.fogColor[2]=.125f;
	in.fogNear=10; in.invFogRange=.01f;
	for(int i:{4,5,6}) rays[2*count+i]=half4(0,0,0,1);
	rays[2*count+7]=half4(.03125f,0,0,1);
	rays[3*count+4]=half4(.5f,.5f,-63,65);
	rays[3*count+5]=half4(2,2,-63,65);
	rays[3*count+6]=half4(.5f,.5f,-12,65);
	rays[3*count+7]=half4(.5f,.5f,-63,49);
	++in.map.revision;
	draw(D3DCOLOR_ARGB(77,13,4,11),D3DCOLOR_ARGB(77,15,4,11));
	checkColor("distant wall in mist",out[4],D3DCOLOR_ARGB(77,36,16,17),2);
	checkColor("mist below horizon",out[5],D3DCOLOR_ARGB(77,38,16,17),2);
	checkColor("no fog nearby",out[6],D3DCOLOR_ARGB(77,0,0,0),1);
	checkColor("wire in front of mist",out[7],D3DCOLOR_ARGB(77,60,14,15),2);

	// Full fog coverage packs 64 plus clarity. Only clarity selects the mip,
	// independent of the horizon and the sign reserved for bright emitters.
	struct FogCube {
		IDirect3DCubeTexture9* texture;
		~FogCube() { texture->Release(); }
	} fog={};
	assert(SUCCEEDED(device->CreateCubeTexture(16,5,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&fog.texture,NULL)));
	for(unsigned mip=0;mip<5;++mip) for(unsigned i=0;i<6;++i) {
		const auto face=D3DCUBEMAP_FACES(i);
		const DWORD color=D3DCOLOR_XRGB(20+30*mip,60+20*mip,160-20*mip);
		D3DLOCKED_RECT lock;
		assert(SUCCEEDED(fog.texture->LockRect(face,mip,&lock,NULL,0)));
		for(unsigned y=0;y<(16u>>mip);++y) for(unsigned x=0;x<(16u>>mip);++x)
			((DWORD*)((char*)lock.pBits+y*lock.Pitch))[x]=color;
		assert(SUCCEEDED(fog.texture->UnlockRect(face,mip)));
	}
	sky.cubes[0]=sky.cubes[1]=fog.texture;
	for(unsigned i:{0u,1u,3u}) {
		rays[2*count+i]=half4(0,0,0,1);
		rays[3*count+i]=half4(i==1 ? 1.01f : .99f,.5f,-123,i==3 ? -64.5f : 64.5f);
	}
	++in.map.revision;
	const DWORD mip2=D3DCOLOR_ARGB(77,40,50,60); // full fog, half exposure
	draw(mip2,mip2);
	checkColor("tagged fog mip",out[3],mip2,2);
	checkOddMapTags(picture,in,settings,colors);
}

static void checkHighlights(Picture& picture)
{
	const unsigned source=2*w+3,mirror=5*w+3;
	const DWORD base=D3DCOLOR_ARGB(77,0,0,0),lit=D3DCOLOR_ARGB(219,255,100,60);
	DWORD colors[count],high[count],out[count];
	FxTexel rays[4*count]={},positions[count],normals[count];
	for(unsigned i=0;i<count;++i) {
		colors[i]=base;
		high[i]=D3DCOLOR_ARGB(91,i,0,0);
		positions[i]=half4(0,0,2,1);
		normals[i]=half4(0,0,-1,0);
		rays[i]=half4(0,0,-6,2);
		rays[count+i]=half4(0,0,0,1);
		rays[2*count+i]=half4(0,0,0,.5f);
		rays[3*count+i]=hit(3,2,4);
	}
	positions[source-1]=positions[source]=half4(0,0,3.975f,1);
	colors[source]=colors[source+1]=lit;
	colors[source-1]=D3DCOLOR_ARGB(219,253,100,60);
	high[source-1]=high[source]=high[source+1]=D3DCOLOR_ARGB(137,128,240,0);
	for(unsigned i:{source-1,source}) {
		rays[i]=half4(0,0,-3,4);
		rays[count+i]=half4(0,0,0,.9f);
		rays[2*count+i]=half4(0,0,0,0);
	}
	rays[3*count+mirror+1]=hit(4,2,4); // occluder at 2 m
	// Halfway between 253 and 255 red, on the same surface.
	rays[3*count+mirror+2]=half4(2*3.f/w-1,1-2*2.5f/h,4,1);
	NativeTexture position(D3DFMT_A16B16G16R16F,positions,sizeof(FxTexel));
	NativeTexture normal(D3DFMT_A16B16G16R16F,normals,sizeof(FxTexel));
	NativeTexture diffuse(D3DFMT_A8R8G8B8,colors,sizeof(DWORD));
	SEffectors settings=FxDefaults();
	settings.v[giOn]=settings.v[metalRough]=settings.v[reflFilter]=0;
	settings.v[reflOn]=settings.v[reflStrength]=1;
	FxPostInput in={};
	in.device=device;in.target=picture.target;in.width=w;in.height=h;
	in.stage=1;in.projX=in.projY=1;
	in.grid={w,h,w,h};in.map={rays,w,h,0,true};
	in.position=position.texture;in.normal=normal.texture;
	in.diffuse=diffuse.texture;in.accumulator=diffuse.texture;
	Picture highlights;
	highlights.put(high);
	for(int pass=0;pass<3;++pass) {
		const bool enabled=pass!=0;
		settings.v[giOn]=pass==2 ? 1.f : 0.f;
		picture.put(colors);
		assert(SUCCEEDED(device->SetRenderTarget(0,picture.target)));
		assert(SUCCEEDED(device->SetRenderTarget(1,enabled ? highlights.target : NULL)));
		assert(SUCCEEDED(device->BeginScene()));
		char error[256];
		assert(EffectorPost(in,settings,error));
		assert(SUCCEEDED(device->EndScene()));
		assert(SUCCEEDED(device->SetRenderTarget(1,NULL)));
		picture.get(out);
		// Only clipped red uses 3 * 128 before half-strength blending.
		const DWORD expected=enabled ? D3DCOLOR_ARGB(77,192,50,30) : halfMix(base,lit);
		checkColor("mirror highlight",out[mirror],expected,pass==2 ? 8 : 1);
		checkColor("subpixel highlight",out[mirror+2],expected,pass==2 ? 12 : 5);
		checkColor("occluded highlight",out[mirror+1],base,1);
		highlights.get(out);
		assert(!memcmp(out,high,sizeof(high)));
	}
	// With the lamp behind the eye, the ray carries its own highlight.
	// Only a confirmed emitter can use the full range of the mirror.
	settings.v[giOn]=0;
	for(unsigned i=0;i<count;++i) {
		rays[2*count+i]=half4(11.2116f,1,0,.25f);
		rays[3*count+i]=half4(0,0,0,i==mirror ? -1.f : 1.f);
	}
	picture.put(colors);
	assert(SUCCEEDED(device->BeginScene()));
	char error[256];
	assert(EffectorPost(in,settings,error));
	assert(SUCCEEDED(device->EndScene()));
	picture.get(out);
	checkColor("hidden lamp",out[mirror],D3DCOLOR_ARGB(77,191,64,0),2);
	checkColor("bounded ordinary fallback",out[mirror+1],D3DCOLOR_ARGB(77,61,20,0),2);
}

static void checkReflectionBlending(Picture& picture)
{
	const unsigned center=3*w+3,source=7*w+7;
	const DWORD black=D3DCOLOR_ARGB(71,0,0,0),red=D3DCOLOR_ARGB(71,255,0,0);
	DWORD colors[count],out[count];
	FxTexel rays[4*count]={},positions[count],normals[count];
	for(unsigned i=0;i<count;++i) {
		colors[i]=i==source ? red : black;
		positions[i]=half4(0,0,2,1);
		normals[i]=half4(0,0,-1,0);
		rays[i]=half4(0,0,-6,2);
		rays[count+i]=half4(0,0,0,1);
		rays[2*count+i]=half4(0,0,0,1);
		rays[3*count+i]=half4(0,0,0,1);
	}
	NativeTexture position(D3DFMT_A16B16G16R16F,positions,sizeof(FxTexel));
	NativeTexture normal(D3DFMT_A16B16G16R16F,normals,sizeof(FxTexel));
	NativeTexture diffuse(D3DFMT_A8R8G8B8,colors,sizeof(DWORD));
	FxPostInput in={};
	in.device=device;in.target=picture.target;in.width=w;in.height=h;
	in.projX=in.projY=1;
	in.grid={w,h,w,h};in.map={rays,w,h,0,true};
	SEffectors settings=FxDefaults();
	settings.v[reflOn]=settings.v[reflStrength]=1;
	settings.v[reflFilter]=settings.v[metalRough]=0;
	auto render=[&](int level) {
		settings.v[reflBlend]=float(level);
		picture.put(colors);
		assert(SUCCEEDED(device->SetRenderTarget(0,picture.target)));
		assert(SUCCEEDED(device->BeginScene()));
		char error[256];
		assert(EffectorPost(in,settings,error));
		assert(SUCCEEDED(device->EndScene()));
		picture.get(out);
	};
	// A single reflected emitter, first hidden from the camera and then
	// visible only in the preceding layer. Both must spread in display space.
	for(bool native:{false,true}) {
		in.stage=native ? 1 : 0;
		in.position=native ? position.texture : NULL;
		in.normal=native ? normal.texture : NULL;
		in.accumulator=in.diffuse=native ? diffuse.texture : NULL;
		settings.v[giOn]=native ? 1.f : 0.f;
		settings.v[giBlend]=12;
		rays[2*count+center]=half4(native?0.f:1.f,0,0,1);
		rays[3*count+center]=native ? hit(7,7,2) : half4(0,0,0,-1);
		int previous=256;
		for(int level:{0,1,2,3,6,12,24,32}) {
			render(level);
			const int peak=(out[center]>>16)&255;
			printf("Reflection blend R%d level %d: peak %d\n",native?2:1,level,peak);
			assert(peak>0 && peak<previous);
			previous=peak;
			if(!level) checkColor("unblended lamp",out[center],red);
			else assert(out[center+1]!=black);
			if(level==3) {
				checkColor("lamp centre",out[center],D3DCOLOR_ARGB(71,64,0,0),1);
				checkColor("lamp adjacent",out[center+1],D3DCOLOR_ARGB(71,32,0,0),1);
				checkColor("lamp diagonal",out[center+w+1],D3DCOLOR_ARGB(71,16,0,0),1);
			}
		}
		render(0);
		checkColor("blending off again",out[center],red);
		// With the ordinary radius enabled, preserve the energy of the
		// resolved lamp. Filtering raw HDR hits first changes the roll-off.
		settings.v[reflFilter]=.5f;
		auto energy=[&](int level) {
			render(level);
			int sum=0;
			for(DWORD pixel:out) sum+=int((pixel>>16)&255);
			return sum;
		};
		const int before=energy(0), after=energy(3);
		assert(before>0 && abs(before-after)<=8);
		settings.v[reflFilter]=0;
	}
	// Blending has to read the layer below Reflect, including GI only
	// when it precedes Reflect. Do not feed reflected light back into GI.
	rays[count+source]=half4(.6f,0,0,1);
	colors[source]=D3DCOLOR_ARGB(71,96,96,96);
	settings.v[giDetail]=0;
	render(3);
	const DWORD afterGI=out[center];
	std::swap(settings.order[0],settings.order[1]);
	render(3);
	assert(((afterGI>>16)&255)>((out[center]>>16)&255));
	// High levels must respect material seams, depth steps, creases,
	// forward panes and holes in reflection coverage even on the widest pass.
	in.stage=0;
	in.position=in.normal=in.accumulator=in.diffuse=NULL;
	settings.v[giOn]=0;
	for(unsigned edge=0;edge<5;++edge) {
		for(unsigned i=0;i<count;++i) {
			const bool left=i%w<4;
			rays[i]=left ? half4(0,0,-6,2) :
				edge==0 ? half4(0,0,-3,2) : edge==1 ? half4(0,0,-6,4) :
				edge==2 ? half4(0,6,0,2) : half4(0,0,-6,edge==3?-2.f:2.f);
			rays[2*count+i]=half4(left?1.f:0.f,0,0,!left && edge==4?0.f:1.f);
			rays[3*count+i]=half4(0,0,0,-1);
		}
		render(32);
		checkColor("kept reflected surface",out[center],red);
		checkColor("no light across receiver edge",out[center+1],black);
	}
}

static void checkDiffuseUpsampling(Picture& picture)
{
	const unsigned n=4,plane=n*n;
	const DWORD base=D3DCOLOR_ARGB(73,80,80,80);
	DWORD colors[count],out[count];
	FxTexel rays[3*plane]={};
	const FxTexel flat=half4(0,0,-3,2);
	for(unsigned i=0;i<count;++i) colors[i]=base;
	SEffectors settings=FxDefaults();
	settings.v[giOn]=settings.v[giFilter]=1;
	settings.v[giSpecQuality]=settings.v[reflOn]=0;
	FxPostInput in={};
	in.device=device;in.target=picture.target;in.width=w;in.height=h;
	in.projX=in.projY=1;
	in.grid={n,n,n,n};in.map={rays,n,n,0,false};
	assert(SUCCEEDED(device->SetRenderTarget(0,picture.target)));
	auto draw=[&](FxTexel right,bool uniform,float smooth,bool slope=false) {
		for(unsigned i=0;i<plane;++i) {
			rays[i]=i%n<2 ? flat : right;
			if(slope) {
				const float x=(i%n+.5f)*2/n-1-in.camera.jitterX;
				rays[i]=half4(1.8f,0,-2.4f,2/(.8f-.6f*x));
			}
			rays[plane+i]=half4(0,0,uniform || i%n>=2 ? .4f : 0.f,1);
		}
		settings.v[giSmooth]=smooth;
		picture.put(colors);
		assert(SUCCEEDED(device->BeginScene()));
		char error[256];
		assert(EffectorPost(in,settings,error));
		assert(SUCCEEDED(device->EndScene()));
		picture.get(out);
		for(unsigned i=0;i<count;++i) assert((out[i]>>24)==73);
	};
	draw(flat,true,1);
	const DWORD lit=out[3*w+3];
	assert((lit&255)>(base&255));
	for(DWORD pixel:out) checkColor("flat GI including borders",pixel,lit,1);
	// Change only the normal, material or depth across the central seam.
	for(FxTexel edge:{half4(0,0,3,2),half4(0,0,-4,2),half4(0,0,-3,6)}) {
		draw(edge,false,1);
		checkColor("dark GI edge",out[3*w+3],base,1);
		checkColor("bright GI edge",out[3*w+4],lit,1);
	}
	draw(flat,false,0);
	const DWORD sharp=out[3*w+3]&255;
	draw(flat,false,1);
	printf("Diffuse reconstruction: flat %lu, sharp %lu, smooth %lu\n",lit&255,sharp,out[3*w+3]&255);
	assert((out[3*w+3]&255)>sharp+1);
	// A coarser R1 receiver lies at the ray centre. Enlarging or jittering
	// a single sloped plane must not split it into disconnected cells.
	const DWORD blend=out[3*w+3];
	in.camera.jitterX=-.15f;
	draw(flat,false,1,true);
	checkColor("jittered GI plane",out[3*w+3],blend,1);
	// R1's view-plane fog has a constant onset across this front wall.
	in.camera.jitterX=0;
	in.fogNear=2;
	in.invFogRange=1;
	draw(flat,true,1);
	checkColor("axial fog at corner",out[0],lit,1);
}

static void checkUpsampling(Picture& picture)
{
	// A planar reflection covers four output pixels per ray. Reconstruct
	// the projected position first so the two stripes remain distinct.
	const unsigned n=4,plane=n*n;
	FxTexel rays[4*plane]={};
	DWORD colors[count]={},out[count];
	for(unsigned x=0;x<w;++x) colors[w+x]=D3DCOLOR_ARGB(255,24*x,170-16*x,55);
	for(unsigned i=0;i<plane;++i) {
		rays[i]=half4(0,0,-6,2);
		rays[plane+i]=half4(0,0,0,1);
		if(i>=n) {
			rays[2*plane+i]=half4(0,0,0,1);
			rays[3*plane+i]=half4(((i%n)+.5f)*2/n-1,1-3.f/h,2,1);
		}
	}
	SEffectors settings=FxDefaults();
	settings.v[reflOn]=1;
	FxPostInput in={};
	in.device=device;in.target=picture.target;in.width=w;in.height=h;
	in.projX=in.projY=1;
	in.grid={n,n,n,n};in.map={rays,n,n,100,true};
	picture.put(colors);
	assert(SUCCEEDED(device->SetRenderTarget(0,picture.target)));
	assert(SUCCEEDED(device->BeginScene()));
	char error[256];
	assert(EffectorPost(in,settings,error));
	assert(SUCCEEDED(device->EndScene()));
	picture.get(out);
	for(unsigned x=2;x<6;++x)
		checkColor("upsampled screen detail",out[5*w+x],withAlpha(colors[w+x],0),1);

	// A reflected silhouette separates a red object at 2 m and a blue one
	// at 4 m. The green strip between them is not on either reflected face.
	for(unsigned x=0;x<w;++x) colors[w+x]=D3DCOLOR_XRGB(0,255,0);
	colors[w+1]=D3DCOLOR_XRGB(255,0,0);
	colors[w+6]=D3DCOLOR_XRGB(0,0,255);
	for(unsigned i=n;i<plane;++i)
		rays[3*plane+i]=i%n<2 ? hit(1,1,2) : hit(6,1,4);
	for(unsigned pass=0;pass<3;++pass) {
		settings.v[reflFilter]=pass==1 ? 0.f : .5f;
		// In the last pass a closer wall hides just the blue source.
		rays[3]=half4(0,0,-6,pass==2 ? 1.f : 4.f);
		++in.map.revision;
		picture.put(colors);
		assert(SUCCEEDED(device->BeginScene()));
		assert(EffectorPost(in,settings,error));
		assert(SUCCEEDED(device->EndScene()));
		picture.get(out);
		const DWORD left=out[5*w+3], right=out[5*w+4];
		const unsigned farTap=pass==1 ? 52 : 82, nearTap=255-farTap;
		checkColor("red silhouette",left,D3DCOLOR_ARGB(0,nearTap,0,pass==2 ? 0 : farTap),3);
		checkColor("blue silhouette",right,D3DCOLOR_ARGB(0,farTap,0,pass==2 ? 0 : nearTap),3);
		checkColor("red corner",out[7*w],D3DCOLOR_ARGB(0,255,0,0),1);
		checkColor("blue corner",out[7*w+7],D3DCOLOR_ARGB(0,0,0,pass==2 ? 0 : 255),1);
	}
	// No averaging of hit coordinates across the green occluder. The
	// reflected colours may mix, but the green strip must never appear.
	rays[3]=half4(0,0,-6,4);
	++in.map.revision;
	settings.v[reflBlend]=12;
	picture.put(colors);
	assert(SUCCEEDED(device->BeginScene()));
	assert(EffectorPost(in,settings,error));
	assert(SUCCEEDED(device->EndScene()));
	picture.get(out);
	for(unsigned x=0;x<w;++x) {
		const DWORD c=out[5*w+x];
		assert((c&0xff00ff00)==0);
		assert(abs(int(((c>>16)&255)+(c&255))-255)<=2);
	}
}

static void checkCapture(Picture& picture)
{
	FxTexel pos[count],norm[count],light[count];
	DWORD pixels[count],paint[count];
	for(unsigned i=0;i<count;++i) {
		pos[i]=half4(0,0,i ? 6.f : 0.f,0);
		norm[i]=half4(0,0,i==1 ? 0.f : -2.f,0);
		paint[i]=D3DCOLOR_ARGB(27,180,120,192);
		light[i]=i%2 ? half4(4,1,-1,0) : half4(.25f,1,.5f,0);
	}
	NativeTexture diffuse(D3DFMT_A8R8G8B8,paint,sizeof(DWORD));
	NativeTexture accumulator(D3DFMT_A16B16G16R16F,light,sizeof(FxTexel));
	NativeTexture position(D3DFMT_A16B16G16R16F,pos,sizeof(FxTexel));
	NativeTexture normal(D3DFMT_A16B16G16R16F,norm,sizeof(FxTexel));
	Picture other;
	IDirect3DSurface9* depth=NULL;
	assert(SUCCEEDED(device->CreateDepthStencilSurface(w,h,D3DFMT_D16,D3DMULTISAMPLE_NONE,0,TRUE,&depth,NULL)));
	FxPostInput in={};
	in.device=device;in.target=picture.target;in.width=w;in.height=h;
	in.position=position.texture;in.normal=normal.texture;in.grid={w,h,w,h};
	// Original pair, both inputs with/without sRGB, then each missing input.
	for(unsigned frame=0;frame<6;++frame) {
		in.diffuse=frame>=2 && frame!=4 ? diffuse.texture : NULL;
		in.accumulator=frame>=2 && frame!=5 ? accumulator.texture : NULL;
		const unsigned green=frame<2 ? 255 : 160;
		for(unsigned i=0;i<count;++i) pixels[i]=D3DCOLOR_ARGB(255,i+frame,green,37);
		picture.put(pixels);
		IDirect3DSurface9* prior=frame ? picture.target : other.target;
		assert(SUCCEEDED(device->SetRenderTarget(0,prior)));
		if(frame) assert(SUCCEEDED(device->SetRenderTarget(1,other.target)));
		assert(SUCCEEDED(device->SetDepthStencilSurface(depth)));
		assert(SUCCEEDED(device->BeginScene()));
		FxSceneInput scene={};
		char error[256];
		assert(SUCCEEDED(device->SetTexture(9,normal.texture)));
		assert(SUCCEEDED(device->SetTexture(10,position.texture)));
		assert(EffectorCapture(in,frame!=3,scene,error));
		assert(SUCCEEDED(device->EndScene()));
		// PUREDEVICE permits querying texture bindings, not filter states.
		for(unsigned slot=9;slot<=10;++slot) {
			IDirect3DBaseTexture9* bound=NULL;
			assert(SUCCEEDED(device->GetTexture(slot,&bound)));
			assert(bound==(slot==9 ? normal.texture : position.texture));
			bound->Release();
			assert(SUCCEEDED(device->SetTexture(slot,NULL)));
		}
		IDirect3DSurface9* restored=NULL;
		assert(SUCCEEDED(device->GetRenderTarget(0,&restored)) && restored==prior);
		restored->Release();
		if(frame) {
			assert(SUCCEEDED(device->GetRenderTarget(1,&restored)) && restored==other.target);
			restored->Release();
			assert(SUCCEEDED(device->SetRenderTarget(1,NULL)));
		}
		assert(SUCCEEDED(device->GetDepthStencilSurface(&restored)) && restored==depth);
		restored->Release();
		assert(scene.width==w && scene.height==h && scene.pixels);
		for(unsigned i=0;i<count;++i) {
			// Undo the normal displacement in deffer_base_flat.ps. Half
			// conversion can round down by one step at this depth.
			// Direct light raises red and blue independently. Original green wins.
			const unsigned red=frame==2 ? (i%2 ? 255 : 96) : i+frame;
			const unsigned blue=frame==2 && !(i%2) ? 140 : 37;
			const FxTexel expected=i<2 ? FxTexel{} : half4(float(red*8+4),float(green*8+4),float(blue*8),6.025f);
			assert(!memcmp(scene.pixels+i,&expected,3*sizeof(unsigned short)));
			assert(abs(int(scene.pixels[i].rgba[3])-int(expected.rgba[3]))<=(i<2 ? 0 : 1));
		}
	}
	assert(SUCCEEDED(device->SetDepthStencilSurface(NULL)));
	depth->Release();
}

static void checkDarkReceiver(Picture& picture,bool late)
{
	// A completely unlit R2 surface can still have bright paint. Weak
	// irradiance should barely lift black, real light must reveal it.
	DWORD black[count]={},paint[count],out[count];
	FxTexel rays[3*count]={},positions[count],normals[count];
	for(unsigned i=0;i<count;++i) {
		paint[i]=D3DCOLOR_ARGB(2,128,128,128);
		rays[i]=half4(0,0,-3,2);
		positions[i]=half4(0,0,2,1);
		normals[i]=half4(0,0,-1,0);
	}
	NativeTexture position(D3DFMT_A16B16G16R16F,positions,sizeof(FxTexel));
	NativeTexture normal(D3DFMT_A16B16G16R16F,normals,sizeof(FxTexel));
	// Late rays save a copy of the native renderer's diffuse RT.
	Picture diffuse;
	diffuse.put(paint);
	NativeTexture accum(D3DFMT_A8R8G8B8,black,sizeof(DWORD));
	SEffectors settings=FxDefaults();
	settings.v[giOn]=1;
	if(late) {
		settings.v[curveOn]=1;
		settings.v[curveContrast]=0;
		settings.order[0]=FxLayerCurves;
		settings.order[4]=FxLayerGI;
	}
	static unsigned revision=200;
	auto render=[&](float level) {
		for(unsigned i=0;i<count;++i) rays[count+i]=half4(level,level,level,.6595f);
		FxPostInput in={};
		in.device=device;in.target=picture.target;in.width=w;in.height=h;
		in.projX=in.projY=1;
		in.grid={w,h,w,h};in.map={rays,w,h,++revision,false};
		in.stage=1;in.position=position.texture;in.normal=normal.texture;
		in.diffuse=diffuse.texture;in.accumulator=accum.texture;
		picture.put(black);
		assert(SUCCEEDED(device->SetRenderTarget(0,picture.target)));
		assert(SUCCEEDED(device->BeginScene()));
		char error[256];
		assert(EffectorPost(in,settings,error));
		if(late) {
			in.stage=2;
			in.diffuse=NULL;
			assert(EffectorPost(in,settings,error));
		}
		assert(SUCCEEDED(device->EndScene()));
		picture.get(out);
		return unsigned(out[4*w+4]&255);
	};
	for(float level : {0.f,.00048229f,.06558889f}) {
		unsigned value=render(level);
		assert(level==0 ? value==0 : level<.001f ? value<=3 : value>40);
		printf("Dark receiver, late %d, input %.6f, output %u/255\n",late,level,value);
	}
	// A smooth half-float light ramp must reach each dark display code.
	// Missing intermediate levels would turn faint changes into bands.
	unsigned previous=0;
	for(unsigned i=1;i<=80 && previous<16;++i) {
		const unsigned value=render(i*.0001f);
		assert(value>=previous && value<=previous+1);
		previous=value;
	}
	assert(previous==16);
}

static void checkRoughReceivers(Picture& picture)
{
	// A uniform board with strongly tilted normal-map samples. Its native
	// shading normal must not punch holes in a continuous diffuse layer.
	const DWORD base=D3DCOLOR_ARGB(73,12,12,12);
	DWORD pixels[count],paint[count],out[count];
	FxTexel positions[count],normals[count],rays[3*count]={};
	for(unsigned i=0;i<count;++i) {
		pixels[i]=base;
		paint[i]=D3DCOLOR_ARGB(2,128,128,128);
		positions[i]=half4(0,0,2,1);
		normals[i]=i%2 ? half4(1,0,0,0) : half4(0,0,-1,0);
	}
	NativeTexture position(D3DFMT_A16B16G16R16F,positions,sizeof(FxTexel));
	NativeTexture normal(D3DFMT_A16B16G16R16F,normals,sizeof(FxTexel));
	NativeTexture diffuse(D3DFMT_A8R8G8B8,paint,sizeof(DWORD));
	NativeTexture accum(D3DFMT_A8R8G8B8,pixels,sizeof(DWORD));
	SEffectors settings=FxDefaults();
	settings.v[giOn]=settings.v[giFilter]=1;
	settings.v[giBlend]=12;
	FxPostInput in={};
	in.device=device; in.target=picture.target; in.width=w; in.height=h;
	in.projX=in.projY=1;
	in.stage=1; in.position=position.texture; in.normal=normal.texture;
	in.diffuse=diffuse.texture; in.accumulator=accum.texture;
	unsigned revision=500;
	for(unsigned n:{4u,8u}) {
		const unsigned plane=n*n;
		in.grid={n,n,n,n};
		auto draw=[&]() {
			in.map={rays,n,n,++revision,false};
			picture.put(pixels);
			assert(SUCCEEDED(device->SetRenderTarget(0,picture.target)));
			assert(SUCCEEDED(device->BeginScene()));
			char error[256];
			assert(EffectorPost(in,settings,error));
			assert(SUCCEEDED(device->EndScene()));
			picture.get(out);
		};
		for(float code:{3.f,9.f}) {
			for(unsigned i=0;i<plane;++i) {
				rays[i]=half4(0,0,-code,2);
				rays[plane+i]=half4(.04f,0,0,1);
				rays[2*plane+i]={};
			}
			for(float spec:{0.f,1.f}) {
				settings.v[giSpecQuality]=spec;
				draw();
				assert(((out[0]>>16)&255)>40);
				for(DWORD p:out) checkColor("bump-independent GI",p,out[0],1);
			}
		}
		// The nearest ray missed the prop. Recover its red light from
		// an adjacent ray without importing any blue from a wall or the sky.
		settings.v[giSpecQuality]=0;
		const DWORD lit=out[0];
		for(float miss:{6.f,2.1f,0.f}) {
			for(unsigned i=0;i<plane;++i) if(i%n>=n/2) {
				rays[i]=miss>0 ? half4(0,0,-3,miss) : FxTexel{};
				rays[plane+i]=half4(0,0,.4f,1);
			}
			draw();
			checkColor("recovered silhouette",out[4*w+4],lit,1);
			checkColor("unmatched depth",out[4*w+7],base,1);
		}
		// With diffuse GI disabled, a specular-only layer still rejects
		// a ray whose direction disagrees with the native shading normal.
		const float quality=settings.v[giQuality];
		settings.v[giQuality]=0;
		settings.v[giSpecQuality]=1;
		for(unsigned i=0;i<plane;++i) {
			rays[i]=half4(0,0,-3,2);
			rays[2*plane+i]=half4(.4f,0,0,1);
		}
		draw();
		assert(((out[0]>>16)&255)>40);
		checkColor("specular normal rejection",out[1],base,1);
		settings.v[giQuality]=quality;
		if(n==4) {
			// A wall viewed edge-on. The output pixel and its nearest
			// ray lie on the same plane x=-1.25, despite a 33 cm Z gap.
			// The next pixel faces a different direction at that depth.
			for(unsigned i=0;i<plane;++i) {
				rays[i]=i%n==0 ? half4(3,0,0,5.f/3) : FxTexel{};
				rays[plane+i]=half4(.04f,0,0,1);
				rays[2*plane+i]={};
			}
			for(float spec:{0.f,1.f}) {
				settings.v[giSpecQuality]=spec;
				draw();
				assert(((out[1]>>16)&255)>40);
				checkColor("different plane at grazing angle",out[0],base,1);
			}
		}
	}
}

static void checkSurfaceDetail(Picture& picture)
{
	// The native buffers are constant across this wall, but the original
	// opaque picture contains shading finer than the ray grid.
	const unsigned n=4,plane=n*n;
	DWORD colors[count],midtones[count],paint[count],out[count];
	FxTexel positions[count],normals[count],direct[count],rays[3*plane]={};
	for(unsigned i=0;i<count;++i) {
		const unsigned gray=i%2 ? 16 : 8;
		colors[i]=D3DCOLOR_ARGB(73,gray,gray,gray);
		const unsigned mid=i%2 ? 72 : 48;
		midtones[i]=D3DCOLOR_ARGB(73,mid,mid,mid);
		paint[i]=D3DCOLOR_ARGB(2,128,128,128);
		positions[i]=half4(0,0,2,1);
		normals[i]=half4(0,0,-1,0);
		direct[i]=half4(0,0,0,0);
	}
	NativeTexture position(D3DFMT_A16B16G16R16F,positions,sizeof(FxTexel));
	NativeTexture normal(D3DFMT_A16B16G16R16F,normals,sizeof(FxTexel));
	NativeTexture diffuse(D3DFMT_A8R8G8B8,paint,sizeof(DWORD));
	NativeTexture accum(D3DFMT_A16B16G16R16F,direct,sizeof(FxTexel));
	SEffectors settings=FxDefaults();
	settings.v[giOn]=settings.v[giSRGB]=1;
	FxPostInput in={};
	in.device=device;in.target=picture.target;in.width=w;in.height=h;
	in.projX=in.projY=1;
	in.grid={n,n,n,n};in.map={rays,n,n,300,false};
	in.stage=1;in.position=position.texture;in.normal=normal.texture;
	in.diffuse=diffuse.texture;in.accumulator=accum.texture;
	for(float level : {0.f,.01f,.12f}) {
		const bool midtone=level==.12f;
		if(midtone) settings.v[giDetail]=1;
		for(unsigned i=0;i<plane;++i) {
			rays[i]=half4(0,0,-3,2);
			rays[plane+i]=half4(level,level,level,1);
		}
		++in.map.revision;
		picture.put(midtone ? midtones : colors);
		assert(SUCCEEDED(device->SetRenderTarget(0,picture.target)));
		assert(SUCCEEDED(device->BeginScene()));
		char error[256];
		assert(EffectorPost(in,settings,error));
		assert(SUCCEEDED(device->EndScene()));
		picture.get(out);
		if(level==0) {
			for(unsigned i=0;i<count;++i) checkColor("zero diffuse bounce",out[i],colors[i],1);
			continue;
		}
		const int dark=out[4*w+2]&255,bright=out[4*w+3]&255;
		if(midtone) {
			// Strong bounce should lift both tones without flattening
			// or exaggerating the grain's original contrast.
			printf("Diffuse midtones: 48/72 -> %d/%d\n",dark,bright);
			assert(dark>48 && bright>72 && abs(bright-dark-24)<=3);
			continue;
		}
		printf("Diffuse detail: 8/16 -> %d/%d\n",dark,bright);
		assert(dark>8 && bright>16 && bright-dark>=5);
		for(unsigned i=0;i<count;++i) {
			const int gray=i%2 ? bright : dark;
			checkColor("full-resolution diffuse detail",out[i],D3DCOLOR_ARGB(73,gray,gray,gray),1);
		}
	}
	// Partial reflections should keep fine shading on the receiver, while
	// a full mirror and disabled detail use the ordinary reflection mix.
	FxTexel reflections[4*count]={};
	in.grid={w,h,w,h};in.map={reflections,w,h,304,true};
	settings.v[giOn]=settings.v[metalRough]=settings.v[reflFilter]=0;
	settings.v[reflOn]=settings.v[reflStrength]=1;
	const unsigned reflected=unsigned(std::pow(.0625f,1.f/2.2f)*255+.5f);
	const DWORD target=D3DCOLOR_ARGB(73,reflected,reflected,reflected);
	for(unsigned pass=0;pass<3;++pass) {
		const float weight=pass==2 ? 1.f : .5f;
		settings.v[reflDetail]=pass==1 ? 0.f : 1.f;
		for(unsigned i=0;i<count;++i) {
			reflections[i]=half4(0,0,-6,2);
			reflections[2*count+i]=half4(.0625f,.0625f,.0625f,weight);
			reflections[3*count+i]=half4(0,0,0,1);
		}
		++in.map.revision;
		picture.put(colors);
		assert(SUCCEEDED(device->BeginScene()));
		char error[256];
		assert(EffectorPost(in,settings,error));
		assert(SUCCEEDED(device->EndScene()));
		picture.get(out);
		const int dark=out[4*w+2]&255,bright=out[4*w+3]&255;
		printf("Reflection detail pass %u: 8/16 -> %d/%d\n",pass,dark,bright);
		if(pass==0) assert(dark>8 && bright>16 && bright-dark>4);
		else for(unsigned i=0;i<count;++i)
			checkColor("ordinary reflection mix",out[i],pass==2 ? target : halfMix(colors[i],target),1);
	}
}

// One number each for effects that nothing else in this file looks at.
static void checkPlainEffects(Picture& picture)
{
	const DWORD base=D3DCOLOR_ARGB(77,128,128,128);
	DWORD colors[count],paint[count],out[count];
	FxTexel rays[4*count]={},positions[count],normals[count],dark[count]={};
	for(unsigned i=0;i<count;++i) {
		colors[i]=base;
		paint[i]=D3DCOLOR_ARGB(2,128,128,128);
		rays[i]=half4(0,0,-3,2);
		positions[i]=half4(0,0,2,1);
		normals[i]=half4(0,0,-1,0);
	}
	NativeTexture position(D3DFMT_A16B16G16R16F,positions,sizeof(FxTexel));
	NativeTexture normal(D3DFMT_A16B16G16R16F,normals,sizeof(FxTexel));
	NativeTexture diffuse(D3DFMT_A8R8G8B8,paint,sizeof(DWORD));
	NativeTexture accum(D3DFMT_A16B16G16R16F,dark,sizeof(FxTexel));
	static unsigned revision=900;
	SEffectors settings;
	FxPostInput in={};
	auto draw=[&](unsigned stage) {
		in.device=device;in.target=picture.target;in.width=w;in.height=h;
		in.projX=in.projY=1;in.stage=stage;in.dt=1;in.cut=true;
		in.map.revision=++revision;
		picture.put(colors);
		assert(SUCCEEDED(device->SetRenderTarget(0,picture.target)));
		assert(SUCCEEDED(device->BeginScene()));
		char error[256];
		if(!EffectorPost(in,settings,error)) { printf("EffectorPost: %s\n",error);abort(); }
		assert(SUCCEEDED(device->EndScene()));
		picture.get(out);
		return unsigned(out[4*w+4]&255);
	};
	auto light=[&](float bounce,float visibility) {
		for(unsigned i=0;i<count;++i) {
			rays[count+i]=half4(bounce,bounce,bounce,visibility);
			rays[2*count+i]=half4(1,1,1,1);
			rays[3*count+i]=half4(0,0,0,1);
		}
	};
	in.position=position.texture;in.normal=normal.texture;
	in.diffuse=diffuse.texture;in.accumulator=accum.texture;
	in.grid={w,h,w,h};in.map={rays,w,h,0,true};

	settings=FxDefaults();
	settings.v[giOn]=1;
	light(0,1);
	const unsigned open=draw(1);
	light(0,.3f);
	const unsigned shaded=draw(1);
	light(.3f,1);
	const unsigned lifted=draw(1);
	// Beyond the fog's end neither the bounce, the shade nor a mirror shows.
	in.fogNear=1;in.invFogRange=1;
	const unsigned foggedLight=draw(1);
	light(0,.3f);
	const unsigned foggedShade=draw(1);
	settings.v[giOn]=0;
	settings.v[reflOn]=settings.v[reflStrength]=1;
	const unsigned foggedMirror=draw(1);
	in.fogNear=in.invFogRange=0;
	const unsigned mirror=draw(1);
	printf("GI 128: open %u, 30%% open %u, lit %u; in fog lit %u, shade %u, mirror %u (clear %u)\n",
		open,shaded,lifted,foggedLight,foggedShade,foggedMirror,mirror);
	assert(abs(int(open)-128)<=1 && shaded<122 && shaded>90 && lifted>140);
	assert(abs(int(foggedLight)-128)<=1 && abs(int(foggedShade)-128)<=1 && abs(int(foggedMirror)-128)<=1 && mirror>200);

	// Screen-space occlusion: a wall 40 cm behind the edge of a box.
	for(unsigned i=0;i<count;++i) positions[i]=half4(0,0,i%w<4 ? 2.6f : 3.f,1);
	NativeTexture step(D3DFMT_A16B16G16R16F,positions,sizeof(FxTexel));
	in.position=step.texture;
	in.map={};
	settings=FxDefaults();
	settings.v[aoOn]=1;settings.v[aoRate]=0;settings.v[aoFilter]=0;settings.v[aoQuality]=6;
	draw(0);
	const unsigned wall=out[4*w+4]&255,box=out[4*w+1]&255;
	printf("AO 128: wall by the box %u, box %u\n",wall,box);
	assert(wall<100 && wall>10 && abs(int(box)-128)<=1);

	// A plain grey picture stays grey and keeps a usable exposure.
	settings=FxDefaults();
	settings.v[hdrOn]=1;
	draw(0);
	const DWORD hdr=out[4*w+4];
	printf("HDR 128: %u/%u/%u\n",unsigned(hdr>>16)&255,unsigned(hdr>>8)&255,unsigned(hdr)&255);
	assert((hdr&255)>90 && (hdr&255)<220 && abs(int(hdr&255)-int((hdr>>16)&255))<=2);
}

static void checkBodies(Picture& picture)
{
	// A proxy gives the middle of a limb. The skin the camera sees lies in front of it.
	const unsigned source=2*w+3,row=5*w;
	const DWORD base=D3DCOLOR_ARGB(77,200,50,12),lit=D3DCOLOR_ARGB(219,32,125,201);
	DWORD colors[count],out[count],again[count];
	FxTexel rays[4*count]={},positions[count]={},normals[count]={};
	for(unsigned i=0;i<count;++i) {
		colors[i]=base;
		rays[count+i]=half4(0,0,0,1);
	}
	colors[source]=lit;
	rays[source]=half4(0,0,-3,4);
	positions[source]=half4(0,0,4,1);
	normals[source]=half4(0,0,-1,0);
	const float depth[]={4.2f,4.2f,3.8f,4.6f},tag[]={3,1,3,3};
	for(unsigned x=0;x<4;++x) {
		const unsigned i=row+x;
		rays[i]=half4(0,0,-6,2);
		positions[i]=half4(0,0,2,1);
		normals[i]=half4(0,0,-1,0);
		rays[2*count+i]=half4(.125f,.0625f,.25f,1);
		rays[3*count+i]=half4((3+.5f)*2/w-1,1-(2+.5f)*2/h,depth[x],tag[x]);
	}
	NativeTexture position(D3DFMT_A16B16G16R16F,positions,sizeof(FxTexel));
	NativeTexture normal(D3DFMT_A16B16G16R16F,normals,sizeof(FxTexel));
	NativeTexture diffuse(D3DFMT_A8R8G8B8,colors,sizeof(DWORD));
	SEffectors settings=FxDefaults();
	settings.v[giOn]=settings.v[metalRough]=settings.v[reflFilter]=0;
	settings.v[reflOn]=settings.v[reflStrength]=1;
	FxPostInput in={};
	in.device=device;in.target=picture.target;in.width=w;in.height=h;
	in.stage=1;in.projX=in.projY=1;
	in.grid={w,h,w,h};in.map={rays,w,h,90001,true};
	in.position=position.texture;in.normal=normal.texture;
	in.diffuse=diffuse.texture;in.accumulator=diffuse.texture;
	auto draw=[&](DWORD* result) {
		picture.put(colors);
		assert(SUCCEEDED(device->SetRenderTarget(0,picture.target)));
		assert(SUCCEEDED(device->BeginScene()));
		char error[256];
		assert(EffectorPost(in,settings,error));
		assert(SUCCEEDED(device->EndScene()));
		picture.get(result);
	};
	draw(out);
	const DWORD estimate=fallback(base);
	checkColor("a wall 20 cm in front of a wall hit",out[row+1],estimate,1);
	checkColor("skin 20 cm in front of a limb",out[row],withAlpha(lit,base),1);
	checkColor("wall 20 cm behind a limb",out[row+2],estimate,1);
	checkColor("object 60 cm in front of a limb",out[row+3],estimate,1);
	// Reflections off and on again while Curves runs. The tracer answers with the same map.
	const FxRayMap map=in.map;
	in.map={};
	settings.v[reflOn]=0;settings.v[curveOn]=1;
	draw(again);
	in.map=map;
	settings.v[reflOn]=1;settings.v[curveOn]=0;
	draw(again);
	for(unsigned i=0;i<count;++i) checkColor("reflection switched off and on",again[i],out[i]);
}

// The ray through a pixel must meet the surface that the rasterizer drew there. D3D9 samples a pixel at its
// corner. Compare the slanted outline of a near quad with the rays of a camera filled like the one of the game.
static void checkRasterCamera()
{
	const unsigned n=64;
	const float sx=.7f,sy=.6f,subX=.37f/n,subY=-.21f/n; // the projection of a film sub-frame is jittered, too
	const float a[]={-.93f,-.71f,2.3f},u[]={1.37f,.33f,.4f},v[]={-.41f,1.29f,-.3f};
	IDirect3DTexture9* texture;
	IDirect3DSurface9 *target,*memory;
	assert(SrmCreateTarget(device,n,n,D3DFMT_A8R8G8B8,&texture,&target));
	assert(SUCCEEDED(device->CreateOffscreenPlainSurface(n,n,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&memory,NULL)));
	D3DXMATRIX one,projection;
	D3DXMatrixIdentity(&one);
	memset(&projection,0,sizeof(projection));
	projection._11=1/sx;projection._22=1/sy;
	projection._31=subX;projection._32=subY;
	projection._33=1.001f;projection._34=1;projection._43=-.1f;
	struct Vertex { float x,y,z; DWORD color; } quad[4];
	for(int i=0;i<4;++i) {
		const float s=float(i&1),t=float(i>>1);
		quad[i]={a[0]+s*u[0]+t*v[0],a[1]+s*u[1]+t*v[1],a[2]+s*u[2]+t*v[2],0xffffffff};
	}
	assert(SUCCEEDED(device->SetRenderTarget(0,target)));
	assert(SUCCEEDED(device->BeginScene()));
	device->Clear(0,NULL,D3DCLEAR_TARGET,0xff000000,1,0);
	device->SetVertexShader(NULL);device->SetPixelShader(NULL);device->SetTexture(0,NULL);
	device->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE);
	device->SetTransform(D3DTS_WORLD,&one);device->SetTransform(D3DTS_VIEW,&one);
	device->SetTransform(D3DTS_PROJECTION,&projection);
	device->SetRenderState(D3DRS_LIGHTING,FALSE);device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
	device->SetRenderState(D3DRS_ZENABLE,FALSE);device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);
	device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);device->SetRenderState(D3DRS_FOGENABLE,FALSE);
	device->SetRenderState(D3DRS_SRGBWRITEENABLE,FALSE);device->SetRenderState(D3DRS_COLORWRITEENABLE,15);
	device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG2);
	device->SetTextureStageState(0,D3DTSS_COLORARG2,D3DTA_DIFFUSE);
	assert(SUCCEEDED(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(Vertex))));
	assert(SUCCEEDED(device->EndScene()));
	assert(SUCCEEDED(device->GetRenderTargetData(target,memory)));
	D3DLOCKED_RECT lock;
	assert(SUCCEEDED(memory->LockRect(&lock,NULL,D3DLOCK_READONLY)));
	unsigned covered=0,wrong[2]={};
	for(int raw=0;raw<2;++raw) {
		FxCamera camera={};
		if(raw) { camera.jitterX=subX;camera.jitterY=subY; }
		else FxRasterJitter(camera,subX,subY,n,n);
		for(unsigned y=0;y<n;++y) for(unsigned x=0;x<n;++x) {
			// The eye ray of the tracer, which starts at the origin and looks along +Z.
			const float d[]={((x+.5f)*2/n-1-camera.jitterX)*sx,(1-(y+.5f)*2/n-camera.jitterY)*sy,1};
			// Solve a + s*u + t*v = z*d for the place on the quad.
			auto det=[](const float* p,const float* q,const float* r) {
				return double(p[0])*(double(q[1])*r[2]-double(q[2])*r[1])-double(p[1])*(double(q[0])*r[2]-double(q[2])*r[0])+
					double(p[2])*(double(q[0])*r[1]-double(q[1])*r[0]);
			};
			const double whole=det(u,v,d),s=-det(a,v,d)/whole,t=-det(u,a,d)/whole;
			const bool traced=s>=0 && s<=1 && t>=0 && t<=1;
			const bool drawn=(((const DWORD*)((const char*)lock.pBits+y*lock.Pitch))[x]&255)>127;
			if(!raw) covered+=drawn;
			wrong[raw]+=traced!=drawn;
		}
	}
	assert(SUCCEEDED(memory->UnlockRect()));
	printf("Raster camera: %u of %u pixels drawn, %u traced differently, %u without the offset\n",covered,n*n,wrong[0],wrong[1]);
	assert(covered>n*n/8 && covered<n*n/2);
	// Only a pixel whose corner lies exactly on the outline may differ.
	assert(wrong[0]<=1 && wrong[1]>=n/2);
	memory->Release();target->Release();texture->Release();
}

int main()
{
	setvbuf(stdout,NULL,_IONBF,0);
	_set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
	HWND window=CreateWindowA("STATIC","srm_effector_post_test",WS_POPUP,0,0,64,64,NULL,NULL,NULL,NULL);
	IDirect3D9* d3d=Direct3DCreate9(D3D_SDK_VERSION);
	D3DPRESENT_PARAMETERS pp={};
	pp.Windowed=TRUE;pp.SwapEffect=D3DSWAPEFFECT_COPY;pp.BackBufferFormat=D3DFMT_UNKNOWN;
	pp.BackBufferWidth=pp.BackBufferHeight=64;pp.hDeviceWindow=window;
	if(!d3d || FAILED(d3d->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,
		D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_PUREDEVICE,&pp,&device))) {
		puts("srm_effector_post_test FAIL: no Direct3D 9 device");
		return 1;
	}
	IDirect3DSurface9* back=NULL;
	assert(SUCCEEDED(device->GetRenderTarget(0,&back)));
	{
		Picture picture;
		checkCapture(picture);
		for(bool native:{false,true}) for(bool srgb:{false,true}) {
			test(picture,native,srgb,false);
			test(picture,native,srgb,false,false,true);
			test(picture,native,srgb,true);
			test(picture,native,srgb,true,true);
		}
		checkBodies(picture);
		checkHighlights(picture);
		checkReflectionBlending(picture);
		checkSky(picture);
		checkUpsampling(picture);
		checkDiffuseUpsampling(picture);
		checkDarkReceiver(picture,false);
		checkDarkReceiver(picture,true);
		checkRoughReceivers(picture);
		checkSurfaceDetail(picture);
		checkPlainEffects(picture);
		checkRasterCamera();
		EffectorPostRelease();
		assert(SUCCEEDED(device->SetRenderTarget(0,back)));
	}
	back->Release();device->Release();d3d->Release();DestroyWindow(window);
	puts("srm_effector_post_test PASS");
}
