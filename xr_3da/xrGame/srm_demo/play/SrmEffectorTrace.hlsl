// One lighting integrator, two world-space intersection kernels.
// R2 can supply pre-GI colour, depth and normals for visible diffuse hits.
struct Triangle { float3 a, b, c; uint material; uint3 uv, normal; };
struct Lamp { float3 pos; float range; float3 color; float cosCone; float3 direction; float nearestSq; };
struct Actor { float3 center; uint bulb; float3 invExtent; uint shape; };
struct Bulb { float3 center; float radius; float3 axis; uint tint; };
struct Limb { float3 center; float radius; float3 axis; float pad; };
struct ActorBounds { float4 lo,hi; };
static const uint actorsPerGroup=6;
static const uint maxActors=96, poseBase=2, limbsPerPose=18;
struct Pixel { float4 light, guide, reflection, projected; };
struct Params {
#define SRM_FX(group, key, title, low, high, step, initial, items) float key;
#include "../../../srm_demo/SrmEffectorParams.inl"
#undef SRM_FX
};
cbuffer Frame : register(b0) {
    float3 eye; float sx;
    float3 right; float sy;
    float3 up; float jitterX;
    float3 forward; float jitterY;
    float3 sunDir; float rain;
    float3 sunColor; float deferred;
    float3 sky; float projectHits;
    float3 ambient; float fogNear;
    Lamp lamps[64];
    Actor actors[maxActors];
    Bulb bulbs[maxActors];
    Limb limbs[maxActors*limbsPerPose];
    uint lampCount, actorCount, width, height;
    float4 surfaces[8];
    uint sourceWidth, sourceHeight, subframe; float sourcePad;
    ActorBounds groups[maxActors/actorsPerGroup];
};
cbuffer Strip : register(b1) {
    uint firstRow, mapWidth, mapHeight, cutoutBase;
    uint filterStep, fromScratch;
    float blendAmount;
};
StructuredBuffer<Triangle> triangles : register(t0);
StructuredBuffer<Params> settings : register(t2);
StructuredBuffer<uint> tiles : register(t3);
StructuredBuffer<uint2> opaqueScene : register(t4);
RWStructuredBuffer<uint2> result : register(u0);

float4 unpackHalf4(uint2 bits)
{
    return f16tof32(uint4(bits.x&65535u,bits.x>>16,bits.y&65535u,bits.y>>16));
}
uint2 packHalf4(float4 v)
{
    uint4 bits = f32tof16(clamp(v,-65504.,65504.));
    return bits.xz | (bits.yw << 16);
}
void storePixel(uint index,Pixel dst)
{
    // Row-contiguous half-floats can be copied straight to D3D9. Pack here
    // rather than walking the entire readback three times on the CPU.
    uint plane=width*height;
    result[index]=packHalf4(dst.guide);
    result[index+plane]=packHalf4(dst.light);
    result[index+2*plane]=packHalf4(dst.reflection);
    if (projectHits) result[index+3*plane]=packHalf4(dst.projected);
}

static const uint MISS = 0xffffffffu;
static const uint ACTOR = 0xfffffffeu;
static const float epsilon = 0.001;
struct Hit { float t; uint id; float2 bary; uint highlightPairs; };

// Use the primary mirror direction, including the authored normal, relief
// and any FOV override. Sky projects as a direction at infinity. Zero Z
// keeps the world estimate for off-camera hits. Only R2 can verify a
// moving surface against the full-resolution depth in the compositor.
float4 projectReflection(float3 origin,float3 direction,Hit hit,float rough)
{
    float clarity=1-smoothstep(.22,.52,rough);
    float4 projected=float4(0,0,0,clarity);
    float distance=hit.id==ACTOR ? hit.bary.x : hit.t;
    float3 offset=hit.id==MISS ? direction : (origin-eye)+direction*distance;
    float z=dot(offset,forward);
    if ((hit.id!=ACTOR || deferred) && z>.001 && clarity>0) {
        float2 ndc=float2(dot(offset,right),dot(offset,up))/(float2(sx,sy)*z)+float2(jitterX,jitterY);
        if (all(abs(ndc)<1)) {
            projected.xyz=float3(ndc,hit.id==MISS ? -1 : z);
            // The visible skin lies in front of the middle of a proxy.
            if (hit.id==ACTOR && hit.bary.y<=0) projected.w+=2;
        }
    }
    return projected;
}

float3 inverseDirection(float3 d)
{
    return (2*step(0,d)-1) / max(abs(d), 1e-8);
}
bool slab(float3 origin, float3 inv, float3 lo, float3 hi, float limit, float minT, out float nearT)
{
    float3 a = (lo-origin)*inv, b = (hi-origin)*inv;
    float3 mn = min(a,b), mx = max(a,b);
    nearT = max(max(mn.x,mn.y),mn.z);
    return max(nearT,minT) <= min(limit,min(mx.x,min(mx.y,mx.z)));
}

float2 texcoord(uint packed,uint material)
{
    float unit=(material&(1u<<29)) ? 1./16384. : 1./1024.;
    return float2(int(packed<<16)>>16,int(packed)>>16)*unit;
}
float2 tileUV(Triangle t,float2 bary)
{
    // Interpolate signed UVs before wrapping, including across tile seams.
    return (1-bary.x-bary.y)*texcoord(t.uv.x,t.material) +
           bary.x*texcoord(t.uv.y,t.material) + bary.y*texcoord(t.uv.z,t.material);
}
uint tilePixel(uint tile,int2 p,uint size=64u)
{
    uint mask=size-1;
    return tiles[tile*4096 + (p.y&mask)*size + (p.x&mask)];
}
bool forwardSurface(uint material)
{
    uint kind=material&7u;
    return kind==7u || (kind==6u && !(material&16u));
}
bool covered(Triangle t,float2 bary,bool indirect)
{
    // R2 blended glass has no shadow pass. Several coincident sheets can
    // describe a single pane. Keep its alpha mask for the eye ray only.
    bool transmit=indirect && (t.material&32u);
    // The level loader already applied the shader's alpha reference. One
    // lookup tests 4x finer coverage than the bounce-colour atlas.
    int2 p=int2(floor(tileUV(t,bary)*256));
    uint mask=tilePixel((t.material>>18)&1023u,p>>2);
    return !transmit && (mask & (1u<<((p.y&3)*4+(p.x&3))))!=0;
}
float roadTexel(uint base,int2 p)
{
    uint address=(p.y&1023)*1024+(p.x&1023);
    uint bits=tiles[base+(address>>3)];
    return float((bits>>((address&7u)*4))&15u)/15;
}
float roadCoverage(Triangle t,float2 bary)
{
    // Implicit terrain draws several surfaces on one triangle. Use the
    // base UV for their mask, independent of the detail texture's repeat.
    uint base=((t.material>>18)&1023u)*4096;
    float2 p=tileUV(t,bary)*1024-.5;
    int2 cell=int2(floor(p));
    float2 f=frac(p);
    return lerp(lerp(roadTexel(base,cell),roadTexel(base,cell+int2(1,0)),f.x),
                lerp(roadTexel(base,cell+int2(0,1)),roadTexel(base,cell+1),f.x),f.y);
}

#if USE_DXR
RaytracingAccelerationStructure scene : register(t1);
Hit intersectWorld(float3 o, float3 d, float limit, bool anyHit, float minT = epsilon, bool indirect = false, bool eyeRay = false)
{
    RayDesc ray;
    ray.Origin = o; ray.Direction = d;
    ray.TMin = minT; ray.TMax = limit;
    RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> query;
    uint flags = anyHit ? RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH : RAY_FLAG_NONE;
    if (eyeRay) flags |= RAY_FLAG_CULL_BACK_FACING_TRIANGLES;
    query.TraceRayInline(scene, flags, 255, ray);
    while (query.Proceed()) {
        uint id=cutoutBase+query.CandidatePrimitiveIndex();
        if (covered(triangles[id],query.CandidateTriangleBarycentrics(),indirect))
            query.CommitNonOpaqueTriangleHit();
    }
    Hit h = {limit, MISS, float2(0,0), false};
    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {
        h.id = query.CommittedGeometryIndex()*cutoutBase+query.CommittedPrimitiveIndex();
        h.t = query.CommittedRayT();
        h.bary = query.CommittedTriangleBarycentrics();
    }
    return h;
}
#else
// Depth first layout, high bit marks a leaf. The escape index skips a subtree
// on a box miss, without a per-ray stack or an arbitrary traversal budget.
struct Node { float3 lo; uint escape; float3 hi; uint first; };
StructuredBuffer<Node> nodes : register(t1);
Hit intersectWorld(float3 o, float3 d, float limit, bool anyHit, float minT = epsilon, bool indirect = false, bool eyeRay = false)
{
    Hit h = {limit, MISS, float2(0,0), false};
    float3 inv = inverseDirection(d);
    uint end = nodes[0].escape;
    [loop] for (uint i = 0; i < end;) {
        Node node = nodes[i];
        float t;
        if (!slab(o, inv, node.lo, node.hi, h.t, minT, t)) { i = node.escape; continue; }
        ++i;
        uint count = node.first >> 28;
        uint first = node.first & 0x0fffffffu;
        [loop] for (uint j = first; j < first+count; ++j) {
            Triangle tri = triangles[j];
            float3 e1 = tri.b-tri.a, e2 = tri.c-tri.a;
            float3 p = cross(d,e2), s = o-tri.a, q = cross(s,e1);
            float det = dot(e1,p);
            if (abs(det)<1e-9 || (eyeRay && det<0)) continue;
            float u = dot(s,p)/det, v = dot(d,q)/det;
            t = dot(e2,q)/det;
            if (u>=0 && v>=0 && u+v<=1 && t>minT && t<h.t) {
                [branch] if (tri.material&64u) {
                    if (!covered(tri,float2(u,v),indirect)) continue;
                }
                h.t = t; h.id = j; h.bary = float2(u,v);
                if (anyHit) return h;
            }
        }
    }
    return h;
}
#endif

