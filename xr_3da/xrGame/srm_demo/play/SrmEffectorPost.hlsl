// s0/s1 and c0/c1 are reserved by CSrmQuad. All passes use normalized screen coordinates.

sampler2D image : register(s0);
sampler2D aux : register(s1);
sampler2D positionTex : register(s2);
sampler2D normalTex : register(s3);
sampler2D rayGuide : register(s4);
sampler2D rayLight : register(s5);
sampler2D rayReflection : register(s6);
sampler2D history : register(s7);
sampler2D broad : register(s8);
sampler2D diffuseTex : register(s9);
sampler2D accumTex : register(s10);
sampler2D reflectedHit : register(s11);
sampler2D sceneColor : register(s12);
sampler2D sceneHighlights : register(s13);
samplerCUBE sky0 : register(s14);
samplerCUBE sky1 : register(s15);
float4 sourceSize : register(c0);
float4 passInfo : register(c2); // inverse output size, projection scale
float4 guideInfo : register(c3); // inverse ray size, native G-buffer valid, ray guide valid
float4 a : register(c4);
float4 b : register(c5);
float4 c : register(c6);
float4 fogRange : register(c7);
float4 skyRight : register(c8);
float4 skyUp : register(c9);
float4 skyForward : register(c10);
float4 refKernel : register(c11); // support, ring count, narrow exponent, outer spacing
float4 rayBasis : register(c12); // UV scale and offset at unit view depth
float4 traceAmbient : register(c13);
float4 traceSky : register(c14);
float4 blendInfo : register(c15); // reflection stride and pass strength
float2 uv(float2 p) { return p * passInfo.xy; }
float luma(float3 x) { return dot(x,float3(.2126,.7152,.0722)); }
float3 toLinear(float3 x) { return pow(max(x,0),2.2); }
float3 toDisplay(float3 x) { return pow(max(x,0),1.0/2.2); }
float3 unit(float3 x) { return x * rsqrt(max(dot(x,x),.00001)); }
float4 nativeGuide(float2 q)
{
    float z = tex2Dlod(positionTex,float4(q,0,0)).z;
    float3 n = tex2Dlod(normalTex,float4(q,0,0)).xyz;
    return float4(unit(n),min(z-.001,dot(n,n)-.05)>0 ? z : 0);
}
// Half floats store every integer through 2047 exactly. Keep the low three
// bits for each view normal component and the upper eight for scene colour.
float4 captureScene(float2 p:TEXCOORD0):COLOR0
{
    float2 q = uv(p);
    float4 g = nativeGuide(q);
    float3 rgb = tex2Dlod(image,float4(q,0,0)).rgb;
    // Keep scene colour for emissive and sky-lit surfaces. R2's combined
    // image can understate direct light in a dark exposure. Encode the
    // brighter estimate once, so linearizing it recovers albedo * lighting.
    [branch] if (a.x>.5) {
        float3 paint = tex2Dlod(diffuseTex,float4(q,0,0)).rgb;
        float3 direct = tex2Dlod(accumTex,float4(q,0,0)).rgb;
        rgb = max(rgb,paint*toDisplay(direct));
    }
    float3 packed = floor(saturate(rgb)*255+.5)*8 + floor(saturate(.5+.5*g.xyz)*7+.5);
    // R2 displaces the stored position along the shading normal. The flat
    // shader uses half of def_virtualh (5 cm), also the centre of bump relief.
    // The ray scene traces the original geometry, not this raised surface.
    return g.w > 0 && g.w <= 65504 ? float4(packed,g.w-.025*g.z) : 0;
}
float4 guideAt(float2 q)
{
    if (guideInfo.z > .5) return nativeGuide(q);
    if (guideInfo.w > .5) {
        float4 g = tex2Dlod(rayGuide,float4(q,0,0));
        return float4(unit(g.xyz),abs(g.w));
    }
    return 0;
}
float3 viewAt(float2 q,float z)
{
    if (guideInfo.z > .5) return tex2Dlod(positionTex,float4(q,0,0)).xyz;
    return float3((q*2-1)*float2(1,-1)*z/passInfo.zw,z);
}
float guideWeight(float4 center,float4 neighbor,float softness)
{
    if (center.w <= 0 || neighbor.w <= 0) return 0;
    float depthWeight = exp2(-abs(center.w-neighbor.w)/max(.001,softness));
    float normalWeight = pow(saturate(dot(center.xyz,neighbor.xyz)),8);
    return depthWeight*normalWeight;
}
float rayMaterial(float4 encoded)
{
    return floor(length(encoded.xyz)+.5)-1;
}
float3 rayView(float2 q,float z)
{
    return float3((q*rayBasis.xy+rayBasis.zw)*z,z);
}
// Compare ray hits against the receiver plane. A sloping surface can span
// several metres in Z across the grid even though it is one continuous surface.
float receiverError(float2 q,float4 receiver,float2 sampleQ,float sampleZ)
{
    float3 delta=rayView(sampleQ,sampleZ)-rayView(q,receiver.w);
    return abs(dot(receiver.xyz,delta));
}
float confidence(float error,float tolerance)
{
    return 1-smoothstep(tolerance*.35,tolerance,error);
}
// Only compress positive increments. Leave pre-existing contrast unchanged
// where a ray brings in no light.
float3 addLight(float3 original,float3 increment)
{
    float3 room=saturate(1-original);
    return original+increment*room/max(.00001,room+increment);
}
// A ray supplies the actual 3D intersection. If the camera sees that point,
// reuse the renderer's colour, exposure and texture detail. The world estimate
// covers hidden faces, actors, rough lobes and rays leaving the picture.
float reflectionVisibility(float2 at,float hitZ,float body=0)
{
    // R1 binds the guide in place of the native position buffer.
    float2 depth=tex2Dlod(positionTex,float4(at,0,0)).zw;
    float z=guideInfo.z>.5?depth.x:abs(depth.y);
    // Accept the virtual offset towards the eye on R2, while R1 uses the
    // actual triangle depth. Never treat missing geometry as a surface.
    float delta=z-hitZ;
    float error=max(delta,-delta-(guideInfo.z>.5?.025:0)-body*.30);
    float tolerance=max(.025,hitZ*(guideInfo.z>.5?.006:.02))+body*.05;
    return hitZ<0 ? (z<=.001) : (z>.001 ? confidence(error,tolerance) : 0);
}
float3 reflectedScene(float2 at)
{
    float3 scene=tex2Dlod(sceneColor,float4(at,0,0)).rgb;
    // Ease in the extra range near white. A hard threshold would flicker
    // as bilinear filtering or a preceding GI pass moves a clipped texel
    // between 254 and 255. Leave ordinary colours unchanged.
    float3 high=tex2Dlod(sceneHighlights,float4(at,0,0)).rgb*fogRange.w;
    return scene+max(0,high-1)*saturate(scene*8-7);
}
float mirrorClarity(float4 hit)
{
    // Partially open sky retains smoothness for gradient reconstruction.
    // Other tags carry clarity, optionally preceded by fog coverage.
    return hit.z<-2 && hit.z>=-3 ? 1-smoothstep(.22,.52,1-hit.w) : 2*frac(.5*abs(hit.w));
}
float highlightScale(float peak,float excess)
{
    return 1-excess*excess/((excess+.35)*max(.001,peak));
}
float3 reflectedColor(float4 hit,float3 radiance,bool narrow)
{
    // The fallback atlas always uses squared colours. GI's input setting
    // describes the raster image, not this lighting estimate.
    float3 fallback=toDisplay(radiance);
    // Roll off very bright estimates together so an unexposed lamp cannot
    // wash out several colour channels or overwhelm a weak reflection.
    float peak=max(fallback.r,max(fallback.g,fallback.b));
    // Both lamp highlights and the resolved weather already carry the
    // renderer's exposure. Keep their range at the edge of the picture.
    // b.w is zero with resolved weather and below every depth tag otherwise.
    // Two in front of the clarity marks a moving body.
    float body=hit.z>0 && hit.w>=2 ? 1 : 0;
    float excess=min(hit.w,hit.z-b.w)<0 ? 0 : max(0,peak-.65);
    fallback*=highlightScale(peak,excess);
    [branch] if (hit.z!=0 && hit.z>=-1.5) {
        float2 at=hit.xy*float2(.5,-.5)+.5;
        float visible=reflectionVisibility(at,hit.z,body);
        // A depth-confirmed reflection can remain detailed near the
        // edge. Blend to the world estimate in the last 3% of the image.
        float edge=1-smoothstep(.94,1,max(abs(hit.x),abs(hit.y)));
        float3 scene=reflectedScene(at);
        // Clear surfaces sample the full-resolution image. Wider user
        // filters deliberately soften the projected detail as well.
        [branch] if (!narrow && b.x>.5) {
            float2 d=sourceSize.xy*(b.x-.5)*.6;
            // The centre being visible says nothing about adjacent pixels.
            // Renormalize against the taps that still lie on this surface.
            float4 sum=float4(scene,1);
            [loop] for (int i=0;i<4;i++) {
                float2 offset=float2(frac(i*.5)*4-1,i<2?-1:1);
                float2 tap=at+d*offset;
                float weight=.75*reflectionVisibility(tap,hit.z,body);
                sum+=float4(reflectedScene(tap),1)*weight;
            }
            scene=sum.rgb/sum.a;
        }
        fallback=lerp(fallback,scene,visible*edge*(abs(hit.w)-2*body));
    }
    return fallback;
}

