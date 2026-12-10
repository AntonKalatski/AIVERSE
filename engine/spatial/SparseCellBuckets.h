#pragma once
#include "IntegerCellRange.h"
#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace aiverse::spatial {

// Persistent sparse cell -> bucket storage for per-frame rebuilt indexes
// (SPATIUM stage 42), e.g. network relevance. Buckets and the cell index
// survive frames (no per-frame allocation); beginFrame() empties buckets
// and drops the whole index once it holds more than 4*expected+64 cells.
// visitBox() walks an inclusive cell box in last-axis-fastest order, or,
// when the box has more than twice as many cells as occupied buckets, the
// occupied buckets in creation order. Both orders are deterministic.
template<std::size_t N,class Entry>
class SparseCellBuckets {
public:
    using Cell=std::array<int64_t,N>;
private:
    struct Hash {
        size_t operator()(const Cell& c)const noexcept{
            uint64_t h=1469598103934665603ull;
            for(int64_t v:c){h^=uint64_t(v);h*=1099511628211ull;h^=h>>29;}
            return size_t(h);
        }
    };
    std::unordered_map<Cell,uint32_t,Hash> index_;
    std::vector<std::vector<Entry>> buckets_;
    std::vector<Cell> cells_;
    size_t used_=0;
public:
    void beginFrame(size_t expectedEntries){
        if(buckets_.size()>4*expectedEntries+64){index_.clear();buckets_.clear();buckets_.shrink_to_fit();cells_.clear();}
        for(auto& b:buckets_)b.clear();
        used_=0;
    }
    void insert(const Cell& cell,const Entry& e){
        auto [it,fresh]=index_.try_emplace(cell,uint32_t(buckets_.size()));
        if(fresh){buckets_.emplace_back();cells_.push_back(cell);}
        auto& b=buckets_[it->second];
        if(b.empty())++used_;
        b.push_back(e);
    }
    size_t usedCells()const noexcept{return used_;}
    size_t storedCells()const noexcept{return buckets_.size();}
    // fn(const std::vector<Entry>&) for each non-empty bucket in [lo,hi].
    template<class Fn>
    void visitBox(const Cell& lo,const Cell& hi,Fn&& fn)const{
        if(!used_)return;
        uint64_t volume=1;
        for(std::size_t i=0;i<N;++i){
            if(lo[i]>hi[i])return;
            const uint64_t extent=uint64_t(hi[i])-uint64_t(lo[i])+1;
            volume=extent!=0&&volume>UINT64_MAX/extent?UINT64_MAX:volume*extent;
        }
        if(volume>2*used_){
            for(std::size_t b=0;b<buckets_.size();++b){
                if(buckets_[b].empty())continue;
                bool inside=true;
                for(std::size_t i=0;i<N&&inside;++i)inside=cells_[b][i]>=lo[i]&&cells_[b][i]<=hi[i];
                if(inside)fn(buckets_[b]);
            }
            return;
        }
        visitCellRangeLastAxisFirst(lo,hi,[&](const auto& cell){
            Cell c;for(std::size_t i=0;i<N;++i)c[i]=int64_t(cell[i]);
            auto it=index_.find(c);
            if(it!=index_.end()&&!buckets_[it->second].empty())fn(buckets_[it->second]);
        });
    }
};

} // namespace aiverse::spatial
