#pragma once
#include "Bvh.h"
#include <algorithm>
#include <span>
#include <utility>
#include <vector>

namespace aiverse::lib::algorithms {

// Broad-phase overlap pairs by sort-and-sweep on one axis. The sorted order
// persists between updates, so with temporal coherence the re-sort is an
// insertion sort close to O(n). Pairs are exact for inclusive integer AABBs
// and reported as sorted unique (smaller ID, larger ID). The sweep axis is
// chosen deterministically at each full rebuild (widest spread of minima).
template<std::size_t N,class Id=uint64_t>
class SweepAndPrune {
public:
    using Entry=BvhEntry<N,Id>;
    using Bounds=typename SpatialGrid<N,Id>::Bounds;
    struct Stats {std::size_t swaps=0,rebuilds=0,tested=0;};

    // Replace the whole entry set (unique IDs). If the ID set is unchanged
    // the previous order is repaired incrementally; otherwise rebuilt.
    void update(std::span<const Entry> input){
        std::vector<Entry> next(input.begin(),input.end());
        for(const auto& e:next)for(std::size_t i=0;i<N;++i)
            if(e.bounds.min[i]>e.bounds.max[i])throw std::invalid_argument("invalid sweep bounds");
        std::sort(next.begin(),next.end(),[](const Entry& a,const Entry& b){return a.id<b.id;});
        for(std::size_t i=1;i<next.size();++i)if(next[i-1].id==next[i].id)throw std::invalid_argument("duplicate sweep id");
        bool sameIds=next.size()==entries_.size();
        for(std::size_t i=0;sameIds&&i<next.size();++i)sameIds=next[i].id==entries_[i].id;
        entries_=std::move(next);
        if(!sameIds){rebuild();return;}
        // Insertion sort on (min[axis], id) from the previous order.
        for(std::size_t i=1;i<order_.size();++i){
            const auto v=order_[i];std::size_t j=i;
            while(j>0&&less(v,order_[j-1])){order_[j]=order_[j-1];--j;++stats_.swaps;}
            order_[j]=v;
        }
    }
    void pairs(std::vector<std::pair<Id,Id>>& out){
        out.clear();
        for(std::size_t i=0;i<order_.size();++i){
            const auto& a=entries_[order_[i]].bounds;
            for(std::size_t j=i+1;j<order_.size();++j){
                const auto& b=entries_[order_[j]].bounds;
                if(b.min[axis_]>a.max[axis_])break;
                ++stats_.tested;
                bool hit=true;
                for(std::size_t k=0;k<N;++k)if(a.max[k]<b.min[k]||b.max[k]<a.min[k]){hit=false;break;}
                if(!hit)continue;
                Id x=entries_[order_[i]].id,y=entries_[order_[j]].id;
                if(y<x)std::swap(x,y);
                out.emplace_back(x,y);
            }
        }
        std::sort(out.begin(),out.end());
    }
    std::size_t axis()const noexcept{return axis_;}
    std::size_t size()const noexcept{return entries_.size();}
    const Stats& stats()const noexcept{return stats_;}
private:
    bool less(uint32_t a,uint32_t b)const{
        const auto x=entries_[a].bounds.min[axis_],y=entries_[b].bounds.min[axis_];
        return x!=y?x<y:entries_[a].id<entries_[b].id;
    }
    void rebuild(){
        ++stats_.rebuilds;
        if(entries_.size()>std::size_t(std::numeric_limits<uint32_t>::max()))throw std::invalid_argument("too many sweep entries");
        axis_=0;uint64_t best=0;
        for(std::size_t k=0;k<N&&!entries_.empty();++k){
            int64_t lo=entries_[0].bounds.min[k],hi=lo;
            for(const auto& e:entries_){lo=std::min(lo,e.bounds.min[k]);hi=std::max(hi,e.bounds.min[k]);}
            const uint64_t spread=uint64_t(hi)-uint64_t(lo);
            if(spread>best){best=spread;axis_=k;}
        }
        order_.resize(entries_.size());
        for(uint32_t i=0;i<order_.size();++i)order_[i]=i;
        std::sort(order_.begin(),order_.end(),[&](uint32_t a,uint32_t b){return less(a,b);});
    }
    std::vector<Entry> entries_;
    std::vector<uint32_t> order_;
    std::size_t axis_=0;
    Stats stats_{};
};

} // namespace aiverse::lib::algorithms
