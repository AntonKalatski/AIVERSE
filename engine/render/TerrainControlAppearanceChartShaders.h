#pragma once
#include "engine/render/GeometryClipmapVirtualShaders.h"
#include "engine/render/MacroAppearanceShaders.h"

namespace aiverse::render::shaders {
// Specialize only the planar-to-cell conversion. Pigment, footprint,
// sediment orientation and filtering continue to use the MACRO kernel.
inline std::string terrainAppearanceChartKernel(bool metal) {
#if defined(__EMSCRIPTEN__)
    if(metal)return {};
#endif
    const std::string source=metal?macro::kAppearanceMsl:macro::kAppearanceGlsl;
    const std::string f=metal?"float2":"vec2", i=metal?"int2":"ivec2",
                      u=metal?"uint2":"uvec2", u4=metal?"uint4":"uvec4";
    const auto start=source.find((metal?"float3":"vec3")+std::string(" macroRefineAlbedo("));
    const auto end=source.find("\n}",start)+2;
    auto body=source.substr(start,end-start);
    terrainVirtualReplace(body,u4+" keys) {",u4+" keys, "+u4+" plain, "+u4+" evenBand, "+u4+" oddBand, "+u4+" fineBand) {");
    const auto addPhase=[&](const std::string& scale,const std::string& origin,const std::string& channel){
        terrainVirtualReplace(body,"q=p/"+scale+";","q=p/"+scale+"+"+f+"("+origin+".zw)*2.3283064365386963e-10;");
        terrainVirtualReplace(body,"macroNoise(keys.x^"+channel+","+i+"(floor(q))",
            "macroNoise(keys.x^"+channel+","+i+"("+origin+".xy+"+u+"("+i+"(floor(q))))");
    };
    addPhase("fineScale","fineBand","0x23ccb491u");
    addPhase("metric.z","plain","0xe828a99bu");
    terrainVirtualReplace(body,"        if (!macroFinite2(lattice)",
        "        "+u4+" origin=(i&1u)!=0u?oddBand:evenBand;\n"
        "        "+u+" carry=i==0u?"+u+"(0u):origin.zw>>(32u-i);\n"
        "        "+u+" cellOrigin=(origin.xy<<i)+carry;\n"
        "        lattice+="+f+"(origin.zw<<i)*2.3283064365386963e-10;\n"
        "        if (!macroFinite2(lattice)");
    terrainVirtualReplace(body,i+" cell = "+i+"(floorCell);",
        i+" cell = "+i+"(cellOrigin+"+u+"("+i+"(floorCell)));");
    return body+"\n";
}
}