Hit intersectWorld(float3 o, float3 d, float limit)
{
    return intersectWorld(o,d,limit,false);
}

// The emitting mesh has its own pose and size. Solve in coordinates in
// which its long axis contracts to the same radius as the other two.
float bulbEntry(float3 o, float3 d, Bulb bulb, float2 cone, float limit, inout uint pairs)
{
    float3 q=o-bulb.center;
    q-=bulb.axis*dot(bulb.axis,q);
    d-=bulb.axis*dot(bulb.axis,d);
    float a=dot(d,d);
    float mid=-dot(q,d)/a;
    float3 closest=q+mid*d;
    float r2=dot(closest,closest);
    float gap=bulb.radius*bulb.radius-r2;
    // Include near misses and thin bars in front of the emitter. This
    // bound only requests extra visibility tests, never a luminous hit.
    float radius=bulb.radius+cone.x+cone.y*mid;
    if (cone.y>0 && mid>0 && mid<limit && r2<radius*radius) {
        // A bulb with a radius below one or two pixels can wink out
        // between samples. Spend the extra pairs only on these small glints.
        float pixel=cone.x+(cone.y-.005)*mid;
        pairs=max(pairs,bulb.radius<pixel ? 28u : (bulb.radius<2*pixel ? 16u : 4u));
    }
    return gap>0 ? mid-sqrt(max(0,gap)/a) : 0;
}

// Intersect a posed spheroid in its contracted space. Measure the lateral
// miss at the closest point so a distant thin limb keeps its full radius.
float2 limbInterval(float3 o,float3 d,Limb part)
{
    float3 q=o-part.center;
    q-=part.axis*dot(part.axis,q);
    d-=part.axis*dot(part.axis,d);
    float a=dot(d,d);
    float mid=-dot(q,d)/a;
    float3 closest=q+mid*d;
    float gap=part.radius*part.radius-dot(closest,closest);
    float halfChord=sqrt(max(0,gap)/a);
    return gap>=0 ? float2(mid-halfChord,mid+halfChord) : 0;
}

// A rigid prop stores a solid in three limbs with a negative radius: the
// centre in the first, and one row in each that maps the solid to the unit
// cube. With pad set it is the unit cylinder along the third axis.
float2 solidInterval(float3 o,float3 d,Limb x,float3 y,float3 z)
{
    float3 p=o-x.center;
    float3 q=float3(dot(x.axis,p),dot(y,p),dot(z,p));
    float3 v=float3(dot(x.axis,d),dot(y,d),dot(z,d));
    float3 inv=inverseDirection(v);
    float3 a=(-1-q)*inv, b=(1-q)*inv;
    float3 lo=min(a,b), hi=max(a,b);
    if (x.pad>0) {
        float side=max(dot(v.xy,v.xy),1e-12);
        float mid=-dot(q.xy,v.xy)/side;
        float2 closest=q.xy+mid*v.xy;
        float gap=1-dot(closest,closest);
        float halfChord=sqrt(max(0,gap)/side);
        lo.xy=gap>=0 ? mid-halfChord : 1;
        hi.xy=gap>=0 ? mid+halfChord : 0;
    }
    float2 span=float2(max(max(lo.x,lo.y),lo.z),min(min(hi.x,hi.y),hi.z));
    // The physics shape is a little wider than the mesh, so the floor along
    // its foot starts inside. Block a ray that stays inside for a while, or
    // a bright rim replaces the contact shadow. The skin of the prop itself
    // lies just below a face, and its rays leave sooner. A slanted hull can lie
    // deep inside the box, so a start far from every face stays open.
    if (span.x<=0 && span.y>.3) {
        float3 below=(1-abs(q))*rsqrt(float3(dot(x.axis,x.axis),dot(y,y),dot(z,z)));
        if (x.pad>0) below.xy=(1-length(q.xy))*rsqrt(dot(x.axis,x.axis));
        if (min(min(below.x,below.y),below.z)<.06) span.x=2*epsilon;
    }
    return span.x<=span.y ? span : 0;
}

// Recorded moving bodies contribute occlusion even behind the camera.
// A proxy alone cannot supply a primary material or receive a mirror.
Hit secondary(float3 o, float3 d, float limit, bool anyHit, float minT = epsilon,
              bool toLamp = false, bool mirror = false, float2 cone = 0)
{
    Hit h = intersectWorld(o,d,limit,anyHit,minT,true);
    float worldEnd=h.t;
    uint bodies = anyHit && h.id!=MISS ? 0 : actorCount;
    float3 inv=inverseDirection(d);
    [loop] for (uint first=0; first<bodies; first+=actorsPerGroup) {
        ActorBounds box=groups[first/actorsPerGroup];
        float entry;
        // A thin bar in front of the bulb can stop the central ray while
        // the rest of the pixel sees the light. Expand the group query only
        // for this coverage test. Every actual hit still competes with h.t.
        float margin=box.lo.w*(cone.x+cone.y*limit);
        float end=margin>0 ? limit : h.t;
        if (!slab(o,inv,box.lo.xyz-margin,box.hi.xyz+margin,end,minT,entry)) continue;
        [loop] for (uint i=first; i<min(first+actorsPerGroup,bodies); ++i) {
            Actor obj=actors[i];
            [branch] if (mirror && obj.bulb && (deferred || (obj.shape&255u)==1)) {
                float bulbT=bulbEntry(o,d,bulbs[obj.bulb-1],cone,limit,h.highlightPairs);
                // Compete at the actual entry, even when a wall or another
                // actor lies between the parent proxy and the glowing part.
                if (bulbT>minT) {
                    if (bulbT<h.t) {
                        h.id=ACTOR; h.t=bulbT;
                        h.bary=float2(bulbT,obj.bulb);
                    }
                    continue;
                }
                if ((obj.shape&255u)==1) continue;
            }
            [branch] if ((obj.shape&255u)>=poseBase) {
                // Do not fill the space between arms and torso or between
                // legs with the enclosing box, even on a short shadow ray.
                float3 extent=rcp(obj.invExtent);
                if (!slab(o,inv,obj.center-extent,obj.center+extent,h.t,minT,entry)) continue;
                uint base=((obj.shape&255u)-poseBase)*limbsPerPose;
                [loop] for (uint j=0; j<limbsPerPose; ++j) {
                    Limb part=limbs[base+j];
                    if (part.radius==0) break;
                    float2 span;
                    [branch] if (part.radius<0) {
                        span=solidInterval(o,d,part,limbs[base+j+1].axis,limbs[base+j+2].axis);
                        j+=2;
                    } else span=limbInterval(o,d,part);
                    if (span.x<=minT || span.x>=h.t || (toLamp && span.y>=limit)) continue;
                    h.t=span.x; h.id=ACTOR;
                    if (anyHit) return h;
                    // A solid follows the visible surface, so project its entry.
                    h.bary=float2(part.radius<0 ? span.x : .5*(span.x+min(worldEnd,span.y)),-float(1+i));
                }
                continue;
            }
            float3 q=(o-obj.center)*obj.invExtent, v=d*obj.invExtent;
            float a=dot(v,v), b=dot(q,v), c=dot(q,q)-1;
            float discriminant=b*b-a*c;
            if (c<=0 || b>=0 || discriminant<0) continue;
            float root = sqrt(discriminant);
            float t = (-b-root)/a;
            if (t>minT && t<h.t) {
                // A hanging lamp's bulb is inside its own shadow proxy.
                // Ignore that proxy only on the segment ending inside it.
                // Triangles and proxies in front of the fixture still cast.
                if (toLamp && -b+root>=limit*a) continue;
                // Keep entry distance for occlusion. For a reflected
                // proxy, project halfway through the portion of the ray
                // inside it. Clip against the world, independently of
                // the order in which overlapping proxies were visited.
                if (!anyHit) h.bary=float2(.5*(t+min(worldEnd,(-b+root)/a)),-float(1+i));
                h.t = t; h.id = ACTOR;
                if(anyHit) return h;
            }
        }
    }
    return h;
}
Hit secondary(float3 o, float3 d, float limit)
{
    return secondary(o,d,limit,false);
}
float3 face(Triangle t, float3 d)
{
    float3 n = normalize(cross(t.b-t.a,t.c-t.a));
    return dot(n,d)>0 ? -n : n;
}
float3 vertexNormal(uint packed)
{
    // The encoder rounds zero to 128. Keep axis-aligned normals exact.
    return clamp(float3((packed>>16)&255u,(packed>>8)&255u,packed&255u)-128.,-127.,127.);
}
float3 reflectionNormal(Triangle t,float2 bary,float3 n)
{
    float3 resultNormal=n;
    if (all(t.normal!=0u)) {
        float3 v = (1-bary.x-bary.y)*vertexNormal(t.normal.x)
                 + bary.x*vertexNormal(t.normal.y) + bary.y*vertexNormal(t.normal.z);
        // Account for reversed winding, including mirrored instances.
        // Fade back to the geometric normal on degenerate bevels.
        float alignment=dot(v,n);
        float reliable=smoothstep(.35*127.,.60*127.,abs(alignment));
        resultNormal=normalize(lerp(n,(alignment<0 ? -v : v)/127.,reliable));
    }
    return resultNormal;
}
float3 unpackColor(uint m)
{
    float3 rgb = float3((m>>16)&255,(m>>8)&255,m&255)/255.0;
    return rgb*rgb;
}
uint colorSize(uint material)
{
    return (material&(1u<<28)) ? 512u : 64u;
}
float3 texel(uint tile,int2 p,uint size)
{
    return unpackColor(tilePixel(tile,p,size));
}
float3 sampleTile(Triangle t,float2 bary)
{
    uint payload = (t.material>>8)&1023u;
    uint size = colorSize(t.material);
    float2 p = tileUV(t,bary)*size-.5;
    int2 base = int2(floor(p));
    float2 f = frac(p);
    return lerp(lerp(texel(payload,base,size),texel(payload,base+int2(1,0),size),f.x),
                lerp(texel(payload,base+int2(0,1),size),texel(payload,base+1,size),f.x),f.y);
}
float3 albedo(Triangle t,float2 bary)
{
    float3 color = unpackColor(t.material>>8);
    [branch] if (t.material&128) color = sampleTile(t,bary);
    return color;
}
// Use the local slope of the colour tile for relief. The four corners of
// a bilinear sample give both derivatives. Constant paint stays planar.
float3 surfaceRelief(Triangle t,float2 bary,float3 n,float scale)
{
    float2 du=texcoord(t.uv.y,t.material)-texcoord(t.uv.x,t.material);
    float2 dv=texcoord(t.uv.z,t.material)-texcoord(t.uv.x,t.material);
    float det=du.x*dv.y-du.y*dv.x;
    float3 u=(t.b-t.a)*dv.y-(t.c-t.a)*du.y;
    float3 v=(t.c-t.a)*du.x-(t.b-t.a)*dv.x;
    uint size=colorSize(t.material);
    float2 pos=tileUV(t,bary)*size-.5;
    int2 base=int2(floor(pos));
    float2 f=frac(pos);
    uint tile=(t.material>>8)&1023u;
    float3 luma=float3(.2126,.7152,.0722);
    float a=dot(texel(tile,base,size),luma), b=dot(texel(tile,base+int2(1,0),size),luma);
    float c=dot(texel(tile,base+int2(0,1),size),luma), d=dot(texel(tile,base+1,size),luma);
    float2 slope=float2(lerp(b-a,d-c,f.y),lerp(c-a,d-b,f.x));
    float3 delta=u*(slope.x*rsqrt(max(dot(u,u),1e-10)))+v*(slope.y*rsqrt(max(dot(v,v),1e-10)));
    return (delta-n*dot(n,delta))*(-sign(det)*scale);
}
static const float skyVisibilityRange = 650;
float3 skyLight(float3 d)
{
    return lerp(ambient,sky,saturate(.55+.45*d.y));
}
float3 tangent(float3 n)
{
    return normalize(cross(abs(n.y)<.98 ? float3(0,1,0) : float3(1,0,0),n));
}
float3 sampleLobe(float3 axis, float radius, float phase, uint i, uint count, float radialOffset)
{
    float s,c;
    sincos(phase+i*2.39996323,s,c);
    float r = sqrt(saturate((i+radialOffset)/count))*radius;
    float3 u = tangent(axis);
    return axis*sqrt(saturate(1-r*r)) + r*(u*c+cross(axis,u)*s);
}

