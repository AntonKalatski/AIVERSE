// Every terrain shader variant body the GameTerrainRender owner can request
// (TerrainRenderer::pipeline and the staged pipeline in GameTerrainRender.cpp):
// host prelude (GameClient.cpp), variant #defines, kTerrainVS / kTerrainFS.
// The backend adds its own head: GfxGL.cpp compileStart (#version + precision
// + colorShaderPrefix) or vk::translateGlsl (Vulkan). Used by
// terrain_webgl_glsl (GL / GLES / WebGL2) and terrain_vulkan_glsl (SPIR-V).
#pragma once
#include "engine/view/game/GameTerrainShaders.h"
#include <string>
#include <utility>
#include <vector>

enum class TerrainGlslTarget { GL33, GLES3, Vulkan };

struct TerrainGlslBody {
    std::string name;
    bool linear = false;  // HDR / linear-target program (Device::hdrPipeline)
    std::string vertex;
    std::string fragment;
};

inline std::vector<TerrainGlslBody> terrainGlslBodies(TerrainGlslTarget target) {
    std::vector<TerrainGlslBody> out;
    namespace gs = aiverse::game::shaders;
    const bool gles = target == TerrainGlslTarget::GLES3;
    // Host preludes (GameClient.cpp): none (desktop), mobile GLSL (GLES and mobile Vulkan),
    // mobile + hardware shadow compare (touch GLES).
    const std::vector<std::pair<std::string, std::string>> preludes{
        {"", ""},
        {"nogrid", "#define AIVERSE_NO_LIGHT_GRID 1\n"},
        {"nogrid-hw", "#define AIVERSE_NO_LIGHT_GRID 1\n#define AIVERSE_HW_SHADOW 1\n"},
    };
    for (const auto& [preName, prelude] : preludes)
    for (int linear = 0; linear < 2; ++linear)
    for (int tier = 0; tier < 3; ++tier)
    for (int detail = 0; detail < 2; ++detail)
    for (int gi = 0; gi < 3; ++gi)             // 0 off, 1 dynamic GI, 2 compact GI (GLES, tier 0, no detail)
    for (int single = 0; single < 2; ++single) // AIVERSE_MOBILE_SINGLE_COMPARE (staged, tier 0, no GI / detail)
    for (int atlas = 0; atlas < 2; ++atlas) {  // layer normal atlas: GL33 only
        if (target == TerrainGlslTarget::GL33 && !preName.empty()) continue;
        if (target == TerrainGlslTarget::Vulkan && preName == "nogrid-hw") continue;
        if (gi == 2 && (!gles || tier != 0 || detail)) continue;
        if (single && (tier != 0 || detail || gi)) continue;
        if (atlas && target != TerrainGlslTarget::GL33) continue;
        const std::string def = "#define TERRAIN_TIER " + std::to_string(tier) +
            "\n#define TERRAIN_DETAIL " + std::to_string(detail) + "\n" +
            (single ? "#define AIVERSE_MOBILE_SINGLE_COMPARE 1\n" : "") +
            (gi ? "#define DYNAMIC_GI 1\n#define DYNAMIC_GI_TERRAIN 1\n" : "") +
            (gi == 2 ? "#define DYNAMIC_GI_TERRAIN_COMPACT 1\n" : "") +
            "#define TERRAIN_GL_NORMAL_ATLAS " + std::to_string(atlas) + "\n";
        const std::string name = "terrain-t" + std::to_string(tier) + (detail ? "-detail" : "") +
            (gi == 1 ? "-gi" : gi == 2 ? "-compactgi" : "") + (single ? "-single" : "") +
            (atlas ? "-atlas" : "") + (linear ? "-hdr" : "") + (preName.empty() ? "" : "-" + preName);
        out.push_back({name, linear != 0, prelude + def + gs::kTerrainVS, prelude + def + gs::kTerrainFS});
    }
    return out;
}
