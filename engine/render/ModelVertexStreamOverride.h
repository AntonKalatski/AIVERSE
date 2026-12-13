// Render-side compatibility gate for opt-in compute-generated ModelVertex
// streams (e.g. VIVID). No dependency on character animation or any game.
#pragma once

#include "Model.h"
#include <cstdint>
#include <limits>

namespace aiverse::render {

enum class ModelVertexOverrideStatus : std::uint8_t {
    Disabled,
    Ready,
    MissingBuffer,
    InvalidVertexCount,
    UnsupportedSharedGeometry,
    UnsupportedGeometryData
};

// A compute-generated stream must contain the FULL 60B indexed ModelVertex
// layout. Independent meshes/LODs share one per-model vertex index space.
// Do not use an override with a pooled/base-vertex draw; the provided buffer
// is a dedicated model-relative stream, not the global geometry pool.
inline ModelVertexOverrideStatus modelVertexOverrideStatus(
        const Model& model, gfx::BufferHandle buffer,
        std::uint32_t vertexCount) noexcept {
    if (!buffer.valid())
        return vertexCount ? ModelVertexOverrideStatus::MissingBuffer
                           : ModelVertexOverrideStatus::Disabled;
    if (!vertexCount || !model.vb.valid() || !model.ib.valid())
        return ModelVertexOverrideStatus::InvalidVertexCount;
    if (model.geometryPoolPage || model.gpuBaseVertex || model.gpuFirstIndex)
        return ModelVertexOverrideStatus::UnsupportedSharedGeometry;
    if (model.geometry)
        return ModelVertexOverrideStatus::UnsupportedGeometryData;
    std::uint64_t end = 0;
    for (const auto& mesh : model.meshes) {
        for (const auto& prim : mesh.primitives) {
            if (!prim.vertexCount || !prim.indexCount) continue;
            const auto last = std::uint64_t(prim.firstVertex) + prim.vertexCount;
            if (last > std::numeric_limits<std::uint32_t>::max())
                return ModelVertexOverrideStatus::InvalidVertexCount;
            if (last > end) end = last;
        }
    }
    // A model may still retain its original CPU vertices before upload. In
    // that case validate exact size; after upload the primitive index ranges
    // provide the strongest available count without retaining CPU geometry.
    if (!end || vertexCount < end ||
        (!model.vertices.empty() && model.vertices.size() != vertexCount))
        return ModelVertexOverrideStatus::InvalidVertexCount;
    return ModelVertexOverrideStatus::Ready;
}

// The same backend/type/extent contract is used by actual raster submission
// and by all checked caster captures. The existing Metal path retains its
// established buffer-type compatibility; Vulkan must prove immutable
// storage+vertex usage and a live indexed source in this GPU submission.
inline bool modelVertexOverrideBackendSupported(const gfx::Device& dev){
    const auto b=dev.info().backend;
    return b==gfx::Backend::Metal||
           (b==gfx::Backend::Vulkan&&dev.supportsComputeGeometryRead());
}
inline bool modelVertexOverrideGpuReady(const gfx::Device& dev,const Model& model,
        gfx::BufferHandle stream,uint32_t count){
    if(!modelVertexOverrideBackendSupported(dev)||stream==model.ib||
       modelVertexOverrideStatus(model,stream,count)!=ModelVertexOverrideStatus::Ready)return false;
    if(dev.info().backend==gfx::Backend::Metal)return true;
    if(!dev.gpuHealthy()||!dev.frameSerial()||!dev.gpuSubmissionFence()||
       !dev.computeVertexStreamReadable(stream)||!dev.computeIndexStreamReadable(model.ib))return false;
    gfx::BufferInfo vb{},ib{};
    if(!dev.bufferInfo(stream,vb)||!dev.bufferInfo(model.ib,ib)||
       uint64_t(count)*sizeof(ModelVertex)>vb.logicalBytes)return false;
    for(const auto& mesh:model.meshes)for(const auto& p:mesh.primitives){
        if(!p.indexCount)continue;
        const uint64_t end=uint64_t(p.firstIndex)+p.indexCount;
        if(!p.vertexCount||uint64_t(p.firstVertex)+p.vertexCount>count||
           end>std::numeric_limits<uint32_t>::max()||end*sizeof(uint32_t)>ib.logicalBytes)return false;
    }
    return true;
}

} // namespace aiverse::render
