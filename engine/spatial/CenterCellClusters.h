#pragma once
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <vector>

namespace aiverse::spatial {

// Coarse cluster culling: items are grouped by the uniform cell that holds
// the centre of their AABB, and each cluster keeps the union of its members'
// bounds (a loose grid). A caller tests a cluster first and only then its
// members. Cells come in lexicographic key order, members in insertion
// order, so results do not depend on hash iteration. With lo==hi the
// structure is a plain point bucket grid (see visitNeighborhood). insert() refuses
// non-finite bounds or a centre whose cell index does not fit in int32
// instead of converting an out-of-range float.
template<std::size_t N,class Scalar=float>
class CenterCellClusters {
public:
    using Vec=std::array<Scalar,N>;
    using Key=std::array<int32_t,N>;
    struct Cluster {Vec lo{},hi{};std::vector<std::size_t> members;};

    explicit CenterCellClusters(double cellSize=32.):cellSize_(cellSize){}
    void clear(){cells_.clear();}
    bool insert(const Vec& lo,const Vec& hi,std::size_t member){
        if(!(cellSize_>0)||!std::isfinite(cellSize_))return false;
        Key key{};
        for(std::size_t a=0;a<N;++a){
            if(!std::isfinite(double(lo[a]))||!std::isfinite(double(hi[a])))return false;
            // Centre and floor computed in Scalar precision, as callers did.
            const Scalar centre=(lo[a]+hi[a])*Scalar(.5);
            const double cell=std::floor(double(centre/Scalar(cellSize_)));
            if(!(cell>=double(std::numeric_limits<int32_t>::min())&&cell<=double(std::numeric_limits<int32_t>::max())))return false;
            key[a]=int32_t(cell);
        }
        auto& c=cells_[key];
        if(c.members.empty()){c.lo=lo;c.hi=hi;}
        else for(std::size_t a=0;a<N;++a){c.lo[a]=std::min(c.lo[a],lo[a]);c.hi[a]=std::max(c.hi[a],hi[a]);}
        c.members.push_back(member);
        return true;
    }
    // Cell of a point (same floor as insert); false when unrepresentable.
    bool keyOf(const Vec& p,Key& key)const{
        Key next{};
        for(std::size_t a=0;a<N;++a){
            if(!std::isfinite(double(p[a])))return false;
            const double cell=std::floor(double(p[a]/Scalar(cellSize_)));
            if(!(cell>=double(std::numeric_limits<int32_t>::min())&&cell<=double(std::numeric_limits<int32_t>::max())))return false;
            next[a]=int32_t(cell);
        }
        key=next;return true;
    }
    const Cluster* find(const Key& key)const{
        const auto it=cells_.find(key);
        return it==cells_.end()?nullptr:&it->second;
    }
    // Members of the 3^N cells around the point's cell (radius <= cellSize
    // neighbourhood search when items are points). fn returns true to stop.
    template<class Fn>
    bool visitNeighborhood(const Vec& p,Fn&& fn)const{
        Key centre{};
        if(!keyOf(p,centre))return false;
        Key k{};
        return visitNeighborhoodAxis(0,centre,k,fn);
    }
    std::size_t size()const noexcept{return cells_.size();}
    const std::map<Key,Cluster>& clusters()const noexcept{return cells_;}
    double cellSize()const noexcept{return cellSize_;}
private:
    template<class Fn>
    bool visitNeighborhoodAxis(std::size_t axis,const Key& centre,Key& k,Fn& fn)const{
        if(axis==N){
            const auto* c=find(k);
            if(c)for(std::size_t m:c->members)if(fn(m))return true;
            return false;
        }
        for(int64_t d=-1;d<=1;++d){
            const int64_t v=int64_t(centre[axis])+d;
            if(v<std::numeric_limits<int32_t>::min()||v>std::numeric_limits<int32_t>::max())continue;
            k[axis]=int32_t(v);
            if(visitNeighborhoodAxis(axis+1,centre,k,fn))return true;
        }
        return false;
    }
    double cellSize_;
    std::map<Key,Cluster> cells_;
};

} // namespace aiverse::spatial
