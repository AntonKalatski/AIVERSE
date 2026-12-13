// Pure admission policy for an exclusive ModelDraw caster source.
// No game, renderer, ECS, or GPU allocation dependency.
#pragma once
#include <cstddef>
#include <cstdint>

namespace aiverse::render {
enum class LumaCasterDrawRoute : uint8_t { Skip, RetainedCpu, VertexOverride, DeformedGpu, Refuse };
// Availability never certifies actual geometry. The chosen adapter must
// succeed; a refusal never retries using bind pose.
constexpr LumaCasterDrawRoute chooseLumaCasterDrawRoute(bool custom,bool posed,bool baked,
        bool retained,bool dedicated,bool gpu){
    if(custom)return !gpu||!dedicated||baked?LumaCasterDrawRoute::Refuse:
                      posed?LumaCasterDrawRoute::DeformedGpu:LumaCasterDrawRoute::VertexOverride;
    if(baked)return gpu&&dedicated?LumaCasterDrawRoute::DeformedGpu:LumaCasterDrawRoute::Refuse;
    if(posed&&gpu&&dedicated)return LumaCasterDrawRoute::DeformedGpu;
    if(retained)return LumaCasterDrawRoute::RetainedCpu;
    return gpu&&dedicated?LumaCasterDrawRoute::DeformedGpu:LumaCasterDrawRoute::Refuse;
}
// Bound CPU inspection even if a model contains huge numbers of empty
// primitives or a scene repeats empty model submissions.
inline constexpr size_t kLumaCasterMaxInspectionWork=1048576;
class LumaCasterInspectionBudget {
public:
    constexpr explicit LumaCasterInspectionBudget(size_t limit=kLumaCasterMaxInspectionWork)noexcept:limit_(limit){}
    constexpr size_t used()const noexcept{return used_;}
    constexpr bool add(size_t n)noexcept{
        if(n>limit_-used_)return false;
        used_+=n;return true;
    }
private:
    size_t limit_=0,used_=0;
};
} // namespace aiverse::render
