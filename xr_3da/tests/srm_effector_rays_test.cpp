// After a Win32 Release xrGame build:
// xr_3da\tests\build_srm_test.bat srm_effector_rays_test /I../../intermediate/Release/xrGame ../xrGame/srm_demo/play/SrmEffectorRays.cpp
// Runs the shipped shaders on hardware. No D3D9 device, game or external assets.
// Put srm_rays.exe beside this test to exercise the optional x64 helper.
// --require-dxr fails if Auto used Compute on any scene.
// --4k also exercises both native and supersampled 3840x2160 on each backend.
#include "xrGame/srm_demo/play/SrmEffectorRays.h"
#include "xrGame/srm_demo/play/SrmEffectorOrder.h"
#include "xrGame/srm_demo/play/SrmEffectorDds.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef SRM_TEST_X87_24
#include <float.h>
#endif
using namespace srmd;

static char status[256];
static FxCamera camera = {};
static FxWorld world = {};
static SEffectors settings;
static FxRayMap map = {};
static bool usedFallback = false;
static bool test4K = false;

static void orders()
{
	SEffectors s = FxDefaults();
	const FxKey toggles[] = {giOn,reflOn,aoOn,hdrOn,curveOn};
	unsigned cases=0;
	do {
		for(unsigned mask=0;mask<32;++mask) {
			for(int i=0;i<FxLayerCount;++i) s.v[toggles[i]]=float((mask>>i)&1);
			FxOrder order(s);
			std::vector<int> expected, actual;
			for(unsigned char layer : s.order)
				if(mask&(1u<<layer)) expected.push_back(layer);
			bool afterPost=false, late=false;
			int prefix=0;
			for(int i=0;i<order.count;++i) {
				const FxStep& step=order.steps[i];
				if(step.IsRay()) {
					if(afterPost) late=true;
					else ++prefix;
					if(step.diffuse) actual.push_back(FxLayerGI);
					if(step.specular) actual.push_back(FxLayerReflection);
				} else {
					afterPost=true;
					actual.push_back(step.layer);
				}
			}
			assert(actual==expected && order.early==prefix && order.lateRays==late);
			++cases;
		}
	} while(std::next_permutation(s.order,s.order+FxLayerCount));
	assert(cases==3840);
	const FxOrder original(s);
	assert(original.count==5 && original.early==2);
	assert(original.steps[0].diffuse && !original.steps[0].specular && original.steps[1].specular);
	s.v[giSpecQuality]=2;
	s.v[reflStrength]=0;
	std::swap(s.order[1],s.order[2]);
	const FxOrder onlyGI(s);
	assert(onlyGI.count==4 && onlyGI.steps[0].diffuse && onlyGI.steps[0].specular);
	s.v[rayDebug]=3;
	assert(FxOrder(s).count==1);
}

static void grids()
{
	SEffectors s = FxDefaults();
	assert(s.v[rayScale]==2 && FxInfo(rayScale).high==6);
	s.v[giOn]=1;
	assert(FxTraceSettings(s,true).v[giQuality]==1 && FxTraceSettings(s,false).v[giQuality]==2);
	s.v[rayDebug]=6;
	assert(FxTraceSettings(s,true).v[giQuality]==2);
	s.v[rayDebug]=0;
	s.v[rayPreview]=2;
	assert(FxTraceSettings(s,true).v[giQuality]==2);
	s.v[rayPreview]=0;
	const unsigned heights[] = {180,270,450,720,1080,1440,2160};
	for (unsigned i=0;i<7;++i) {
		s.v[rayScale]=float(i);
		assert(FxGrid(3840,2160,s,false).height==heights[i]);
	}
	s.v[rayScale]=4;
	assert(FxGrid(1280,720,s,false).height==720);
	assert(FxGrid(5120,1440,s,false).width==1920);
	s.v[rayScale]=5;
	FxRayGrid g=FxGrid(1920,1080,s,false);
	assert(g.width==2560 && g.height==1440 && g.mapWidth==1920 && g.mapHeight==1080);
	s.v[rayScale]=6;
	g=FxGrid(1280,720,s,false);
	assert(g.width==3840 && g.height==2160 && g.mapWidth==1280 && g.mapHeight==720);
	assert(FxGrid(1280,720,s,true).height==270);
	s.v[rayPreview]=2;
	assert(FxGrid(1280,720,s,true).height==450);
	s.v[rayPreview]=1;
	assert(FxGrid(1280,720,s,true).height==2160);
	g=FxGrid(5120,1440,s,false);
	assert(g.width==3840 && g.height==2160 && g.mapWidth==3840 && g.mapHeight==1440);
	g=FxGrid(1080,1920,s,false);
	assert(g.width==1215 && g.height==2160 && g.mapWidth==1080 && g.mapHeight==1920);
	assert(FxRayBytes(3840,2160,false)==3u*3840*2160*sizeof(FxTexel));
	assert(FxRayBytes(3840,2160,true)==4u*3840*2160*sizeof(FxTexel));
	// The defaults stay one submission at 1080p. Many rays per pixel need shorter strips.
	s=FxDefaults();
	s.v[giOn]=s.v[reflOn]=1;
	assert(FxStripRows(s,1920,1080,true)==1080);
	s.v[giQuality]=4;
	s.v[reflSamples]=8;
	const unsigned heavy=FxStripRows(s,1920,1080,true);
	assert(heavy<1080 && heavy>=8);
	for(int gi=0;gi<=4;++gi) for(int rays=1;rays<=int(FxInfo(reflSamples).high);++rays) for(int far=0;far<2;++far) {
		s.v[giQuality]=float(gi);
		s.v[reflSamples]=float(rays);
		s.v[giExtend]=float(far);
		for(unsigned width:{320u,853u,1920u,2560u,3840u}) for(unsigned height:{181u,1080u,2160u}) for(bool dxr:{false,true}) {
			const unsigned strip=FxStripRows(s,width,height,dxr);
			assert(strip>=8 && strip<=height && (strip==height || strip%8==0));
		}
	}
}

// Decode only in the test. The game uploads the half-float planes directly.
struct FxPixel { float guide[4], light[4], reflection[4], projection[4]; };
static FxPixel sample(unsigned i)
{
	FxPixel p={};
	float* channels[] = {p.guide,p.light,p.reflection,p.projection};
	for (int k=0;k<(map.projected ? 4 : 3);++k) for (int j=0;j<4;++j) {
		unsigned bits=map.plane(k)[i].rgba[j], exp=(bits>>10)&31;
		assert(exp!=31);
		float fraction=(bits&1023)/1024.f;
		channels[k][j]=std::ldexp(exp?1+fraction:fraction,exp?int(exp)-15:-14) * (bits&32768?-1:1);
	}
	return p;
}

static void checkBackend(bool compute)
{
	if (compute) assert(!strncmp(status,"Compute / ",10));
	else if (strncmp(status,"DXR 1.1 / ",10)) usedFallback = true;
}

// The game and the eye ray skip triangles seen from behind. Turn one towards a point.
static void turnTo(FxTri& t,float x,float y,float z)
{
	const float e[]={t.b[0]-t.a[0],t.b[1]-t.a[1],t.b[2]-t.a[2]}, f[]={t.c[0]-t.a[0],t.c[1]-t.a[1],t.c[2]-t.a[2]};
	if((e[1]*f[2]-e[2]*f[1])*(x-t.a[0])+(e[2]*f[0]-e[0]*f[2])*(y-t.a[1])+(e[0]*f[1]-e[1]*f[0])*(z-t.a[2])<0)
		for(int k=0;k<3;++k) std::swap(t.b[k],t.c[k]);
}

// A rectangle in the plane across one axis that faces the given point. u and v are the two axes that follow.
static void panel(std::vector<FxTri>& tris,int axis,float at,float u0,float u1,float v0,float v1,
	float x,float y,float z,unsigned material)
{
	const int u=(axis+1)%3,v=(axis+2)%3;
	for(int half=0;half<2;++half) {
		FxTri t={};
		t.material=material;
		t.a[axis]=t.b[axis]=t.c[axis]=at;
		t.a[u]=u0; t.a[v]=v0;
		t.b[u]=u1; t.b[v]=v1;
		t.c[u]=half ? u0 : u1; t.c[v]=half ? v1 : v0;
		turnTo(t,x,y,z);
		tris.push_back(t);
	}
}

// Six walls seen from inside.
static void closedRoom(std::vector<FxTri>& tris,const float (&lo)[3],const float (&hi)[3],unsigned material)
{
	for(int axis=0;axis<3;++axis) for(int side=0;side<2;++side) {
		const int u=(axis+1)%3,v=(axis+2)%3;
		panel(tris,axis,side ? hi[axis] : lo[axis],lo[u],hi[u],lo[v],hi[v],
			(lo[0]+hi[0])/2,(lo[1]+hi[1])/2,(lo[2]+hi[2])/2,material);
	}
}

// Defaults with GI on, one camera at the origin that looks along +Z, no lamps.
static void plainView(float sx,float sy)
{
	settings=FxDefaults();
	settings.v[giOn]=1;
	world={};
	world.deferred=1;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=1;
	camera.sx=sx; camera.sy=sy;
}

static FxPixel trace()
{
	if (!EffectorTrace(camera,world,settings,1,1,map,status)) {
		printf("trace failed: %s\n", status);
		abort();
	}
	return sample(0);
}

static void scene(bool compute,unsigned material)
{
	std::vector<FxTri> tris;
	// A receiving panel ahead of the eye and a red wall entirely behind it.
	// The lamp is behind the eye too. The wall is wide enough to catch all
	// samples in the default cosine-weighted two-ray hemisphere.
	tris.push_back({{-8,-8,2},{0,8,2},{8,-8,2},0xf0f0f000u|material});
	tris.push_back({{-80,-80,-2},{80,-80,-2},{0,80,-2},0xf0101002u});
	// Exercise internal BVH nodes as well as a root leaf.
	for (int i=0;i<32;++i) {
		float x=20.f+i;
		tris.push_back({{x,0,0},{x+1,0,0},{x,1,0},0x20408001u});
	}
	if (!EffectorBuild(tris,compute,status)) {
		printf("build failed: %s\n",status);
		abort();
	}
	printf("%s\n",status);
	checkBackend(compute);
}

static void giSpecularLighting(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=settings.v[giSpecQuality]=settings.v[giSky]=1;
	settings.v[reflOn]=settings.v[giQuality]=settings.v[giRough]=settings.v[metalRough]=0;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	world={};
	scene(compute,5);
	// The mirror sees the +Z side of the red wall. Sunlight clears the
	// panel's top edge, and the same hit has a clear path to the zenith.
	// Use different spectra so sampling just one source and scaling it
	// by its luminance cannot reproduce the red channel by coincidence.
	world.sunDir[1]=.96f;
	world.sunDir[2]=.28f;
	world.sunColor[0]=world.sunColor[1]=1;
	const float sun=trace().reflection[0];
	world.sunColor[0]=world.sunColor[1]=0;
	world.sky[0]=1;
	const float sky=trace().reflection[0];
	world.sunColor[0]=world.sunColor[1]=1;
	const FxPixel both=trace();
	assert(both.reflection[3]>.01f && sun>.01f && sky>.01f);
	assert(fabs(both.reflection[0]-(sun+sky))<.001f);
	EffectorRaysRelease();
}

static void terrainMirror(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=settings.v[giAmbient]=settings.v[reflOn]=settings.v[reflSamples]=1;
	settings.v[giQuality]=settings.v[metalRough]=0;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	world={};
	world.ambient[0]=world.ambient[1]=world.ambient[2]=1;
	// Tile zero is unrelated, then a road mask, then the full terrain image.
	// V=-1/1024 selects the last row. U=X/1024 crosses its wrap seam.
	const unsigned base=1+kFxRoadTiles;
	const unsigned material=kFxTextured|kFxTerrainColor|kFxRoadBlend|(1u<<kFxMaskShift)|(base<<8);
	std::vector<FxTri> panels={
		{{-8,-8,2},{0,8,2},{8,-8,2},0xffffff05u},
		{{-8,-8,-4},{8,-8,-4},{0,8,-4},material,{0xfffffff8u,0xffff0008u,0xffff0000u}}
	};
	std::vector<unsigned> atlas((base+kFxTerrainTiles-1)*kFxTilePixels,0x00ff00u);
	assert(!EffectorBuild(panels,compute,status,atlas));
	atlas.resize((base+kFxTerrainTiles)*kFxTilePixels,0x00ff00u);
	atlas.back()=0xff0000u;
	atlas[atlas.size()-kFxTerrainSize]=0x0000ffu;
	assert(EffectorBuild(panels,compute,status,atlas));
	checkBackend(compute);
	for(int x=-1;x<=1;++x) {
		camera.origin[0]=float(x);
		const FxPixel p=trace();
		assert(p.reflection[3]>.1f && p.reflection[1]<.001f);
		assert(fabs(p.reflection[0]-(1-x)*.5f)<.002f);
		assert(fabs(p.reflection[2]-(1+x)*.5f)<.002f);
	}
	// U=-0.5/1024 is halfway between two positions in the old encoding.
	panels[1].material|=kFxFineUV;
	for(unsigned& uv:panels[1].uv) uv=0xfff0fff8u;
	assert(EffectorBuild(panels,compute,status,atlas));
	camera.origin[0]=0;
	const FxPixel subpixel=trace();
	assert(fabs(subpixel.reflection[0]-.75f)<.002f && fabs(subpixel.reflection[2]-.25f)<.002f);
	EffectorRaysRelease();
}

static void texturedWall(bool compute)
{
	// Red and blue halves meet at U=0. Points on the very same triangle
	// must reflect a different colour, with a filtered transition on the seam.
	std::vector<FxTri> tris = {
		{{-8,-8,2},{0,8,2},{8,-8,2},0xf0f0f005u},
		{{-8,-8,-4},{8,-8,-4},{0,8,-4},kFxTextured|2,{0xfe00,0x0200,0}}
	};
	std::vector<unsigned> atlas(kFxTilePixels);
	for (unsigned i=0;i<atlas.size();++i)
		atlas[i]=(i%kFxTile)<kFxTile/2 ? 0x0000ff : 0xff0000;
	if (EffectorBuild(tris,compute,status) || !EffectorBuild(tris,compute,status,atlas)) abort();
	checkBackend(compute);
	camera.origin[0]=-1;
	const FxPixel left=trace();
	camera.origin[0]=1;
	const FxPixel right=trace();
	camera.origin[0]=0;
	const FxPixel seam=trace();
	printf("Textured mirror: left R %.3f, right B %.3f, seam R/B %.3f/%.3f\n",
		left.reflection[0],right.reflection[2],seam.reflection[0],seam.reflection[2]);
	assert(left.reflection[0]>.5 && left.reflection[2]<.001);
	assert(right.reflection[2]>.5 && right.reflection[0]<.001);
	assert(seam.reflection[0]>.2 && fabs(seam.reflection[0]-seam.reflection[2])<.001);
	// A 4:3 grid-to-image ratio puts fractional coverage on both sides
	// of each edge. Compare with the raw ray map, including Fresnel weights.
	camera.sx=.28f;
	settings.v[giFilter]=0;
	assert(EffectorTrace(camera,world,settings,4,1,map,status));
	const FxPixel src[] = {sample(0),sample(1),sample(2),sample(3)};
	const unsigned nativeRevision=map.revision;
	assert(EffectorTrace(camera,world,settings,4,1,map,status,3,1));
	assert(map.width==3 && map.height==1 && map.revision!=nativeRevision);
	for (unsigned i=0;i<3;++i) {
		FxPixel p=sample(i);
		float a=float(3-i)*src[i].reflection[3], b=float(i+1)*src[i+1].reflection[3];
		assert(a+b>0 && fabs(p.reflection[3]-(a+b)/4)<.001);
		for (unsigned c=0;c<3;++c) {
			float reflected=(a*src[i].reflection[c]+b*src[i+1].reflection[c])/(a+b);
			float light=((3-i)*src[i].light[c]+(i+1)*src[i+1].light[c])*.25f;
			assert(fabs(p.reflection[c]-reflected)<.003 && fabs(p.light[c]-light)<.001);
		}
	}
	const unsigned reducedRevision=map.revision;
	assert(EffectorTrace(camera,world,settings,4,1,map,status,3,1) && map.revision==reducedRevision);
	assert(!EffectorTrace(camera,world,settings,4,1,map,status,5,1));
	assert(!EffectorTrace(camera,world,settings,3841,2160,map,status));
	assert(!EffectorTrace(camera,world,settings,3840,2161,map,status));
	settings.v[giFilter]=FxInfo(giFilter).initial;
	camera.sx=1;
	settings.v[rayRange]=5;
	assert(trace().reflection[0]<.001);
	settings.v[rayRange]=FxInfo(rayRange).initial;
}

