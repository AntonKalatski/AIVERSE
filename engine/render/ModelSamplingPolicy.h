// Shared, allocation-free model pipeline/binding resource admission.
// A graph that cannot fit the RHI uses the authored base PBR material rather
// than dropping geometry or binding out-of-range fragment texture slots.
#pragma once
#include <algorithm>
#include <cstddef>
namespace aiverse::render {
struct ModelSamplingPlan {
    bool graph=false,virtualTexture=false,alphaR8=false,graphBudgetFallback=false;
    int graphSlot=13,atlasSlot=13,tableSlot=14,dynamicGiSlot=13;
};

inline ModelSamplingPlan modelSamplingPlan(int slots,size_t sources,bool graph,
        bool graphUsesVirtual,bool availableVirtual,bool dynamicGi,
        bool availableAlphaR8,bool allowVirtual) {
    ModelSamplingPlan plan;plan.graph=graph&&sources<=4;
    plan.graphBudgetFallback=graph&&!plan.graph;
    for(int attempt=0;attempt<2;++attempt) {
        const int count=plan.graph?int(sources):0;
        plan.alphaR8=!plan.graph&&availableAlphaR8;
        plan.atlasSlot=plan.graph?13+count:13;plan.tableSlot=plan.atlasSlot+1;
        plan.virtualTexture=allowVirtual&&availableVirtual&&(!plan.graph||graphUsesVirtual)&&plan.tableSlot<slots;
        plan.dynamicGiSlot=plan.virtualTexture?std::max(plan.tableSlot+1,plan.alphaR8?16:0):13;
        if(dynamicGi&&plan.dynamicGiSlot>=slots) {
            plan.virtualTexture=false;plan.dynamicGiSlot=13;
        }
        plan.graphSlot=13+(dynamicGi&&!plan.virtualTexture?1:0);
        if(plan.graph&&(sources>4||plan.graphSlot+count>slots)) {
            plan.graph=false;plan.graphBudgetFallback=true;continue;
        }
        break;
    }
    return plan;
}
// Texture slots a colour/shadow model permutation occupies (Renderer3D::modelPipeline sd.textureSlots):
// the next one is the first free slot (reflection probe atlas, when < the device budget).
inline int modelUsedTextureSlots(const ModelSamplingPlan& plan,size_t graphTextures,bool shadow,
        bool dynamicGi,bool environment) {
    int slots=plan.alphaR8 ? 16 : plan.virtualTexture ? plan.tableSlot+1 :
        (plan.graph && graphTextures ? plan.graphSlot+int(graphTextures) : shadow ? 9 : 13);
    slots=std::max(slots,dynamicGi ? plan.dynamicGiSlot+1 : 0);
    if(environment)slots=std::max(slots,14);
    return slots;
}
// Slots a MACRO permutation adds: height tex13 (modes 3/4), the wind graph
// moved to tex14+ and the GI atlas moved to tex14 (or tex16 with wind).
// The reflection probe atlas then takes the first slot after them.
inline int modelMacroUsedTextureSlots(int macroMode,bool macroGi,bool macroWind,size_t graphTextures) {
    if(!macroMode)return 0;
    int slots=14; // U6 + tex13 are reserved for every MACRO permutation
    if(macroWind)slots=std::max(slots,14+int(graphTextures));
    if(macroGi)slots=std::max(slots,(macroWind?16:14)+1);
    return slots;
}
} // namespace aiverse::render
