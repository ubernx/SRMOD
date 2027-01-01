#pragma once
#include <string.h>
#include <initializer_list>

namespace srmd { namespace play { namespace effector_dds {

inline bool nameHas(const char* s, std::initializer_list<const char*> parts)
{
    for(const char* part : parts) if(strstr(s,part)) return true;
    return false;
}

// The class that a stock texture shows, where the usual keyword rules would
// miss it. Leave every other name, and all mod textures, to those rules.
inline int stockSurface(const char* name)
{
    if(!name) return -1;
    // The engine marks strlen and strcmp as deprecated. Take the length of the literal.
    auto starts=[name](const auto& prefix) { return !strncmp(name,prefix,sizeof(prefix)-1); };
    auto is=[name](const auto& text) { return !strncmp(name,text,sizeof(text)); };
    if(is("glas\\glas_dirt")) return 6;
    // Sleepers and ballast fill these track textures. The rail side is mtl_railroad_04_bok.
    if(is("mtl\\mtl_railroad_04") || is("mtl\\mtl_railroad_05")) return 0;
    const bool ground=starts("grnd\\");
    if(ground || starts("ston\\") || starts("crete\\")) {
        if(starts("ston\\ston_beton") || starts("ston\\ston_briks")) return 2;
        if(nameHas(name,{"asphalt","asfalt","road"})) return 3;
        return ground && !nameHas(name,{"concrete","beton"}) ? 0 : 2;
    }
    if(starts("veh\\")) return strstr(name,"wheel") ? 2 : 5;
    if(starts("door\\")) {
        if(is("door\\door_gr01")) return 2; // A whole house entrance.
        return nameHas(name,{"iron","vorota","korob","kotelna","trader","door_gr_iov","door_j02","door_w01"}) ? 5 : 4;
    }
    if(starts("prop\\")) {
        if(starts("prop\\prop_roadborder") || starts("prop\\prop_roadblock")) return 2;
        if(nameHas(name,{"vagon","elec","elek","el_shkaf","barrel","ballon","trainwheel","koleso","prop_safe","lamppost",
            "tubedetails","transformer","waterpump","dangerbox","prop_door7","shitok","prop_vac","mus_kont","grate","reshetka",
            "prop_lep","vishka","prop_trube","benzo","doorbox","zabor_iov"})) return 5;
        if(nameHas(name,{"crate","chair","prop_table","wardrobe","mebel","prop_bed","prop_door_a"})) return 4;
    }
    return -1;
}

// Each 64x64 atlas entry can hold a 256x256 coverage mask. Sixteen
// neighbouring subpixels share one word. Match covered() in the shader.
inline unsigned coverageBit(unsigned pixel,unsigned alphaRef,unsigned x,unsigned y)
{
    return (pixel>>24)>=alphaRef ? 1u<<((y&3)*4+(x&3)) : 0;
}

// BmmD normalizes all four detail weights. Channel bits 0..3 select R,G,B,A.
inline unsigned roadNibble(unsigned pixel,unsigned channels,unsigned index)
{
    const unsigned r=(pixel>>16)&255, g=(pixel>>8)&255, b=pixel&255, a=pixel>>24;
    const unsigned sum=r+g+b+a;
    if(!sum) return 0;
    const unsigned road=(channels&1?r:0)+(channels&2?g:0)+(channels&4?b:0)+(channels&8?a:0);
    return ((road*15+sum/2)/sum)<<((index&7)*4);
}

// Downsample the original terrain and its mask with identical footprints.
// Accumulate pairs of bytes in independent 16-bit lanes.
inline unsigned boxColor(const unsigned* p,unsigned stride)
{
    const unsigned pair=0x00ff00ff;
    const unsigned a=p[0], b=p[1], c=p[stride], d=p[stride+1];
    const unsigned rb=(a&pair)+(b&pair)+(c&pair)+(d&pair)+0x20002;
    const unsigned ag=((a>>8)&pair)+((b>>8)&pair)+((c>>8)&pair)+((d>>8)&pair)+0x20002;
    return ((rb>>2)&pair) | (((ag>>2)&pair)<<8);
}

// R2 multiplies the base by twice the detail sample. A ray texel covers
// many detail texels. Integrate their colour once, before tracing.
struct TerrainTint { unsigned gain[3]; };
inline TerrainTint detailTint(const unsigned* image,unsigned count)
{
    TerrainTint tint={{255,255,255}};
    if(count) for(unsigned c=0;c<3;++c) {
        unsigned sum=0;
        for(unsigned i=0;i<count;++i) sum+=(image[i]>>(8*c))&255;
        tint.gain[c]=(2*sum+count/2)/count;
    }
    return tint;
}

inline unsigned terrainColor(unsigned base,unsigned mask,const TerrainTint* detail)
{
    const unsigned w[]={(mask>>16)&255,(mask>>8)&255,mask&255,mask>>24};
    const unsigned denom=255*(w[0]+w[1]+w[2]+w[3]);
    if(!denom) return base;
    unsigned color=base&0xff000000;
    for(unsigned c=0;c<3;++c) {
        unsigned gain=0;
        for(unsigned j=0;j<4;++j) gain+=w[j]*detail[j].gain[c];
        const unsigned value=(((base>>(8*c))&255)*gain+denom/2)/denom;
        color|=(value<255?value:255)<<(8*c);
    }
    return color;
}

inline unsigned rgb565(unsigned c)
{
    return (((c >> 11) & 31) * 255 / 31 << 16) | (((c >> 5) & 63) * 255 / 63 << 8) | ((c & 31) * 255 / 31);
}

inline unsigned blend(unsigned a, unsigned b, unsigned wa, unsigned wb)
{
    unsigned result = 0;
    for (unsigned shift=0; shift<24; shift+=8)
        result |= ((((a>>shift)&255)*wa + ((b>>shift)&255)*wb)/(wa+wb)) << shift;
    return result;
}

enum { DXT1=0x31545844, DXT3=0x33545844, DXT5=0x35545844 };

// Decode a texel from a complete BC1/2/3 block. Keep the actual alpha for the
// shared tile; only cutout materials interpret it as coverage.
inline unsigned blockTexel(const unsigned char* block, unsigned format, unsigned x, unsigned y)
{
    const unsigned char* p=block+(format==DXT1?0:8);
    const unsigned a=p[0]|(p[1]<<8), b=p[2]|(p[3]<<8);
    const unsigned ca=rgb565(a), cb=rgb565(b);
    const unsigned selector=(p[4+y]>>(x*2))&3;
    unsigned color=0, alpha=255;
    switch(selector)
    {
    case 0: color=ca; break;
    case 1: color=cb; break;
    case 2: color=format==DXT1 && a<=b ? blend(ca,cb,1,1) : blend(ca,cb,2,1); break;
    default: color=format==DXT1 && a<=b ? 0 : blend(ca,cb,1,2); break;
    }
    if(format==DXT1)
        alpha=a<=b && selector==3 ? 0 : 255;
    else if(format==DXT3)
        alpha=((block[y*2+x/2]>>((x&1)*4))&15)*17;
    else if(format==DXT5)
    {
        unsigned long long selectors=0;
        for(unsigned i=0;i<6;++i) selectors|=(unsigned long long)block[2+i]<<(i*8);
        const unsigned index=unsigned(selectors>>((y*4+x)*3))&7;
        const unsigned a0=block[0], a1=block[1];
        if(index==0) alpha=a0;
        else if(index==1) alpha=a1;
        else if(a0>a1) alpha=((8-index)*a0+(index-1)*a1)/7;
        else if(index<6) alpha=((6-index)*a0+(index-1)*a1)/5;
        else alpha=index==6 ? 0 : 255;
    }
    return (alpha<<24)|color;
}

inline unsigned bgrTexel(const unsigned char* p, bool alpha)
{
    return ((alpha?unsigned(p[3]):255u)<<24)|(p[2]<<16)|(p[1]<<8)|p[0];
}

enum { A8R8G8B8=21, X8R8G8B8=22 }; // D3DFORMAT

// Average a last mip level into 0xRRGGBB. Return zero, for unknown, if the
// format is another one or if the chain ends before a single block.
inline unsigned averageColor(const unsigned char* data, unsigned pitch, unsigned format,
                             unsigned width, unsigned height)
{
    const bool rgb=format==A8R8G8B8 || format==X8R8G8B8;
    if(!rgb && format!=DXT1 && format!=DXT3 && format!=DXT5) return 0;
    const unsigned count=width*height;
    if(!data || !count || width>4 || height>4) return 0;
    unsigned sum[3]={};
    for(unsigned y=0;y<height;++y)
        for(unsigned x=0;x<width;++x) {
            const unsigned color=rgb ? bgrTexel(data+y*pitch+x*4,false) : blockTexel(data,format,x,y);
            for(unsigned c=0;c<3;++c) sum[c]+=(color>>(8*c))&255;
        }
    unsigned average=0;
    for(unsigned c=0;c<3;++c) average|=((sum[c]+count/2)/count)<<(8*c);
    return average;
}

}}} // namespace srmd::play::effector_dds