// Flat metal facing the lit red wall. Look for grain in the bounce alone.
// The filter must preserve the energy, surface guide and specular signal.
static void checkDenoise()
{
	const unsigned w=65,h=37;
	std::vector<FxPixel> raw(w*h);
	double energy[2]={},variation[2]={};
	unsigned previous=0;
	for (int pass=0;pass<2;++pass) {
		settings.v[giFilter]=float(pass);
		assert(EffectorTrace(camera,world,settings,w,h,map,status));
		if (pass) assert(map.revision!=previous);
		previous=map.revision;
		for (unsigned i=0;i<w*h;++i) {
			FxPixel p=sample(i);
			if (!pass) raw[i]=p;
			else {
				assert(!memcmp(raw[i].guide,p.guide,sizeof(p.guide)));
				assert(!memcmp(raw[i].reflection,p.reflection,sizeof(p.reflection)));
				assert(!memcmp(raw[i].projection,p.projection,sizeof(p.projection)));
			}
			energy[pass]+=p.light[0];
			if (i%w) variation[pass]+=fabs(p.light[0]-sample(i-1).light[0]);
		}
	}
	printf("GI filter: horizontal variation %.6f -> %.6f, energy %.4f\n",
		variation[0]/(w*h),variation[1]/(w*h),energy[1]/energy[0]);
	// .0026 with the ordered pattern, .0036 with white noise in its place.
	assert(variation[0]>0 && variation[1]/(w*h)<.0031);
	assert(fabs(energy[1]/energy[0]-1)<.05);
}

// Blend on a flat receiver so all variation comes from the paths. Exercise
// both scratch layouts, fractional supersampling and partial thread groups.
static void checkRayBlending()
{
	const unsigned w=65,h=37;
	SEffectors s=settings;
	for(unsigned filtered:{0u,1u}) {
		s.v[giFilter]=s.v[reflOn]=float(filtered);
		std::vector<FxPixel> base(w*h);
		double energy[33]={},variation[33]={};
		for(unsigned level=0;level<=32;++level) {
			s.v[giBlend]=float(level);
			const unsigned before=map.revision;
			assert(EffectorTrace(camera,world,s,99,57,map,status,w,h));
			assert(map.revision!=before && map.projected==(filtered!=0));
			const unsigned current=map.revision;
			assert(EffectorTrace(camera,world,s,99,57,map,status,w,h) && map.revision==current);
			for(unsigned i=0;i<w*h;++i) {
				const FxPixel p=sample(i);
				if(!level) base[i]=p;
				assert(!memcmp(p.guide,base[i].guide,sizeof(p.guide)));
				assert(!memcmp(p.reflection,base[i].reflection,sizeof(p.reflection)));
				assert(!memcmp(p.projection,base[i].projection,sizeof(p.projection)));
				assert(p.light[3]==base[i].light[3] && p.light[0]>=0);
				energy[level]+=p.light[0];
				if(i%w) variation[level]+=fabs(p.light[0]-sample(i-1).light[0]);
			}
			assert(energy[0]>0 && fabs(energy[level]/energy[0]-1)<.002);
		}
		printf("Ray blending (filter %u) at 0/3/12/32: %.6f / %.6f / %.6f / %.6f\n",filtered,
			variation[0]/(w*h),variation[3]/(w*h),variation[12]/(w*h),variation[32]/(w*h));
		for(unsigned i=1;i<=32;++i) assert(variation[i]<variation[0]);
		assert(variation[12]<variation[3] && variation[32]<variation[12]);
	}
	for(FxKey key:{giOn,giQuality,giBounce,rayDebug}) {
		s=settings;
		s.v[key]=key==rayDebug ? 6.f : 0.f;
		assert(EffectorTrace(camera,world,s,w,h,map,status));
		const unsigned revision=map.revision;
		s.v[giBlend]=32;
		assert(EffectorTrace(camera,world,s,w,h,map,status) && map.revision==revision);
	}
}

// A thin wall seen edge-on separates a lamplit room from a dark one. The
// receiver continues past it in another material, at another depth, or at
// another angle. Filters must not carry the bounce into the dark room across
// a step or a corner. Another paint on the same flat wall is no border for
// light, so it follows the limits of the plain wall.
static void lightEdges(bool compute)
{
	enum { Material, Depth, Angle, Plain };
	const unsigned w=64,h=32,mid=w/2;
	double open=0;
	for (int kind=Material;kind<=Plain;++kind) {
		const float corner=kind==Depth ? 5.f : 4.f, far=kind==Angle ? 12.f : corner;
		const unsigned other=kind==Material ? 0xffffff04u : 0xffffff02u;
		std::vector<FxTri> tris;
		auto quad=[&](float x0,float z0,float x1,float z1,unsigned material) {
			for (int half=0;half<2;++half) {
				FxTri t={{x0,-20,z0},{x1,half ? 20.f : -20.f,z1},{half ? x0 : x1,20,half ? z0 : z1},material};
				turnTo(t,0,0,0);
				tris.push_back(t);
			}
		};
		quad(-20,4,0,4,0xffffff02u);
		quad(0,corner,kind==Angle ? 8.f : 20.f,far,other);
		quad(0,-20,0,corner,0xffffff02u);   // the wall in the plane of the eye
		quad(-3,-20,-3,3.5f,0xffffff02u);   // lit from the lamp's side
		assert(EffectorBuild(tris,compute,status));
		checkBackend(compute);
		camera={};
		camera.right[0]=camera.up[1]=camera.forward[2]=1;
		camera.sx=.4f; camera.sy=.2f;
		world={};
		world.deferred=1;
		world.lights[0]={{-1.5f,0,1},8,{4,4,4},-1,{},0};
		world.lightCount=1;
		settings=FxDefaults();
		settings.v[giOn]=1;
		settings.v[reflOn]=0;
		for (unsigned scale=1;scale<=2;++scale) for (float level:{0.f,1.f,12.f,32.f}) {
			settings.v[giBlend]=level;
			// At the doubled grid the edge splits the two rays of one texel.
			camera.jitterX=scale==2 ? 1.f/w : 0.f;
			assert(EffectorTrace(camera,world,settings,w*scale,h*scale,map,status,w,h));
			double lit=0,dark=0,worst=0;
			for (unsigned y=0;y<h;++y) for (unsigned x=0;x<w;++x) {
				const FxPixel p=sample(y*w+x);
				const float size=std::sqrt(p.guide[0]*p.guide[0]+p.guide[1]*p.guide[1]+p.guide[2]*p.guide[2]);
				const bool beyond=kind==Material ? size>4 : kind==Depth ? p.guide[3]>4.5f :
					kind==Angle ? fabs(p.guide[0])>.3f*size : x>=mid;
				if (!beyond) lit+=p.light[0];
				else { dark+=p.light[0]; worst=std::max(worst,double(p.light[0])); }
			}
			lit/=mid*h; dark/=mid*h;
			printf("Light edge %d, grid %u, blend %2.0f: lit %.4f, dark mean %.6f, worst %.6f\n",kind,scale,level,lit,dark,worst);
			assert(lit>1);
			if (kind==Depth || kind==Angle) assert(worst<1e-4);
			// Only contrast can protect a shadow edge inside one flat wall.
			// Blending may soften it by a step but must not flood the room.
			else if (!level) open=dark;
			else if (level>1) assert(dark<open*1.02);
		}
	}
	// The lit wall is up to three metres away. The smallest radius cuts it off.
	settings.v[giBlend]=0;
	assert(EffectorTrace(camera,world,settings,w,h,map,status));
	const float full=sample(h/2*w+8).light[0];
	settings.v[giRadius]=.5f;
	assert(EffectorTrace(camera,world,settings,w,h,map,status));
	printf("Bounce radius: %.4f at default, %.4f at .5 m\n",full,sample(h/2*w+8).light[0]);
	assert(sample(h/2*w+8).light[0]<.5f*full);
	EffectorRaysRelease();
}

// Strips of stone and wood in the same colour must look like one wall in incoming light.
static void materialSeam(bool compute)
{
	double grain[2];
	for(int split=0;split<2;++split) {
		plainView(.5f,.3f);
		std::vector<FxTri> tris;
		closedRoom(tris,{-4,-1.5f,-1},{4,1.5f,6},0xb0a89002u);
		for(int k=0;k<14;++k)
			panel(tris,2,5,-4,4,-1.4f+.2f*k,-1.2f+.2f*k,0,0,0,split && (k&1) ? 0xb0a89004u : 0xb0a89002u);
		world.lightCount=1;
		world.lights[0]={{1.5f,-1,1.5f},6,{1.5f,1.5f,1.5f},-1,{},0};
		assert(EffectorBuild(tris,compute,status));
		checkBackend(compute);
		assert(EffectorTrace(camera,world,settings,192,108,map,status));
		double change=0,mean=0;
		for(unsigned y=20;y<88;++y) for(unsigned x=20;x<172;++x) {
			const unsigned i=y*192+x;
			const double v=sample(i).light[1],r=v-sample(i+1).light[1],d=v-sample(i+192).light[1];
			change+=r*r+d*d;
			mean+=v;
		}
		grain[split]=std::sqrt(change*68*152)/mean;
	}
	printf("Material seam: variation %.4f on one class, %.4f on strips\n",grain[0],grain[1]);
	assert(grain[1]<1.15*grain[0]);
	EffectorRaysRelease();
}

// The darkness of a corner must not depend on the number of rays, even at a strength that saturates.
static void occlusionQuality(bool compute)
{
	plainView(.5f,.5f);
	settings.v[giAO]=10;
	settings.v[giBounce]=0;
	std::vector<FxTri> tris;
	closedRoom(tris,{-1.6f,-1.6f,-1.6f},{1.6f,1.6f,1.6f},0xb0b0b002u);
	assert(EffectorBuild(tris,compute,status));
	checkBackend(compute);
	const unsigned n=96;
	double mean[2]={};
	for(int ultra=0;ultra<2;++ultra) {
		settings.v[giQuality]=ultra ? 4.f : 1.f;
		assert(EffectorTrace(camera,world,settings,n,n,map,status));
		for(unsigned i=0;i<n*n;++i) mean[ultra]+=std::min(1.f,std::max(0.f,sample(i).light[3]))/(n*n);
	}
	printf("Occlusion at strength 10: %.4f with one ray, %.4f with eight\n",mean[0],mean[1]);
	assert(mean[1]>.1 && mean[1]<.9);
	assert(fabs(mean[0]-mean[1])<.03);
	EffectorRaysRelease();
}

// A dark passage that gets its light only through a side room, with a crate in front of the eye. Few paths find
// the light. Ray blending must smooth the walls and leave the dark front of the crate alone.
static void sparseLight(bool compute)
{
	plainView(1.364f*.7f,.767f*.7f);
	const unsigned paint=0xb0a89002u;
	std::vector<FxTri> tris;
	auto x=[&](float at,float y0,float y1,float z0,float z1,float eye) { panel(tris,0,at,y0,y1,z0,z1,eye,0,(z0+z1)/2,paint); };
	auto y=[&](float at,float z0,float z1,float x0,float x1,float eye) { panel(tris,1,at,z0,z1,x0,x1,(x0+x1)/2,eye,(z0+z1)/2,paint); };
	auto z=[&](float at,float x0,float x1,float y0,float y1,float eye) { panel(tris,2,at,x0,x1,y0,y1,(x0+x1)/2,0,eye,paint); };
	y(-1.6f,-3,20,-1.5f,1.5f,0); y(1.4f,-3,20,-1.5f,1.5f,0);
	x(-1.5f,-1.6f,1.4f,-3,20,0); z(20,-1.5f,1.5f,-1.6f,1.4f,5);
	x(1.5f,-1.6f,1.4f,-3,13,0); x(1.5f,-1.6f,1.4f,16,20,0);
	y(-1.6f,13,16,1.5f,6,0); y(1.4f,13,16,1.5f,6,0);
	z(13,1.5f,6,-1.6f,1.4f,14.5f); z(16,1.5f,6,-1.6f,1.4f,14.5f);
	x(6,-1.6f,1.4f,13,16,3);
	z(4.5f,-1,0,-1.6f,-.6f,0); z(5.5f,-1,0,-1.6f,-.6f,9);
	x(0,-1.6f,-.6f,4.5f,5.5f,5); y(-.6f,4.5f,5.5f,-1,0,5);
	world.lightCount=1;
	world.lights[0]={{3.5f,.8f,14.5f},8,{1.8f,1.4f,.9f},-1,{0,-1,0},0};
	settings.v[giRadius]=12;
	settings.v[giExtend]=.5f;
	assert(EffectorBuild(tris,compute,status));
	checkBackend(compute);
	const unsigned w=480,h=270;
	double grain[2],energy[2]={},front[2]={};
	for(int blend=0;blend<2;++blend) {
		settings.v[giBlend]=blend*12.f;
		assert(EffectorTrace(camera,world,settings,w,h,map,status));
		double change=0,mean=0;
		for(unsigned v=60;v<150;++v) for(unsigned u=20;u<110;++u) {
			const double at=sample(v*w+u).light[1],step=at-sample(v*w+u+1).light[1];
			change+=step*step;
			mean+=at;
		}
		grain[blend]=std::sqrt(change*90*90)/mean;
		unsigned pixels=0;
		for(unsigned i=0;i<w*h;++i) {
			const FxPixel p=sample(i);
			energy[blend]+=p.light[1];
			if(fabs(p.guide[3]-4.5f)<.05f && p.guide[2]<-2.9f) { front[blend]+=p.light[1]; ++pixels; }
		}
		assert(pixels>1000);
		front[blend]/=pixels;
	}
	printf("Dark passage at blend 0/12: grain %.3f / %.3f, crate front %.6f / %.6f, energy %.4f\n",
		grain[0],grain[1],front[0],front[1],energy[1]/energy[0]);
	assert(grain[1]<.35*grain[0]);
	assert(fabs(front[1]/front[0]-1)<.05 && fabs(energy[1]/energy[0]-1)<.01);
	// Stronger occlusion is noisier in the same proportion. It must not stop the blending.
	double strong[2];
	for(int blend=0;blend<2;++blend) {
		settings.v[giBlend]=blend*12.f;
		settings.v[giAO]=10;
		assert(EffectorTrace(camera,world,settings,w,h,map,status));
		double change=0,mean=0;
		for(unsigned v=60;v<150;++v) for(unsigned u=20;u<110;++u) {
			const double at=sample(v*w+u).light[1],step=at-sample(v*w+u+1).light[1];
			change+=step*step;
			mean+=at;
		}
		strong[blend]=std::sqrt(change*90*90)/mean;
	}
	printf("Dark passage at occlusion 10: grain %.4f / %.4f, at 3 %.4f\n",strong[0],strong[1],grain[1]);
	assert(strong[1]<1.15*grain[1]);
	EffectorRaysRelease();
}

static void bounceScale(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=settings.v[giFilter]=settings.v[giQuality]=1;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	world={};
	world.lightCount=1;
	world.lights[0]={{0,0,0},10,{1,1,1},-1,{},0};
	// A small white patch behind the eye produces sparse bright hits across
	// one flat receiver. Compare the entire filtered field, not a chosen ray.
	std::vector<FxTri> panels={
		{{-8,-8,1},{0,8,1},{8,-8,1},0x00000002u},
		{{-.15f,-.15f,-.5f},{.15f,-.15f,-.5f},{0,.15f,-.5f},0xffffff02u}
	};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	const unsigned w=128,h=96;
	std::vector<FxPixel> reference(w*h);
	double energy=0;
	for(float strength:{3.f,.5f,9.f,0.f}) {
		settings.v[giBounce]=strength;
		assert(EffectorTrace(camera,world,settings,w,h,map,status));
		double error=0;
		for(unsigned i=0;i<w*h;++i) {
			const FxPixel p=sample(i);
			if(strength==3) {
				reference[i]=p;
				energy+=p.light[0];
			} else {
				assert(p.light[3]==reference[i].light[3]);
				if(strength==0) assert(p.light[0]==0);
				else error+=fabs(p.light[0]*(3./strength)-reference[i].light[0]);
			}
		}
		assert(energy>.01);
		printf("Filtered GI %.1f: relative L1 error %.6f\n",strength,error/energy);
		fflush(stdout);
		assert(error<.005*energy);
	}
	// Sparse hits reveal ripples at the spacing of the second filter pass.
	// Measure the second difference on both axes, away from the border.
	double curvature=0,interior=0;
	for(unsigned y=9;y<h-9;++y) for(unsigned x=9;x<w-9;++x) {
		const unsigned i=y*w+x;
		const float center=reference[i].light[0];
		for(unsigned step:{1u,w})
			curvature+=fabs(reference[i-step].light[0]+reference[i+step].light[0]-2*center);
		interior+=center;
	}
	assert(interior>0);
	const double relativeCurvature=curvature/(2*interior);
	printf("Filtered GI relative curvature %.6f\n",relativeCurvature);
	fflush(stdout);
	assert(relativeCurvature<.16);
	EffectorRaysRelease();
}

