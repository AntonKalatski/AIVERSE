// Metal ALR2 ray helpers. Included only inside the shared alpha BVH source.
// Bounded height cells and anchored grains; no new textures or bindings.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
#define AIVERSE_MSL_GI_BVH_RELIEF ""
#else
#define AIVERSE_MSL_GI_BVH_RELIEF \
    "#if defined(LUMAWEAVE_RELIEF_VISIBILITY)\n" \
    "// ALR2 descriptor: original 12-word coverage row plus a relative source\n" \
    "// descriptor. The immutable host validates every byte and chart. Check\n" \
    "// range/encoding again before interpreting an offset as height data.\n" \
    "struct LumaReliefDesc {\n" \
    "    uint encoding,width,height,data,mode,seed;\n" \
    "    float2 metric;\n" \
    "    float bound,cell,minDiameter,maxDiameter,grainHeight,aspect,density;\n" \
    "};\n" \
    "static bool lumaReliefRange(uint at,uint count,uint words){\n" \
    "    return at<=words&&count<=words-at;\n" \
    "}\n" \
    "static bool lumaReliefDescriptor(device const Node* nodes,uint nodeCount,uint at,thread LumaReliefDesc& out){\n" \
    "    uint words=nodes[nodeCount].meta.w;\n" \
    "    if(!lumaReliefRange(at,16u,words))return false;\n" \
    "    LumaReliefDesc d;\n" \
    "    d.encoding=alphaWord(nodes,nodeCount,at);\n" \
    "    d.width=alphaWord(nodes,nodeCount,at+1u);d.height=alphaWord(nodes,nodeCount,at+2u);\n" \
    "    d.data=alphaWord(nodes,nodeCount,at+3u);\n" \
    "    d.metric=float2(alphaFloat(nodes,nodeCount,at+4u),alphaFloat(nodes,nodeCount,at+5u));\n" \
    "    d.bound=alphaFloat(nodes,nodeCount,at+6u);d.mode=alphaWord(nodes,nodeCount,at+7u);\n" \
    "    if(d.encoding>1u||d.mode>1u||d.width<2u||d.height<2u||d.width>512u||d.height>512u||\n" \
    "       !all(isfinite(d.metric))||any(d.metric<float2(1e-5f))||any(d.metric>float2(1e4f))||\n" \
    "       !isfinite(d.bound)||!(d.bound>0.0f)||d.bound>10.0f)return false;\n" \
    "    uint bytes=d.width*d.height*(d.encoding+1u);\n" \
    "    if(alphaWord(nodes,nodeCount,at+15u)!=bytes||\n" \
    "       !lumaReliefRange(d.data,(bytes+3u)/4u,words))return false;\n" \
    "    d.seed=alphaWord(nodes,nodeCount,at+8u);d.cell=alphaFloat(nodes,nodeCount,at+9u);\n" \
    "    d.minDiameter=alphaFloat(nodes,nodeCount,at+10u);d.maxDiameter=alphaFloat(nodes,nodeCount,at+11u);\n" \
    "    d.grainHeight=alphaFloat(nodes,nodeCount,at+12u);d.aspect=alphaFloat(nodes,nodeCount,at+13u);\n" \
    "    d.density=alphaFloat(nodes,nodeCount,at+14u);\n" \
    "    if(d.mode==1u&&(!all(isfinite(float4(d.cell,d.minDiameter,d.maxDiameter,d.grainHeight)))||\n" \
    "       !isfinite(d.aspect)||!isfinite(d.density)||d.cell<1e-6f||d.cell>1e3f||\n" \
    "       !(d.minDiameter>0.0f)||d.maxDiameter<d.minDiameter||d.maxDiameter>d.cell||\n" \
    "       !(d.grainHeight>0.0f)||min(d.grainHeight,d.bound)>.5f*d.cell||\n" \
    "       !(d.aspect>0.0f)||d.aspect>1.0f||!(d.density>0.0f)||d.density>1.0f))return false;\n" \
    "    out=d;return true;\n" \
    "}\n" \
    "static uint lumaReliefByte(device const Node* nodes,uint nodeCount,uint base,uint byteIndex){\n" \
    "    return (alphaWord(nodes,nodeCount,base+byteIndex/4u)>>(8u*(byteIndex%4u)))&255u;\n" \
    "}\n" \
    "static float lumaReliefTexel(device const Node* nodes,uint nodeCount,LumaReliefDesc d,int2 cell){\n" \
    "    uint x=uint(alphaAddress(cell.x,int(d.width),true));\n" \
    "    uint y=uint(alphaAddress(cell.y,int(d.height),true));\n" \
    "    uint i=(y*d.width+x)*(d.encoding+1u);\n" \
    "    uint r=lumaReliefByte(nodes,nodeCount,d.data,i);\n" \
    "    if(d.encoding==0u)return clamp((float(r)*(1.0f/255.0f)*2.0f-1.0f)*d.bound,-d.bound,d.bound);\n" \
    "    uint g=lumaReliefByte(nodes,nodeCount,d.data,i+1u);\n" \
    "    int code=int((r<<8u)|g)-32768;\n" \
    "    return clamp(float(clamp(code,-32767,32767))*(d.bound/32767.0f),-d.bound,d.bound);\n" \
    "}\n" \
    "static float lumaReliefBilinear(device const Node* nodes,uint nodeCount,LumaReliefDesc d,float2 uv){\n" \
    "    float2 pos=fract(uv)*float2(d.width,d.height)-.5f;\n" \
    "    int2 cell=int2(floor(pos));float2 f=pos-float2(cell);\n" \
    "    float a=mix(lumaReliefTexel(nodes,nodeCount,d,cell),\n" \
    "                lumaReliefTexel(nodes,nodeCount,d,cell+int2(1,0)),f.x);\n" \
    "    float b=mix(lumaReliefTexel(nodes,nodeCount,d,cell+int2(0,1)),\n" \
    "                lumaReliefTexel(nodes,nodeCount,d,cell+int2(1,1)),f.x);\n" \
    "    return mix(a,b,f.y);\n" \
    "}\n" \
    "// Stable quadratic root policy from the native MACRO raster height shader.\n" \
    "bool lumaReliefAcceptRoot(float r,float start,float dt,float maxRay) {\n" \
    "    if(!(r>=-1e-5f&&r<=1.00001f))return false;\n" \
    "    float t=start+clamp(r,0.0f,1.0f)*dt;\n" \
    "    return t>0.0f&&t<maxRay;\n" \
    "}\n" \
    "float lumaReliefLastRoot(float a,float b,float c,float start,float dt,float maxRay) {\n" \
    "    float scale=max(abs(a),max(abs(b),abs(c)));\n" \
    "    if(!(scale>0.0f))return -1.0f;\n" \
    "    a/=scale;b/=scale;c/=scale;\n" \
    "    // The shader uses float; the CPU oracle uses double. Prefer the\n" \
    "    // stable quadratic form, including the near-linear case.\n" \
    "    if(abs(a)<=1e-7f){\n" \
    "        if(abs(b)<=1e-7f)return -1.0f;\n" \
    "        float r=-c/b;\n" \
    "        return lumaReliefAcceptRoot(r,start,dt,maxRay)?clamp(r,0.0f,1.0f):-1.0f;\n" \
    "    }\n" \
    "    float disc=b*b-4.0f*a*c;\n" \
    "    if(disc<0.0f)return -1.0f;\n" \
    "    float s=sqrt(disc),q=-0.5f*(b+(b<0.0f?-s:s));\n" \
    "    float r0=q==0.0f?-b/(2.0f*a):q/a;\n" \
    "    float r1=q==0.0f?r0:c/q;\n" \
    "    float best=-1.0f;\n" \
    "    if(lumaReliefAcceptRoot(r0,start,dt,maxRay))best=clamp(r0,0.0f,1.0f);\n" \
    "    if(lumaReliefAcceptRoot(r1,start,dt,maxRay))best=max(best,clamp(r1,0.0f,1.0f));\n" \
    "    return best;\n" \
    "}\n" \
    "// A miss is complete. An exhausted 64-cell walk is not: discard all\n" \
    "// provisional roots, even if a near ridge was seen in the prefix.\n" \
    "static bool lumaReliefSubstrate(device const Node* nodes,uint nodeCount,LumaReliefDesc d,\n" \
    "        float2 uv,float3 dir,float fade,float maxRay,thread float& best){\n" \
    "    best=0.0f;\n" \
    "    if(!(fade>0.0f))return true;\n" \
    "    float2 dim=float2(d.width,d.height),delta=dim/d.metric*dir.xy;\n" \
    "    float2 x0=fract(uv)*dim-.5f;\n" \
    "    float limit=min(d.bound*fade/dir.z,maxRay);\n" \
    "    if(!(limit>0.0f)||!all(isfinite(delta)))return false;\n" \
    "    int2 cell=int2(floor(x0));\n" \
    "    if(delta.x<0.0f&&x0.x==float(cell.x))cell.x-=1;\n" \
    "    if(delta.y<0.0f&&x0.y==float(cell.y))cell.y-=1;\n" \
    "    float start=0.0f,candidate=0.0f;\n" \
    "    for(int i=0;i<64;++i){\n" \
    "        float tx=delta.x==0.0f?limit:(float(cell.x+(delta.x>0.0f?1:0))-x0.x)/delta.x;\n" \
    "        float ty=delta.y==0.0f?limit:(float(cell.y+(delta.y>0.0f?1:0))-x0.y)/delta.y;\n" \
    "        float end=min(limit,min(tx,ty));\n" \
    "        if(!isfinite(end)||end<start)return false;\n" \
    "        float h00=lumaReliefTexel(nodes,nodeCount,d,cell);\n" \
    "        float h10=lumaReliefTexel(nodes,nodeCount,d,cell+int2(1,0));\n" \
    "        float h01=lumaReliefTexel(nodes,nodeCount,d,cell+int2(0,1));\n" \
    "        float h11=lumaReliefTexel(nodes,nodeCount,d,cell+int2(1,1));\n" \
    "        float a=h10-h00,b=h01-h00,c=h11-h10-h01+h00,dt=end-start;\n" \
    "        float2 f0=x0+delta*start-float2(cell),e=delta*dt;\n" \
    "        if(dt>0.0f){\n" \
    "            float r=lumaReliefLastRoot(fade*c*e.x*e.y,\n" \
    "                fade*(a*e.x+b*e.y+c*(f0.x*e.y+f0.y*e.x))-dir.z*dt,\n" \
    "                fade*(h00+a*f0.x+b*f0.y+c*f0.x*f0.y)-dir.z*start,start,dt,maxRay);\n" \
    "            if(r>=0.0f){\n" \
    "                float t=start+r*dt;\n" \
    "                if(t>candidate&&t<maxRay)candidate=t;\n" \
    "            }\n" \
    "        }\n" \
    "        if(end>=limit){best=candidate;return true;}\n" \
    "        if(tx<=end)cell.x+=delta.x>0.0f?1:-1;\n" \
    "        if(ty<=end)cell.y+=delta.y>0.0f?1:-1;\n" \
    "        start=end;\n" \
    "    }\n" \
    "    return false;\n" \
    "}\n" \
    "// Anchored union, not additive depth. Bound the complete swept window\n" \
    "// before evaluating any ellipsoid, and retain only complete substrate on\n" \
    "// incomplete grain coverage. Same hash/jitter as the standalone path.\n" \
    "static float lumaReliefComposite(device const Node* nodes,uint nodeCount,LumaReliefDesc d,\n" \
    "        float2 uv,float3 dir,float footprint,float substrateFade,float maxRay,float substrate){\n" \
    "    if(d.mode!=1u)return substrate;\n" \
    "    float2 lattice=uv*d.metric/d.cell;\n" \
    "    if(!all(isfinite(lattice))||max(abs(lattice.x),abs(lattice.y))>=1048576.0f)return substrate;\n" \
    "    float fp=max(max(footprint/d.cell,\n" \
    "        max(abs(lattice.x),abs(lattice.y))*0.0000002384185791015625f),1e-8f);\n" \
    "    float fade=smoothstep(2.0f,8.0f,d.maxDiameter/d.cell/fp);\n" \
    "    float baseH=min(d.grainHeight,d.bound)/d.cell*fade;\n" \
    "    if(!(baseH>1e-6f))return substrate;\n" \
    "    float total=d.bound/d.cell,rayCells=maxRay/d.cell;\n" \
    "    float reach=min(total,total*substrateFade+baseH);\n" \
    "    float travel=min(rayCells,reach/dir.z);\n" \
    "    float2 sweep=dir.xy*travel;\n" \
    "    if(!all(isfinite(sweep))||any(abs(sweep)>float2(64.0f)))return substrate;\n" \
    "    float2 floored=floor(lattice),frac=lattice-floored,end=frac+sweep;\n" \
    "    int2 lo=int2(floor(min(frac,end)-.5f)),hi=int2(floor(max(frac,end)+.5f));\n" \
    "    int2 span=hi-lo+1;\n" \
    "    if(any(span<=int2(0))||span.x*span.y>64)return substrate;\n" \
    "    int2 origin=int2(floored);\n" \
    "    float best=substrate/d.cell;\n" \
    "    for(int y=lo.y;y<=hi.y;++y)for(int x=lo.x;x<=hi.x;++x){\n" \
    "        int2 key=origin+int2(x,y);\n" \
    "        if(d.density<1.0f&&lumaGrainRandom(d.seed,key,0u)>=d.density)continue;\n" \
    "        float2 jitter=float2(.35f)+.3f*float2(lumaGrainRandom(d.seed,key,1u),lumaGrainRandom(d.seed,key,2u));\n" \
    "        float z=0.0f;\n" \
    "        if(substrateFade>0.0f){\n" \
    "            float2 anchor=(float2(key)+jitter)*d.cell/d.metric;\n" \
    "            float2 texels=anchor*float2(d.width,d.height);\n" \
    "            if(!all(isfinite(texels))||max(abs(texels.x),abs(texels.y))>=1048576.0f)return substrate;\n" \
    "            float h=lumaReliefBilinear(nodes,nodeCount,d,anchor);\n" \
    "            if(!isfinite(h)||abs(h)>d.bound*(1.0f+1e-6f))return substrate;\n" \
    "            z=clamp(h/d.cell*substrateFade,-total,total);\n" \
    "        }\n" \
    "        float h=min(baseH,total-z);\n" \
    "        if(h<=1e-6f||z+h<=0.0f)continue;\n" \
    "        float ru=.5f*(d.minDiameter+(d.maxDiameter-d.minDiameter)*lumaGrainRandom(d.seed,key,3u))/d.cell;\n" \
    "        float rv=ru*(d.aspect+(1.0f-d.aspect)*lumaGrainRandom(d.seed,key,4u));\n" \
    "        if(ru<=1e-6f||rv<=1e-6f)continue;\n" \
    "        float2 centre=float2(x,y)+jitter-frac;\n" \
    "        float originRay=z/dir.z;\n" \
    "        if(originRay>=rayCells)continue;\n" \
    "        float3 q=float3((dir.xy*originRay-centre)/float2(ru,rv),0.0f);\n" \
    "        float3 direction=dir/float3(ru,rv,h);\n" \
    "        float a=dot(direction,direction),b=dot(q,direction),c=dot(q,q)-1.0f,disc=b*b-a*c;\n" \
    "        if(!isfinite(disc)||!(disc>=0.0f&&a>0.0f))continue;\n" \
    "        float local=(-b+sqrt(disc))/a,t=originRay+local;\n" \
    "        if(!isfinite(t)||t<=best||t>=rayCells||t*dir.z>total*(1.0f+1e-6f))continue;\n" \
    "        // Upper hemisphere only, matching the anchored CPU oracle.\n" \
    "        if((q+direction*local).z<0.0f)continue;\n" \
    "        best=t;\n" \
    "    }\n" \
    "    return best*d.cell;\n" \
    "}\n" \
    "static float lumaReliefDistance(device const Node* nodes,uint nodeCount,uint triangle,\n" \
    "        float u,float v,float baseHit,float limit,float2 cone,float3 e1,float3 e2,float3 direction){\n" \
    "    uint4 header=nodes[nodeCount].meta;\n" \
    "#if defined(LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY)\n" \
    "    if(header.x!=0x414c5233u||triangle>=header.y)return baseHit;\n" \
    "#else\n" \
    "    if(header.x!=0x414c5232u||triangle>=header.y)return baseHit;\n" \
    "#endif\n" \
    "    uint at=triangle*12u;\n" \
    "    if(!lumaReliefRange(at,12u,header.w)||alphaWord(nodes,nodeCount,at)!=0xfffffffdu)return baseHit;\n" \
    "    LumaReliefDesc d;\n" \
    "    if(!lumaReliefDescriptor(nodes,nodeCount,alphaWord(nodes,nodeCount,at+7u),d))return baseHit;\n" \
    "    float2 a=float2(alphaFloat(nodes,nodeCount,at+1u),alphaFloat(nodes,nodeCount,at+2u));\n" \
    "    float2 b=float2(alphaFloat(nodes,nodeCount,at+3u),alphaFloat(nodes,nodeCount,at+4u));\n" \
    "    float2 c=float2(alphaFloat(nodes,nodeCount,at+5u),alphaFloat(nodes,nodeCount,at+6u));\n" \
    "    float2 du=(b-a)*d.metric,dv=(c-a)*d.metric;\n" \
    "    float jac=du.x*dv.y-du.y*dv.x;\n" \
    "    if(!isfinite(jac)||abs(jac)<max(length(du)*length(dv),1e-30f)*1e-4f)return baseHit;\n" \
    "    float3 U=(e1*dv.y-e2*du.y)/jac,V=(e2*du.x-e1*dv.x)/jac;\n" \
    "    if(!all(isfinite(U))||!all(isfinite(V))||\n" \
    "       abs(dot(U,U)-1.0f)>.02f||abs(dot(V,V)-1.0f)>.02f||abs(dot(U,V))>.02f)return baseHit;\n" \
    "    U=normalize(U);V=normalize(V-U*dot(U,V));\n" \
    "    float3 face=cross(e1,e2);float n2=dot(face,face);\n" \
    "    if(!isfinite(n2)||!(n2>1e-20f))return baseHit;\n" \
    "    float3 N=face/sqrt(n2);\n" \
    "    if(abs(dot(normalize(cross(U,V)),N))<.995f)return baseHit;\n" \
    "    float3 dir=float3(dot(-direction,U),dot(-direction,V),dot(-direction,N));\n" \
    "    if(!all(isfinite(dir))||dir.z<.6f||abs(dot(dir,dir)-1.0f)>1e-3f)return baseHit;\n" \
    "    float2 uv=a*(1.0f-u-v)+b*u+c*v,texels=uv*float2(d.width,d.height);\n" \
    "    if(!all(isfinite(texels))||max(abs(texels.x),abs(texels.y))>=1048576.0f)return baseHit;\n" \
    "    float ratio=clamp(baseHit/max(limit,1e-6f),0.0f,1.0f);\n" \
    "    float radius=cone.x+(cone.y-cone.x)*ratio;\n" \
    "    float2 metricUv=uv*d.metric;\n" \
    "    float footprint=max(2.0f*radius/dir.z,max(abs(metricUv.x),abs(metricUv.y))*0.0000002384185791015625f);\n" \
    "    if(!isfinite(footprint)||footprint<0.0f)return baseHit;\n" \
    "    float2 density=float2(d.width,d.height)/d.metric;\n" \
    "    float fade=1.0f-smoothstep(.25f,1.0f,footprint*max(density.x,density.y));\n" \
    "    float2 travel=abs(dir.xy)*(d.bound*fade/dir.z);\n" \
    "    float scale=60.0f/max(60.0f,dot(travel,density));\n" \
    "    if(d.mode==1u)scale=min(scale,8.0f*d.cell/max(8.0f*d.cell,travel.x+travel.y));\n" \
    "    fade*=scale;\n" \
    "    float maxRay=baseHit-.001f,substrate=0.0f;\n" \
    "    if(!(maxRay>0.0f)||!lumaReliefSubstrate(nodes,nodeCount,d,uv,dir,fade,maxRay,substrate))return baseHit;\n" \
    "    float positive=lumaReliefComposite(nodes,nodeCount,d,uv,dir,footprint,fade,maxRay,substrate);\n" \
    "    if(!isfinite(positive)||positive<=0.0f||positive>2.0f*d.bound)return baseHit;\n" \
    "    float corrected=baseHit-positive;\n" \
    "    return corrected>.001f&&corrected<=baseHit?corrected:baseHit;\n" \
    "}\n" \
    "#endif\n"
#endif
