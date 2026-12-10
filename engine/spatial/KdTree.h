#pragma once
#include "MedianSplitHierarchy.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace aiverse::spatial {

// Static kd-tree over float points of dimension Dim (default 3). Built once
// with the shared median-split builder: each inner node splits its items at
// the median along the axis of largest node extent (ties: lowest axis),
// ordered by (coordinate, id) so the partition is a total order and the tree
// is identical on every platform. Ids are input indices.
//
// Distances are squared Euclidean in double (float differences are exact in
// double), the same formula as squaredDistance(), so results match a brute
// force scan bit for bit. Queries allocate nothing beyond the output vector
// (traversal stacks are fixed arrays; depth is bounded by the median split).
//   radius:    ids with distance^2 <= r^2, sorted by id
//   nearestK:  the k smallest (distance^2, id) pairs, sorted by that pair
//   nearest:   nearestK with k = 1
// build() returns false (tree left empty) for non-finite coordinates, more
// than 2^31 points or leafSize == 0.
template<std::size_t Dim=3>
class KdTree {
    static_assert(Dim>=1&&Dim<=16);
public:
    static constexpr uint32_t kNone=0xffffffffu;
    using Point=std::array<float,Dim>;
    struct Node {
        Point lo{},hi{};
        uint32_t first=0,count=0;
        uint32_t left=kNone,right=kNone;   // leaf when left == kNone
        uint32_t axis=0;
    };
    struct Neighbor {
        uint32_t id=kNone;
        double distanceSquared=0;
    };

    static double squaredDistance(const Point& a,const Point& b){
        double s=0;
        for(std::size_t k=0;k<Dim;++k){const double d=double(a[k])-double(b[k]);s+=d*d;}
        return s;
    }

    bool build(std::span<const Point> points,uint32_t leafSize=8){
        clear();
        if(!leafSize||points.size()>std::size_t(0x7fffffff))return false;
        for(const Point& p:points)for(float x:p)if(!std::isfinite(x))return false;
        points_.assign(points.begin(),points.end());
        ids_.resize(points_.size());
        for(uint32_t i=0;i<ids_.size();++i)ids_[i]=i;
        if(ids_.empty())return true;
        nodes_.reserve(2*(ids_.size()/leafSize+1));
        std::span<uint32_t> items(ids_);
        buildMedianSplitHierarchy(items,MedianPartition::NthElement,
            [&](uint32_t first,uint32_t count,uint32_t){
                Node node;node.first=first;node.count=count;
                node.lo=node.hi=points_[ids_[first]];
                for(uint32_t i=first+1;i<first+count;++i){
                    const Point& p=points_[ids_[i]];
                    for(std::size_t k=0;k<Dim;++k){node.lo[k]=std::min(node.lo[k],p[k]);node.hi[k]=std::max(node.hi[k],p[k]);}
                }
                float best=-1;
                for(std::size_t k=0;k<Dim;++k)if(node.hi[k]-node.lo[k]>best){best=node.hi[k]-node.lo[k];node.axis=uint32_t(k);}
                nodes_.push_back(node);
                return uint32_t(nodes_.size()-1);
            },
            [&](uint32_t,uint32_t,uint32_t count){return count<=leafSize;},
            [&](uint32_t node,uint32_t,uint32_t){
                const uint32_t axis=nodes_[node].axis;
                const auto* pts=points_.data();
                return [pts,axis](uint32_t a,uint32_t b){
                    const float x=pts[a][axis],y=pts[b][axis];
                    return x<y||(x==y&&a<b);
                };
            },
            [&](uint32_t node,uint32_t left,uint32_t right){nodes_[node].left=left;nodes_[node].right=right;});
        return true;
    }

    void clear(){points_.clear();ids_.clear();nodes_.clear();}
    std::size_t size()const{return points_.size();}
    bool empty()const{return points_.empty();}
    const std::vector<Node>& nodes()const{return nodes_;}
    const Point& point(uint32_t id)const{return points_[id];}
    // Leaf item order: node.first..first+count index this array of ids.
    const std::vector<uint32_t>& order()const{return ids_;}

