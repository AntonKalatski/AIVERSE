// SPATIUM stage 44 CPU references for GPU BVH building: PLOC (build, refit,
// wide-forest flatten) and the compressed 8-wide BVH (CWBVH). Checked
// against brute force; PLOC tree quality is compared with Bvh.h.
#include "engine/spatial/CompressedWideBvh.h"
#include "engine/spatial/GpuPlocTypes.h"
#include "engine/spatial/GpuQuantizedBvhTypes.h"
#include "engine/spatial/Bvh.h"
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>

using namespace aiverse::spatial;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM stage 44 GPU-build CPU failure: "<<what<<"\n";std::exit(1);}}

namespace {
struct Rng {
    uint32_t s;
    uint32_t next(){s=s*1664525u+1013904223u;return s>>8;}
};
constexpr uint32_t kMiss=0xffffffffu;

std::vector<GpuBounds> makeScene(uint32_t count,uint32_t seed,bool invalid){
    Rng g{seed};
    std::vector<GpuBounds> rows;
    for(uint32_t i=0;i<count;++i){
        // Clusters plus a uniform background, integer coordinates.
        float x,y,z;
        if(i%3==0){const float cx=float(g.next()%8)*250.f,cy=float(g.next()%8)*250.f;
                   x=cx+float(g.next()%40);y=cy+float(g.next()%40);z=float(g.next()%30);}
        else{x=float(g.next()%2000);y=float(g.next()%2000);z=float(g.next()%200);}
        const float e=float(1+g.next()%(i%97==0?300:12));
        rows.push_back({{x,y,z,0},{x+e,y+e*0.5f,z+e,0}});
    }
    if(invalid&&count>8){
        rows[1]={{5,5,5,0},{1,1,1,0}};                                  // lo>hi
        rows[2].lo[0]=std::numeric_limits<float>::quiet_NaN();           // NaN
        rows[3]={{-1e20f,100,50,0},{1e20f,104,54,0}};                    // beyond 1e15 (hittable by rays)
        rows[4]=rows[5];                                                 // duplicate
        rows[6]={{7,7,7,0},{7,7,7,0}};                                   // degenerate point box
        rows[7]={{1e-40f,0,0,0},{2e-40f,1e-41f,1e-39f,0}};               // subnormal coordinates
    }
    return rows;
}
std::vector<GpuRay> makeRays(uint32_t count,uint32_t seed){
    Rng g{seed};
    std::vector<GpuRay> rays;
    for(uint32_t i=0;i<count;++i){
        GpuRay r;
        r.origin={float(g.next()%2000),float(g.next()%2000),float(g.next()%200),0};
        r.dir={float(int(g.next()%200)-100)/64.f,float(int(g.next()%200)-100)/64.f,float(int(g.next()%20)-10)/64.f,1e9f};
        if(i%7==0)r.dir[2]=0;
        if(i%11==0)r.dir={1,0,0,40};
        if(i%13==0)r.origin[3]=3;
        if(i%17==0)r.dir={0,0,0,5}; // zero direction: inside-box test only
        rays.push_back(r);
    }
    return rays;
}
GpuQueryParams aabbQuery(uint32_t count,float x,float y,float e){
    GpuQueryParams q{};
    q.info={count,uint32_t(QueryMode::Aabb),0,0};
    q.box={{x,y,-10,0},{x+e,y+e,300,0}};
    return q;
}
std::vector<uint32_t> bruteQuery(std::span<const GpuBounds> rows,const GpuQueryParams& q){
    std::vector<uint32_t> out;
    for(uint32_t i=0;i<rows.size();++i)if(gpuQueryVisible(rows[i],q))out.push_back(i);
    return out;
}
bool sameHit(const GpuRayHit& a,const GpuRayHit& b){
    return a.index==b.index&&(a.index==kMiss||std::memcmp(&a.t,&b.t,4)==0);
}
GpuBounds domainOf(std::span<const GpuBounds> rows){
    GpuBounds d{{0,0,0,0},{1,1,1,0}};bool have=false;
    for(const auto& b:rows)if(validGpuBounds(b)){
        if(!have){d=b;have=true;continue;}
        for(int a=0;a<3;++a){d.lo[a]=std::min(d.lo[a],b.lo[a]);d.hi[a]=std::max(d.hi[a],b.hi[a]);}
    }
    return d;
}

// Structural checks of a PLOC binary tree against its source rows.
void checkTree(const GpuPlocTree& t,std::span<const GpuBounds> rows){
    const uint32_t n=t.entries;
    check(t.nodes.size()==2*size_t(n)-1&&t.root==plocRoot(n),"node count / root id");
    check(t.nodes[t.root].link[2]==kPlocNone,"root has no parent");
    std::vector<uint8_t> seen(n);
    std::vector<uint32_t> parents(t.nodes.size(),0);
    for(uint32_t x=0;x<t.nodes.size();++x){
        const auto& nd=t.nodes[x];
        if(x<n){
            check((nd.link[3]&kPlocFlagLeaf)&&nd.link[1]==kPlocNone&&nd.link[0]<n&&!seen[nd.link[0]]++,"leaf covers each input once");
            check(std::memcmp(&nd.bounds,&rows[nd.link[0]],sizeof(GpuBounds))==0,"leaf keeps raw bounds");
            check(((nd.link[3]&kPlocFlagInvalid)!=0)==!validGpuBounds(rows[nd.link[0]]),"leaf invalid flag");
            check(nd.cost[3]==1&&nd.size[0]==1,"leaf counts");
            continue;
        }
        const auto& a=t.nodes[nd.link[0]];const auto& b=t.nodes[nd.link[1]];
        check(nd.link[0]<x&&nd.link[1]<x&&a.link[2]==x&&b.link[2]==x,"child links / creation order");
        ++parents[nd.link[0]];++parents[nd.link[1]];
        check(nd.cost[3]==a.cost[3]+b.cost[3],"entry count");
        const auto u=plocUnion(a,b);
        check(std::memcmp(&u,&nd.bounds,sizeof u)==0,"internal bounds are the exact union");
        check((nd.link[3]&kPlocFlagInvalid)==((a.link[3]|b.link[3])&kPlocFlagInvalid),"invalid flag propagation");
    }
    for(uint32_t x=0;x<t.nodes.size();++x)check(parents[x]==(x==t.root?0u:1u),"every node has one parent");
    // Ranges partition the internal ids in creation order.
    uint32_t next=n;
    for(const auto& r:t.ranges){check(r[0]==next&&r[1]>=r[0],"contiguous id ranges");next=r[1];}
    check(next==t.nodes.size(),"ranges cover all internal nodes");
}
std::vector<uint32_t> treeQuery(const GpuPlocTree& t,const GpuQueryParams& q){
    std::vector<uint32_t> out,todo{t.root};
    while(!todo.empty()){
        const auto x=todo.back();todo.pop_back();
        const auto& nd=t.nodes[x];
        if(x<t.entries){if(gpuQueryVisible(nd.bounds,q))out.push_back(nd.link[0]);continue;}
        if(!(nd.link[3]&kPlocFlagInvalid)&&!gpuQueryVisible(nd.bounds,q))continue;
        todo.push_back(nd.link[0]);todo.push_back(nd.link[1]);
    }
    std::sort(out.begin(),out.end());
    return out;
}
// CPU mirror of the GpuRayQuery kernel over a wide forest.
GpuRayHit forestRay(const std::vector<GpuWideNode>& nodes,const std::vector<GpuGridEntry>& entries,
                    uint32_t roots,const GpuRay& r){
    GpuRayHit h{};float bestT=r.dir[3];
    for(uint32_t root=0;root<roots;++root){
        uint32_t at=nodes[root].info[0];const uint32_t end=nodes[root].info[2];
        check(at>=roots&&at<end&&end<=nodes.size()&&end-at<=kWideRootNodeBudget,"forest root");
        for(uint32_t step=0;step<127&&at<end;++step){
            const auto& n=nodes[at];float t;
            if(n.info[3]==0&&!gpuRaySlab(r,n.bounds,bestT,t)){at=n.info[2];continue;}
            if(n.info[1]==0){++at;continue;}
            for(uint32_t j=0;j<n.info[1];++j){
                const auto& e=entries[n.info[0]+j];
                if(gpuRaySlab(r,e.bounds,bestT,t)&&(h.index==kMiss||t<bestT||(t==bestT&&e.info[0]<h.index))){h.index=e.info[0];bestT=t;}
            }
            at=n.info[2];
        }
        check(at==end,"forest traversal completes");
    }
    if(h.index!=kMiss)h.t=bestT;
    return h;
}
void checkForest(const GpuPlocTree& t,std::span<const GpuBounds> rows,std::span<const GpuRay> rays,
                 const std::vector<GpuRayHit>& expected){
    const auto w=flattenPlocCpu(t);
    check(w.entries.size()==rows.size()&&w.roots>=1&&w.roots<=w.directoryCapacity,"forest sizes");
    for(uint32_t r=w.roots;r<w.directoryCapacity;++r)check(w.nodes[r].info==std::array<uint32_t,4>{},"zero directory tail");
    std::vector<uint8_t> seen(rows.size());
    for(const auto& e:w.entries)check(e.info[0]<rows.size()&&!seen[e.info[0]]++,"forest entries permutation");
    const auto dense=compactPlocWide(w);
    check(dense.nodes.size()==w.nodes.size()-(w.directoryCapacity-w.roots),"dense packet size");
    // Existing trusted validator + quantized traversal must accept the forest.
    const auto quantized=quantizeTrustedWidePacket(dense);
    for(uint32_t k=0;k<12;++k){
        auto q=aabbQuery(uint32_t(rows.size()),float(k*170),float((k*331)%1900),float(30+k*40));
        if(k==11){q.info[1]=uint32_t(QueryMode::Frustum);q.info[2]=2;q.planes[0]={1,0,0,-500};q.planes[1]={-1,0,0,900};}
        const auto expect=bruteQuery(rows,q);
        check(treeQuery(t,q)==expect,"binary PLOC tree query == brute force");
        std::vector<uint32_t> got;
        queryQuantizedBvhCpu(quantized,q,got);
        check(got==expect,"PLOC forest (quantized validator) query == brute force");
    }
    for(size_t i=0;i<rays.size();++i){
        check(sameHit(forestRay(w.nodes,w.entries,w.roots,rays[i]),expected[i]),"capacity-layout forest ray == brute force");
        check(sameHit(forestRay(dense.nodes,dense.entries,dense.roots,rays[i]),expected[i]),"dense forest ray == brute force");
    }
}

// Bvh.h integer area proxy (areaShift 0 for scenes narrower than 2^20).
uint64_t areaProxy(const GpuBounds& b){
    uint64_t e[3];
    for(int a=0;a<3;++a)e[a]=uint64_t(int64_t(b.hi[a])-int64_t(b.lo[a]))+1;
    return e[0]*e[1]+e[1]*e[2]+e[2]*e[0];
}
double toDouble(ExactU128 v){return double(v.high)*18446744073709551616.0+double(v.low);}
ExactU128 plocTreeCost(const GpuPlocTree& t,uint32_t x){
    const auto& n=t.nodes[x];
    if(n.cost[3]<=kPlocLeafEntries)return exactMul64(areaProxy(n.bounds),n.cost[3]);
    return exactAdd(exactAdd(ExactU128{0,areaProxy(n.bounds)},plocTreeCost(t,n.link[0])),plocTreeCost(t,n.link[1]));
}

void checkCwbvh(const GpuCwbvhPacket& p,std::span<const GpuBounds> rows,std::span<const GpuRay> rays,
                const std::vector<GpuRayHit>& expected,const char* label){
    check(p.trusted&&p.entries.size()==rows.size(),"CWBVH sizes");
    // Conservative bounds: every non-bypass child box contains each valid
    // entry below it; every subtree with an invalid entry is bypassed.
    auto contains=[&](auto&& self,uint32_t node,bool bypass)->void{
        const auto& n=p.nodes[node];
        const uint32_t imask=cwbvhInternalMask(n);
        for(uint32_t s=0;s<kCwbvhWidth;++s){
            const uint32_t meta=cwbvhMeta(n,s),count=(meta>>5)&3u;
            const bool internal=(imask>>s)&1u;
            if(!internal&&!count)continue;
            const bool childBypass=bypass||(meta&kCwbvhMetaBypass);
            if(internal){self(self,cwbvhChildIndex(n,s),childBypass);continue;}
            const auto childBox=cwbvhChildBounds(n,s);
            for(uint32_t k=0;k<count;++k){
                const auto& e=p.entries[n.w[5]+(meta&31u)+k];
                if(!validGpuBounds(e.bounds)){check(childBypass,"invalid entry is under a bypass child");continue;}
                if(meta&kCwbvhMetaBypass)continue;
                for(int a=0;a<3;++a)
                    check(childBox.lo[a]<=e.bounds.lo[a]&&childBox.hi[a]>=e.bounds.hi[a],"conservative 8-bit child bounds");
            }
        }
    };
    contains(contains,0,false);
    // Internal child boxes contain all entries of their subtree.
    auto subtree=[&](auto&& self,uint32_t node,std::vector<uint32_t>& ids)->void{
        const auto& n=p.nodes[node];
        for(uint32_t s=0;s<kCwbvhWidth;++s){
            const uint32_t meta=cwbvhMeta(n,s),count=(meta>>5)&3u;
            if((cwbvhInternalMask(n)>>s)&1u){self(self,cwbvhChildIndex(n,s),ids);continue;}
            for(uint32_t k=0;k<count;++k)ids.push_back(n.w[5]+(meta&31u)+k);
        }
    };
    for(uint32_t node=0;node<p.nodes.size();++node){
        const auto& n=p.nodes[node];
        for(uint32_t s=0;s<kCwbvhWidth;++s){
            if(!((cwbvhInternalMask(n)>>s)&1u)||(cwbvhMeta(n,s)&kCwbvhMetaBypass))continue;
            std::vector<uint32_t> ids;subtree(subtree,cwbvhChildIndex(n,s),ids);
            const auto box=cwbvhChildBounds(n,s);
            for(auto e:ids){
                const auto& b=p.entries[e].bounds;
                check(validGpuBounds(b),"no invalid entry under a quantized internal child");
                for(int a=0;a<3;++a)check(box.lo[a]<=b.lo[a]&&box.hi[a]>=b.hi[a],"internal child box contains its subtree");
            }
        }
    }
    size_t visited=0,tested=0,hits=0;
    for(size_t i=0;i<rays.size();++i){
        CwbvhStats st{};
        const auto h=cwbvhRayCpu(p,rays[i],&st);
        visited+=st.visitedNodes;tested+=st.testedEntries;hits+=h.index!=kMiss;
        check(sameHit(h,expected[i]),"CWBVH closest hit == brute force (index and t bits)");
    }
    for(uint32_t k=0;k<12;++k){
        auto q=aabbQuery(uint32_t(rows.size()),float(k*170),float((k*331)%1900),float(30+k*40));
        if(k==11){q.info[1]=uint32_t(QueryMode::Frustum);q.info[2]=2;q.planes[0]={1,0,0,-500};q.planes[1]={-1,0,0,900};}
        std::vector<uint32_t> got;
        queryCwbvhCpu(p,q,got);
        check(got==bruteQuery(rows,q),"CWBVH AABB/frustum query == brute force");
    }
    std::printf("  CWBVH %-14s n=%zu nodes=%zu depth=%u children=%u bypass=%u rays=%zu hits=%zu avg nodes/ray=%.1f entries/ray=%.1f\n",
                label,rows.size(),p.nodes.size(),p.depth,p.children,p.bypassChildren,rays.size(),hits,
                double(visited)/double(rays.size()),double(tested)/double(rays.size()));
}
} // namespace

