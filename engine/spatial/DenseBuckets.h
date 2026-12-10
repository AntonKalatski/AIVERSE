#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Ordered broad-phase bucket candidates, NOT an exact point/radius query.
// Coordinates passed to planar helpers are already floored world units.
// Legacy planar division truncates toward zero after flooring; do not
// substitute the unbounded SpatialHash's negative-coordinate floor rule.
struct BucketRect {
    int x0=0,x1=-1,y0=0,y1=-1;
    bool empty()const noexcept{return x0>x1||y0>y1;}
    bool contains(int x,int y)const noexcept{
        return x>=x0&&x<=x1&&y>=y0&&y<=y1;
    }
};
struct BucketCell {int x=0,y=0;};

inline int64_t saturatingBucketAdd(int64_t a,int64_t b) noexcept {
    if(b>0&&a>std::numeric_limits<int64_t>::max()-b)return std::numeric_limits<int64_t>::max();
    if(b<0&&a<std::numeric_limits<int64_t>::min()-b)return std::numeric_limits<int64_t>::min();
    return a+b;
}
inline BucketCell clampedPlanarBucket(int64_t x,int64_t y,int cell,int w,int h) {
    if(cell<=0||w<=0||h<=0)throw std::invalid_argument("invalid planar bucket dimensions");
    return {int(std::clamp(x/cell,int64_t(0),int64_t(w-1))),
            int(std::clamp(y/cell,int64_t(0),int64_t(h-1)))};
}
inline BucketRect planarBucketWindow(int64_t x,int64_t y,int64_t radius,int cell,int w,int h) noexcept {
    if(cell<=0||w<=0||h<=0)return {};
    const int64_t r=saturatingBucketAdd(radius/cell,1);
    if(r<0)return {};
    const int64_t cx=x/cell,cy=y/cell;
    const auto x0=std::max<int64_t>(0,saturatingBucketAdd(cx,-r));
    const auto x1=std::min<int64_t>(w-1,saturatingBucketAdd(cx,r));
    const auto y0=std::max<int64_t>(0,saturatingBucketAdd(cy,-r));
    const auto y1=std::min<int64_t>(h-1,saturatingBucketAdd(cy,r));
    if(x0>x1||y0>y1)return {};
    return {int(x0),int(x1),int(y0),int(y1)};
}
// Row-major enumeration, with int64 index arithmetic to avoid overflow.
// Rect is already clipped by its owner.
template<class Fn>
inline void forEachBucketCell(const BucketRect& rect,int width,Fn&& fn){
    if(rect.empty())return;
    for(int64_t y=rect.y0;y<=rect.y1;++y)
        for(int64_t x=rect.x0;x<=rect.x1;++x)
            fn(size_t(y)*size_t(width)+size_t(x));
}

// These five fields intentionally retain the legacy save adapter's data
// shape. No derived caches, alternate ECS authority or timing-based route.
// Duplicate IDs and insertion order within each bucket are intentional.
template<class Id>
struct DenseBuckets {
    int cell=4,w=0,h=0;
    std::vector<std::vector<Id>> buckets;
    std::vector<int32_t> used;

    void resetBuckets(size_t count){
        if(count>size_t(std::numeric_limits<int32_t>::max()))
            throw std::invalid_argument("too many dense buckets");
        if(buckets.size()!=count){buckets.assign(count,{});used.clear();}
        for(int32_t i:used)buckets.at(size_t(i)).clear();
        used.clear();
    }
    void resetPlanar(int worldW,int worldH,int cellSize=4){
        if(worldW<0||worldH<0||cellSize<=0)
            throw std::invalid_argument("invalid planar bucket configuration");
        const int64_t nw=(int64_t(worldW)+cellSize-1)/cellSize+1;
        const int64_t nh=(int64_t(worldH)+cellSize-1)/cellSize+1;
        if(nw*nh>std::numeric_limits<int32_t>::max())
            throw std::invalid_argument("too many planar buckets");
        resetBuckets(size_t(nw*nh));cell=cellSize;w=int(nw);h=int(nh);
    }
    BucketCell planarCell(int64_t x,int64_t y)const{
        return clampedPlanarBucket(x,y,cell,w,h);
    }
    BucketRect planarWindow(int64_t x,int64_t y,int64_t radius)const noexcept{
        return planarBucketWindow(x,y,radius,cell,w,h);
    }
    void insertBucket(size_t index,Id id){
        auto& b=buckets.at(index);
        if(b.empty())used.push_back(int32_t(index));
        b.push_back(id);
    }
    void insertPlanar(Id id,int64_t x,int64_t y){
        const auto c=planarCell(x,y);
        insertBucket(size_t(c.y)*size_t(w)+size_t(c.x),id);
    }
    // Preserve order (and duplicates) supplied by an external topology.
    template<class Fn>void queryBuckets(std::span<const int32_t> ids,Fn&& fn)const{
        for(auto index:ids)for(Id id:buckets.at(size_t(index)))fn(id);
    }
    template<class Fn>void queryPlanar(int64_t x,int64_t y,int64_t radius,Fn&& fn)const{
        const auto rect=planarWindow(x,y,radius);
        if(rect.empty())return;
        const auto area=uint64_t(rect.x1-rect.x0+1)*uint64_t(rect.y1-rect.y0+1);
        // Same deterministic threshold and row-major order as GameCore.
        if(area>uint64_t(used.size())*4+16){
            std::vector<int32_t> hit;
            hit.reserve(used.size());
            for(int32_t i:used)if(rect.contains(i%w,i/w))hit.push_back(i);
            std::sort(hit.begin(),hit.end());
            queryBuckets(hit,fn);
            return;
        }
        forEachBucketCell(rect,w,[&](size_t index){
            for(Id id:buckets.at(index))fn(id);
        });
    }
};

} // namespace aiverse::spatial