// The host keeps the average colour of the body's texture above its shape.
float3 bodyColor(uint i)
{
    uint rgb=actors[i].shape>>8;
    return unpackColor(rgb ? rgb : 0x333333u);
}

// Evaluate direct irradiance at the *secondary* hit. Visibility to the sun and
// replay lamps comes from rays in the same scene, independent of the view.
float3 shadeSurface(float3 o, float3 d, Hit h, float bias, bool worldReflection, float3 skySample, bool second)
{
    Triangle t = triangles[h.id];
    float3 n = face(t,d), p = o+h.t*d+n*bias;
    // The origin already has normal bias. A further millimetre along
    // a shadow ray can skip the adjacent wall at a shared edge.
    float minT = worldReflection ? epsilon : .00001;
    float3 fill = ambient*settings[0].giAmbient;
    float3 lit = worldReflection ? fill : 0;
    float3 environment = sky*(.22*settings[0].giSky);
    // The environment's ambient term already stands in for indirect fill.
    // Propagate actual lamps and daylight again, never this estimate.
    if (!worldReflection && !second) environment += fill;
    // A short bounce range must not make a distant roof disappear.
    environment *= saturate(.35+.65*n.y);
    float3 sunlight=saturate(dot(n,sunDir))*sunColor;
    float3 toSky=float3(0,1,0);
    // Keep zenith samples for narrow light wells. Fold the other half
    // of the cosine samples towards the sky to see under overhangs.
    if (skySample.y>=.5 && any(sky>0)) {
        toSky=sampleLobe(n,1,skySample.x,0,1,skySample.y*2-1);
        toSky.y=abs(toSky.y);
    }
    if (dot(n,toSky)<0) environment=0;
    [branch] if (skySample.z<0) {
        // Mirrors and unfiltered diffuse rays evaluate both sources.
        if (any(environment>0) && secondary(p,toSky,skyVisibilityRange,true,minT).id==MISS) lit+=environment;
        if (any(sunlight>0) && secondary(p,sunDir,skyVisibilityRange,true,minT).id==MISS) lit+=sunlight;
    } else {
        // Spend a single visibility test on daylight. A bright sun may
        // be behind a wall, so even a much dimmer sky needs regular samples.
        const float3 weights=float3(.2126,.7152,.0722);
        float solar=dot(weights,sunlight), overcast=dot(weights,environment);
        float total=solar+overcast;
        if (total>0) {
            float probability=solar<=0 ? 0 : overcast<=0 ? 1 : clamp(solar/total,.25,.75);
            bool sun=skySample.z<probability;
            float3 direction=sun ? sunDir : toSky;
            if (secondary(p,direction,skyVisibilityRange,true,minT).id==MISS)
                lit+=(sun ? sunlight : environment)/(sun ? probability : 1-probability);
        }
    }
    float distanceSq=dot(p-eye,p-eye);
    [loop] for (uint i=0; i<lampCount; ++i) {
        Lamp l = lamps[i];
        if (l.nearestSq>distanceSq) break;
        float3 delta = l.pos-p;
        float dist2 = dot(delta,delta);
        if (dist2>=l.range*l.range || dist2<.0001 || dot(n,delta)<=0) continue;
        float dist = sqrt(dist2);
        float3 L = delta/dist;
        float cone = l.cosCone<0 ? 1 : smoothstep(l.cosCone, min(1.0,l.cosCone+.1),dot(-L,l.direction));
        float a = saturate(1-dist/l.range);
        [branch] if (cone<=0) continue;
        if (secondary(p,L,dist-minT,true,minT,true).id==MISS) {
            // R2's lmodel.h uses a quadratic distance falloff. The
            // reflection atlas stores the square of display colours, so
            // apply its transfer to the attenuated lamp as a whole.
            float attenuation=deferred ? saturate(1-dist2/(l.range*l.range)) : a*a;
            float3 color=l.color*attenuation;
            if (worldReflection && deferred) color*=color;
            lit += color*(cone*saturate(dot(n,L)));
        }
    }
    return albedo(t,h.bary)*lit;
}
float4 capturedSurface(uint2 pixel)
{
    uint2 bits = opaqueScene[pixel.y*sourceWidth+pixel.x];
    return f16tof32(uint4(bits.x&65535u,bits.x>>16,bits.y&65535u,bits.y>>16));
}
float3 capturedNormal(float4 packed)
{
    return normalize(float3(uint3(packed.xyz)&7u)-3.5);
}

// A hit still needs a real world intersection. Reuse the game's lighting
// only on the visible side of the same surface. Fade around silhouettes and
// the screen boundary to avoid a sharp switch as the camera moves.
float4 visibleDiffuse(float3 projected,float3 n)
{
    uint2 size = uint2(sourceWidth,sourceHeight);
    uint2 pixel = min(uint2((projected.xy*float2(.5,-.5)+.5)*size),size-1);
    float4 packed = capturedSurface(pixel);
    float3 viewNormal = float3(dot(n,right),dot(n,up),dot(n,forward));
    uint3 data = uint3(packed.xyz);
    float3 sampledNormal = capturedNormal(packed);
    float alignment = smoothstep(.5,.9,dot(viewNormal,sampledNormal));
    // Compare the captured point to the hit plane at the centre of its
    // texel. At grazing angles a raw depth comparison alone misses floors.
    float2 ndc = (float2(pixel)+.5)/size*float2(2,-2)+float2(-1,1);
    float3 ray = float3((ndc-float2(jitterX,jitterY))*float2(sx,sy),1);
    float3 hitPosition = float3((projected.xy-float2(jitterX,jitterY))*float2(sx,sy),1)*projected.z;
    float facing = smoothstep(.03,.25,-dot(normalize(ray),viewNormal));
    float planeError = abs(dot(ray*packed.w-hitPosition,viewNormal));
    float tolerance = max(.025,.006*projected.z);
    float match = packed.w>0 ? 1-smoothstep(.35,1,planeError/tolerance) : 0;
    match *= 1-smoothstep(.02,.06,abs(packed.w-projected.z)/projected.z);
    float edge = 1-smoothstep(.82,1,max(abs(projected.x),abs(projected.y)));
    float3 rgb = float3(data>>3u)/255.;
    if (settings[0].giSRGB) rgb = pow(rgb,2.2);
    return float4(rgb,edge*match*alignment*facing);
}

bool insideActorBounds(float3 position,float depth)
{
    // The captured depth still includes a little virtual relief and half
    // precision rounding. Expand this receiver test only, never the shapes
    // intersected by the shadow and reflection rays.
    float margin=min(.02,.004+.001*depth);
    [loop] for (uint first=0;first<actorCount;first+=actorsPerGroup) {
        ActorBounds box=groups[first/actorsPerGroup];
        if (any(position<box.lo.xyz-margin) || any(position>box.hi.xyz+margin)) continue;
        [loop] for (uint j=first;j<min(first+actorsPerGroup,actorCount);++j) {
            Actor actor=actors[j];
            if (all((abs(position-actor.center)-margin)*actor.invExtent<=1)) return true;
        }
    }
    return false;
}

