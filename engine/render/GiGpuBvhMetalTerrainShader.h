// Metal ALR3 terrain ray adapter; no new buffers or textures.
// Share the existing bounded interval state machine and ALR2 height decoder.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "MacroBoundedReliefSearchShaders.h"
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
#define AIVERSE_MSL_GI_BVH_TERRAIN_PREFIX ""
#define AIVERSE_MSL_GI_BVH_TERRAIN_BODY ""
#define AIVERSE_MSL_GI_BVH_TERRAIN ""
#else
#define AIVERSE_MSL_GI_BVH_TERRAIN_PREFIX \
    "#if defined(LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY)\n" \
    AIVERSE_MSL_MACRO_BOUNDED_RELIEF_SEARCH
#define AIVERSE_MSL_GI_BVH_TERRAIN_BODY \
    "// ALR3 terrain wire offsets are defined by LumaTerrainReliefWire.h.\n" \
    "struct LumaTerrainHeader {\n" \
    "    uint control,side,spacing,used,slots,phases,flags,detail;\n" \
    "    int2 cellOrigin,renderCell;\n" \
    "    float2 phaseCm;\n" \
    "    float strength,padding;\n" \
    "};\n" \
    "struct LumaTerrainSlot {\n" \
    "    LumaReliefDesc height;\n" \
    "    uint flags,index,mips,mipCount,detail;\n" \
    "    float2 slope,grainPhase;\n" \
    "    uint2 grainOrigin;\n" \
    "    float frequency,amplitude,bound,slopeMetres,blendSlope,lod;\n" \
    "    float4 rows;\n" \
    "    float2 phase;\n" \
    "    uint2 patch;\n" \
    "};\n" \
    "static bool lumaTerrainPacketValid(device const Node* nodes,uint nodeCount){\n" \
    "    if(nodeCount==0u||nodeCount>2u*65536u+4096u)return false;\n" \
    "    uint4 h=nodes[nodeCount].meta;\n" \
    "    // Metal buffer extent is certified by the immutable host packet;\n" \
    "    // all subsequent terrain offsets are checked against this word count.\n" \
    "    return h.x==0x414c5233u&&h.y>0u&&h.y<=65536u&&h.z<=256u&&\n" \
    "        h.w<=6000000u&&h.y<=h.w/12u&&h.z<=(h.w-h.y*12u)/4u&&\n" \
    "        isfinite(nodes[nodeCount].lo.x)&&nodes[nodeCount].lo.x>=0.0f&&nodes[nodeCount].lo.x<=20.0f;\n" \
    "}\n" \
    "static bool lumaTerrainHeader(device const Node* nodes,uint nodeCount,uint at,thread LumaTerrainHeader& out){\n" \
    "    uint words=nodes[nodeCount].meta.w;\n" \
    "    if(!lumaReliefRange(at,24u,words)||alphaWord(nodes,nodeCount,at)!=1u)return false;\n" \
    "    LumaTerrainHeader h;\n" \
    "    h.control=alphaWord(nodes,nodeCount,at+1u);uint count=alphaWord(nodes,nodeCount,at+2u);\n" \
    "    h.side=alphaWord(nodes,nodeCount,at+3u);\n" \
    "    h.cellOrigin=int2(as_type<int>(alphaWord(nodes,nodeCount,at+4u)),as_type<int>(alphaWord(nodes,nodeCount,at+5u)));\n" \
    "    h.spacing=alphaWord(nodes,nodeCount,at+6u);\n" \
    "    h.renderCell=int2(as_type<int>(alphaWord(nodes,nodeCount,at+7u)),as_type<int>(alphaWord(nodes,nodeCount,at+8u)));\n" \
    "    h.phaseCm=float2(alphaWord(nodes,nodeCount,at+9u),alphaWord(nodes,nodeCount,at+10u));\n" \
    "    h.used=alphaWord(nodes,nodeCount,at+12u);h.strength=alphaFloat(nodes,nodeCount,at+13u);\n" \
    "    h.detail=alphaWord(nodes,nodeCount,at+14u);h.slots=alphaWord(nodes,nodeCount,at+15u);\n" \
    "    h.phases=alphaWord(nodes,nodeCount,at+18u);h.flags=alphaWord(nodes,nodeCount,at+21u);\n" \
    "    h.padding=alphaFloat(nodes,nodeCount,at+22u);\n" \
    "    if(h.side<8u||h.side>1024u||count!=h.side*h.side||h.spacing<10u||h.spacing>100000u||\n" \
    "       any(h.cellOrigin<int2(-100000001))||any(h.cellOrigin>int2(100000001))||\n" \
    "       any(h.renderCell<int2(-100000001))||any(h.renderCell>int2(100000001))||\n" \
    "       any(h.phaseCm>=float2(h.spacing))||h.used==0u||!isfinite(h.strength)||h.strength<0.0f||h.strength>8.0f||\n" \
    "       h.detail<2u||h.detail>3u||h.flags>1u||!isfinite(h.padding)||h.padding<=0.0f||\n" \
    "       h.padding>nodes[nodeCount].lo.x||alphaWord(nodes,nodeCount,at+23u)!=0u||\n" \
    "       alphaWord(nodes,nodeCount,at+16u)!=32u||alphaWord(nodes,nodeCount,at+17u)!=28u||\n" \
    "       alphaWord(nodes,nodeCount,at+19u)!=4096u||alphaWord(nodes,nodeCount,at+20u)!=8u||\n" \
    "       !lumaReliefRange(h.control,count,words)||!lumaReliefRange(h.slots,32u*28u,words)||\n" \
    "       !lumaReliefRange(h.phases,4096u*8u,words))return false;\n" \
    "    out=h;return true;\n" \
    "}\n" \
    "static float2 lumaTerrainLinear(float4 rows,float2 p){\n" \
    "    return float2(dot(rows.xy,p),dot(rows.zw,p));\n" \
    "}\n" \
    "static float2 lumaTerrainUv(LumaTerrainSlot s,float2 p){return s.phase+lumaTerrainLinear(s.rows,p);}\n" \
    "static bool lumaTerrainDetailed(LumaTerrainSlot s,float2 p,float fp,float travel){\n" \
    "    float2 uv=lumaTerrainUv(s,p);\n" \
    "    return all(isfinite(uv))&&max(abs(uv.x),abs(uv.y))+travel*s.frequency<1024.0f&&fp*s.frequency<=1.0f;\n" \
    "}\n" \
    "static bool lumaTerrainSlot(device const Node* nodes,uint nodeCount,LumaTerrainHeader h,uint index,\n" \
    "        uint rotation,uint scale,thread LumaTerrainSlot& out){\n" \
    "    if(index>=32u||(h.used&(1u<<index))==0u)return false;\n" \
    "    uint at=h.slots+index*28u,words=nodes[nodeCount].meta.w;\n" \
    "    LumaTerrainSlot s={};\n" \
    "    s.index=index;s.flags=alphaWord(nodes,nodeCount,at);s.detail=alphaWord(nodes,nodeCount,at+23u);\n" \
    "    if((s.flags&~31u)!=0u||(s.flags&3u)==0u||s.detail<2u||s.detail>h.detail||\n" \
    "       (((s.flags&4u)!=0u)!=((s.flags&3u)==3u))||\n" \
    "       ((s.flags&2u)!=0u&&s.detail!=3u)||((s.flags&24u)!=0u&&(s.flags&1u)==0u))return false;\n" \
    "    LumaReliefDesc d={};\n" \
    "    d.encoding=1u;d.mode=(s.flags&4u)!=0u?1u:0u;\n" \
    "    d.width=alphaWord(nodes,nodeCount,at+1u);d.height=alphaWord(nodes,nodeCount,at+2u);\n" \
    "    d.data=alphaWord(nodes,nodeCount,at+3u);\n" \
    "    d.metric=float2(alphaFloat(nodes,nodeCount,at+5u),alphaFloat(nodes,nodeCount,at+6u));\n" \
    "    d.bound=alphaFloat(nodes,nodeCount,at+7u);\n" \
    "    s.slope=float2(alphaFloat(nodes,nodeCount,at+8u),alphaFloat(nodes,nodeCount,at+9u));\n" \
    "    if(!all(isfinite(d.metric))||any(d.metric<float2(1e-5f))||any(d.metric>float2(1e4f))||\n" \
    "       !isfinite(d.bound)||d.bound<=0.0f||d.bound>10.0f||2.0f*d.bound>h.padding)return false;\n" \
    "    if((s.flags&1u)!=0u){\n" \
    "        if(d.width<2u||d.height<2u||d.width>512u||d.height>512u||\n" \
    "           !all(isfinite(s.slope))||any(s.slope<=float2(0.0f)))return false;\n" \
    "        uint bytes=d.width*d.height*2u;\n" \
    "        if(alphaWord(nodes,nodeCount,at+4u)!=bytes||!lumaReliefRange(d.data,(bytes+3u)/4u,words))return false;\n" \
    "    }\n" \
    "    if((s.flags&2u)!=0u){\n" \
    "        d.seed=alphaWord(nodes,nodeCount,at+10u);d.cell=alphaFloat(nodes,nodeCount,at+11u);\n" \
    "        d.minDiameter=alphaFloat(nodes,nodeCount,at+12u);d.maxDiameter=alphaFloat(nodes,nodeCount,at+13u);\n" \
    "        d.grainHeight=alphaFloat(nodes,nodeCount,at+14u);d.aspect=alphaFloat(nodes,nodeCount,at+15u);\n" \
    "        d.density=alphaFloat(nodes,nodeCount,at+16u);\n" \
    "        s.grainOrigin=uint2(alphaWord(nodes,nodeCount,at+17u),alphaWord(nodes,nodeCount,at+18u));\n" \
    "        s.grainPhase=float2(alphaFloat(nodes,nodeCount,at+19u),alphaFloat(nodes,nodeCount,at+20u));\n" \
    "        if(!all(isfinite(float4(d.cell,d.minDiameter,d.maxDiameter,d.grainHeight)))||\n" \
    "           !isfinite(d.aspect)||!isfinite(d.density)||d.cell<1e-6f||d.cell>1e3f||\n" \
    "           d.minDiameter<=0.0f||d.maxDiameter<d.minDiameter||d.maxDiameter>d.cell||\n" \
    "           d.grainHeight<=0.0f||d.grainHeight>min(d.bound,.5f*d.cell)||\n" \
    "           d.aspect<=0.0f||d.aspect>1.0f||d.density<=0.0f||d.density>1.0f||\n" \
    "           !all(isfinite(s.grainPhase))||any(s.grainPhase<float2(0.0f))||any(s.grainPhase>=float2(1.0f)))return false;\n" \
    "    }\n" \
    "    s.mips=alphaWord(nodes,nodeCount,at+21u);s.mipCount=alphaWord(nodes,nodeCount,at+22u);\n" \
    "    if((s.flags&8u)!=0u){\n" \
    "        if(h.flags!=1u||s.mipCount==0u||s.mipCount>14u||!lumaReliefRange(s.mips,s.mipCount*4u,words))return false;\n" \
    "        uint w=alphaWord(nodes,nodeCount,s.mips),v=alphaWord(nodes,nodeCount,s.mips+1u);\n" \
    "        if(w==0u||v==0u||w>8192u||v>8192u)return false;\n" \
    "        // Every mip range is certified before any contrast sample.\n" \
    "        for(uint i=0u;i<s.mipCount;++i){\n" \
    "            uint row=s.mips+4u*i,bytes=w*v;\n" \
    "            if(alphaWord(nodes,nodeCount,row)!=w||alphaWord(nodes,nodeCount,row+1u)!=v||\n" \
    "               alphaWord(nodes,nodeCount,row+3u)!=bytes||\n" \
    "               !lumaReliefRange(alphaWord(nodes,nodeCount,row+2u),(bytes+3u)/4u,words)||\n" \
    "               ((w==1u&&v==1u)!=(i+1u==s.mipCount)))return false;\n" \
    "            w=max(1u,w/2u);v=max(1u,v/2u);\n" \
    "        }\n" \
    "    }else if(s.mipCount!=0u)return false;\n" \
    "    uint ph=h.phases+(index*128u+rotation*8u+scale)*8u;\n" \
    "    s.rows=float4(alphaFloat(nodes,nodeCount,ph),alphaFloat(nodes,nodeCount,ph+1u),\n" \
    "                  alphaFloat(nodes,nodeCount,ph+2u),alphaFloat(nodes,nodeCount,ph+3u));\n" \
    "    s.phase=float2(alphaFloat(nodes,nodeCount,ph+4u),alphaFloat(nodes,nodeCount,ph+5u));\n" \
    "    s.patch=uint2(alphaWord(nodes,nodeCount,ph+6u),alphaWord(nodes,nodeCount,ph+7u));\n" \
    "    s.frequency=length(s.rows.xy);\n" \
    "    if(!all(isfinite(s.rows))||!all(isfinite(s.phase))||any(s.phase<float2(0.0f))||\n" \
    "       any(s.phase>=float2(4.0f))||!isfinite(s.frequency)||s.frequency<=0.0f)return false;\n" \
    "    s.height=d;out=s;return true;\n" \
    "}\n" \
    "static bool lumaTerrainMargin(float2 frac,float metres,float spacing){\n" \
    "    float margin=metres/spacing;\n" \
    "    return margin<.5f&&all(frac>float2(margin))&&all(frac<float2(1.0f-margin));\n" \
    "}\n" \
    "static bool lumaTerrainPrepare(device const Node* nodes,uint nodeCount,thread LumaTerrainSlot& s,\n" \
    "        uint scale,bool noDetile,float2 p,float footprint,float precision){\n" \
    "    if((s.flags&1u)==0u||!lumaTerrainDetailed(s,p,footprint,0.0f))return false;\n" \
    "    LumaReliefDesc d=s.height;\n" \
    "    float2 uv=lumaTerrainUv(s,p);\n" \
    "    float factor=exp2((3.0f-float(scale))*.5f);\n" \
    "    float pitch=min(d.metric.x/float(d.width),d.metric.y/float(d.height))*factor;\n" \
    "    if(!(pitch>0.0f)||precision>=pitch*.125f||\n" \
    "       max(abs(uv.x),abs(uv.y))*0.0000002384185791015625f*float(max(d.width,d.height))>=.125f)return false;\n" \
    "    s.amplitude=factor*(1.0f-smoothstep(.25f,1.0f,max(footprint,precision)/pitch));\n" \
    "    s.bound=d.bound*min(1.0f,s.amplitude);\n" \
    "    s.slopeMetres=((s.slope.x+s.slope.y)*s.amplitude+(noDetile?0.0f:1.5f*s.bound))*s.frequency*1.0001f;\n" \
    "    if((s.flags&8u)!=0u){\n" \
    "        float extent=float(max(alphaWord(nodes,nodeCount,s.mips),alphaWord(nodes,nodeCount,s.mips+1u)));\n" \
    "        s.blendSlope=(2.0f*extent+(noDetile?0.0f:.75f))*s.frequency*1.0001f;\n" \
    "        s.lod=clamp(log2(max(1.0f,footprint*s.frequency*extent)),0.0f,float(s.mipCount-1u));\n" \
    "    }\n" \
    "    return isfinite(s.bound)&&isfinite(s.slopeMetres)&&isfinite(s.blendSlope)&&isfinite(s.lod);\n" \
    "}\n" \
    "static uint lumaTerrainDetileHash(uint2 patch,uint slot){\n" \
    "    return lumaGrainMix(patch.x*0x9e3779b9u^patch.y*0x85ebca6bu^slot*0xc2b2ae35u);\n" \
    "}\n" \
    "static float2 lumaTerrainQuarterTurn(float2 uv,uint turn){\n" \
    "    if(turn==1u)return float2(-uv.y,uv.x);\n" \
    "    if(turn==2u)return -uv;\n" \
    "    if(turn==3u)return float2(uv.y,-uv.x);\n" \
    "    return uv;\n" \
    "}\n" \
    "static float lumaTerrainContrast(device const Node* nodes,uint nodeCount,LumaTerrainSlot s,float2 uv){\n" \
    "    uint lo=uint(floor(s.lod)),hi=min(lo+1u,s.mipCount-1u);\n" \
    "    // Reuse the canonical UNORM8 repeat bilinear/trilinear decoder.\n" \
    "    float a=alphaLevel(nodes,nodeCount,s.mips+lo*4u,uv,13u);\n" \
    "    if(hi==lo)return a;\n" \
    "    return mix(a,alphaLevel(nodes,nodeCount,s.mips+hi*4u,uv,13u),s.lod-float(lo));\n" \
    "}\n" \
    "static float2 lumaTerrainSample(device const Node* nodes,uint nodeCount,LumaTerrainSlot s,\n" \
    "        bool noDetile,bool blend,float2 p){\n" \
    "    float2 uv=lumaTerrainUv(s,p),advance=floor(uv*.25f),phase=uv-4.0f*advance;\n" \
    "    uint2 patch=s.patch+as_type<uint2>(int2(advance));\n" \
    "    float2 f=smoothstep(float2(0.0f),float2(4.0f),phase);\n" \
    "    float h=0.0f,b=0.0f;\n" \
    "    for(uint i=0u;i<4u;++i){\n" \
    "        uint2 corner=uint2(i&1u,i>>1u);\n" \
    "        float weight=noDetile?(i==0u?1.0f:0.0f):(corner.x!=0u?f.x:1.0f-f.x)*(corner.y!=0u?f.y:1.0f-f.y);\n" \
    "        if(weight<=0.0f)continue;\n" \
    "        uint hash=noDetile?0u:lumaTerrainDetileHash(patch+corner,s.index);\n" \
    "        float2 at=lumaTerrainQuarterTurn(phase-4.0f*float2(corner),hash&3u)+\n" \
    "            float2(float((hash>>8u)&255u),float((hash>>16u)&255u))/256.0f;\n" \
    "        h+=weight*clamp(lumaReliefBilinear(nodes,nodeCount,s.height,at)*s.amplitude,-s.bound,s.bound);\n" \
    "        if(blend)b+=weight*lumaTerrainContrast(nodes,nodeCount,s,at);\n" \
    "    }\n" \
    "    return float2(clamp(h,-s.bound,s.bound),clamp(b,0.0f,1.0f));\n" \
    "}\n" \
    "static float lumaTerrainField(device const Node* nodes,uint nodeCount,LumaTerrainSlot a,LumaTerrainSlot b,\n" \
    "        bool mixed,bool noDetile,float weight,float strength,float2 p,float bound){\n" \
    "    float2 x=lumaTerrainSample(nodes,nodeCount,a,noDetile,strength>0.0f,p);\n" \
    "    if(!mixed)return x.x;\n" \
    "    float2 y=lumaTerrainSample(nodes,nodeCount,b,noDetile,strength>0.0f,p);\n" \
    "    if(strength>0.0f){\n" \
    "        float lo=(1.0f-weight)*exp2(strength*x.y),hi=weight*exp2(strength*y.y);\n" \
    "        weight=hi/(lo+hi);\n" \
    "    }\n" \
    "    return clamp(mix(x.x,y.x,weight),-bound,bound);\n" \
    "}\n" \
    "static float lumaTerrainCombined(device const Node* nodes,uint nodeCount,LumaTerrainSlot a,LumaTerrainSlot b,\n" \
    "        bool mixed,bool noDetile,uint scale,float weight,float strength,float2 p,float3 toward,float rise,\n" \
    "        float footprint,float precision,float2 frac,float spacing,float maxRay){\n" \
    "    if(!lumaTerrainPrepare(nodes,nodeCount,a,scale,noDetile,p,footprint,precision))return 0.0f;\n" \
    "    if(mixed){if(!lumaTerrainPrepare(nodes,nodeCount,b,scale,noDetile,p,footprint,precision))return 0.0f;}\n" \
    "    else b=a;\n" \
    "    if(strength>0.0f&&((a.flags&8u)==0u||(b.flags&8u)==0u))return 0.0f;\n" \
    "    float bound=max(a.bound,b.bound),slope=max(a.slopeMetres,b.slopeMetres)+\n" \
    "        (a.bound+b.bound)*.174f*strength*(a.blendSlope+b.blendSlope);\n" \
    "    float rate=length(toward.xz);\n" \
    "    if(!(bound>0.0f)||!isfinite(slope)||!isfinite(rate)||!isfinite(rise)||rise<=0.0f)return 0.0f;\n" \
    "    bool monotone=rise>1.1f*slope*rate;\n" \
    "    float4 searchParams=float4(0.0f);\n" \
    "    float extent=0.0f;\n" \
    "    if(monotone)extent=min(bound*1.0001f/rise,maxRay*.99999f);\n" \
    "    else{\n" \
    "        float error=bound*2e-6f+(4.0f*precision+2e-6f/min(a.frequency,b.frequency))*slope+4.0f*precision*rise;\n" \
    "        if(!macroPrepareBoundedRelief(bound,slope,rise,rate,maxRay,error,searchParams))return 0.0f;\n" \
    "        extent=searchParams.x;\n" \
    "    }\n" \
    "    if(!(extent>0.0f)||!isfinite(extent)||!lumaTerrainMargin(frac,extent*rate+footprint+precision,spacing)||\n" \
    "       !lumaTerrainDetailed(a,p,footprint,extent*rate)||!lumaTerrainDetailed(b,p,footprint,extent*rate))return 0.0f;\n" \
    "    float f0=lumaTerrainField(nodes,nodeCount,a,b,mixed,noDetile,weight,strength,p,bound);\n" \
    "    if(!isfinite(f0)||(monotone&&f0<=0.0f))return 0.0f;\n" \
    "    float hi=extent,lo=0.0f;\n" \
    "    float fhi=lumaTerrainField(nodes,nodeCount,a,b,mixed,noDetile,weight,strength,p+toward.xz*hi,bound)-rise*hi;\n" \
    "    if(!isfinite(fhi)||fhi>0.0f)return 0.0f;\n" \
    "    if(monotone){\n" \
    "        for(int i=0;i<18;++i){\n" \
    "            float mid=(lo+hi)*.5f;\n" \
    "            if(mid<=lo||mid>=hi)break;\n" \
    "            float f=lumaTerrainField(nodes,nodeCount,a,b,mixed,noDetile,weight,strength,p+toward.xz*mid,bound)-rise*mid;\n" \
    "            if(!isfinite(f))return 0.0f;\n" \
    "            if(f>0.0f)lo=mid;else hi=mid;\n" \
    "        }\n" \
    "        return hi-lo<=extent*.00001f?lo:0.0f;\n" \
    "    }\n" \
    "    MacroBoundedReliefSearch search;\n" \
    "    if(!macroBeginBoundedRelief(searchParams,f0,fhi,search))return 0.0f;\n" \
    "    for(int node=0;node<128;++node){\n" \
    "        float mid,witness;\n" \
    "        int action=macroStepBoundedRelief(search,mid,witness);\n" \
    "        if(action==2)return witness;\n" \
    "        if(action==3||action==4)return 0.0f;\n" \
    "        if(action==0){\n" \
    "            float f=lumaTerrainField(nodes,nodeCount,a,b,mixed,noDetile,weight,strength,p+toward.xz*mid,bound)-rise*mid;\n" \
    "            if(!macroSplitBoundedRelief(search,mid,f))return 0.0f;\n" \
    "        }\n" \
    "    }\n" \
    "    return 0.0f;\n" \
    "}\n" \
    "static bool lumaTerrainAxes(float3 e1,float3 e2,float2 du,float2 dv,float3 n,\n" \
    "        thread float3& U,thread float3& V){\n" \
    "    float jac=du.x*dv.y-du.y*dv.x;\n" \
    "    if(!isfinite(jac)||abs(jac)<max(length(du)*length(dv),1e-30f)*1e-4f)return false;\n" \
    "    U=(e1*dv.y-e2*du.y)/jac;V=(e2*du.x-e1*dv.x)/jac;\n" \
    "    if(!all(isfinite(U))||!all(isfinite(V))||abs(dot(U,U)-1.0f)>.02f||\n" \
    "       abs(dot(V,V)-1.0f)>.02f||abs(dot(U,V))>.02f)return false;\n" \
    "    U=normalize(U);V=normalize(V-U*dot(U,V));\n" \
    "    return abs(dot(normalize(cross(U,V)),n))>=.995f;\n" \
    "}\n" \
    "// Terrain grain keys are modulo 2^32 absolute cells. Anchor heights use\n" \
    "// the relative world-centre displacement, never a float-cast global key.\n" \
    "static float lumaTerrainGrains(device const Node* nodes,uint nodeCount,LumaTerrainSlot s,\n" \
    "        float2 p,float2 baseUv,float3 dir,float3 U,float3 V,float fp,float substrateFade,float maxRay,float substrate){\n" \
    "    LumaReliefDesc d=s.height;\n" \
    "    bool composite=(s.flags&4u)!=0u;\n" \
    "    float2 lattice=p/d.cell+s.grainPhase;\n" \
    "    if(!all(isfinite(lattice))||max(abs(lattice.x),abs(lattice.y))>=1048576.0f||\n" \
    "       !all(isfinite(dir))||dir.z<.6f||abs(dot(dir,dir)-1.0f)>1e-3f)return substrate;\n" \
    "    float footprint=max(max(fp/d.cell,max(abs(lattice.x),abs(lattice.y))*0.0000002384185791015625f),1e-8f);\n" \
    "    float baseH=d.grainHeight/d.cell*smoothstep(2.0f,8.0f,d.maxDiameter/d.cell/footprint);\n" \
    "    if(!(baseH>1e-6f))return substrate;\n" \
    "    float2 floored=floor(lattice),frac=lattice-floored;\n" \
    "    int2 origin=int2(floored),lo=int2(-1),hi=int2(1);\n" \
    "    float total=d.bound/d.cell,rayCells=maxRay/d.cell;\n" \
    "    if(composite){\n" \
    "        float2 sweep=dir.xy*min(rayCells,min(total,total*substrateFade+baseH)/dir.z);\n" \
    "        if(!all(isfinite(sweep))||any(abs(sweep)>float2(64.0f)))return substrate;\n" \
    "        lo=int2(floor(min(frac,frac+sweep)-.5f));hi=int2(floor(max(frac,frac+sweep)+.5f));\n" \
    "        int2 span=hi-lo+1;\n" \
    "        if(any(span<=int2(0))||span.x*span.y>64)return substrate;\n" \
    "    }\n" \
    "    float best=substrate/d.cell;\n" \
    "    for(int y=lo.y;y<=hi.y;++y)for(int x=lo.x;x<=hi.x;++x){\n" \
    "        int2 key=as_type<int2>(s.grainOrigin+as_type<uint2>(origin+int2(x,y)));\n" \
    "        if(d.density<1.0f&&lumaGrainRandom(d.seed,key,0u)>=d.density)continue;\n" \
    "        float2 jitter=.35f+.3f*float2(lumaGrainRandom(d.seed,key,1u),lumaGrainRandom(d.seed,key,2u));\n" \
    "        float2 centre=float2(x,y)+jitter-frac;\n" \
    "        float z=0.0f;\n" \
    "        if(composite&&substrateFade>0.0f){\n" \
    "            float2 offset=(U.xz*centre.x+V.xz*centre.y)*d.cell;\n" \
    "            float2 anchor=baseUv+lumaTerrainLinear(s.rows,offset);\n" \
    "            float2 texels=anchor*float2(d.width,d.height);\n" \
    "            if(!all(isfinite(texels))||max(abs(texels.x),abs(texels.y))>=1048576.0f)return substrate;\n" \
    "            float h=lumaReliefBilinear(nodes,nodeCount,d,anchor);\n" \
    "            if(!isfinite(h)||abs(h)>d.bound*(1.0f+1e-6f))return substrate;\n" \
    "            z=clamp(h*substrateFade/d.cell,-total,total);\n" \
    "        }\n" \
    "        float h=composite?min(baseH,total-z):baseH;\n" \
    "        if(h<=1e-6f||z+h<=0.0f)continue;\n" \
    "        float ru=.5f*(d.minDiameter+(d.maxDiameter-d.minDiameter)*lumaGrainRandom(d.seed,key,3u))/d.cell;\n" \
    "        float rv=ru*(d.aspect+(1.0f-d.aspect)*lumaGrainRandom(d.seed,key,4u));\n" \
    "        if(ru<=1e-6f||rv<=1e-6f)continue;\n" \
    "        float start=z/dir.z;\n" \
    "        if(start>=rayCells)continue;\n" \
    "        float3 q=float3((dir.xy*start-centre)/float2(ru,rv),0.0f),rd=dir/float3(ru,rv,h);\n" \
    "        float a=dot(rd,rd),b=dot(q,rd),c=dot(q,q)-1.0f,disc=b*b-a*c;\n" \
    "        if(!isfinite(disc)||!(disc>=0.0f&&a>0.0f))continue;\n" \
    "        float localT=(-b+sqrt(disc))/a,t=start+localT;\n" \
    "        if(!isfinite(t)||t<=best||t>=rayCells||\n" \
    "           (composite&&t*dir.z>total*(1.0f+1e-6f))||(q+rd*localT).z<0.0f)continue;\n" \
    "        best=t;\n" \
    "    }\n" \
    "    return best*d.cell;\n" \
    "}\n" \
    "static float lumaTerrainDistance(device const Node* nodes,uint nodeCount,uint triangle,\n" \
    "        float u,float v,float baseHit,float limit,float2 cone,float3 a,float3 e1,float3 e2,float3 direction){\n" \
    "    uint4 header=nodes[nodeCount].meta;\n" \
    "    if(triangle>=header.y)return baseHit;\n" \
    "    uint at=triangle*12u;\n" \
    "    if(!lumaReliefRange(at,12u,header.w)||alphaWord(nodes,nodeCount,at)!=0xfffffffcu)return baseHit;\n" \
    "    LumaTerrainHeader h;\n" \
    "    if(!lumaTerrainHeader(nodes,nodeCount,alphaWord(nodes,nodeCount,at+7u),h))return baseHit;\n" \
    "    float3 face=cross(e1,e2);float n2=dot(face,face);\n" \
    "    if(!isfinite(n2)||n2<=1e-20f)return baseHit;\n" \
    "    float3 n=face/sqrt(n2),toward=-direction;\n" \
    "    float nd=dot(toward,n);\n" \
    "    if(n.y<=.99f||nd<.6f||!all(isfinite(toward))||abs(dot(toward,toward)-1.0f)>1e-3f)return baseHit;\n" \
    "    float2 p=(a+e1*u+e2*v).xz;\n" \
    "    float spacing=float(h.spacing)*.01f;\n" \
    "    float2 local=(p+h.phaseCm*.01f)/spacing,cell=floor(local),frac=local-cell;\n" \
    "    // Keep integer origin subtraction exact. Bound the float-to-int\n" \
    "    // conversion before reading a near control word.\n" \
    "    if(!all(isfinite(local))||any(abs(cell)>float2(200001024.0f)))return baseHit;\n" \
    "    int2 rel=int2(cell)+(h.renderCell-h.cellOrigin);\n" \
    "    if(any(rel<int2(0))||any(rel>=int2(h.side)))return baseHit;\n" \
    "    uint word=alphaWord(nodes,nodeCount,h.control+uint(rel.y)*h.side+uint(rel.x));\n" \
    "    if((word&~0x03ffffffu)!=0u)return baseHit;\n" \
    "    uint base=word&31u,overlay=(word>>5u)&31u,weight=(word>>10u)&255u;\n" \
    "    uint rotation=(word>>18u)&15u,scale=(word>>22u)&7u;\n" \
    "    bool noDetile=(word&(1u<<25u))!=0u,mixed=weight>0u&&weight<255u&&base!=overlay;\n" \
    "    if((h.used&(1u<<base))==0u||(h.used&(1u<<overlay))==0u)return baseHit;\n" \
    "    uint primary=weight==255u?overlay:base;\n" \
    "    LumaTerrainSlot s;\n" \
    "    if(!lumaTerrainSlot(nodes,nodeCount,h,primary,rotation,scale,s))return baseHit;\n" \
    "    float precision=max(abs(p.x),abs(p.y))*0.0000002384185791015625f;\n" \
    "    float fp=max(2.0f*mix(cone.x,cone.y,clamp(baseHit/max(limit,1e-6f),0.0f,1.0f))/nd,precision);\n" \
    "    float maxRay=baseHit-.001f,positive=0.0f;\n" \
    "    if(!isfinite(fp)||fp<0.0f||maxRay<=0.0f)return baseHit;\n" \
    "    if(mixed||!noDetile||scale!=3u){\n" \
    "        LumaTerrainSlot b=s;\n" \
    "        if(mixed&&!lumaTerrainSlot(nodes,nodeCount,h,overlay,rotation,scale,b))return baseHit;\n" \
    "        positive=lumaTerrainCombined(nodes,nodeCount,s,b,mixed,noDetile,scale,float(weight)/255.0f,\n" \
    "            mixed?h.strength:0.0f,p,toward,nd/n.y,fp,precision,frac,spacing,maxRay);\n" \
    "    }else{\n" \
    "        LumaReliefDesc d=s.height;\n" \
    "        float2 uv=lumaTerrainUv(s,p);float substrateFade=0.0f;\n" \
    "        float3 U,V;\n" \
    "        if((s.flags&1u)!=0u){\n" \
    "            float pitch=min(d.metric.x/float(d.width),d.metric.y/float(d.height));\n" \
    "            if(precision>=pitch*.125f||!lumaTerrainMargin(frac,d.bound/.6f+fp+precision,spacing)||\n" \
    "               !lumaTerrainDetailed(s,p,fp,d.bound/.6f))return baseHit;\n" \
    "            if(!lumaTerrainAxes(e1,e2,lumaTerrainLinear(s.rows,e1.xz)*d.metric,\n" \
    "                lumaTerrainLinear(s.rows,e2.xz)*d.metric,n,U,V))return baseHit;\n" \
    "            float3 dir=float3(dot(toward,U),dot(toward,V),nd);\n" \
    "            float heightFp=max(fp,max(abs(uv.x*d.metric.x),abs(uv.y*d.metric.y))*0.0000002384185791015625f);\n" \
    "            substrateFade=1.0f-smoothstep(.25f,1.0f,heightFp/pitch);\n" \
    "            if(!lumaReliefSubstrate(nodes,nodeCount,d,uv,dir,substrateFade,maxRay,positive))return baseHit;\n" \
    "        }\n" \
    "        if((s.flags&2u)!=0u&&rotation==0u&&n.y>.99999f){\n" \
    "            float guard=2.0f*d.cell+((s.flags&4u)!=0u?d.bound/.6f:0.0f);\n" \
    "            if(precision<d.cell*.125f&&lumaTerrainMargin(frac,guard+fp+precision,spacing)&&\n" \
    "               lumaTerrainAxes(e1,e2,e1.xz,e2.xz,n,U,V)){\n" \
    "                float3 dir=float3(dot(toward,U),dot(toward,V),nd);\n" \
    "                positive=lumaTerrainGrains(nodes,nodeCount,s,p,uv,dir,U,V,fp,substrateFade,maxRay,positive);\n" \
    "            }\n" \
    "        }\n" \
    "    }\n" \
    "    if(!isfinite(positive)||positive<=0.0f||positive>h.padding)return baseHit;\n" \
    "    float corrected=baseHit-positive;\n" \
    "    return corrected>.001f&&corrected<=baseHit?corrected:baseHit;\n" \
    "}\n" \
    "#endif\n"

#define AIVERSE_MSL_GI_BVH_TERRAIN \
    AIVERSE_MSL_GI_BVH_TERRAIN_PREFIX AIVERSE_MSL_GI_BVH_TERRAIN_BODY
#endif
