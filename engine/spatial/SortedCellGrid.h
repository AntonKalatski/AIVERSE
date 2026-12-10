#pragma once
#include "Bvh.h"
#include "IntegerCellRange.h"
#include <algorithm>
#include <span>
#include <vector>

namespace aiverse::lib::algorithms {

// Immutable compressed sparse cell snapshot (CSR). Build sorts (cell, entry)
// references once into flat arrays: no per-cell containers, no tree maps.
// Intended for indices rebuilt every tick at a publication barrier (crowds,
// fields) and for read-mostly snapshots. Queries return sorted unique IDs,
// identical to SpatialGrid / AdaptiveSpatial for the same inclusive bounds.
// Duplicate candidates are removed with per-query visit stamps held in a
// caller-owned Scratch, so concurrent const queries need separate Scratch.
template<std::size_t N,class Id=uint64_t>
class SortedCellGrid {
public:
    using Entry=BvhEntry<N,Id>;
    using Bounds=typename SpatialGrid<N,Id>::Bounds;
    using Point=typename SpatialGrid<N,Id>::Point;
    struct Scratch {std::vector<uint32_t> stamps;uint32_t epoch=0;std::vector<uint32_t> hits;};
    struct Stats {std::size_t cells=0,references=0,large=0,maxOccupancy=0;};

    // maxCellsPerEntry bounds replication; larger entries use a flat list.
    void build(std::span<const Entry> input,int64_t cellSize,std::size_t maxCellsPerEntry=64){
        if(cellSize<=0||!maxCellsPerEntry)throw std::invalid_argument("invalid sorted cell grid configuration");
        if(input.size()>std::size_t(std::numeric_limits<uint32_t>::max()))throw std::invalid_argument("too many sorted cell entries");
        SortedCellGrid next;next.cellSize_=cellSize;
        next.entries_.assign(input.begin(),input.end());
        for(const auto& e:next.entries_)validate(e.bounds);
        std::sort(next.entries_.begin(),next.entries_.end(),[](const Entry& a,const Entry& b){return a.id<b.id;});
        for(std::size_t i=1;i<next.entries_.size();++i)
            if(next.entries_[i-1].id==next.entries_[i].id)throw std::invalid_argument("duplicate sorted cell id");
        std::vector<std::pair<Point,uint32_t>> refs;
        for(uint32_t i=0;i<next.entries_.size();++i){
            Point lo{},hi{};
            if(!spatial::boundedCellRange(next.entries_[i].bounds.min,next.entries_[i].bounds.max,cellSize,maxCellsPerEntry,lo,hi)){
                next.large_.push_back(i);continue;
            }
            spatial::visitCellRange(lo,hi,[&](const Point& p){refs.emplace_back(p,i);});
        }
        if(refs.size()>=std::size_t(std::numeric_limits<uint32_t>::max()))throw std::invalid_argument("too many sorted cell references");
        std::sort(refs.begin(),refs.end());
        next.offsets_.clear();
        next.refs_.reserve(refs.size());
        for(std::size_t i=0;i<refs.size();++i){
            if(!i||refs[i].first!=refs[i-1].first){
                next.keys_.push_back(refs[i].first);
                next.offsets_.push_back(uint32_t(next.refs_.size()));
            }
            next.refs_.push_back(refs[i].second);
        }
        next.offsets_.push_back(uint32_t(next.refs_.size()));
        *this=std::move(next);
    }

