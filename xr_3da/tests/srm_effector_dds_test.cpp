// Standalone test of the texture atlas's DDS block decoder.
// build_srm_test.bat srm_effector_dds_test
#include <stdio.h>
#include "xrGame/srm_demo/play/SrmEffectorDds.h"
#include "xrGame/srm_demo/play/SrmEffectorRays.h"

using namespace srmd::play::effector_dds;

static int failed=0;
#define CHECK(x) do { if(!(x)) { ++failed; printf("FAIL line %d: %s\n",__LINE__,#x); } } while(0)

static void dxt1()
{
    const unsigned char transparent[8]={0x00,0x00,0xff,0xff,0xe4,0,0,0};
    CHECK(blockTexel(transparent,DXT1,0,0)==0xff000000);
    CHECK(blockTexel(transparent,DXT1,1,0)==0xffffffff);
    CHECK(blockTexel(transparent,DXT1,2,0)==0xff7f7f7f);
    CHECK(blockTexel(transparent,DXT1,3,0)==0);
    const unsigned char opaque[8]={0xff,0xff,0,0,0xe4,0,0,0};
    CHECK(blockTexel(opaque,DXT1,3,0)==0xff555555);
}

static void dxt3()
{
    // Alpha nibbles are low to high across each row. Color always uses four-color mode.
    const unsigned char block[16]={0x10,0xfe,0,0,0,0,0,0x93,0,0,0xff,0xff,0xe4,0,0,0xff};
    CHECK(blockTexel(block,DXT3,0,0)==0);
    CHECK(blockTexel(block,DXT3,1,0)==0x11ffffff);
    CHECK(blockTexel(block,DXT3,2,0)==0xee555555);
    CHECK(blockTexel(block,DXT3,3,0)==0xffaaaaaa);
    CHECK(blockTexel(block,DXT3,3,3)==0x99aaaaaa);
}

static void dxt5()
{
    unsigned char block[16]={240,30};
    // Alternating endpoints and all interpolants, including selectors spanning bytes.
    unsigned long long packed=0;
    for(unsigned i=0;i<16;++i) packed|=(unsigned long long)(i&7)<<(3*i);
    for(unsigned i=0;i<6;++i) block[2+i]=(unsigned char)(packed>>(8*i));
    const unsigned high[]={240,30,210,180,150,120,90,60};
    for(unsigned i=0;i<16;++i) CHECK(blockTexel(block,DXT5,i%4,i/4)>>24==high[i&7]);
    block[0]=20; block[1]=220;
    const unsigned low[]={20,220,60,100,140,180,0,255};
    for(unsigned i=0;i<16;++i) CHECK(blockTexel(block,DXT5,i%4,i/4)>>24==low[i&7]);
}

static void bgr()
{
    const unsigned char bgra[]={0x56,0x34,0x12,0x78};
    const unsigned char bgr[]={0x56,0x34,0x12};
    CHECK(bgrTexel(bgra,true)==0x78123456);
    CHECK(bgrTexel(bgra,false)==0xff123456);
    CHECK(bgrTexel(bgr,false)==0xff123456);
    CHECK(coverageBit(0xc70000ffu,200,0,0)==0);
    CHECK(coverageBit(0xc80000ffu,200,0,0)==1);
    CHECK(coverageBit(0xc70000ffu,32,7,3)==0x8000);
    CHECK(coverageBit(0x0000ffffu,1,1,0)==0);
    CHECK(coverageBit(0x0100ffffu,1,1,0)==2);
    CHECK(coverageBit(0xffffffffu,256,1,0)==0);
}

static void average()
{
    // Colour 0 is 0x830000 and colour 1 is 0x0000ff. Row 0 reads 0,1,1,1 and the rest 0.
    const unsigned char block[8]={0x00,0x80,0x1f,0x00,0x54,0,0,0};
    CHECK(blockTexel(block,DXT1,0,0)==0xff830000);
    CHECK(averageColor(block,8,DXT1,1,1)==0x830000);
    CHECK(averageColor(block,8,DXT1,2,1)==0x420080);
    CHECK(averageColor(block,8,DXT1,4,1)==0x2100bf);
    CHECK(averageColor(block,8,DXT1,4,4)==0x6a0030);
    const unsigned char texel[4]={0x56,0x34,0x12,0x00};
    CHECK(averageColor(texel,4,A8R8G8B8,1,1)==0x123456); // Alpha holds gloss, not coverage.
    CHECK(averageColor(texel,4,X8R8G8B8,1,1)==0x123456);
    const unsigned char rows[16]={0,0,0,0, 9,9,9,9, 0,0,0xff,0, 9,9,9,9}; // One texel and padding per row.
    CHECK(averageColor(rows,8,A8R8G8B8,1,2)==0x800000);
    CHECK(averageColor(texel,4,23,1,1)==0); // R5G6B5
    CHECK(averageColor(block,8,DXT1,8,8)==0);
    CHECK(averageColor(block,8,DXT1,0,1)==0);
    CHECK(averageColor(nullptr,0,DXT1,1,1)==0);
}

