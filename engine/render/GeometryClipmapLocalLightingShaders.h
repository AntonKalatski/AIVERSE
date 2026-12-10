// Reuse canonical LightSystem diffuse/specular evaluation in ordinary
// terrain colour. Vertex/material prefix, VT, far control and MACRO
// appearance remain unchanged. No analytic depth.
#pragma once
#include "engine/render/GeometryClipmapMacroShaders.h"
#include "engine/render/LightShaders.h"

namespace aiverse::render {
inline constexpr int kGeometryClipmapLocalLightUniformSlot=6;
inline constexpr int geometryClipmapLocalLightTextureSlot(bool vt,bool far) {
    return (vt?13:7)+(far?1:0);
}
inline constexpr size_t geometryClipmapLocalLightKey(bool seam,bool vt,bool far,bool appearance) {
    return size_t(seam)+2u*size_t(far)+4u*size_t(appearance)+8u*size_t(vt);
}
namespace shaders {
inline GeometryClipmapPbrShaderSource geometryClipmapLocalLightShaderSource(
        bool transition,bool vt,bool far,bool appearance) {
    auto s=appearance?geometryClipmapMacroShaderSource(transition,vt,far):
        far?geometryClipmapFarControlShaderSource(transition,vt,false):
        vt?geometryClipmapVirtualShaderSource(transition,false):geometryClipmapPbrShaderSource(transition);
    const char* lights=vt?(far?AIVERSE_GLSL_LIGHTS_AT("U6","tex14"):
                               AIVERSE_GLSL_LIGHTS_AT("U6","tex13")):
                         (far?AIVERSE_GLSL_LIGHTS_AT("U6","tex8"):
                              AIVERSE_GLSL_LIGHTS_AT("U6","tex7"));
    terrainVirtualReplace(s.fragment,"void main() {",std::string("\n")+lights+"\nvoid main() {");
    terrainVirtualReplace(s.fragment,"    vec3 col=terrainDielectricPbr(",
        "    float localRough=clamp(s.roughness,0.045,1.0);\n"
        "    vec3 localDiffuse,localSpecular;float localAmbient;\n"
        "    dynLight(v_position,normal,V,localRough,localDiffuse,localSpecular,localAmbient,clamp(s.ao,0.0,1.0));\n"
        "    ambient*=localAmbient;shadow*=cloudShade(v_position);\n"
        "    vec3 col=terrainDielectricPbr(");
    terrainVirtualReplace(s.fragment,"    col=mix(col,rtsDecodeScene(u_fog.rgb)",
        "    col+=max(s.base,vec3(0.0))*localDiffuse+(0.04+0.15*(1.0-localRough))*localSpecular;\n"
        "    col=mix(col,rtsDecodeScene(u_fog.rgb)");
#if !defined(__EMSCRIPTEN__)
    const auto slot=std::to_string(geometryClipmapLocalLightTextureSlot(vt,far));
    const std::string entry="fragment float4 fs_main(VOut in [[stage_in]],";
    terrainVirtualReplace(s.metal,entry,std::string("\n")+AIVERSE_MSL_LIGHTS+"\n"+entry+
        "constant LightU& terrainLights [[buffer(7)]],texture2d<float> terrainLightMap [[texture("+slot+
        ")]],sampler terrainLightSampler [[sampler("+slot+")]],");
    terrainVirtualReplace(s.metal,"    float3 col=terrainDielectricPbr(",
        "    float localRough=clamp(s.roughness,0.045,1.0);\n"
        "    float3 localDiffuse,localSpecular;float localAmbient;\n"
        "    dynLight(terrainLights,terrainLightMap,terrainLightSampler,in.world,normal,V,localRough,localDiffuse,localSpecular,localAmbient,clamp(s.ao,0.0,1.0));\n"
        "    ambient*=localAmbient;shadow*=cloudShade(terrainLights,in.world);\n"
        "    float3 col=terrainDielectricPbr(");
    terrainVirtualReplace(s.metal,"    col=mix(col,rtsDecodeScene(f.fog.rgb)",
        "    col+=max(s.base,float3(0.0))*localDiffuse+(0.04+0.15*(1.0-localRough))*localSpecular;\n"
        "    col=mix(col,rtsDecodeScene(f.fog.rgb)");
#endif
    return s;
}
} // namespace shaders
} // namespace aiverse::render