// Reciprocal depth varies linearly across the projection of a flat face.
// The two estimates agree even on a steep slope. If a tap falls on the
// other side of a silhouette, take the smaller one-sided slope instead.
float foregroundSlope(float z, float lo, float hi, float span)
{
    float left=z/max(lo,.001)-1;
    float right=1-z/max(hi,.001);
    float side=abs(left)<abs(right) ? left : right;
    float tolerance=max(.006,.010/z); // half precision and residual bump relief
    // On thin trim both taps can hit the backing board. Require support
    // from both sides for slopes steeper than four units per unit across.
    float fallback=abs(side)<min(.20,max(tolerance,4*span)) ? side : 0;
    return abs(left-right)<tolerance+.25*abs(side) ? .5*(left+right) : fallback;
}

float2 foregroundGradient(uint2 pixel, float z, uint2 size, uint radius, float2 span)
{
    uint2 lo=max(pixel,radius)-radius;
    uint2 hi=min(pixel+radius,size-1);
    float l=pixel.x>=radius ? capturedSurface(uint2(lo.x,pixel.y)).w : 0;
    float r=pixel.x+radius<size.x ? capturedSurface(uint2(hi.x,pixel.y)).w : 0;
    float u=pixel.y>=radius ? capturedSurface(uint2(pixel.x,lo.y)).w : 0;
    float d=pixel.y+radius<size.y ? capturedSurface(uint2(pixel.x,hi.y)).w : 0;
    return float2(foregroundSlope(z,l,r,span.x),foregroundSlope(z,d,u,span.y));
}

float3 foregroundNormal(uint2 pixel, float4 packed, float2 xy)
{
    uint2 size=uint2(sourceWidth,sourceHeight);
    float3 n=capturedNormal(packed);
    if (all(size>=5) && min(sx,sy)>0) {
        float2 step=2*float2(sx,sy)/size;
        // Least-squares slope over the two neighbours on each side. A single
        // groove in the normal map must not deflect all rays on a flat face.
        float2 inner=foregroundGradient(pixel,packed.w,size,1,step);
        float2 outer=foregroundGradient(pixel,packed.w,size,2,2*step);
        float2 slope=(inner+2*outer)/(5*step);
        // The unnormalized plane normal has dot(n, float3(xy,1)) == -1.
        n=normalize(float3(slope,-1-dot(slope,xy)));
    }
    return n;
}

// The GI source already contains native R2 depth and normal. A real foreground
// surface inside a recorded puppet's bounds can receive indirect lighting.
// Do not use any of the proxy's analytic shape as receiver geometry.
float4 foregroundReceiver(uint2 id, float3 direction, float staticDistance)
{
    uint2 size=uint2(sourceWidth,sourceHeight);
    uint2 pixel=min(uint2((float2(id)+.5)*size/float2(width,height)),size-1);
    float4 packed=capturedSurface(pixel);
    float staticDepth=staticDistance*dot(direction,forward);
    float4 receiver=0;
    [branch] if (packed.w>.04 && packed.w+max(.065,.012*packed.w)<staticDepth) {
        float2 ndc=(float2(pixel)+.5)/size*float2(2,-2)+float2(-1,1);
        float2 xy=(ndc-float2(jitterX,jitterY))*float2(sx,sy);
        float3 ray=forward+right*xy.x+up*xy.y;
        [branch] if (insideActorBounds(eye+ray*packed.w,packed.w)) {
            float3 n=foregroundNormal(pixel,packed,xy);
            float3 normal=right*n.x+up*n.y+forward*n.z;
            float facing=dot(direction,normal);
            // A grazing plane can span several percent of its depth within a
            // single capture texel. Keep the hit in front of the static map.
            float distance=dot(ray,normal)*packed.w/min(-.025,facing);
            float error=abs(distance*dot(direction,forward)-packed.w);
            if (facing<=-.025 && error<=max(.04,.06*packed.w) && distance<staticDistance)
                receiver=float4(normal,distance);
        }
    }
    return receiver;
}

float3 diffuseRadiance(float3 o,float3 d,Hit h,float bias,float3 skySample,bool second)
{
    float4 visible = 0;
    [branch] if (sourceWidth && !forwardSurface(triangles[h.id].material)) {
        float3 projected = projectReflection(o,d,h,0).xyz;
        [branch] if (projected.z>0)
            visible = visibleDiffuse(projected,face(triangles[h.id],d));
    }
    float3 radiance = visible.rgb;
    [branch] if (visible.w<1)
        radiance = lerp(shadeSurface(o,d,h,bias,false,skySample,second),visible.rgb,visible.w);
    return radiance;
}
float3 incoming(float3 o, float3 d, Hit h, float bias, bool worldReflection)
{
    float3 color = worldReflection ? .16*ambient : 0;
    [branch] if (worldReflection && h.id==ACTOR && h.bary.y<0) color=bodyColor(uint(-h.bary.y)-1)*ambient;
    if (h.id==MISS) color = skyLight(d)*(.55*settings[0].giSky);
    [branch] if (h.id<ACTOR) color = shadeSurface(o,d,h,bias,worldReflection,float3(0,0,-1),false);
    return color;
}
float fadeAt(float z, float farZ) { return 1-smoothstep(.72*farZ,farZ,z); }

// Keep clarity in the low part of W and coverage in steps of two. Both
// survive the half-float transfer. Sign still identifies a lamp highlight.
float4 distantProjection(float3 hit,float coverage,float clarity,bool lamp)
{
    float tag=2*max(1.,round(32*saturate(coverage)))+clarity;
    return float4(hit,lamp ? -tag : tag);
}

// Never let the central ray decide which transfer applies to a whole
// footprint. When a lamp shares it with ordinary surfaces, roll off just
// those surfaces as in reflectedColor, then retain the lamp's full energy.
// No single screen-space projection represents both sides of that edge.
float3 mergeReflection(float3 sum,float weight,float4 emission,inout float4 projected,bool footprint=false)
{
    [branch] if (emission.a>0) {
        projected.w=-max(.001,abs(projected.w));
        float remaining=weight-emission.a;
        if (remaining>weight*.00001) {
            projected.xyz=0;
            float3 other=max(0,sum-emission.rgb);
            float peak=pow(max(0,max(other.r,max(other.g,other.b))/remaining),1/2.2);
            float excess=max(0,peak-.65);
            float scale=1-excess*excess/((excess+.35)*max(.001,peak));
            if (footprint) {
                // A partially covered pixel mixes the two display colours.
                // Averaging a clipped bulb into the dark cage in linear
                // space first makes narrow wires disappear.
                float3 base=pow(max(0,other/remaining),1/2.2)*saturate(scale);
                float3 glow=pow(max(0,emission.rgb/emission.a),1/2.2);
                sum=pow(max(0,lerp(base,glow,emission.a/weight)),2.2)*weight;
            } else sum=emission.rgb+other*pow(saturate(scale),2.2);
        }
    }
    return sum/weight;
}

// Sample opposite points in pairs so the centre of a small glint does
// not move as a function of sample count. Move the origin across the
// local receiver plane as well as turning the ray about the mirror axis.
void sampleHighlight(uint j,uint count,float3 d,float distance,float3 n,float3 rn,
                     float spread,float imageScale,inout float3 start,inout float3 wi)
{
    uint pair=(j-1)/2;
    float s,c;
    sincos(.32+2.39996323*pair+6.2831853*frac(subframe*.60555128),s,c);
    float radius=sqrt((pair+.65)/(count/2));
    float2 offset=float2(c,s)*((j&1u)?radius:-radius);
    // A uniform disc of radius 1/sqrt(3) pixels has the same horizontal
    // and vertical variance as a square pixel.
    float2 pixel=float2(sx/width,sy/height)*(1.15470054*dot(d,forward));
    float3 ray=d+right*(offset.x*pixel.x)+up*(offset.y*pixel.y);
    float facing=dot(ray,n);
    float samples=settings[0].reflSamples;
    float growth=pow(max(1,settings[0].reflIncrement),(2-samples)*(1-radius*radius)/samples);
    float gloss=spread*growth*.32;
    // A user FOV changes only the reflected angular footprint. The point
    // on the receiver plane still follows the actual camera.
    float2 widthXY=sqrt(pixel*pixel*(imageScale*imageScale)+gloss*gloss);
    float3 direction=normalize(wi+reflect(right*(offset.x*widthXY.x)+up*(offset.y*widthXY.y),rn));
    if (facing<-.01 && dot(direction,n)>.005) {
        start+=distance*(ray*(dot(d,n)/facing)-d);
        wi=direction;
    }
}

// Move a sample by an irrational step per sub-frame. Independent steps cover
// the square evenly for any number of sub-frames, and index 0 changes nothing.
float2 turn(float2 u,float2 step) { return frac(u+subframe*step); }

// Each 2x2 neighborhood samples all four angular quadrants in a different
// order. Scramble both the order and the offset. The seed must not depend on
// the film frame, or a still shot would flicker.
// A fixed linear phase ramp makes sparse lit hits line up in diagonal rows.
float2 diffuseStrata(uint2 p)
{
    uint2 cell = p >> 1;
    uint seed = cell.x*0x9e3779b9u + cell.y*0x85ebca6bu;
    seed = (seed^(seed>>16))*0x7feb352du;
    seed = (seed^(seed>>15))*0x846ca68bu;
    seed ^= seed>>16;
    uint quadrant = (p.x&1u) | ((p.y&1u)<<1);
    if (seed&4u) quadrant = ((quadrant&1u)<<1) | (quadrant>>1);
    quadrant ^= seed&3u;
    float offset = float((seed>>(8u+quadrant*6u))&63u)/64;
    // Cover the full disk. Fixed radial midpoints leave a cone along
    // the normal unsampled, even on a large uniform receiver. Use a
    // different slice of the hash than this ray's angular offset.
    uint radial = ((p.x&1u) | ((p.y&1u)<<1)) ^ ((seed>>3)&3u);
    if (seed&32u) radial = ((radial&1u)<<1) | (radial>>1);
    // Rotate by half a stratum so the zero seed starts near the middle.
    uint radialBits=(seed>>(8u+6u*(quadrant^1u)))^32u;
    float jitter=(float(radialBits&63u)+.5)/64;
    return float2(quadrant+offset,radial+jitter)*.25;
}

