// Shared direct-shadow visibility contract, independent of lighting/BRDF,
// renderer, scene, GPU backend and game. Negative means unavailable.
#pragma once
#include "Math3D.h"
#include <cmath>
#include <cstdint>
#include <tuple>

namespace aiverse::render {
enum class ShadowVisibilityMode : uint8_t { Auto,VirtualShadowMaps,RayTraced,Hybrid,Off };
enum class ShadowSourceOwner : uint8_t { Legacy,Luma,Directional };
enum class ShadowVisibilityPath : uint8_t { Unavailable,Unshadowed,VirtualMap,Ray,Conventional };
inline bool shadowModeValid(ShadowVisibilityMode m){return m<=ShadowVisibilityMode::Off;}
inline bool shadowModeWantsMap(ShadowVisibilityMode m){
    return m==ShadowVisibilityMode::Auto||m==ShadowVisibilityMode::VirtualShadowMaps||m==ShadowVisibilityMode::Hybrid;
}
struct ShadowSourceIdentity {
    ShadowSourceOwner owner=ShadowSourceOwner::Legacy;
    uint64_t key=0,lifetime=0;
    bool valid()const{return owner<=ShadowSourceOwner::Directional&&key&&lifetime;}
    bool operator==(const ShadowSourceIdentity&)const=default;
    bool operator<(const ShadowSourceIdentity& b)const{
        return std::tie(owner,key,lifetime)<std::tie(b.owner,b.key,b.lifetime);
    }
};
struct ShadowVisibilityStamp {
    uint64_t worldEpoch=0,geometryRevision=0,sourceRevision=0,frameFence=0;
    bool valid()const{return worldEpoch&&geometryRevision&&sourceRevision&&frameFence;}
    bool operator==(const ShadowVisibilityStamp&)const=default;
};
struct ShadowVisibilityQuery {
    ShadowSourceIdentity source{};
    ShadowVisibilityStamp stamp{};
    float3 position{},normal{};
};
struct ShadowVisibilityResult {
    float visibility=-1;
    ShadowVisibilityPath path=ShadowVisibilityPath::Unavailable;
    bool valid()const{
        return std::isfinite(visibility)&&visibility>=0&&visibility<=1&&
            path>ShadowVisibilityPath::Unavailable&&path<=ShadowVisibilityPath::Conventional;
    }
};
// Implementations must refuse stale identities/stamps, incomplete map taps
// and unsupported source geometry. They supply visibility only, not light.
class ShadowVisibilityProvider {
public:
    virtual ~ShadowVisibilityProvider()=default;
    virtual ShadowVisibilityResult sample(const ShadowVisibilityQuery& query)const=0;
};
struct ShadowVisibilitySelection {
    ShadowVisibilityResult result{};
    bool mapAttempted=false,mapMiss=false;
};
// At most one successful visibility path. The fallback callback owns its
// own completeness policy; it must return Unavailable if it cannot certify
// a ray or conventional shadow. Never multiply a map result by a ray.
template<class Fallback>
ShadowVisibilitySelection resolveShadowVisibility(ShadowVisibilityMode mode,bool castsShadows,
        bool supportsMap,const ShadowVisibilityQuery& query,
        const ShadowVisibilityProvider* provider,Fallback&& fallback){
    ShadowVisibilitySelection out;
    if(!shadowModeValid(mode))return out;
    if(!castsShadows||mode==ShadowVisibilityMode::Off){
        out.result={1,ShadowVisibilityPath::Unshadowed};return out;
    }
    if(shadowModeWantsMap(mode)&&supportsMap&&provider&&query.source.valid()&&query.stamp.valid()){
        out.mapAttempted=true;
        const auto candidate=provider->sample(query);
        if(candidate.valid()&&candidate.path==ShadowVisibilityPath::VirtualMap){
            out.result=candidate;return out;
        }
        out.mapMiss=true;
    }
    const auto candidate=fallback();
    if(candidate.valid()&&(candidate.path==ShadowVisibilityPath::Ray||
        candidate.path==ShadowVisibilityPath::Conventional))out.result=candidate;
    return out;
}
} // namespace aiverse::render
