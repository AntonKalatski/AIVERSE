#pragma once
#include "FloatBoxHierarchy.h"
#include <cmath>

namespace aiverse::spatial {

// BVH tree rotations (Kensler 2008; SPATIUM stage 45) for a binary
// FloatBoxHierarchy, e.g. after refits of moving geometry. At an inner node N
// with children L, R the four rotations swap L with a child of R or R with a
// child of L; the rotation that most reduces the surface area of the child
// box it rebuilds is applied (ties: lowest option). Areas come from boxes
// snapped outward to a 2^10 lattice of the root box, so every decision is an
// exact integer comparison and the GPU twin (GpuBvhRotations.h) makes the
// same choices bit for bit. A pass visits nodes bottom-up by depth; nodes of
// one depth own disjoint subtrees, so a level is one parallel GPU dispatch.
// Rotations keep every leaf, the root box and the leaf ranges; only the
// child links (and the boxes of rebuilt children) change.
struct BvhRotationStats {uint32_t passes=0,rotations=0;};
struct BvhQuantizer {
    std::array<float,3> lo{},scale{};
    explicit BvhQuantizer(const GpuBoxNode& root){
        for(int a=0;a<3;++a){
            lo[size_t(a)]=root.lo[size_t(a)];
            const float e=root.hi[size_t(a)]-root.lo[size_t(a)];
            scale[size_t(a)]=e>0?1024.0f/e:0.0f;
        }
    }
    // Snapped surface-area proxy of a box (exact uint32: extents <= 1024).
    uint32_t area(const GpuBoxNode& n)const{
        uint32_t e[3];
        for(int a=0;a<3;++a){
            const float l=std::floor((n.lo[size_t(a)]-lo[size_t(a)])*scale[size_t(a)]),h=std::ceil((n.hi[size_t(a)]-lo[size_t(a)])*scale[size_t(a)]);
            const float lc=std::clamp(l,0.0f,1024.0f),hc=std::clamp(h,0.0f,1024.0f);
            e[a]=uint32_t(hc)-uint32_t(lc);
        }
        return e[0]*e[1]+e[1]*e[2]+e[2]*e[0];
    }
};
inline GpuBoxNode unionBox(const GpuBoxNode& a,const GpuBoxNode& b){
    GpuBoxNode n;
    for(int k=0;k<3;++k){n.lo[size_t(k)]=std::min(a.lo[size_t(k)],b.lo[size_t(k)]);n.hi[size_t(k)]=std::max(a.hi[size_t(k)],b.hi[size_t(k)]);}
    return n;
}
// Depth of every node reachable from the root (others: ~0).
inline std::vector<uint32_t> bvhDepths(const std::vector<GpuBoxNode>& nodes){
    std::vector<uint32_t> depth(nodes.size(),~0u);
    if(nodes.empty())return depth;
    std::vector<uint32_t> stack{0};depth[0]=0;
    while(!stack.empty()){
        const uint32_t n=stack.back();stack.pop_back();
        if(nodes[n].info[2]==FloatBoxHierarchy::kLeaf)continue;
        for(uint32_t c:{nodes[n].info[2],nodes[n].info[3]}){depth[c]=depth[n]+1;stack.push_back(c);}
    }
    return depth;
}
// Best rotation at node n: 0 none, 1 L<->RL, 2 L<->RR, 3 R<->LL, 4 R<->LR.
inline uint32_t bvhBestRotation(const std::vector<GpuBoxNode>& nodes,uint32_t n,const BvhQuantizer& q){
    const auto& N=nodes[n];
    if(N.info[2]==FloatBoxHierarchy::kLeaf)return 0;
    const uint32_t L=N.info[2],R=N.info[3];
    uint32_t best=0,bestArea=0;
    auto consider=[&](uint32_t option,uint32_t inner,uint32_t moved,uint32_t keep){
        // inner keeps `keep`, receives `moved`; compare with its current area.
        const uint32_t now=q.area(nodes[inner]),next=q.area(unionBox(nodes[moved],nodes[keep]));
        if(next<now&&(best==0||next<bestArea)){best=option;bestArea=next;}
    };
    if(nodes[R].info[2]!=FloatBoxHierarchy::kLeaf){consider(1,R,L,nodes[R].info[3]);consider(2,R,L,nodes[R].info[2]);}
    if(nodes[L].info[2]!=FloatBoxHierarchy::kLeaf){consider(3,L,R,nodes[L].info[3]);consider(4,L,R,nodes[L].info[2]);}
    return best;
}
inline void bvhApplyRotation(std::vector<GpuBoxNode>& nodes,uint32_t n,uint32_t option){
    auto& N=nodes[n];
    const uint32_t L=N.info[2],R=N.info[3];
    switch(option){
        case 1:{const uint32_t x=nodes[R].info[2];N.info[2]=x;nodes[R].info[2]=L;break;}   // L <-> RL
        case 2:{const uint32_t x=nodes[R].info[3];N.info[2]=x;nodes[R].info[3]=L;break;}   // L <-> RR
        case 3:{const uint32_t x=nodes[L].info[2];N.info[3]=x;nodes[L].info[2]=R;break;}   // R <-> LL
        case 4:{const uint32_t x=nodes[L].info[3];N.info[3]=x;nodes[L].info[3]=R;break;}   // R <-> LR
        default:return;
    }
    const uint32_t inner=option<=2?R:L;
    auto& I=nodes[inner];
    const auto u=unionBox(nodes[I.info[2]],nodes[I.info[3]]);
    I.lo=u.lo;I.hi=u.hi;
}
inline BvhRotationStats optimizeBvhRotations(std::vector<GpuBoxNode>& nodes,uint32_t maxPasses=8){
    BvhRotationStats st;
    if(nodes.empty())return st;
    const BvhQuantizer q(nodes[0]);
    for(uint32_t pass=0;pass<maxPasses;++pass){
        const auto depth=bvhDepths(nodes);
        uint32_t maxDepth=0;for(uint32_t d:depth)if(d!=~0u)maxDepth=std::max(maxDepth,d);
        uint32_t rotated=0;
        for(uint32_t d=maxDepth+1;d-->0;)
            for(uint32_t n=0;n<nodes.size();++n)if(depth[n]==d){
                const uint32_t opt=bvhBestRotation(nodes,n,q);
                if(opt){bvhApplyRotation(nodes,n,opt);++rotated;}
            }
        ++st.passes;st.rotations+=rotated;
        if(!rotated)break;
    }
    return st;
}
// Sum of inner node surface areas over the root's (float SAH proxy).
inline double bvhSurfaceCost(const std::vector<GpuBoxNode>& nodes){
    if(nodes.empty())return 0;
    auto area=[](const GpuBoxNode& n){const double x=n.hi[0]-n.lo[0],y=n.hi[1]-n.lo[1],z=n.hi[2]-n.lo[2];return x*y+y*z+z*x;};
    double s=0;const auto depth=bvhDepths(nodes);
    for(size_t i=0;i<nodes.size();++i)if(depth[i]!=~0u&&nodes[i].info[2]!=FloatBoxHierarchy::kLeaf)s+=area(nodes[i]);
    return s/std::max(area(nodes[0]),1e-30);
}

} // namespace aiverse::spatial
