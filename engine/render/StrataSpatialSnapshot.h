#pragma once
#include "StrataGpuCulling.h"
#include "engine/spatial/LegacyClipEnvelope.h"
#include "engine/spatial/MortonSnapshotDelta.h"
#include <cstring>
#include <set>
#include <utility>

namespace aiverse::render::strata {

// CPU-side prepared packet, not an uploaded-buffer or GPU lease receipt.
// Do not use this packet alone to set SpatialDiagnosticInput::certified.
// All ordinals are preserved, including disabled instances.
struct PreparedSpatialSnapshot {
    const GpuMetadataScene* owner=nullptr;
    const Model* model=nullptr;
    const ModelAsset* asset=nullptr;
    std::string sourceKey;
    gfx::BufferHandle metadata{};
    uint64_t sourceRevision=0;
    uint64_t frameSerial=0;
    std::vector<GpuSceneInstance> instances;
    std::vector<spatial::GpuBounds> bounds;
    spatial::GpuBounds domain{};
    spatial::GpuQueryParams query{};
    float viewProjection[16]{};
};

// Refuse unsupported selector modes and stale metadata, preserving out.
// The caller owns the source and passes the exact selector instance list.
inline bool prepareSpatialSnapshot(const GpuMetadataScene& owner,
    const std::string& key, const Model& model, const ModelAsset& asset,
    const std::vector<GpuSceneInstance>& instances, const GpuPassConfig& pass,
    uint64_t frameSerial, PreparedSpatialSnapshot& out) {
    if (!frameSerial || instances.empty() || instances.size()>4096 ||
        !pass.frustumCull || pass.hysteresisFraction!=0.f ||
        pass.maxRasterIndexCount || pass.gpuFallbackEnabled ||
        pass.width<=0 || pass.height<=0 || !pass.maxOutputClusters ||
        !std::isfinite(pass.errorThresholdPixels) || pass.errorThresholdPixels<=0.f)
        return false;
    PreparedSpatialSnapshot next;
    next.metadata=owner.findCasterMetadata(key,model,asset);
    if (!next.metadata.valid()) return false;
    next.owner=&owner; next.model=&model; next.asset=&asset;
    next.sourceKey=key; next.sourceRevision=model.geometryRevision;
    next.frameSerial=frameSerial;
    next.instances=instances;
    std::memcpy(next.viewProjection,pass.viewProjection.m,sizeof(next.viewProjection));
    std::vector<spatial::LegacyClipInstance> clip;
    clip.reserve(instances.size());
    next.bounds.reserve(instances.size());
    std::set<uint32_t> tokens;
    for (const auto& instance:instances) {
        if (instance.enabled>1 || instance.reserved ||
            !instance.instanceToken || !tokens.insert(instance.instanceToken).second)
            return false;
        ClusterBounds local;
        if (!owner.localClusterBounds(key,model,asset,instance.primitiveIndex,local))
            return false;
        spatial::LegacyClipInstance input;
        for (size_t a=0;a<3;++a) {
            input.local.lo[a]=local.min[a];
            input.local.hi[a]=local.max[a];
        }
        std::memcpy(input.objectToWorld,instance.objectToWorld,sizeof(input.objectToWorld));
        spatial::GpuBounds world;
        if (!spatial::affineWorldBounds(input.local,input.objectToWorld,world)) return false;
        if (next.bounds.empty()) next.domain=world;
        else for (size_t a=0;a<3;++a) {
            next.domain.lo[a]=std::min(next.domain.lo[a],world.lo[a]);
            next.domain.hi[a]=std::max(next.domain.hi[a],world.hi[a]);
        }
        next.bounds.push_back(world);
        clip.push_back(input);
    }
    if (!spatial::legacyClipEnvelope(next.viewProjection,clip,next.query)) return false;
    out=std::move(next);
    return true;
}

// Recheck the live owner and exact instance/VP input before upload.
// The owner/model/asset must still be alive; this does not extend lifetimes.
inline bool matchesSpatialSnapshot(const PreparedSpatialSnapshot& packet,
    const GpuMetadataScene& owner,const std::string& key,const Model& model,
    const ModelAsset& asset,const std::vector<GpuSceneInstance>& instances,
    const GpuPassConfig& pass,uint64_t frameSerial) {
    if (packet.owner!=&owner || packet.model!=&model || packet.asset!=&asset ||
        packet.sourceKey!=key || packet.sourceRevision!=model.geometryRevision ||
        !packet.metadata.valid() ||
        packet.metadata!=owner.findCasterMetadata(key,model,asset) ||
        !frameSerial || packet.frameSerial!=frameSerial ||
        packet.instances.size()!=instances.size() ||
        instances.empty() || packet.bounds.size()!=instances.size() ||
        !pass.frustumCull || pass.hysteresisFraction!=0.f ||
        pass.maxRasterIndexCount || pass.gpuFallbackEnabled ||
        std::memcmp(packet.viewProjection,pass.viewProjection.m,sizeof(packet.viewProjection))!=0)
        return false;
    for (size_t i=0;i<instances.size();++i) {
        const auto& a=packet.instances[i];const auto& b=instances[i];
        if (a.primitiveIndex!=b.primitiveIndex || a.instanceToken!=b.instanceToken ||
            a.enabled!=b.enabled || a.reserved!=b.reserved ||
            std::memcmp(a.objectToWorld,b.objectToWorld,sizeof(a.objectToWorld))!=0) return false;
    }
    return true;
}

// Prepare an acceleration delta for one storage slot. The external source
// epoch must distinguish staged source lifetimes, geometry replacement and
// coordinate frames. This does not publish state or upload any data.
inline bool proposeSpatialSnapshotDelta(const PreparedSpatialSnapshot& packet,
    const spatial::MortonDeltaState& accepted,uint64_t scene,uint64_t storage,
    uint64_t sourceEpoch,spatial::MortonDeltaProposal& out) {
    if (!packet.metadata.valid() || !packet.frameSerial ||
        packet.instances.size()!=packet.bounds.size()) return false;
    std::vector<spatial::MortonOrdinalIdentity> identities;
    identities.reserve(packet.instances.size());
    for (const auto& instance:packet.instances)
        identities.push_back({instance.instanceToken,instance.primitiveIndex});
    return spatial::proposeMortonDelta(accepted,scene,storage,sourceEpoch,
        identities,packet.bounds,out);
}

} // namespace aiverse::render::strata
