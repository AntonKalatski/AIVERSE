#pragma once
#include "Bvh.h"
#include "ExactIntegerMetric.h"
#include <algorithm>
#include <limits>
#include <optional>
#include <vector>

namespace aiverse::lib::algorithms {

// Continuous (swept) broad phase with exact time of impact (SPATIUM stage
// 42). Each mover translates its integer box by `delta` over t in [0,1].
// Candidates come from a Bvh of swept boxes (movers vs movers) and from the
// caller's static Bvh; each candidate gets the exact first-contact time as a
// rational (ExactRatio), so ordering is identical on every platform.
// Contacts are sorted by (time, a, b). Coordinates and deltas must stay
// within +-2^61 so start+delta and relative deltas fit in int64.
template<std::size_t N,class Id>
struct SweptBody {
    using Bounds=typename SpatialGrid<N,Id>::Bounds;
    Id id{};
    Bounds start{};
    std::array<int64_t,N> delta{};
};
template<class Id>
struct SweptContact {
    spatial::ExactRatio time{};  // first contact, in [0,1]
    Id a{},b{};                   // a<b for mover pairs; (mover, static) otherwise
    bool againstStatic=false;
};
inline constexpr int64_t kSweptCoordLimit=int64_t(1)<<61;

template<std::size_t N,class Id>
std::optional<spatial::ExactRatio> sweptTimeOfImpact(const typename SpatialGrid<N,Id>::Bounds& a,
        const std::array<int64_t,N>& d,const typename SpatialGrid<N,Id>::Bounds& b){
    using R=spatial::ExactRatio;
    R enter{false,0,1},exit{false,1,1};
    for(std::size_t i=0;i<N;++i){
        if(d[i]==0){
            if(a.min[i]>b.max[i]||a.max[i]<b.min[i])return std::nullopt;
            continue;
        }
        const bool neg=d[i]<0;
        const uint64_t mag=neg?uint64_t(-d[i]):uint64_t(d[i]);
        // Overlap on axis: a.min+d t <= b.max and a.max+d t >= b.min.
        const R lo=neg?R::of(b.max[i],a.min[i],true,mag):R::of(b.min[i],a.max[i],false,mag);
        const R hi=neg?R::of(b.min[i],a.max[i],true,mag):R::of(b.max[i],a.min[i],false,mag);
        if(enter<lo)enter=lo;
        if(hi<exit)exit=hi;
        if(exit<enter)return std::nullopt;
    }
    return enter;
}

template<std::size_t N,class Id>
std::vector<SweptContact<Id>> sweptContacts(const std::vector<SweptBody<N,Id>>& movers,const Bvh<N,Id>* statics=nullptr){
    using Bounds=typename SpatialGrid<N,Id>::Bounds;
    std::vector<SweptContact<Id>> out;
    std::vector<BvhEntry<N,Id>> swept;swept.reserve(movers.size());
    std::vector<std::pair<Id,std::size_t>> index;index.reserve(movers.size());
    for(std::size_t m=0;m<movers.size();++m){
        const auto& body=movers[m];
        Bounds s=body.start;
        for(std::size_t i=0;i<N;++i){
            if(std::abs(body.start.min[i])>kSweptCoordLimit||std::abs(body.start.max[i])>kSweptCoordLimit||
               std::abs(body.delta[i])>kSweptCoordLimit||body.start.min[i]>body.start.max[i])
                throw std::invalid_argument("swept body out of range");
            s.min[i]=std::min(s.min[i],s.min[i]+body.delta[i]);
            s.max[i]=std::max(s.max[i],s.max[i]+body.delta[i]);
        }
        swept.push_back({body.id,s});index.emplace_back(body.id,m);
    }
    std::sort(index.begin(),index.end());
    for(std::size_t i=1;i<index.size();++i)if(index[i-1].first==index[i].first)throw std::invalid_argument("duplicate swept id");
    auto find=[&](const Id& id)->const SweptBody<N,Id>&{
        return movers[std::lower_bound(index.begin(),index.end(),std::pair<Id,std::size_t>{id,0},
            [](const auto& x,const auto& y){return x.first<y.first;})->second];
    };
    if(!swept.empty()){
        Bvh<N,Id,4> tree;tree.build(swept,8);
        tree.visitSelfPairs([&](const Id& x,const Id& y){
            const auto& a=find(x);const auto& b=find(y);
            std::array<int64_t,N> rel{};
            for(std::size_t i=0;i<N;++i)rel[i]=a.delta[i]-b.delta[i];
            if(auto t=sweptTimeOfImpact<N,Id>(a.start,rel,b.start))out.push_back({*t,x,y,false});
        });
    }
    if(statics){
        for(const auto& s:swept){
            const auto& a=find(s.id);
            std::vector<Id> hits;statics->query(s.bounds,hits);
            for(const Id& other:hits){
                const auto* box=statics->boundsOf(other);
                if(!box)continue;
                if(auto t=sweptTimeOfImpact<N,Id>(a.start,a.delta,*box))out.push_back({*t,a.id,other,true});
            }
        }
    }
    std::sort(out.begin(),out.end(),[](const auto& x,const auto& y){
        if(auto c=x.time<=>y.time;c!=0)return c<0;
        if(x.againstStatic!=y.againstStatic)return !x.againstStatic;
        return std::pair(x.a,x.b)<std::pair(y.a,y.b);
    });
    return out;
}

} // namespace aiverse::lib::algorithms
