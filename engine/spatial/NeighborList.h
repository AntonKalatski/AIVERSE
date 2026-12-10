#pragma once
#include "SortedCellGrid.h"
#include <span>
#include <vector>

namespace aiverse::lib::algorithms {

// Verlet neighbour lists for point sets (crowds, boids, particles on CPU).
// build() stores, for every point, all others within radius+skin; update()
// reuses the lists while no point has moved more than skin/2 since the last
// build, which guarantees every pair now within radius was listed. All
// distances are exact integer squares, so results are platform independent.
// forEachNeighbor() visits neighbours within radius in ascending ID order.
template<std::size_t N,class Id=uint64_t>
class VerletNeighborList {
public:
    using Point=typename SpatialGrid<N,Id>::Point;
    using Distance=typename SpatialGrid<N,Id>::Distance;
    struct Item {Id id;Point position;};
    struct Stats {std::size_t builds=0,reuses=0,listed=0;};

    VerletNeighborList(int64_t radius,int64_t skin):radius_(radius),skin_(skin){
        if(radius<0||skin<0||radius>(int64_t(1)<<61)||skin>(int64_t(1)<<61))
            throw std::invalid_argument("invalid neighbour list radius");
    }
    // Returns true when the lists were rebuilt.
    bool update(std::span<const Item> input){
        std::vector<Item> next(input.begin(),input.end());
        std::sort(next.begin(),next.end(),[](const Item& a,const Item& b){return a.id<b.id;});
        for(std::size_t i=1;i<next.size();++i)if(next[i-1].id==next[i].id)throw std::invalid_argument("duplicate neighbour id");
        bool reuse=next.size()==anchor_.size()&&!anchor_.empty();
        const auto half=Distance::square(uint64_t(skin_));
        for(std::size_t i=0;reuse&&i<next.size();++i){
            if(next[i].id!=anchor_[i].id){reuse=false;break;}
            // 4*moved^2 <= skin^2  <=>  moved <= skin/2, exactly.
            Distance moved;
            for(std::size_t a=0;a<N;++a)moved.addSquare(spatial::exactAbsDiff(next[i].position[a],anchor_[i].position[a])*2);
            const bool overflowSafe=[&]{for(std::size_t a=0;a<N;++a)if(spatial::exactAbsDiff(next[i].position[a],anchor_[i].position[a])>(uint64_t(1)<<62))return false;return true;}();
            if(!overflowSafe||half<moved)reuse=false;
        }
        items_=std::move(next);
        if(reuse){++stats_.reuses;return false;}
        rebuild();return true;
    }
    template<class Fn>void forEachNeighbor(std::size_t index,Fn&& fn)const{
        const auto r2=Distance::square(uint64_t(radius_));
        for(uint32_t k=offsets_[index];k<offsets_[index+1];++k){
            const auto& other=items_[lists_[k]];
            if(!(r2<distance(items_[index].position,other.position)))fn(other.id);
        }
    }
    void neighbors(std::size_t index,std::vector<Id>& out)const{out.clear();forEachNeighbor(index,[&](Id id){out.push_back(id);});}
    // Items are kept sorted by ID; index i refers to items()[i].
    const std::vector<Item>& items()const noexcept{return items_;}
    const Stats& stats()const noexcept{return stats_;}
private:
    static Distance distance(const Point& a,const Point& b){
        Distance d;for(std::size_t i=0;i<N;++i)d.addSquare(spatial::exactAbsDiff(a[i],b[i]));return d;
    }
    void rebuild(){
        ++stats_.builds;
        anchor_=items_;
        const int64_t reach=radius_+skin_;
        const auto reach2=Distance::square(uint64_t(reach));
        std::vector<BvhEntry<N,uint32_t>> rows;rows.reserve(items_.size());
        for(uint32_t i=0;i<items_.size();++i)rows.push_back({i,{items_[i].position,items_[i].position}});
        SortedCellGrid<N,uint32_t> grid;grid.build(rows,std::max<int64_t>(reach,1),1);
        typename SortedCellGrid<N,uint32_t>::Scratch scratch;
        offsets_.assign(1,0);lists_.clear();
        std::vector<uint32_t> found;
        constexpr auto lo=std::numeric_limits<int64_t>::min(),hi=std::numeric_limits<int64_t>::max();
        for(uint32_t i=0;i<items_.size();++i){
            typename SortedCellGrid<N,uint32_t>::Bounds box;
            for(std::size_t a=0;a<N;++a){
                const auto p=items_[i].position[a];
                box.min[a]=p<lo+reach?lo:p-reach;box.max[a]=p>hi-reach?hi:p+reach;
            }
            grid.query(box,found,scratch);
            for(auto j:found)if(j!=i&&!(reach2<distance(items_[i].position,items_[j].position)))lists_.push_back(j);
            offsets_.push_back(uint32_t(lists_.size()));
        }
        stats_.listed=lists_.size();
    }
    int64_t radius_,skin_;
    std::vector<Item> items_,anchor_;
    std::vector<uint32_t> offsets_{0},lists_;
    Stats stats_{};
};

} // namespace aiverse::lib::algorithms
