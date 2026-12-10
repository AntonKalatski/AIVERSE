#pragma once
#include "IntegerCellRange.h"
#include <algorithm>
#include <limits>
#include <map>
#include <vector>

namespace aiverse::spatial {

// Immutable after append/build. Point queries visit whole-cell candidates
// plus global fallbacks in append ordinal order, without allocating scratch.
// The owner stores payloads and performs exact geometry/force predicates.
// This is intentionally not an exact AABB result set.
template<size_t N>
class BudgetedPointBuckets {
public:
    using Point=std::array<int64_t,N>;
    struct Config {int64_t span=1;size_t perVolume=1024,total=65536;};
private:
    Config config_;
    std::map<Point,std::vector<size_t>> buckets_;
    std::vector<size_t> global_;
    size_t size_=0,references_=0;
    const std::vector<size_t>* local(const Point& p)const {
        Point key{};
        for(size_t a=0;a<N;++a)key[a]=integerCellFloor(p[a],config_.span);
        const auto it=buckets_.find(key);
        return it==buckets_.end()?nullptr:&it->second;
    }
public:
    explicit BudgetedPointBuckets(Config config):config_(config){
        if(config.span<=0||!config.perVolume||!config.total)
            throw std::invalid_argument("invalid budgeted bucket configuration");
    }
    size_t size()const noexcept{return size_;}
    size_t bucketReferences()const noexcept{return references_;}
    size_t globalReferences()const noexcept{return global_.size();}
    size_t appendGlobal(){
        global_.push_back(size_);
        return size_++;
    }
    size_t append(const Point& min,const Point& max){
        Point lo{},hi{};
        const size_t count=boundedCellRange(min,max,config_.span,
            std::min(config_.perVolume,config_.total-references_),lo,hi);
        if(!count)return appendGlobal();
        // Allocation failures invalidate this derived build; discard/rebuild
        // the owner snapshot rather than publishing a partial index.
        visitCellRange(lo,hi,[&](const Point& key){buckets_[key].push_back(size_);});
        references_+=count;
        return size_++;
    }
    size_t appendCentered(const Point& center,int64_t radius){
        if(radius<0)throw std::invalid_argument("negative bucket radius");
        constexpr auto low=std::numeric_limits<int64_t>::min();
        constexpr auto high=std::numeric_limits<int64_t>::max();
        Point min{},max{};
        for(size_t a=0;a<N;++a){
            if(center[a]<low+radius||center[a]>high-radius)return appendGlobal();
            min[a]=center[a]-radius;max[a]=center[a]+radius;
        }
        return append(min,max);
    }
    size_t candidateCount(const Point& p)const {
        const auto* bucket=local(p);
        return global_.size()+(bucket?bucket->size():0);
    }
    // Boolean predicates do not depend on visitation order. Check the
    // global fallback first, as in legacy exclusion masks, and stop on hit.
    template<class Predicate>bool anyCandidate(const Point& p,Predicate&& predicate)const {
        for(auto id:global_)if(predicate(id))return true;
        const auto* bucket=local(p);
        if(bucket)for(auto id:*bucket)if(predicate(id))return true;
        return false;
    }
    template<class Fn>void forEachCandidate(const Point& p,Fn&& fn)const {
        const auto* bucket=local(p);
        size_t i=0,j=0;
        while(i<global_.size()||(bucket&&j<bucket->size())){
            const bool takeGlobal=!bucket||j>=bucket->size()||
                (i<global_.size()&&global_[i]<(*bucket)[j]);
            fn(takeGlobal?global_[i++]:(*bucket)[j++]);
        }
    }
};

} // namespace aiverse::spatial
