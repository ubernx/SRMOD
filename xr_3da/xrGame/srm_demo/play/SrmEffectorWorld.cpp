#include "SrmEffectorLights.h"
#include "SrmEffectorDds.h"
#include "SrmSession.h"
#include "SrmPuppets.h"
#include "../../GameMtlLib.h"
#include "../../../Environment.h"
#include "../../../IGame_Level.h"
#include "../../../IGame_Persistent.h"
#include "../../../Fmesh.h"
#include "../../../xrLevel.h"
#include "../../../XR_IOConsole.h"
#include "../../../ResourceManager.h"
#include "../../../blenders/Blender.h"
#include "../../../blenders/Blender_CLSID.h"
#include "../../../xrRender_R2/Blender_tree.h"
#include "../../../xrRender_R2/Blender_BmmD.h"
#include "../../../xrRender_R2/Blender_deffer_aref.h"
#include "../../../xrRender_R1/Blender_default_aref.h"
#include "../../../xrRender_R1/Blender_Vertex_aref.h"
#include "../../../xrRender_R1/Blender_detail_still.h"
#include <array>
#include <functional>
#include <map>

extern ENGINE_API BOOL r2_sun_static;

namespace srmd { namespace play {
namespace effector_world {

const size_t maxTriangles = kFxTriangleLimit;
std::vector<FxLight> levelLights;
// Average colours by texture name. A texture that cannot be read stays zero.
std::map<std::string,unsigned,std::less<>> textureColors;

bool has(const char* name, const char* part)
{
    return name && strstr(name, part) != NULL;
}

unsigned surface(const char* s)
{
    const int stock=effector_dds::stockSurface(s);
    if(stock>=0) return unsigned(stock);
    // Stock level textures use this directory for metal, including barrels
    // (mtl_bochka) and rails (mtl_railroad, which also matches "road").
    if (s && !strncmp(s,"mtl\\",4)) return 5;
    if (has(s,"water") || has(s,"liquid")) return 7;
    if (has(s,"bark") || has(s,"trunk")) return 4;
    if (has(s,"grass") || has(s,"leaf") || has(s,"leav") || has(s,"tree") || has(s,"bush") || has(s,"flora") || has(s,"reed")) return 1;
    if (has(s,"glass") || has(s,"window")) return 6;
    if (has(s,"metal") || has(s,"iron") || has(s,"steel") || has(s,"truba") || has(s,"rust") || has(s,"pipe")) return 5;
    if (has(s,"wood") || has(s,"board") || has(s,"plank") || has(s,"derev") || has(s,"bark")) return 4;
    if (has(s,"asphalt") || has(s,"asfalt") || has(s,"road")) return 3;
    if (has(s,"ground") || has(s,"earth") || has(s,"soil") || has(s,"dirt") || has(s,"terrain") || has(s,"sand") || has(s,"gravel")) return 0;
    return 2;
}

unsigned defaultColor(unsigned kind)
{
    static const unsigned color[] = {0x74654a,0x596441,0x8c8274,0x646263,0x806344,0x7d7e78,0x879a94,0x4c6258};
    return color[kind];
}

// Zero means unmasked. The deferred shader clips alpha < 200, whereas
// the D3D9 alpha-test state uses GREATER, even for an alpha reference of 0.
unsigned minimumAlpha(const char* shader, const char* tex, IBlender* blender)
{
    // The alpha test lives in the level shader, not in the DDS. Many opaque
    // diffuse textures have an alpha channel containing gloss or other data.
    if(blender)
    {
        const CLASS_ID type=blender->getDescription().CLS;
        const bool deferred=::Render->get_generation()==IRender_interface::GENERATION_R2;
        if(type==B_TREE) {
            const CBlender_Tree* tree=static_cast<CBlender_Tree*>(blender);
            if(deferred) return tree->oBlend.value ? 200 : 0;
            return tree->oNotAnTree.value ? 1 : 201;
        }
        if(type==B_DEFAULT_AREF || type==B_VERT_AREF) {
            if(deferred) {
                const CBlender_deffer_aref* material=static_cast<CBlender_deffer_aref*>(blender);
                // The forward variant, including blended windows, uses the file value.
                return material->oBlend.value ? 1+clampr(int(material->oAREF.value),0,255) : 200;
            }
            return type==B_DEFAULT_AREF ?
                1+clampr(int(static_cast<CBlender_default_aref*>(blender)->oAREF.value),0,255) :
                1+clampr(int(static_cast<CBlender_Vertex_aref*>(blender)->oAREF.value),0,255);
        }
        if(type==B_DETAIL) {
            if(deferred) return 200;
            return static_cast<CBlender_Detail_Still*>(blender)->oBlend.value ? 201 : 0;
        }
        return 0;
    }
    // Scripted or custom shaders may not be in the built-in blender library.
    // Prefer explicit alpha-test names, then common cutout texture names.
    if(has(shader,"aref") || has(shader,"alpha_test") || has(shader,"alphatest")) return 200;
    if(has(tex,"bark") || has(tex,"trunk") || has(tex,"stvol") || has(tex,"wood")) return 0;
    const bool masked=has(shader,"flora") || has(shader,"tree") || has(tex,"flora") ||
        has(tex,"bush") || has(tex,"leaf") || has(tex,"leav") || has(tex,"grass") || has(tex,"reed") ||
        has(tex,"tree") || has(tex,"setka") || has(tex,"grate") || has(tex,"reshet") || has(tex,"chainlink");
    return masked ? 200 : 0;
}

struct Material
{
    unsigned kind, tile, mask, alphaRef, flags;
    bool skip;
    Material() : kind(2), tile(~0u), mask(~0u), alphaRef(0), flags(0), skip(false) {}
};

// Decode one small mip per level material. The GPU interpolates the original
// UVs at each hit, so neighbouring terrain triangles share the same texture.
unsigned texture(const char* name, unsigned alphaRef, std::vector<unsigned>& atlas,
                 unsigned roadChannels=0, unsigned colorSize=kFxTile)
{
    using namespace effector_dds;
    string_path file;
    const unsigned span=roadChannels?kFxRoadTiles:colorSize*colorSize/kFxTilePixels;
    if (atlas.size()>kFxTilePixels*(kFxMaxTiles-span)) return ~0u;
    if (!name || !*name || !FS.exist(file, "$game_textures$", name, ".dds")) return ~0u;
    IReader* reader = FS.r_open(file);
    if (!reader) return ~0u;
    unsigned tile=~0u;
    const unsigned size=roadChannels?kFxRoadSize:(alphaRef?kFxMaskSize:colorSize);
    const unsigned* h = (const unsigned*)reader->pointer();
    if (reader->length() >= 128 && h[0] == 0x20534444 && h[1] == 124)
    {
        unsigned w=h[4], height=h[3], mip=h[7], format=h[21], bits=h[22];
        const bool dxt1 = format == DXT1;
        const bool compressed = dxt1 || format == DXT3 || format == DXT5;
        const bool rgb = !format && (bits==24 || bits==32) &&
                         h[23]==0xff0000 && h[24]==0xff00 && h[25]==0xff;
        const bool alpha = rgb && bits==32 && h[26]==0xff000000;
        const unsigned block = dxt1 ? 8 : 16;
        unsigned offset=128;
        const bool useful=colorSize==kFxTile || w>kFxTile || height>kFxTile;
        if (useful && (compressed || rgb) && w && height && w<=8192 && height<=8192)
        {
            while (mip>1 && (w>size || height>size))
            {
                offset += compressed ? ((w+3)/4)*((height+3)/4)*block : w*height*(bits/8);
                w = _max(1u,w/2); height = _max(1u,height/2); --mip;
            }
            unsigned bytes = compressed ? ((w+3)/4)*((height+3)/4)*block : w*height*(bits/8);
            if (offset <= unsigned(reader->length()) && bytes<=unsigned(reader->length())-offset)
            {
                const u8* data=(const u8*)reader->pointer()+offset;
                tile=unsigned(atlas.size()/kFxTilePixels);
                atlas.resize(atlas.size()+span*kFxTilePixels);
                unsigned* pixels=atlas.data()+tile*kFxTilePixels;
                unsigned roadBits=0;
                for (unsigned y=0;y<size;++y)
                    for (unsigned x=0;x<size;++x)
                    {
                        unsigned px=x*w/size, py=y*height/size, color=0;
                        if (compressed)
                        {
                            const u8* p=data+((py/4)*((w+3)/4)+px/4)*block;
                            color=blockTexel(p,format,px&3,py&3);
                        }
                        else
                        {
                            const u8* p=data+(py*w+px)*(bits/8);
                            color=bgrTexel(p,alpha);
                        }
                        if(roadChannels) {
                            const unsigned index=y*size+x;
                            const unsigned value=roadNibble(color,roadChannels,index);
                            pixels[index/8]|=value;
                            roadBits|=value;
                        }
                        else if(alphaRef) pixels[(y/4)*kFxTile+x/4]|=coverageBit(color,alphaRef,x,y);
                        else pixels[y*size+x]=color;
                    }
                if(roadChannels && !roadBits) {
                    atlas.resize(tile*kFxTilePixels);
                    tile=~0u;
                }
            }
        }
    }
    FS.r_close(reader);
    return tile;
}

// Two blenders may use the same level image with different detail layers
// (e.g. all asphalt versus a grass/road blend). Share only identical sets.
using TerrainKey=std::pair<std::string,std::array<std::string,4>>;
unsigned terrainTile(const TerrainKey& key,std::vector<unsigned>& atlas)
{
    using namespace effector_dds;
    const unsigned tile=unsigned(atlas.size()/kFxTilePixels);
    if(tile+kFxTerrainTiles>kFxMaxTiles) return ~0u;
    const unsigned side=2*kFxTerrainSize;
    std::vector<unsigned> image,mask,detail;
    if(texture(key.first.c_str(),0,image,0,side)==~0u) return ~0u;
    const auto& names=key.second;
    const bool uniform=names[0]==names[1] && names[0]==names[2] && names[0]==names[3];
    bool tint=!uniform || !names[0].empty();
    if(!uniform && texture((key.first+"_mask").c_str(),0,mask,0,side)==~0u) tint=false;
    TerrainTint layers[4]={};
    if(tint) for(unsigned i=0;i<4;++i) {
        detail.clear();
        if(!i || !uniform) texture(names[i].c_str(),0,detail);
        layers[i]=i && uniform ? layers[0] : detailTint(detail.data(),unsigned(detail.size()));
    }
    // Generate the 512 px level from a sharper mip. Several shipped DDS
    // chains darken narrow roads well before they reach this resolution.
    atlas.resize((tile+kFxTerrainTiles)*kFxTilePixels);
    unsigned* dest=atlas.data()+tile*kFxTilePixels;
    for(unsigned y=0;y<side;y+=2) for(unsigned x=0;x<side;x+=2) {
        const unsigned i=y*side+x;
        const unsigned color=boxColor(image.data()+i,side);
        *dest++=tint ? terrainColor(color,uniform ? 0x00ff0000 : boxColor(mask.data()+i,side),layers) : color;
    }
    return tile;
}

struct VertexBuffer
{
    const u8* data;
    unsigned count, stride, pos, uv, uvType, normal, normalType, tangentW, binormalW;
    VertexBuffer() : data(NULL), count(0), stride(0), pos(~0u), uv(~0u), uvType(0),
                     normal(~0u), normalType(0), tangentW(~0u), binormalW(~0u) {}
};
struct IndexBuffer { const u16* data; unsigned count; };

bool buffers(IReader* vb, IReader* ib, std::vector<VertexBuffer>& vertices, std::vector<IndexBuffer>& indices)
{
    bool ok=vb && ib && vb->elapsed()>=4 && ib->elapsed()>=4;
    if (ok)
    {
        unsigned n=vb->r_u32();
        ok=n<=4096;
        for (unsigned i=0;i<n && ok;++i)
        {
            VertexBuffer v;
            static const unsigned sizes[] = {4,8,12,16,4,4,4,8,4,4,8,4,8,4,4,4,8};
            bool end=false;
            for (unsigned j=0;j<MAXD3DDECLLENGTH && vb->elapsed()>=sizeof(D3DVERTEXELEMENT9);++j)
            {
                D3DVERTEXELEMENT9 e;
                vb->r(&e,sizeof(e));
                if (e.Stream==255) { end=true; break; }
                if (e.Stream || e.Type>=sizeof(sizes)/sizeof(sizes[0])) break;
                v.stride=_max(v.stride,unsigned(e.Offset)+sizes[e.Type]);
                if (e.Usage==D3DDECLUSAGE_POSITION && e.Type==D3DDECLTYPE_FLOAT3) v.pos=e.Offset;
                if (!e.UsageIndex && e.Type==D3DDECLTYPE_D3DCOLOR) {
                    if(e.Usage==D3DDECLUSAGE_TANGENT) v.tangentW=e.Offset+3;
                    if(e.Usage==D3DDECLUSAGE_BINORMAL) v.binormalW=e.Offset+3;
                }
                if (e.Usage==D3DDECLUSAGE_NORMAL && e.UsageIndex==0 &&
                    (e.Type==D3DDECLTYPE_D3DCOLOR || e.Type==D3DDECLTYPE_FLOAT3))
                { v.normal=e.Offset; v.normalType=e.Type; }
                if (e.Usage==D3DDECLUSAGE_TEXCOORD && e.UsageIndex==0 &&
                    (e.Type==D3DDECLTYPE_FLOAT2 || e.Type==D3DDECLTYPE_SHORT2 || e.Type==D3DDECLTYPE_SHORT4))
                { v.uv=e.Offset; v.uvType=e.Type; }
            }
            if (!end || vb->elapsed()<4 || !v.stride) { ok=false; break; }
            v.count=vb->r_u32();
            if (v.count>unsigned(vb->elapsed())/v.stride) { ok=false; break; }
            v.data=(const u8*)vb->pointer();
            vb->advance(v.count*v.stride);
            vertices.push_back(v);
        }
        n=ib->r_u32();
        ok=ok && n<=4096;
        for (unsigned i=0;i<n && ok;++i)
        {
            if (ib->elapsed()<4) { ok=false; break; }
            IndexBuffer b;
            b.count=ib->r_u32();
            if (b.count>unsigned(ib->elapsed())/2) { ok=false; break; }
            b.data=(const u16*)ib->pointer();
            ib->advance(b.count*2);
            indices.push_back(b);
        }
    }
    return ok;
}

bool vertex(const VertexBuffer& b, unsigned index, Fvector& p, Fvector2& uv, bool terrain)
{
    if (b.pos==~0u || index>=b.count) return false;
    const u8* data=b.data+index*b.stride;
    CopyMemory(&p,data+b.pos,sizeof(p));
    uv.set(0,0);
    if (b.uv!=~0u)
    {
        if (b.uvType==D3DDECLTYPE_FLOAT2) CopyMemory(&uv,data+b.uv,sizeof(uv));
        else if (b.uvType==D3DDECLTYPE_SHORT2 || b.uvType==D3DDECLTYPE_SHORT4)
        {
            const s16* t=(const s16*)(data+b.uv);
            // xrMU instanced models span 16 tiles, ordinary level faces 32.
            const float quant=b.uvType==D3DDECLTYPE_SHORT4 ? 2048.f : 1024.f;
            uv.set(t[0]/quant,t[1]/quant);
            // xrLC stores the discarded fraction in T.w and B.w. A single
            // SHORT2 step can move the road boundary by an entire mask texel.
            if(terrain && b.uvType==D3DDECLTYPE_SHORT2 && b.tangentW!=~0u && b.binormalW!=~0u) {
                uv.x+=data[b.tangentW]/(255.f*1024.f);
                uv.y+=data[b.binormalW]/(255.f*1024.f);
            }
        }
    }
    return _valid(p) && p.square_magnitude()<1e10f;
}

unsigned vertexNormal(const VertexBuffer& b, unsigned index, const Fmatrix* transform)
{
    const u8* data=b.data+index*b.stride+b.normal;
    Fvector n;
    if(b.normalType==D3DDECLTYPE_FLOAT3)
        CopyMemory(&n,data,sizeof(n));
    else
    {
        // xrLC and xrMU floor (N+1)*127.5 into D3DCOLOR. Decode bin
        // centers so 127 is zero. Alpha holds hemisphere lighting.
        n.set(float(data[2])-127.f,float(data[1])-127.f,float(data[0])-127.f);
        n.mul(1.f/127.5f);
    }
    if(!_valid(n)) return 0;
    const float length2=n.square_magnitude();
    if(length2<0.9f || length2>1.1f) return 0;
    if(transform) transform->transform_dir(n);
    const float worldLength2=transform ? n.square_magnitude() : length2;
    if(!_valid(worldLength2) || worldLength2<1e-20f) return 0;
    n.mul(127.f/_sqrt(worldLength2)).add(128.5f);
    return 0xff000000u|(unsigned(n.x)<<16)|(unsigned(n.y)<<8)|unsigned(n.z);
}

void add(std::vector<FxTri>& tris, const Fvector& a, const Fvector& b, const Fvector& c,
         unsigned material, const Fvector2* uv=NULL, const unsigned* normals=NULL)
{
    Fvector ab, ac, normal;
    ab.sub(b,a); ac.sub(c,a); normal.crossproduct(ab,ac);
    if (normal.square_magnitude()<1e-12f) return;
    FxTri t={};
    CopyMemory(t.a,&a,12); CopyMemory(t.b,&b,12); CopyMemory(t.c,&c,12);
    t.material=material;
    // Keep the exact geometric plane for flat faces and collision meshes.
    if(normals && (normals[0]!=normals[1] || normals[0]!=normals[2]))
        CopyMemory(t.normal,normals,sizeof(t.normal));
    if(uv) {
        bool fine=(material&(kFxTerrainColor|kFxRoadBlend))!=0;
        // Keep the full signed range for repeating meshes. Every vertex
        // of a triangle must use the same scale before interpolation.
        for(unsigned i=0;i<3 && fine;++i)
            fine=_abs(uv[i].x)<=32767.f/16384 && _abs(uv[i].y)<=32767.f/16384;
        if(fine) t.material|=kFxFineUV;
        for(unsigned i=0;i<3;++i)
        {
            const int u=fine ? int(floorf(uv[i].x*16384.f+.5f)) : int(clampr(uv[i].x*1024.f,-32768.f,32767.f));
            const int v=fine ? int(floorf(uv[i].y*16384.f+.5f)) : int(clampr(uv[i].y*1024.f,-32768.f,32767.f));
            t.uv[i]=unsigned(u16(u))|(unsigned(u16(v))<<16);
        }
    }
    if (tris.size()<maxTriangles) tris.push_back(t);
}

void visual(IReader& v, const std::vector<VertexBuffer>& vb, const std::vector<IndexBuffer>& ib,
            const std::vector<Material>& materials, IReader* swi, std::vector<FxTri>& tris, unsigned pass)
{
    if (v.find_chunk(OGF_HEADER)!=sizeof(ogf_header)) return;
    ogf_header h; v.r(&h,sizeof(h));
    bool tree=h.type==MT_TREE_ST || h.type==MT_TREE_PM;
    if ((!tree && h.type!=MT_NORMAL && h.type!=MT_PROGRESSIVE) || h.shader_id>=materials.size()) return;
    const Material& m=materials[h.shader_id];
    if (m.skip || FxGeometryPass(tree,m.kind)!=pass) return;
    unsigned g[6];
    if (v.find_chunk(OGF_GCONTAINER)==sizeof(g)) v.r(g,sizeof(g));
    else
    {
        if (v.find_chunk(OGF_VCONTAINER)!=12) return;
        v.r(g,12);
        if (v.find_chunk(OGF_ICONTAINER)!=12) return;
        v.r(g+3,12);
    }
    if (g[0]>=vb.size() || g[3]>=ib.size()) return;
    const VertexBuffer& vertices=vb[g[0]];
    const IndexBuffer& indices=ib[g[3]];
    if (g[1]>vertices.count || g[2]>vertices.count-g[1] ||
        g[4]>indices.count || g[5]>indices.count-g[4]) return;
    Fmatrix transform, normalTransform;
    bool hasNormals=vertices.normal!=~0u;
    if (tree)
    {
        if (v.find_chunk(OGF_TREEDEF2)<sizeof(transform)) return;
        v.r(&transform,sizeof(transform));
        if(hasNormals)
        {
            hasNormals=normalTransform.invert_b(transform);
            if(hasNormals) normalTransform.transpose();
        }
    }
    unsigned start=0, count=g[5];
    if (h.type==MT_PROGRESSIVE && v.find_chunk(OGF_SWIDATA)>=28)
    {
        v.advance(16);
        if (v.r_u32())
        {
            FSlideWindow w; v.r(&w,sizeof(w));
            start=w.offset; count=3u*w.num_tris;
        }
    }
    if (h.type==MT_TREE_PM && swi && v.find_chunk(OGF_SWICONTAINER)==4)
    {
        unsigned id=v.r_u32(); swi->seek(0);
        unsigned num=swi->r_u32();
        for(unsigned k=0;k<num && k<=id && swi->elapsed()>=20;++k)
        {
            swi->advance(16); unsigned n=swi->r_u32();
            if (n>unsigned(swi->elapsed())/sizeof(FSlideWindow)) break;
            if(k==id && n)
            {
                // Use a single reduced mesh for repeated foliage. This keeps
                // trees across the entire level instead of spending the
                // scene budget on the first stands at their highest LOD.
                if (m.kind==1) swi->advance((n-1)*sizeof(FSlideWindow));
                FSlideWindow w; swi->r(&w,sizeof(w));
                start=w.offset; count=3u*w.num_tris;
                break;
            }
            swi->advance(n*sizeof(FSlideWindow));
        }
    }
    if(start>g[5] || count>g[5]-start) return;
    const bool terrain=(m.flags&kFxTerrainColor) || (m.mask!=~0u && !m.alphaRef);
    for (unsigned j=start;j+2<start+count && tris.size()<maxTriangles;j+=3)
    {
        Fvector p[3]; Fvector2 uv[3]; bool ok=true;
        unsigned normals[3];
        bool smooth=hasNormals;
        for(unsigned k=0;k<3;++k)
        {
            unsigned index=indices.data[g[4]+j+k];
            if(index>=g[2] || !vertex(vertices,g[1]+index,p[k],uv[k],terrain)) { ok=false; break; }
            if(tree) transform.transform_tiny(p[k]);
            if(smooth)
            {
                normals[k]=vertexNormal(vertices,g[1]+index,tree ? &normalTransform : NULL);
                smooth=normals[k]!=0;
            }
        }
        if(!ok) continue;
        // MT_TREE also carries instanced props. Use the actual shader/texture.
        bool mapped=m.tile!=~0u && vertices.uv!=~0u;
        for(unsigned k=0;k<3 && mapped;++k)
            mapped=_valid(uv[k].x) && _valid(uv[k].y);
        // A missing mask must never turn an entire leaf card into a wall.
        if(m.alphaRef && (!mapped || m.mask==~0u)) continue;
        unsigned material=mapped ? (m.tile<<8)|kFxTextured : (defaultColor(m.kind)<<8);
        if(m.alphaRef) material|=kFxCutout|(m.mask<<kFxMaskShift);
        else if(mapped && m.mask!=~0u) material|=kFxRoadBlend|(m.mask<<kFxMaskShift);
        const unsigned flags=mapped ? m.flags : (m.flags&~kFxTerrainColor);
        add(tris,p[0],p[1],p[2],material|m.kind|flags,mapped ? uv : NULL,smooth ? normals : NULL);
    }
}

void vector3(float* dest, const Fvector& src)
{
    dest[0]=src.x; dest[1]=src.y; dest[2]=src.z;
}

void staticLights(IReader* level)
{
    levelLights.clear();
    IReader* chunk=level->open_chunk(fsL_LIGHT_DYNAMIC);
    if (!chunk) return;
    while (chunk->elapsed()>=sizeof(D3DLIGHT9)+4)
    {
        chunk->r_u32();
        D3DLIGHT9 light; chunk->r(&light,sizeof(light));
        if(light.Type==D3DLIGHT_DIRECTIONAL || !_valid(light.Range) || light.Range<=0 ||
           !_valid(light.Position.x) || !_valid(light.Position.y) || !_valid(light.Position.z)) continue;
        FxLight f={};
        CopyMemory(f.pos,&light.Position,12); f.range=light.Range;
        CopyMemory(f.color,&light.Diffuse,12);
        CopyMemory(f.direction,&light.Direction,12);
        f.cosCone=light.Type==D3DLIGHT_SPOT ? _cos(light.Phi*.5f) : -1.f;
        levelLights.push_back(f);
    }
    chunk->close();
}

bool geometry(std::vector<FxTri>& tris, std::vector<unsigned>& atlas)
{
    string_path file;
    if (!FS.exist(file,"$level$","level")) return false;
    IReader* level=FS.r_open(file);
    if (!level) return false;
    staticLights(level);
    IReader* geom=FS.exist(file,"$level$","level.geom") ? FS.r_open(file) : NULL;
    IReader* vertexChunk=geom ? geom->open_chunk(fsL_VB) : NULL;
    IReader* indexChunk=geom ? geom->open_chunk(fsL_IB) : NULL;
    IReader* shaders=level->open_chunk(fsL_SHADERS);
    IReader* visuals=level->open_chunk(fsL_VISUALS);
    std::vector<VertexBuffer> vb;
    std::vector<IndexBuffer> ib;
    bool ok=geom && shaders && visuals && shaders->elapsed()>=4 && buffers(vertexChunk,indexChunk,vb,ib);
    if(ok)
    {
        unsigned n=shaders->r_u32();
        ok=n<=65536;
        if(ok)
        {
            std::vector<Material> materials(n);
            // Thresholds belong to shaders and can differ for one DDS.
            typedef std::pair<std::string,unsigned> TileKey;
            std::map<TileKey,unsigned> tiles;
            std::map<TileKey,std::vector<Material*> > roads;
            std::map<TerrainKey,std::vector<Material*> > terrainColors;
            auto getTile=[&](const char* tex,unsigned ref) {
                auto entry=tiles.emplace(TileKey(tex,ref),~0u);
                if(entry.second) entry.first->second=texture(tex,ref,atlas);
                return entry.first->second;
            };
            atlas.reserve(_min(n,unsigned(kFxMaxTiles))*kFxTilePixels);
            const bool deferred=::Render->get_generation()==IRender_interface::GENERATION_R2;
            for(unsigned k=0;k<n && !shaders->eof();++k)
            {
                string512 name; shaders->r_stringZ(name,sizeof(name));
                xr_strlwr(name);
                char* tex=strchr(name,'/');
                if(!tex) continue;
                *tex++=0;
                char* comma=strchr(tex,','); if(comma) *comma=0;
                Material& m=materials[k];
                m.kind=surface(tex);
                if (has(name,"water")) m.kind=7;
                if ((has(name,"tree") || has(name,"flora")) && m.kind==2) m.kind=1;
                // Both renderers blend wallmarks and light planes without
                // writing depth. R1 still draws solid selflight surfaces.
                m.skip=has(name,"invisible") || has(name,"portal") || has(name,"shadow") || !*tex ||
                    !xr_strcmp(name,"effects\\wallmarkblend") || !xr_strcmp(name,"effects\\lightplanes") ||
                    (deferred && !xr_strcmp(name,"selflight"));
                if(!m.skip)
                {
                    IBlender* blender=Device.Resources ? Device.Resources->_FindBlender(name) : NULL;
                    m.alphaRef=minimumAlpha(name,tex,blender);
                    if(deferred && m.kind==6 && blender) {
                        const CLASS_ID type=blender->getDescription().CLS;
                        if(type==B_DEFAULT || type==B_VERT) m.flags=kFxOpaqueGlass;
                        else if(type==B_DEFAULT_AREF || type==B_VERT_AREF) {
                            const auto* pane=static_cast<CBlender_deffer_aref*>(blender);
                            m.flags=pane->oBlend.value ? kFxThinGlass : kFxOpaqueGlass;
                        }
                    }
                    m.tile=getTile(tex,0);
                    if(m.alphaRef) m.mask=getTile(tex,m.alphaRef);
                    if(m.kind==0 && blender && blender->getDescription().CLS==B_BmmD) {
                        const CBlender_BmmD* terrain=static_cast<CBlender_BmmD*>(blender);
                        const char* detail[]={terrain->oR_Name,terrain->oG_Name,terrain->oB_Name,terrain->oA_Name};
                        TerrainKey color;
                        color.first=tex;
                        LPCSTR nameDetail=NULL;
                        R_constant_setup* setup=NULL;
                        const bool tint=deferred && Device.Resources->_GetDetailTexture(tex,nameDetail,setup);
                        unsigned channels=0;
                        for(unsigned i=0;i<4;++i) {
                            string64 channel;
                            memcpy(channel,detail[i],sizeof(channel));
                            channel[sizeof(channel)-1]=0;
                            xr_strlwr(channel);
                            if(surface(channel)==3) channels|=1u<<i;
                            if(tint) color.second[i]=channel;
                        }
                        if(!m.alphaRef && m.tile!=~0u) terrainColors[color].push_back(&m);
                        // Some road meshes put asphalt in all four channels.
                        // They need neither an atlas mask nor per-hit blending.
                        if(channels==15) m.kind=3;
                        else if(channels && !m.alphaRef && m.tile!=~0u)
                            roads[TileKey(tex,channels)].push_back(&m);
                    }
                }
            }
            // Reserve ordinary colour and cutout tiles before optional terrain masks.
            for(const auto& entry:roads) {
                const std::string mask=entry.first.first+"_mask";
                const unsigned tile=texture(mask.c_str(),0,atlas,entry.first.second);
                for(Material* m:entry.second) m->mask=tile;
            }
            // A 64 px mip averages sunlit paths with several metres of grass.
            // Spend spare atlas space once per shared BmmD blend, after every
            // ordinary tile and mask has its slot. Keep the small mip on failure.
            for(const auto& entry:terrainColors) {
                const unsigned tile=terrainTile(entry.first,atlas);
                if(tile!=~0u) for(Material* m:entry.second) {
                    m->tile=tile;
                    m->flags|=kFxTerrainColor;
                }
            }
            IReader* swi=geom->open_chunk(fsL_SWIS);
            // Vehicles and rocks are stored as trees too. Foliage comes last, so
            // only leaves can fall to the limit. Walk the chunks in file order:
            // open_chunk() would search from the start for each one, in every pass.
            for(unsigned pass=0;pass<kFxGeometryPasses && tris.size()<maxTriangles;++pass)
            {
                u32 id;
                IReader* chunk=visuals->open_chunk_iterator(id);
                while(chunk && tris.size()<maxTriangles)
                {
                    visual(*chunk,vb,ib,materials,swi,tris,pass);
                    chunk=visuals->open_chunk_iterator(id,chunk);
                }
                if(chunk) chunk->close();
            }
            if(swi) swi->close();
        }
    }
    if(visuals) visuals->close();
    if(shaders) shaders->close();
    if(vertexChunk) vertexChunk->close();
    if(indexChunk) indexChunk->close();
    if(geom) FS.r_close(geom);
    FS.r_close(level);
    return ok && !tris.empty();
}

void collision(std::vector<FxTri>& tris)
{
    if (!g_pGameLevel) return;
    CDB::MODEL* model=g_pGameLevel->ObjectSpace.GetStaticModel();
    const CDB::TRI* source=model->get_tris();
    const Fvector* vertices=model->get_verts();
    std::vector<unsigned> material(GMLib.CountMaterial(),~0u);
    for(unsigned i=0;i<material.size();++i)
    {
        const SGameMtl* m=GMLib.GetMaterialByIdx(u16(i));
        unsigned kind=surface(*m->m_Name);
        if(m->Flags.is(SGameMtl::flLiquid)) kind=7;
        if(m->Flags.is(SGameMtl::flPassable) && kind!=7 && kind!=6) continue;
        material[i]=(defaultColor(kind)<<8)|kind;
    }
    for(int i=0;i<model->get_tris_count() && tris.size()<maxTriangles;++i)
    {
        const CDB::TRI& t=source[i];
        if(t.material>=material.size() || material[t.material]==~0u) continue;
        add(tris,vertices[t.verts[0]],vertices[t.verts[1]],vertices[t.verts[2]],material[t.material]);
    }
}

float distance(const float* pos)
{
    Fvector p; p.set(pos[0],pos[1],pos[2]);
    return p.distance_to(Device.vCameraPosition);
}

// The colour of the light at a visible lamp bone, or 0 without a powered one.
unsigned lampTint(const CSrmPuppet& puppet, const FxWorld& world, u16& bone)
{
    CKinematics* model=puppet.renderable.visual->dcast_PKinematics();
    if(!model) return 0;
    if(!world.deferred) {
        if(puppet.m_class!=PC_PHYSICS || model->children.size()!=1) return 0;
        u32 kind=0;
        if(!r1LightCover(Session().Reader().DictString(puppet.m_visual_dict,&kind))) return 0;
    }
    bone=model->LL_BoneID("bone_lamp");
    if(bone>=model->LL_BoneCount() || !model->LL_GetBoneVisible(bone)) return 0;
    Fvector anchor;
    puppet.renderable.xform.transform_tiny(anchor,model->LL_GetTransform(bone).c);
    float position[3];
    vector3(position,anchor);
    return bulbTint(world,position);
}

// A point light is not a visible bulb. Match a powered, visible lamp bone
// to one verified luminous part. Use the mesh's box, not the broad bounds
// of the entire hanging fixture (which often include a long wire).
void findBulb(const CSrmPuppet& puppet, FxWorld& world, unsigned index)
{
    u16 bone;
    const unsigned tint=lampTint(puppet,world,bone);
    if(!tint) return;
    CKinematics* model=puppet.renderable.visual->dcast_PKinematics();
    IRender_Visual* emitter=nullptr;
    for(IRender_Visual* part : model->children) {
        const ref_shader& sh=part->shader;
        if(!sh || !sh->E[0]) continue;
        if(world.deferred) {
            if(!sh->E[0]->flags.bEmissive || !sh->E[4] || !sh->E[4]->passes.size()) continue;
        } else if(!sh->E[0]->passes.size()) continue;
        if(emitter) return; // Several emitting meshes cannot be assigned unambiguously.
        emitter=part;
    }
    if(!emitter) return;

    // Skin the local box into this frame's pose. Approximate a compact
    // cover or tube by a spheroid aligned with its longest dimension.
    Fmatrix pose;
    pose.mul_43(puppet.renderable.xform,model->LL_GetTransform_R(bone));
    const Fbox& bounds=emitter->vis.box;
    Fvector center,half;
    center.add(bounds.min,bounds.max).mul(.5f);
    half.sub(bounds.max,bounds.min).mul(.5f);
    pose.transform_tiny(center);
    const Fvector* axes[]={&pose.i,&pose.j,&pose.k};
    const float size[]={half.x*pose.i.magnitude(),half.y*pose.j.magnitude(),half.z*pose.k.magnitude()};
    unsigned major=size[1]>size[0] ? 1 : 0;
    if(size[2]>size[major]) major=2;
    const float a=size[(major+1)%3], b=size[(major+2)%3];
    if(!_valid(center) || !_valid(half) || !(a>.001f && b>.001f && size[major]<20.f)) return;
    // A flat emissive card cannot be approximated by a solid tube.
    if(a>2*b || b>2*a) return;
    FxBulb& bulb=world.bulbs[index];
    vector3(bulb.center,center);
    bulb.radius=.5f*(a+b);
    Fvector axis;
    axis.normalize(*axes[major]);
    axis.mul(_sqrt(_max(0.f,1.f-bulb.radius/size[major])));
    vector3(bulb.axis,axis);
    bulb.tint=tint;
    world.actors[index].bulb=index+1;
    world.actors[index].shape=model->children.size()==1 ? kFxBulbOnly : kFxEllipsoid;
}

// Puppet playback has already evaluated the recorded bones, including for
// off-camera casters. Fit each bone's local oriented box in that same pose.
// The skinning transform (_R) would apply the inverse bind pose a second time.
bool fitLimb(const Fmatrix& transform, CKinematics& model, const char* name, FxLimb& part, FxActor& actor)
{
    const u16 id=model.LL_BoneID(name);
    if(id>=model.LL_BoneCount() || !model.LL_GetBoneVisible(id)) return false;
    const auto& box=model.LL_GetBox(id);
    Fmatrix joint,local,pose;
    joint.mul_43(transform,model.LL_GetTransform(id));
    box.xform_get(local);
    pose.mul_43(joint,local);
    const Fvector& half=box.m_halfsize;
    if(!_valid(pose) || !_valid(half)) return false;
    const Fvector* axes[]={&pose.i,&pose.j,&pose.k};
    float size[3];
    unsigned major=0;
    for(unsigned k=0;k<3;++k) {
        size[k]=half[k]*axes[k]->magnitude();
        if(!(size[k]>.001f && size[k]<1.f) || _abs(pose.c[k]-actor.center[k])>3.f) return false;
        if(size[k]>size[major]) major=k;
    }

    vector3(part.center,pose.c);
    part.radius=clampr(.5f*(size[(major+1)%3]+size[(major+2)%3]),.028f,.26f);
    // The box reaches the joint at its full width. Extend the rounded
    // ends slightly to keep the silhouette connected when a limb bends.
    const float length=_max(part.radius,1.18f*size[major]);
    Fvector axis;
    axis.normalize(*axes[major]);
    for(unsigned k=0;k<3;++k) {
        const float reach=part.radius+_abs(axis[k])*(length-part.radius);
        actor.extent[k]=_max(actor.extent[k],_abs(part.center[k]-actor.center[k])+reach+.001f);
    }
    axis.mul(_sqrt(1.f-part.radius/length));
    vector3(part.axis,axis);
    return true;
}

bool fitPose(const CSrmPuppet& puppet, FxWorld& world, unsigned index, unsigned pose)
{
    if(puppet.m_class!=PC_ACTOR && puppet.m_class!=PC_STALKER) return false;
    CKinematics* model=puppet.renderable.visual->dcast_PKinematics();
    if(!model || world.actors[index].bulb) return false;
    static const char* const names[]={
        "bip01_pelvis","bip01_spine","bip01_spine1","bip01_head",
        "bip01_l_thigh","bip01_l_calf","bip01_l_foot","bip01_l_clavicle",
        "bip01_l_upperarm","bip01_l_forearm","bip01_l_hand",
        "bip01_r_thigh","bip01_r_calf","bip01_r_foot","bip01_r_clavicle",
        "bip01_r_upperarm","bip01_r_forearm","bip01_r_hand"
    };
    static_assert(sizeof(names)/sizeof(names[0])==kFxMaxLimbs, "pose layout");
    // Unrecognized skeletons or incomplete poses retain their original
    // proxy. Never install a partial pose or keep a pointer across seeks.
    FxActor actor=world.actors[index];
    FxLimb parts[kFxMaxLimbs]={};
    for(unsigned i=0;i<kFxMaxLimbs;++i)
        if(!fitLimb(puppet.renderable.xform,*model,names[i],parts[i],actor)) return false;
    CopyMemory(world.limbs+pose*kFxMaxLimbs,parts,sizeof(parts));
    actor.shape=kFxPoseBase+pose;
    world.actors[index]=actor;
    return true;
}

struct PropSolid
{
    FxLimb limbs[kFxSolidLimbs];
    float reach[3], volume;
    unsigned count; // limbs in use, one for a sphere
};

// The rows of pose are the axes and the centre of the shape in the world. Keep
// the largest solids, sorted by volume. Return false for an unusable shape.
bool addSolid(const Fmatrix& pose, const Fvector& half, u16 type, const FxActor& actor,
              PropSolid (&solids)[kFxMaxSolids], unsigned& count)
{
    if(!_valid(pose) || !_valid(half)) return false;
    const Fvector* rows[]={&pose.i,&pose.j,&pose.k};
    float axes[3][3], sizes[3], center[3], largest=0, smallest=20.f, volume=1;
    vector3(center,pose.c);
    for(unsigned k=0;k<3;++k) {
        vector3(axes[k],*rows[k]);
        sizes[k]=half[k];
        const float scale=rows[k]->magnitude(), size=half[k]*scale;
        if(!(scale>.001f && size>=0.f && size<20.f) || _abs(center[k]-actor.center[k])>20.f) return false;
        largest=_max(largest,size);
        smallest=_min(smallest,size);
        volume*=_max(size,.01f);
    }
    if(largest<.01f) return true; // A bone without a mesh has an empty box.
    // The boxes of the Monolith stand metres outside the rock. No solid prop is
    // as thick as this, and an ellipsoid shades the ground around it better.
    if(smallest>2.f) return false;
    if(type==SBoneShape::stCylinder) volume*=.785f;
    if(type==SBoneShape::stSphere) volume*=.524f;

    PropSolid solid={};
    solid.volume=volume;
    if(type==SBoneShape::stSphere) {
        solid.count=1;
        vector3(solid.limbs[0].center,pose.c);
        solid.limbs[0].radius=largest;
        for(float& reach : solid.reach) reach=largest;
    }
    else {
        solid.count=kFxSolidLimbs;
        solidLimbs(axes,sizes,center,type==SBoneShape::stCylinder,solid.limbs,solid.reach);
    }
    unsigned k=0;
    while(k<count && solids[k].volume>=volume) ++k;
    if(k>=kFxMaxSolids) return true;
    if(count<kFxMaxSolids) ++count;
    for(unsigned j=count-1;j>k;--j) solids[j]=solids[j-1];
    solids[k]=solid;
    return true;
}

// An ellipsoid leaves the corners of a crate open and lets light past a closed
// door. Build props from the shapes that their bones have for the physics.
bool fitProp(const CSrmPuppet& puppet, FxWorld& world, unsigned index, unsigned pose)
{
    if(puppet.m_class==PC_ACTOR || puppet.m_class==PC_STALKER || puppet.m_class==PC_MONSTER ||
       puppet.m_class==PC_CROW || world.actors[index].bulb) return false;
    FxActor actor=world.actors[index];
    PropSolid solids[kFxMaxSolids];
    unsigned count=0;
    const Fmatrix& transform=puppet.renderable.xform;
    Fmatrix joint,local,placed;
    Fvector half;
    local.identity();
    CKinematics* model=puppet.renderable.visual->dcast_PKinematics();
    if(!model) {
        const Fbox& bounds=puppet.renderable.visual->vis.box;
        local.c.add(bounds.min,bounds.max).mul(.5f);
        half.sub(bounds.max,bounds.min).mul(.5f);
        placed.mul_43(transform,local);
        if(!addSolid(placed,half,SBoneShape::stBox,actor,solids,count)) return false;
    }
    else {
        // The light of a fixture sits inside its body. An ellipsoid lets it out as
        // a whole, but one part built from solids would shade the light of another.
        if(model->LL_BoneID("bone_lamp")<model->LL_BoneCount()) return false;
        const u16 bones=model->LL_BoneCount();
        bool shaped=false;
        for(u16 id=0;id<bones && !shaped;++id)
            shaped=model->LL_GetBoneVisible(id) && model->LL_GetData(id).shape.type!=SBoneShape::stNone;
        for(u16 id=0;id<bones;++id) {
            if(!model->LL_GetBoneVisible(id)) continue;
            const SBoneShape& shape=model->LL_GetData(id).shape;
            const u16 type=shaped ? shape.type : u16(SBoneShape::stBox);
            local.identity();
            if(type==SBoneShape::stBox) {
                const Fobb& box=shaped ? shape.box : model->LL_GetBox(id);
                box.xform_get(local);
                half=box.m_halfsize;
            }
            else if(type==SBoneShape::stCylinder) {
                // The physics runs the cylinder along m_direction. m_height is the full length.
                const Fcylinder& cylinder=shape.cylinder;
                if(!_valid(cylinder.m_direction) || cylinder.m_direction.square_magnitude()<1e-6f) return false;
                local.k.normalize(cylinder.m_direction);
                Fvector::generate_orthonormal_basis(local.k,local.i,local.j);
                local.c.set(cylinder.m_center);
                half.set(cylinder.m_radius,cylinder.m_radius,.5f*cylinder.m_height);
            }
            else if(type==SBoneShape::stSphere) {
                local.c.set(shape.sphere.P);
                half.set(shape.sphere.R,shape.sphere.R,shape.sphere.R);
            }
            else continue;
            joint.mul_43(transform,model->LL_GetTransform(id));
            placed.mul_43(joint,local);
            if(!addSolid(placed,half,type,actor,solids,count)) return false;
        }
    }
    if(!count) return false;
    FxLimb parts[kFxMaxLimbs]={};
    unsigned used=0;
    for(unsigned i=0;i<count;++i) {
        const PropSolid& solid=solids[i];
        for(unsigned k=0;k<solid.count;++k) parts[used++]=solid.limbs[k];
        for(unsigned k=0;k<3;++k)
            actor.extent[k]=_max(actor.extent[k],
                _abs(solid.limbs[0].center[k]-actor.center[k])+solid.reach[k]+.001f);
    }
    CopyMemory(world.limbs+pose*kFxMaxLimbs,parts,sizeof(parts));
    actor.shape=kFxPoseBase+pose;
    world.actors[index]=actor;
    return true;
}

unsigned textureColor(CTexture* texture)
{
    // The frame of an animated texture depends on the clock, not on the demo.
    if(!texture || !texture->pSurface || !texture->seqDATA.empty() || !texture->cName.size()) return 0;
    const char* name=*texture->cName;
    const auto known=textureColors.find(name);
    if(known!=textureColors.end()) return known->second;
    unsigned color=0;
    IDirect3DBaseTexture9* surface=texture->surface_get(); // Adds a reference.
    if(surface->GetType()==D3DRTYPE_TEXTURE) {
        IDirect3DTexture9* image=static_cast<IDirect3DTexture9*>(surface);
        const DWORD level=image->GetLevelCount()-1;
        D3DSURFACE_DESC desc;
        D3DLOCKED_RECT rect;
        // Managed textures keep a copy in system memory, so this never waits
        // for the GPU. Larger last levels have no average to offer.
        if(SUCCEEDED(image->GetLevelDesc(level,&desc)) && desc.Pool==D3DPOOL_MANAGED &&
           desc.Width<=4 && desc.Height<=4 && SUCCEEDED(image->LockRect(level,&rect,NULL,D3DLOCK_READONLY)))
        {
            color=effector_dds::averageColor((const u8*)rect.pBits,unsigned(rect.Pitch),
                                             unsigned(desc.Format),desc.Width,desc.Height);
            image->UnlockRect(level);
        }
    }
    surface->Release();
    textureColors.emplace(name,color);
    return color;
}

unsigned shaderColor(const ref_shader& shader)
{
    if(!shader || !shader->E[0] || !shader->E[0]->passes.size()) return 0;
    const ref_pass& pass=shader->E[0]->passes[0];
    if(!pass || !pass->T) return 0;
    // The shader compiler numbers the samplers. Without shaders it is stage 0.
    u32 stage=0;
    if(pass->constants) {
        const ref_constant base=pass->constants->get("s_base");
        if(base) stage=base->samp.index;
    }
    for(const auto& entry : *pass->T)
        if(entry.first==stage) return textureColor(entry.second._get());
    return 0;
}

// Reflections of a body that the picture does not show use this colour.
unsigned bodyColor(const CSrmPuppet& puppet)
{
    IRender_Visual* visual=puppet.renderable.visual;
    CKinematics* model=visual->dcast_PKinematics();
    if(!model) return shaderColor(visual->shader);
    unsigned sum[3]={}, count=0;
    for(IRender_Visual* part : model->children) {
        const unsigned color=shaderColor(part->shader);
        if(!color) continue;
        for(unsigned c=0;c<3;++c) sum[c]+=(color>>(8*c))&255;
        ++count;
    }
    unsigned average=0;
    if(count) for(unsigned c=0;c<3;++c) average|=((sum[c]+count/2)/count)<<(8*c);
    return average;
}

} // namespace effector_world

bool EffectorGeometry(std::vector<FxTri>& tris, std::vector<unsigned>& atlas, unsigned& notes)
{
    using namespace effector_world;
    notes=0;
    levelLights.clear();
    textureColors.clear();
    if(!g_pGameLevel) return false;
    tris.reserve(maxTriangles);
    if(!geometry(tris,atlas)) { tris.clear(); atlas.clear(); collision(tris); notes|=kFxNoteCollision; }
    if(tris.size()==maxTriangles) notes|=kFxNoteLimit;
    Msg("* SRM rays: %u world triangles, %u texture tiles%s",u32(tris.size()),u32(atlas.size()/kFxTilePixels),
        (notes&kFxNoteLimit) ? " (geometry limit reached)" : "");
    unsigned cutoutTriangles=0, cutoutTiles=0;
    bool seen[kFxMaxTiles]={};
    for(size_t i=0;i<tris.size();++i)
    {
        if(!(tris[i].material&kFxCutout)) continue;
        ++cutoutTriangles;
        const unsigned tile=FxMaskTile(tris[i].material);
        if(tile<kFxMaxTiles && !seen[tile]) { seen[tile]=true; ++cutoutTiles; }
    }
    Msg("* SRM rays: %u cutout triangles, %u cutout texture tiles",cutoutTriangles,cutoutTiles);
    return !tris.empty();
}

void EffectorWorld(FxWorld& out, bool reflections)
{
    using namespace effector_world;
    if(!g_pGamePersistent || !Session().WorldShown()) return;
    const CEnvDescriptor& env=g_pGamePersistent->Environment().CurrentEnv;
    Fvector direction; direction.invert(env.sun_dir);
    vector3(out.sunDir,direction);
    vector3(out.sunColor,env.sun_color);
    vector3(out.sky,env.sky_color);
    vector3(out.ambient,env.ambient);
    out.rain=clampr(env.rain_density,0.f,1.f);
    out.deferred=::Render->get_generation()==IRender_interface::GENERATION_R2 ? 1.f : 0.f;

    if(out.deferred) {
        BOOL sun=TRUE;
        float solar=1, hemi=1, ambient=1, lo, hi;
        Console->GetBool("r2_sun",sun);
        Console->GetFloat("r2_sun_lumscale",solar,lo,hi);
        Console->GetFloat("r2_sun_lumscale_hemi",hemi,lo,hi);
        Console->GetFloat("r2_sun_lumscale_amb",ambient,lo,hi);
        applyR2Environment(out,r2_sun_static!=FALSE,sun!=FALSE,solar,hemi,ambient);
    }

    float lightDistances[64];
    const SSrmInterval* iv=Session().Interval();
    if(iv)
    {
        const u64 time=Session().PictureTime();
        for(unsigned i=0;i<iv->lights;++i)
        {
            const SSrmLightTrack& track=iv->light[i];
            SSrmLightSample s;
            if(!Live(track.t0_us,track.t1_us,time) || !LightAt(*iv,track,time,s) ||
               !(s.flags & LIF_ON) || (s.flags & LIF_TYPE)>1 || s.range<=0.f) continue;
            FxLight f={};
            CopyMemory(f.pos,s.pos,12);
            for(unsigned k=0;k<3;++k) f.color[k]=clampr(s.colour[k],0.f,100.f);
            // R2 accumulates spotlights and the six faces of a shadowed
            // point light with a slightly smaller attenuation radius.
            const bool spot=(s.flags & LIF_TYPE)==1;
            f.range=out.deferred && (spot || (s.flags & LIF_SHADOW)) ? .95f*s.range : s.range;
            f.cosCone=-1.f;
            if(spot)
            {
                Fquaternion q; q.set(s.rot[3],s.rot[0],s.rot[1],s.rot[2]);
                Fmatrix rotation; rotation.rotation(q);
                vector3(f.direction,rotation.k);
                f.cosCone=_cos(clampr(s.cone,.01f,deg2rad(120.f))*.5f);
            }
            insertLight(out,f,lightDistances,distance(f.pos));
        }
    }
    BOOL legacy=FALSE;
    if(out.deferred) Console->GetBool("r2_allow_r1_lights",legacy);
    float actorRanks[kFxMaxActors];
    const CSrmPuppet* selected[kFxMaxActors];
    const xr_vector<CSrmPuppet*>& puppets=Puppets().List();
    for(unsigned i=0;i<puppets.size();++i)
    {
        const CSrmPuppet& p=*puppets[i];
        if(!p.m_shown || !p.spatial.node_ptr || p.m_parent || !p.renderable.visual ||
           !(p.m_flags & PUF_CASTS_SHADOW)) continue;
        const Fbox& bounds=p.renderable.visual->vis.box;
        Fvector center,half,extent;
        center.add(bounds.min,bounds.max).mul(.5f);
        half.sub(bounds.max,bounds.min).mul(.5f);
        const Fmatrix& m=p.renderable.xform;
        m.transform_tiny(center);
        extent.set(_abs(m.i.x)*half.x+_abs(m.j.x)*half.y+_abs(m.k.x)*half.z,
                   _abs(m.i.y)*half.x+_abs(m.j.y)*half.y+_abs(m.k.y)*half.z,
                   _abs(m.i.z)*half.x+_abs(m.j.z)*half.y+_abs(m.k.z)*half.z);
        if(!_valid(center) || !_valid(extent) || extent.square_magnitude()>400.f ||
           extent.square_magnitude()<.01f) continue;
        FxActor actor={};
        vector3(actor.center,center); vector3(actor.extent,extent);
        u16 bone;
        const float d=FxActorRank(distance(actor.center),extent.magnitude(),reflections && lampTint(p,out,bone));
        unsigned k=0;
        while(k<out.actorCount && actorRanks[k]<=d) ++k;
        if(k>=kFxMaxActors) continue;
        if(out.actorCount<kFxMaxActors) ++out.actorCount;
        for(unsigned j=out.actorCount-1;j>k;--j)
        {
            out.actors[j]=out.actors[j-1];
            actorRanks[j]=actorRanks[j-1];
            selected[j]=selected[j-1];
        }
        out.actors[k]=actor; actorRanks[k]=d; selected[k]=&p;
    }
    if(reflections && out.lightCount)
        for(unsigned i=0;i<out.actorCount;++i) findBulb(*selected[i],out,i);
    // Reserve room for every selected actor. A camera move must not swap
    // a character between its posed shadow and a solid fallback body.
    unsigned poses=0;
    for(unsigned i=0;i<out.actorCount && poses<kFxMaxPoses;++i)
        if(fitPose(*selected[i],out,i,poses) || fitProp(*selected[i],out,i,poses)) ++poses;
    // The steps above replace the whole shape, so the colour comes last.
    if(reflections)
        for(unsigned i=0;i<out.actorCount;++i) out.actors[i].shape|=bodyColor(*selected[i])<<8;
    selectLevelLights(out,levelLights,legacy!=FALSE,lightDistances,distance);
}

}} // namespace srmd::play
