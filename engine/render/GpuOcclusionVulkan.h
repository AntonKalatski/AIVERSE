#pragma once
#include "../spatial/HzbOcclusion.h"
#include <string>
namespace aiverse::render::occlusion_vk {
// Only the farthest opaque depth is needed. R32F storage is core Vulkan.
// VkShaderCompiler translates clip Z from GL and the Vulkan viewport has
// positive height, so the halving (GL clip) convention applies.
// Farthest-depth reduction and the occlusion test are SPATIUM's
// (engine/spatial/HzbOcclusion.h, halving convention); this file only binds
// them to Vulkan textures and the indirect command partition.
inline const std::string& depth(){
    static const std::string s=spatial::hzbReduceTextureGlsl(spatial::HzbConvention::halving());
    return s;
}
inline const std::string& filter(){
    static const std::string s=std::string(R"GLSL(
layout(local_size_x=64) in;
struct Args {uint count,instances,first; int base; uint firstInstance;};
layout(std430,binding=12) readonly buffer Records { vec4 records[]; };
layout(std430,binding=13) readonly buffer Original { Args original[]; };
layout(std430,binding=14) writeonly buffer Early { Args early[]; };
layout(std430,binding=15) buffer Late { Args late[]; };
layout(std140,binding=16) uniform Params { mat4 vp; uint count,levels,stride,recheck; };
layout(binding=4) uniform sampler2D t0;
layout(binding=5) uniform sampler2D t1;
layout(binding=6) uniform sampler2D t2;
layout(binding=7) uniform sampler2D t3;
layout(binding=8) uniform sampler2D t4;
layout(binding=9) uniform sampler2D t5;
layout(binding=10) uniform sampler2D t6;
layout(binding=11) uniform sampler2D t7;
// Static bindings also work without descriptor indexing.
float depthAt(uint level,ivec2 p) {
    switch(level) {
    case 0u:return texelFetch(t0,p,0).r;
    case 1u:return texelFetch(t1,p,0).r;
    case 2u:return texelFetch(t2,p,0).r;
    case 3u:return texelFetch(t3,p,0).r;
    case 4u:return texelFetch(t4,p,0).r;
    case 5u:return texelFetch(t5,p,0).r;
    case 6u:return texelFetch(t6,p,0).r;
    default:return texelFetch(t7,p,0).r;
    }
}
)GLSL")+
        "#define HZB_DEPTH(l,q) depthAt(l,q)\n"+spatial::hzbHiddenGlsl(spatial::HzbConvention::halving())+R"GLSL(
bool hidden(uint r){
    return hzbHidden(vp*mat4(records[r],records[r+1],records[r+2],records[r+3]),records[r+4].xyz,records[r+5].xyz,
                     textureSize(t0,0),levels);
}
void main(){
    uint i=gl_GlobalInvocationID.x;
    if(i>=count)return;
    if(recheck!=0u&&late[i].instances==0u)return;
    Args cmd=original[i];
    bool occluded=cmd.instances!=0u&&hidden(i*stride);
    if(recheck==0u){
        early[i]=cmd;
        if(occluded)early[i].instances=0u;
        late[i]=cmd;
        if(!occluded)late[i].instances=0u;
    }else if(occluded)late[i].instances=0u;
}
)GLSL";
    return s;
}
}
