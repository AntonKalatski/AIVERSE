#pragma once
#include "MedianSplitHierarchy.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace aiverse::spatial {

// Float box hierarchy for SPATIUM stage 45 distance queries (mesh SDF, SDF
// primitive BVH): object-median splits (buildMedianSplitHierarchy, stable
// sort by box centre on the widest axis, ties by index) into one node array
// whose layout is also the GPU layout (GpuBoxNode): preorder, leaves own the
// range [first, first+count) of `order`.
struct alignas(16) GpuBoxNode {
    std::array<float,4> lo{},hi{};
    std::array<uint32_t,4> info{}; // first, count, left, right (left = ~0: leaf)
};
static_assert(sizeof(GpuBoxNode)==48);
struct FloatBoxHierarchy {
    std::vector<GpuBoxNode> nodes;
    std::vector<uint32_t> order;
    static constexpr uint32_t kLeaf=0xffffffffu;
    void build(std::span<const std::array<float,6>> boxes,uint32_t leafSize=4){   // lo xyz, hi xyz
        nodes.clear();order.resize(boxes.size());
        for(uint32_t i=0;i<order.size();++i)order[i]=i;
        if(boxes.empty())return;
        std::span<uint32_t> items(order);
        buildMedianSplitHierarchy(items,MedianPartition::StableSort,
            [&](uint32_t first,uint32_t count,uint32_t){
                GpuBoxNode n;n.info={first,count,kLeaf,kLeaf};
                for(int a=0;a<3;++a){n.lo[size_t(a)]=boxes[order[first]][size_t(a)];n.hi[size_t(a)]=boxes[order[first]][size_t(a)+3];}
                for(uint32_t i=first+1;i<first+count;++i)for(int a=0;a<3;++a){
                    n.lo[size_t(a)]=std::min(n.lo[size_t(a)],boxes[order[i]][size_t(a)]);n.hi[size_t(a)]=std::max(n.hi[size_t(a)],boxes[order[i]][size_t(a)+3]);
                }
                nodes.push_back(n);return uint32_t(nodes.size()-1);
            },
            [&](uint32_t,uint32_t,uint32_t count){return count<=leafSize;},
            [&](uint32_t node,uint32_t,uint32_t){
                const auto& n=nodes[node];
                int axis=0;float best=-1;
                for(int a=0;a<3;++a)if(n.hi[size_t(a)]-n.lo[size_t(a)]>best){best=n.hi[size_t(a)]-n.lo[size_t(a)];axis=a;}
                const auto* b=boxes.data();
                return [b,axis](uint32_t x,uint32_t y){
                    const float cx=b[x][size_t(axis)]+b[x][size_t(axis)+3],cy=b[y][size_t(axis)]+b[y][size_t(axis)+3];
                    return cx<cy||(cx==cy&&x<y);
                };
            },
            [&](uint32_t node,uint32_t left,uint32_t right){nodes[node].info[2]=left;nodes[node].info[3]=right;});
    }
};
// Squared distance from p to a node box (0 inside), float like the GPU.
inline float boxNodeDistance2(const GpuBoxNode& n,const std::array<float,3>& p){
    float s=0;
    for(int a=0;a<3;++a){const float c=std::clamp(p[size_t(a)],n.lo[size_t(a)],n.hi[size_t(a)]),d=p[size_t(a)]-c;s+=d*d;}
    return s;
}

} // namespace aiverse::spatial
