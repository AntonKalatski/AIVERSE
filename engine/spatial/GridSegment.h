#pragma once
#include "ExactIntegerMetric.h"
#include "IntegerCellRange.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>

namespace aiverse::spatial {

// Exact integer grid traversal (Amanatides-Woo DDA) of the closed segment
// from->to. Cell c covers the half-open real interval [c*span,(c+1)*span) on
// each axis; every cell containing a point of the segment is visited, in
// nondecreasing order of the segment parameter. Crossing parameters are exact
// rationals, so the order is identical on every platform. When several axes
// cross at the same parameter (an exact lattice corner) the axes step one at a
// time in axis order, so a few corner-adjacent cells are visited too: this is
// a conservative broad-phase cell set, not an exact covering. Returns false
// (after visiting maxCells cells) when the budget is exhausted; callers fall
// back to a bounded box query.
template<std::size_t N,class Fn>
bool visitSegmentCells(const std::array<int64_t,N>& from,const std::array<int64_t,N>& to,
                       int64_t span,std::size_t maxCells,Fn&& fn){
    static_assert(N>0);
    if(span<=0)throw std::invalid_argument("invalid segment cell span");
    if(!maxCells)return false;
    std::array<int64_t,N> cell{};
    for(std::size_t a=0;a<N;++a)cell[a]=integerCellFloor(from[a],span);
    std::size_t visited=0;
    auto emit=[&]()->bool{
        if(visited==maxCells)return false;
        ++visited;fn(std::as_const(cell));return true;
    };
    if(!emit())return false;
    constexpr auto lowest=std::numeric_limits<int64_t>::min();
    constexpr auto highest=std::numeric_limits<int64_t>::max();
    for(;;){
        std::array<ExactRatio,N> next{};
        std::array<bool,N> crosses{};
        bool any=false;ExactRatio best{};
        for(std::size_t a=0;a<N;++a){
            if(from[a]==to[a])continue;
            const bool negative=to[a]<from[a];
            const uint64_t d=exactAbsDiff(to[a],from[a]);
            int64_t boundary=0;
            if(!negative){
                // Leaves cell when x >= (c+1)*span.
                if(cell[a]>=highest/span)continue;
                boundary=(cell[a]+1)*span;
                if(boundary>to[a])continue;
            }else{
                // Leaves cell when x < c*span; crossing at x == c*span.
                if(cell[a]<lowest/span)continue;
                boundary=cell[a]*span;
                if(to[a]>=boundary)continue;
            }
            next[a]=ExactRatio::of(boundary,from[a],negative,d);
            crosses[a]=true;
            if(!any||next[a]<best){best=next[a];any=true;}
        }
        if(!any)return true;
        for(std::size_t a=0;a<N;++a){
            if(!crosses[a]||!(next[a]==best))continue;
            cell[a]+=to[a]<from[a]?-1:1;
            if(!emit())return false;
        }
    }
}

} // namespace aiverse::spatial
