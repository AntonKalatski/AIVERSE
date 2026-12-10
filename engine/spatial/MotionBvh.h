#pragma once
#include "Bvh.h"
#include "MedianSplitHierarchy.h"
#include "RayPacket.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Motion BVH (SPATIUM stage 44): each entry moves linearly from bounds b0 at
// t=0 to bounds b1 at t=1 (min and max corners interpolate independently, so
// boxes may also grow or shrink). Nodes store the merged bounds at t=0 and at
// t=1; because interpolation is linear, a node interpolated at any t contains
// every child interpolated at the same t, so pruning is exact.
//
// Topology comes from the shared median-split builder
// (buildMedianSplitHierarchy) over the centres of the swept union bounds.
//
// Time is an exact rational num/den, 0 <= num <= den, 1 <= den <= 2^22.
// Coordinates must lie within +-2^30, so every predicate is exact int64
// arithmetic (products stay below 2^62) and ray tests see interpolated
// coordinates that are exactly representable before one correctly rounded
// division. All queries return results identical to a brute-force scan with
// the static predicates below (overlapsAt, overlapsUnion, overlapsDuring,
// rayAt).
struct MotionTime {
    int64_t num=0,den=1;
};
inline constexpr int64_t kMotionCoordLimit=int64_t(1)<<30;
inline constexpr int64_t kMotionTimeDenLimit=int64_t(1)<<22;

template<std::size_t N,class Id>
struct MotionEntry {
    using Bounds=typename lib::algorithms::SpatialGrid<N,Id>::Bounds;
    Id id{};
    Bounds b0{},b1{};
};

template<std::size_t N,class Id=uint64_t>
class MotionBvh {
public:
    using Entry=MotionEntry<N,Id>;
    using Bounds=typename Entry::Bounds;
    struct Stats {std::size_t nodeVisits=0,entryTests=0;};

    static void validateTime(MotionTime t){
        if(t.den<1||t.den>kMotionTimeDenLimit||t.num<0||t.num>t.den)throw std::invalid_argument("invalid motion time");
    }
    static void validateBounds(const Bounds& b){
        for(std::size_t k=0;k<N;++k)
            if(b.min[k]>b.max[k]||b.min[k]<-kMotionCoordLimit||b.max[k]>kMotionCoordLimit)
                throw std::invalid_argument("invalid motion bounds");
    }
    // Interpolated coordinate times den (exact, |result| <= 2^52).
    static int64_t scaled(int64_t v0,int64_t v1,MotionTime t){return v0*(t.den-t.num)+v1*t.num;}
    static int64_t floorDiv(int64_t a,int64_t b){int64_t q=a/b;if((a%b!=0)&&((a<0)!=(b<0)))--q;return q;}
    static int64_t ceilDiv(int64_t a,int64_t b){return -floorDiv(-a,b);}
    // Smallest integer box containing the exact interpolated box.
    static Bounds outerBoundsAt(const Bounds& b0,const Bounds& b1,MotionTime t){
        Bounds r;
        for(std::size_t k=0;k<N;++k){
            r.min[k]=floorDiv(scaled(b0.min[k],b1.min[k],t),t.den);
            r.max[k]=ceilDiv(scaled(b0.max[k],b1.max[k],t),t.den);
        }
        return r;
    }
    static bool overlapsAt(const Bounds& b0,const Bounds& b1,const Bounds& q,MotionTime t){
        for(std::size_t k=0;k<N;++k){
            if(scaled(b0.min[k],b1.min[k],t)>q.max[k]*t.den)return false;
            if(scaled(b0.max[k],b1.max[k],t)<q.min[k]*t.den)return false;
        }
        return true;
    }
    static bool overlapsUnion(const Bounds& b0,const Bounds& b1,const Bounds& q){
        for(std::size_t k=0;k<N;++k)
            if(std::min(b0.min[k],b1.min[k])>q.max[k]||std::max(b0.max[k],b1.max[k])<q.min[k])return false;
        return true;
    }
    // Exact: does some t in [0,1] make the interpolated box overlap q?
    static bool overlapsDuring(const Bounds& b0,const Bounds& b1,const Bounds& q){
        // Feasible interval [loN/loD, hiN/hiD] with positive denominators.
        int64_t loN=0,loD=1,hiN=1,hiD=1;
        // a + b t <= c
        auto constrain=[&](int64_t a,int64_t b,int64_t c){
            if(b==0)return a<=c;
            const int64_t n=b>0?c-a:a-c,d=b>0?b:-b;   // t <= n/d (b>0) or t >= n/d (b<0)
            if(b>0){if(n*hiD<hiN*d){hiN=n;hiD=d;}}
            else{if(n*loD>loN*d){loN=n;loD=d;}}
            return loN*hiD<=hiN*loD;
        };
        for(std::size_t k=0;k<N;++k){
            if(!constrain(b0.min[k],b1.min[k]-b0.min[k],q.max[k]))return false;
            if(!constrain(-b0.max[k],-(b1.max[k]-b0.max[k]),-q.min[k]))return false;
        }
        return true;
    }
    // Ray against the exact interpolated box (double, one rounding per coordinate).
    static std::optional<double> rayAt(const Bounds& b0,const Bounds& b1,const PreparedRay<N>& ray,MotionTime t,
                                       double tmax){
        std::array<double,N> mn{},mx{};
        for(std::size_t k=0;k<N;++k){
            mn[k]=double(scaled(b0.min[k],b1.min[k],t))/double(t.den);
            mx[k]=double(scaled(b0.max[k],b1.max[k],t))/double(t.den);
        }
        double tn;
        if(!rayIntervalBox(ray,mn,mx,ray.tmin,tmax,tn))return std::nullopt;
        return tn;
    }

