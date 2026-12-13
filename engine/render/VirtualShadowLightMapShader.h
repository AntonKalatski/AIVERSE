// Opt-in legacy XZ light-map receiver. This is intentionally NOT full
// world-position material visibility: the receiver is the existing light's
// authored ground plane, shared by every consumer of the legacy light map.
#pragma once
#include "LightShaders.h"
#include "VirtualShadowLocalSamplingShaders.h"
#include <string>
#include <string_view>

namespace aiverse::render {
struct alignas(16) LocalVsmLightMapUniforms {
    float spotVP[16]{};
    float spotInfo[4]{};
    LocalShadowSampleUniforms local{};
};
static_assert(sizeof(LocalVsmLightMapUniforms)==496);
namespace local_vsm_light_map_shader {
inline bool replace(std::string& s,std::string_view a,std::string_view b){
    auto i=s.find(a);
    if(i==std::string::npos||s.find(a,i+a.size())!=std::string::npos)return false;
    s.replace(i,a.size(),b);return true;
}
inline std::string glsl(){
    std::string s=shaders::kLightMapFS;
    if(!replace(s,"layout(std140) uniform U0 { mat4 u_spotVP; vec4 u_spotInfo; };",
        std::string(local_vsm_sampling_shader::glslStruct)+
        "layout(std140) uniform U0 { mat4 u_spotVP; vec4 u_spotInfo; LocalVsmSampleU u_local; };")||
       !replace(s,"uniform highp sampler2DShadow tex0;",
          "uniform highp sampler2DShadow tex0;\nuniform highp sampler2D tex1;\nuniform highp sampler2DArray tex2;\n"+
          local_vsm_sampling_shader::glslHelpers())||
       !replace(s,"    if (v_cone.x > -1.5)",R"vsm(    vec3 receiver=vec3(v_src.x+v_uv.x*v_cone.z,v_src.z+0.05,v_src.y+v_uv.y*v_cone.z);
    float visibility=-1.0;
    if(f>0.0)visibility=localVsmVisibility(u_local,receiver,0.0,tex1,tex2);
    if (v_cone.x > -1.5))vsm")||
       !replace(s,"if (v_src.w > 0.5 && f > 0.0)","if (visibility < 0.0 && v_src.w > 0.5 && f > 0.0)")||
       !replace(s,"    o_color = vec4(v_col * f, 1.0);",
          "    if(visibility>=0.0)f*=visibility;\n    o_color = vec4(v_col * f, 1.0);"))return {};
    return s;
}
inline std::string metal(){
    std::string s=shaders::kLightMapMSL;
    if(!replace(s,"struct MapU { float4x4 spotVP; float4 spotInfo; };",
        std::string(local_vsm_sampling_shader::metalStruct)+local_vsm_sampling_shader::metalHelpers()+
        "\nstruct MapU { float4x4 spotVP; float4 spotInfo; LocalVsmSampleU sampleData; };")||
       !replace(s,"sampler s0 [[sampler(0)]]) {",
          "sampler s0 [[sampler(0)]], depth2d<float> tex1 [[texture(1)]], texture2d_array<float,access::read> tex2 [[texture(2)]]) {")||
       !replace(s,"    if (in.cone.x > -1.5)",R"vsm(    float3 receiver=float3(in.src.x+in.uv.x*in.cone.z,in.src.z+0.05,in.src.y+in.uv.y*in.cone.z);
    float visibility=-1.0;
    if(f>0.0)visibility=localVsmVisibility(u.sampleData,receiver,0.0,tex1,tex2);
    if (in.cone.x > -1.5))vsm")||
       !replace(s,"if (in.src.w > 0.5 && f > 0.0)","if (visibility < 0.0 && in.src.w > 0.5 && f > 0.0)")||
       !replace(s,"    return float4(in.col * f, 1.0);",
          "    if(visibility>=0.0)f*=visibility;\n    return float4(in.col * f, 1.0);"))return {};
    return s;
}
}
} // namespace aiverse::render