int main(){
    // 1. Determinism and frame arithmetic.
    {
        const GpuBounds domain{{-3,-3,-3,0},{3,3,3,0}};
        const auto f=plocFrame(domain);
        check(plocFtz(1e-40f)==0.f&&plocFtz(FLT_MIN)==FLT_MIN&&plocFtz(-2.f)==-2.f,"flush-to-zero helper");
        const GpuBounds sub{{1e-40f,0,0,0},{2e-40f,0,0,0}};
        check(plocMortonKey(sub,f,0).key==plocMortonKey({{0,0,0,0},{0,0,0,0}},f,0).key,"subnormal keys equal zero keys");
        check(plocPackedCost({{-3,-3,-3,0},{3,3,3,0}},f,0)==(kPlocCostMax<<16),"full frame cost box");
        check(plocPairCost({kPlocFullCost,kPlocFullCost,kPlocFullCost,0},{0,0,0,0})==3u*32767u*32767u,"max cost fits in 32 bits");
    }
    // 2. PLOC build / flatten / refit across sizes, with invalid rows.
    for(uint32_t count:{1u,2u,3u,9u,64u,100u,1000u,5000u,20000u}){
        auto rows=makeScene(count,7+count,true);
        const auto domain=domainOf(rows);
        const auto rays=makeRays(count>=1000?1500:300,11+count);
        const auto expected=gpuRayReference(rows,rays);
        const auto t=buildPlocCpu(rows,domain);
        checkTree(t,rows);
        const auto again=buildPlocCpu(rows,domain);
        check(std::memcmp(t.nodes.data(),again.nodes.data(),t.nodes.size()*sizeof(GpuPlocNode))==0,"deterministic rebuild");
        checkForest(t,rows,rays,expected);
        // Few encoded iterations: the sequential finish completes the tree.
        const auto short1=buildPlocCpu(rows,domain,1);
        checkTree(short1,rows);
        checkForest(short1,rows,rays,expected);
        // Refit: move some rows (and validity) keeping the topology.
        auto moved=rows;
        Rng g{99+count};
        for(uint32_t i=0;i<count;i+=3){
            const float dx=float(int(g.next()%200)-100),dz=float(int(g.next()%20)-10);
            moved[i].lo[0]+=dx;moved[i].hi[0]+=dx;moved[i].lo[2]+=dz;moved[i].hi[2]+=dz;
        }
        if(count>8){moved[1]={{1,1,1,0},{5,5,5,0}};moved[0]={{2,2,2,0},{1,1,1,0}};}
        auto refit=t;
        refitPlocCpu(refit,moved);
        checkTree(refit,moved);
        checkForest(refit,moved,rays,gpuRayReference(moved,rays));
        auto back=refit;refitPlocCpu(back,rows);
        check(std::memcmp(back.nodes.data(),t.nodes.data(),t.nodes.size()*sizeof(GpuPlocNode))==0,"refit round trip is bit-identical");
        const auto w=flattenPlocCpu(t);
        std::printf("PLOC n=%-6u merging iterations=%-3u of %-3u encoded, finish clusters=%-3u (with 1 iteration: %-5u) forest roots=%-4u nodes=%zu\n",
                    count,t.iterations,plocDefaultIterations(count),t.finishClusters,short1.finishClusters,w.roots,
                    w.nodes.size()-w.directoryCapacity);
        check(t.finishClusters<=64,"default iterations leave few clusters for the sequential finish");
        // 3. CWBVH cooked from the build and from the refit.
        checkCwbvh(cookCompressedWideBvh(t,rows),rows,rays,expected,"build");
        checkCwbvh(cookCompressedWideBvh(refit,moved),moved,rays,gpuRayReference(moved,rays),"refit");
    }
    // 4. All-invalid input and one huge box.
    {
        std::vector<GpuBounds> rows(20,GpuBounds{{1,1,1,0},{0,0,0,0}});
        rows[5]={{-1e15f,-1e15f,-1e15f,0},{1e15f,1e15f,1e15f,0}};
        const auto rays=makeRays(64,5);
        const auto expected=gpuRayReference(rows,rays);
        const auto t=buildPlocCpu(rows,domainOf(rows));
        checkTree(t,rows);checkForest(t,rows,rays,expected);
        checkCwbvh(cookCompressedWideBvh(t,rows),rows,rays,expected,"all-invalid");
    }
    // 5. Quality versus Bvh.h (same integer scene, leaf size 8, binary).
    {
        using namespace aiverse::lib::algorithms;
        const auto rows=makeScene(20000,1234,false);
        std::vector<BvhEntry<3,uint64_t>> entries;
        for(uint32_t i=0;i<rows.size();++i){
            BvhEntry<3,uint64_t> e{};e.id=i;
            for(int a=0;a<3;++a){e.bounds.min[a]=int64_t(rows[i].lo[a]);e.bounds.max[a]=int64_t(rows[i].hi[a]);}
            entries.push_back(e);
        }
        double cost[3];
        const BvhBuildPolicy policies[]={BvhBuildPolicy::Ploc,BvhBuildPolicy::Sah,BvhBuildPolicy::Median};
        for(int k=0;k<3;++k){Bvh3D<uint64_t> b;b.build(entries,8,policies[k]);cost[k]=toDouble(b.cost());}
        const auto t=buildPlocCpu(rows,domainOf(rows));
        const double mine=toDouble(plocTreeCost(t,t.root));
        std::printf("SAH proxy cost (n=20000, leaf 8, binary): GPU-PLOC reference %.4g | Bvh.h PLOC %.4g (ratio %.3f) | Bvh.h SAH %.4g | Bvh.h Median %.4g\n",
                    mine,cost[0],mine/cost[0],cost[1],cost[2]);
        check(mine<1.5*cost[0],"GPU PLOC quality within 1.5x of Bvh.h PLOC");
        // 6. Node bytes: CWBVH vs the 16-bit quantized wide forest.
        const auto cw=cookCompressedWideBvh(t,rows);
        const auto q16=buildGpuQuantizedBvh(rows,8);
        const auto q16ploc=quantizeTrustedWidePacket(compactPlocWide(flattenPlocCpu(t)));
        std::printf("node bytes n=20000: CWBVH %zu nodes x80 = %zu B (%.2f B/entry) | 16-bit quantized grid forest %zu x32 = %zu B (%.2f B/entry) | 16-bit quantized PLOC forest %zu x32 = %zu B (%.2f B/entry); entries 48 B each in all\n",
                    cw.nodes.size(),cw.nodeBytes(),double(cw.nodeBytes())/rows.size(),
                    q16.nodes.size(),q16.nodes.size()*sizeof(GpuQuantizedNode),double(q16.nodes.size()*sizeof(GpuQuantizedNode))/rows.size(),
                    q16ploc.nodes.size(),q16ploc.nodes.size()*sizeof(GpuQuantizedNode),double(q16ploc.nodes.size()*sizeof(GpuQuantizedNode))/rows.size());
    }
    std::cout<<"SPATIUM stage 44 GPU BVH build CPU references PASS\n";
    return 0;
}
