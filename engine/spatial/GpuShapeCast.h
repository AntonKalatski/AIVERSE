#pragma once
#include "GpuComputeKernel.h"
#include "ShapeCast.h"

namespace aiverse::spatial {

// GPU twin of ShapeCast.h (SPATIUM stage 45): one thread per shape walks the
// plain wide BVH packet like GpuRayQuery, with node boxes grown by
// extent+radius, and tests leaf boxes with the exact rounded-box entry of
// shapeCastBox. Output: GpuShapeHit (index ~0 = miss).
// Parity: same float formulas as the CPU reference; hit indices match except
// where two candidates' entry times differ by float rounding, and times agree
// to a few ulps (division and sqrt are not correctly rounded on every GPU).
struct alignas(16) GpuShapeCastParams {
    std::array<uint32_t,4> info{}; // shapes, entries, nodes (incl. directory), roots
};

namespace gpu_shape_detail {
inline constexpr char kDecl[]=R"S(
struct Box { vec4 lo,hi; };
struct WNode { Box bounds; uvec4 info; };
struct Entry { Box bounds; uvec4 info; };
struct Shape { vec4 origin,dir,extent; };
bool slab3(vec3 o,vec3 d,vec3 lo,vec3 hi,float tMin,float tMax,OUT(float) t){
    float near=tMin,far=tMax;
    for(int a=0;a<3;++a){
        if(!(lo[a]<=hi[a]))return false;
        if(d[a]==0.0){if(o[a]<lo[a]||o[a]>hi[a])return false;continue;}
        float t1=(lo[a]-o[a])/d[a],t2=(hi[a]-o[a])/d[a];
        near=max(near,min(t1,t2));far=min(far,max(t1,t2));
    }
    if(!(near<=far))return false;
    t=near;return true;
}
bool sphereEntry(vec3 o,vec3 d,vec3 c,float r,float tMin,float tMax,OUT(float) t){
    float ox=o.x-c.x,oy=o.y-c.y,oz=o.z-c.z;
    float cc=ox*ox+oy*oy+oz*oz-r*r;
    if(cc<=0.0){t=tMin;return true;}
    float a=d.x*d.x+d.y*d.y+d.z*d.z;
    if(!(a>0.0))return false;
    float b=ox*d.x+oy*d.y+oz*d.z;
    if(b>=0.0)return false;
    float disc=b*b-a*cc;
    if(disc<0.0)return false;
    float e=(-b-sqrt(disc))/a;
    if(!(e<=tMax))return false;
    t=max(e,tMin);return true;
}
bool cylinderEntry(vec3 o,vec3 d,int axis,float pb,float pc,float lo,float hi,float r,float tMin,float tMax,OUT(float) t){
    int b=(axis+1)%3,c=(axis+2)%3;
    float ob=o[b]-pb,oc=o[c]-pc;
    float cc=ob*ob+oc*oc-r*r;
    if(cc<=0.0){
        if(o[axis]>=lo&&o[axis]<=hi){t=tMin;return true;}
        return false;
    }
    float a=d[b]*d[b]+d[c]*d[c];
    if(!(a>0.0))return false;
    float bb=ob*d[b]+oc*d[c];
    if(bb>=0.0)return false;
    float disc=bb*bb-a*cc;
    if(disc<0.0)return false;
    float e=(-bb-sqrt(disc))/a;
    if(!(e<=tMax))return false;
    float te=max(e,tMin);
    float x=o[axis]+d[axis]*te;
    if(x<lo||x>hi)return false;
    t=te;return true;
}
bool castBox(Shape s,Box bx,float limit,OUT(float) t){
    vec3 o=s.origin.xyz,d=s.dir.xyz;
    float r=s.extent.w,tMin=s.origin.w;
    vec3 lo,hi;
    for(int a=0;a<3;++a){
        if(!(bx.lo[a]<=bx.hi[a]))return false;
        lo[a]=bx.lo[a]-s.extent[a];hi[a]=bx.hi[a]+s.extent[a];
    }
    bool hit=false;float best=limit;float te=0.0;
    for(int a=0;a<3;++a){
        vec3 l=lo,h=hi;l[a]-=r;h[a]+=r;
        if(slab3(o,d,l,h,tMin,best,te)&&te<=best){best=te;hit=true;}
    }
    if(r>0.0){
        for(int a=0;a<3;++a){
            int bA=(a+1)%3,cA=(a+2)%3;
            for(int k=0;k<4;++k){
                float pb=(k&1)!=0?hi[bA]:lo[bA],pc=(k&2)!=0?hi[cA]:lo[cA];
                if(cylinderEntry(o,d,a,pb,pc,lo[a],hi[a],r,tMin,best,te)&&te<=best){best=te;hit=true;}
            }
        }
        for(int k=0;k<8;++k){
            vec3 c=vec3((k&1)!=0?hi.x:lo.x,(k&2)!=0?hi.y:lo.y,(k&4)!=0?hi.z:lo.z);
            if(sphereEntry(o,d,c,r,tMin,best,te)&&te<=best){best=te;hit=true;}
        }
    }
    if(!hit)return false;
    t=best;return true;
}
)S";
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    Shape s=shapes[i];
    uint best=0xffffffffu;
    float bestT=s.dir.w;
    bool valid=s.origin.w<=s.dir.w&&s.extent.x>=0.0&&s.extent.y>=0.0&&s.extent.z>=0.0&&s.extent.w>=0.0;
    vec3 grow=s.extent.xyz+vec3(s.extent.w,s.extent.w,s.extent.w);
    for(uint root=0u;valid&&root<p.info.w;++root){
        WNode top=nodes[root];
        uint at=top.info.x,end=top.info.z;
        if(at<p.info.w||at>=end||end>p.info.z)continue;
        for(uint step=0u;step<127u&&at<end;++step){
            WNode n=nodes[at];
            float t=0.0;
            if(n.info.w==0u&&!slab3(s.origin.xyz,s.dir.xyz,n.bounds.lo.xyz-grow,n.bounds.hi.xyz+grow,s.origin.w,bestT,t)){at=n.info.z;continue;}
            if(n.info.y==0u){++at;continue;}
            for(uint j=0u;j<n.info.y;++j){
                uint e=n.info.x+j;
                if(e>=p.info.y)break;
                Entry en=entries[e];
                if(castBox(s,en.bounds,bestT,t)&&(best==0xffffffffu||t<bestT||(t==bestT&&en.info.x<best))){best=en.info.x;bestT=t;}
            }
            at=n.info.z;
        }
    }
    hits[i]=uvec2(best,best==0xffffffffu?0u:floatBitsToUint(bestT));
)S";
inline std::string source(bool metal){
    return gpuKernelSource(metal,{{"WNode","nodes"},{"Entry","entries"},{"Shape","shapes"},{"uvec2","hits",false}},
                           "uvec4 info;",kDecl,kBody);
}
} // namespace gpu_shape_detail

class GpuShapeCast {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,4);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_shape_detail::source(true),gpu_shape_detail::source(false),4}},"SPATIUM GPU shape cast");
    }
    // nodes/entries: plain wide BVH packet; shapes: GpuShape; hits: GpuShapeHit.
    bool dispatch(gfx::Device& d,gfx::BufferHandle nodes,gfx::BufferHandle entries,gfx::BufferHandle shapes,
                  gfx::BufferHandle hits,const GpuShapeCastParams& p){
        if(!set_.ready(d)||!d.frameSerial()||!p.info[0]||!p.info[1]||!p.info[3]||p.info[2]<2*p.info[3])return false;
        if(!gpuBuffersDistinct({nodes,entries,shapes,hits}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,nodes,size_t(p.info[2])*sizeof(GpuWideNode))||!bufferFits(d,entries,size_t(p.info[1])*sizeof(GpuGridEntry))||
           !bufferFits(d,shapes,size_t(p.info[0])*sizeof(GpuShape))||!bufferFits(d,hits,size_t(p.info[0])*sizeof(GpuShapeHit)))return false;
        return set_.encode(d,0,{nodes,entries,shapes,hits},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