// Dilated 3x3 tent on the receiver plane. Keep coverage at the centre so
// Fresnel, material masks and contact with non-reflective pixels stay sharp.
float4 reflectionBlend(float2 p:TEXCOORD0):COLOR0
{
    float2 q=uv(p);
    float4 value=tex2D(image,q);
    float4 g=tex2D(rayGuide,q);
    [branch] if (value.a>0) {
        float code=rayMaterial(g)+1;
        float4 plane=float4(unit(g.xyz),abs(g.w));
        float tolerance=max(.006,plane.w*.002);
        float4 sum=float4(value.rgb,1)*value.a;
        [unroll] for (int y=-1;y<=1;y++)
        [unroll] for (int x=-1;x<=1;x++) {
            if (!x && !y) continue;
            float2 at=q+float2(x,y)*blendInfo.x*guideInfo.xy;
            float4 other=tex2Dlod(rayGuide,float4(at,0,0));
            float4 tap=tex2Dlod(image,float4(at,0,0));
            float similarity=dot(g.xyz,other.xyz)/(code*code);
            float error=receiverError(q,plane,at,abs(other.w));
            float weight=confidence(error,tolerance)*smoothstep(.96,.999,similarity);
            if (other.w*g.w<=0 || abs(dot(other.xyz,other.xyz)-code*code)>.5 ||
                any(abs(at-.5)>.5)) weight=0;
            sum+=float4(tap.rgb,1)*(tap.a*weight*(x && y ? .25 : .5));
        }
        value.rgb=lerp(value.rgb,sum.rgb/sum.a,blendInfo.y);
    }
    return value;
}
// Recover only fine shading already present in the full-resolution image.
// Opposite sides of a small step contribute equal and opposite residuals.
// Reject strong edges so silhouettes don't acquire an outline.
float surfaceDetail(float2 q,float3 base,float falloff=8)
{
    float y=luma(base);
    float4 delta;
    delta.x=y-luma(tex2Dlod(image,float4(q+float2(passInfo.x,0),0,0)).rgb);
    delta.y=y-luma(tex2Dlod(image,float4(q-float2(passInfo.x,0),0,0)).rgb);
    delta.z=y-luma(tex2Dlod(image,float4(q+float2(0,passInfo.y),0,0)).rgb);
    delta.w=y-luma(tex2Dlod(image,float4(q-float2(0,passInfo.y),0,0)).rgb);
    return dot(delta,saturate(1-abs(delta)*falloff))*.25;
}

