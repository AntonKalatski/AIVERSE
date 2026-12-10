#pragma once
#include "GpuMortonBvhTypes.h"
#include <cfloat>

namespace aiverse::spatial {

// SPATIUM stage 44: GPU PLOC (Meister & Bittner 2018) binary BVH build.
// This header is the GPU-free CPU reference. It performs the same passes as
// GpuPlocBuilder (GpuPlocBuild.h) with the same float operations, so the GPU
// node array, flattened forest and entries are value-identical to it.
//
// Cross-backend determinism rules (why the cost is an integer):
//  * Only IEEE add/sub/mul of two operands are used on floats (correctly
//    rounded on Vulkan, GLES 3.1 highp and Metal); no division, no a*b+c
//    expression that a compiler could contract into an FMA.
//  * Every float result is explicitly flushed to zero when subnormal
//    (plocFtz), so FTZ and non-FTZ devices produce the same values.
//  * The PLOC merge cost is the integer surface-area proxy of the union of
//    15-bit domain-quantized boxes (floor low / ceil high), like Bvh.h's
//    integer areaProxy. Same radius (kPlocRadius=8 as Bvh.h). Equal costs
//    are broken by plocPairTie (distance, even start, smaller index), see
//    there. Exact float bounds are carried for the tree.
inline constexpr uint32_t kPlocRadius=8;
inline constexpr uint32_t kPlocLeafEntries=8;      // wide-forest leaf collapse
inline constexpr uint32_t kPlocRootNodes=127;      // == kWideRootNodeBudget
inline constexpr uint32_t kPlocCostMax=32767;      // 15-bit quantized cost frame
inline constexpr uint32_t kPlocMaxEntries=kMaxGpuDispatchThreads/2; // 2n-1 threads fit
inline constexpr uint32_t kPlocNone=0xffffffffu;
inline constexpr uint32_t kPlocFlagInvalid=1u,kPlocFlagLeaf=2u;
inline constexpr float kPlocEmpty=1e30f;           // empty content sentinel
static_assert(kPlocRootNodes==kWideRootNodeBudget);
static_assert(2ull*kPlocMaxEntries-1ull<=kMaxGpuDispatchThreads);

// 80-byte node, identical in the CPU reference and the GPU node buffer.
// Node ids: leaves 0..n-1 in Morton order, internal n..2n-2 in creation
// order (children always have smaller ids); root is 2n-2 (0 when n==1).
struct alignas(16) GpuPlocNode {
    // Leaf: raw source bounds (may be invalid). Internal: union of the valid
    // leaf bounds below (lo=+1e30, hi=-1e30 when there are none).
    GpuBounds bounds{};
    // left (leaf: original input index), right (leaf: ~0), parent (~0 at
    // the root), flags (bit0 subtree has an invalid leaf, bit1 leaf).
    std::array<uint32_t,4> link{};
    // Packed quantized cost box per axis (lo | hi<<16) and entry count E.
    std::array<uint32_t,4> cost{};
    // S: wide-forest node count of the subtree (1 when E<=8);
    // T: emitted forest nodes in the subtree; R: forest roots in it.
    std::array<uint32_t,4> size{};
};
static_assert(sizeof(GpuPlocNode)==80&&offsetof(GpuPlocNode,link)==32&&
              offsetof(GpuPlocNode,cost)==48&&offsetof(GpuPlocNode,size)==64);

// Host-computed frame; the GPU receives these exact floats as uniforms.
struct GpuPlocFrame {
    std::array<float,4> lo{},keyScale{},costScale{};
};
inline float plocFtz(float x){return std::fabs(x)<FLT_MIN?0.f:x;}
inline GpuPlocFrame plocFrame(const GpuBounds& domain){
    if(!validGpuBounds(domain))throw std::invalid_argument("invalid PLOC domain");
    GpuPlocFrame f{};
    float widest=1e-12f;
    for(size_t a=0;a<3;++a){
        const float extent=std::max(plocFtz(domain.hi[a])-plocFtz(domain.lo[a]),1e-12f);
        f.lo[a]=plocFtz(domain.lo[a]);
        f.keyScale[a]=1023.f/extent;   // per-axis Morton normalisation
        widest=std::max(widest,extent);
    }
    // Isotropic cost frame: one scale for all axes keeps the area proxy
    // proportional to true surface area on non-cubic domains.
    for(size_t a=0;a<3;++a)f.costScale[a]=float(kPlocCostMax)/widest;
    return f;
}
inline float plocFrameCoord(float v,const GpuPlocFrame& f,size_t a,float scale){
    return plocFtz(plocFtz(plocFtz(v)-f.lo[a])*scale);
}
inline MortonKey plocMortonKey(const GpuBounds& b,const GpuPlocFrame& f,uint32_t index){
    if(!validGpuBounds(b))return {UINT32_MAX,index};
    uint32_t q[3]{};
    for(size_t a=0;a<3;++a){
        const float c=plocFtz(plocFtz(plocFtz(b.lo[a])+plocFtz(b.hi[a]))*0.5f);
        q[a]=uint32_t(std::clamp(plocFrameCoord(c,f,a,f.keyScale[a]),0.f,1023.f));
    }
    return {spreadMortonBits(q[0])|(spreadMortonBits(q[1])<<1u)|(spreadMortonBits(q[2])<<2u),index};
}
inline uint32_t plocPackedCost(const GpuBounds& b,const GpuPlocFrame& f,size_t a){
    const float m=float(kPlocCostMax);
    const auto lo=uint32_t(std::clamp(std::floor(plocFrameCoord(b.lo[a],f,a,f.costScale[a])),0.f,m));
    const auto hi=uint32_t(std::clamp(std::ceil(plocFrameCoord(b.hi[a],f,a,f.costScale[a])),0.f,m));
    return lo|(hi<<16);
}
inline constexpr uint32_t kPlocFullCost=kPlocCostMax<<16;
// Integer half surface area of the union of two packed cost boxes. Extents
// are <=32767, so the sum of the three products stays below 2^32.
inline uint32_t plocPairCost(const std::array<uint32_t,4>& a,const std::array<uint32_t,4>& b){
    uint32_t e[3];
    for(size_t k=0;k<3;++k)
        e[k]=std::max(a[k]>>16,b[k]>>16)-std::min(a[k]&65535u,b[k]&65535u);
    return e[0]*e[1]+e[1]*e[2]+e[2]*e[0];
}
// Tie-break key of the unordered pair {i,j} at equal cost: nearer
// positions first, then pairs starting at an even position, then the
// smaller index. Every pair has a distinct key, so the globally minimal
// (cost, key) pair is mutual (progress), and runs of equal boxes (duplicate
// instances, invalid rows) pair up (0,1),(2,3).. and halve per iteration
// instead of merging one pair per iteration as a plain smallest-index
// tie-break would. Fits: distance<=8 (4 bits), parity, index < 2^21.
inline uint32_t plocPairTie(uint32_t i,uint32_t j){
    const uint32_t lo=std::min(i,j),d=std::max(i,j)-lo;
    return (d<<22)|((lo&1u)<<21)|lo;
}
static_assert(kPlocMaxEntries<=(1u<<21));
inline GpuPlocNode plocLeaf(const GpuBounds& b,const GpuPlocFrame& f,uint32_t original){
    GpuPlocNode n{};
    const bool ok=validGpuBounds(b);
    n.bounds=b;
    n.link={original,kPlocNone,kPlocNone,ok?kPlocFlagLeaf:kPlocFlagLeaf|kPlocFlagInvalid};
    n.cost=ok?std::array<uint32_t,4>{plocPackedCost(b,f,0),plocPackedCost(b,f,1),plocPackedCost(b,f,2),1u}
             :std::array<uint32_t,4>{kPlocFullCost,kPlocFullCost,kPlocFullCost,1u};
    n.size={1,1,1,0};
    return n;
}
// GLSL min(x,y) is y<x?y:x and max(x,y) is x<y?y:x; std::min/max match.
inline float plocContentLo(const GpuPlocNode& n,size_t a){
    return (n.link[3]&(kPlocFlagLeaf|kPlocFlagInvalid))==(kPlocFlagLeaf|kPlocFlagInvalid)?kPlocEmpty:n.bounds.lo[a];
}
inline float plocContentHi(const GpuPlocNode& n,size_t a){
    return (n.link[3]&(kPlocFlagLeaf|kPlocFlagInvalid))==(kPlocFlagLeaf|kPlocFlagInvalid)?-kPlocEmpty:n.bounds.hi[a];
}
inline GpuBounds plocUnion(const GpuPlocNode& a,const GpuPlocNode& b){
    GpuBounds u{};
    for(size_t k=0;k<3;++k){
        u.lo[k]=std::min(plocContentLo(a,k),plocContentLo(b,k));
        u.hi[k]=std::max(plocContentHi(a,k),plocContentHi(b,k));
    }
    return u;
}
inline GpuPlocNode plocParent(const GpuPlocNode& a,const GpuPlocNode& b,uint32_t ia,uint32_t ib){
    GpuPlocNode n{};
    n.bounds=plocUnion(a,b);
    n.link={ia,ib,kPlocNone,(a.link[3]|b.link[3])&kPlocFlagInvalid};
    for(size_t k=0;k<3;++k)
        n.cost[k]=std::min(a.cost[k]&65535u,b.cost[k]&65535u)|(std::max(a.cost[k]>>16,b.cost[k]>>16)<<16);
    n.cost[3]=a.cost[3]+b.cost[3];
    const uint32_t s=n.cost[3]<=kPlocLeafEntries?1u:1u+a.size[0]+b.size[0];
    n.size={s,s<=kPlocRootNodes?s:a.size[1]+b.size[1],s<=kPlocRootNodes?1u:a.size[2]+b.size[2],0};
    return n;
}

struct GpuPlocTree {
    std::vector<GpuPlocNode> nodes;           // 2n-1
    std::vector<std::array<uint32_t,2>> ranges; // node ids created per iteration, then the finish pass
    uint32_t entries=0,root=0,iterations=0;   // iterations: PLOC iterations that merged (m>1)
    uint32_t finishClusters=0;                // clusters left for the sequential finish (0/1: none)
};
inline uint32_t plocRoot(uint32_t n){return n<=1?0u:2u*n-2u;}
// Encoded iteration count: enough for typical inputs; any clusters left are
// merged pairwise by the sequential finish pass, so the build always ends
// with one root.
inline uint32_t plocDefaultIterations(uint32_t n){
    uint32_t bits=0;while(bits<32&&(1ull<<bits)<n)++bits;
    return 2*bits+12;
}

// CPU reference of GpuPlocBuilder::build (bit-identical node array).
inline GpuPlocTree buildPlocCpu(std::span<const GpuBounds> rows,const GpuBounds& domain,uint32_t iterations=0){
    if(rows.empty()||rows.size()>kPlocMaxEntries)throw std::invalid_argument("invalid PLOC input size");
    const auto f=plocFrame(domain);
    const uint32_t n=uint32_t(rows.size());
    if(!iterations)iterations=plocDefaultIterations(n);
    std::vector<MortonKey> keys(n);
    for(uint32_t i=0;i<n;++i)keys[i]=plocMortonKey(rows[i],f,i);
    std::sort(keys.begin(),keys.end(),mortonLess); // == stable radix sort of (key, ordinal)
    GpuPlocTree t;
    t.entries=n;t.root=plocRoot(n);
    t.nodes.resize(2*size_t(n)-1);
    std::vector<uint32_t> clusters(n),next(n),nearest(n),scan(n);
    for(uint32_t i=0;i<n;++i){t.nodes[i]=plocLeaf(rows[keys[i].index],f,keys[i].index);clusters[i]=i;}
    uint32_t m=n,base=n;
    auto make=[&](uint32_t id,uint32_t a,uint32_t b){
        t.nodes[id]=plocParent(t.nodes[a],t.nodes[b],a,b);
        t.nodes[a].link[2]=id;t.nodes[b].link[2]=id;
    };
    for(uint32_t k=0;k<iterations;++k){
        if(m<=1){t.ranges.push_back({base,base});continue;}
        ++t.iterations;
        for(uint32_t i=0;i<m;++i){
            const uint32_t lo=i>kPlocRadius?i-kPlocRadius:0,hi=std::min(m-1,i+kPlocRadius);
            uint32_t best=UINT32_MAX,bestTie=UINT32_MAX,pick=i;
            for(uint32_t j=lo;j<=hi;++j){
                if(j==i)continue;
                const uint32_t c=plocPairCost(t.nodes[clusters[i]].cost,t.nodes[clusters[j]].cost);
                const uint32_t tie=plocPairTie(i,j);
                if(c<best||(c==best&&tie<bestTie)){best=c;bestTie=tie;pick=j;}
            }
            nearest[i]=pick;
        }
        uint32_t keep=0;
        for(uint32_t i=0;i<m;++i){
            const uint32_t j=nearest[i];
            const bool mutual=j!=i&&nearest[j]==i;
            scan[i]=keep;keep+=(mutual&&i>j)?0u:1u;
        }
        for(uint32_t i=0;i<m;++i){
            const uint32_t j=nearest[i];
            const bool mutual=j!=i&&nearest[j]==i;
            if(mutual&&i>j)continue;
            if(!mutual){next[scan[i]]=clusters[i];continue;}
            const uint32_t id=base+(j-scan[j]);
            make(id,clusters[i],clusters[j]);
            next[scan[i]]=id;
        }
        t.ranges.push_back({base,base+(m-keep)});
        base+=m-keep;m=keep;
        clusters.swap(next);
    }
    t.finishClusters=m;
    const uint32_t start=base;
    while(m>1){
        uint32_t k=0;
        for(;k+1<m;k+=2){make(base,clusters[k],clusters[k+1]);clusters[k/2]=base++;}
        if(m&1)clusters[m/2]=clusters[m-1];
        m=(m+1)/2;
    }
    t.ranges.push_back({start,base});
    if(base!=2*n-1||clusters[0]!=t.root)throw std::logic_error("PLOC topology mismatch");
    return t;
}

// CPU reference of GpuPlocBuilder::refit: same topology, new source rows
// (by original index). Children have smaller ids, so increasing id order
// is a valid bottom-up order; per-node results do not depend on order.
inline void refitPlocCpu(GpuPlocTree& t,std::span<const GpuBounds> rows){
    if(rows.size()!=t.entries||t.nodes.size()!=2*size_t(t.entries)-1)
        throw std::invalid_argument("invalid PLOC refit");
    for(uint32_t i=0;i<t.entries;++i){
        auto& n=t.nodes[i];
        if(n.link[0]>=rows.size())throw std::invalid_argument("invalid PLOC leaf");
        n.bounds=rows[n.link[0]];
        n.link[3]=validGpuBounds(n.bounds)?kPlocFlagLeaf:kPlocFlagLeaf|kPlocFlagInvalid;
    }
    for(size_t id=t.entries;id<t.nodes.size();++id){
        auto& n=t.nodes[id];
        const auto& a=t.nodes[n.link[0]];const auto& b=t.nodes[n.link[1]];
        n.bounds=plocUnion(a,b);
        n.link[3]=(a.link[3]|b.link[3])&kPlocFlagInvalid;
    }
}

// Flattened forest in the existing wide traversal ABI (GpuWideNode with
// escape links; GpuRayQuery / GpuWideBvhQuery / quantizeTrustedWidePacket).
// Layout: directory slots [0, directoryCapacity) where [0, roots) are live
// and the rest zero, then nodes in preorder from index directoryCapacity.
// A binary node is emitted when its forest size S<=127 and its parent holds
// more than 8 entries; nodes with E<=8 become leaves over contiguous
// entries. Binary nodes with S>127 (the top of the hierarchy) are not
// emitted: each forest root is a maximal subtree with S<=127. Consumers
// pass tree={nodesUsed, roots}; see compactPlocWide for a dense packet.
struct GpuPlocWide {
    std::vector<GpuWideNode> nodes; // directoryCapacity + T(root)
    std::vector<GpuGridEntry> entries;
    uint32_t directoryCapacity=0,roots=0;
};
inline uint32_t plocDirectoryCapacity(uint32_t n){return n;}
// Forest offsets of binary node x: preorder offset among emitted nodes,
// first entry index and root ordinal (the GPU walks up the same way).
inline std::array<uint32_t,3> plocForestOffsets(const std::vector<GpuPlocNode>& nodes,uint32_t x,uint32_t root){
    uint32_t off=0,eoff=0,roff=0,c=x;
    for(size_t guard=0;guard<nodes.size()&&c!=root;++guard){
        const uint32_t p=nodes[c].link[2];
        const auto& parent=nodes[p];
        if(c==parent.link[1]){
            const auto& l=nodes[parent.link[0]];
            eoff+=l.cost[3];off+=l.size[1];roff+=l.size[2];
        }
        if(parent.size[0]<=kPlocRootNodes)++off;
        c=p;
    }
    return {off,eoff,roff};
}
inline GpuPlocWide flattenPlocCpu(const GpuPlocTree& t){
    const uint32_t n=t.entries,cap=plocDirectoryCapacity(n);
    const auto& rootNode=t.nodes[t.root];
    GpuPlocWide w;
    w.directoryCapacity=cap;w.roots=rootNode.size[2];
    w.nodes.resize(size_t(cap)+rootNode.size[1]);
    w.entries.resize(n);
    for(uint32_t x=0;x<t.nodes.size();++x){
        const auto& node=t.nodes[x];
        const bool isRoot=x==t.root;
        const bool emitted=node.size[0]<=kPlocRootNodes&&(isRoot||t.nodes[node.link[2]].cost[3]>kPlocLeafEntries);
        if(x>=n&&!emitted)continue;
        const auto [off,eoff,roff]=plocForestOffsets(t.nodes,x,t.root);
        if(x<n)w.entries[eoff]={node.bounds,{node.link[0],0,0,0}};
        if(!emitted)continue;
        const uint32_t pos=cap+off,flag=node.link[3]&kPlocFlagInvalid;
        auto& out=w.nodes[pos];
        out.bounds=node.bounds;
        out.info=node.cost[3]<=kPlocLeafEntries?std::array<uint32_t,4>{eoff,node.cost[3],pos+1,flag}
                                              :std::array<uint32_t,4>{0,0,pos+node.size[0],flag};
        if(isRoot||t.nodes[node.link[2]].size[0]>kPlocRootNodes)
            w.nodes[roff]={{},{pos,0,pos+node.size[0],0}};
    }
    return w;
}
// Host converter to a dense GpuWidePacket (directory of exactly `roots`).
inline GpuWidePacket compactPlocWide(const GpuPlocWide& w){
    if(w.roots>w.directoryCapacity||w.nodes.size()<w.directoryCapacity)
        throw std::invalid_argument("invalid PLOC forest");
    const uint32_t shift=w.directoryCapacity-w.roots;
    GpuWidePacket out;
    out.entries=w.entries;out.roots=w.roots;out.width=8;
    out.nodes.reserve(w.nodes.size()-shift);
    for(uint32_t r=0;r<w.roots;++r){
        auto d=w.nodes[r];d.info[0]-=shift;d.info[2]-=shift;out.nodes.push_back(d);
    }
    for(size_t i=w.directoryCapacity;i<w.nodes.size();++i){
        auto nd=w.nodes[i];nd.info[2]-=shift;out.nodes.push_back(nd);
    }
    return out;
}

} // namespace aiverse::spatial