static void checkBoundary(bool compute)
{
	// Coplanar glass and metal have the same normal and depth. The glass
	// sample at the pixel centre must keep its sign and its own reflection.
	std::vector<FxTri> panels={
		{{-10,-10,2},{0,10,2},{0,-10,2},0xf0f0f005u},
		{{0,-10,2},{0,10,2},{10,-10,2},0xf0f0f006u}
	};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	assert(EffectorTrace(camera,world,settings,2,1,map,status));
	const FxPixel metal=sample(0),glass=sample(1);
	assert(metal.guide[3]>0 && glass.guide[3]<0 && metal.reflection[3]>glass.reflection[3]+.1);
	assert(EffectorTrace(camera,world,settings,2,1,map,status,1,1));
	const FxPixel resolved=sample(0);
	assert(fabs(resolved.guide[3]+2)<.002 && fabs(resolved.guide[2]+7)<.002);
	assert(fabs(resolved.reflection[3]-glass.reflection[3])<.001);
}

static void cutouts(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=settings.v[reflOn]=1;
	settings.v[metalRough]=0; // A polished panel reflects the cutout head-on.
	settings.v[reflRelief]=settings.v[reflJitter]=0;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	world={};
	world.ambient[0]=world.ambient[1]=world.ambient[2]=1;
	const unsigned masked=(1u<<kFxMaskShift)|kFxTextured|kFxCutout|1;
	const FxTri leaf={{-8,-8,1},{0,8,1},{8,-8,1},masked,{0xfe00,0,0x0200}};
	const FxTri solid={{-8,-8,2},{0,8,2},{8,-8,2},0xf0f0f005u};
	std::vector<FxTri> panels={leaf,solid};
	std::vector<unsigned> atlas(kFxTilePixels,0xff00ff00u);
	assert(!EffectorBuild(panels,compute,status,atlas)); // missing mask
	atlas.resize(2*kFxTilePixels);
	for(unsigned y=0;y<kFxMaskSize;++y)
		for(unsigned x=0;x<kFxMaskSize;++x) {
			unsigned pixel=x<kFxMaskSize/2 ? 0xc800ff00u : 0xc700ff00u;
			atlas[kFxTilePixels+y/4*kFxTile+x/4]|=play::effector_dds::coverageBit(pixel,200,x,y);
		}
	assert(EffectorBuild(panels,compute,status,atlas));
	checkBackend(compute);
	// Across a UV seam, 199/255 lets the ray reach the metal behind the
	// leaf. 200/255 covers it. An all-masked BLAS can also miss entirely.
	camera.origin[0]=-1;
	assert(trace().guide[2]==-6);
	camera.origin[0]=1;
	assert(trace().guide[2]==-2);
	panels={leaf};
	assert(EffectorBuild(panels,compute,status,atlas));
	checkBackend(compute);
	assert(trace().guide[2]==-2);
	camera.origin[0]=-1;
	assert(trace().guide[3]==0);
	camera.origin[0]=0;
	// Two neighbouring texels (5,11) and (6,11) share one packed word.
	// Only the first is covered. Check the bit selection on each GPU path.
	std::fill(atlas.begin()+kFxTilePixels,atlas.end(),0u);
	atlas[kFxTilePixels+2*kFxTile+1]=1u<<13;
	for(unsigned i=0;i<2;++i) {
		for(unsigned& uv:panels[0].uv) uv=0x002e0016u+4*i;
		assert(EffectorBuild(panels,compute,status,atlas));
		checkBackend(compute);
		const FxPixel p=trace();
		assert(i ? p.guide[3]==0 : p.guide[2]==-2);
	}
	// A masked surface behind the eye occludes the red bounce and mirror
	// only when covered. Its alpha must never leak into albedo's red byte.
	const FxTri back={{-40,-40,-1},{40,-40,-1},{0,40,-1},masked};
	const FxTri wall={{-80,-80,-2},{80,-80,-2},{0,80,-2},0xff000002u};
	for(unsigned covered=0;covered<2;++covered) {
		panels={back,solid,wall};
		std::fill(atlas.begin()+kFxTilePixels,atlas.end(),covered ? 0xffffu : 0u);
		assert(EffectorBuild(panels,compute,status,atlas));
		checkBackend(compute);
		const FxPixel p=trace();
		assert(p.reflection[covered]>.2 && p.reflection[1-covered]==0);
		assert(p.light[covered]>.01 && p.light[1-covered]==0);
	}
	// R2: look directly at the pane, then turn to the mirror. The covered
	// thin pane receives reflections but transmits both secondary paths.
	world.deferred=1;
	const unsigned glass=(masked&~7u)|6u;
	panels={back,solid,wall};
	panels[0].material=(glass&~kFxCutout)|kFxThinGlass;
	assert(!EffectorBuild(panels,compute,status,atlas));
	panels[0].material=glass|kFxThinGlass|kFxOpaqueGlass;
	assert(!EffectorBuild(panels,compute,status,atlas));
	auto pane=[&](unsigned material,bool hole,float depth) {
		panels={back,solid,wall}; // The previous acceleration build can reorder triangles.
		panels[0].material=material;
		std::fill(atlas.begin()+kFxTilePixels,atlas.end(),hole ? 0u : 0xffffu);
		assert(EffectorBuild(panels,compute,status,atlas));
		checkBackend(compute);
		camera.forward[2]=camera.right[0]=-1;
		const FxPixel direct=trace();
		assert(fabs(direct.guide[3]-depth)<.002f);
		if(!hole && (material&7u)==6) {
			assert(fabs(direct.guide[2]+7)<.002f);
			assert(direct.reflection[3]>.001f);
		}
		camera.forward[2]=camera.right[0]=1;
		const FxPixel reflected=trace();
		const unsigned channel=hole || (material&kFxThinGlass) ? 0 : 1;
		assert(reflected.reflection[channel]>.2f && reflected.reflection[1-channel]==0);
		assert(reflected.light[channel]>.01f && reflected.light[1-channel]==0);
	};
	pane(glass|kFxThinGlass,false,-1);
	pane(glass|kFxThinGlass,true,2);
	pane(glass|kFxOpaqueGlass,false,1);
	pane(masked,false,1);
	world.deferred=0;
	// Early-exit visibility query for wet asphalt underneath an alpha-tested roof.
	camera.forward[2]=0; camera.forward[1]=-1;
	camera.up[1]=0; camera.up[2]=1;
	world.rain=1;
	for(unsigned covered=0;covered<2;++covered) {
		panels={{{-10,-2,-10},{0,-2,10},{10,-2,-10},0x80808003u},
		        {{-10,3,-10},{10,3,-10},{0,3,10},masked}};
		std::fill(atlas.begin()+kFxTilePixels,atlas.end(),covered ? 0xffffu : 0u);
		assert(EffectorBuild(panels,compute,status,atlas));
		checkBackend(compute);
		assert(covered ? trace().reflection[3]==0 : trace().reflection[3]>.04);
	}
	EffectorRaysRelease();
}

static void roadBlend(bool compute)
{
	settings=FxDefaults();
	settings.v[reflOn]=settings.v[reflSamples]=1;
	settings.v[groundWet]=0;
	world={};
	camera={};
	camera.forward[1]=-1;
	camera.right[0]=camera.up[2]=camera.sx=camera.sy=1;
	// One mask texel per metre. Only the last nibble of the last tile
	// is asphalt, so sampling across either signed UV seam blends to earth.
	const unsigned blend=kFxTextured|kFxRoadBlend|(1u<<kFxMaskShift);
	std::vector<FxTri> floor={{{-8,-2,-8},{0,-2,8},{8,-2,-8},blend,
		{0xfff8fff8u,0x00080000u,0xfff80008u}}};
	std::vector<unsigned> atlas(kFxTilePixels);
	assert(!EffectorBuild(floor,compute,status,atlas)); // missing mask
	atlas.resize((1+kFxRoadTiles)*kFxTilePixels);
	atlas.back()=0xf0000000u;
	for(unsigned invalid:{blend+(1u<<kFxMaskShift),blend|kFxCutout,blend|1u,blend^kFxTextured}) {
		floor[0].material=invalid;
		assert(!EffectorBuild(floor,compute,status,atlas));
	}
	floor[0].material=blend;
	assert(EffectorBuild(floor,compute,status,atlas));
	checkBackend(compute);
	auto probe=[](float x,float z) {
		camera.origin[0]=x;
		camera.origin[2]=z;
		return trace();
	};
	const float dry=probe(-.5f,-.5f).reflection[3];
	world.rain=1;
	const FxPixel road=probe(-.5f,-.5f), earth=probe(.5f,-.5f);
	assert(road.guide[2]==-4 && earth.guide[2]==-1);
	assert(road.reflection[3]>dry+.04f && earth.reflection[3]==0);
	const float edge=probe(0,-.5f).reflection[3], corner=probe(0,0).reflection[3];
	assert(road.reflection[3]>edge && edge>corner && corner>earth.reflection[3]);
	EffectorRaysRelease();
}

static FxPixel suite(bool compute)
{
	settings = FxDefaults();
	settings.v[giOn] = settings.v[reflOn] = 1;
	settings.v[metalRough]=0; // Explicit mirror, including off-camera surfaces.
	settings.v[reflJitter] = settings.v[reflRelief] = 0;
	world = {};
	camera = {};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	world.lights[0] = {{0,0,-1},20,{2,2,2},-1,{},0};
	world.lightCount = 1;
	scene(compute,5);
	FxPixel lit=trace();
	printf("Behind-eye wall: Z %.3f, GI %.6f, mirror %.6f at %.3f\n",lit.guide[3],lit.light[0],lit.reflection[0],lit.reflection[3]);
	assert(fabs(lit.guide[3]-2)<.002 && fabs(lit.guide[2]+6)<.002);
	assert(lit.reflection[3]>.2 && lit.reflection[0]>.5 && lit.reflection[1]<.04);
	assert(map.projected && lit.projection[2]==0); // reflection target behind the eye
	assert(fabs(lit.light[0]-.348f)<.035f); // Measured .3479 on DXR and Compute.
	assert(lit.light[0]>lit.light[1]*10);
	// Disabled lamps cannot illuminate either path, even if supplied by an older host.
	world.deferred=1;
	world.lights[0].indirectOnly=1;
	const FxPixel indirect=trace();
	assert(indirect.reflection[0]<.001 && indirect.light[0]==0);
	world.lights[0].indirectOnly=0;
	world.lights[0].color[0]=.5f;
	const FxPixel deferred=trace();
	// R2 uses (1 - d^2 / range^2), R1 retains (1 - d / range)^2.
	// Test the transfer and falloff separately, including half range.
	const float dist=1-settings.v[giBias]*.01f;
	const float ratio=1+dist/world.lights[0].range;
	assert(fabs(deferred.reflection[0]-lit.reflection[0]*.125f*ratio*ratio)<.001);
	world.lights[0].range=2*dist;
	const float expected=(240.f/255.f)*.5f*.75f;
	assert(fabs(trace().reflection[0]-expected*expected)<.001);
	world.lights[0].range=20;
	world.lights[0].color[0]=2;
	assert(fabs(trace().reflection[0]-deferred.reflection[0]*16)<.003);
	world.deferred=0;
	// A second effect must not add another specular term to diffuse GI.
	settings.v[giSpecQuality]=2;
	FxPixel both=trace();
	assert(fabs(both.reflection[3]-lit.reflection[3])<.001 && fabs(both.light[0]-lit.light[0])<.001);
	settings.v[reflFade]=1;
	assert(trace().reflection[3]==0);
	settings.v[reflFade]=FxInfo(reflFade).initial;
	settings.v[reflStrength]=0;
	assert(trace().reflection[3]>.1);
	assert(!map.projected);
	settings.v[reflStrength]=FxInfo(reflStrength).initial;
	settings.v[reflOn]=0;
	settings.v[giRough]=0;
	FxPixel spec=trace();
	assert(!map.projected);
	assert(spec.reflection[0]>.5 && spec.reflection[3]>.1 && fabs(spec.light[0]-lit.light[0])<.001);
	settings.v[reflOn]=1;
	settings.v[giSpecQuality]=0;
	settings.v[giRough]=FxInfo(giRough).initial;
	trace();
	const unsigned rev = map.revision;
	settings.v[hdrOut]=1;
	settings.v[giDetail]=settings.v[reflDetail]=0;
	settings.v[reflBlend]=12;
	settings.v[rayPreview]=1;
	std::swap(settings.order[0],settings.order[4]);
	trace();
	assert(map.revision==rev);
	// A narrower FOV still sees the same centre ray.
	camera.sx=camera.sy=.28f;
	assert(fabs(trace().reflection[0]-lit.reflection[0])<.001);
	checkDenoise();
	checkRayBlending();
	// Cover two strip boundaries and a partial thread group in both axes.
	// Every ray at this FOV hits the same panel, including the last row.
	if (compute) assert(FxStripRows(settings,1913,137,false)==64);
	assert(EffectorTrace(camera,world,settings,1913,137,map,status));
	for (unsigned i=0; i<1913*137; ++i)
		assert(fabs(sample(i).guide[3]-2)<.002 && sample(i).reflection[0]>.5);
	if (test4K) {
		for (unsigned h : {1080u,2160u}) {
			// Cover both possible final light planes.
			settings.v[giBlend]=h==1080 ? 12.f : 32.f;
			unsigned w=h*16/9;
			assert(EffectorTrace(camera,world,settings,3840,2160,map,status,w,h));
			assert(map.projected && map.width==w && map.height==h);
			// Cover every row including fences, partial groups and the last texel.
			for (unsigned y=0;y<h;++y) for (unsigned x : {0u,w/2,w-1}) {
				FxPixel p=sample(y*w+x);
				assert(fabs(p.guide[3]-2)<.002 && p.reflection[0]>.5 && p.reflection[3]>.2);
				assert(p.projection[2]==0);
			}
			printf("3840x2160 rays -> %ux%u map, all rows passed\n",w,h);
		}
		settings.v[giBlend]=0;
	}
	camera.sx=camera.sy=1;
	world.actors[0]={{0,0,-.8f},0,{.5f,.5f,.1f},0};
	world.actorCount=1;
	const FxPixel actor=trace();
	assert(actor.reflection[0]<.001 && actor.projection[2]==0);
	// The ray passes through a corner of the original box, but misses
	// the ellipsoid, and therefore still sees the reflected world.
	world.actors[0].center[0]=world.actors[0].center[1]=.45f;
	assert(trace().reflection[0]>.5);
	world.actorCount=0;
	settings.v[metalStrength]=0;
	assert(trace().reflection[3]==0);
	settings.v[metalStrength]=FxInfo(metalStrength).initial;
	world.lightCount = 0;
	FxPixel dark=trace();
	assert(dark.light[0]<.001 && dark.reflection[0]<.001);
	world.lightCount=1;
	texturedWall(compute);
	checkBoundary(compute);
	// A new helper starts with a fresh cache. The compositor must still see
	// a new revision even when two scenes first render the same dimensions.
	world.rain=1;
	scene(compute,1);
	assert(trace().reflection[3]==0);
	const unsigned oldScene = map.revision;
	// Rotate the same panel and eye into a floor/roof configuration.
	camera.forward[2]=0; camera.forward[1]=-1;
	camera.up[1]=0; camera.up[2]=1;
	for (unsigned roof=0;roof<2;++roof) {
		std::vector<FxTri> floor = { {{-10,-2,-10},{0,-2,10},{10,-2,-10},0x80808003u} };
		if (roof) floor.push_back({{-10,3,-10},{10,3,-10},{0,3,10},0x80808002u});
		assert(EffectorBuild(floor,compute,status));
		checkBackend(compute);
		world.rain=0;
		const float dry=trace().reflection[3];
		assert(map.revision != oldScene);
		world.rain=1;
		const float wet=trace().reflection[3];
		printf("Asphalt: roof %u, dry %.5f, rain %.5f\n",roof,dry,wet);
		assert(roof ? fabs(wet-dry)<.001 : wet>dry+.04);
	}
	EffectorRaysRelease();
	return lit;
}