// At silhouettes the nearest ray can land on the wall behind a sleeve, or
// on the sleeve in front of the wall. Find an opaque sample at the native
// pixel's depth. The usual plane and material checks still apply to it.
float2 matchReceiver(float2 q,float z,float tolerance,inout float4 guide)
{
    float2 anchor=q;
    float best=2*tolerance;
    float2 step=max(guideInfo.xy,passInfo.xy*2);
    [unroll] for (int i=0;i<4;i++) {
        float2 offset=float2(i==0?1:i==1?-1:0,i==2?1:i==3?-1:0);
        float2 at=clamp(q+step*offset,.5*guideInfo.xy,1-.5*guideInfo.xy);
        float4 candidate=tex2Dlod(rayGuide,float4(at,0,0));
        float error=abs(candidate.w-z);
        if (candidate.w>0 && error<best) {
            best=error;
            guide=candidate;
            anchor=at;
        }
    }
    return anchor;
}

// Constant per entry point so FXC discards the other paths on ps_3_0.
static const int GI=0, World=1, ReflectionSource=2, BlendedWorld=3;
float4 resolveRays(float2 q,float4 base,float4 nearGuide,bool specular,int mode,bool narrow,bool diffuseOnly)
{
    bool world=mode!=GI;
    bool gridSource=mode==ReflectionSource;
    bool blended=mode==BlendedWorld;
    float2 gSize=guideInfo.xy;
    bool transparent=nearGuide.w<0;
    // Late R2 rays can shade both receiver types. Only opaque receivers
    // have a saved albedo, gloss and direct-light sample.
    bool opaque=fogRange.z>.5 && !transparent;
    float3 geometricNormal=diffuseOnly ? unit(nearGuide.xyz) : normalize(nearGuide.xyz);
    // R1 already sampled the ray guide at q. Fetch only the native G-buffer
    // when comparing it to the full-resolution receiver on R2.
    // At a reduced grid the native sample may lie on a different surface.
    // Defer this visibility test to the full-size composite in that case.
    bool native=guideInfo.z>.5 && !(gridSource && c.w>.5);
    float4 g=native?nativeGuide(q):float4(geometricNormal,abs(nearGuide.w));
    if (transparent) {
        // A foreground opaque object must win against the forward receiver.
        if (native && g.w>0 && g.w+.04 < -nearGuide.w) return base;
        g=float4(geometricNormal,-nearGuide.w);
    } else if (g.w<=0) return base;
    float tolerance=max(.055,g.w*.009);
    float2 anchor=q;
    float2 center=(floor(q/gSize)+.5)*gSize;
    // At matching depths let diffuse light follow the face, even when the
    // normal map points sideways. At a large Z gap require independent
    // confirmation from the native normal and plane. A grazing wall can
    // span metres of depth between two samples on the same surface.
    bool usePlane=diffuseOnly || (!world && b.z>.5);
    if (usePlane) g.xyz=abs(g.w-nearGuide.w)>4*tolerance ? g.xyz : geometricNormal;
    if (!transparent && native) {
        bool reject=dot(g.xyz,geometricNormal)<.30;
        // Don't normalize a tiny filter tail across a disocclusion. Only a
        // replacement receiver needs to repeat the depth and plane tests.
        [branch] if (reject || receiverError(q,g,center,abs(nearGuide.w))>tolerance) {
            if (!diffuseOnly || !opaque) return base;
            anchor=matchReceiver(q,g.w,tolerance,nearGuide);
            if (nearGuide.w==0 || abs(g.w-nearGuide.w)>4*tolerance) return base;
            center=(floor(anchor/gSize)+.5)*gSize;
            geometricNormal=normalize(nearGuide.xyz);
            g.xyz=geometricNormal;
            if (receiverError(q,g,center,nearGuide.w)>tolerance) return base;
        }
    }
    float material=rayMaterial(nearGuide);
    bool lateGlass=fogRange.z>.5 && transparent;
    // World glass always has unit polish, independent of the opaque paint.
    float4 diffuse=!world && lateGlass?base:tex2Dlod(diffuseTex,float4(q,0,0));
    float3 col=!world && a.w>.5?toLinear(base.rgb):max(base.rgb,0);
    // World reflection coverage always uses the same receiver transfer,
    // independent of the GI input switch.
    float3 albedo=world || a.w>.5?toLinear(diffuse.rgb):max(diffuse.rgb,0);
    float gloss=opaque?smoothstep(.02,.35,diffuse.a):0;
    // The R2 flat shader writes a constant 2/255 gloss. Base the metal
    // response on the Surface preset even when there is no gloss map.
    float polish=transparent?1:max(gloss,material==5 ? a.y : 0);
    float4 hit=0,projectedSum=0;
    float projectedWeight=0;
    if (world) {
        hit=tex2Dlod(reflectedHit,float4(q,0,0));
        polish=max(polish,mirrorClarity(hit));
    }
    // Only the native opaque depth was sampled at the output pixel.
    // R1 and forward surfaces keep the depth at their ray-grid centre.
    float2 receiverQ=native && !transparent ? q : center;
    float fogDistance=guideInfo.z>.5 ? length(rayView(receiverQ,g.w)) : g.w;
    float fogVisibility=1-saturate((fogDistance-fogRange.x)*fogRange.y);
    float4 light=0, reflection=0;
    float4 separate=0;
    float weightL=0,weightR=0,meanReceiver=0;
    float giRadius=a.z;
    // At a four-texel corner, even the sharpest glossy lobe must keep
    // enough weight to avoid printing a dark lattice on a uniform mirror.
    float refRadius=max(.42,refKernel.x*lerp(1,.65,gloss));
    if (world) refRadius=max(.5,refKernel.x*lerp(1,.6,polish));
    // Both scales of the GI denoiser run at ray resolution. Filtered
    // diffuse light can be reconstructed from the four bracketing rays.
    int radius=blended ? 0 : specular ? int(refKernel.y) : 1;
    float outerSpacing=refKernel.w;
    // Clamp only the interpolation point to the last sample centre. A
    // missing tap at the screen boundary must not reduce the total weight.
    // Receiver depth and reprojection still use the real display pixel.
    float2 gridQ=narrow ? clamp(anchor,.5*gSize,1-.5*gSize) : anchor;
    int lo=narrow ? 0 : -radius;
    int hi=narrow ? 1 : radius;
    if (narrow) center=(floor(anchor/gSize-.5)+.5)*gSize;
    [loop] for (int y=lo;y<=hi;y++)
    [loop] for (int x=lo;x<=hi;x++) {
        float2 offset=float2(x,y);
        float ring=narrow ? 0 : max(abs(x),abs(y));
        if (ring>1 && min(abs(x),abs(y))==1) continue;
        float2 sampleQ=center+offset*gSize*(ring>1?outerSpacing:1);
        if (max(abs(sampleQ.x-.5),abs(sampleQ.y-.5))>.5) continue;
        float4 neighbor=tex2Dlod(rayGuide,float4(sampleQ,0,0));
        // The encoded length is the integer material index plus one.
        // Squared lengths of neighbouring classes are at least 3 apart.
        // Half precision error stays below .1 even on the longest guide.
        float code=material+1;
        // Signed depths must be nonzero and both opaque or both forward.
        if (neighbor.w*nearGuide.w<=0 ||
            abs(dot(neighbor.xyz,neighbor.xyz)-code*code)>.5) continue;
        float3 neighborNormal=normalize(neighbor.xyz);
        float similarity=dot(geometricNormal,neighborNormal);
        float normalMatch=world?smoothstep(.85,.995,similarity):smoothstep(.50,.96,similarity);
        if (normalMatch<=0) continue;
        float4 receiver=narrow ? float4(geometricNormal,g.w) : g;
        float error=receiverError(receiverQ,receiver,sampleQ,abs(neighbor.w));
        float distance2=dot((sampleQ-anchor)/gSize,(sampleQ-anchor)/gSize);
        float2 span=saturate(1-abs(sampleQ-gridQ)/gSize);
        if (!world && b.z>.5 && ring<=1) {
            float kernel;
            if (narrow) {
                // Smoothness ranges from smoothstep through linear to a
                // softer transition. Opposing weights always sum to one.
                float t=clamp((1.15-giRadius)*2.5,-1,1);
                float2 weight=span+t*span*(1-span)*(2*span-1);
                kernel=weight.x*weight.y;
            } else kernel=exp2(-distance2/(giRadius*giRadius));
            float L=normalMatch*confidence(error,tolerance)*kernel;
            if (L>.01) {
                light+=tex2Dlod(rayLight,float4(sampleQ,0,0))*L;
                weightL+=L;
            }
        }
        // The loop radius already restricts the second ring to wide filters.
        if (specular) {
            // Glossy reflections have a much smaller angular footprint
            // than diffuse bounce. Keep hard creases out of the mirror.
            float w=span.x*span.y;
            float kernel=narrow ? pow(max(w,.0000001),refKernel.z) :
                exp2(-distance2/(refRadius*refRadius));
            float R=normalMatch*confidence(error,max(.035,b.y+tolerance*.65))*kernel;
            if (R>.01) {
                float4 refl=tex2Dlod(rayReflection,float4(sampleQ,0,0));
                weightR+=R;
                if (world && !blended) {
                    // Interpolate coordinates on one continuous reflected
                    // face. At silhouettes project the other face separately
                    // so filtering can never invent a point between the two.
                    [branch] if (!gridSource && (narrow || (w>0 && hit.z!=0 && any(gSize!=passInfo.xy)))) {
                        float4 other=tex2Dlod(reflectedHit,float4(sampleQ,0,0));
                        bool same=abs(other.z-hit.z)<.02*abs(hit.z) && all(abs(other.xy-hit.xy)<6*gSize) &&
                            (other.w>=2)==(hit.w>=2);
                        if ((other.w<0)==(hit.w<0) && (same || (narrow && hit.z==0 && other.z==0))) {
                            projectedSum+=other*w;
                            projectedWeight+=w;
                        } else if (narrow) {
                            separate+=float4(reflectedColor(other,refl.rgb,true),1)*(refl.a*R);
                            continue;
                        }
                    }
                } else if (!world) {
                    float3 coarse;
                    [branch] if (lateGlass) coarse=tex2Dlod(image,float4(sampleQ,0,0)).rgb;
                    else coarse=tex2Dlod(diffuseTex,float4(sampleQ,0,0)).rgb;
                    meanReceiver+=luma(a.w>.5?toLinear(coarse):coarse)*R;
                }
                reflection+=float4(refl.rgb*refl.a,refl.a)*R;
            }
        }
    }
    float detailLift=0;
    if (!world && b.z>.5 && weightL>.08) {
        light/=weightL;
        float reliable=saturate(weightL*2)*fogVisibility;
        // Keep direct lights and existing contact shadows. In the native
        // deferred pass L is unexposed direct irradiance, so bright direct
        // receivers should have a much smaller ambient occlusion fraction.
        float direct=opaque?luma(max(tex2Dlod(accumTex,float4(q,0,0)).rgb,0)):0;
        // The native hemisphere channel already includes baked occlusion.
        // Keep contact shading in corners without darkening them twice.
        float hemi=opaque?saturate(tex2Dlod(normalTex,float4(q,0,0)).w*3):0;
        float ambientFraction=opaque?lerp(.18,.85,1/(1+3*direct))*lerp(.30,1,hemi):.55;
        float visibility=1-(1-saturate(light.a))*ambientFraction*reliable;
        float3 receiver=pow(max(albedo,0),lerp(.52,1.0,c.z));
        // The full-resolution material preserves colour and grain while
        // the traced map supplies incoming irradiance and occlusion.
        float3 bounce=max(light.rgb,0)*receiver;
        // On R2 the paint can be bright even in total darkness. Taper weak
        // increments there, but let genuine incident light reveal the wall.
        // R1 already uses the shaded picture as the receiving colour.
        if (opaque) {
            float exposure=luma(col)/max(.001,luma(albedo));
            float signal=sqrt(exposure)+4*luma(max(light.rgb,0));
            bounce*=signal/(signal+.03);
            // Preserve full-resolution shading in proportion to the share
            // of light added by GI. Taper off in near-black noise and at
            // strong edges. AO alone must leave texture contrast untouched.
            float energy=luma(bounce)*(reliable*3.0);
            float lift=energy/(energy+luma(col)+.001);
            detailLift=surfaceDetail(q,base.rgb,4)*c.z*lift;
        }
        col=addLight(col*visibility,bounce*(reliable*3.0));
    }
    if (specular && weightR>.08) {
        reflection/=weightR;
        if (narrow) separate/=weightR;
        float W=saturate(reflection.a+separate.a)*saturate(weightR*2)*fogVisibility;
        float3 radiance=reflection.rgb/max(reflection.a,.0001);
        float receiverLum=luma(albedo);
        if (!world) polish=transparent?1:max(gloss,smoothstep(.12,.55,W)*.75);
        float materialMask=lerp(.32+.68*sqrt(saturate(receiverLum)),1,polish);
        if (world) {
            // Both the scene and the receiving layer are display-referred.
            // Surface detail affects coverage, never the reflected colour.
            if (projectedWeight>.01) hit=projectedSum/max(.01,projectedWeight);
            float reflectAmount=W*lerp(1,materialMask,c.y)*lerp(.45,1,polish);
            float3 target=radiance;
            if (!blended) {
                target=reflectedColor(hit,radiance,narrow);
                if (gridSource) return float4(target,reflection.a);
                if (narrow) target=(target*reflection.a+separate.rgb)/max(.0001,reflection.a+separate.a);
            }
            // Restore the texture of a partially covered receiver. Glass
            // and full mirrors must show only their original mix.
            float detail=transparent?0:surfaceDetail(q,base.rgb)*c.y;
            col=lerp(col+detail*(2*reflectAmount),target,reflectAmount);
        } else {
            float reflectAmount=W*materialMask*lerp(.45,1,polish);
            float coarseLum=meanReceiver/weightR;
            float detail=clamp(sqrt((receiverLum+.012)/(coarseLum+.012)),.22,1.8);
            float textureMod=lerp(1,detail,c.y*lerp(1,.25,polish));
            float retained=1-reflectAmount*lerp(.30,1,polish);
            detailLift*=retained;
            col=addLight(col*retained,max(radiance,0)*(reflectAmount*textureMod));
        }
    }
    return float4(!world && a.w>.5?toDisplay(col)+detailLift:col,base.a);
}
float4 composeRays(float2 p,int mode,bool diffuseOnly,bool narrow=false)
{
    bool world=mode!=GI;
    float2 q=uv(p);
    float4 color=tex2D(image,q);
    float4 guide=tex2D(rayGuide,q);
    // FxOrder selects a specular shader only for the owner of the lobe.
    bool specular=!diffuseOnly && tex2D(rayReflection,q).a>0;
    bool active=guide.w!=0 && ((!world && b.z>.5) || specular);
    // A thin foreground object can fall between rays against empty sky.
    // Only the native opaque pass has depth for finding a matching neighbour.
    if (diffuseOnly && fogRange.z>.5 && guideInfo.z>.5 && b.z>.5) active=true;
    bool match=c.x*guide.w>=0;
    // Keep a real PS3 branch around the complete filter. FXC flattens
    // early returns, charging a second full resolve even for one pane of glass.
    [branch] if(diffuseOnly && a.x>.5) color.rgb=tex2Dlod(rayLight,float4(q,0,0)).rgb;
    else [branch] if(active && match) color=resolveRays(q,color,guide,world || specular,mode,narrow,diffuseOnly);
    return color;
}
// Compile each specular model separately to fit the ps_3_0 instruction limit.
float4 rays(float2 p:TEXCOORD0):COLOR0 { return composeRays(p,GI,false); }
float4 diffuseRays(float2 p:TEXCOORD0):COLOR0 { return composeRays(p,GI,true); }
float4 diffuseDetail(float2 p:TEXCOORD0):COLOR0 { return composeRays(p,GI,true,true); }
float4 worldRays(float2 p:TEXCOORD0):COLOR0 { return composeRays(p,World,false); }
float4 worldDetail(float2 p:TEXCOORD0):COLOR0 { return composeRays(p,World,false,true); }
float4 worldBlended(float2 p:TEXCOORD0):COLOR0 { return composeRays(p,BlendedWorld,false,c.w>.5); }

