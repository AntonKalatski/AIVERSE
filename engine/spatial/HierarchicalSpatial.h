#pragma once
#include "Spatial.h"

namespace aiverse::lib::algorithms {

// Sparse multi-resolution grid: each ID belongs to exactly one level.
// Reuse the shared hash grid for per-level cell memberships and exact tests.
template<std::size_t N,class Id=uint64_t>
class HierarchicalSpatial {
public:
    using Grid=SpatialHash<N,Id>;
    using Bounds=typename Grid::Bounds;
    using Point=typename Grid::Point;
    static constexpr std::size_t maxLevels=63;
private:
    std::vector<int64_t> sizes_;
    std::vector<Grid> grids_;
    std::map<Id,std::size_t> levels_;
    std::map<Id,Bounds> overflow_;

    static void validate(const Bounds& b) {
        for(std::size_t i=0;i<N;++i)
            if(b.min[i]>b.max[i])throw std::invalid_argument("invalid hierarchical bounds");
    }
    static bool intersects(const Bounds& a,const Bounds& b) {
        for(std::size_t i=0;i<N;++i)
            if(a.max[i]<b.min[i]||b.max[i]<a.min[i])return false;
        return true;
    }
    std::size_t choose(const Bounds& b) const {
        uint64_t extent=0;
        for(std::size_t i=0;i<N;++i)
            extent=std::max(extent,uint64_t(b.max[i])-uint64_t(b.min[i]));
        auto it=std::lower_bound(sizes_.begin(),sizes_.end(),extent,
            [](int64_t size,uint64_t e){return uint64_t(size)<e;});
        return std::size_t(it-sizes_.begin());
    }
public:
    explicit HierarchicalSpatial(int64_t baseSize,std::size_t levels=16) {
        if(baseSize<=0||!levels||levels>maxLevels)
            throw std::invalid_argument("invalid hierarchical grid configuration");
        auto size=baseSize;
        for(std::size_t i=0;i<levels;++i) {
            sizes_.push_back(size);
            grids_.emplace_back(size);
            if(size>std::numeric_limits<int64_t>::max()/2)break;
            size*=2;
        }
    }
    std::size_t levelCount()const noexcept{return grids_.size();}
    std::size_t size()const noexcept{return levels_.size();}
    std::size_t overflowCount()const noexcept{return overflow_.size();}
    bool contains(Id id)const{return levels_.contains(id);}
    // levelCount() denotes the explicit oversized fallback.
    std::size_t levelOf(Id id)const{return levels_.at(id);}
    bool erase(Id id) {
        auto it=levels_.find(id);
        if(it==levels_.end())return false;
        if(it->second==grids_.size())overflow_.erase(id);
        else grids_[it->second].erase(id);
        levels_.erase(it);
        return true;
    }
    bool updateExisting(Id id,Bounds b) {
        validate(b);
        auto it=levels_.find(id);
        if(it==levels_.end())throw std::invalid_argument("unknown hierarchical id");
        const auto old=it->second,next=choose(b);
        if(old==next) {
            if(old!=grids_.size())return grids_[old].updateExisting(id,b);
            auto& current=overflow_.at(id);
            if(current.min==b.min&&current.max==b.max)return false;
            current=b;
            return true;
        }
        // Insert into the destination before retiring the previous level.
        // As with SpatialGrid, allocation failures are not a transactional
        // recovery guarantee; callers may rebuild their derived snapshot.
        if(next==grids_.size())overflow_.emplace(id,b);
        else grids_[next].upsert(id,b);
        if(old==grids_.size())overflow_.erase(id);
        else grids_[old].erase(id);
        it->second=next;
        return true;
    }
    void upsert(Id id,Bounds b) {
        validate(b);
        if(contains(id)){updateExisting(id,b);return;}
        const auto level=choose(b);
        if(level==grids_.size())overflow_.emplace(id,b);
        else grids_[level].upsert(id,b);
        levels_.emplace(id,level);
    }
    // f(level, cellSize, id, bounds) for every member in ascending id order;
    // level == levelCount() (cellSize 0) is the oversized fallback.
    template<class F> void visitEntries(F&& f)const{
        for(const auto& [id,level]:levels_){
            if(level==grids_.size())f(level,int64_t(0),id,overflow_.at(id));
            else f(level,sizes_[level],id,*grids_[level].boundsOf(id));
        }
    }
    // AABB results are sorted, exact and unique. Each populated level is
    // queried once; the shared grid bounds very large query enumeration.
    void query(const Bounds& b,std::vector<Id>& out)const {
        validate(b);
        out.clear();
        std::vector<Id> scratch;
        for(const auto& grid:grids_) {
            if(!grid.size())continue;
            grid.query(b,scratch);
            out.insert(out.end(),scratch.begin(),scratch.end());
        }
        for(const auto& [id,bounds]:overflow_)
            if(intersects(b,bounds))out.push_back(id);
        std::sort(out.begin(),out.end());
    }
};
} // namespace aiverse::lib::algorithms