static void reflectionAngles(bool compute)
{
	settings=FxDefaults();
	settings.v[reflOn]=1;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	world={};
	world.ambient[0]=world.ambient[1]=world.ambient[2]=1;
	// Match a flat sheet of painted metal in a small room. Distances
	// are perpendicular to the wall, measured in metres.
	std::vector<FxTri> panels={
		{{-80,-80,2},{0,80,2},{80,-80,2},0x80808005u},
		{{-90,-90,-2},{90,-90,-2},{0,90,-2},0xff000002u}
	};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	camera.origin[2]=-1;
	const FxPixel front=trace();
	assert(front.reflection[3]==0);
	camera.origin[2]=1.7f;
	assert(trace().reflection[3]==0);
	camera.right[0]=camera.forward[2]=.6f;
	camera.right[2]=-.8f;
	camera.forward[0]=.8f;
	const FxPixel angled=trace();
	assert(angled.reflection[3]>.02 && angled.reflection[0]>.1);
	// A saved GI configuration must not colour the fallback when GI is off.
	settings.v[giAmbient]=0;
	settings.v[giSky]=1;
	settings.v[giBias]=10;
	const FxPixel standalone=trace();
	assert(!memcmp(angled.reflection,standalone.reflection,sizeof(angled.reflection)));
	assert(!memcmp(angled.projection,standalone.projection,sizeof(angled.projection)));
	camera.origin[2]=.5f;
	const float intermediate=trace().reflection[3];
	assert(intermediate>0 && intermediate<angled.reflection[3]);
	camera.origin[2]=-1;
	const float farWeight=trace().reflection[3];
	assert(farWeight==0);
	settings.v[metalRough]=0;
	assert(trace().reflection[3]>.45); // custom mirror retains its full range
	settings.v[reflFade]=2;
	assert(trace().reflection[3]==0);
	printf("Metal wall: front %.4f, angled near %.4f, middle %.4f, far %.4f\n",
		front.reflection[3],angled.reflection[3],intermediate,farWeight);

	// At a glancing angle a uniformly painted wall must keep straight
	// reflected edges even at maximum relief. A procedural sine wave
	// used to bend a whole building as the hit moved along the panel.
	settings=FxDefaults();
	settings.v[reflOn]=1;
	settings.v[reflRelief]=0;
	camera.origin[2]=1.7f;
	camera.sx=.16f;
	camera.sy=.4f;
	panels={
		{{-80,-80,2},{0,80,2},{80,-80,2},kFxTextured|5,{0,0x40002000,0x4000}},
		{{-90,-90,-2},{5.73f,-90,-2},{5.73f,90,-2},0xff000002u},
		{{5.73f,-90,-2},{90,90,-2},{5.73f,90,-2},0x0000ff02u}
	};
	std::vector<unsigned> paint(kFxTilePixels,0x808080u);
	assert(EffectorBuild(panels,compute,status,paint));
	checkBackend(compute);
	const unsigned w=65,h=33;
	assert(EffectorTrace(camera,world,settings,w,h,map,status));
	std::vector<FxTexel> flat(map.plane(2),map.plane(2)+w*h);
	assert(sample(0).reflection[0]>.2 && sample(w-1).reflection[2]>.2);
	settings.v[reflRelief]=settings.v[reflScale]=1;
	assert(EffectorTrace(camera,world,settings,w,h,map,status));
	assert(!memcmp(flat.data(),map.plane(2),flat.size()*sizeof(FxTexel)));

	// A metal floor below a standing eye. A jump or a step must not blink its reflection out,
	// but a floor far below stays without one.
	settings=FxDefaults();
	settings.v[reflOn]=1;
	panels={
		{{-80,0,-80},{0,0,160},{80,0,-80},0x80808005u},
		{{-80,8,-80},{80,8,-80},{0,8,160},0xff000002u}
	};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	camera={};
	camera.right[0]=camera.sx=camera.sy=1;
	camera.forward[1]=-.6f; camera.forward[2]=.8f;
	camera.up[1]=.8f; camera.up[2]=.6f;
	float height[5]={};
	const float eyes[]={1.7f,2.f,2.4f,2.9f,6.5f};
	for(int i=0;i<5;++i) {
		camera.origin[1]=eyes[i];
		height[i]=trace().reflection[3];
	}
	printf("Metal floor from 1.7/2.0/2.4/2.9/6.5 m: %.4f %.4f %.4f %.4f %.4f\n",height[0],height[1],height[2],height[3],height[4]);
	assert(fabs(height[0]/.0353-1)<.03); // The share of a standing eye before the floor term.
	for(int i=1;i<4;++i) assert(height[i]>=.7f*height[0]);
	assert(height[4]==0);
	EffectorRaysRelease();
}

static void reflect(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=settings.v[reflOn]=1;
	settings.v[giAmbient]=settings.v[metalStrength]=settings.v[reflStrength]=1;
	settings.v[metalRough]=0;
	settings.v[reflJitter]=settings.v[reflRelief]=1;
	settings.v[reflSamples]=8;
	settings.v[giBias]=10;
	world={};
	world.ambient[0]=world.ambient[1]=world.ambient[2]=1;
	camera={};
	camera.right[0]=camera.forward[2]=.8f;
	camera.right[2]=-.6f;
	camera.forward[0]=.6f;
	camera.up[1]=camera.sx=camera.sy=1;
	// The upright mirror is viewed obliquely. The red strip is 4 cm from
	// the mirror, inside the diffuse bias, but outside the camera ray.
	std::vector<FxTri> panels={
		{{-8,-8,2},{0,8,2},{8,-8,2},0xf0f0f005u},
		{{1.514f,-1,1.96f},{1.542f,-1,1.96f},{1.528f,1,1.96f},0xff000002u}
	};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	const FxPixel polished=trace();
	assert(fabs(polished.guide[3]-2.5f)<.002 && polished.reflection[3]==1);
	assert(polished.reflection[0]>.95 && polished.reflection[1]==0 && polished.reflection[2]==0);
	settings.v[reflSamples]=1;
	const FxPixel single=trace();
	assert(!memcmp(polished.reflection,single.reflection,sizeof(single.reflection)));
	settings.v[metalRough]=1;
	settings.v[reflSamples]=8;
	const FxPixel rough=trace();
	assert(rough.reflection[3]<.1);
	settings.v[reflOn]=0;
	const FxPixel disabled=trace();
	assert(disabled.reflection[3]==0);
	for (const FxPixel& p : {single,rough,disabled}) {
		assert(!memcmp(polished.guide,p.guide,sizeof(p.guide)));
		assert(!memcmp(polished.light,p.light,sizeof(p.light)));
	}

	// Two facets of a curved metal shell share the same seam normal.
	// A green strip behind the eye records whether the reflected rays
	// meet at the seam or diverge with the two geometric face normals.
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	settings.v[reflOn]=1;
	settings.v[metalRough]=0;
	panels={
		{{-2,0,2.4f},{0,4,2},{0,-4,2},0xf0f0f005u},
		{{0,-4,2},{0,4,2},{2,0,2.4f},0xf0f0f005u}
	};
	const float edges[]={-30,-1.5f,1.5f,30};
	const unsigned colors[]={0xff000002u,0x00ff0002u,0x0000ff02u};
	for (int i=0;i<3;++i) {
		float a=edges[i], b=edges[i+1];
		panels.push_back({{a,-30,-4},{b,-30,-4},{b,30,-4},colors[i]});
		panels.push_back({{a,-30,-4},{b,30,-4},{a,30,-4},colors[i]});
	}
	const float positions[]={-.9f,-.02f,.02f,.9f};
	FxPixel hard[4];
	// Compute partitions its input in place. Keep the two facets at the
	// front of the original vector for the smooth-normal variant below.
	auto hardPanels=panels;
	assert(EffectorBuild(hardPanels,compute,status));
	checkBackend(compute);
	for (int i=0;i<4;++i) {
		camera.origin[0]=positions[i];
		hard[i]=trace();
		assert(hard[i].reflection[i<2 ? 0 : 2]>.95 && hard[i].reflection[1]==0);
	}
	// 0xffRRGGBB encodes each signed normal component around 128.
	panels[0].normal[0]=0xff548009u;
	panels[0].normal[1]=panels[0].normal[2]=0xff808001u;
	panels[1].normal[0]=panels[1].normal[1]=0xff808001u;
	panels[1].normal[2]=0xffac8009u;
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	for (int i=0;i<4;++i) {
		camera.origin[0]=positions[i];
		const FxPixel smooth=trace();
		const int channel=i==0 ? 0 : i==3 ? 2 : 1;
		assert(smooth.reflection[3]==1 && smooth.reflection[channel]>.95);
		for (int c=0;c<3;++c) if (c!=channel) assert(smooth.reflection[c]==0);
		assert(!memcmp(hard[i].guide,smooth.guide,sizeof(smooth.guide)));
		assert(!memcmp(hard[i].light,smooth.light,sizeof(smooth.light)));
	}
	assert(hard[1].guide[0]<-.5 && hard[2].guide[0]>.5);
	puts("Polished contact and curved metal reflections passed");
	EffectorRaysRelease();
}

static void wetProjection(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=settings.v[reflOn]=1;
	settings.v[giFilter]=0;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	camera.jitterX=-.035f;
	camera.jitterY=.025f;
	world={};
	world.ambient[0]=world.ambient[1]=world.ambient[2]=1;
	world.rain=1;
	const FxTri floor={{-20,-1,-20},{0,-1,20},{20,-1,-20},0x80808003u};
	const FxTri wall={{-20,-2,4},{20,-2,4},{0,20,4},0xf0f0f002u};
	std::vector<FxTri> panels={floor,wall};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	const unsigned w=8,h=8;
	assert(EffectorTrace(camera,world,settings,w,h,map,status));
	assert(map.projected && map.width==w && map.height==h);
	// Unfold the mirror at y=-1. A camera ray reaches the virtual wall
	// at Z=4, and reflecting its Y coordinate about the floor gives the
	// actual target. The target lies well above the receiver in the frame.
	for (unsigned y=6;y<8;++y) for (unsigned x=4;x<6;++x) {
		const float ndcX=(x+.5f)*2/w-1, ndcY=1-(y+.5f)*2/h;
		const float targetY=-.5f-ndcY+2*camera.jitterY;
		const FxPixel p=sample(y*w+x);
		assert(p.guide[1]>3.99f && p.reflection[3]>.04f);
		assert(fabs(p.guide[3]-1/(camera.jitterY-ndcY))<.005f);
		assert(fabs(p.projection[0]-ndcX)<.005f && fabs(p.projection[1]-targetY)<.005f);
		assert(fabs(p.projection[2]-4)<.005f && p.projection[3]>.95f);
	}
	// Every subpixel of this footprint hits the same floor and reflects
	// the same wall. The reduced projection should be centered on the footprint.
	const unsigned mw=4,mh=4,index=3*mw+2;
	assert(EffectorTrace(camera,world,settings,w,h,map,status,mw,mh));
	assert(map.projected && map.width==mw && map.height==mh);
	const FxPixel reduced=sample(index);
	assert(fabs(reduced.projection[0]-.25f)<.005f && fabs(reduced.projection[1]-.30f)<.005f);
	assert(fabs(reduced.projection[2]-4)<.005f && reduced.projection[3]>.95f);
	const std::vector<FxTexel> projected(map.plane(3),map.plane(3)+mw*mh);
	const unsigned revision=map.revision;
	settings.v[giFilter]=1;
	assert(EffectorTrace(camera,world,settings,w,h,map,status,mw,mh));
	assert(map.projected && map.revision!=revision && map.width==mw && map.height==mh);
	assert(!memcmp(projected.data(),map.plane(3),projected.size()*sizeof(FxTexel)));
	settings.v[rayDebug]=4;
	assert(EffectorTrace(camera,world,settings,w,h,map,status,mw,mh) && !map.projected);
	settings.v[rayDebug]=0;
	assert(EffectorTrace(camera,world,settings,w,h,map,status,mw,mh) && map.projected);
	assert(!memcmp(projected.data(),map.plane(3),projected.size()*sizeof(FxTexel)));
	// A wall beyond the shading range blocks the sky. R1 measures its
	// fog along the view axis. R2 takes the distance to the actual hit.
	panels[1].a[2]=panels[1].b[2]=panels[1].c[2]=12;
	assert(EffectorBuild(panels,compute,status));
	auto mirror=settings;
	mirror.v[rayRange]=5;
	mirror.v[reflSamples]=1;
	world.fogNear=10;
	for(float deferred:{0.f,1.f}) {
		world.deferred=deferred;
		assert(EffectorTrace(camera,world,mirror,w,h,map,status));
		const FxPixel farWall=sample(6*w+4);
		const float distance=deferred?sqrtf(12*12+1.92f*1.92f+5.8f*5.8f):12.f;
		assert(fabs(-3-farWall.projection[2]-distance)<.02f);
		assert(floorf(fabsf(farWall.projection[3])*.5f)==32 && farWall.reflection[0]==0);
	}
	world.deferred=0;
	world.fogNear=15;
	assert(EffectorTrace(camera,world,mirror,w,h,map,status));
	assert(sample(6*w+4).projection[2]==0);
	world.fogNear=0;
	// Open sky is distinguished from a world target that cannot be sampled.
	panels={floor};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	assert(EffectorTrace(camera,world,settings,w,h,map,status));
	const FxPixel sky=sample(6*w+4);
	assert(map.projected && sky.projection[2]<0 && sky.projection[3]>.95f);
	// Look straight down. All four reflected directions are behind the camera.
	camera={};
	camera.right[0]=camera.up[2]=1;
	camera.forward[1]=-1;
	camera.sx=camera.sy=.5f;
	settings.v[reflSamples]=1;
	assert(EffectorTrace(camera,world,settings,2,2,map,status,1,1));
	const FxPixel overhead=sample(0);
	assert(overhead.projection[2]==-2 && fabs(overhead.projection[0]-.5f)<.002f &&
		fabs(overhead.projection[1]-.5f)<.002f);
	// The ray through (-.25,-1,.25) crosses y=1 at (-.75,1,.75).
	panels.push_back({{-1,1,.5f},{-.5f,1,.5f},{-.75f,1,1},0x80808002u});
	auto mixedEdge=[&](unsigned target) {
		assert(EffectorBuild(panels,compute,status));
		assert(EffectorTrace(camera,world,settings,2,2,map,status));
		float rgb[3]={},weight=0;
		for(unsigned i=0;i<4;++i) {
			const FxPixel p=sample(i);
			if(i!=target) assert(p.projection[2]==-2);
			else if(target==0) assert(p.projection[2]==0);
			else assert(p.projection[2]>.8f);
			for(unsigned c=0;c<3;++c) rgb[c]+=p.reflection[c]*p.reflection[3];
			weight+=p.reflection[3];
		}
		assert(EffectorTrace(camera,world,settings,2,2,map,status,1,1));
		const FxPixel p=sample(0);
		assert(p.reflection[3]>0 && p.projection[2]==-2.75f);
		const float x=p.projection[0]-.5f,y=p.projection[1]-.5f;
		assert(x*x+y*y<.25f && fabs(p.projection[3]-.935f)<.002f);
		for(unsigned c=0;c<3;++c) assert(fabs(p.reflection[c]-rgb[c]/weight)<.002f);
	};
	mixedEdge(0);
	// Now intercept the representative ray with a vertical strip that
	// the camera sees. Its projection cannot stand in for all four rays.
	panels[1]={{.2875f,-.92f,-.36f},{.2875f,-.92f,-.22f},{.2875f,-.78f,-.2875f},0x80808002u};
	mixedEdge(3);
	puts("Projected wet floor: mirror geometry, supersampling, GI filter and sky passed");
	EffectorRaysRelease();
}