// Keep the ordinary filter and lamp transfer together. Applying the
// highlight roll-off to each raw sample before the filter darkens sparse
// reflections. Blend the resulting colours, never the projected coordinates.
float4 reflectionSource(float2 p:TEXCOORD0):COLOR0
{
    float2 q=uv(p);
    float4 r=tex2D(rayReflection,q);
    float4 g=tex2D(rayGuide,q);
    [branch] if (r.a>0 && g.w!=0 && g.w*c.x>=0) {
        [branch] if (refKernel.y>0)
            return resolveRays(q,0,g,true,ReflectionSource,false,false);
        float4 hit=tex2Dlod(reflectedHit,float4(q,0,0));
        return float4(reflectedColor(hit,r.rgb,true),r.a);
    }
    return 0;
}

// Weather already carries the renderer's exposure. Apply the ordinary
// highlight roll-off to the near surface before adding sky or fog.
float3 exposedSurface(float3 surface)
{
    surface=max(0,surface);
    float peak=pow(max(surface.r,max(surface.g,surface.b)),1/2.2);
    float scale=highlightScale(peak,max(0,peak-.65));
    return surface*pow(saturate(scale),2.2);
}

// Resolve weather at grid resolution before the full-size reflection pass.
float4 skyRays(float2 p:TEXCOORD0):COLOR0
{
    float2 q=uv(p);
    float4 value=tex2D(rayReflection,q);
    float4 hit=tex2D(reflectedHit,q);
    [branch] if (value.w>0 && hit.w!=0 && hit.z<0) {
        float2 h=2*hit.xy-1;
        float3 d=float3(2*h.x,1-dot(h,h),2*h.y);
        // On-screen hits still carry their real NDC. Give them the same
        // fallback at the camera edge or behind a foreground occluder.
        if(hit.z>=-1.5) d=skyForward.xyz+skyRight.xyz*hit.x+skyUp.xyz*hit.y;
        // A mix of sky and geometry carries smoothness in W. Distant
        // geometry stores 2 * coverage steps plus clarity.
        // Lamp sign and elevation must not switch the weather mip.
        bool partial=hit.z<-2 && hit.z>=-3;
        float visible=hit.z<-2 ? mirrorClarity(hit) : step(0,d.y)*saturate(hit.w);
        float3 gradient=lerp(traceAmbient.rgb,traceSky.rgb,saturate(.55+.45*unit(d).y));
        // Undo the weather rotation and reconstruct the lowered horizon
        // of the engine's half-box (Environment_render.cpp).
        d.xz=float2(b.x*d.x-b.y*d.z,b.y*d.x+b.x*d.z);
        float side=max(abs(d.x),abs(d.z));
        d.y=d.y>=0 ? 2*d.y-max(side,d.y) : .01*d.y-max(side,-d.y);
        float4 coord=float4(d,4*(1-visible));
        float3 sky=lerp(texCUBElod(sky0,coord).rgb,texCUBElod(sky1,coord).rgb,a.w);
        float exposure=lerp(1,tex2Dlod(history,float4(.5,.5,0,0)).r,b.z);
        float3 weather=min(3,sky*a.rgb*exposure);
        if (hit.z<-3) {
            // A distant opaque hit has no shaded surface beyond Ray distance.
            // Keep only the air in front of it. R2's combine_1 also lets a
            // fraction of the background show through the fog.
            float fog=saturate((-3-hit.z-fogRange.x)*fogRange.y);
            float3 air=min(3,c.rgb*(exposure*fog));
            float coverage=floor(abs(hit.w)*.5)*(1./32.);
            // A lamp mix (negative W) was already resolved by the tracer.
            if (hit.w>0) value.rgb=exposedSurface(value.rgb);
            value.rgb+=coverage*toLinear(lerp(air,weather,b.z*fog*fog));
        } else if (partial) {
            // Replace only the share the tracer assigned to open sky.
            // Roll off ordinary surfaces before adding the exposed weather.
            float share=(-2-hit.z)*visible;
            float3 estimate=gradient*lerp(.17,1,hit.w);
            float3 surface=max(0,value.rgb-share*estimate);
            value.rgb=exposedSurface(surface)+share*toLinear(weather);
        } else value.rgb=lerp(value.rgb,toLinear(weather),visible);
    }
    return value;
}

