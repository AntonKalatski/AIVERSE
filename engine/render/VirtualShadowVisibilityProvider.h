// CPU reference adapter. Fetch must represent the exact certified atlas
// and table at the supplied stamp (e.g. diagnostic readback). Never issues
// GPU reads, owns GPU handles, or installs a production lighting path.
#pragma once
#include "VirtualShadowLocalSampling.h"
#include "ShadowVisibilityProvider.h"
#include <functional>
#include <utility>

namespace aiverse::render {
class LocalVsmVisibilityProvider final : public ShadowVisibilityProvider {
public:
    using Fetch=std::function<bool(const LocalShadowRasterBank::Binding&,const LocalShadowTap&,float&)>;
    LocalVsmVisibilityProvider(const LocalShadowRasterBank::Binding& binding,
            const LocalShadowProjectionSet& projections,ShadowVisibilityStamp stamp,
            Fetch fetch,float normalizedBias=0)
        : binding_(binding),projections_(projections),stamp_(stamp),
          fetch_(std::move(fetch)),bias_(normalizedBias){}
    ShadowVisibilityResult sample(const ShadowVisibilityQuery& query)const override{
        if(!query.source.valid()||!stamp_.valid()||query.stamp!=stamp_||
           binding_.frameFence!=stamp_.frameFence||!fetch_)return {};
        LocalShadowSampleUniforms u;
        if(!localShadowPackSampling(binding_,projections_,query.source.key,
            query.source.lifetime,stamp_.frameFence,u,query.source.owner))return {};
        const float v=localShadowVisibility(u,query.position,bias_,
            [&](const LocalShadowTap& tap,float& depth){return fetch_(binding_,tap,depth);});
        if(v<0)return {};
        return {v,ShadowVisibilityPath::VirtualMap};
    }
private:
    LocalShadowRasterBank::Binding binding_;
    LocalShadowProjectionSet projections_;
    ShadowVisibilityStamp stamp_;
    Fetch fetch_;
    float bias_=0;
};
} // namespace aiverse::render
