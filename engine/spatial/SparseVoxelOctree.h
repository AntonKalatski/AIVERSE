#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Sparse voxel octree (SPATIUM stage 45) over a 2^L cube of unit voxels.
// Pointerless breadth-first layout (also the GPU layout): an inner node is
// one uint, child mask in the low 8 bits and the index of its first child
// in the high 24; children of a node are stored contiguously in child order
// (x bit 0, y bit 1, z bit 2) and nodes of level L-1 point into `values`
// (one payload per voxel). lookup descends from the root; raycast walks the
// ray voxel by voxel but skips every empty subtree in one step: from the
// current voxel it descends to the largest empty cube containing it, then
// jumps to the voxel across that cube's exit face (ties: lowest axis). The
// same walk on a dense grid (denseRaycastReference) visits the same voxels,
// so results equal a dense DDA. GPU twin: GpuSparseVoxelOctree.h.
struct SvoVoxel {std::array<uint32_t,3> p{};uint32_t value=0;};
struct SvoHit {bool hit=false;std::array<uint32_t,3> voxel{};uint32_t value=0;float t=0;};
struct alignas(16) GpuSvoRay {std::array<float,4> origin{},dir{};};   // origin.w tMin, dir.w tMax
static_assert(sizeof(GpuSvoRay)==32);

namespace svo_detail {
// Entry of the ray into the box [lo,hi]^3 at or after tMin: entry voxel and t.
// Exit face of the cube [lo, lo+size) for the walk; returns the next voxel.
struct Walk {
    std::array<float,3> o,d;
    bool enter(uint32_t side,float tMin,float tMax,std::array<int64_t,3>& v,float& t)const{
        float near=tMin,far=tMax;int axis=-1;
        for(int a=0;a<3;++a){
            if(d[size_t(a)]==0){if(o[size_t(a)]<0||o[size_t(a)]>=float(side))return false;continue;}
            const float t1=(0-o[size_t(a)])/d[size_t(a)],t2=(float(side)-o[size_t(a)])/d[size_t(a)];
            const float tn=std::min(t1,t2),tf=std::max(t1,t2);
            if(tn>near){near=tn;axis=a;}
            far=std::min(far,tf);
        }
        if(!(near<=far)||near>=tMax)return false;
        t=near;
        for(int a=0;a<3;++a){
            float x=o[size_t(a)]+d[size_t(a)]*t;
            int64_t c=int64_t(std::floor(x));
            if(a==axis)c=d[size_t(a)]>0?0:int64_t(side)-1;
            else if(d[size_t(a)]<0&&x==std::floor(x))c-=1;
            v[size_t(a)]=std::clamp<int64_t>(c,0,int64_t(side)-1);
        }
        return true;
    }
    // Leaves the cube [lo, lo+size)^3 containing v: next voxel (maybe outside) and t.
    void exit(const std::array<int64_t,3>& lo,int64_t size,std::array<int64_t,3>& v,float& t)const{
        float best=INFINITY;int axis=0;
        for(int a=0;a<3;++a){
            if(d[size_t(a)]==0)continue;
            const float bound=float(d[size_t(a)]>0?lo[size_t(a)]+size:lo[size_t(a)]);
            const float ta=(bound-o[size_t(a)])/d[size_t(a)];
            if(ta<best){best=ta;axis=a;}
        }
        t=std::max(t,best);
        for(int a=0;a<3;++a){
            if(a==axis){v[size_t(a)]=d[size_t(a)]>0?lo[size_t(a)]+size:lo[size_t(a)]-1;continue;}
            const int64_t c=int64_t(std::floor(o[size_t(a)]+d[size_t(a)]*t));
            v[size_t(a)]=std::clamp<int64_t>(c,lo[size_t(a)],lo[size_t(a)]+size-1);
        }
    }
};
} // namespace svo_detail

