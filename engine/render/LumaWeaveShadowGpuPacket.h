// Sidecar for the future native Luma shadow kernels. The original 80-byte
// light buffer and CSR remain unchanged. No shader/resource ownership here.
#pragma once
#include "LumaWeaveGpuPacket.h"
#include "VirtualShadowLocalSampling.h"
#include <cstring>
#include <limits>
#include <type_traits>

namespace aiverse::render {
inline constexpr uint32_t kLumaVsmNoMap=UINT32_MAX;
inline constexpr uint32_t kLumaVsmPacketVersion=1;
struct alignas(16) LumaVsmGpuSource {
    std::array<uint32_t,4> identity{}; // key lo/hi, lifetime lo/hi
    std::array<uint32_t,4> route{}; // mode, compact map index or UINT32_MAX, ordinal, kind
};
static_assert(sizeof(LumaVsmGpuSource)==32);
struct alignas(16) LumaVsmGpuHeader {
    std::array<uint32_t,4> counts{}; // version, source count, map count, map offset in bytes
    std::array<uint32_t,4> worldGeometry{}; // world epoch lo/hi, geometry revision lo/hi
    std::array<uint32_t,4> sourceFence{}; // source revision lo/hi, submission fence lo/hi
};
static_assert(sizeof(LumaVsmGpuHeader)==48);
inline constexpr size_t kLumaVsmMaxPacketBytes=sizeof(LumaVsmGpuHeader)+
    LumaWeaveRegistry::kMaxSources*sizeof(LumaVsmGpuSource)+kLocalShadowLayers*sizeof(LocalShadowSampleUniforms);
struct LumaVsmGpuPacket {
    ShadowVisibilityStamp stamp{};
    uint64_t clusterGeneration=0;
    LocalShadowRasterBank::Binding binding{};
    LumaVsmGpuHeader header{};
    std::vector<LumaVsmGpuSource> sources;
    std::vector<LocalShadowSampleUniforms> maps;
    size_t bytes()const{return sizeof(header)+sources.size()*sizeof(LumaVsmGpuSource)+maps.size()*sizeof(LocalShadowSampleUniforms);}
    bool matches(const LumaGpuInputPacket& p,uint64_t geometry,uint64_t fence)const{
        if(!stamp.valid()||stamp.sourceRevision!=p.sourceRevision||stamp.geometryRevision!=geometry||
           stamp.frameFence!=fence||clusterGeneration!=p.clusterGeneration||!binding.valid()||
           binding.split()||binding.frameFence!=fence||sources.size()!=p.lights.size()||
           p.shadowSources.size()!=p.lights.size()||sources.size()>LumaWeaveRegistry::kMaxSources||
           maps.empty()||maps.size()>kLocalShadowLayers||bytes()>kLumaVsmMaxPacketBytes)return false;
        if(header.counts!=std::array<uint32_t,4>{kLumaVsmPacketVersion,uint32_t(sources.size()),
           uint32_t(maps.size()),uint32_t(sizeof(header)+sources.size()*sizeof(LumaVsmGpuSource))}||
           header.worldGeometry!=std::array<uint32_t,4>{uint32_t(stamp.worldEpoch),uint32_t(stamp.worldEpoch>>32),
               uint32_t(geometry),uint32_t(geometry>>32)}||
           header.sourceFence!=std::array<uint32_t,4>{uint32_t(stamp.sourceRevision),uint32_t(stamp.sourceRevision>>32),
               uint32_t(fence),uint32_t(fence>>32)})return false;
        std::array<bool,kLocalShadowLayers> usedMaps{};
        for(size_t i=0;i<sources.size();++i){
            const auto& row=sources[i];const auto& policy=p.shadowSources[i];const auto& light=p.lights[i];
            if(row.identity!=std::array<uint32_t,4>{uint32_t(policy.key),uint32_t(policy.key>>32),
               uint32_t(policy.lifetime),uint32_t(policy.lifetime>>32)}||
               row.identity[0]!=light.identity[0]||row.identity[1]!=light.identity[1]||
               row.route[0]!=uint32_t(policy.mode)||row.route[2]!=i||row.route[3]!=light.identity[2]||
               !shadowModeValid(policy.mode))return false;
            if(row.route[1]==kLumaVsmNoMap)continue;
            const size_t index=row.route[1];
            if(index>=maps.size()||usedMaps[index]||!policy.lifetime||
               !shadowModeWantsMap(policy.mode)||light.settings.z<=.5f||light.identity[2]>1u)return false;
            usedMaps[index]=true;
            // Reconstruct the canonical projection set from the actual
            // uploaded light and bound map identities. Reject misrouted
            // map records or edited uniform bytes before GPU upload.
            LocalShadowProjectionSet set;
            set.frame=binding.frame;
            for(size_t layer=0;layer<set.frame.maps.size();++layer){
                const auto& id=set.frame.maps[layer];
                if(!id.valid())continue;
                if(id.owner!=ShadowSourceOwner::Luma||id.light!=policy.key||id.lifetime!=policy.lifetime){
                    set.frame.maps[layer]={};continue;
                }
                const float far=light.positionRadius.w;
                const float near=std::clamp(far*.001f,.001f,.05f);
                const auto pos=localShadowXYZ(light.positionRadius);
                const bool spot=light.identity[2]==uint32_t(LumaLightKind::Spot);
                const bool ok=spot?localShadowSpotProjection(id,pos,localShadowXYZ(light.directionCone),
                    light.directionCone.w,near,far,set.projections[layer]):
                    localShadowPointProjection(id,pos,near,far,set.projections[layer]);
                if(!ok)return false;
            }
            auto isolated=binding;isolated.frame=set.frame;
            LocalShadowSampleUniforms expected;
            if(!localShadowPackSampling(isolated,set,policy.key,policy.lifetime,fence,
                expected,ShadowSourceOwner::Luma)||
                std::memcmp(&expected,&maps[index],sizeof expected)!=0)return false;
        }
        for(size_t i=0;i<maps.size();++i)if(!usedMaps[i])return false;
        return true;
    }
    std::vector<uint8_t> serialize()const{
        if(bytes()>kLumaVsmMaxPacketBytes||sources.empty()||maps.empty())return {};
        std::vector<uint8_t> data(bytes());
        size_t off=0;
        auto append=[&](const void* src,size_t size){std::memcpy(data.data()+off,src,size);off+=size;};
        append(&header,sizeof(header));
        append(sources.data(),sources.size()*sizeof(LumaVsmGpuSource));
        append(maps.data(),maps.size()*sizeof(LocalShadowSampleUniforms));
        return data;
    }
};
static_assert(std::is_trivially_copyable_v<LumaGpuLight>);

inline bool packLumaVsmGpuPacket(const LumaWeaveRegistry& certifiedSources,
        const LumaGpuInputPacket& current,const LocalShadowRasterBank::Binding& binding,
        const LocalShadowProjectionSet& projections,ShadowVisibilityStamp stamp,
        LumaVsmGpuPacket& out){
    out={};
    if(!stamp.valid()||certifiedSources.revision()!=stamp.sourceRevision||
       current.sourceRevision!=stamp.sourceRevision||!current.clusterGeneration||
       !binding.valid()||binding.split()||binding.frameFence!=stamp.frameFence||
       binding.frame.maps!=projections.frame.maps||!projections.valid()||
       current.lights.size()!=certifiedSources.lights().size()||
       current.shadowSources.size()!=current.lights.size()||
       current.lights.size()>LumaWeaveRegistry::kMaxSources)return false;
    try{
        LumaVsmGpuPacket next;
        next.stamp=stamp;next.clusterGeneration=current.clusterGeneration;next.binding=binding;
        next.sources.reserve(current.lights.size());
        for(size_t i=0;i<current.lights.size();++i){
            const auto& l=certifiedSources.lights()[i];
            const auto gpu=packLumaGpuLight(l);
            const LumaShadowSourcePolicy policy{l.key,l.virtualShadowLifetime,l.shadowMode};
            // Revisions alone are not globally unique between registries.
            if(std::memcmp(&gpu,&current.lights[i],sizeof(gpu))!=0||
               policy!=current.shadowSources[i])return false;
            uint32_t index=kLumaVsmNoMap;
            if(l.castsShadows&&l.virtualShadowLifetime&&shadowModeWantsMap(l.shadowMode)&&
               (l.kind==LumaLightKind::Point||l.kind==LumaLightKind::Spot)){
                LocalShadowSampleUniforms u;
                if(localShadowPackSampling(binding,projections,l.key,l.virtualShadowLifetime,
                   stamp.frameFence,u,ShadowSourceOwner::Luma)){
                    // Verify actual projection against certified source, not
                    // merely the numeric key/lifetime and matching table layer.
                    bool same=true;
                    for(size_t layer=0;layer<projections.frame.maps.size();++layer){
                        const auto& id=projections.frame.maps[layer];
                        if(!id.valid()||id.owner!=ShadowSourceOwner::Luma||id.light!=l.key||
                           id.lifetime!=l.virtualShadowLifetime)continue;
                        const float nearPlane=std::clamp(l.radius*.001f,.001f,.05f);
                        LocalShadowProjection expected;
                        const bool ok=l.kind==LumaLightKind::Spot?
                            localShadowSpotProjection(id,l.position,l.direction,l.cosOuter,nearPlane,l.radius,expected):
                            localShadowPointProjection(id,l.position,nearPlane,l.radius,expected);
                        same&=ok&&localShadowSameProjection(expected,projections.projections[layer]);
                    }
                    if(!same)return false;
                    index=uint32_t(next.maps.size());next.maps.push_back(u);
                }
            }
            next.sources.push_back({{uint32_t(l.key),uint32_t(l.key>>32),uint32_t(l.virtualShadowLifetime),
                uint32_t(l.virtualShadowLifetime>>32)},{uint32_t(l.shadowMode),index,uint32_t(i),uint32_t(l.kind)}});
        }
        next.header.counts={kLumaVsmPacketVersion,uint32_t(next.sources.size()),uint32_t(next.maps.size()),
            uint32_t(sizeof(next.header)+next.sources.size()*sizeof(LumaVsmGpuSource))};
        next.header.worldGeometry={uint32_t(stamp.worldEpoch),uint32_t(stamp.worldEpoch>>32),
            uint32_t(stamp.geometryRevision),uint32_t(stamp.geometryRevision>>32)};
        next.header.sourceFence={uint32_t(stamp.sourceRevision),uint32_t(stamp.sourceRevision>>32),
            uint32_t(stamp.frameFence),uint32_t(stamp.frameFence>>32)};
        if(!next.matches(current,stamp.geometryRevision,stamp.frameFence))return false;
        out=std::move(next);return true;
    }catch(...){return false;}
}
} // namespace aiverse::render