// For the filtered first bounce, distribute azimuth and squared radius
// over the filter footprint. The two steps put the dominant sampling
// frequencies in the stop bands of the 1- and 3-texel diffuse kernels.
// Flip and transpose within each cell to break up long diagonal patterns.
float2 primaryStrata(uint2 p)
{
    uint2 c=p>>1;
    uint code=c.x*0x85ebca6bu+c.y*0xc2b2ae35u+0x9e3779b9u;
    code=(code^(code>>16))*0x7feb352du;
    if (code&(1u<<17)) p=(p&~1u)|(p.yx&1u);
    p^=uint2((code>>22)&1u,(code>>26)&1u);
    // Orient the radial and azimuth steps independently. Keeping them
    // aligned biases paths that turn back towards the receiving wall.
    float2 q=.5+float(p.x)*float2(-.290937483,-.347994089)+float(p.y)*float2(.471062362,-.145669878);
    return frac(q);
}

// Integrate a posed bulb or tube over a rough lobe. A random ray finds a
// small emitter only by chance, which prints a ring of isolated dots. The
// smooth (1-r^2) lobe has a closed integral along the emitter. Visibility
// comes from eight fixed points on the part inside the lobe.
float4 lampGlow(float3 o,float3 axis,float3 n,float spread,float range)
{
    float4 light=0;
    [loop] for (uint i=0;i<actorCount;++i) {
        Actor obj=actors[i];
        [branch] if (!obj.bulb || !(deferred || (obj.shape&255u)==1)) continue;
        Bulb bulb=bulbs[obj.bulb-1];
        float3 to=bulb.center-o;
        float along=dot(to,axis);
        float3 miss=to-axis*along;
        // The contraction of the long axis also gives the posed length.
        float a2=dot(bulb.axis,bulb.axis);
        float halfLength=bulb.radius/max(.0001,1-a2);
        float r2=bulb.radius*bulb.radius;
        float reach2=1.5*spread*spread*along*along+r2;
        float limit=sqrt(reach2)+halfLength;
        if (along<=bulb.radius || along>range || dot(miss,miss)>=limit*limit) continue;
        float3 u=a2>.0001 ? bulb.axis*rsqrt(a2) : 0;
        float3 dir=u-axis*dot(u,axis);
        float sin2=dot(dir,dir);
        dir=sin2>.0025 ? dir*rsqrt(sin2) : miss*rsqrt(max(1e-8,dot(miss,miss)));
        // Replace the projected ellipse by a strip of the same width and area.
        float extent=.7854*sqrt(r2+(halfLength*halfLength-r2)*sin2);
        float s=dot(miss,dir);
        float d2=max(0,dot(miss,miss)-s*s);
        if (d2>=reach2) continue;
        float chord=sqrt(reach2-d2);
        float lo=max(-chord,s-extent), hi=min(chord,s+extent);
        if (hi<=lo) continue;
        float cover=1.2732395*bulb.radius/(reach2*reach2)*((reach2-d2)*(hi-lo)-(hi*hi*hi-lo*lo*lo)/3);
        float seen=0,total=0;
        float3 side=cross(axis,dir)*(.5*bulb.radius);
        [loop] for (uint k=0;k<8;++k) {
            float q=lerp(lo,hi,(k+.5)/8);
            float weight=max(.0001,reach2-d2-q*q);
            float3 ray=to+dir*(q-s)+((k&1u) ? side : -side);
            float away=length(ray);
            ray/=away;
            total+=weight;
            if (dot(ray,n)>.001 && secondary(o,ray,away-bulb.radius,true,epsilon,true).id==MISS) seen+=weight;
        }
        cover=min(1,cover)*seen/total;
        light+=float4(unpackColor(bulb.tint)*(deferred ? pow(3.,2.2) : 1),1)*cover;
    }
    return light/max(1,light.a);
}

