#pragma once
#include "IntegerCellRange.h"
#include <map>
#include <limits>
#include <utility>
namespace aiverse::spatial {

// Borrow the owner's existing sparse map; no duplicate index or cache.
// Half-open world rectangle, lexicographic cell order (X then Z), exact
// floor mapping. Small ranges enumerate cells; wide ranges scan only
// the stored X interval. Callback must not mutate the source map.
template<class Value,class Fn>
void visitOrderedCellMap(const std::map<std::pair<int64_t,int64_t>,Value>& cells,
                         std::array<int64_t,2> min,std::array<int64_t,2> maxExclusive,
                         int64_t span,Fn&& fn){
    if(span<=0)throw std::invalid_argument("invalid ordered cell span");
    if(min[0]>=maxExclusive[0]||min[1]>=maxExclusive[1]||cells.empty())return;
    const std::array<int64_t,2> max{maxExclusive[0]-1,maxExclusive[1]-1};
    std::array<int64_t,2> lo{},hi{};
    if(boundedCellRange(min,max,span,cells.size(),lo,hi)){
        // Swap axes for the same order as std::map<pair<X,Z>,...>.
        visitCellRange(std::array<int64_t,2>{lo[1],lo[0]},
                       std::array<int64_t,2>{hi[1],hi[0]},[&](const auto& cell){
            const auto it=cells.find({cell[1],cell[0]});
            if(it!=cells.end())fn(it->first,it->second);
        });
    }else{
        for(auto a=0u;a<2;++a){
            lo[a]=integerCellFloor(min[a],span);
            hi[a]=integerCellFloor(max[a],span);
        }
        auto it=cells.lower_bound({lo[0],std::numeric_limits<int64_t>::min()});
        for(;it!=cells.end()&&it->first.first<=hi[0];++it)
            if(it->first.second>=lo[1]&&it->first.second<=hi[1])
                fn(it->first,it->second);
    }
}
} // namespace aiverse::spatial
