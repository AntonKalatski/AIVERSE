#pragma once
#include <aiverselib/modeling/Modeling.h>

namespace aiverse::modeling {
struct FurBuild {
    size_t texels = 0;
    std::map<std::string, std::pair<int, int>> tiles;
    Json reports = Json::array();
};
int furMaterial(Model& model, int base, const Json& spec, FurBuild& state, const std::atomic<bool>* cancel);
uint32_t appendFurTufts(Mesh& mesh, const Json& spec);
void addFurLods(Model& model, uint32_t tufts, uint32_t verticesPerTuft, uint32_t surfaceIndices);
} // namespace aiverse::modeling
