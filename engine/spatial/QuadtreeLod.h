#pragma once
#include "engine/spatial/SpaceFillingCurve.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <span>
#include <unordered_map>
#include <vector>

namespace aiverse::spatial {

// Quadtree LOD selection (SPATIUM stage 44). Two layers:
//
// 1. refineQuadtreeDepthFirst: the owner-driven depth-first refinement walk
//    (CDLOD-style terrain chunk trees, MACRO grain regions). The owner keeps
//    its node type and decides per node; SPATIUM owns the LIFO walk, the
//    child push order and the counters. Output order is the visit order.
// 2. selectQuadtreeLod: a complete budgeted selector over implicit node ids
//    (level + global x,y) with a bounds/error/visibility callback, best-first
//    deterministic priority, a per-frame leaf budget, the restricted quadtree
//    constraint (edge neighbours differ by at most one level), an optional
//    morph factor and output sorted by (root, Morton key).
//
// Child order everywhere: k=0..3 -> (x+(k&1), y+(k>>1)), i.e. (0,0),(1,0),
// (0,1),(1,1) in the parent's cell units.

enum class QuadRefine : uint8_t { Cull, Select, Split };

struct QuadRefineStats {
    uint64_t visited=0, culled=0, selected=0, split=0;
};

// Owner-driven LIFO refinement. Roots are pushed in span order, so the LAST
// root is visited first. visit(const Node& n, std::size_t pending,
// std::array<Node,4>& children) -> QuadRefine, where pending is the number
// of nodes still queued (excluding n). On Split the visitor fills children;
// they are pushed in array order, so children[3] is visited next. Cull and
// Select only update the counters; the visitor emits what it selects.
// Termination and work bounds are the visitor's: it must stop splitting
// (finite tree depth, or its own budget using pending).
template<class Node,class Visit>
QuadRefineStats refineQuadtreeDepthFirst(std::span<const Node> roots,Visit&& visit,
                                         std::vector<Node>& stack){
    QuadRefineStats stats;
    stack.clear();
    for(const Node& r:roots)stack.push_back(r);
    std::array<Node,4> children{};
    while(!stack.empty()){
        const Node n=stack.back();
        stack.pop_back();
        ++stats.visited;
        switch(visit(static_cast<const Node&>(n),stack.size(),children)){
            case QuadRefine::Cull:++stats.culled;break;
            case QuadRefine::Select:++stats.selected;break;
            case QuadRefine::Split:
                ++stats.split;
                for(const Node& c:children)stack.push_back(c);
                break;
        }
    }
    return stats;
}
template<class Node,class Visit>
QuadRefineStats refineQuadtreeDepthFirst(std::span<const Node> roots,Visit&& visit){
    std::vector<Node> stack;
    return refineQuadtreeDepthFirst(roots,visit,stack);
}

// ---------------------------------------------------------------------------
// Implicit node ids. Coordinates are global: at level L the domain of
// rootsX x rootsY roots is (rootsX<<L) x (rootsY<<L) cells.
struct QuadNodeId {
    uint32_t level=0, x=0, y=0;
    constexpr bool operator==(const QuadNodeId&) const=default;
};
constexpr QuadNodeId quadChild(QuadNodeId n,unsigned k){
    return {n.level+1,2*n.x+(k&1u),2*n.y+(k>>1)};
}
constexpr QuadNodeId quadParent(QuadNodeId n){
    return {n.level-1,n.x>>1,n.y>>1};
}
constexpr uint64_t quadPackedId(QuadNodeId n){
    return uint64_t(n.level)<<58|uint64_t(n.x)<<29|uint64_t(n.y);
}

struct QuadLodConfig {
    uint32_t rootsX=1, rootsY=1;
    uint32_t maxLevel=8;         // <= 24
    uint32_t maxLeaves=4096;     // all tree leaves, visible or culled
    uint32_t maxVisits=1u<<20;   // bounds/error/visibility evaluations
    float threshold=1.f;         // split when error > threshold
    bool restricted=true;        // edge neighbours differ by <= 1 level
    float morphWidth=0.f;        // 0: no morph (factor 0)
};
struct QuadLodLeaf {
    QuadNodeId node;
    uint32_t root=0;
    float error=0;
    // 1 = looks like the parent, 0 = own level. Parent error at or below
    // threshold (a balancing split) gives 1; threshold*(1+morphWidth) or
    // more gives 0. Always 0 at level 0 or when morphWidth is 0.
    float morph=0;
};
struct QuadLodResult {
    std::vector<QuadLodLeaf> leaves;   // visible, sorted (root, Morton)
    std::vector<QuadLodLeaf> culled;   // invisible leaves, same order
    uint32_t visits=0, splits=0, forcedSplits=0;
    bool budgetLimited=false, visitLimited=false;
};

inline bool validQuadLodConfig(const QuadLodConfig& c){
    if(!c.rootsX||!c.rootsY||c.maxLevel>24||!std::isfinite(c.threshold)||!(c.threshold>0)||
       !std::isfinite(c.morphWidth)||c.morphWidth<0)return false;
    const uint64_t roots=uint64_t(c.rootsX)*c.rootsY;
    return (uint64_t(c.rootsX)<<c.maxLevel)<=(1ull<<29)&&
           (uint64_t(c.rootsY)<<c.maxLevel)<=(1ull<<29)&&
           roots<=c.maxLeaves&&roots<=c.maxVisits;
}
inline uint32_t quadRootOf(const QuadLodConfig& c,QuadNodeId n){
    return (n.x>>n.level)+(n.y>>n.level)*c.rootsX;
}
inline uint64_t quadLeafMortonKey(const QuadLodConfig& c,QuadNodeId n){
    const uint32_t mask=(1u<<n.level)-1u,shift=c.maxLevel-n.level;
    return mortonKey<2>({(n.x&mask)<<shift,(n.y&mask)<<shift},c.maxLevel);
}

// Ops:
//   B    bounds(QuadNodeId)                 any bounds type, evaluated once per node
//   float error(QuadNodeId,const B&)        refinement metric (NaN: never split by error)
//   bool visible(QuadNodeId,const B&)       false: culled, only split to keep balance
// Splits run best-first: higher error, then coarser level, then (y,x).
// A split that needs balancing splits commits them together or not at all:
// if the whole closure would exceed maxLeaves or maxVisits it is undone.
template<class Ops>
bool selectQuadtreeLod(const QuadLodConfig& cfg,Ops& ops,QuadLodResult& out){
    if(!validQuadLodConfig(cfg))return false;
    using B=decltype(ops.bounds(QuadNodeId{}));
    struct Info { float error=0, parentError=0; bool visible=false; };
    struct Candidate {
        float error; QuadNodeId n;
        bool operator<(const Candidate& o) const { // max-heap: "less" pops last
            if(error!=o.error)return error<o.error;
            if(n.level!=o.n.level)return n.level>o.n.level;
            if(n.y!=o.n.y)return n.y>o.n.y;
            return n.x>o.n.x;
        }
    };
    QuadLodResult res;
    std::unordered_map<uint64_t,Info> leaves;
    std::priority_queue<Candidate> queue;
    const auto evaluate=[&](QuadNodeId n,float parentError){
        const B b=ops.bounds(n);
        Info info;
        info.error=float(ops.error(static_cast<const QuadNodeId&>(n),b));
        info.visible=bool(ops.visible(static_cast<const QuadNodeId&>(n),b));
        info.parentError=parentError;
        ++res.visits;
        leaves[quadPackedId(n)]=info;
        if(info.visible&&n.level<cfg.maxLevel&&info.error>cfg.threshold)queue.push({info.error,n});
    };
    for(uint32_t y=0;y<cfg.rootsY;++y)for(uint32_t x=0;x<cfg.rootsX;++x)evaluate({0,x,y},0.f);
    // Leaf containing global cell (x,y) at level L, found at level <= L.
    const auto covering=[&](uint32_t L,uint32_t x,uint32_t y,QuadNodeId& found){
        for(uint32_t l=L+1;l-->0;){
            const QuadNodeId a{l,x>>(L-l),y>>(L-l)};
            if(leaves.count(quadPackedId(a))){found=a;return true;}
        }
        return false;
    };
    struct Undo { QuadNodeId n; Info info; };
    std::vector<Undo> log;
    bool over=false;
    const auto split=[&](auto&& self,QuadNodeId n)->void{
        if(over)return;
        if(cfg.restricted&&n.level>0){
            const uint32_t L=n.level,w=cfg.rootsX<<L,h=cfg.rootsY<<L;
            const int dx[4]={-1,1,0,0},dy[4]={0,0,-1,1};
            for(int d=0;d<4&&!over;++d){
                const int64_t nx=int64_t(n.x)+dx[d],ny=int64_t(n.y)+dy[d];
                if(nx<0||ny<0||nx>=int64_t(w)||ny>=int64_t(h))continue;
                QuadNodeId m;
                while(!over&&covering(L,uint32_t(nx),uint32_t(ny),m)&&m.level<L)self(self,m);
            }
        }
        if(over)return;
        if(leaves.size()+3>cfg.maxLeaves){over=true;res.budgetLimited=true;return;}
        if(uint64_t(res.visits)+4>cfg.maxVisits){over=true;res.visitLimited=true;return;}
        const auto it=leaves.find(quadPackedId(n));
        const Info info=it->second;
        leaves.erase(it);
        log.push_back({n,info});
        for(unsigned k=0;k<4;++k)evaluate(quadChild(n,k),info.error);
    };
    while(!queue.empty()){
        const Candidate c=queue.top();queue.pop();
        if(!leaves.count(quadPackedId(c.n)))continue; // already split (balancing)
        log.clear();over=false;
        split(split,c.n);
        if(over){
            // Undo the closure in reverse: drop children, restore the parent.
            // Their candidates become stale (parent missing -> child lookup fails).
            for(auto u=log.rbegin();u!=log.rend();++u){
                for(unsigned k=0;k<4;++k)leaves.erase(quadPackedId(quadChild(u->n,k)));
                leaves[quadPackedId(u->n)]=u->info;
            }
            if(uint64_t(res.visits)+4>cfg.maxVisits)break;
            continue;
        }
        for(const auto& u:log){++res.splits;if(!(u.n==c.n))++res.forcedSplits;}
    }
    // Stale queue entries (children of undone closures, nodes split while
    // balancing) fail the leaf lookup above and are skipped.
    std::vector<std::pair<std::pair<uint32_t,uint64_t>,QuadLodLeaf>> all;
    all.reserve(leaves.size());
    for(const auto& [key,info]:leaves){
        const QuadNodeId n{uint32_t(key>>58),uint32_t(key>>29)&((1u<<29)-1u),uint32_t(key)&((1u<<29)-1u)};
        QuadLodLeaf leaf{n,quadRootOf(cfg,n),info.error,0.f};
        if(n.level>0&&cfg.morphWidth>0){
            const float t=(cfg.threshold*(1.f+cfg.morphWidth)-info.parentError)/(cfg.threshold*cfg.morphWidth);
            leaf.morph=!(info.parentError>cfg.threshold)?1.f:std::clamp(t,0.f,1.f);
        }
        all.push_back({{leaf.root,quadLeafMortonKey(cfg,n)},leaf});
    }
    std::sort(all.begin(),all.end(),[](const auto& a,const auto& b){return a.first<b.first;});
    for(const auto& [key,leaf]:all){
        (void)key;
        (leaves.at(quadPackedId(leaf.node)).visible?res.leaves:res.culled).push_back(leaf);
    }
    out=std::move(res);
    return true;
}

} // namespace aiverse::spatial