static void fractionalFog(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=1;
	settings.v[giQuality]=0;
	settings.v[reflOn]=settings.v[reflSamples]=settings.v[giAmbient]=1;
	settings.v[rayRange]=5;
	camera={};
	camera.right[0]=camera.up[2]=1;
	camera.forward[1]=-1;
	camera.sx=camera.sy=.5f;
	world={};
	world.deferred=world.rain=world.fogNear=1;
	world.ambient[0]=world.ambient[1]=world.ambient[2]=1;
	// Leave the zenith open for rain. Reflected rays cross Y=1 at
	// (+/- .75,+/- .75) in XZ, then hit the two overhangs at (+/- 3,+/- 3).
	std::vector<FxTri> panels={
		{{-20,-1,-20},{0,-1,20},{20,-1,-20},0x80808003u},
		{{1,10,-16},{1,10,16},{12,10,0},2u},
		{{-1,10,-16},{-1,10,16},{-12,10,0},2u},
		{}
	};
	auto probe=[&](float x,float z,float halfWidth,unsigned size,unsigned coverage) {
		panels.back()={{x-.2f,1,z-halfWidth},{x+.2f,1,z-halfWidth},{x,1,z+halfWidth},0xff000002u};
		auto scene=panels;
		assert(EffectorBuild(scene,compute,status));
		checkBackend(compute);
		assert(EffectorTrace(camera,world,settings,size,size,map,status,1,1));
		const FxPixel p=sample(0);
		assert(map.projected && p.reflection[3]>0 && p.projection[2]<-13);
		assert(floorf(fabsf(p.projection[3])*.5f)==coverage);
		assert(fabs(p.reflection[0]-(1-coverage/32.f))<.002f && p.reflection[1]==0);
	};
	for(float x:{-.75f,.75f}) for(float z:{-.75f,.75f}) probe(x,z,.1f,2,24);
	// At pixel (0,0) the second lobe ray moves along Z past the thin strip.
	camera.jitterX=-.5f;
	settings.v[reflSamples]=2;
	settings.v[reflJitter]=1;
	probe(.75f,0,.0001f,1,16);
	// Remove both overhangs. One ray hits the red strip and one sees sky.
	// Equal sky and ambient make the unprojected sky estimate independent of angle.
	panels.erase(panels.begin()+1,panels.begin()+3);
	world.sky[0]=world.sky[1]=world.sky[2]=settings.v[giSky]=1;
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	const FxPixel mixed=trace();
	assert(map.projected && mixed.projection[2]==-2.5f && fabs(mixed.projection[3]-.935f)<.002f);
	assert(fabs(mixed.projection[0]-.56155f)<.002f && fabs(mixed.projection[1]-.5f)<.002f);
	const float sky=.5f*.55f*(1-.83f*.065f);
	assert(fabs(mixed.reflection[0]-(.5f+sky))<.002f);
	assert(fabs(mixed.reflection[1]-sky)<.002f && fabs(mixed.reflection[2]-sky)<.002f);
	EffectorRaysRelease();
}

static void reflectedProxy(bool compute)
{
	settings=FxDefaults();
	settings.v[reflOn]=settings.v[reflSamples]=1;
	settings.v[metalRough]=0;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=1;
	camera.sy=2;
	world={};
	world.actorCount=1;
	std::vector<FxTri> panels={
		{{-20,-1,-20},{0,-1,20},{20,-1,-20},0x80808005u},
		{{-20,-2,4},{20,-2,4},{0,20,4},0xf0f0f002u}
	};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	// Bottom pixel hits the floor at Z=1. After 2 mm bias the mirror
	// ray follows X=0, Y=Z-1.998. Offset the sphere sideways to catch
	// projection of its centre instead of the chord (half-depth .6 m).
	auto probe=[](float z,float expected,bool reverse=false) {
		world.actors[0]={{.3f,z-1.998f,z},0,{.9f,.9f,.9f},0};
		if(reverse) std::swap(world.actors[0],world.actors[1]);
		assert(EffectorTrace(camera,world,settings,1,2,map,status));
		const FxPixel p=sample(1);
		assert(map.projected && p.reflection[3]>.1f);
		assert(p.reflection[0]==0 && p.reflection[1]==0 && p.reflection[2]==0);
		assert(fabs(p.projection[2]-expected)<.005f);
		if(expected>0) {
			assert(fabs(p.projection[0])<.005f && p.projection[3]>.95f);
			assert(fabs(p.projection[1]-(expected-1.998f)/(2*expected))<.005f);
		}
	};
	probe(3,0); // R1 has no deferred depth for the proxy.
	world.deferred=1;
	probe(3,3);
	probe(3.8f,3.6f); // The wall clips [3.2,4.4] to [3.2,4].
	probe(5,4); // Wall precedes the entire proxy.
	// A smaller proxy inside the first one cannot move its projected
	// centre when a change in the actor list reverses traversal order.
	world.actorCount=2;
	world.actors[1]={{0,1.002f,3},0,{.2f,.2f,.2f},0};
	probe(3,3);
	probe(3,3,true);
	// Force a spatial sort. The last pose belongs to the first actor,
	// and moving only its limb must change the reflected depth.
	world.actorCount=17;
	for(unsigned i=1;i<world.actorCount;++i)
		world.actors[i]={{-20.f+i,0,3},0,{.1f,.1f,.1f},kFxEllipsoid};
	const unsigned pose=kFxMaxPoses-1;
	world.actors[0]={{0,1.002f,3},0,{.8f,.8f,.8f},kFxPoseBase+pose};
	for(float z:{2.7f,3.3f}) {
		world.limbs[pose*kFxMaxLimbs]={{0,z-1.998f,z},.12f,{},0};
		assert(EffectorTrace(camera,world,settings,1,2,map,status));
		assert(fabs(sample(1).projection[2]-z)<.005f);
	}
	// A box follows the visible surface. Project its entry, not the middle of the chord.
	const FxLimb limb=world.limbs[pose*kFxMaxLimbs];
	for(int k=0;k<kFxSolidLimbs;++k) {
		world.limbs[pose*kFxMaxLimbs+k]={{0,1.002f,3},-1,{},0};
		world.limbs[pose*kFxMaxLimbs+k].axis[k]=1/.2f;
	}
	assert(EffectorTrace(camera,world,settings,1,2,map,status));
	assert(fabs(sample(1).projection[2]-2.8f)<.005f);
	for(int k=0;k<kFxSolidLimbs;++k) world.limbs[pose*kFxMaxLimbs+k]={};
	world.limbs[pose*kFxMaxLimbs]=limb;
	// The colour above the shape number tints the estimate of an unseen side.
	world.ambient[0]=world.ambient[1]=world.ambient[2]=1;
	world.actors[0].shape|=0x804020u<<8;
	assert(EffectorTrace(camera,world,settings,1,2,map,status));
	{
		const FxPixel p=sample(1);
		printf("Body: %.4f %.4f %.4f w %.3f\n",p.reflection[0],p.reflection[1],p.reflection[2],p.projection[3]);
		// The tag of a moving body stands in front of the clarity.
		assert(p.projection[3]>2.95f && p.projection[3]<=3);
		assert(p.reflection[0]>3*p.reflection[1] && p.reflection[1]>3*p.reflection[2]);
	}
	world.actors[0].shape=kFxPoseBase+kFxMaxPoses;
	assert(!EffectorTrace(camera,world,settings,1,2,map,status));
	EffectorRaysRelease();
}

static void posedShadow(bool compute)
{
	settings=FxDefaults();
	settings.v[reflOn]=settings.v[reflSamples]=1;
	settings.v[metalRough]=0;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	world={};
	world.deferred=1;
	world.sunDir[0]=.8f; world.sunDir[2]=.6f;
	world.sunColor[0]=1;
	scene(compute,5);
	// The reflected wall at Z=-2 sees the sun between two vertical legs.
	// A single body ellipsoid blocks that gap.
	const float lit=trace().reflection[0];
	assert(lit>.1f);
	world.actorCount=1;
	world.actors[0]={{1.2f,.25f,-1.1f},0,{.5f,.8f,.5f},kFxEllipsoid};
	assert(trace().reflection[0]<.001f);
	world.actors[0].shape=kFxPoseBase;
	world.limbs[0]={{1.f,.25f,-.95f},.12f,{0,.85f,0},0};
	world.limbs[1]={{1.4f,.25f,-1.25f},.12f,{0,.85f,0},0};
	assert(fabs(trace().reflection[0]-lit)<.001f);
	// The shin crosses the ray below its centre, outside a sphere of radius .12.
	world.limbs[1].center[0]=1.2f;
	world.limbs[1].center[2]=-1.1f;
	assert(trace().reflection[0]<.001f);
	// The same shin in the last slot. The slots before it are far away.
	const FxLimb shin=world.limbs[1];
	for(unsigned i=0;i<kFxMaxLimbs-1;++i) world.limbs[i]={{1.2f,30.f+i,-1.1f},.01f,{},0};
	assert(fabs(trace().reflection[0]-lit)<.001f);
	world.limbs[kFxMaxLimbs-1]=shin;
	assert(trace().reflection[0]<.001f);
	EffectorRaysRelease();
}

// A crate and a barrel in the limbs of a pose must darken the floor like the same shapes built from triangles.
static void solidProps(bool compute)
{
	for(int barrel=0;barrel<2;++barrel) {
		// Half sizes, and the unit axes of a prop turned by 45 degrees.
		const float half[]={barrel ? .3f : .5f,barrel ? .45f : .4f,barrel ? .3f : .5f},r=std::sqrt(.5f);
		const float axes[3][3]={{r,0,-r},{0,1,0},{r,0,r}};
		const auto corner=[&](float x,float y,float z,float* out) {
			const float at[]={x*half[0],y*half[1],z*half[2]};
			for(int k=0;k<3;++k) out[k]=axes[0][k]*at[0]+axes[1][k]*at[1]+axes[2][k]*at[2]+(k==1 ? half[1] : 0);
		};
		std::vector<FxTri> tris;
		panel(tris,1,0,-20,20,-20,20,0,5,0,0xc0c0c002u);
		std::vector<FxTri> floor=tris; // The build sorts its triangles.
		auto add=[&](const float* a,const float* b,const float* c) {
			tris.push_back({{a[0],a[1],a[2]},{b[0],b[1],b[2]},{c[0],c[1],c[2]},0xc0804004u});
		};
		// A square is a ring of four corners, a barrel one of 32.
		const int sides=barrel ? 32 : 4;
		const float wide=barrel ? 1 : std::sqrt(2.f);
		for(int i=0;i<sides;++i) {
			const float u0=6.2831853f*(i+.5f)/sides,u1=6.2831853f*(i+1.5f)/sides;
			float low0[3],low1[3],top0[3],top1[3],bottom[3],lid[3];
			corner(wide*std::cos(u0),-1,wide*std::sin(u0),low0);
			corner(wide*std::cos(u1),-1,wide*std::sin(u1),low1);
			corner(wide*std::cos(u0),1,wide*std::sin(u0),top0);
			corner(wide*std::cos(u1),1,wide*std::sin(u1),top1);
			corner(0,-1,0,bottom);
			corner(0,1,0,lid);
			add(low0,low1,top1); add(low0,top1,top0);
			add(low0,low1,bottom); add(top0,top1,lid);
		}
		plainView(.04f,.04f);
		settings.v[giQuality]=4;
		settings.v[giFilter]=0;
		camera.forward[1]=-1; camera.forward[2]=0;
		camera.up[1]=0; camera.up[2]=1;
		camera.origin[1]=.5f;
		float open[3][2],foot[2],deep[2]={};
		// The round axis of a barrel is the last one of its solid.
		const int order[]={0,barrel ? 2 : 1,barrel ? 1 : 2};
		for(int kind=0;kind<3;++kind) {
			// The triangles, then the solid, then the plain ellipsoid that it replaces.
			if(kind<2) assert(EffectorBuild(kind ? floor : tris,compute,status));
			checkBackend(compute);
			if(kind) {
				world.actorCount=1;
				const float across=r*(half[0]+half[2]);
				world.actors[0]={{0,half[1],0},0,{across,half[1],across},kind==1 ? unsigned(kFxPoseBase) : unsigned(kFxEllipsoid)};
				for(int k=0;k<kFxSolidLimbs;++k) {
					FxLimb& limb=world.limbs[k];
					limb={{0,half[1],0},-1,{},barrel ? 1.f : 0.f};
					for(int j=0;j<3;++j) limb.axis[j]=axes[order[k]][j]/half[order[k]];
				}
			}
			for(int away=0;away<2;++away) {
				const float at=half[0]+(away ? .25f : .08f);
				for(int k=0;k<3;k+=2) camera.origin[k]=axes[0][k]*at;
				assert(EffectorTrace(camera,world,settings,24,24,map,status));
				open[kind][away]=0;
				for(unsigned i=0;i<24*24;++i) open[kind][away]+=sample(i).light[3]/(24*24);
			}
			if(kind==2) continue;
			// The physics shape is 4 cm wider here, so the floor at the foot of the mesh lies inside it.
			if(kind) for(int k=0;k<kFxSolidLimbs;++k)
				for(float& a : world.limbs[k].axis) a*=half[0]/(half[0]+.04f);
			if(kind) for(float& e : world.actors[0].extent) e+=.06f;
			for(int k=0;k<3;k+=2) camera.origin[k]=axes[0][k]*(half[0]+.02f);
			assert(EffectorTrace(camera,world,settings,24,24,map,status));
			foot[kind]=0;
			for(unsigned i=0;i<24*24;++i) foot[kind]+=sample(i).light[3]/(24*24);
			if(!kind) continue;
			// The box of a slanted hull lies far outside its skin. A surface deep inside keeps its light.
			// The depth counts in metres, so a wide solid does the same with the foot 12 cm inside.
			for(int wider=0;wider<2;++wider) {
				const float pad=wider ? 1.2f : .3f,side=wider ? .14f : pad;
				for(int k=0;k<kFxSolidLimbs;++k)
					for(int j=0;j<3;++j) world.limbs[k].axis[j]=axes[order[k]][j]/(half[order[k]]+pad);
				world.actors[0].extent[0]=world.actors[0].extent[1]=world.actors[0].extent[2]=2.8f;
				for(int k=0;k<3;k+=2) camera.origin[k]=axes[0][k]*(half[0]+pad-side+.02f);
				assert(EffectorTrace(camera,world,settings,24,24,map,status));
				deep[wider]=0;
				for(unsigned i=0;i<24*24;++i) deep[wider]+=sample(i).light[3]/(24*24);
			}
		}
		printf("%s: open at 8/25 cm %.3f/%.3f, as a solid %.3f/%.3f, as an ellipsoid %.3f/%.3f\n",barrel ? "Barrel" : "Crate",
			open[0][0],open[0][1],open[1][0],open[1][1],open[2][0],open[2][1]);
		printf("  at the foot %.3f, inside the solid %.3f, deep inside %.3f, 12 cm inside a wide solid %.3f\n",foot[0],foot[1],deep[0],deep[1]);
		assert(fabs(foot[1]-foot[0])<.15);
		assert(deep[0]>.99 && deep[1]>.99);
		for(int away=0;away<2;++away) assert(fabs(open[1][away]-open[0][away])<(barrel ? .02 : .01));
		assert(fabs(open[2][0]-open[0][0])>.03);
	}
	EffectorRaysRelease();
}

// Waves on water must bend the mirror image, and only if they are enabled.
static void waterRelief(bool compute)
{
	std::vector<FxTri> tris={
		{{-8,-8,2},{0,8,2},{8,-8,2},0xf0f0f007u},
		{{-8,-8,-4},{8,-8,-4},{0,8,-4},kFxTextured|2,{0xfe00,0x0200,0}}
	};
	std::vector<unsigned> atlas(kFxTilePixels);
	for (unsigned i=0;i<atlas.size();++i) atlas[i]=(i%kFxTile)<kFxTile/2 ? 0x0000ff : 0xff0000;
	assert(EffectorBuild(tris,compute,status,atlas));
	checkBackend(compute);
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=1;
	camera.sx=camera.sy=.3f;
	world={};
	world.ambient[0]=world.ambient[1]=world.ambient[2]=1;
	settings=FxDefaults();
	settings.v[reflOn]=settings.v[reflSamples]=settings.v[giAmbient]=1;
	settings.v[reflRelief]=0;
	const unsigned n=16;
	float flat[n*n];
	for (int pass=0;pass<2;++pass) {
		settings.v[reflRelief]=pass*.5f;
		assert(EffectorTrace(camera,world,settings,n,n,map,status));
		double change=0;
		for (unsigned i=0;i<n*n;++i) {
			const FxPixel p=sample(i);
			assert(p.reflection[3]>0);
			if (!pass) flat[i]=p.reflection[0];
			else change+=fabs(p.reflection[0]-flat[i]);
		}
		if (pass) { printf("Water relief: mean change %.4f\n",change/(n*n)); assert(change/(n*n)>.02); }
	}
	EffectorRaysRelease();
}

