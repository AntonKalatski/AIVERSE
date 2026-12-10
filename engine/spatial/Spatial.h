#pragma once
#include "ExactIntegerMetric.h"
#include "IntegerCellRange.h"
#include <array>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <span>
#include <type_traits>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <cmath>
#include <limits>
#include <utility>
#include <cstddef>
namespace aiverse::lib::algorithms {
template<std::size_t N,class Id=uint64_t,bool Hashed=false,bool OrderedBuckets=false> class SpatialGrid {
public:
    using Point=std::array<int64_t,N>;
    struct Bounds {Point min,max;}; // inclusive
private:
    int64_t cellSize_;
    std::map<Id,Bounds> objects_;
    struct PointHash {
        size_t operator()(const Point& p)const noexcept{
            uint64_t h=0x9e3779b97f4a7c15ULL;
            for(auto x:p){uint64_t v=uint64_t(x);v=(v^(v>>30))*0xbf58476d1ce4e5b9ULL;v=(v^(v>>27))*0x94d049bb133111ebULL;v^=v>>31;h^=v+0x9e3779b97f4a7c15ULL+(h<<6)+(h>>2);}
            return size_t(h);
        }
    };
    // OrderedBuckets keeps logarithmic membership removal for dense
    // overlapping collider sets.
    using Bucket=std::conditional_t<OrderedBuckets,std::set<Id>,std::vector<Id>>;
    using Cells=std::conditional_t<Hashed,std::unordered_map<Point,Bucket,PointHash>,std::map<Point,Bucket>>;
    Cells cells_;
    Bucket large_;
    static void append(Bucket& bucket,Id id){
        if constexpr(OrderedBuckets)bucket.insert(id);
        else bucket.push_back(id);
    }
    static void discard(Bucket& bucket,Id id){
        if constexpr(OrderedBuckets)bucket.erase(id);
        else bucket.erase(std::remove(bucket.begin(),bucket.end(),id),bucket.end());
    }
    static constexpr size_t maxCells=4096;
    int64_t cell(int64_t x)const {return spatial::integerCellFloor(x,cellSize_);}
    bool range(const Bounds& b,Point& lo,Point& hi)const {
        return spatial::boundedCellRange(b.min,b.max,cellSize_,maxCells,lo,hi)!=0;
    }
    template<class F> static void visit(Point lo,const Point& hi,F f){
        spatial::visitCellRange(lo,hi,f);
    }
    static bool intersects(const Bounds&a,const Bounds&b){for(size_t i=0;i<N;++i)if(a.max[i]<b.min[i]||b.max[i]<a.min[i])return false;return true;}
public:
    explicit SpatialGrid(int64_t size):cellSize_(size){static_assert(N>0);if(size<=0)throw std::invalid_argument("invalid cell size");}
    Point cellOf(const Point& p)const{
        Point result{};for(size_t i=0;i<N;++i)result[i]=cell(p[i]);return result;
    }
    void clear(){objects_.clear();cells_.clear();large_.clear();}
    bool erase(Id id){
        auto it=objects_.find(id);if(it==objects_.end())return false;
        Point lo{},hi{};
        if(range(it->second,lo,hi))visit(lo,hi,[&](const Point&p){auto c=cells_.find(p);if(c!=cells_.end()){auto& v=c->second;discard(v,id);if(v.empty())cells_.erase(c);}});
        else discard(large_,id);
        objects_.erase(it);return true;
    }
    // An existing ID whose cell range (or oversized fallback) is unchanged
    // only updates its bounds; bucket memberships are kept.
    void upsert(Id id,Bounds b){
        for(size_t i=0;i<N;++i)if(b.min[i]>b.max[i])throw std::invalid_argument("invalid bounds");
        Point lo{},hi{};const bool fitsCellBudget=range(b,lo,hi);
        if(auto it=objects_.find(id);it!=objects_.end()){
            Point oldLo{},oldHi{};const bool oldFits=range(it->second,oldLo,oldHi);
            if((!oldFits&&!fitsCellBudget)||(oldFits&&fitsCellBudget&&oldLo==lo&&oldHi==hi)){
                it->second=b;return;
            }
            erase(id);
        }
        objects_.emplace(id,b);
        if(fitsCellBudget)visit(lo,hi,[&](const Point&p){append(cells_[p],id);});else append(large_,id);
    }
    bool contains(Id id)const{return objects_.contains(id);}
    // Keep bucket memberships intact when an object moves within the same
    // cell range (or remains in the oversized fallback).
    bool updateExisting(Id id,Bounds b){
        for(size_t i=0;i<N;++i)if(b.min[i]>b.max[i])throw std::invalid_argument("invalid bounds");
        auto it=objects_.find(id);
        if(it==objects_.end())throw std::invalid_argument("unknown spatial id");
        const auto& old=it->second;
        if(old.min==b.min&&old.max==b.max)return false;
        upsert(id,b);
        return true;
    }
    void upsertPoint(Id id,Point p){upsert(id,{p,p});}
    void query(Bounds b,std::vector<Id>& out)const{
        for(size_t i=0;i<N;++i)if(b.min[i]>b.max[i])throw std::invalid_argument("invalid bounds");
        out.clear();Point lo{},hi{};
        if(range(b,lo,hi)){
            // Flat accumulation then sort/unique: much cheaper than inserting
            // every membership into a node-based set, for both bucket kinds.
            out.assign(large_.begin(),large_.end());
            visit(lo,hi,[&](const Point&p){auto it=cells_.find(p);if(it!=cells_.end())out.insert(out.end(),it->second.begin(),it->second.end());});
            std::sort(out.begin(),out.end());out.erase(std::unique(out.begin(),out.end()),out.end());
            out.erase(std::remove_if(out.begin(),out.end(),[&](Id id){return !intersects(objects_.at(id),b);}),out.end());
        }else for(const auto& [id,a]:objects_)if(intersects(a,b))out.push_back(id);
    }
    // Exact squared distance to the nearest point of an inclusive AABB.
    // Integer-only, so identical on every platform for the full int64 range.
    using Distance=spatial::ExactSquaredDistance;
    static Distance distanceSquared(const Point& p,const Bounds& b){
        Distance d;
        for(size_t i=0;i<N;++i){
            if(p[i]<b.min[i])d.addSquare(spatial::exactAbsDiff(b.min[i],p[i]));
            else if(p[i]>b.max[i])d.addSquare(spatial::exactAbsDiff(p[i],b.max[i]));
        }return d;
    }
    void radius(const Point& p,int64_t r,std::vector<Id>& out)const{
        if(r<0)throw std::invalid_argument("negative radius");
        Bounds b{};
        for(size_t i=0;i<N;++i){
            b.min[i]=p[i]<std::numeric_limits<int64_t>::min()+r?std::numeric_limits<int64_t>::min():p[i]-r;
            b.max[i]=p[i]>std::numeric_limits<int64_t>::max()-r?std::numeric_limits<int64_t>::max():p[i]+r;
        }
        query(b,out);
        const auto rr=Distance::square(uint64_t(r));
        out.erase(std::remove_if(out.begin(),out.end(),[&](Id id){return distanceSquared(p,objects_.at(id))>rr;}),out.end());
    }
    // Exact k nearest by (squared distance, ID). Expands Chebyshev shells of
    // cells around p and stops once no unseen object can rank inside the
    // top k; falls back to the exhaustive scan when the shell walk would
    // cost more than scanning (sparse grids, extreme coordinates).
    void nearest(const Point& p,size_t k,std::vector<Id>& out)const{
        out.clear();if(!k||objects_.empty())return;
        constexpr int64_t limit=int64_t(1)<<61;
        bool local=objects_.size()>k+32;
        for(size_t i=0;i<N&&local;++i)local=p[i]>-limit&&p[i]<limit&&cellSize_<limit;
        if(!local){nearestExhaustive(p,k,out);return;}
        std::vector<std::pair<Distance,Id>> top;   // sorted, at most k
        std::unordered_set<Id> seen;               // membership only, never iterated
        auto consider=[&](Id id){
            if(!seen.insert(id).second)return;
            const std::pair<Distance,Id> item{distanceSquared(p,objects_.at(id)),id};
            if(top.size()==k&&!(item<top.back()))return;
            top.insert(std::upper_bound(top.begin(),top.end(),item),item);
            if(top.size()>k)top.pop_back();
        };
        for(Id id:large_)consider(id);
        const Point c=cellOf(p);
        const size_t budget=4*objects_.size()+64;
        size_t visited=0;
        for(int64_t r=0;;++r){
            if(r>=limit/cellSize_-2){nearestExhaustive(p,k,out);return;}
            Point lo{},hi{};
            for(size_t i=0;i<N;++i){lo[i]=c[i]-r;hi[i]=c[i]+r;}
            uint64_t shell=1;
            for(size_t i=0;i<N;++i)shell=std::min<uint64_t>(shell*uint64_t(2*r+1),uint64_t(budget)+1);
            if(visited+shell>budget){nearestExhaustive(p,k,out);return;}
            visited+=size_t(shell);
            visit(lo,hi,[&](const Point& q){
                bool onShell=false;
                for(size_t i=0;i<N;++i)onShell|=q[i]==lo[i]||q[i]==hi[i];
                if(!onShell)return;
                const auto it=cells_.find(q);
                if(it!=cells_.end())for(Id id:it->second)consider(id);
            });
            if(seen.size()==objects_.size())break;
            if(top.size()<k)continue;
            // Unseen objects lie entirely outside the cube of cells [lo,hi].
            uint64_t bound=std::numeric_limits<uint64_t>::max();
            for(size_t i=0;i<N;++i){
                bound=std::min(bound,uint64_t(p[i]-(lo[i]*cellSize_-1)));
                bound=std::min(bound,uint64_t((hi[i]+1)*cellSize_-p[i]));
            }
            if(top.back().first<Distance::square(bound))break;
        }
        for(const auto& t:top)out.push_back(t.second);
    }
    // Exact exhaustive nearest search; bounded output, stable ID tie break.
    void nearestExhaustive(const Point& p,size_t k,std::vector<Id>& out)const{
        out.clear();if(!k)return;
        std::vector<std::pair<Distance,Id>> ranked;
        ranked.reserve(objects_.size());
        for(const auto& [id,b]:objects_)ranked.emplace_back(distanceSquared(p,b),id);
        k=std::min(k,ranked.size());
        std::partial_sort(ranked.begin(),ranked.begin()+std::ptrdiff_t(k),ranked.end());
        for(size_t i=0;i<k;++i)out.push_back(ranked[i].second);
    }
    // Segment query via slab clipping. Results sorted by entry parameter then
    // ID. Parameters are exact rationals, so ordering is platform independent.
    void segment(const Point& from,const Point& to,std::vector<Id>& out)const{
        using Ratio=spatial::ExactRatio;
        Bounds box{};for(size_t i=0;i<N;++i){box.min[i]=std::min(from[i],to[i]);box.max[i]=std::max(from[i],to[i]);}
        query(box,out);
        std::vector<std::pair<Ratio,Id>> hits;
        for(Id id:out){
            const auto& b=objects_.at(id);Ratio lo{false,0,1},hi{false,1,1};bool hit=true;
            for(size_t i=0;i<N&&hit;++i){
                if(from[i]==to[i]){if(from[i]<b.min[i]||from[i]>b.max[i])hit=false;continue;}
                const bool negative=to[i]<from[i];
                const uint64_t d=spatial::exactAbsDiff(to[i],from[i]);
                auto a=Ratio::of(b.min[i],from[i],negative,d);
                auto z=Ratio::of(b.max[i],from[i],negative,d);
                if(z<a)std::swap(a,z);
                if(lo<a)lo=a;
                if(z<hi)hi=z;
                if(hi<lo)hit=false;
            }
            if(hit)hits.emplace_back(lo,id);
        }
        std::sort(hits.begin(),hits.end());out.clear();for(const auto& h:hits)out.push_back(h.second);
    }
    // CSR-style batch output; offsets.size()==queries.size()+1.
    void queryBatch(std::span<const Bounds> queries,std::vector<size_t>& offsets,std::vector<Id>& ids)const{
        offsets.clear();ids.clear();offsets.push_back(0);
        std::vector<Id> scratch;
        for(const auto& b:queries){query(b,scratch);ids.insert(ids.end(),scratch.begin(),scratch.end());offsets.push_back(ids.size());}
    }
    size_t size()const{return objects_.size();}
    int64_t cellSize()const noexcept{return cellSize_;}
    // Raw membership access for owners that enumerate their own cell sets
    // (e.g. DDA walks). Ids may repeat across cells; callers deduplicate and
    // apply their exact predicate. visitLarge covers the oversized fallback.
    template<class F> void visitCell(const Point& cell,F&& f)const{
        const auto it=cells_.find(cell);
        if(it!=cells_.end())for(Id id:it->second)f(id);
    }
    template<class F> void visitLarge(F&& f)const{for(Id id:large_)f(id);}
    const Bounds* boundsOf(Id id)const{const auto it=objects_.find(id);return it==objects_.end()?nullptr:&it->second;}
};
template<size_t N,class Id=uint64_t> using OrderedSpatialGrid=SpatialGrid<N,Id,false,true>;
template<size_t N,class Id=uint64_t> using SpatialHash=SpatialGrid<N,Id,true>;
template<class Id=uint64_t> using SpatialHash2D=SpatialHash<2,Id>;
template<class Id=uint64_t> using SpatialHash3D=SpatialHash<3,Id>;
template<class Id=uint64_t> using SpatialGrid2D=SpatialGrid<2,Id>;
template<class Id=uint64_t> using SpatialGrid3D=SpatialGrid<3,Id>;
}