    // Exact inclusive AABB query; output sorted by ID and unique. Enumerates
    // the query's cells when that is cheaper than scanning occupied cells,
    // otherwise scans only occupied cells: never an all-object fallback.
    void query(const Bounds& b,std::vector<Id>& out,Scratch& scratch)const{
        validate(b);out.clear();
        if(entries_.empty())return;
        if(scratch.stamps.size()!=entries_.size()){scratch.stamps.assign(entries_.size(),0);scratch.epoch=0;}
        if(++scratch.epoch==0){std::fill(scratch.stamps.begin(),scratch.stamps.end(),0u);scratch.epoch=1;}
        auto& hits=scratch.hits;hits.clear();
        auto consider=[&](uint32_t i){
            if(scratch.stamps[i]==scratch.epoch)return;
            scratch.stamps[i]=scratch.epoch;
            if(intersects(entries_[i].bounds,b))hits.push_back(i);
        };
        for(auto i:large_)consider(i);
        auto visitCell=[&](std::size_t c){for(uint32_t r=offsets_[c];r<offsets_[c+1];++r)consider(refs_[r]);};
        Point lo{},hi{};
        if(spatial::boundedCellRange(b.min,b.max,cellSize_,keys_.size(),lo,hi)){
            spatial::visitCellRange(lo,hi,[&](const Point& p){
                const auto it=std::lower_bound(keys_.begin(),keys_.end(),p);
                if(it!=keys_.end()&&*it==p)visitCell(std::size_t(it-keys_.begin()));
            });
        }else{
            for(std::size_t a=0;a<N;++a){lo[a]=spatial::integerCellFloor(b.min[a],cellSize_);hi[a]=spatial::integerCellFloor(b.max[a],cellSize_);}
            // Keys are lexicographic: restrict to the first-axis interval.
            auto it=std::lower_bound(keys_.begin(),keys_.end(),lo,[](const Point& k,const Point& l){return k[0]<l[0];});
            for(;it!=keys_.end()&&(*it)[0]<=hi[0];++it){
                bool inside=true;
                for(std::size_t a=1;a<N;++a)if((*it)[a]<lo[a]||(*it)[a]>hi[a]){inside=false;break;}
                if(inside)visitCell(std::size_t(it-keys_.begin()));
            }
        }
        std::sort(hits.begin(),hits.end());
        out.reserve(hits.size());
        for(auto i:hits)out.push_back(entries_[i].id);
    }
    void queryPoint(const Point& p,std::vector<Id>& out,Scratch& scratch)const{query({p,p},out,scratch);}
    void queryBatch(std::span<const Bounds> queries,std::vector<std::size_t>& offsets,std::vector<Id>& ids,Scratch& scratch)const{
        offsets.clear();ids.clear();offsets.push_back(0);
        std::vector<Id> one;
        for(const auto& q:queries){query(q,one,scratch);ids.insert(ids.end(),one.begin(),one.end());offsets.push_back(ids.size());}
    }
    std::size_t size()const noexcept{return entries_.size();}
    Stats stats()const noexcept{
        std::size_t most=0;
        for(std::size_t i=0;i+1<offsets_.size();++i)most=std::max<std::size_t>(most,offsets_[i+1]-offsets_[i]);
        return {keys_.size(),refs_.size(),large_.size(),most};
    }
    // Allocation-free point query: fn(id) for every entry whose inclusive
    // bounds contain p, cell members in ID order, then large entries in ID
    // order. A point lies in one cell, so no deduplication is needed.
    template<class Fn>
    void visitPoint(const Point& p,Fn&& fn)const{
        Point cell{};
        for(std::size_t i=0;i<N;++i)cell[i]=spatial::integerCellFloor(p[i],cellSize_);
        const auto it=std::lower_bound(keys_.begin(),keys_.end(),cell);
        if(it!=keys_.end()&&*it==cell){
            const std::size_t k=std::size_t(it-keys_.begin());
            for(uint32_t r=offsets_[k];r<offsets_[k+1];++r)
                if(intersects(entries_[refs_[r]].bounds,{p,p}))fn(entries_[refs_[r]].id);
        }
        for(uint32_t i:large_)if(intersects(entries_[i].bounds,{p,p}))fn(entries_[i].id);
    }
    // Raw members of one integer cell (cell coordinates, not world units),
    // in ID order, without a bounds filter; large entries are not included.
    // Returns the member count. fn returns false to stop early.
    template<class Fn>
    std::size_t visitCellMembers(const Point& cell,Fn&& fn)const{
        const auto it=std::lower_bound(keys_.begin(),keys_.end(),cell);
        if(it==keys_.end()||*it!=cell)return 0;
        const std::size_t k=std::size_t(it-keys_.begin());
        for(uint32_t r=offsets_[k];r<offsets_[k+1];++r)
            if(!fn(entries_[refs_[r]].id))break;
        return offsets_[k+1]-offsets_[k];
    }
    // Every occupied cell in ascending key order with its member count.
    template<class Fn>
    void visitOccupiedCells(Fn&& fn)const{
        for(std::size_t k=0;k<keys_.size();++k)fn(keys_[k],std::size_t(offsets_[k+1]-offsets_[k]));
    }
    std::size_t largeCount()const noexcept{return large_.size();}
    int64_t cellSize()const noexcept{return cellSize_;}
private:
    static void validate(const Bounds& b){for(std::size_t i=0;i<N;++i)if(b.min[i]>b.max[i])throw std::invalid_argument("invalid sorted cell bounds");}
    static bool intersects(const Bounds& a,const Bounds& b){
        for(std::size_t i=0;i<N;++i)if(a.max[i]<b.min[i]||b.max[i]<a.min[i])return false;
        return true;
    }
    int64_t cellSize_=1;
    std::vector<Entry> entries_;
    std::vector<Point> keys_;
    std::vector<uint32_t> offsets_{0},refs_,large_;
};

} // namespace aiverse::lib::algorithms