    void build(std::span<const Entry> entries,uint32_t leafSize=4){
        if(!leafSize)throw std::invalid_argument("invalid leaf size");
        if(entries.size()>std::size_t(std::numeric_limits<uint32_t>::max()/2))throw std::invalid_argument("too many motion entries");
        std::vector<Entry> next(entries.begin(),entries.end());
        for(const auto& e:next){validateBounds(e.b0);validateBounds(e.b1);}
        std::sort(next.begin(),next.end(),[](const Entry& a,const Entry& b){return a.id<b.id;});
        for(std::size_t i=1;i<next.size();++i)if(next[i-1].id==next[i].id)throw std::invalid_argument("duplicate motion id");
        std::vector<Node> nodes;
        std::vector<uint32_t> items(next.size());
        for(uint32_t i=0;i<items.size();++i)items[i]=i;
        if(!items.empty()){
            nodes.reserve(2*items.size());
            // centre*4 of the swept union box (sum of four coordinates, < 2^33).
            auto centre=[&](uint32_t i,std::size_t k){
                return std::min(next[i].b0.min[k],next[i].b1.min[k])+std::max(next[i].b0.max[k],next[i].b1.max[k]);
            };
            auto open=[&](uint32_t first,uint32_t count,uint32_t){
                Node n;n.first=first;n.count=count;
                n.b0=next[items[first]].b0;n.b1=next[items[first]].b1;
                for(uint32_t j=first+1;j<first+count;++j){merge(n.b0,next[items[j]].b0);merge(n.b1,next[items[j]].b1);}
                nodes.push_back(n);
                return uint32_t(nodes.size()-1);
            };
            auto leaf=[&](uint32_t,uint32_t,uint32_t count){return count<=leafSize;};
            auto less=[&](uint32_t,uint32_t first,uint32_t count){
                std::size_t axis=0;int64_t widest=-1;
                for(std::size_t k=0;k<N;++k){
                    int64_t lo=centre(items[first],k),hi=lo;
                    for(uint32_t j=first;j<first+count;++j){lo=std::min(lo,centre(items[j],k));hi=std::max(hi,centre(items[j],k));}
                    if(hi-lo>widest){widest=hi-lo;axis=k;}
                }
                return [&,axis](uint32_t a,uint32_t b){
                    const int64_t x=centre(a,axis),y=centre(b,axis);
                    return x!=y?x<y:next[a].id<next[b].id;
                };
            };
            auto inner=[&](uint32_t node,uint32_t left,uint32_t right){nodes[node].left=left;nodes[node].right=right;nodes[node].leaf=false;};
            buildMedianSplitHierarchy(std::span<uint32_t>(items),MedianPartition::Sort,open,leaf,less,inner);
        }
        entries_.clear();entries_.reserve(next.size());
        for(uint32_t i:items)entries_.push_back(next[i]);
        nodes_=std::move(nodes);
    }

