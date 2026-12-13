// Shared HDR environment-atlas lookups (Renderer3D::setModelEnvironment atlas: 4 GGX prefilter bands
// of 130x66 texels + split-sum BRDF LUT at rows 331..459). One definition used by the PBR model shader
// (ModelShaders.h, AIVERSE_MODEL_ENVIRONMENT) and by the RT hit shading (RtHitShading.h); the macros
// expand to exactly the text the model shader always had, so its sources are unchanged.
// GLSL form reads the globals `tex13` (sampler2D) and `u_environment` (x = rotation, y = intensity);
// a consumer with other names #defines them before the macro.
#pragma once
#include "engine/gfx/MetalShaderSource.h"

#define AIVERSE_GLSL_ENVIRONMENT_BAND R"(vec3 environmentBand(vec3 d,float band) {
    float u=fract(atan(d.z,d.x)/6.28318530718+0.5+u_environment.x/6.28318530718);
    float v=acos(clamp(d.y,-1.0,1.0))/3.14159265359;
    float atlasHeight=float(textureSize(tex13,0).y);
    return texture(tex13,vec2((1.0+u*128.0)/130.0,(band*66.0+1.0+v*64.0)/atlasHeight)).rgb*u_environment.y;
}
vec2 environmentBrdf(float ndv,float rough,vec2 fallback) {
    if(textureSize(tex13,0)!=ivec2(130,460))return fallback;
    return texture(tex13,vec2((1.0+clamp(ndv,0.0,1.0)*128.0)/130.0,(331.0+clamp(rough,0.0,1.0)*128.0)/460.0)).rg;
}
)"

#define AIVERSE_MSL_ENVIRONMENT_BAND AIVERSE_MSL_SOURCE(R"(static float3 environmentBand(texture2d<float> env,sampler smp,float4 params,float3 d,float band){
    float u=fract(atan2(d.z,d.x)/6.28318530718f+0.5f+params.x/6.28318530718f);
    float v=acos(clamp(d.y,-1.0f,1.0f))/3.14159265359f;
    return env.sample(smp,float2((1.0f+u*128.0f)/130.0f,(band*66.0f+1.0f+v*64.0f)/float(env.get_height()))).rgb*params.y;
}
static float2 environmentBrdf(texture2d<float> env,sampler smp,float ndv,float rough,float2 fallback){
    if(env.get_width()!=130u||env.get_height()!=460u)return fallback;
    return env.sample(smp,float2((1.0f+clamp(ndv,0.0f,1.0f)*128.0f)/130.0f,(331.0f+clamp(rough,0.0f,1.0f)*128.0f)/460.0f)).rg;
}
)")
