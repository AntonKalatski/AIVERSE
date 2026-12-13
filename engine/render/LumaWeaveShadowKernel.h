// Opt-in hybrid variants of the existing diffuse/PBR direct kernels.
// Keep the original shader strings unchanged, including checked alpha,
// relief and GPU-refit variants. Exact and stochastic use the same lookup.
#pragma once
#include "LumaWeaveFullscreenMetalShader.h"
#include "LumaWeavePbrMetalShader.h"
#include "LumaWeaveVulkanShaders.h"
#include "VirtualShadowLocalSamplingShaders.h"
#include <string>
#include <string_view>

namespace aiverse::render {
namespace luma_vsm_kernel {
inline bool replaceOnce(std::string& s,std::string_view from,std::string_view to){
    const auto at=s.find(from);
    if(at==std::string::npos||s.find(from,at+from.size())!=std::string::npos)return false;
    s.replace(at,from.size(),to);return true;
}
// Decode the compact sidecar as 16-byte words. CPU validates all lengths,
// ordinal/identity, stamp and map bytes; kernel rechecks version, route,
// ordinal and both key halves. No lookup by truncated key.
inline constexpr char lookupBody[]=R"(
LVK_FN float lumaVsmLookup(uint id,LumaLight light,vec3 world,vec3 normal,LVK_ARGS){
    if(light.settings.z<=.5)return 1.0;
    uvec4 head=LVK_WORD(0u);
    if(head.x!=1u||head.y!=LVK_COUNT||id>=head.y||head.z>16u||
       head.w!=48u+32u*head.y)return -1.0;
    uvec4 identity=LVK_WORD(3u+id*2u),route=LVK_WORD(4u+id*2u);
    if(identity.x!=light.identity.x||identity.y!=light.identity.y||
       route.z!=id||route.w!=light.identity.z)return -1.0;
    if(route.x==4u)return 1.0;
    if(route.x==2u||route.x>4u||route.y>=head.z||route.w>1u||
       (identity.z==0u&&identity.w==0u))return -1.0;
    uint start=head.w/16u+route.y*26u;
    LocalVsmSampleU u;
    u.position=LVK_FLOAT(LVK_WORD(start));
    u.layoutInfo=LVK_FLOAT(LVK_WORD(start+1u));
    for(uint f=0u;f<6u;++f){
        uint row=start+2u+f*4u;
        u.faces[f].right=LVK_FLOAT(LVK_WORD(row));
        u.faces[f].up=LVK_FLOAT(LVK_WORD(row+1u));
        u.faces[f].forward=LVK_FLOAT(LVK_WORD(row+2u));
        u.faces[f].params=LVK_FLOAT(LVK_WORD(row+3u));
    }
    // Same receiver offset as the existing BVH path. Near-plane/edge
    // failures or incomplete filters return negative and trace normally.
    return localVsmVisibility(u,world+normal*.02,0.0,atlas,table);
}
)";
inline std::string metalLookup(bool diagnostics=false){
    auto helpers=local_vsm_sampling_shader::metalHelpers();
    if(!replaceOnce(helpers,"constant LocalVsmSampleU& u","thread const LocalVsmSampleU& u"))return {};
    auto result=std::string(local_vsm_sampling_shader::metalStruct)+helpers+R"(
#define vec3 float3
#define uvec4 uint4
#define LVK_FN inline
#define LVK_ARGS device const uint4* words,uint sourceCount,depth2d<float> atlas,texture2d_array<float,access::read> table
#define LVK_COUNT sourceCount
#define LVK_WORD(i) words[i]
#define LVK_FLOAT(v) as_type<float4>(v)
)"+lookupBody+R"(
#undef vec3
#undef uvec4
#undef LVK_FN
#undef LVK_ARGS
#undef LVK_COUNT
#undef LVK_WORD
#undef LVK_FLOAT
)";
    if(diagnostics){
        if(!replaceOnce(result,"device const uint4* words,uint sourceCount,",
            "device uint4* words,uint counterWord,uint sourceCount,"))return {};
        const auto count=R"(atomic_fetch_add_explicit(reinterpret_cast<device atomic_uint*>(words+counterWord)+)";
        auto hit=[&](int i){return std::string(count)+std::to_string(i)+",1u,memory_order_relaxed);";};
        if(!replaceOnce(result,"if(light.settings.z<=.5)return 1.0;","if(light.settings.z<=.5){"+hit(3)+"return 1.0;}")||
           !replaceOnce(result,"head.w!=48u+32u*head.y)return -1.0;",
              "head.w!=48u+32u*head.y){"+hit(5)+"return -1.0;}")||
           !replaceOnce(result,"route.z!=id||route.w!=light.identity.z)return -1.0;",
              "route.z!=id||route.w!=light.identity.z){"+hit(5)+"return -1.0;}")||
           !replaceOnce(result,"if(route.x==4u)return 1.0;","if(route.x==4u){"+hit(3)+"return 1.0;}")||
           !replaceOnce(result,"(identity.z==0u&&identity.w==0u))return -1.0;",
              "(identity.z==0u&&identity.w==0u)){"+hit(2)+"return -1.0;}")||
           !replaceOnce(result,"return localVsmVisibility(u,world+normal*.02,0.0,atlas,table);",
              "float v=localVsmVisibility(u,world+normal*.02,0.0,atlas,table);if(v>=0.0){"+hit(0)+"}else{"+hit(1)+"}return v;"))return {};
    }
    return result;
}
inline std::string glslLookup(bool diagnostics=false){
    auto result=std::string(local_vsm_sampling_shader::glslStruct)+local_vsm_sampling_shader::glslHelpers()+R"(
layout(set=0,binding=9) uniform sampler2D lumaVsmAtlas;
layout(set=0,binding=10) uniform sampler2DArray lumaVsmTable;
#define LVK_FN
#define LVK_ARGS uint wordBase,uint sourceCount,sampler2D atlas,sampler2DArray table
#define LVK_COUNT sourceCount
#define LVK_WORD(i) cellData[wordBase+(i)]
#define LVK_FLOAT(v) uintBitsToFloat(v)
)"+lookupBody+R"(
#undef LVK_FN
#undef LVK_ARGS
#undef LVK_COUNT
#undef LVK_WORD
#undef LVK_FLOAT
)";
    if(diagnostics){
        if(!replaceOnce(result,"uint wordBase,uint sourceCount,","uint wordBase,uint counterWord,uint sourceCount,"))return {};
        if(!replaceOnce(result,"if(light.settings.z<=.5)return 1.0;","if(light.settings.z<=.5){atomicAdd(cellData[counterWord].w,1u);return 1.0;}")||
           !replaceOnce(result,"head.w!=48u+32u*head.y)return -1.0;",
              "head.w!=48u+32u*head.y){atomicAdd(cellData[counterWord+1u].y,1u);return -1.0;}")||
           !replaceOnce(result,"route.z!=id||route.w!=light.identity.z)return -1.0;",
              "route.z!=id||route.w!=light.identity.z){atomicAdd(cellData[counterWord+1u].y,1u);return -1.0;}")||
           !replaceOnce(result,"if(route.x==4u)return 1.0;","if(route.x==4u){atomicAdd(cellData[counterWord].w,1u);return 1.0;}")||
           !replaceOnce(result,"(identity.z==0u&&identity.w==0u))return -1.0;",
             "(identity.z==0u&&identity.w==0u)){atomicAdd(cellData[counterWord].z,1u);return -1.0;}")||
           !replaceOnce(result,"return localVsmVisibility(u,world+normal*.02,0.0,atlas,table);",
             "float v=localVsmVisibility(u,world+normal*.02,0.0,atlas,table);if(v>=0.0)atomicAdd(cellData[counterWord].x,1u);else atomicAdd(cellData[counterWord].y,1u);return v;"))return {};
    }
    return result;
}
inline std::string metal(bool pbr,bool diagnostics=false){
    std::string s=pbr?AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR:AIVERSE_MSL_LUMAWEAVE_FULLSCREEN;
    const auto helper=metalLookup(diagnostics);
    if(helper.empty()||!replaceOnce(s,"kernel void cs_main(",helper+"\nkernel void cs_main(")||
       !replaceOnce(s,"constant LumaScreenParams& p [[buffer(8)]],",
          "device const uint4* vsmWords [[buffer(6)]],\n    depth2d<float> vsmAtlas [[texture(6)]],\n    texture2d_array<float,access::read> vsmTable [[texture(7)]],\n    constant LumaScreenParams& p [[buffer(8)]],")||
       !replaceOnce(s,"LumaLight selected=lights[0];","LumaLight selected=lights[0];uint selectedId=0u;"))return {};
    if(pbr){
        if(!replaceOnce(s,"selected=light;","selected=light;selectedId=id;")||
           !replaceOnce(s,"if(light.settings.z>.5f && p.control.x!=0u) {",
              "float visibility=lumaVsmLookup(id,light,world,N,vsmWords,p.limits.x,vsmAtlas,vsmTable);\n"
              "            if(visibility>=0.0f){exact+=rgb*visibility;continue;}\n"
              "            if(light.settings.z>.5f && p.control.x!=0u) {")||
           !replaceOnce(s,"bool occluded=false;","float visibility=lumaVsmLookup(selectedId,selected,world,N,vsmWords,p.limits.x,vsmAtlas,vsmTable);\n"
              "        bool occluded=false;")||
           !replaceOnce(s,"if(selected.settings.z>.5f && p.control.x!=0u) {",
              "if(visibility<0.0f && selected.settings.z>.5f && p.control.x!=0u) {")||
           !replaceOnce(s,"if(!occluded)direct+=contribution*(totalWeight/selectedWeight);",
              "if(!occluded)direct+=contribution*(totalWeight/selectedWeight)*(visibility>=0.0f?visibility:1.0f);"))return {};
    }else{
        if(!replaceOnce(s,"weight=w;selected=l;contribution=c;break;","weight=w;selected=l;selectedId=id;contribution=c;break;")||
           !replaceOnce(s,"if(l.settings.z>.5f && p.control.x!=0u) {",
              "float visibility=lumaVsmLookup(id,l,world,normal,vsmWords,p.limits.x,vsmAtlas,vsmTable);\n"
              "            if(visibility>=0.0f){exact+=c*visibility;continue;}\n"
              "            if(l.settings.z>.5f && p.control.x!=0u) {")||
           !replaceOnce(s,"bool blocked=false;","float visibility=lumaVsmLookup(selectedId,selected,world,normal,vsmWords,p.limits.x,vsmAtlas,vsmTable);\n"
              "        bool blocked=false;")||
           !replaceOnce(s,"if(selected.settings.z>.5f && p.control.x!=0u) {",
              "if(visibility<0.0f && selected.settings.z>.5f && p.control.x!=0u) {")||
           !replaceOnce(s,"if(!blocked)direct+=contribution*(totalWeight/weight);",
              "if(!blocked)direct+=contribution*(totalWeight/weight)*(visibility>=0.0f?visibility:1.0f);"))return {};
    }
    if(diagnostics){
        if(!replaceOnce(s,"device const uint4* vsmWords [[buffer(6)]]","device uint4* vsmWords [[buffer(6)]]"))return {};
        // Both lookup calls need the exact counter offset. Keep all other
        // shader variants and shadow-ratio code unchanged.
        const std::string from="vsmWords,p.limits.x",to="vsmWords,uint(p.prevEye.y),p.limits.x";
        size_t at=0,n=0;while((at=s.find(from,at))!=std::string::npos){s.replace(at,from.size(),to);at+=to.size();++n;}
        if(n!=2)return {};
        const std::string rayCount="atomic_fetch_add_explicit(reinterpret_cast<device atomic_uint*>(vsmWords+uint(p.prevEye.y))+4,1u,memory_order_relaxed);";
        if(pbr){
            if(!replaceOnce(s,"if(!lumaShadowVisible(light,world,N,shadowRng,triangles,nodes,p.control.x,float2(pixelRadius,lumaSourceRadius(light))))continue;",
                "const float3 origin=world+N*.02f;const float3 ray=lumaShadowTarget(light,origin,shadowRng)-origin;const float distance=length(ray);"
                "if(distance>.05f){"+rayCount+"const float limit=distance-.03f;if(traceBvh(origin,ray/distance,limit,triangles,nodes,p.control.x).distance<limit)continue;}")||
               !replaceOnce(s,"occluded=traceBvh(",rayCount+"occluded=traceBvh("))return {};
        }else if(!replaceOnce(s,"if(traceBvh(start,ray/distance,limit,triangles,nodes,",rayCount+"if(traceBvh(start,ray/distance,limit,triangles,nodes,")||
                  !replaceOnce(s,"blocked=traceBvh(",rayCount+"blocked=traceBvh("))return {};
    }
    return s;
}
inline std::string glsl(bool pbr,bool diagnostics=false){
    std::string s=pbr?luma_vk::kDirectPbr:luma_vk::kDirect;
    if(!replaceOnce(s,"void main() {",glslLookup(diagnostics)+"\nvoid main() {")||
       !replaceOnce(s,"LumaLight selected=lights[0];","LumaLight selected=lights[0];uint selectedId=0u;")||
       !replaceOnce(s,"weight=w;selected=l;contribution=c;break;","weight=w;selected=l;selectedId=id;contribution=c;break;")||
       !replaceOnce(s,"if(l.settings.z>0.5 && p.control.x!=0u) {",
          "float visibility=lumaVsmLookup(id,l,world,normal,uint(p.prevEye.x),p.limits.x,lumaVsmAtlas,lumaVsmTable);\n"
          "            if(visibility>=0.0){exact+=c*visibility;continue;}\n"
          "            if(l.settings.z>0.5 && p.control.x!=0u) {")||
       !replaceOnce(s,"bool blocked=false;","float visibility=lumaVsmLookup(selectedId,selected,world,normal,uint(p.prevEye.x),p.limits.x,lumaVsmAtlas,lumaVsmTable);\n"
          "        bool blocked=false;")||
       !replaceOnce(s,"if(selected.settings.z>0.5 && p.control.x!=0u) {",
          "if(visibility<0.0 && selected.settings.z>0.5 && p.control.x!=0u) {")||
       !replaceOnce(s,"if(!blocked)direct+=contribution*(totalWeight/weight);",
          "if(!blocked)direct+=contribution*(totalWeight/weight)*(visibility>=0.0?visibility:1.0);"))return {};
    if(diagnostics){
        if(!replaceOnce(s,"readonly buffer Cells { uvec4 cellData[]; };","buffer Cells { uvec4 cellData[]; };"))return {};
        const std::string from="uint(p.prevEye.x),p.limits.x",to="uint(p.prevEye.x),uint(p.prevEye.y),p.limits.x";
        size_t at=0,n=0;while((at=s.find(from,at))!=std::string::npos){s.replace(at,from.size(),to);at+=to.size();++n;}
        if(n!=2)return {};
        const std::string rayCount="atomicAdd(cellData[uint(p.prevEye.y)+1u].x,1u);";
        if(!replaceOnce(s,"if(!lumaShadowVisible(l,world,normal,shadowRng,vec2(pixelRadius,lumaSourceRadius(l))))continue;",
            "vec3 start=world+normal*0.02;vec3 ray=lumaShadowTarget(l,start,shadowRng)-start;float distance=length(ray);"
            "if(distance>0.05){"+rayCount+"float limit=distance-0.03;if(traceDistance(start,ray/distance,limit,p.control.x)<limit)continue;}")||
           !replaceOnce(s,"blocked=traceDistance(",rayCount+"blocked=traceDistance("))return {};
    }
    return s;
}
} // namespace luma_vsm_kernel
} // namespace aiverse::render
