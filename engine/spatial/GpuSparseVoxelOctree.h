#pragma once
#include "GpuComputeKernel.h"
#include "SparseVoxelOctree.h"
#include <cstring>

namespace aiverse::spatial {

// GPU twin of SparseVoxelOctree::raycast (SPATIUM stage 45): one thread per
// ray runs the same empty-subtree-skipping walk over the uploaded node and
// value arrays (same float formulas, same tie rules). Output per ray: uvec4
// (hit ? x | y << 10 | z << 20 : ~0, value, floatBits(t), steps).
struct alignas(16) GpuSvoParams {
    std::array<uint32_t,4> info{}; // rays, levels, nodes, values
};

namespace gpu_svo_detail {
inline constexpr char kDecl[]=R"S(
struct Ray { vec4 origin,dir; };
uint rankOf(uint mask,uint c){return uint(bitCount(mask&((1u<<c)-1u)));}
)S";
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    Ray r=rays[i];
    vec3 o=r.origin.xyz,d=r.dir.xyz;
    int side=1<<int(p.info.y);
    uvec4 res=uvec4(0xffffffffu,0u,0u,0u);
    float near=r.origin.w,far=r.dir.w;int axis=-1;bool ok=true;
    for(int a=0;a<3;++a){
        if(d[a]==0.0){if(o[a]<0.0||o[a]>=float(side))ok=false;continue;}
        float t1=(0.0-o[a])/d[a],t2=(float(side)-o[a])/d[a];
        float tn=min(t1,t2),tf=max(t1,t2);
        if(tn>near){near=tn;axis=a;}
        far=min(far,tf);
    }
    if(!ok||!(near<=far)||near>=r.dir.w){rays_out[i]=res;return;}
    float t=near;
    ivec3 v;
    for(int a=0;a<3;++a){
        float x=o[a]+d[a]*t;
        int c=int(floor(x));
        if(a==axis)c=d[a]>0.0?0:side-1;
        else if(d[a]<0.0&&x==floor(x))c-=1;
        v[a]=clamp(c,0,side-1);
    }
    uint L=p.info.y;
    for(uint step=0u;step<4096u;++step){
        res.w=step;
        if(v.x<0||v.y<0||v.z<0||v.x>=side||v.y>=side||v.z>=side||t>r.dir.w)break;
        uint node=0u,lvl=0u;bool hit=false;uint value=0u;
        for(uint l=0u;l<L;++l){
            uint sh=L-1u-l;
            uint c=(uint(v.x>>int(sh))&1u)|((uint(v.y>>int(sh))&1u)<<1u)|((uint(v.z>>int(sh))&1u)<<2u);
            uint w=nodes[node],mask=w&0xffu;
            if((mask&(1u<<c))==0u){lvl=l+1u;break;}
            uint idx=(w>>8u)+rankOf(mask,c);
            if(l+1u==L){hit=true;value=vals[idx];break;}
            node=idx;
        }
        if(hit){res=uvec4(uint(v.x)|(uint(v.y)<<10u)|(uint(v.z)<<20u),value,floatBitsToUint(t),step);break;}
        int size=1<<int(L-lvl);
        ivec3 lo=ivec3(v.x&~(size-1),v.y&~(size-1),v.z&~(size-1));
        float best=3.4e38;int ex=0;
        for(int a=0;a<3;++a){
            if(d[a]==0.0)continue;
            float bound=float(d[a]>0.0?lo[a]+size:lo[a]);
            float ta=(bound-o[a])/d[a];
            if(ta<best){best=ta;ex=a;}
        }
        t=max(t,best);
        for(int a=0;a<3;++a){
            if(a==ex){v[a]=d[a]>0.0?lo[a]+size:lo[a]-1;continue;}
            int c=int(floor(o[a]+d[a]*t));
            v[a]=clamp(c,lo[a],lo[a]+size-1);
        }
    }
    rays_out[i]=res;
)S";
inline std::string source(bool metal){
    std::string decl=kDecl;
    if(metal)decl=gpu_radix_detail::replaceAll(decl,"uint(bitCount(","uint(popcount(");
    return gpuKernelSource(metal,{{"uint","nodes"},{"uint","vals"},{"Ray","rays"},{"uvec4","rays_out",false}},"uvec4 info;",decl,kBody);
}
} // namespace gpu_svo_detail

inline SvoHit decodeGpuSvoHit(const std::array<uint32_t,4>& r){
    SvoHit h;
    if(r[0]==~0u)return h;
    h.hit=true;h.voxel={r[0]&1023u,(r[0]>>10)&1023u,(r[0]>>20)&1023u};h.value=r[1];
    std::memcpy(&h.t,&r[2],4);
    return h;
}

class GpuSparseVoxelOctree {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,4);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_svo_detail::source(true),gpu_svo_detail::source(false),4}},"SPATIUM GPU sparse voxel octree");
    }
    bool raycast(gfx::Device& d,gfx::BufferHandle nodes,gfx::BufferHandle values,gfx::BufferHandle rays,gfx::BufferHandle out,const GpuSvoParams& p){
        if(!set_.ready(d)||!d.frameSerial()||!p.info[0]||!p.info[1]||p.info[1]>SparseVoxelOctree::kMaxLevels||!p.info[2]||
           !gpuBuffersDistinct({nodes,values,rays,out}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,nodes,size_t(p.info[2])*4)||!bufferFits(d,values,size_t(std::max(p.info[3],1u))*4)||
           !bufferFits(d,rays,size_t(p.info[0])*sizeof(GpuSvoRay))||!bufferFits(d,out,size_t(p.info[0])*16))return false;
        return set_.encode(d,0,{nodes,values,rays,out},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