[numthreads(8,4,1)]
void main(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint3 groupPixel : SV_GroupThreadID)
{
    id.y += firstRow;
    // Schedule one pixel of every 2x2 cell per group. This keeps the
    // continuation work coherent without a repeating checkerboard.
    bool filtered=settings[0].giOn && settings[0].giQuality && settings[0].giFilter && width>1 && height>1;
    uint lane=0, seed=0;
    if (filtered) {
        uint2 cell=(group.xy>>1)*uint2(8,4)+groupPixel.xy;
        cell.y+=firstRow>>1;
        seed=cell.x*0x85ebca6bu+cell.y*0xc2b2ae35u;
        seed^=subframe*0x9e3779b9u;
        seed^=seed>>16;
        lane=(group.x&1u)|((group.y&1u)<<1);
        uint slot=(lane^(seed>>14))&3u;
        id.xy=cell*2+uint2(slot&1u,slot>>1);
    }
    if (id.x>=width || id.y>=height) return;
    float2 xy = (float2(id.xy)+.5)/float2(width,height)*float2(2,-2)+float2(-1,1);
    float3 d = normalize(forward+right*((xy.x-jitterX)*sx)+up*((xy.y-jitterY)*sy));
    uint index = id.y*width+id.x;
    Pixel dst = (Pixel)0;
    dst.light.w = 1;
    float3 lobeOrigin=0, lobeAxis=0, lobeNormal=0;
    float lobeSpread=0, lobeExact=0;
    uint lobeHit=0;
    // The game draws no back faces. An eye behind a wall sees through it,
    // so the eye ray must too. All other rays meet both sides.
    // It starts at the near plane of the game (VIEWPORT_NEAR), like the picture.
    Hit h = intersectWorld(eye,d, max(500.0,max(settings[0].giFade,settings[0].reflFade))*1.6,false,.2/dot(d,forward),false,true);
    Triangle t = (Triangle)0;
    [branch] if (h.id!=MISS) t=triangles[h.id];
    uint mat = t.material&7u;
    float4 foreground=0;
    [branch] if (sourceWidth && actorCount && deferred && !forwardSurface(t.material) &&
                 settings[0].giOn && settings[0].giQuality>0 && settings[0].giBounce>0)
        foreground=foregroundReceiver(id.xy,d,h.t);
    bool moving=foreground.w>0;
    if (!moving && h.id==MISS) { storePixel(index,dst); return; }
    float4 surface = surfaces[mat];
    float3 n;
    // Class 8 isolates dynamic receivers from every static filter class.
    // No material was recorded, so never inherit the hidden wall's gloss.
    if (moving) { h.t=foreground.w; n=foreground.xyz; mat=8; surface=0; }
    else n=face(t,d);
    float soil = mat<2 ? 1 : 0;
    [branch] if (!moving && (t.material&8u)) {
        float road=roadCoverage(t,h.bary);
        surface=lerp(surface,surfaces[3],road);
        soil=1-road;
        if (road>=.5) mat=3;
    }
    float z = h.t*dot(d,forward);
    dst.guide = float4(float3(dot(n,right),dot(n,up),dot(n,forward))*(mat+1),forwardSurface(t.material) ? -z : z);
    float3 p = eye+h.t*d;
    float bias = settings[0].giBias*.01;
    float3 o = p+n*bias;
    // Cover the hemisphere over a filter footprint even at low ray counts.
    // The pattern moves with the index of the sub-frame, so the mean of a film
    // frame loses the noise. It repeats in every film frame and in a preview.
    float phase = dot(p,float3(.79,.43,.57));
    uint debug = uint(settings[0].rayDebug);
    float giFade = settings[0].giOn*fadeAt(z,settings[0].giFade);
    float refWeight = settings[0].reflOn*fadeAt(z,settings[0].reflFade);
    uint specQ = uint(settings[0].giSpecQuality);
    // One specular owner for the whole depth range. Never start a second
    // lobe exactly where the world reflection finishes fading out.
    bool worldSpecular = settings[0].reflOn && settings[0].reflStrength>0;
    bool giSpecular = !worldSpecular && giFade>0 && specQ>0;
    if (!worldSpecular) refWeight=0;
    // Inspection displays a single signal. Wetness can still show the
    // exposed surface outside the distance at which reflections fade.
    bool specular = (refWeight>0 || giSpecular) && (debug==0 || debug==2);
    bool inspectWet = debug==4 && (settings[0].reflOn || specQ);
    float wet = 0;
    if ((specular || inspectWet) && surface.w>0 && rain>0 && settings[0].reflRain>0 && n.y>.12) {
        if (intersectWorld(o,float3(0,1,0),400,true).id==MISS)
            wet = saturate(rain*settings[0].reflRain)*smoothstep(.12,.85,n.y);
    }
    float strength = saturate(surface.x+wet*surface.w);
    float rough = lerp(surface.z,.065,wet);
    // Dry rough materials have very little coherent specular reflection.
    // Even at grazing angles the broad lobe on soil/foliage is subdued.
    float smoothResponse = lerp(1, max(.035,(1-rough)*(1-rough)), mat<5 ? 1 : .25);
    smoothResponse *= lerp(1,lerp(.20,.75,wet),soil);
    strength *= smoothResponse;
    float range = settings[0].rayRange;
    bool diffuse = debug<=1 || debug==6 || debug==7;
    if (diffuse && giFade>0 && settings[0].giQuality>0 &&
        ((debug!=7 && settings[0].giBounce>0) || settings[0].giAO>0)) {
        uint count = 1u << (uint(settings[0].giQuality)-1);
        float radius = max(.25, settings[0].giRadius);
        float reach = settings[0].giBounce>0 ? lerp(1.7*radius,range,settings[0].giExtend) : 2.8;
        float limit = min(range,max(3.,reach));
        float3 bounce = 0;
        float occ = 0;
        float2 strata = turn(filtered ? primaryStrata(id.xy) : diffuseStrata(id.xy),float2(.7548776662,.5698402910));
        float diffusePhase = phase+6.2831853*strata.x;
        // Medium keeps both contact probes and traces five full paths
        // per 2x2 cell. The first path must cover the whole disk even
        // when the second probe will only be used for contact shadow.
        uint paths=filtered && count==2 && lane<3 ? 1 : count;
        uint continuations=count<4 ? (lane==0 ? 1 : 0) : count/4;
        uint startRay=(seed>>19)&(count-1);
        if (filtered && count==2) {
            startRay=0;
            // sampleLobe divides by two. This gives squared radii u and
            // 1-u, with the same first direction as the Low preview.
            strata.y*=2;
        }
        float selector=float(((seed>>6)^(seed>>19))&1023u)*(1./1024.);
        [loop] for (uint j=0; j<count; ++j) {
            uint i=(startRay+j)&(count-1);
            bool contactOnly=j>=paths;
            if (contactOnly && settings[0].giAO<=0) break;
            // Complement paired offsets to keep the mean squared radius fixed.
            float radialOffset = (i&1u) ? 1-strata.y : strata.y;
            float3 wi = sampleLobe(n,1,diffusePhase,i,count,radialOffset);
            float3 origin=o, throughput=1;
            [loop] for (uint depth=0;depth<2;++depth) {
                Hit b=secondary(origin,wi,contactOnly ? min(2.8,limit) : limit);
                if (b.id==MISS) break;
                // Only a first hit can cast a contact shadow on the receiver.
                if (!depth) occ += 1-smoothstep(.12,2.8,b.t);
                if (contactOnly || debug==7 || b.id>=ACTOR || settings[0].giBounce<=0) break;
                float relative=b.t/radius;
                float local=(1-smoothstep(.85,1.7,relative))/(1+relative*relative);
                float remote=(1-smoothstep(.75*range,range,b.t))/(1+.5*relative);
                throughput*=lerp(local,max(local,remote),settings[0].giExtend);
                if (!any(throughput>0)) break;
                float2 s=turn(diffuseStrata(id.yx+uint2(131+13*i,317+37*i)+depth*uint2(79,227)),float2(.73205081,.23606798));
                float choice=frac(subframe*.41421356+selector+.25*lane+float(j)/paths+.61803399*depth);
                float3 skySample=float3(s.x*6.2831853+phase,frac(s.y+.618*i),filtered ? choice : -1);
                bounce+=throughput*diffuseRadiance(origin,wi,b,bias,skySample,depth>0);
                if (depth || (filtered && j>=continuations)) break;
                // Low and Medium continue one single-path pixel per cell.
                // High and Ultra continue a quarter of each pixel's paths.
                // In both cases the second bounce has a 1/4 probability.
                Triangle hit=triangles[b.id];
                float3 paint=albedo(hit,b.bary);
                float gain=4;
                if (!filtered) {
                    // Bound single-pixel energy on bright unfiltered paint.
                    float count4=max(1,ceil(4*max(paint.r,max(paint.g,paint.b))));
                    if (float((id.x+2*id.y+i+subframe)&3u)>=count4) break;
                    gain=4/count4;
                }
                throughput*=paint*gain;
                float3 normal=face(hit,wi);
                origin+=b.t*wi+bias*normal;
                float2 u=turn(diffuseStrata(id.xy*17+uint2(43,83)*(i+1)),float2(.64575131,.31662479));
                wi=sampleLobe(normal,1,u.x*6.2831853,0,1,frac(u.y+.41*i));
            }
        }
        // Leave this unclamped. A clamp here would act on the noise of each
        // pixel, and the filtered mean would depend on the number of rays.
        // The compositor clamps after the filters.
        dst.light.w = 1-occ/count*settings[0].giAO*.4*giFade;
        // Incoming irradiance is independent of the primary albedo. The
        // compositor modulates it by the actual rasterized receiver's color.
        dst.light.xyz = bounce*(.26*settings[0].giBounce*giFade/paths);
    }
    if (strength>0 && specular) {
        float3 rn = n;
        if (worldSpecular) {
            // Only steer specular rays with the authored shading normal.
            // Keep GI, wetness, the surface guide and ray bias geometric.
            rn = reflectionNormal(t,h.bary,n);
            // Weathered receivers show a distinct image only up close and
            // looking along the plane. Use the camera-to-plane distance,
            // so turning alongside a wall doesn't cut the reflection off.
            // Wet surfaces, glass, water and explicit mirrors keep their range.
            float facing=saturate(-dot(d,rn));
            if (mat<6) {
                float grazing=1-smoothstep(.22,.85,facing);
                float nearPlane=1-smoothstep(.5,2.4,h.t*facing);
                // A floor is always a standing eye height away. Keep its
                // share there while the eye rises in a jump or on a step.
                nearPlane=max(nearPlane,.31*smoothstep(.7,.95,rn.y)*(1-smoothstep(3,6,h.t*facing)));
                float weathered=smoothstep(.02,.20,rough)*(1-wet);
                refWeight *= lerp(1,nearPlane*grazing,weathered);
                if (mat==5) refWeight *= 1-.95*smoothstep(.22,.96,rough);
            }
            // Only water has waves. Do no material reads for rejected rays.
            [branch] if (refWeight*strength*settings[0].reflStrength>.002 && settings[0].reflRelief>0) {
                float scale=settings[0].reflScale;
                if (mat==7) {
                    float3 coord=p*(.8+12*scale);
                    rn=normalize(rn+sin(coord.zxy*1.7+coord.yzx)*cos(coord.xyz)*(settings[0].reflRelief*.16));
                } else if ((t.material&128) && rough>0) {
                    rn=normalize(rn+surfaceRelief(t,h.bary,rn,scale)*rough*settings[0].reflRelief);
                }
            }
        }
        float3 incident = d;
        float imageScale=1;
        if (refWeight>0 && settings[0].reflFov>0) {
            float scale = tan(settings[0].reflFov*.008726646)/sy;
            incident = normalize(forward+scale*(d/dot(d,forward)-forward));
            imageScale=scale*dot(incident,forward)/dot(d,forward);
        }
        float3 axis = reflect(incident,rn);
        // Keep the ray above the physical face at grazing angles. A hard
        // switch back to the facet normal cuts a seam into curved metal.
        float below = max(0,.001-dot(axis,n));
        if (worldSpecular && below>0) axis=normalize(axis+n*below);
        float exponent = .2*surface.y*settings[0].reflFresnel;
        float f0 = mat==5 ? .68 : lerp(.045,.1,wet);
        if (mat==5 && worldSpecular) f0=lerp(1,.68,smoothstep(0,.22,rough));
        if(mat==6 || mat==7) f0 = .12;
        float fresnel = lerp(f0,1.,pow(saturate(1+dot(d,rn)),exponent));
        if (worldSpecular && mat<6) {
            // A clear film returns more of the image as the eye approaches
            // the horizon. Keep dry wall attenuation and the range gate,
            // including the material and global intensity zero points.
            float film=smoothstep(.70,.98,n.y)*(1-smoothstep(.22,.52,rough));
            float edge=film*(1-smoothstep(.20,.65,saturate(-dot(d,rn))));
            strength=lerp(strength,min(2*strength,1),edge);
        }
        float weight = saturate(strength*fresnel*(worldSpecular ? refWeight*settings[0].reflStrength : giFade*settings[0].giSpec));
        if (weight>.002) {
            float spread = refWeight>0 ? rough*rough*rough*settings[0].reflJitter : max(rough*rough*.5,settings[0].giRough*settings[0].giRough);
            uint count = refWeight>0 ? uint(settings[0].reflSamples) : (1u<<(max(specQ,1u)-1));
            if (spread<.0001) count=1;
            // Preserve the exact mirror ray, with remaining samples stratified
            // over the coherent rough lobe instead of independent noisy directions.
            float3 color = 0;
            float4 emission = 0;
            bool footprint = false;
            // Wider lobes integrate known emitters instead of hitting them.
            bool glossy = worldSpecular && refWeight>0 && count>1 && spread>=.01;
            uint clearSky = 0, distant = 0;
            float3 distantHit = 0;
            // The diffuse bias is centimetres wide. Offsetting a mirror by
            // that much shifts reflected edges and opens cracks at seams.
            float3 origin = refWeight>0 ? p+n*min(bias,.002) : o;
            float pixelScale=2*max(sx/width,sy/height);
            float2 cone=float2(pixelScale*h.t,pixelScale*imageScale+.005);
            if (!worldSpecular || count<=1 || spread>=.01) cone=0;
            [loop] for (uint j=0; j<count; ++j) {
                float3 start = origin;
                float3 wi = axis;
                if(footprint) {
                    sampleHighlight(j,count,d,h.t,n,rn,spread,imageScale,start,wi);
                } else if(j>0) {
                    float radius = spread;
                    if(refWeight>0)
                        radius *= pow(max(1,settings[0].reflIncrement), (float(j)+1-count)/count);
                    float rotation = frac(52.982*frac(dot(id.xy,float2(.06711056,.00583715))));
                    // Different quadrants in adjacent cells prevent a second
                    // displaced copy of every edge with the default two rays.
                    float angle=(refWeight>0 ? 6.2831853*diffuseStrata(id.xy).x : phase+.35*rotation)+
                                6.2831853*frac(subframe*.60555128);
                    wi = sampleLobe(axis,radius,angle,j-1,count-1,.5);
                    if (dot(wi,n)<.001) wi = axis;
                }
                Hit reflected = secondary(start,wi,range,false,epsilon,false,worldSpecular,j==0 ? cone : 0);
                // Reserve subpixel rays for coherent glossy reflections near
                // an actual emitter. Single-ray and zero-jitter modes stay exact.
                if (!j && reflected.highlightPairs) {
                    footprint=true;
                    count=1+2*(reflected.highlightPairs+count);
                }
                // A short ray ending indoors isn't a sky sample. Reject it
                // before either the world colour or screen projection is used.
                [branch] if (reflected.id==MISS && range<skyVisibilityRange) {
                    // Across a landscape the same visibility query can also
                    // give us the length of the air column. Respect the ray
                    // distance: no material shading or lighting past it.
                    bool haze=projectHits && fogNear>0 && rough<.52;
                    Hit farHit=secondary(start,wi,skyVisibilityRange,!haze,range-epsilon);
                    if (farHit.id!=MISS) {
                        [branch] if (haze) {
                            float3 offset=(start-eye)+wi*farHit.t;
                            float distance=length(offset);
                            float depth=deferred ? distance : dot(offset,forward);
                            if (depth>fogNear) {
                                // Keep one actual direction even when a
                                // nearer object covered the central ray.
                                if (!distant) {
                                    float2 uv=.5+.5*offset.xz/max(distance+offset.y,.0001*distance);
                                    if(offset.y<-.9999*distance) uv=float2(128,.5);
                                    distantHit=float3(uv,-3-depth);
                                }
                                ++distant;
                            }
                        }
                        continue;
                    }
                }
                if (j==0 && projectHits) {
                    dst.projected=projectReflection(origin,wi,reflected,rough);
                    // Opposite sides of a thin wall can have identical
                    // camera depths and entirely different illumination.
                    [branch] if (dst.projected.z>0 && reflected.id<ACTOR) {
                        float3 offset=(origin-eye)+wi*reflected.t;
                        if (dot(face(triangles[reflected.id],wi),offset)>=0) dst.projected.xyz=0;
                    }
                }
                float3 sampleColor = incoming(start,wi,reflected,bias,worldSpecular);
                [branch] if (reflected.id==ACTOR && reflected.bary.y>0) {
                    // R1 displays its shaded image directly. R2 also keeps
                    // the highlight buffer with a display ceiling of three.
                    sampleColor=unpackColor(bulbs[uint(reflected.bary.y)-1].tint)*(deferred ? pow(3.,2.2) : 1);
                    // Rays of a wide lobe leave the emitters to lampGlow.
                    if (glossy) {
                        if (!j) lobeHit=uint(reflected.bary.y);
                        sampleColor=j ? color/max(1,j) : .16*ambient;
                    } else emission+=float4(sampleColor,1);
                }
                if(reflected.id==MISS) {
                    ++clearSky;
                    sampleColor *= lerp(1,.17,rough);
                }
                color += sampleColor;
            }
            // A single screen lookup cannot represent both sky and a wire.
            // Keep the integrated fallback and mark just the part of it the
            // compositor can replace from the current weather cubemaps.
            if (projectHits && clearSky) {
                if (clearSky!=count) {
                    dst.projected.xyz=0;
                    if (rough<.52 && axis.y>=0 && !emission.a)
                        dst.projected=float4(.5+.5*axis.xz/(1+axis.y),-2.-float(clearSky)/count,1-rough);
                } else {
                    if (dst.projected.w>0 && dst.projected.z==0 && axis.y>=0)
                        dst.projected.xyz=float3(.5+.5*axis.xz/(1+axis.y),-2);
                    // Before reduction, preserve smoothness even on clear
                    // sky. Other subpixels may still hit a foreground object.
                    if (dst.projected.z<0 && (width!=mapWidth || height!=mapHeight))
                        dst.projected.w=1-rough;
                }
            }
            dst.reflection = float4(mergeReflection(color,count,emission,dst.projected,footprint),weight);
            if (glossy) {
                lobeOrigin=origin; lobeAxis=axis; lobeNormal=n; lobeSpread=spread;
                lobeExact=(1-smoothstep(.22,.52,rough))/count;
            }
            if (distant)
                dst.projected=distantProjection(distantHit,float(distant)/count,1-smoothstep(.22,.52,rough),emission.a>0);
        }
    }
    if (debug==1) dst.light.rgb = sqrt(saturate(dst.light.rgb + .35*saturate(dst.light.w)));
    if (debug==2) dst.light.rgb = sqrt(saturate(dst.reflection.rgb*dst.reflection.w));
    if (debug==3) dst.light.rgb = .5+.45*cos(float3(1,2,3)*mat+float3(2,0,4));
    if (debug==4) dst.light.rgb = float3(0,.65,1)*wet;
    if (debug==5) dst.light.rgb = 1/(1+z*.05);
    if (debug==6) dst.light.rgb = sqrt(saturate(dst.light.rgb));
    if (debug==7) dst.light.rgb = saturate(dst.light.w);
    storePixel(index,dst);
    // Add the lamps of a rough lobe last. Nothing of the ray loops above is
    // live here, so the extra code does not slow down pixels without lamps.
    [branch] if (lobeSpread>0) {
        // The exact mirror ray keeps its share while the surface is still
        // clear, then hands it to the lobe.
        float4 glow=lampGlow(lobeOrigin,lobeAxis,lobeNormal,lobeSpread,settings[0].rayRange)*(1-lobeExact);
        if (lobeHit) glow+=float4(unpackColor(bulbs[lobeHit-1].tint)*(deferred ? pow(3.,2.2) : 1),1)*lobeExact;
        [branch] if (glow.a>0) {
            uint at=index+2*width*height;
            float4 plate=unpackHalf4(result[at]);
            float peak=pow(max(0,max(plate.r,max(plate.g,plate.b))),1/2.2);
            float excess=max(0,peak-.65);
            plate.rgb*=pow(saturate(1-excess*excess/((excess+.35)*max(.001,peak))),2.2);
            plate.rgb=plate.rgb*(1-glow.a)+glow.rgb;
            result[at]=packHalf4(plate);
            if (debug==2) result[index+width*height]=packHalf4(float4(sqrt(saturate(plate.rgb*plate.a)),1));
            // One lookup in the picture cannot stand for lamp and wall.
            [branch] if (projectHits) {
                float4 hit=unpackHalf4(result[at+width*height]);
                result[at+width*height]=packHalf4(float4(hit.z<-3 ? hit.xyz : 0,-max(.001,abs(hit.w))));
            }
        }
    }
}