static void bulbSweep(bool blocked,float fov=0)
{
	const unsigned w=96,h=64,steps=16;
	auto view=camera;
	auto sceneWorld=world;
	auto glossy=settings;
	view.sx=.30f; view.sy=.20f;
	glossy.v[metalRough]=.10f;
	glossy.v[reflJitter]=.25f;
	glossy.v[reflSamples]=2;
	glossy.v[reflFov]=fov;
	const float aperture=fov ? std::tan(fov*.008726646f) : view.sy;
	// Advance one reflected pixel, accounting for the path to the mirror
	// and the independently adjustable angular field of the reflected leg.
	const float pitch=2*(2*view.sy+3.298f*aperture)/h;
	double total=0,low=1e9,high=0,previous=0,step=0,peak=0;
	unsigned partial=0,unmarked=0;
	for(unsigned i=0;i<=(blocked ? 0u : steps);++i) {
		sceneWorld.bulbs[0].center[0]=pitch*i/steps;
		assert(EffectorTrace(view,sceneWorld,glossy,w,h,map,status));
		assert(map.projected);
		double energy=0;
		for(unsigned y=h/2-7;y<h/2+7;++y) for(unsigned x=w/2-7;x<w/2+7;++x) {
			const FxPixel p=sample(y*w+x);
			const double red=p.reflection[0];
			if(red<=0) continue;
			if(p.projection[3]>=0 || p.projection[2]!=0) ++unmarked;
			if(red>.01 && red<11) ++partial;
			const double value=std::pow(red,1./2.2)*p.reflection[3];
			energy+=value;
			peak=std::max(peak,value);
		}
		if(blocked) { assert(energy==0); return; }
		if(previous>0) step=std::max(step,fabs(energy-previous)/previous);
		previous=energy;
		total+=energy;
		low=std::min(low,energy);
		high=std::max(high,energy);
	}
	const double mean=total/(steps+1),variation=mean ? (high-low)/mean : 0;
	printf("Bulb sweep: energy %.3f..%.3f mean %.3f peak %.3f partial %u unmarked %u step %.2f%% span %.2f%%\n",
		low,high,mean,peak,partial,unmarked,100*step,100*variation);
	fflush(stdout);
	assert(low>0 && peak>.2 && peak<1.5 && partial && !unmarked);
	assert(step<.06 && variation<.10);
}

static void reflectedBulb(bool compute)
{
	settings=FxDefaults();
	settings.v[reflOn]=settings.v[reflSamples]=1;
	settings.v[metalRough]=settings.v[reflJitter]=settings.v[reflRelief]=0;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	world={};
	world.deferred=1;
	world.actorCount=1;
	world.actors[0]={{0,0,-1},0,{.6f,.6f,.8f},0};
	world.bulbs[0]={{.03f,0,-1.3f},.1f,{},0xff8000u};
	scene(compute,5);
	// The upright mirror sends the centre ray straight behind the eye.
	auto probe=[](bool lit) {
		const FxPixel p=trace();
		assert(map.projected && p.projection[2]==0 && p.reflection[3]>.2f);
		if(lit) {
			assert(fabs(p.reflection[0]-11.2f)<.2f);
			assert(fabs(p.reflection[1]-2.8f)<.1f);
		} else assert(p.reflection[0]<.001f && p.reflection[1]<.001f);
		assert(p.reflection[2]<.001f);
	};
	probe(false);
	world.actors[0].bulb=1;
	probe(true);
	world.deferred=0;
	probe(false);
	// Only a linked single-glass fixture emits in R1, with a display peak of one.
	world.actors[0].shape=kFxBulbOnly;
	world.actors[0].bulb=0;
	probe(false);
	world.actors[0].bulb=1;
	const FxPixel glass=trace();
	assert(map.projected && glass.projection[2]==0 && glass.projection[3]<0 && glass.reflection[3]>.2f);
	assert(fabs(glass.reflection[0]-1)<.002f && fabs(glass.reflection[1]-.252f)<.002f && glass.reflection[2]==0);
	world.actorCount=2;
	world.actors[1]={{0,0,-.7f},0,{.1f,.1f,.1f},kFxEllipsoid};
	probe(false);
	world.actorCount=1;
	world.actors[1]={};
	world.actors[0].shape=kFxEllipsoid;
	world.deferred=1;
	world.bulbs[0].center[0]=.2f;
	probe(false); // parent hit, spherical child missed
	world.bulbs[0].axis[0]=.8f; // compress the .2 m offset to .072 m
	probe(true);
	world.bulbs[0].axis[0]=0;
	world.bulbs[0].center[0]=.03f;
	// The parent starts at -.2, but the luminous surface starts beyond -1.2.
	world.actorCount=2;
	world.actors[1]={{0,0,-.7f},0,{.1f,.1f,.1f},0};
	probe(false);
	std::swap(world.actors[0],world.actors[1]);
	probe(false);
	std::swap(world.actors[0],world.actors[1]);
	world.actorCount=1;
	world.actors[0].shape=kFxBulbOnly;
	probe(true);
	bulbSweep(false);
	bulbSweep(false,90);
	// At Z=-1.3 the four reflected axes cross X,Y = +/- .04 * (2+3.3).
	// A 10 cm bulb covers exactly one sample, regardless of which sample
	// supplies the representative guide for the reduced pixel.
	camera.sx=camera.sy=.08f;
	auto reduced=[](bool lit) {
		assert(EffectorTrace(camera,world,settings,2,2,map,status,1,1));
		const FxPixel p=sample(0);
		assert(map.projected && map.width==1 && map.height==1);
		assert(p.projection[2]==0 && (p.projection[3]<0)==lit);
		assert(p.reflection[3]>.2f);
		if(lit) {
			// A quarter of a pixel receives the display highlight. The
			// packed value must decode to one quarter of its brightness.
			assert(fabs(std::pow(p.reflection[0],1./2.2)-.75)<.005);
			assert(fabs(std::pow(p.reflection[1],1./2.2)-.4)<.005);
		} else assert(p.reflection[0]<.001f && p.reflection[1]<.001f);
		assert(p.reflection[2]<.001f);
		return p;
	};
	world.bulbs[0].center[0]=0;
	reduced(false);
	FxPixel reference={};
	for(unsigned i=0;i<4;++i) {
		world.bulbs[0].center[0]=i&1 ? .212f : -.212f;
		world.bulbs[0].center[1]=i&2 ? -.212f : .212f;
		const FxPixel corner=reduced(true);
		if(!i) reference=corner;
		for(unsigned c=0;c<4;++c)
			assert(fabs(corner.reflection[c]-reference.reflection[c])<.001f);
	}
	std::vector<FxTri> panels={
		{{-8,-8,2},{0,8,2},{8,-8,2},0xf0f0f005u},
		{{-8,-8,-.7f},{8,-8,-.7f},{0,8,-.7f},0x80808002u}
	};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	reduced(false); // wall blocks the same corner that just emitted
	camera.sx=camera.sy=1;
	world.bulbs[0].center[0]=.03f;
	world.bulbs[0].center[1]=0;
	probe(false);
	bulbSweep(true);
	// The centre ray stops on a narrow bar. Both sides of the reflected
	// pixel still see the bulb, even when its entire group is behind the bar.
	panels={{{-8,-8,2},{0,8,2},{8,-8,2},0xffffff05u},
	        {{-.009f,-1,-.5f},{.009f,-1,-.5f},{.009f,2,-.5f},2u},
	        {{-.009f,-1,-.5f},{.009f,2,-.5f},{-.009f,2,-.5f},2u}};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	auto grouped=world;
	grouped.bulbs[0].center[0]=0;
	grouped.actors[0]={{0,0,-1.3f},1,{.12f,.12f,.12f},1};
	grouped.actors[1]={{3,0,0},0,{.05f,.05f,.05f},0};
	auto glossy=settings;
	glossy.v[metalRough]=.10f;
	glossy.v[reflJitter]=.25f;
	glossy.v[reflSamples]=2;
	auto view=camera;
	view.sx=view.sy=.3f;
	auto centreRed=[&](unsigned actors) {
		grouped.actorCount=actors;
		assert(EffectorTrace(view,grouped,glossy,33,33,map,status));
		const FxPixel p=sample(16*33+16);
		assert(p.reflection[3]>0 && p.projection[3]<0);
		return p.reflection[0];
	};
	const float alone=centreRed(1), expanded=centreRed(2);
	assert(alone>.01f && alone<11 && fabs(alone-expanded)<.001f);
	// On the floor mirror the child is in view. Project its actual chord
	// around Z=3, well away from the enclosing proxy centre at Z=2.7.
	panels={{{-20,-1,-20},{0,-1,20},{20,-1,-20},0x80808005u}};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	camera.sy=2;
	world.actors[0]={{0,.702f,2.7f},1,{.8f,.8f,.8f},1};
	world.bulbs[0]={{0,1.002f,3},.1f,{},0xff8000u};
	assert(EffectorTrace(camera,world,settings,1,2,map,status));
	const FxPixel p=sample(1);
	assert(map.projected && fabs(p.projection[2]-3)<.08f);
	assert(fabs(p.projection[0])<.005f && fabs(p.projection[1]-.167f)<.015f);
	EffectorRaysRelease();
}

static void roughLamp(bool compute)
{
	// A worn metal floor under one lit bulb, then under a fluorescent tube. A random ray of the wide lobe
	// meets such a small emitter in a few pixels only. The picture must be a smooth glow of the same energy.
	settings=FxDefaults();
	settings.v[reflOn]=settings.v[metalStrength]=settings.v[reflJitter]=1;
	settings.v[metalRough]=.45f;
	settings.v[reflRelief]=0;
	const unsigned n=96;
	auto measure=[&](double& mean,double& grain) {
		assert(EffectorTrace(camera,world,settings,n,n,map,status));
		std::vector<double> shown(n*n);
		mean=grain=0;
		for(unsigned i=0;i<n*n;++i) {
			const double v=sample(i).reflection[0];
			mean+=v/(n*n);
			shown[i]=std::pow(std::max(0.,v),1/2.2);
		}
		for(unsigned y=1;y+1<n;++y) for(unsigned x=1;x+1<n;++x) {
			double local=0;
			for(int j=-1;j<=1;++j) for(int i=-1;i<=1;++i) local+=shown[(y+j)*n+x+i]/9;
			const double e=shown[y*n+x]-local;
			grain+=e*e/((n-2)*(n-2));
		}
		grain=std::sqrt(grain);
	};
	for(int covered=0;covered<2;++covered) {
		std::vector<FxTri> tris={{{-30,-.4f,-30},{0,-.4f,60},{30,-.4f,-30},0xf0f0f005u}};
		if(covered) tris.push_back({{-3,-1,3.7f},{0,5,3.7f},{3,-1,3.7f},0x20202001u});
		assert(EffectorBuild(tris,compute,status));
		checkBackend(compute);
		camera={};
		const float l=std::sqrt(.4f*.4f+.89f*.89f);
		camera.right[0]=1;
		camera.up[1]=camera.forward[2]=.89f/l;
		camera.forward[1]=-.4f/l; camera.up[2]=.4f/l;
		camera.sx=camera.sy=.36f;
		for(int tube=0;tube<2;++tube) {
			world={};
			world.deferred=1;
			world.actorCount=1;
			world.actors[0]={{0,1,4},1,{.6f,.6f,.6f},kFxBulbOnly};
			world.bulbs[0]={{0,1,4},tube ? .017f : .1f,{},0xffffffu};
			if(tube) world.bulbs[0].axis[0]=std::sqrt(1-.017f/.555f);
			double mean,grain;
			measure(mean,grain);
			printf("Rough lamp %s%s: mean %.4f grain %.4f\n",tube ? "tube" : "bulb",covered ? " covered" : "",mean,grain);
			if(covered) assert(mean==0);
			else {
				// 64 rays per pixel give .0353 and .0333.
				assert(fabs(mean/(tube ? .0333 : .0353)-1)<.08);
				assert(grain<.03);
			}
		}
	}
	// The inspector has no plane of hit positions. Start without buffers of an earlier trace.
	EffectorRaysRelease();
	std::vector<FxTri> tris={{{-30,-.4f,-30},{0,-.4f,60},{30,-.4f,-30},0xf0f0f005u}};
	assert(EffectorBuild(tris,compute,status));
	settings.v[rayDebug]=2;
	double mean,grain,shown=0;
	measure(mean,grain);
	for(unsigned i=0;i<n*n;++i) {
		const FxPixel p=sample(i);
		const float want=std::sqrt(std::min(1.f,p.reflection[0]*p.reflection[3]));
		assert(fabs(p.light[0]-want)<.01);
		shown+=p.light[0]/(n*n);
	}
	printf("Rough lamp inspected: %.4f\n",shown);
	assert(shown>.01);
	EffectorRaysRelease();
}

static void grounded(bool compute)
{
	settings = FxDefaults();
	settings.v[giOn]=1;
	settings.v[giQuality]=3;
	world = {};
	camera = {};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	// Unobstructed ground and an exceptionally bright sky cannot produce
	// positive diffuse irradiance from a missed secondary ray.
	std::vector<FxTri> floor = {{{-10,-2,-10},{0,-2,10},{10,-2,-10},0x80808000u}};
	camera.forward[2]=0; camera.forward[1]=-1;
	camera.up[1]=0; camera.up[2]=1;
	world.sky[0]=world.sky[1]=world.sky[2]=5;
	settings.v[giSky]=1;
	assert(EffectorBuild(floor,compute,status));
	checkBackend(compute);
	FxPixel open=trace();
	assert(open.light[0]<.0001 && open.light[1]<.0001 && open.light[2]<.0001 && open.light[3]>.999);
	assert(fabs(open.guide[2]+1)<.002);
	// Even a user-selected high strength cannot turn the dry rough earth
	// below the camera into a mirror. Wet asphalt retains a stronger lobe.
	settings.v[reflOn]=1;
	settings.v[groundStrength]=1;
	assert(trace().reflection[3]<.01);
	settings.v[reflOn]=0;
	world = {};
	camera.forward[2]=1; camera.forward[1]=0;
	camera.up[1]=1; camera.up[2]=0;
	settings.v[giSky]=0;
	world.ambient[0]=world.ambient[1]=world.ambient[2]=1;
	const unsigned receiver[]={0xf0f0f002u,0x01010102u};
	float nearBounce=0, nearAO=1, farBounce=0;
	for(unsigned i=0;i<3;++i) {
		float wall=i==2 ? -14.f : 1.f;
		camera.origin[2]=i==2 ? 0.f : 1.5f;
		std::vector<FxTri> panels={
			{{-8,-8,2},{0,8,2},{8,-8,2},receiver[i==1]},
			{{-40,-40,wall},{40,-40,wall},{0,40,wall},0xf0101002u}
		};
		assert(EffectorBuild(panels,compute,status));
		checkBackend(compute);
		FxPixel px=trace();
		if(i==0) { nearBounce=px.light[0]; nearAO=px.light[3]; }
		if(i==1) {
			assert(fabs(px.light[0]-nearBounce)<.001); // irradiance has no receiver albedo
			settings.v[giAO]=0;
			assert(trace().light[3]>.999);
			settings.v[giAO]=FxInfo(giAO).initial;
		}
		if(i==2) {
			farBounce=px.light[0];
			assert(px.light[3]>.999);
			settings.v[giExtend]=1;
			assert(trace().light[0]>farBounce+.005);
			settings.v[giExtend]=0;
		}
	}
	printf("Grounded GI: near %.5f, far %.5f, contact AO %.5f\n",nearBounce,farBounce,nearAO);
	assert(nearBounce>.05 && farBounce<nearBounce*.1 && nearAO<.7);
	EffectorRaysRelease();
}

static void lampFixture(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=settings.v[reflOn]=1;
	settings.v[metalRough]=settings.v[giFilter]=0;
	settings.v[reflSamples]=1;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	world={};
	world.deferred=1;
	world.lightCount=1;
	// Keep the fixture and blockers beyond the 10.2 m diffuse reach and
	// off the mirror axis. Only shadow rays to the lamp can hit them.
	world.lights[0]={{12,0,0},40,{2,0,0},-1,{},0};
	std::vector<FxTri> panels={
		{{-8,-8,2},{0,8,2},{8,-8,2},0xf0f0f005u},
		{{-80,-80,-2},{80,-80,-2},{0,80,-2},0xf0f0f002u}
	};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	const FxPixel lit=trace();
	assert(lit.light[0]>.001 && lit.reflection[0]>.01 && lit.reflection[3]>.1);
	world.actorCount=1;
	world.actors[0]={{12,0,0},0,{.3f,.3f,.3f},0};
	const FxPixel fixture=trace();
	assert(fixture.light[0]==lit.light[0] && fixture.reflection[0]==lit.reflection[0]);
	assert(fixture.light[1]==0 && fixture.reflection[1]==0);
	world.actorCount=2;
	world.actors[1]={{11,0,0},0,{.1f,20,20},0};
	const FxPixel blocked=trace();
	assert(blocked.light[0]==0 && blocked.reflection[0]==0);
	// Deliberately unsorted. A large light volume and an off-axis blocker
	// in the last slots must survive both levels of conservative culling.
	world.lightCount=64;
	world.lights[63]=world.lights[0];
	for(unsigned i=0;i<63;++i)
		world.lights[i]={{100.f+i,0,0},1,{0,1,1},-1,{},0};
	for(unsigned i=1;i<kFxMaxActors-1;++i)
		world.actors[i]={{-80.f+i,40,0},0,{.5f,.5f,.5f},0};
	world.actorCount=kFxMaxActors-1;
	const FxPixel last=trace();
	assert(last.light[0]==lit.light[0] && last.reflection[0]==lit.reflection[0]);
	const unsigned revision=map.revision;
	trace();
	assert(map.revision==revision);
	world.actorCount=kFxMaxActors;
	world.actors[kFxMaxActors-1]={{11,4,0},0,{.001f,12,12},0};
	const FxPixel thin=trace();
	assert(thin.light[0]==0 && thin.reflection[0]==0);
	world.actorCount=1;
	panels.push_back({{11,-40,-40},{11,40,-40},{11,0,40},0xf0f0f002u});
	assert(EffectorBuild(panels,compute,status));
	const FxPixel wall=trace();
	assert(wall.light[0]==0 && wall.reflection[0]==0);
	EffectorRaysRelease();
}

