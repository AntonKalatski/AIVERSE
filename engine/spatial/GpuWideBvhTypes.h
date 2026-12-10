#pragma once
#include "GpuGridTypes.h"

namespace aiverse::spatial {

inline constexpr uint32_t kWideRootLeafBudget=64;
inline constexpr uint32_t kWideRootNodeBudget=127;
struct alignas(16) GpuWideNode {
    GpuBounds bounds{};
    // Leaf: first entry, entry count, escape node, bypass coarse test.
    // Internal: first=0, count=0, first child at node+1, escape, bypass.
    // Root directory prefix: first=root, count=0, escape=end, bypass=0.
    std::array<uint32_t,4> info{};
};
struct alignas(16) GpuWideParams {
    GpuQueryParams query{};
    std::array<uint32_t,4> tree{}; // total nodes (incl directory), roots, width, reserved
};
static_assert(sizeof(GpuWideNode)==48 && offsetof(GpuWideNode,info)==32);
static_assert(sizeof(GpuWideParams)==160 && offsetof(GpuWideParams,tree)==144);

struct GpuWidePacket {
    std::vector<GpuGridEntry> entries;
    std::vector<GpuWideNode> nodes;
    uint32_t roots=0,width=8;
};

// Build a forest of true 4/8-way trees from the existing sparse-grid
// spatial order. Each root covers <=64 leaf blocks; no global traversal
// bottleneck and no per-thread stack. Entries keep original input indices.
// Uncompressed float bounds for this stage; quantization is separate.
inline GpuWidePacket buildGpuWideBvh(std::span<const GpuBounds> input,
                                    uint32_t width=8,GpuGridConfig config={}) {
    if(width!=4&&width!=8)throw std::invalid_argument("invalid wide BVH fanout");
    auto grid=buildGpuGrid(input,config);
    GpuWidePacket out;
    out.entries=std::move(grid.entries);
    out.width=width;
    out.roots=uint32_t((grid.blocks.size()+kWideRootLeafBudget-1)/kWideRootLeafBudget);
    out.nodes.resize(out.roots);
    auto build=[&](auto&& self,size_t begin,size_t end)->uint32_t {
        const uint32_t index=uint32_t(out.nodes.size());
        out.nodes.emplace_back();
        GpuWideNode node{};
        bool haveBounds=false;
        for(size_t i=begin;i<end;++i){
            const auto& b=grid.blocks[i];
            if(b.info[2]){node.info[3]=1;continue;}
            if(!haveBounds){node.bounds=b.bounds;haveBounds=true;}
            else for(size_t a=0;a<3;++a){
                node.bounds.lo[a]=std::min(node.bounds.lo[a],b.bounds.lo[a]);
                node.bounds.hi[a]=std::max(node.bounds.hi[a],b.bounds.hi[a]);
            }
        }
        if(end-begin==1){
            node.info[0]=grid.blocks[begin].info[0];
            node.info[1]=grid.blocks[begin].info[1];
        } else {
            const size_t count=end-begin,groups=std::min<size_t>(width,count);
            size_t first=begin;
            for(size_t i=0;i<groups;++i){
                const size_t last=first+count/groups+(i<count%groups?1:0);
                self(self,first,last);
                first=last;
            }
        }
        node.info[2]=uint32_t(out.nodes.size());
        out.nodes[index]=node;
        return index;
    };
    for(uint32_t r=0;r<out.roots;++r){
        const size_t begin=size_t(r)*kWideRootLeafBudget;
        const size_t end=std::min(grid.blocks.size(),begin+kWideRootLeafBudget);
        const uint32_t root=build(build,begin,end);
        out.nodes[r].info={root,0,uint32_t(out.nodes.size()),0};
    }
    return out;
}

inline bool wideNodeVisible(const GpuWideNode& n,const GpuQueryParams& p) {
    return gridBlockVisible({n.bounds,{0,0,n.info[3],0}},p);
}

} // namespace aiverse::spatial