class SparseVoxelOctree {
    uint32_t levels_=0;
    std::vector<uint32_t> nodes_,values_;
public:
    static constexpr uint32_t kMaxLevels=10;
    uint32_t levels()const{return levels_;}
    uint32_t side()const{return 1u<<levels_;}
    const std::vector<uint32_t>& nodes()const{return nodes_;}
    const std::vector<uint32_t>& values()const{return values_;}
    // voxels: unique coordinates < 2^levels (duplicates: the first wins).
    void build(uint32_t levels,std::vector<SvoVoxel> voxels){
        if(!levels||levels>kMaxLevels)throw std::invalid_argument("svo levels");
        levels_=levels;nodes_.clear();values_.clear();
        const uint32_t s=side();
        for(const auto& v:voxels)if(v.p[0]>=s||v.p[1]>=s||v.p[2]>=s)throw std::invalid_argument("svo voxel range");
        auto key=[&](const SvoVoxel& v){uint64_t k=0;for(uint32_t b=0;b<levels;++b)for(int a=0;a<3;++a)k|=uint64_t((v.p[size_t(a)]>>b)&1u)<<(3*b+uint32_t(a));return k;};
        std::stable_sort(voxels.begin(),voxels.end(),[&](const SvoVoxel& a,const SvoVoxel& b){return key(a)<key(b);});
        voxels.erase(std::unique(voxels.begin(),voxels.end(),[&](const SvoVoxel& a,const SvoVoxel& b){return a.p==b.p;}),voxels.end());
        if(voxels.empty()){nodes_.push_back(0);return;}
        if(voxels.size()>(1u<<24))throw std::invalid_argument("svo too large");
        // Breadth first: (node index, [first,last) voxel range, level).
        struct Task {uint32_t node,first,last,level;};
        std::vector<Task> cur{{0,0,uint32_t(voxels.size()),0}},next;
        nodes_.push_back(0);
        while(!cur.empty()){
            next.clear();
            for(const auto& t:cur){
                const uint32_t shift=3*(levels-1-t.level);
                uint32_t mask=0;std::array<std::pair<uint32_t,uint32_t>,8> ranges{};
                for(uint32_t i=t.first;i<t.last;){
                    const uint32_t c=uint32_t((key(voxels[i])>>shift)&7u);
                    uint32_t j=i;while(j<t.last&&uint32_t((key(voxels[j])>>shift)&7u)==c)++j;
                    mask|=1u<<c;ranges[c]={i,j};i=j;
                }
                if(t.level+1==levels){
                    nodes_[t.node]=mask|(uint32_t(values_.size())<<8);
                    for(uint32_t c=0;c<8;++c)if(mask&(1u<<c))values_.push_back(voxels[ranges[c].first].value);
                }else{
                    const uint32_t first=uint32_t(nodes_.size());
                    nodes_[t.node]=mask|(first<<8);
                    uint32_t at=first;
                    for(uint32_t c=0;c<8;++c)if(mask&(1u<<c)){nodes_.push_back(0);next.push_back({at++,ranges[c].first,ranges[c].second,t.level+1});}
                }
            }
            std::swap(cur,next);
        }
        if(nodes_.size()>=(1u<<24))throw std::invalid_argument("svo too many nodes");
    }
    // Child slot of `mask` for child c: index among the set bits below c.
    static uint32_t childRank(uint32_t mask,uint32_t c){
        uint32_t m=mask&((1u<<c)-1u),r=0;while(m){r+=m&1u;m>>=1;}return r;
    }
    // Deepest level reached for voxel v: returns true with the payload if the
    // voxel is set, else false and the level of the empty child.
    bool descend(const std::array<int64_t,3>& v,uint32_t& value,uint32_t& emptyLevel)const{
        uint32_t node=0;
        for(uint32_t l=0;l<levels_;++l){
            const uint32_t sh=levels_-1-l;
            const uint32_t c=uint32_t((v[0]>>sh)&1)|(uint32_t((v[1]>>sh)&1)<<1)|(uint32_t((v[2]>>sh)&1)<<2);
            const uint32_t w=nodes_[node],mask=w&0xffu;
            if(!(mask&(1u<<c))){emptyLevel=l+1;return false;}
            const uint32_t idx=(w>>8)+childRank(mask,c);
            if(l+1==levels_){value=values_[idx];return true;}
            node=idx;
        }
        return false;
    }
    bool lookup(uint32_t x,uint32_t y,uint32_t z,uint32_t& value)const{
        if(x>=side()||y>=side()||z>=side()||nodes_.empty())return false;
        uint32_t lvl;return descend({x,y,z},value,lvl);
    }
    SvoHit raycast(const GpuSvoRay& r,uint32_t maxSteps=4096)const{
        SvoHit h;
        const svo_detail::Walk w{{r.origin[0],r.origin[1],r.origin[2]},{r.dir[0],r.dir[1],r.dir[2]}};
        std::array<int64_t,3> v;float t;
        if(nodes_.empty()||!w.enter(side(),r.origin[3],r.dir[3],v,t))return h;
        const int64_t s=side();
        for(uint32_t step=0;step<maxSteps;++step){
            if(v[0]<0||v[1]<0||v[2]<0||v[0]>=s||v[1]>=s||v[2]>=s||t>r.dir[3])return h;
            uint32_t value=0,lvl=0;
            if(descend(v,value,lvl)){h.hit=true;h.voxel={uint32_t(v[0]),uint32_t(v[1]),uint32_t(v[2])};h.value=value;h.t=t;return h;}
            const int64_t size=int64_t(1)<<(levels_-lvl);
            const std::array<int64_t,3> lo{v[0]&~(size-1),v[1]&~(size-1),v[2]&~(size-1)};
            w.exit(lo,size,v,t);
        }
        return h;
    }
};
// Dense reference: the same walk with unit cubes only (a DDA with the same tie rule).
inline SvoHit denseRaycastReference(uint32_t side,const std::vector<uint8_t>& occupied,const std::vector<uint32_t>& values,
                                   const GpuSvoRay& r,uint32_t maxSteps=1u<<16){
    SvoHit h;
    const svo_detail::Walk w{{r.origin[0],r.origin[1],r.origin[2]},{r.dir[0],r.dir[1],r.dir[2]}};
    std::array<int64_t,3> v;float t;
    if(!w.enter(side,r.origin[3],r.dir[3],v,t))return h;
    const int64_t s=side;
    for(uint32_t step=0;step<maxSteps;++step){
        if(v[0]<0||v[1]<0||v[2]<0||v[0]>=s||v[1]>=s||v[2]>=s||t>r.dir[3])return h;
        const size_t i=(size_t(v[2])*side+size_t(v[1]))*side+size_t(v[0]);
        if(occupied[i]){h.hit=true;h.voxel={uint32_t(v[0]),uint32_t(v[1]),uint32_t(v[2])};h.value=values[i];h.t=t;return h;}
        w.exit(v,1,v,t);
    }
    return h;
}

} // namespace aiverse::spatial