static void cosineCoverage(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=settings.v[giFilter]=1;
	settings.v[giAO]=0;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=1;
	camera.sx=camera.sy=.004f;
	world={};
	world.deferred=1;
	world.lightCount=1;
	world.lights[0]={{0,0,0},20,{1,1,1},-1,{},0};
	// A black receiver excludes further bounce. The white square behind
	// the eye lies entirely within sin(theta)<.12 for the centred view.
	std::vector<FxTri> panels={
		{{-4,-4,1},{0,4,1},{4,-4,1},2u},
		{{-.16f,-.16f,-1},{.16f,-.16f,-1},{.16f,.16f,-1},0xffffff02u},
		{{-.16f,-.16f,-1},{.16f,.16f,-1},{-.16f,.16f,-1},0xffffff02u}
	};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	// Parallel patches subtend cosine-weighted area A*d^2/(pi*r^4).
	// Include radial falloff and allow for finite area and sparse sampling.
	const float d2=1.98f*1.98f; // 2 cm receiver bias
	const unsigned w=192,h=128;
	for(float x:{0.f,.5f}) {
		camera.origin[0]=x;
		const float r2=d2+x*x;
		const double expected=.78*.32*.32*d2/(3.141593*r2*r2*(1+r2/36));
		for(float quality:{1.f,2.f,3.f,4.f}) {
			settings.v[giQuality]=quality;
			assert(EffectorTrace(camera,world,settings,w,h,map,status));
			double sum=0;
			for(unsigned i=0;i<w*h;++i) sum+=sample(i).light[0];
			const double ratio=sum/(w*h*expected);
			printf("Cosine coverage X %.1f GI %.0f: %.3f of expected\n",x,quality,ratio);
			assert(ratio>.65 && ratio<1.35);
		}
	}
	EffectorRaysRelease();
}

static void twoBounce(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=1;
	settings.v[giFilter]=settings.v[giAO]=0;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	world={};
	world.deferred=1;
	world.lightCount=1;
	// The spot points only at the white receiver. Its first diffuse ray
	// can only see the unlit paint behind the eye. A second must return
	// to the white panel to find any light.
	world.lights[0]={{0,0,0},12,{1,1,1},.2f,{0,0,1},0};
	auto mean=[&](unsigned paint,unsigned channel) {
		std::vector<FxTri> panels={
			{{-32,-32,1},{0,32,1},{32,-32,1},0xffffff02u},
			{{-32,-32,-1},{32,-32,-1},{0,32,-1},paint}
		};
		assert(EffectorBuild(panels,compute,status));
		checkBackend(compute);
		assert(EffectorTrace(camera,world,settings,64,48,map,status));
		double sum=0;
		for(unsigned i=0;i<64*48;++i) {
			const FxPixel p=sample(i);
			assert(fabs(p.guide[3]-1)<.001 && p.light[1-channel]==0 && p.light[2]==0);
			sum+=p.light[channel];
		}
		return sum/(64*48);
	};
	const double red=mean(0xff000002u,0), green=mean(0x00ff0002u,1);
	printf("Two diffuse bounces: red %.5f, green %.5f\n",red,green);
	assert(red>.01 && green>.01);
	// Keep the green panels. A narrower spot makes genuine second hits
	// sparse enough to be mistaken for outliers by the spatial filter.
	auto spotMean=[](float quality,float filter,float tilt=0.f) {
		auto spot=world;
		spot.lights[0].cosCone=tilt ? .85f : .7f;
		spot.lights[0].direction[0]=tilt;
		spot.lights[0].direction[2]=sqrtf(1-tilt*tilt);
		const unsigned w=tilt ? 96 : 160, h=tilt ? 72 : 120;
		auto rays=settings;
		rays.v[giQuality]=quality;
		rays.v[giFilter]=filter;
		assert(EffectorTrace(camera,spot,rays,w,h,map,status));
		double sum=0;
		for(unsigned i=0;i<w*h;++i) {
			const FxPixel p=sample(i);
			assert(p.light[0]==0 && p.light[2]==0);
			sum+=p.light[1];
		}
		return sum/(w*h);
	};
	const double reference=spotMean(4,0);
	assert(reference>0);
	for(float quality:{1.f,2.f,3.f,4.f}) {
		const double ratio=spotMean(quality,1)/reference;
		printf("Filtered spot GI %.0f: ratio %.4f to unfiltered Ultra %.6f\n",quality,ratio,reference);
		assert(ratio>.75 && ratio<1.25);
	}
	// Mirroring the narrow spot across the panel should preserve indirect energy.
	for(float quality:{1.f,2.f}) {
		const double left=spotMean(quality,1,-.52f), right=spotMean(quality,1,.52f);
		printf("Mirrored spot GI %.0f: left %.6f, right %.6f\n",quality,left,right);
		assert(left>0 && right>0 && fabs(left-right)<.25*(left+right)*.5);
	}
	world.lightCount=0;
	assert(mean(0xff000002u,0)==0);
	EffectorRaysRelease();
}

static void pairedOcclusion(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=1;
	settings.v[giQuality]=2;
	settings.v[giBias]=.1f;
	world={};
	camera={};
	// The eye looks through the back of the disc, from beyond the near plane.
	camera.origin[1]=.4f; camera.origin[2]=-.3f;
	camera.right[0]=1;
	camera.forward[1]=-.8f; camera.forward[2]=.6f;
	camera.up[1]=.6f; camera.up[2]=.8f;
	camera.sx=camera.sy=.0005f;
	// At the floor centre this disc subtends 45 degrees. Exactly one
	// Medium ray falls inside it, within the full-strength 12 cm AO range.
	std::vector<FxTri> panels={{{-1,0,-1},{0,0,1},{1,0,-1},2u}};
	for(int i=0;i<16;++i) {
		const float a=i*.39269908f,b=((i+1)%16)*.39269908f;
		panels.push_back({{0,.08f,0},{.08f*cosf(a),.08f,.08f*sinf(a)},
			{.08f*cosf(b),.08f,.08f*sinf(b)},2u});
	}
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	for(float filter:{0.f,1.f}) for(float bounce:{0.f,3.f}) for(float ao:{3.f,5.f,10.f}) {
		settings.v[giFilter]=filter;
		settings.v[giBounce]=bounce;
		settings.v[giAO]=ao;
		assert(EffectorTrace(camera,world,settings,64,64,map,status));
		double visibility=0;
		for(unsigned i=0;i<64*64;++i) visibility+=sample(i).light[3];
		visibility/=64*64;
		assert(ao==3 ? fabs(visibility-.4)<.05 : visibility<.10);
	}
	EffectorRaysRelease();
}

static void blockedSunSky(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=settings.v[giFilter]=settings.v[giSky]=1;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	world={};
	world.sky[0]=world.sky[1]=world.sky[2]=1;
	world.sunDir[0]=.48f; world.sunDir[1]=.36f; world.sunDir[2]=.8f;
	// The black receiver shadows the entire white wall behind the eye.
	// Sun rays shift only (+2.4,+1.8) across the gap. Zenith is clear.
	std::vector<FxTri> panels={
		{{-64,-64,2},{0,64,2},{64,-64,2},2u},
		{{-16,-16,-2},{16,-16,-2},{0,16,-2},0xffffff02u}
	};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	auto mean=[](float sun) {
		world.sunColor[0]=world.sunColor[1]=world.sunColor[2]=sun;
		assert(EffectorTrace(camera,world,settings,128,72,map,status));
		double sum=0;
		for(unsigned i=0;i<128*72;++i) sum+=sample(i).light[0];
		return sum/(128*72);
	};
	for(float quality:{1.f,2.f,3.f,4.f}) {
		settings.v[giQuality]=quality;
		const double sky=mean(0), blocked=mean(32);
		printf("Filtered GI %.0f: sky %.6f, blocked sun %.6f\n",quality,sky,blocked);
		assert(sky>.001 && fabs(blocked-sky)<.15*sky);
	}
	EffectorRaysRelease();
}

static void sideDaylight(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=settings.v[giFilter]=settings.v[giSky]=1;
	settings.v[giQuality]=3;
	world={};
	world.deferred=1;
	world.sky[0]=1;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=1;
	camera.origin[1]=-1.25f;
	camera.sx=.5f;
	camera.sy=.25f;
	// Frame the lower part of the +Z wall. Only the floor scatters light,
	// and the matching roof blocks every vertical probe on that floor.
	auto mean=[&](bool sealed,unsigned floor) {
		std::vector<FxTri> panels;
		for(int axis=0;axis<3;++axis) for(int side:{-1,1}) {
			if(!sealed && (axis==0 || (axis==2 && side<0))) continue;
			for(int half:{-1,1}) {
				FxTri t={};
				t.material=axis==1 && side<0 ? floor : 2u;
				t.a[axis]=t.b[axis]=t.c[axis]=2.f*side;
				const int u=(axis+1)%3,v=(axis+2)%3;
				t.a[u]=t.a[v]=-2;
				t.b[u]=t.b[v]=2;
				t.c[u]=2.f*half;
				t.c[v]=-2.f*half;
				turnTo(t,0,0,0);
				panels.push_back(t);
			}
		}
		assert(EffectorBuild(panels,compute,status));
		checkBackend(compute);
		assert(EffectorTrace(camera,world,settings,64,48,map,status));
		double sum=0;
		for(unsigned i=0;i<64*48;++i) {
			const FxPixel p=sample(i);
			// Rounding the computed distance to FP16 can land one step below 2 m.
			assert(fabs(p.guide[2]+3)<.002f && fabs(p.guide[3]-2)<.002f);
			sum+=p.light[0];
		}
		return sum/(64*48);
	};
	assert(mean(false,2u)==0); // Open-sky misses alone cannot light the wall.
	assert(mean(true,0xffffff02u)<.00001);
	assert(mean(false,0xffffff02u)>.001);
	EffectorRaysRelease();
}

// A free camera can stand behind a wall that the game draws only from its other side.
static void behindWall(bool compute)
{
	plainView(.4f,.4f);
	settings.v[reflOn]=1;
	std::vector<FxTri> tris;
	closedRoom(tris,{-3,-2,-1},{3,2,5},0xb0b0b002u);
	panel(tris,2,.3f,-3,3,-2,2,0,0,5,0xb0b0b002u);
	// The front of the same wall. The game clips it at its near plane of 20 cm.
	panel(tris,2,.15f,-3,3,-2,2,0,0,0,0xb0b0b002u);
	world.lightCount=1;
	world.lights[0]={{0,1,3},8,{2,2,2},-1,{},0};
	assert(EffectorBuild(tris,compute,status));
	checkBackend(compute);
	assert(EffectorTrace(camera,world,settings,64,36,map,status));
	const FxPixel p=sample(18*64+32);
	printf("Behind a wall: depth %.3f, light %.4f\n",p.guide[3],p.light[0]);
	assert(fabs(p.guide[3]-5)<.01 && p.light[0]>.001);
	EffectorRaysRelease();
}

static void enclosedRoom(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=1;
	settings.v[giFilter]=0;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	world={};
	world.deferred=1;
	std::vector<FxTri> room;
	for(int axis=0;axis<3;++axis) for(int side:{-1,1}) for(int half:{-1,1}) {
		FxTri t={};
		t.material=axis==1 && side<0 ? 0x80808005u : 0x80808002u;
		t.a[axis]=t.b[axis]=t.c[axis]=2.f*side;
		int u=(axis+1)%3, v=(axis+2)%3;
		t.a[u]=t.a[v]=-2;
		t.b[u]=t.b[v]=2;
		t.c[u]=2.f*half;
		t.c[v]=-2.f*half;
		turnTo(t,0,0,0);
		room.push_back(t);
	}
	auto build=[&]() {
		assert(EffectorBuild(room,compute,status));
		checkBackend(compute);
	};
	auto bounce=[]() {
		assert(EffectorTrace(camera,world,settings,128,72,map,status));
		double sum=0;
		for(unsigned i=0;i<128*72;++i) {
			const FxPixel p=sample(i);
			assert(p.guide[3]>0 && p.light[0]>=0);
			sum+=p.light[0];
		}
		return sum/(128*72);
	};
	build();
	world.ambient[0]=.01f;
	assert(bounce()==0);
	world.sunDir[1]=world.sunColor[0]=world.sky[0]=1;
	assert(bounce()==0);
	world.sunColor[0]=world.sky[0]=world.ambient[0]=0;
	world.lightCount=1;
	world.lights[0]={{0,0,-3},10,{1,1,1},-1,{},0};
	assert(bounce()==0); // Immediately outside the back wall.
	world.lights[0].pos[2]=0;
	assert(bounce()>.04);
	world.lights[0].indirectOnly=1;
	assert(bounce()==0);
	world.lightCount=0;
	// Raise the roof beyond the bounce range, then open it to daylight.
	for(auto& t:room) for(auto v:{t.a,t.b,t.c}) if(v[1]>0) v[1]=6;
	build();
	settings.v[rayRange]=5;
	world.sky[0]=1;
	assert(bounce()==0);
	// A specular ray from the metal floor also ends short of this roof.
	camera.forward[2]=camera.up[1]=0;
	camera.forward[1]=-1;
	camera.up[2]=1;
	settings.v[giSpecQuality]=1;
	const FxPixel closed=trace();
	assert(closed.reflection[3]>.01 && closed.reflection[0]==0);
	auto floorMirror=[&](bool open) {
		// A wide view sees the reflected sky direction above the horizon.
		// Move the far wall beyond the roof intersection for this probe.
		auto hall=room;
		for(auto& t:hall) for(auto v:{t.a,t.b,t.c}) if(v[2]>0) v[2]=12;
		assert(EffectorBuild(hall,compute,status));
		auto view=camera;
		view.forward[1]=view.up[2]=0;
		view.forward[2]=view.up[1]=1;
		view.sy=2;
		auto mirror=settings;
		mirror.v[reflOn]=mirror.v[reflSamples]=1;
		mirror.v[metalRough]=0;
		assert(EffectorTrace(view,world,mirror,1,4,map,status));
		const FxPixel p=sample(3);
		assert(map.projected && p.reflection[3]>.1);
		assert(open ? p.reflection[0]>.01 && p.projection[2]<0 :
			p.reflection[0]==0 && p.projection[2]==0 && p.projection[0]==0 && p.projection[1]==0);
		assert(EffectorTrace(camera,world,mirror,1,1,map,status));
		const FxPixel top=sample(0);
		const float direction=open ? .5f : 0;
		assert(top.projection[2]==(open ? -2 : 0) && top.projection[0]==direction && top.projection[1]==direction);
	};
	floorMirror(false);
	room.erase(std::remove_if(room.begin(),room.end(),[](const FxTri& t) {
		return t.a[1]==6 && t.b[1]==6 && t.c[1]==6;
	}),room.end());
	floorMirror(true);
	build();
	assert(trace().reflection[0]>.01);
	settings.v[giSpecQuality]=0;
	camera.forward[1]=camera.up[2]=0;
	camera.forward[2]=camera.up[1]=1;
	assert(bounce()>.001);
	world.sky[0]=0;
	world.ambient[0]=1;
	assert(bounce()>.001);
	settings.v[giAmbient]=0;
	assert(bounce()==0);
	EffectorRaysRelease();
}

