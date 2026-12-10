#pragma once
#include "DenseBuckets.h"
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Dense bounded-map cell lists: every item sits in exactly one cell of a
// w x h grid (the owner clamps its coordinates). Members of a cell are
// visited in ascending item index and cells row-major, so the candidate
// order is a pure function of the input. The head array is kept between
// builds and reset only at the cells the previous build used, so a large
// map is not cleared on every call.
class DenseCellLists {
public:
    // cellOf(i) returns the row-major cell index (< w*h) of item i.
    template<class CellOf>
    void build(int w,int h,std::size_t count,CellOf&& cellOf){
        if(w<=0||h<=0)throw std::invalid_argument("invalid dense cell list grid");
        if(count>std::size_t(std::numeric_limits<int32_t>::max()))throw std::invalid_argument("too many dense cell list items");
        const std::size_t cells=std::size_t(w)*std::size_t(h);
        if(head_.size()!=cells){head_.assign(cells,-1);used_.clear();}
        for(std::size_t c:used_)head_[c]=-1;
        used_.clear();
        w_=w;h_=h;
        next_.assign(count,-1);
        for(std::size_t i=count;i-->0;){
            const std::size_t c=cellOf(i);
            if(c>=cells)throw std::out_of_range("dense cell list cell");
            if(head_[c]<0)used_.push_back(c);
            next_[i]=head_[c];
            head_[c]=int32_t(i);
        }
    }
    // Clamped cell of floored coordinates.
    std::size_t clampedCell(int64_t x,int64_t y)const noexcept{
        const int64_t cx=x<0?0:(x>=w_?w_-1:x),cy=y<0?0:(y>=h_?h_-1:y);
        return std::size_t(cy)*std::size_t(w_)+std::size_t(cx);
    }
    static std::size_t clampedCell(int64_t x,int64_t y,int w,int h)noexcept{
        const int64_t cx=x<0?0:(x>=w?w-1:x),cy=y<0?0:(y>=h?h-1:y);
        return std::size_t(cy)*std::size_t(w)+std::size_t(cx);
    }
    // Clamped inclusive window over floored coordinates.
    BucketRect clampedRect(int64_t x0,int64_t y0,int64_t x1,int64_t y1)const noexcept{
        auto c=[](int64_t v,int n){return int(v<0?0:(v>=n?n-1:v));};
        return {c(x0,w_),c(x1,w_),c(y0,h_),c(y1,h_)};
    }
    // fn(item) for every member of the rect, rows then columns.
    template<class Fn>
    void visit(const BucketRect& rect,Fn&& fn)const{
        forEachBucketCell(rect,w_,[&](std::size_t cell){
            for(int32_t j=head_[cell];j>=0;j=next_[std::size_t(j)])fn(std::size_t(j));
        });
    }
    int width()const noexcept{return w_;}
    int height()const noexcept{return h_;}
private:
    int w_=0,h_=0;
    std::vector<int32_t> head_,next_;
    std::vector<std::size_t> used_;
};

} // namespace aiverse::spatial