    // Entries overlapping q at time t. Sorted ids.
    void queryAt(const Bounds& q,MotionTime t,std::vector<Id>& out,Stats* stats=nullptr)const{
        validateTime(t);validateQuery(q);
        traverse(out,stats,[&](const Bounds& b0,const Bounds& b1){return overlapsAt(b0,b1,q,t);});
    }
    // Entries whose swept union box (b0 U b1) overlaps q. Sorted ids.
    void queryUnion(const Bounds& q,std::vector<Id>& out,Stats* stats=nullptr)const{
        validateQuery(q);
        traverse(out,stats,[&](const Bounds& b0,const Bounds& b1){return overlapsUnion(b0,b1,q);});
    }
    // Entries that overlap q at some t in [0,1] (exact, tighter than union).
    void queryDuring(const Bounds& q,std::vector<Id>& out,Stats* stats=nullptr)const{
        validateQuery(q);
        traverse(out,stats,[&](const Bounds& b0,const Bounds& b1){return overlapsDuring(b0,b1,q);});
    }
    // Closest box hit at time t: entry distance, ties to the smaller id.
    RayHit<Id> raycastAt(const Ray<N>& ray,MotionTime t,Stats* stats=nullptr)const{
        validateTime(t);
        const PreparedRay<N> pr=prepareRay(ray);
        RayHit<Id> best;
        if(nodes_.empty())return best;
        Stats st;
        std::vector<uint32_t> stack{0};
        while(!stack.empty()){
            const Node& n=nodes_[stack.back()];stack.pop_back();
            ++st.nodeVisits;
            double tn;
            const double hi=best.hit?best.t:pr.tmax;
            if(!rayIntervalAabb(pr,outerBoundsAt(n.b0,n.b1,t),pr.tmin,hi,tn))continue;
            if(n.leaf){
                for(uint32_t j=n.first;j<n.first+n.count;++j){
                    ++st.entryTests;
                    const auto h=rayAt(entries_[j].b0,entries_[j].b1,pr,t,best.hit?best.t:pr.tmax);
                    if(h&&(!best.hit||*h<best.t||(*h==best.t&&entries_[j].id<best.id))){best.hit=true;best.t=*h;best.id=entries_[j].id;}
                }
                continue;
            }
            stack.push_back(n.right);stack.push_back(n.left);
        }
        if(stats){stats->nodeVisits+=st.nodeVisits;stats->entryTests+=st.entryTests;}
        return best;
    }
    std::size_t size()const noexcept{return entries_.size();}
    std::size_t nodeCount()const noexcept{return nodes_.size();}
    std::span<const Entry> entries()const noexcept{return entries_;}

private:
    struct Node {Bounds b0{},b1{};uint32_t first=0,count=0,left=0,right=0;bool leaf=true;};
    std::vector<Entry> entries_;
    std::vector<Node> nodes_;
    static void merge(Bounds& a,const Bounds& b){
        for(std::size_t k=0;k<N;++k){a.min[k]=std::min(a.min[k],b.min[k]);a.max[k]=std::max(a.max[k],b.max[k]);}
    }
    static void validateQuery(const Bounds& q){validateBounds(q);}
    template<class Pred>
    void traverse(std::vector<Id>& out,Stats* stats,const Pred& pred)const{
        out.clear();
        if(nodes_.empty())return;
        Stats st;
        std::vector<uint32_t> stack{0};
        while(!stack.empty()){
            const Node& n=nodes_[stack.back()];stack.pop_back();
            ++st.nodeVisits;
            if(!pred(n.b0,n.b1))continue;
            if(n.leaf){
                for(uint32_t j=n.first;j<n.first+n.count;++j){++st.entryTests;if(pred(entries_[j].b0,entries_[j].b1))out.push_back(entries_[j].id);}
                continue;
            }
            stack.push_back(n.right);stack.push_back(n.left);
        }
        std::sort(out.begin(),out.end());
        if(stats){stats->nodeVisits+=st.nodeVisits;stats->entryTests+=st.entryTests;}
    }
};

} // namespace aiverse::spatial