    std::size_t radius(const Point& q,float r,std::vector<uint32_t>& out)const{
        out.clear();
        if(nodes_.empty()||!(r>=0))return 0;
        const double r2=double(r)*double(r);
        uint32_t stack[128];std::size_t top=0;stack[top++]=0;
        while(top){
            const Node& n=nodes_[stack[--top]];
            if(boxDistance(n,q)>r2)continue;
            if(n.left==kNone){
                for(uint32_t i=n.first;i<n.first+n.count;++i)
                    if(squaredDistance(points_[ids_[i]],q)<=r2)out.push_back(ids_[i]);
            }else{stack[top++]=n.right;stack[top++]=n.left;}
        }
        std::sort(out.begin(),out.end());
        return out.size();
    }

    std::size_t nearestK(const Point& q,std::size_t k,std::vector<Neighbor>& out)const{
        out.clear();
        if(nodes_.empty()||!k)return 0;
        for(float x:q)if(!std::isfinite(x))return 0;
        k=std::min(k,points_.size());
        out.reserve(k);
        const auto before=[](const Neighbor& a,const Neighbor& b){
            return a.distanceSquared<b.distanceSquared||(a.distanceSquared==b.distanceSquared&&a.id<b.id);
        };
        struct Item {uint32_t node;double d;};
        Item stack[128];std::size_t top=0;stack[top++]={0,boxDistance(nodes_[0],q)};
        while(top){
            const Item it=stack[--top];
            if(out.size()==k&&it.d>out.back().distanceSquared)continue;
            const Node& n=nodes_[it.node];
            if(n.left==kNone){
                for(uint32_t i=n.first;i<n.first+n.count;++i){
                    const Neighbor cand{ids_[i],squaredDistance(points_[ids_[i]],q)};
                    if(out.size()==k&&!before(cand,out.back()))continue;
                    if(out.size()==k)out.pop_back();
                    out.insert(std::upper_bound(out.begin(),out.end(),cand,before),cand);
                }
                continue;
            }
            const double dl=boxDistance(nodes_[n.left],q),dr=boxDistance(nodes_[n.right],q);
            // Push the farther child first so the nearer one is processed next.
            if(dl<=dr){stack[top++]={n.right,dr};stack[top++]={n.left,dl};}
            else{stack[top++]={n.left,dl};stack[top++]={n.right,dr};}
        }
        return out.size();
    }

    bool nearest(const Point& q,Neighbor& out)const{
        out=Neighbor{};
        if(nodes_.empty())return false;
        for(float x:q)if(!std::isfinite(x))return false;
        struct Item {uint32_t node;double d;};
        Item stack[128];std::size_t top=0;stack[top++]={0,boxDistance(nodes_[0],q)};
        bool found=false;
        while(top){
            const Item it=stack[--top];
            if(found&&it.d>out.distanceSquared)continue;
            const Node& n=nodes_[it.node];
            if(n.left==kNone){
                for(uint32_t i=n.first;i<n.first+n.count;++i){
                    const double d=squaredDistance(points_[ids_[i]],q);
                    if(!found||d<out.distanceSquared||(d==out.distanceSquared&&ids_[i]<out.id)){out={ids_[i],d};found=true;}
                }
                continue;
            }
            const double dl=boxDistance(nodes_[n.left],q),dr=boxDistance(nodes_[n.right],q);
            if(dl<=dr){stack[top++]={n.right,dr};stack[top++]={n.left,dl};}
            else{stack[top++]={n.left,dl};stack[top++]={n.right,dr};}
        }
        return found;
    }

private:
    static double boxDistance(const Node& n,const Point& q){
        double s=0;
        for(std::size_t k=0;k<Dim;++k){
            const float c=std::clamp(q[k],n.lo[k],n.hi[k]);
            const double d=double(q[k])-double(c);s+=d*d;
        }
        return s;
    }

    std::vector<Point> points_;
    std::vector<uint32_t> ids_;
    std::vector<Node> nodes_;
};

} // namespace aiverse::spatial
