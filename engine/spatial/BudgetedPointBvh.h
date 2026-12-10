#pragma once
#include "Bvh.h"
#include "IntegerCellRange.h"

namespace aiverse::spatial {

// Immutable after build. Small influences are whole-cell candidates;
// large/over-budget influences use exact inclusive AABB point traversal.
// Deliberately different from BudgetedPointBuckets' unconditional global
// fallback. Only order-independent caller reductions may use this visitor.
template<size_t N,class Id=uint32_t>
class BudgetedPointBvh {
public:
    using Tree=lib::algorithms::Bvh<N,Id>;
    using Point=typename Tree::Point;
    using Entry=typename Tree::Entry;
    struct Config {int64_t span=1;size_t perInfluence=256,totalPostings=262144,leafSize=8;};
    struct Stats {size_t cells=0,postings=0,overflow=0;};
private:
    Config config_{};
    Stats stats_{};
    std::map<Point,std::vector<Id>> grid_;
    Tree overflow_;
public:
    BudgetedPointBvh()=default;
    void build(std::span<const Entry> entries,Config config){
        if(config.span<=0||!config.perInfluence||!config.totalPostings||!config.leafSize)
            throw std::invalid_argument("invalid budgeted point BVH configuration");
        BudgetedPointBvh next;
        next.config_=config;
        std::set<Id> ids;
        std::vector<Entry> overflow;
        for(const auto& e:entries){
            if(!ids.insert(e.id).second)throw std::invalid_argument("duplicate point BVH id");
            Point lo{},hi{};
            const auto count=boundedCellRange(e.bounds.min,e.bounds.max,config.span,
                std::min(config.perInfluence,config.totalPostings-next.stats_.postings),lo,hi);
            if(!count){overflow.push_back(e);continue;}
            visitCellRange(lo,hi,[&](const Point& key){next.grid_[key].push_back(e.id);});
            next.stats_.postings+=count;
        }
        next.overflow_.build(overflow,config.leafSize);
        next.stats_.cells=next.grid_.size();
        next.stats_.overflow=overflow.size();
        *this=std::move(next);
    }
    const Stats& stats()const noexcept{return stats_;}
    template<class Visitor>
    void visitPoint(const Point& p,Visitor&& visitor)const{
        Point key{};
        for(size_t a=0;a<N;++a)key[a]=integerCellFloor(p[a],config_.span);
        const auto it=grid_.find(key);
        if(it!=grid_.end())for(Id id:it->second)visitor(id);
        overflow_.visitPoint(p,visitor);
    }
};
} // namespace aiverse::spatial