// Position along a view-space ray at unit view-space Z. Match the traced
// projection (including jitter) when comparing or projecting receiver planes.
float3 viewRay(float2 pixel)
{
    float2 xy = pixel/float2(width,height)*float2(2,-2)+float2(-1,1);
    return float3((xy-float2(jitterX,jitterY))*float2(sx,sy),1);
}

[numthreads(8,8,1)]
void resolve(uint3 id : SV_DispatchThreadID)
{
    if (id.x>=mapWidth || id.y>=mapHeight) return;
    uint2 sourceSize = uint2(width,height), mapSize = uint2(mapWidth,mapHeight);
    // Integer coordinates with denominator mapSize give exact pixel overlap,
    // including the fractional edge samples of non-integer scale ratios.
    uint2 lo = id.xy*sourceSize, hi = (id.xy+1)*sourceSize;
    uint2 first = lo/mapSize, last = (hi+mapSize-1)/mapSize;
    uint2 center = (lo+hi)/(2*mapSize);
    uint plane = width*height, mapPlane = mapWidth*mapHeight;
    uint representative = center.y*width+center.x;
    float4 guide = unpackHalf4(result[representative]);
    float4 projected = 0;
    if (projectHits) projected=unpackHalf4(result[representative+3*plane]);
    float4 light = float4(0,0,0,1), reflection = 0;
    if (guide.w!=0) {
        float material = round(length(guide.xyz));
        float3 n = normalize(guide.xyz);
        float3 centerRay = viewRay(float2(center)+.5);
        float3 position = centerRay*abs(guide.w);
        float tolerance = max(.01,abs(guide.w)*.003);
        float total = 0;
        float4 targetSum = 0;
        float4 emission = 0;
        bool skyCenter = projected.z<0 && projected.z>=-3;
        float4 openSky=0;
        float4 air=0;
        float airClarity=0;
        bool mixedSky = skyCenter && projected.z<-2;
        bool continuous = projected.z!=0;
        light = 0;
        [loop] for (uint y=first.y;y<last.y;++y) {
            [loop] for (uint x=first.x;x<last.x;++x) {
                uint index = y*width+x;
                float4 other = unpackHalf4(result[index]);
                if (other.w==0 || (other.w<0)!=(guide.w<0) ||
                    round(length(other.xyz))!=material) continue;
                if (dot(n,normalize(other.xyz))<.96) continue;
                float3 otherPosition = viewRay(float2(x,y)+.5)*abs(other.w);
                if (abs(dot(n,otherPosition-position))>tolerance) continue;
                uint2 p = uint2(x,y)*mapSize;
                uint2 overlap = min(hi,p+mapSize)-max(lo,p);
                float weight = float(overlap.x)*float(overlap.y);
                light += unpackHalf4(result[index+plane])*weight;
                float4 refl = unpackHalf4(result[index+2*plane]);
                float4 contribution=float4(refl.rgb*refl.a,refl.a)*weight;
                reflection.a += contribution.a;
                if (projectHits) {
                    float4 target=unpackHalf4(result[index+3*plane]);
                    [branch] if (target.w<0)
                        emission+=float4(pow(max(0,refl.rgb),1/2.2),1)*contribution.a;
                    else reflection.rgb+=contribution.rgb;
                    bool skyTap=target.z<0 && target.z>=-3;
                    mixedSky=mixedSky || (refl.a>0 && (skyCenter!=skyTap || (skyTap && target.z<-2)));
                    if (skyTap) {
                        float2 uv=target.xy;
                        float area=target.z<-2 ? -2-target.z : 1;
                        if (target.z==-1) {
                            float2 xy=(target.xy-float2(jitterX,jitterY))*float2(sx,sy);
                            float3 d=normalize(forward+right*xy.x+up*xy.y);
                            if (d.y<0) area=0;
                            uv=.5+.5*d.xz/(1+max(d.y,0));
                        }
                        openSky+=float4(uv,target.w,1)*(area*contribution.a);
                    }
                    if (target.z<-3) {
                        float coverage=floor(abs(target.w)*.5)*(1./32.)*contribution.a;
                        air+=float4(target.xyz,1)*coverage;
                        airClarity+=2*frac(abs(target.w)*.5)*coverage;
                    }
                    continuous=continuous && (target.w<0)==(projected.w<0) &&
                        (target.w>=2)==(projected.w>=2) &&
                        abs(target.z-projected.z)<abs(projected.z)*.015 &&
                        all(abs(target.xy-projected.xy)*mapSize<4);
                    targetSum+=target*weight;
                } else reflection.rgb+=contribution.rgb;
                total += weight;
            }
        }
        // The representative sample is always within the footprint. Its
        // projected plane depth aligns the guide with the resolved pixel center.
        float denom = dot(n,viewRay(float2(lo+hi)/(2*float2(mapSize))));
        if (abs(denom)>1e-5) {
            float z = dot(n,position)/denom;
            if (z>abs(guide.w)*.5 && z<abs(guide.w)*2)
                guide.w = guide.w<0 ? -z : z;
        }
        light /= total;
        // Center the projected footprint for a continuous reflected face.
        // At silhouettes retain one real hit instead of mixing positions.
        if (mixedSky) {
            projected.xyz=0;
            if (openSky.w>=reflection.a/512 && openSky.w>0 && !emission.a)
                projected=float4(openSky.xy/openSky.w,-2.-saturate(openSky.w/reflection.a),openSky.z/openSky.w);
        } else {
            if (continuous) projected=targetSum/total;
            if (skyCenter) projected.w=1-smoothstep(.22,.52,1-projected.w);
        }
        // Combine the visible area of the lamp across subpixels in
        // the same domain as the coverage of its adaptive samples.
        [branch] if (emission.a>0) {
            emission.rgb=pow(max(0,emission.rgb/emission.a),2.2)*emission.a;
            reflection.rgb=mergeReflection(reflection.rgb+emission.rgb,reflection.a,emission,projected,true);
        } else if (reflection.a>0) reflection.rgb/=reflection.a;
        if (air.w>0)
            projected=distantProjection(air.xyz/air.w,air.w/reflection.a,airClarity/air.w,emission.a>0);
        reflection.a /= total;
    }
    uint index = (projectHits?4:3)*plane+id.y*mapWidth+id.x;
    result[index]=packHalf4(guide);
    result[index+mapPlane]=packHalf4(light);
    result[index+2*mapPlane]=packHalf4(reflection);
    if (projectHits) result[index+3*mapPlane]=packHalf4(projected);
}