float4 ao(float2 p:TEXCOORD0):COLOR0
{
    float2 q=uv(p);
    float4 g=guideAt(q);
    if(g.w<=0 || g.w>=b.y) return 1;
    float3 origin=viewAt(q,g.w);
    float radius=a.x*lerp(1,1+g.w/20,a.y);
    float2 screenRadius=min(.36,abs(passInfo.zw)*radius/(2*max(g.w,.01)));
    float noise=frac(52.982 * frac(dot(floor(p),float2(.06711056,.00583715))))*6.2831853;
    float obscured=0,count=0;
    [loop] for(int i=0;i<(int)a.z;i++) {
        float angle=noise+i*2.39996323;
        float r=sqrt((i+.5)/a.z);
        float2 sampleQ=q+float2(cos(angle),sin(angle))*screenRadius*r;
        if(min(sampleQ.x,sampleQ.y)<=0 || max(sampleQ.x,sampleQ.y)>=1) continue;
        float4 other=guideAt(sampleQ);
        if(other.w<=0) continue;
        float3 d=viewAt(sampleQ,other.w)-origin;
        float dist=length(d);
        float facing=max(0,dot(g.xyz,d)/max(dist,.001)-.08);
        float falloff=saturate(1-dist*dist/(radius*radius));
        obscured+=facing*falloff*falloff; count++;
    }
    float fade=saturate((b.y-g.w)/max(1,b.y*.25));
    float visibility=1-saturate(obscured/max(1,count)*3.5)*fade;
    return visibility;
}
float4 aoApply(float2 p:TEXCOORD0):COLOR0
{
    float2 q=uv(p);
    float4 base=tex2D(image,q), g=guideAt(q);
    float v=1;
    if(g.w>0) {
        float2 stepSize=b.zw;
        float2 center=(floor(q/stepSize)+.5)*stepSize;
        float weight=0, total=0;
        int radius=(int)b.x;
        [loop] for(int y=-radius;y<=radius;y++)
        [loop] for(int x=-radius;x<=radius;x++) {
            float2 sampleQ=center+float2(x,y)*stepSize;
            if(min(sampleQ.x,sampleQ.y)<=0 || max(sampleQ.x,sampleQ.y)>=1) continue;
            float w=guideWeight(g,guideAt(sampleQ),max(.04,g.w*.015))*
                exp2(-dot(float2(x,y),float2(x,y))*.5);
            total+=w*tex2Dlod(aux,float4(sampleQ,0,0)).r; weight+=w;
        }
        if(weight>.0001) v=total/weight;
    }
    if(a.w>.5) return float4(v,v,v,base.a);
    return float4(base.rgb*lerp(1,v,a.z),base.a);
}
float3 acesIn(float3 x) {
    return mul(float3x3(.59719,.35458,.04823,.076,.90834,.01566,.0284,.13383,.83777),x);
}
float3 acesOut(float3 x) {
    return mul(float3x3(1.60475,-.53108,-.07367,-.10208,1.10813,-.00605,-.00327,-.07276,1.07602),x);
}
float3 acesOutInverse(float3 x) {
    return mul(float3x3(.64304,.31119,.04577,.05927,.93144,.00929,.00596,.06393,.93011),x);
}
float3 acesInInverse(float3 x) {
    return mul(float3x3(1.76474,-.67578,-.08896,-.14703,1.16025,-.01322,-.03634,-.16244,1.19878),x);
}
float3 curveTone(float3 x,float mode)
{
    x=max(x,0);
    if(mode<.5) return x/(1+x);
    if(mode<1.5) return pow(x,1.6)/(pow(x,1.5632)*1.07304+.16742);
    if(mode<2.5) return x/(x+.155)*1.019;
    if(mode<3.5) return x*(2.51*x+.03)/(x*(2.43*x+.59)+.14);
    if(mode<4.5) {
        float3 y=max(x-.004,0);
        return (y*(6.2*y+.5))/(y*(6.2*y+1.7)+.06);
    }
    return (x*(x+.0245786)-.000090537)/(x*(.983729*x+.432951)+.238081);
}
float3 tone(float3 x,float mode)
{
    if(mode>4.5) return saturate(acesOut(curveTone(acesIn(x),mode)));
    return saturate(curveTone(x,mode));
}
float3 inverseTone(float3 x,float mode)
{
    if(mode>4.5) x=acesOutInverse(x);
    x=clamp(x,0,.998);
    float3 lo=0,hi=64;
    [loop] for(int i=0;i<16;i++) {
        float3 mid=(lo+hi)*.5;
        float3 above=step(x,curveTone(mid,mode));
        hi=lerp(hi,mid,above); lo=lerp(mid,lo,above);
    }
    float3 result=(hi+lo)*.5;
    return max(0,mode>4.5?acesInInverse(result):result);
}
float4 hdrInverse(float2 p:TEXCOORD0):COLOR0
{
    float4 rgba=tex2D(image,uv(p));
    // Expand luminance instead of blowing out each saturated channel in
    // isolation. Roll off the very top where an 8-bit source has no detail.
    float3 col=toLinear(rgba.rgb);
    float y=luma(col);
    float luminance=luma(inverseTone(y.xxx,a.x));
    float expanded=luminance/(1+luminance/10);
    return float4(col*(expanded/max(y,.0001))*exp2(a.y),rgba.a);
}
float4 bloom(float2 p:TEXCOORD0):COLOR0
{
    float2 q=uv(p), d=sourceSize.xy;
    float3 accum=0;
    // Every source pixel contributes once to the half-resolution image.
    [unroll] for(int y=0;y<2;y++)
    [unroll] for(int x=0;x<2;x++) {
        float3 xrgb=tex2D(image,q+(float2(x,y)-.5)*d).rgb;
        float luminance=luma(xrgb);
        float excess=max(luminance-.55,0);
        accum+=xrgb*(excess/(.5+excess))/(1+.4*luminance);
    }
    float3 rgb=accum*.25*a.x;
    return float4(max(0,lerp(luma(rgb),rgb,a.y)),1);
}
float4 blur(float2 p:TEXCOORD0):COLOR0
{
    // A wider halo increases the kernel support, never the gap between taps.
    float2 q=uv(p);
    float3 result=tex2D(image,q).rgb;
    float norm=1;
    [loop] for(int i=1;i<=int(a.w);++i) {
        float w=exp2(-float(i*i)*a.z);
        float2 delta=a.xy*i;
        result+=w*(tex2Dlod(image,float4(q+delta,0,0)).rgb+tex2Dlod(image,float4(q-delta,0,0)).rgb);
        norm+=2*w;
    }
    return float4(result/norm,1);
}
float4 adapt(float2 p:TEXCOORD0):COLOR0
{
    float total=0,weights=0;
    [loop] for(int y=0;y<8;y++)
    [loop] for(int x=0;x<8;x++) {
        float2 q=(float2(x,y)+.5)/8;
        float2 dist=q-float2(a.x,b.z);
        float w=lerp(1,exp2(-dot(dist,dist)*48),a.y);
        total+=w*log2(max(.001,luma(tex2Dlod(image,float4(q,0,0)).rgb))); weights+=w;
    }
    float target=clamp(pow(.18/max(.001,exp2(total/max(.001,weights))),a.z),b.x,b.y);
    float previous=tex2D(history,float2(.5,.5)).r;
    float value=a.w >= .99999 ? target : lerp(previous,target,a.w);
    return value;
}
float3 upsample(sampler2D source,float2 q)
{
    float2 basePixel=floor(q/c.xy-.5);
    float2 blend=frac(q/c.xy-.5);
    float2 start=(basePixel+.5)*c.xy;
    return lerp(lerp(tex2D(source,start).rgb,tex2D(source,start+float2(c.x,0)).rgb,blend.x),
        lerp(tex2D(source,start+float2(0,c.y)).rgb,tex2D(source,start+c.xy).rgb,blend.x),blend.y);
}
float4 hdrOutput(float2 p:TEXCOORD0):COLOR0
{
    float2 q=uv(p);
    float4 base=tex2D(image,q);
    float3 glow=lerp(upsample(aux,q),upsample(broad,q),a.w);
    float adaptation=tex2D(history,float2(.5,.5)).r;
    float3 mapped=tone((base.rgb+glow*a.z)*adaptation*exp2(a.y),a.x);
    if(b.y>.5 && b.y<1.5) mapped=tone(glow,a.x);
    if(b.y>1.5) {
        float2 dist=abs(q-c.zw)/passInfo.xy;
        mapped=min(dist.x,dist.y)<1.5 && max(dist.x,dist.y)<10 ? float3(0,1,1) : saturate(adaptation/3);
    }
    return float4(toDisplay(mapped),base.a);
}
float3 contrastShape(float3 x,float mode)
{
    float3 v=x*2-1;
    if(mode<.5) return (1-cos(x*3.14159265))*.5;
    if(mode<1.5) return .5+v/(1+abs(v));
    if(mode<2.5) return x*x*(3-2*x);
    if(mode<3.5) return (1/(1+exp(-3*v))-.04742587)/.90514826;
    if(mode<4.5) return x*.5+.5*x*x*(3-2*x);
    if(mode<5.5) return x*x*x*(x*(x*6-15)+10);
    if(mode<6.5) return .5+v/(.75+1.25*abs(v));
    if(mode<7.5) return lerp(x*x*(3-2*x),x*x*x*(x*(x*6-15)+10),.3);
    if(mode<8.5) return .5+v*(1-.5*abs(v));
    if(mode<9.5) return .5+.5*sign(v)*sqrt(saturate(1-(1-abs(v))*(1-abs(v))));
    return .5+.5*sign(v)*(1-(1-abs(v))*(1-abs(v)));
}
float4 curves(float2 p:TEXCOORD0):COLOR0
{
    float4 base=tex2D(image,uv(p));
    float y=luma(base.rgb);
    float contrast=a.z*(a.y>3.5 && a.y<4.5?2:(a.y>8.5 && a.y<9.5?.5:1));
    float3 outRgb;
    if(a.x<.5) outRgb=base.rgb+((contrastShape(y,a.y).x-y)*contrast);
    else if(a.x<1.5) {
        float3 chroma=saturate(.5+base.rgb-y);
        float3 change=(contrastShape(chroma,a.y)-chroma)*contrast;
        outRgb=base.rgb+change-luma(change);
    } else outRgb=lerp(base.rgb,contrastShape(base.rgb,a.y),contrast);
    return float4(saturate(outRgb),base.a);
}
