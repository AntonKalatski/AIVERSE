#pragma once
#include "StrataVulkanIndirectContract.h"
#include <cstring>
#include <span>

namespace aiverse::render::strata {

// Test/acceptance entry only. Reuse the actual rigid pooled source and
// original-primitive fallback contract. No production draw handle escapes.
inline bool dispatchSpatialIndirectProbe(gfx::Device& d,GpuClusterCulling& selector,
    const GpuMetadataScene& owner,const std::string& key,const Model& model,
    const ModelAsset& asset,const GpuSceneInstance& instance,const GpuPassConfig& view,
    bool hasShadowOrReflection,const SpatialDiagnosticInput& input,
    GpuPassConfig& guardedView,GpuSelectionSubmission& out){
    out={};
    const auto metadata=owner.findCasterMetadata(key,model,asset);
    GpuMetadataScene::IndexBinding binding;
    VulkanIndirectContract contract;
    GpuPassConfig guarded{};
    if(!metadata.valid()||metadata!=input.metadata||
       !owner.indexBinding(key,model,binding)||
       !prepareVulkanIndirectPrimitiveContract(d,model,asset,binding,
           instance.primitiveIndex,view,hasShadowOrReflection,contract,guarded))return false;
    if(!selector.dispatchVerifiedSpatialIndirectProbe(d,metadata,instance,guarded,input,out))
        return false;
    guardedView=guarded;return true;
}

// The safety pass disables all tail commands on failure but need not clear
// their unused firstIndex/baseVertex fields. For successful selection the
// clear pass must leave every unused field zero. Compare in GPU atomic
// output order, since range and command occupy the same slot.
inline bool validateSpatialIndirectBytes(std::span<const uint8_t> bytes,
    const GpuSelectionReadback& readback,const GpuPassConfig& guarded){
    using Command=gfx::DrawIndexedIndirectCommand;
    if(!guarded.maxOutputClusters||guarded.maxOutputClusters>2048||
       bytes.size()!=size_t(guarded.maxOutputClusters)*sizeof(Command)||
       guarded.baseVertex<0)return false;
    const auto& c=readback.counters;
    if(readback.status==GpuSelectionReadback::Status::ReadbackFailed)return false;
    const bool failed=c.invalid||c.overflow||c.produced>guarded.maxOutputClusters;
    if(!failed&&(!readback.valid()||readback.ranges.size()!=c.produced))return false;
    if(failed&&(!guarded.gpuFallbackEnabled||!guarded.gpuFallbackIndexCount||
       guarded.gpuFallbackIndexCount%3||guarded.gpuFallbackBaseVertex!=guarded.baseVertex||
       uint64_t(guarded.gpuFallbackFirstIndex)+guarded.gpuFallbackIndexCount>UINT32_MAX))
        return false;
    for(uint32_t i=0;i<guarded.maxOutputClusters;++i){
        Command actual;
        std::memcpy(&actual,bytes.data()+size_t(i)*sizeof(Command),sizeof(Command));
        if(failed){
            if(i==0){
                if(actual.indexCount!=guarded.gpuFallbackIndexCount||actual.instanceCount!=1||
                   actual.firstIndex!=guarded.gpuFallbackFirstIndex||
                   actual.baseVertex!=guarded.gpuFallbackBaseVertex||actual.firstInstance)return false;
            }else if(actual.indexCount||actual.instanceCount)return false;
        }else if(i<c.produced){
            const auto& range=readback.ranges[i];
            if(range.reserved||!range.indexCount||range.indexCount%3||
               uint64_t(range.gpuFirstIndex)+range.indexCount>UINT32_MAX||
               actual.indexCount!=range.indexCount||actual.instanceCount!=1||
               actual.firstIndex!=range.gpuFirstIndex||actual.baseVertex!=guarded.baseVertex||
               actual.firstInstance)return false;
        }else if(actual.indexCount||actual.instanceCount||actual.firstIndex||
                 actual.baseVertex||actual.firstInstance)return false;
    }
    return true;
}

} // namespace aiverse::render::strata
