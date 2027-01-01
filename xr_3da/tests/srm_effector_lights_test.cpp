#include "../xrGame/srm_demo/play/SrmEffectorLights.h"
#include <cassert>
#include <utility>

using namespace srmd;
using namespace srmd::play::effector_world;

static float distanceOnAxis(const float* pos) { return pos[0]; }

static void checkSelection(bool deferred, bool allowR1, bool expectLevelLights)
{
    FxWorld world = {};
    world.deferred = deferred ? 1.f : 0.f;
    float distances[64];
    FxLight replay = {};
    replay.range = 1.f;
    replay.pos[0] = 100.f;
    insertLight(world,replay,distances,distanceOnAxis(replay.pos));

    std::vector<FxLight> lamps(80);
    for(unsigned i=0;i<lamps.size();++i)
    {
        lamps[i].range = 1.f;
        lamps[i].pos[0] = float(81-i);
    }
    selectLevelLights(world,lamps,allowR1,distances,distanceOnAxis);
    if(expectLevelLights)
    {
        assert(world.lightCount==64);
        for(unsigned i=0;i<world.lightCount;++i)
            assert(world.lights[i].pos[0]==float(i+2));
    }
    else
    {
        assert(world.lightCount==1);
        assert(world.lights[0].pos[0]==replay.pos[0]);
    }
}

static void checkBulbTint()
{
    FxWorld world={};
    const float pos[]={0,2,-1};
    FxLight& lamp=world.lights[63];
    lamp={{.03f,2,-1},6,{.597647f,.32f,.04235f},-1,{},0};
    assert(!bulbTint(world,pos));
    world.lightCount=64;
    assert(bulbTint(world,pos)==0xffbb44u);
    lamp.pos[1]+=.01f;
    assert(!bulbTint(world,pos)); // Inside each axis limit, outside the sphere.
    lamp.pos[1]=2;
    FxLight& other=world.lights[0];
    other={{0,2,-1},3,{0,1,0},-1,{},0};
    assert(!bulbTint(world,pos));
    std::swap(other,lamp);
    assert(!bulbTint(world,pos));
    other.indirectOnly=1;
    assert(bulbTint(world,pos)==0x00ff00u);
    other.indirectOnly=0;
    other.range=0;
    lamp.color[0]=-.1f;
    lamp.color[1]=.125f;
    assert(bulbTint(world,pos)==0x008000u);
    lamp.color[1]=0;
    assert(!bulbTint(world,pos));
    other.range=6;
    other.color[2]=NAN;
    assert(!bulbTint(world,pos));
    other.color[2]=1;
    other.pos[0]=NAN;
    assert(!bulbTint(world,pos));
}

static void checkActorRank()
{
    assert(FxActorRank(77.6f,14.77f)<FxActorRank(5,.1f)); // The Monolith before a bottle.
    assert(FxActorRank(45,1.5f)<FxActorRank(12,.12f)); // A person before a tin.
    assert(FxActorRank(13,.13f)<FxActorRank(60,1.5f)); // A lamp before a distant person.
    assert(FxActorRank(1,2)==0);
    assert(FxActorRank(13,.13f,true)<FxActorRank(15,1)); // A lit lamp before a person a little farther.
    assert(FxActorRank(40,.13f,true)<FxActorRank(15,.13f));
    assert(FxActorRank(9,.3f)<FxActorRank(30,.13f,true)); // But a crate before a distant lamp.
    assert(FxActorRank(13,.13f,true)>FxActorRank(5,1)); // And a person close by.
}

static void checkSolids()
{
    // A box turned about two axes, in a matrix that scales by 2.
    const float c=.8f, s=.6f;
    const float axes[3][3]={{2*c,0,-2*s},{2*s*s,2*c,2*s*c},{2*s*c,-2*s,2*c*c}};
    const float half[3]={.5f,.25f,1.5f}, center[3]={10,-3,7};
    FxLimb limbs[kFxSolidLimbs];
    float reach[3], widest[3]={};
    solidLimbs(axes,half,center,false,limbs,reach);
    for(unsigned corner=0;corner<8;++corner) {
        float offset[3]={};
        for(unsigned k=0;k<3;++k) for(unsigned i=0;i<3;++i)
            offset[i]+=(corner>>k&1 ? half[k] : -half[k])*axes[k][i];
        for(unsigned k=0;k<3;++k) {
            const float* row=limbs[k].axis;
            const float at=row[0]*offset[0]+row[1]*offset[1]+row[2]*offset[2];
            assert(std::fabs(at-(corner>>k&1 ? 1.f : -1.f))<.0001f);
            widest[k]=std::fmax(widest[k],std::fabs(offset[k]));
        }
    }
    for(unsigned k=0;k<3;++k) {
        assert(limbs[k].radius==-1);
        assert(limbs[0].center[k]==center[k]);
        assert(std::fabs(reach[k]-widest[k])<.0001f);
    }
    assert(limbs[0].pad==0);
    // A sheet of paper keeps 1 cm, so that no row grows without limit.
    const float unit[3][3]={{1,0,0},{0,1,0},{0,0,1}}, flat[3]={.3f,0,.2f};
    solidLimbs(unit,flat,center,true,limbs,reach);
    assert(limbs[0].pad==1 && std::fabs(limbs[1].axis[1]-100.f)<.001f);
    assert(std::fabs(reach[1]-.01f)<.0001f);
}

int main()
{
    checkSolids();
    checkBulbTint();
    checkActorRank();
    assert(r1LightCover("physics\\light\\new_light\\light_alarm_glass"));
    assert(r1LightCover("PHYSICS/light/new_light/Light_White_Glass.OGF"));
    assert(!r1LightCover(nullptr) && !r1LightCover("physics\\light"));
    assert(!r1LightCover("physics\\light\\new_light\\light_alarm_glass_broken"));
    assert(!r1LightCover("physics\\light\\new_light\\light_galogen_1_glass"));
    assert(!r1LightCover("other\\light_alarm_glass.ogf"));
    FxWorld env={};
    env.sunDir[0]=env.sunColor[0]=env.sky[1]=env.ambient[2]=1;
    FxWorld dynamic=env;
    applyR2Environment(dynamic,false,true,.5f,1,1);
    assert(dynamic.sunColor[0]==.5f && dynamic.sky[1]==1 && dynamic.ambient[2]==1);
    assert(std::fabs(dynamic.sunDir[0]-.8f)<.0001f && std::fabs(dynamic.sunDir[1]-.6f)<.0001f);
    FxWorld disabled=env;
    applyR2Environment(disabled,false,false,1,0,0);
    assert(!disabled.sunColor[0] && !disabled.sky[1] && !disabled.ambient[2]);
    FxWorld fixed=env;
    applyR2Environment(fixed,true,false,1,1,1);
    assert(fixed.sunColor[0]==1);
    for(float scale : {0.f,-1.f}) {
        FxWorld dark=env;
        applyR2Environment(dark,false,true,scale,1,1);
        assert(!dark.sunColor[0]);
    }
    checkSelection(true,false,false);
    checkSelection(true,true,true);
    checkSelection(false,false,true);
}
