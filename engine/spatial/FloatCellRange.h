#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace aiverse::spatial {

// Closed floating-point AABB -> signed cell range. Double precision floor
// preserves negative coordinates and exact cell-boundary inclusion. The
// owner supplies its ABI coordinate/axis limits and remaining reference cap.
// On refusal neither output changes; no unchecked float-to-int conversion.
template<std::size_t N>
uint64_t boundedFloatCellRange(const std::array<double,N>& lower,
    const std::array<double,N>& upper,double size,int32_t minCell,int32_t maxCell,
    uint64_t maxAxisCells,uint64_t cap,std::array<int32_t,N>& lo,std::array<int32_t,N>& hi){
    static_assert(N>0);
    if(!std::isfinite(size)||size<=0||minCell>maxCell||!maxAxisCells||!cap)return 0;
    std::array<int32_t,N> nextLo{},nextHi{};
    uint64_t count=1;
    for(std::size_t a=0;a<N;++a){
        if(!std::isfinite(lower[a])||!std::isfinite(upper[a])||lower[a]>upper[a])return 0;
        const double l=std::floor(lower[a]/size),h=std::floor(upper[a]/size);
        if(!std::isfinite(l)||!std::isfinite(h)||l<double(minCell)||h>double(maxCell))return 0;
        nextLo[a]=int32_t(l);nextHi[a]=int32_t(h);
        const uint64_t cells=uint64_t(int64_t(nextHi[a])-int64_t(nextLo[a]))+1;
        if(cells>maxAxisCells||count>cap/cells)return 0;
        count*=cells;
    }
    lo=nextLo;hi=nextHi;return count;
}

// Closed AABB in a finite normalized grid. Pad is expressed in cell units.
// The owner controls the axis resolution and storage budget. Clamp only after
// floor, preserving boundary inclusion and the packed-grid addressing policy.
// Refusal leaves both outputs unchanged. This is not a point/shader lookup.
template<std::size_t N>
bool clampedNormalizedFloatCellRange(const std::array<double,N>& lower,
    const std::array<double,N>& upper,const std::array<double,N>& origin,
    const std::array<double,N>& span,unsigned axisCells,double pad,
    std::array<unsigned,N>& first,std::array<unsigned,N>& last){
    static_assert(N>0);
    if(!axisCells||!std::isfinite(pad)||pad<0)return false;
    std::array<unsigned,N> nextFirst{},nextLast{};
    const double hi=double(axisCells)-1.0;
    for(std::size_t k=0;k<N;++k){
        if(!std::isfinite(lower[k])||!std::isfinite(upper[k])||lower[k]>upper[k]||
            !std::isfinite(origin[k])||!std::isfinite(span[k])||span[k]<=0)return false;
        const double x=(lower[k]-origin[k])/span[k]*double(axisCells);
        const double y=(upper[k]-origin[k])/span[k]*double(axisCells);
        const double l=std::floor(x-pad),h=std::floor(y+pad);
        if(!std::isfinite(l)||!std::isfinite(h))return false;
        nextFirst[k]=unsigned(std::clamp(l,0.,hi));
        nextLast[k]=unsigned(std::clamp(h,0.,hi));
    }
    first=nextFirst;last=nextLast;return true;
}

} // namespace aiverse::spatial