static void surfaces()
{
    // 0 earth, 2 masonry, 3 asphalt, 4 wood, 5 metal, 6 glass, -1 keyword rules
    static const struct { const char* name; int kind; } table[]={
        {"grnd\\grnd_zemlya2_iov",0}, {"grnd\\grnd_mp_01",0}, {"grnd\\grnd_obriv_3",0},
        {"grnd\\grnd_concrete_1",2}, {"grnd\\grnd_asphalt3",3},
        {"ston\\ston_beton_iov_dirt_01",2}, {"ston\\ston_briks_iov_dirt_01",2},
        {"ston\\ston_beton_01",2}, {"ston\\ston_truba_ch01",2}, {"crete\\crete_dirty1_gr",2},
        {"veh\\veh_kamaz_u_br",5}, {"veh\\veh_kamaz_wheel",2},
        {"door\\door_gr01",2}, {"door\\door_vorota_ch_train",5}, {"door\\door_j01",4},
        {"prop\\prop_roadblock1",2}, {"prop\\prop_roadborder_2iov",2},
        {"prop\\prop_vagon04",5}, {"prop\\prop_crate1",4},
        {"prop\\prop_tubedetails1",5}, // Contains "bed".
        {"prop\\prop_door_a",4}, {"prop\\prop_waterpump1_step",5}, {"prop\\prop_w_t_03",-1},
        {"mtl\\mtl_railroad_04",0}, {"mtl\\mtl_railroad_04_bok",-1},
        {"glas\\glas_dirt",6}, {"glas\\glas_gr02",-1},
        {"mymod\\rusty_pipe",-1}, {"",-1}, {nullptr,-1}
    };
    for(const auto& entry : table)
        if(stockSurface(entry.name)!=entry.kind) {
            ++failed;
            printf("FAIL surface %s: %d, expected %d\n",entry.name ? entry.name : "null",stockSurface(entry.name),entry.kind);
        }
}

static void terrain()
{
    CHECK(roadNibble(0,15,0)==0);
    CHECK(roadNibble(0xff0000ff,2,0)==0);
    CHECK(roadNibble(0x00001000,2,7)==0xf0000000u);
    CHECK(roadNibble(0x01010101,1|8,8)==8);
    CHECK(roadNibble(0x01020304,4,0)==6);
    unsigned packed=0;
    for(unsigned i=0;i<8;++i) packed|=roadNibble((i<<8)|(15-i),2,i);
    CHECK(packed==0x76543210u);
}

static void terrainColors()
{
    const unsigned rows[]={0xff000000u,0xff000001u,0xffffffffu, // padding
                           0x00040401u,0x00040301u,0xffffffffu};
    CHECK(boxColor(rows,3)==0x80020201u);
    const unsigned colors[]={0xff0000u,0x00ff00u,0x0000ffu,0};
    const TerrainTint detail[]={detailTint(colors,1),detailTint(colors+1,1),
                                detailTint(nullptr,0),detailTint(colors+2,2)};
    const unsigned base=0xa5904166u;
    CHECK(terrainColor(base,0,detail)==base);
    CHECK(terrainColor(base,0x000000ffu,detail)==base); // Missing blue detail.
    CHECK(terrainColor(base,0x00ff0000u,detail)==0xa5ff0000u);
    CHECK(terrainColor(base,0x0000ff00u,detail)==0xa5008200u);
    CHECK(terrainColor(base,0xff000000u,detail)==0xa5000066u);
    CHECK(terrainColor(base,0x03000100u,detail)==0xa500214du); // 1:3 green/alpha.
}

static void geometryPasses()
{
    static_assert(srmd::kFxTriangleLimit>=3092706,"Pripyat must fit");
    for(unsigned kind=0;kind<8;++kind) {
        CHECK(srmd::FxGeometryPass(false,kind)==0);
        CHECK(srmd::FxGeometryPass(true,kind)==(kind==1 ? 2u : 1u));
    }
    CHECK(srmd::FxGeometryPass(true,1)==srmd::kFxGeometryPasses-1); // Foliage must have a pass.
}

int main()
{
    dxt1(); dxt3(); dxt5(); bgr(); average(); surfaces(); terrain(); terrainColors(); geometryPasses();
    if(!failed) puts("DDS atlas texels: ok");
    return failed?1:0;
}
