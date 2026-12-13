#pragma once
#include "GpuLooseOctree.h"
#include "RTree.h"
#include <unordered_map>

namespace aiverse::spatial {

// GPU twin of RTree::query (SPATIUM stage 47). packGpuRTree flattens the tree
// in preorder into the box-tree packet of GpuLooseOctree.h: a node's box is the
// exact union of its children, leaves list their entries, inner nodes their
// children. The shared kernel (one thread per query box, exact int32 overlap
// tests, ascending ids) returns rows equal to RTree::query bit for bit.
// Ids must fit in uint32. 2D trees use z = 0.
template<std::size_t N,class Id,std::size_t M>
bool packGpuRTree(const RTree<N,Id,M>& tree,GpuLoosePacket& out){
    static_assert(N==2||N==3,"GPU R-tree packing supports 2D and 3D trees");
    out={};
    bool ok=true;
    std::unordered_map<uint32_t,uint32_t> slot;
    std::vector<std::vector<uint32_t>> kids;
    auto box=[](const auto& b,std::array<int32_t,4>& lo,std::array<int32_t,4>& hi){
        for(std::size_t a=0;a<N;++a){lo[a]=int32_t(b.min[a]);hi[a]=int32_t(b.max[a]);}
    };
    tree.visitNodes([&](uint32_t index,const auto& b,bool leaf,const std::vector<uint32_t>& children){
        slot[index]=uint32_t(out.nodes.size());
        GpuLooseNode n;box(b,n.lo,n.hi);
        if(leaf){
            n.info={uint32_t(out.entries.size()),uint32_t(children.size()),0,0};
            for(uint32_t e:children){
                const auto& en=tree.entry(e);
                if constexpr(sizeof(Id)>4){if(uint64_t(en.id)>0xffffffffull)ok=false;}
                GpuLooseEntry g;box(en.box,g.lo,g.hi);g.info={uint32_t(en.id),0,0,0};
                out.entries.push_back(g);
            }
            kids.emplace_back();
        }else{
            n.info={0,0,0,uint32_t(children.size())};
            kids.push_back(children);
        }
        out.nodes.push_back(n);
    });
    for(std::size_t i=0;i<out.nodes.size();++i){
        out.nodes[i].info[2]=uint32_t(out.children.size());
        for(uint32_t c:kids[i])out.children.push_back(slot.at(c));
    }
    return ok;
}

// Same kernel and buffer layout as GpuLooseOctree (queries: int4 lo, int4 hi;
// rows: [count, ids ascending...] with maxResults ids per row).
class GpuRTreeQuery {
    GpuLooseOctree kernel_;
public:
    static bool supported(const gfx::Device& d){return GpuLooseOctree::supported(d);}
    bool initialize(gfx::Device& d){return kernel_.initialize(d);}
    bool query(gfx::Device& d,gfx::BufferHandle nodes,gfx::BufferHandle children,gfx::BufferHandle entries,gfx::BufferHandle queries,
               gfx::BufferHandle rows,const GpuLooseParams& p){
        return kernel_.query(d,nodes,children,entries,queries,rows,p);
    }
    void shutdown(gfx::Device& d){kernel_.shutdown(d);}
};

} // namespace aiverse::spatial