// The sub-frames of a film frame must not repeat the same noise. Index 0 is the pattern of a preview.
static void subframePattern(bool compute)
{
	plainView(1,1);
	world.lightCount=1;
	world.lights[0]={{0,0,0},10,{1,1,1},-1,{},0};
	std::vector<FxTri> tris;
	closedRoom(tris,{-2,-2,-2},{2,2,2},0x80808002u);
	assert(EffectorBuild(tris,compute,status));
	checkBackend(compute);
	const unsigned w=128,h=72,plane=w*h*sizeof(FxTexel);
	auto planes=[&](int subframe) {
		if(subframe<0) assert(EffectorTrace(camera,world,settings,w,h,map,status));
		else assert(EffectorTrace(camera,world,settings,w,h,map,status,0,0,{},unsigned(subframe)));
		assert(!map.projected);
		return std::vector<FxTexel>(map.pixels,map.pixels+3*w*h);
	};
	const std::vector<FxTexel> preview=planes(-1),first=planes(0);
	assert(!memcmp(preview.data(),first.data(),3*plane));
	const unsigned revision=map.revision;
	const std::vector<FxTexel> second=planes(1);
	assert(map.revision!=revision && memcmp(first.data()+w*h,second.data()+w*h,plane));
	const unsigned moved=map.revision;
	const std::vector<FxTexel> again=planes(1);
	assert(map.revision==moved && !memcmp(second.data(),again.data(),3*plane));
	std::vector<double> single(w*h),mean(w*h),reference(w*h);
	auto add=[&](unsigned from,unsigned count,std::vector<double>& sum) {
		for(unsigned k=from;k<from+count;++k) {
			const std::vector<FxTexel> now=planes(int(k));
			assert(!memcmp(first.data(),now.data(),plane));
			for(unsigned i=0;i<w*h;++i) sum[i]+=sample(i).light[0]/count;
		}
	};
	add(0,1,single);
	add(0,16,mean);
	add(100,64,reference);
	double one=0,sixteen=0,light=0;
	for(unsigned i=0;i<w*h;++i) {
		one+=(single[i]-reference[i])*(single[i]-reference[i]);
		sixteen+=(mean[i]-reference[i])*(mean[i]-reference[i]);
		light+=reference[i];
	}
	const double ratio=std::sqrt(sixteen/one);
	printf("Sub-frames: error %.2f%% for one, %.3f of it for the mean of 16\n",100*std::sqrt(one*w*h)/light,ratio);
	assert(one>0 && ratio<.45);
	EffectorRaysRelease();
}

// Positive normal half-floats only. The test image uses integral packed
// colour/normal channels and view depths from 1 to 2 metres.
static unsigned short positiveHalf(float v)
{
	if (!v) return 0;
	unsigned bits;
	memcpy(&bits,&v,sizeof(bits));
	return static_cast<unsigned short>((bits-0x38000000u+0x1000u)>>13);
}

static void visibleBounce(bool compute)
{
	// A white panel at Z=2 and a wall on its right at X=1. The camera
	// sees the right wall only in the rightmost quarter of the picture.
	std::vector<FxTri> walls={
		{{-8,-8,2},{0,8,2},{8,-8,2},0xffffff02u},
		{{1,-8,-8},{1,8,0},{1,-8,8},0xffffff02u}
	};
	world={};
	world.deferred=1;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	settings=FxDefaults();
	settings.v[giOn]=1;
	settings.v[giQuality]=3;
	assert(EffectorBuild(walls,compute,status));
	checkBackend(compute);
	const unsigned w=128,h=72;
	std::vector<FxTexel> source(w*h);
	auto paint=[&](unsigned red,float depthScale,bool backface) {
		for(unsigned i=0;i<w*h;++i) {
			float x=camera.sx*(2*((i%w)+.5f)/w-1);
			if (x<=.5f) { source[i]={}; continue; }
			source[i]={{positiveHalf(float(red*8+(backface?7:0))),positiveHalf(4),
				positiveHalf(4),positiveHalf(depthScale/x)}};
		}
	};
	auto measure=[&]() {
		assert(EffectorTrace(camera,world,settings,w,h,map,status,w,h,{source.data(),w,h}));
		double sum=0;
		for(unsigned i=0;i<w*h;++i) {
			FxPixel p=sample(i);
			assert(p.light[1]==0 && p.light[2]==0);
			sum+=p.light[0];
		}
		return sum/(w*h);
	};
	paint(128,1,false);
	const double red=measure();
	assert(red>.0001);
	const unsigned revision=map.revision;
	assert(measure()==red && map.revision==revision);
	paint(0,1,false);
	assert(measure()==0 && map.revision!=revision);
	paint(128,.5f,false); // Occluded by a nearer surface.
	assert(measure()==0);
	paint(128,1,true); // Matching depth, opposite side of wall.
	assert(measure()==0);
	paint(128,1,false);
	settings.v[giSRGB]=0;
	assert(measure()>red*1.9);
	assert(EffectorTrace(camera,world,settings,w,h,map,status));
	for(unsigned i=0;i<w*h;++i) assert(sample(i).light[0]==0);
	assert(!EffectorTrace(camera,world,settings,w,h,map,status,w,h,{source.data(),kFxSceneWidth+1,h}));
	printf("Visible diffuse hit: red %.6f, rejected occlusion and back face\n",red);

	// Narrow the view without changing the centre ray or its world hits.
	// The right wall is red in the picture and lit green by an off-camera
	// lamp in the world. The border must blend the two, never sum them.
	world.lightCount=1;
	world.lights[0]={{0,0,-1},10,{0,1,0},-1,{},0};
	settings.v[giQuality]=2;
	auto centre=[&](float sx) {
		camera.sx=sx;
		paint(128,1,false);
		assert(EffectorTrace(camera,world,settings,1,1,map,status,1,1,{source.data(),w,h}));
		return sample(0);
	};
	const FxPixel visible=centre(.8f), edge=centre(.65f), hidden=centre(.55f);
	assert(visible.light[0]>.01 && visible.light[1]==0);
	assert(hidden.light[0]==0 && hidden.light[1]>.01);
	const float a=edge.light[0]/visible.light[0], b=edge.light[1]/hidden.light[1];
	assert(a>.1 && b>.1 && fabs(a+b-1)<.005);
	printf("Diffuse screen edge: %.3f visible, %.3f world\n",a,b);
	EffectorRaysRelease();
}

static void foregroundReceiver(bool compute)
{
	settings=FxDefaults();
	settings.v[giOn]=settings.v[reflOn]=1;
	settings.v[giQuality]=4;
	settings.v[metalRough]=settings.v[giFilter]=0;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=camera.sx=camera.sy=1;
	world={};
	world.deferred=1;
	world.lightCount=1;
	world.lights[0]={{0,0,0},12,{1,0,0},-1,{},0};
	world.actors[0]={{0,0,1.5f},0,{.4f,.6f,.3f},0};
	// A red-lit wall behind the camera feeds the black foreground pixel.
	// Its packed normal (5,4,0) decodes to normalize(3,1,-7).
	const FxTri wall={{-32,-32,-1},{32,-32,-1},{0,32,-1},0xffffff02u};
	std::vector<FxTri> panels={wall,{{-8,-8,3},{0,8,3},{8,-8,3},0xffffff05u}};
	FxTexel source={{positiveHalf(5),positiveHalf(4),0,positiveHalf(1.5f)}};
	auto captured=[&]() {
		assert(EffectorTrace(camera,world,settings,1,1,map,status,1,1,{&source,1,1}));
		return sample(0);
	};
	auto checkStatic=[](const FxPixel& p) {
		assert(fabs(p.guide[3]-3)<.003f && fabs(p.guide[2]+6)<.004f && p.reflection[3]>.1f);
	};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	checkStatic(captured()); // Capture alone cannot replace the mirror.
	world.actorCount=1;
	checkStatic(trace()); // Nor can a proxy alone.
	// A few mm of relief at the edge of a prop can put the captured
	// point just outside its bounds. A real separation still rejects it.
	world.actors[0].center[2]=1.803f;
	assert(fabs(captured().guide[3]-1.5f)<.002f);
	world.actors[0].center[2]=1.83f;
	checkStatic(captured());
	world.actors[0].center[2]=1.5f;
	for(int sky=0;sky<2;++sky) {
		if(sky) {
			panels={wall};
			assert(EffectorBuild(panels,compute,status));
			assert(trace().guide[3]==0);
		}
		const FxPixel p=captured();
		const float scale=9.f/sqrtf(59.f);
		assert(fabs(p.guide[3]-1.5f)<.002f && fabs(p.guide[0]-3*scale)<.01f);
		assert(fabs(p.guide[1]-scale)<.01f && fabs(p.guide[2]+7*scale)<.01f);
		assert(p.light[0]>.001f && p.light[1]==0 && p.light[2]==0 && p.reflection[3]==0);
	}
	EffectorRaysRelease();
}

static void roughForegroundReceiver(bool compute)
{
	// An independent rectangular prop in front of a static wall. The
	// captured R2 shading normals include both wood grain and grazing bumps,
	// while its actual front face is planar. GI should follow the face.
	settings=FxDefaults();
	settings.v[giOn]=settings.v[giFilter]=1;
	settings.v[giQuality]=3;
	settings.v[giBlend]=12;
	settings.v[giAmbient]=1;
	settings.v[giRadius]=12;
	camera={};
	camera.right[0]=camera.up[1]=camera.forward[2]=1;
	// Crop a normal 480x270 capture to a small test image while retaining
	// its actual angular spacing and sensitivity to millimetres of relief.
	const unsigned sw=32,sh=24;
	camera.sx=(8.f/9)*sw/480; camera.sy=.5f*sh/270;
	world={};
	world.deferred=1;
	world.ambient[0]=1;
	world.actorCount=1;
	world.actors[0]={{0,0,1.8f},0,{.8f,.8f,.5f},0};
	std::vector<FxTri> panels={
		{{-64,-64,-.5f},{64,-64,-.5f},{0,64,-.5f},0xffffff02u},
		{{-8,-8,3},{0,8,3},{8,-8,3},0xffffff05u}
	};
	assert(EffectorBuild(panels,compute,status));
	checkBackend(compute);
	std::vector<FxTexel> source(sw*sh);
	const unsigned bumps[][3]={{2,3,0},{5,4,0},{3,5,0},{4,2,0},{7,7,3},{0,7,4}};
	for(unsigned scale:{1u,2u}) {
		const unsigned w=sw*scale,h=sh*scale;
		double smoothMean=0;
		for(unsigned rough:{0u,1u}) {
			for(unsigned y=0;y<sh;++y) for(unsigned x=0;x<sw;++x) {
				const bool front=x>=sw/4 && x<3*sw/4 && y>=sh/4 && y<3*sh/4;
				const unsigned* n=bumps[(x+3*y)%6];
				const bool relief=front && rough;
				// Simulate residual bump-depth error after capture correction.
				const float depth=front ? 1.5f+(relief ? .003f*(int((2*x+3*y)%7)-3) : 0) : 3.f;
				source[y*sw+x]={{positiveHalf(float(relief?n[0]:4)),positiveHalf(float(relief?n[1]:4)),
					positiveHalf(float(relief?n[2]:0)),positiveHalf(depth)}};
			}
			assert(EffectorTrace(camera,world,settings,w,h,map,status,w,h,{source.data(),sw,sh}));
			unsigned count=0,covered=0,lit=0;
			double energy=0,variation=0;
			float worstNormal=1;
			for(unsigned y=h/4+2*scale;y<3*h/4-2*scale;++y) {
				for(unsigned x=w/4+2*scale;x<3*w/4-2*scale;++x) {
					const FxPixel p=sample(y*w+x);
					const float len=sqrtf(p.guide[0]*p.guide[0]+p.guide[1]*p.guide[1]+p.guide[2]*p.guide[2]);
					++count;
					if(fabs(p.guide[3]-1.5f)<.035f && fabs(len-9)<.02f) ++covered;
					worstNormal=std::min(worstNormal,-p.guide[2]/std::max(.01f,len));
					if(p.light[0]>.0001f) ++lit;
					energy+=p.light[0];
					if(x>w/4+2*scale) variation+=fabs(p.light[0]-sample(y*w+x-1).light[0]);
				}
			}
			const FxPixel background=sample((h/2)*w+w/4-1);
			assert(fabs(background.guide[3]-3)<.01f && fabs(background.guide[2]+6)<.02f);
			printf("Rough foreground (%ux capture, bump %u): coverage %u/%u, lit %u, normal %.3f, GI %.6f, variation %.4f\n",
				scale,rough,covered,count,lit,worstNormal,energy/count,variation/std::max(.0001,energy));
			assert(covered==count && lit==count && worstNormal>.8f);
			assert(variation<energy*.06);
			if(!rough) smoothMean=energy/count;
			else assert(fabs(energy/count-smoothMean)<smoothMean*.25);
		}
	}
	// A narrow strip stands 8 cm proud of the boards. Both outer depth
	// samples miss the strip, but its own face is still flat.
	for(unsigned y=0;y<sh;++y) for(unsigned x=0;x<sw;++x) {
		const bool strip=x==sw/2-1 || x==sw/2;
		source[y*sw+x]={{positiveHalf(4),positiveHalf(4),positiveHalf(0),positiveHalf(strip ? 1.5f : 1.58f)}};
	}
	assert(EffectorTrace(camera,world,settings,sw,sh,map,status,sw,sh,{source.data(),sw,sh}));
	for(unsigned x=sw/2-1;x<=sw/2;++x) {
		const FxPixel p=sample(sh/2*sw+x);
		assert(p.guide[2]<-8.9f && fabs(p.guide[3]-1.5f)<.002f);
	}
	// A crate lid 12 cm below the eye. Depth changes rapidly with the
	// view angle even though the entire top is one unbroken plane.
	camera.sx=.128f; camera.sy=.096f;
	world.actors[0]={{0,-.17f,1.9f},0,{.5f,.08f,.95f},0};
	const unsigned cols=64,rows=48;
	source.resize(cols*rows);
	for(unsigned y=0;y<rows;++y) for(unsigned x=0;x<cols;++x) {
		const float down=((y+.5f)*2/rows-1)*camera.sy;
		const float z=down>.045f ? .12f/down : 3.f;
		source[y*cols+x]={{positiveHalf(4),positiveHalf(7),positiveHalf(x%2 ? 3.f : 5.f),positiveHalf(z)}};
	}
	const unsigned w=cols*2,h=rows*2;
	assert(EffectorTrace(camera,world,settings,w,h,map,status,w,h,{source.data(),cols,rows}));
	for(unsigned y=76;y<86;++y) for(unsigned x=w/4;x<3*w/4;++x) {
		const FxPixel p=sample(y*w+x);
		const float down=((y+.5f)*2/h-1)*camera.sy;
		assert(p.guide[1]>8.9f && fabs(p.guide[3]*down-.12f)<.002f);
	}
	EffectorRaysRelease();
}

int main(int argc, char** argv)
{
	// Print the failed check without a dialog that waits for a click.
	_set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
	setvbuf(stdout,NULL,_IONBF,0);
	bool requireDXR=false;
	for (int i=1;i<argc;++i) {
		if (!strcmp(argv[i],"--require-dxr")) requireDXR=true;
		else if (!strcmp(argv[i],"--4k")) test4K=true;
		else return 2;
	}
#ifdef SRM_TEST_X87_24
	unsigned int rounding;
	_controlfp_s(&rounding,_PC_24,_MCW_PC);
#endif
	orders();
	grids();
	const FxPixel automatic=suite(false), fallback=suite(true);
	giSpecularLighting(false);
	giSpecularLighting(true);
	terrainMirror(false);
	terrainMirror(true);
	lightEdges(false);
	lightEdges(true);
	materialSeam(false);
	materialSeam(true);
	occlusionQuality(false);
	occlusionQuality(true);
	sparseLight(false);
	sparseLight(true);
	bounceScale(false);
	bounceScale(true);
	lampFixture(false);
	lampFixture(true);
	twoBounce(false);
	twoBounce(true);
	cosineCoverage(false);
	cosineCoverage(true);
	blockedSunSky(false);
	blockedSunSky(true);
	pairedOcclusion(false);
	pairedOcclusion(true);
	sideDaylight(false);
	sideDaylight(true);
	behindWall(false);
	behindWall(true);
	enclosedRoom(false);
	enclosedRoom(true);
	subframePattern(false);
	subframePattern(true);
	visibleBounce(false);
	visibleBounce(true);
	foregroundReceiver(false);
	foregroundReceiver(true);
	roughForegroundReceiver(false);
	roughForegroundReceiver(true);
	grounded(false);
	grounded(true);
	cutouts(false);
	cutouts(true);
	roadBlend(false);
	roadBlend(true);
	reflect(false);
	reflect(true);
	reflectionAngles(false);
	reflectionAngles(true);
	wetProjection(false);
	wetProjection(true);
	fractionalFog(false);
	fractionalFog(true);
	reflectedProxy(false);
	reflectedProxy(true);
	posedShadow(false);
	posedShadow(true);
	solidProps(false);
	solidProps(true);
	waterRelief(false);
	waterRelief(true);
	reflectedBulb(false);
	reflectedBulb(true);
	roughLamp(false);
	roughLamp(true);
	assert(fabs(automatic.reflection[0]-fallback.reflection[0])<.001);
	assert(fabs(automatic.light[0]-fallback.light[0])<.001);
	if (requireDXR && usedFallback) {
		puts("srm_effector_rays_test FAIL: Auto fell back to Compute");
		return 1;
	}
	puts("srm_effector_rays_test PASS");
}