// An 8x8 output tile with a two-texel halo. Decode each packed input once
// and reuse its view-space position and material/normal in nearby filters.
groupshared float4 denoiseGuide[144];
groupshared float3 denoisePosition[144];
groupshared float4 denoiseLight[144];
groupshared float denoiseNoise[144];
static const float binomial[5] = {1,4,6,4,1};
// The first kernel has equal weight on all three residue classes sampled
// by the wide pass. Its triangular weights also interpolate between those
// taps smoothly, suppressing the three-texel pattern on flat surfaces.
static const float diffuseKernel[5] = {1,2,3,2,1};
static const float wideDiffuseKernel[5] = {3,4,4,4,3};

// Separate entry points keep the optional work out of the usual two passes.
void filterTile(uint3 group,uint3 local,uint lane,bool blending)
{
    uint mapPlane = mapWidth*mapHeight;
    uint planes = projectHits?4:3;
    uint base = (width!=mapWidth || height!=mapHeight) ? planes*width*height : 0;
    // Interleave groups at wider strides. Each group still loads only a
    // 12x12 tile. Successive passes alternate light and scratch planes.
    bool wide = !blending && filterStep>1;
    // The two denoise passes leave the variance of the raw paths for the
    // blend passes in one more plane: X after the first pass, Y after both.
    bool adaptive = settings[0].giBlend>=2 && settings[0].giFilter;
    uint noisePlane = base+(planes+1)*mapPlane;
    uint2 start = (group.xy/filterStep)*(8*filterStep)+group.xy%filterStep;
    uint2 id = start+local.xy*filterStep;
    int2 origin = int2(start)-2*int(filterStep);
    for (uint i=lane;i<144;i+=64) {
        int2 p = origin+int2(i%12,i/12)*int(filterStep);
        float4 guide = 0, light = float4(0,0,0,1);
        float3 position = 0;
        float noise = 0;
        if (all(p>=0) && all(p<int2(mapWidth,mapHeight))) {
            uint index = base+p.y*mapWidth+p.x;
            guide = unpackHalf4(result[index]);
            light = unpackHalf4(result[index+(fromScratch?planes:1)*mapPlane]);
            if (adaptive && (wide || blending)) {
                uint2 raw = result[index-base+noisePlane];
                noise = asfloat(blending ? raw.y : raw.x);
            }
            if (guide.w!=0) {
                float depth = abs(guide.w);
                position = viewRay((float2(p)+.5)*float2(width,height)/float2(mapWidth,mapHeight))*depth;
                float material = round(length(guide.xyz));
                guide = float4(normalize(guide.xyz), guide.w<0 ? -material : material);
            }
        }
        denoiseGuide[i] = guide;
        denoisePosition[i] = position;
        denoiseLight[i] = light;
        denoiseNoise[i] = noise;
    }
    GroupMemoryBarrierWithGroupSync();
    if (id.x>=mapWidth || id.y>=mapHeight) return;
    uint center = (local.y+2)*12+local.x+2;
    float4 guide = denoiseGuide[center], light = denoiseLight[center];
    float variance = 0;
    if (guide.w!=0) {
        float3 position = denoisePosition[center];
        float tolerance = max(.035,position.z*.006);
        float3 bounce = 0;
        float total = 0;
        float visibility = 0, visibilityWeight = 0;
        float mean = 0, square = 0;
        float level = blending ? settings[0].giBlend : 0;
        float3 luma = float3(.2126,.7152,.0722);
        float centerY = dot(light.rgb,luma);
        float noiseFloor = .0004*settings[0].giBounce+.00001;
        int radius = blending && level==1 ? 1 : 2;
        [loop] for (int y=-radius;y<=radius;++y) {
            [loop] for (int x=-radius;x<=radius;++x) {
                uint index = int(center)+y*12+x;
                float4 other = denoiseGuide[index];
                // Incoming light does not depend on the paint of the receiver.
                // Only blended surfaces and moving receivers stay separate.
                if (other.w*guide.w<=0 || (abs(other.w)==9)!=(abs(guide.w)==9)) continue;
                float normalMatch = smoothstep(.85,.98,dot(guide.xyz,other.xyz));
                float error = abs(dot(guide.xyz,denoisePosition[index]-position));
                float planeMatch = 1-smoothstep(tolerance*.35,tolerance,error);
                float compatible = normalMatch*planeMatch;
                float spatial = binomial[x+2]*binomial[y+2];
                if (blending) {
                    // Sum differences with symmetric weights. Rejected taps
                    // leave their share at the centre, preserving energy on
                    // either side of a boundary instead of brightening it.
                    float kernel = level==1 ? (2-abs(x))*(2-abs(y))*(1./16) :
                        level==2 ? spatial*(1./256) : diffuseKernel[x+2]*diffuseKernel[y+2]*(1./81);
                    float3 incoming = denoiseLight[index].rgb;
                    if (adaptive) {
                        // Use absolute differences in shadow and relative
                        // differences near a lamp. Grant the noise that the
                        // raw paths showed here, so a blotch is not taken for
                        // a light edge. Occlusion has far less noise and still
                        // holds a contact shadow. Its noise grows with its strength.
                        float otherY = dot(incoming,luma);
                        float scale = max(noiseFloor,.3*max(centerY,otherY));
                        float noise = .1*sqrt(max(denoiseNoise[index],denoiseNoise[center]));
                        float contrast = max(0,abs(otherY-centerY)-noise)/scale;
                        compatible *= (1-smoothstep(.30,.85,contrast))*
                                      (1-smoothstep(.04,.15,abs(denoiseLight[index].w-light.w)*3/max(3,settings[0].giAO)));
                    }
                    bounce += (incoming-light.rgb)*(kernel*compatible);
                    continue;
                }
                // A rare path may be the only one to reach a lit wall.
                // Spread its full energy over both scales on the same
                // surface. Clipping the brightest sample loses that light.
                float diffuseSpatial = wide ? wideDiffuseKernel[x+2]*wideDiffuseKernel[y+2] :
                                               diffuseKernel[x+2]*diffuseKernel[y+2];
                float weight = diffuseSpatial*compatible;
                if (weight<=0) continue;
                float4 sampleLight = denoiseLight[index];
                bounce += sampleLight.rgb*weight;
                float brightness = dot(sampleLight.rgb,luma);
                mean += brightness*weight;
                square += (wide ? denoiseNoise[index] : brightness*brightness)*weight;
                total += weight;
                // Retain a stronger center for contact shadows.
                float aoWeight = spatial*compatible;
                if (wide) {
                    // Across the wider footprint keep contact transitions
                    // supported by the first pass, suppress small variations.
                    // Noise grows with a strength above the default of three.
                    aoWeight *= 1-smoothstep(.12,.42,abs(sampleLight.w-light.w)*3/max(3,settings[0].giAO));
                    if (abs(x)>1 || abs(y)>1) aoWeight=0;
                }
                visibility += sampleLight.w*aoWeight;
                visibilityWeight += aoWeight;
            }
        }
        if (blending) light.rgb=max(0,light.rgb+bounce*blendAmount);
        else {
            light = float4(bounce/total,visibility/visibilityWeight);
            mean /= total; square /= total;
            variance = wide ? square : max(0,square-mean*mean);
        }
    }
    if (adaptive && !blending) {
        uint index = noisePlane+id.y*mapWidth+id.x;
        if (wide) result[index].y = asuint(variance);
        else result[index].x = asuint(variance);
    }
    result[base+(fromScratch?1:planes)*mapPlane+id.y*mapWidth+id.x] = packHalf4(light);
}

[numthreads(8,8,1)]
void denoise(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint lane : SV_GroupIndex)
{
    filterTile(group,local,lane,false);
}

[numthreads(8,8,1)]
void blend(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint lane : SV_GroupIndex)
{
    filterTile(group,local,lane,true);
}
