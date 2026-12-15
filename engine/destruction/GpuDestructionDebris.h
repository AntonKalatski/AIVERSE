#pragma once
// SHATTER D4: GPU twin of the deterministic debris tick (engine/destruction/Debris.h: integrate, contact, apply) on
// Metal, Vulkan and GLES 3.1 compute from one shader body per phase. One thread per body per phase, pure 32-bit integer arithmetic (signed division
// truncates toward zero and `&` is two's complement on every backend), so each step is bit-identical to
// debrisTickReference in both numeric modes (catalog check BitExact).
#include "engine/destruction/Debris.h"
#include "engine/gfx/MetalShaderSource.h"
#include "engine/spatial/GpuQuery.h"
#include <array>
#include <string>

namespace aiverse::destruction {

namespace gpu_debris_detail {
// Shared helpers (same expressions as Debris.h: debrisIsqrt, debrisRotate, debrisExtent).
inline constexpr char kFuncs[] = R"S(
uint dIsqrt(uint n){uint r=0u,b=1073741824u;while(b>n)b>>=2;while(b!=0u){if(n>=r+b){n-=r+b;r=(r>>1)+b;}else r>>=1;b>>=2;}return r;}
ivec4 dRotate(ivec4 q,ivec4 w){
    int dx=(w.x*q.w+w.y*q.z-w.z*q.y)>>15,dy=(-w.x*q.z+w.y*q.w+w.z*q.x)>>15;
    int dz=(w.x*q.y-w.y*q.x+w.z*q.w)>>15,dw=(-w.x*q.x-w.y*q.y-w.z*q.z)>>15;
    q+=ivec4(dx,dy,dz,dw);
    uint l=dIsqrt(uint(q.x*q.x)+uint(q.y*q.y)+uint(q.z*q.z)+uint(q.w*q.w));
    if(l==0u)return ivec4(0,0,0,16384);
    int L=int(l);
    return ivec4((q.x*16384)/L,(q.y*16384)/L,(q.z*16384)/L,(q.w*16384)/L);
}
int dRow(int a,int b,int c,ivec4 h){
    a=abs(a);b=abs(b);c=abs(c);
    return a*(h.x>>14)+((a*(h.x&16383))>>14)+b*(h.y>>14)+((b*(h.y&16383))>>14)+c*(h.z>>14)+((c*(h.z&16383))>>14);
}
ivec4 dTopple(ivec4 q,ivec4 h,ivec4 spin,int rate){
    if(rate<=0)return ivec4(spin.xyz,1);
    int a=0;
    if(h.y<h[a])a=1;
    if(h.z<h[a])a=2;
    int xx=(q.x*q.x)>>14,yy=(q.y*q.y)>>14,zz=(q.z*q.z)>>14,xy=(q.x*q.y)>>14,xz=(q.x*q.z)>>14;
    int yz=(q.y*q.z)>>14,xw=(q.x*q.w)>>14,yw=(q.y*q.w)>>14,zw=(q.z*q.w)>>14;
    ivec3 r0=ivec3(16384-2*(yy+zz),2*(xy-zw),2*(xz+yw)),r1=ivec3(2*(xy+zw),16384-2*(xx+zz),2*(yz-xw));
    ivec3 r2=ivec3(2*(xz-yw),2*(yz+xw),16384-2*(xx+yy));
    int ux=r0[a],uy=r1[a],uz=r2[a];
    if(abs(uy)>=16220)return ivec4(spin.xyz,1);
    int s=uy>=0?1:-1;
    return ivec4((-s*uz*rate)/16384,0,(s*ux*rate)/16384,0);
}
ivec4 dExtent(ivec4 q,ivec4 h){
    int xx=(q.x*q.x)>>14,yy=(q.y*q.y)>>14,zz=(q.z*q.z)>>14,xy=(q.x*q.y)>>14,xz=(q.x*q.z)>>14;
    int yz=(q.y*q.z)>>14,xw=(q.x*q.w)>>14,yw=(q.y*q.w)>>14,zw=(q.z*q.w)>>14;
    return ivec4(dRow(16384-2*(yy+zz),2*(xy-zw),2*(xz+yw),h),dRow(2*(xy+zw),16384-2*(xx+zz),2*(yz-xw),h),
                 dRow(2*(xz-yw),2*(yz+xw),16384-2*(xx+yy),h),0);
}
)S";
// Phase 1: bodies (binding 0, 4 x int4 per body), spins (binding 1, 3 x int4 per body).
inline constexpr char kIntegrate[] = R"S(
    if(i>=uint(p.limits.z))return;
    ivec4 pos=bodies[i*4u],sub=bodies[i*4u+1u],vel=bodies[i*4u+2u],half_=bodies[i*4u+3u];
    ivec4 rot=spins[i*3u],spin=spins[i*3u+1u];
    int flags=pos.w;
    if((flags&2)!=0)return;
    if(sub.w>=p.limits.y){bodies[i*4u]=ivec4(pos.xyz,flags|2);return;}
    sub.w+=1;
    ivec4 ext;
    if((flags&1)!=0){
        ext=dExtent(rot,half_);
    }else{
        vel.y-=p.motion.x;
        vel.xyz=clamp(vel.xyz,ivec3(-4194304),ivec3(4194304));
        ivec3 t=sub.xyz+vel.xyz;
        ivec3 r=t&ivec3(255);
        pos.xyz+=(t-r)/ivec3(256);
        sub.xyz=r;
        if((spin.x|spin.y|spin.z)!=0)rot=dRotate(rot,spin);
        ext=dExtent(rot,half_);
        if(pos.y-ext.y<p.motion.y){
            pos.y=p.motion.y+ext.y;
            sub.y=0;
            vel.y=(-vel.y*p.motion.z)/256;
            vel.x=(vel.x*p.motion.w)/256;
            vel.z=(vel.z*p.motion.w)/256;
            spin.xyz=(spin.xyz*p.motion.w)/512;
            ivec4 tp=dTopple(rot,half_,spin,p.shape.x);
            spin=ivec4(tp.xyz,0);
            if(tp.w!=0&&abs(vel.x)+abs(vel.y)+abs(vel.z)<p.limits.x){vel.xyz=ivec3(0);sub.xyz=ivec3(0);spin.xyz=ivec3(0);flags|=1;}
        }
        int lim=1073741824;
        if(pos.x<-lim+ext.x||pos.x>lim-ext.x||pos.y<-lim+ext.y||pos.y>lim-ext.y||
           pos.z<-lim+ext.z||pos.z>lim-ext.z)flags|=2;
    }
    bodies[i*4u]=ivec4(pos.xyz,flags);
    bodies[i*4u+1u]=sub;
    bodies[i*4u+2u]=vel;
    spins[i*3u]=rot;
    spins[i*3u+1u]=spin;
    spins[i*3u+2u]=ext;
)S";
// Phase 2: + statics (binding 2, 2 x int4 per box), contacts (binding 3, 3 x int4 per body, written).
inline constexpr char kContact[] = R"S(
    if(i>=uint(p.limits.z))return;
    ivec4 pos=bodies[i*4u],vel=bodies[i*4u+2u],e=spins[i*3u+2u],spin=spins[i*3u+1u];
    ivec4 push=ivec4(0);
    if((pos.w&3)==0){
        ivec3 up=ivec3(0),down=ivec3(0);
        bool ghost=(pos.w&4)!=0;
        uint n=uint(p.limits.z),m=uint(p.limits.w);
        for(uint j=0u;j<n+m;++j){
            if(j==i)continue;
            ivec4 op,oe,ov=ivec4(0);
            bool moving=false;
            if(j<n){
                op=bodies[j*4u];
                if((op.w&6)!=0)continue;
                oe=spins[j*3u+2u];
                moving=(op.w&1)==0;
                if(moving)ov=bodies[j*4u+2u];
            }else{
                op=statics[(j-n)*2u];
                oe=statics[(j-n)*2u+1u];
            }
            int best=-1,depth=0;
            for(int a=0;a<3;++a){
                int d=pos[a]-op[a],pen=e[a]+oe[a]-abs(d);
                if(pen<0){best=-2;break;}
                if(best<0||pen<depth){best=a;depth=pen;}
            }
            if(best<0)continue;
            if(ghost){if(depth>0)push.w|=4;continue;}
            int sgn=pos[best]!=op[best]?(pos[best]>op[best]?1:-1):(j<n&&i<j?-1:1);  // tie between bodies: the lower index yields
            int amount=moving?(depth+1)/2:depth;
            if(sgn>0)up[best]=max(up[best],amount);else down[best]=max(down[best],amount);
            push.w|=1;
            bool overhang=!moving&&best==1&&sgn>0&&(abs(pos.x-op.x)>oe.x||abs(pos.z-op.z)>oe.z);
            if(!moving&&best==1&&sgn>0&&!overhang)push.w|=2;
            if((vel[best]-ov[best])*sgn<0){
                if(moving){vel[best]=(vel[best]+ov[best])/2;}
                else{
                    vel[best]=(-vel[best]*p.motion.z)/256;
                    for(int a=0;a<3;++a)if(a!=best)vel[a]=(vel[a]*p.motion.w)/256;
                }
            }
            spin.xyz=(spin.xyz*p.motion.w)/512;
            if(overhang){
                int slide=p.motion.x*4;
                int dx=pos.x-op.x,dz=pos.z-op.z;
                if(abs(dx)>oe.x){vel.x=dx>0?max(vel.x,slide):min(vel.x,-slide);spin.z=dx>0?-512:512;}
                if(abs(dz)>oe.z){vel.z=dz>0?max(vel.z,slide):min(vel.z,-slide);spin.x=dz>0?512:-512;}
            }
        }
        push.xyz=up-down;
    }
    contacts[i*3u]=push;
    contacts[i*3u+1u]=vel;
    contacts[i*3u+2u]=spin;
)S";
// Phase 3: bodies, spins, contacts (binding 3).
inline constexpr char kApply[] = R"S(
    if(i>=uint(p.limits.z))return;
    ivec4 c=contacts[i*3u],pos=bodies[i*4u];
    if((pos.w&2)!=0)return;
    if((pos.w&4)!=0){
        if((c.w&4)==0||(pos.w&1)!=0)bodies[i*4u]=ivec4(pos.xyz,pos.w&~4);
        return;
    }
    if((c.w&1)==0||(pos.w&1)!=0)return;
    ivec4 vel=contacts[i*3u+1u],spin=contacts[i*3u+2u],sub=bodies[i*4u+1u];
    pos.xyz+=c.xyz;
    bool lying=true;
    if((c.w&2)!=0){
        ivec4 tp=dTopple(spins[i*3u],bodies[i*4u+3u],spin,p.shape.x);
        spin=ivec4(tp.xyz,0);
        lying=tp.w!=0;
    }
    if((c.w&2)!=0&&lying&&abs(vel.x)+abs(vel.y)+abs(vel.z)<p.limits.x){
        vel=ivec4(0);sub=ivec4(0,0,0,sub.w);spin=ivec4(0);pos.w|=1;
    }
    bodies[i*4u]=pos;
    bodies[i*4u+1u]=sub;
    bodies[i*4u+2u]=vel;
    spins[i*3u+1u]=spin;
)S";

enum Phase { Integrate = 0, Contact = 1, Apply = 2 };
inline std::string source(Phase phase, bool metal) {
    std::string s;
    const char* body = phase == Integrate ? kIntegrate : phase == Contact ? kContact : kApply;
    if (metal) {
        s = AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define ivec4 int4
#define ivec3 int3
struct Params { int4 motion; int4 limits; int4 shape; };
)S");
        s += kFuncs;
        s += "kernel void cs_main(device int4* bodies [[buffer(0)]],device int4* spins [[buffer(1)]],";
        if (phase == Contact) s += "device const int4* statics [[buffer(2)]],";
        if (phase != Integrate) s += "device int4* contacts [[buffer(3)]],";
        s += "constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){\n";
    } else {
        s = R"S(#version 450
layout(local_size_x=64) in;
struct Params { ivec4 motion; ivec4 limits; ivec4 shape; };
layout(std140,binding=8) uniform DebrisUniforms { Params p; };
layout(std430,binding=0) buffer B{ivec4 bodies[];};
layout(std430,binding=1) buffer R{ivec4 spins[];};
)S";
        if (phase == Contact) s += "layout(std430,binding=2) readonly buffer S{ivec4 statics[];};\n";
        if (phase != Integrate) s += "layout(std430,binding=3) buffer C{ivec4 contacts[];};\n";
        s += kFuncs;
        s += "void main(){\n    uint i=gl_GlobalInvocationID.x;\n";
    }
    s += body;
    s += "}\n";
    return s;
}
}  // namespace gpu_debris_detail

class GpuDestructionDebris {
    std::array<gfx::ComputeHandle, 3> kernels_{};
    gfx::BufferHandle noBoxes_{};  // bound as the static boxes when there are none (GLES refuses aliased bindings)
    gfx::Device* owner_ = nullptr;

public:
    GpuDestructionDebris() = default;
    GpuDestructionDebris(const GpuDestructionDebris&) = delete;
    GpuDestructionDebris& operator=(const GpuDestructionDebris&) = delete;
    static bool supported(const gfx::Device& d) {
        return spatial::GpuFlatQuery::supported(d) &&
               (d.info().backend != gfx::Backend::GLES3 || d.supportsGlesComputeResources(4, 0));
    }
    bool initialize(gfx::Device& d) {
        if ((owner_ && owner_ != &d) || !supported(d)) return false;
        if (owner_ == &d && kernels_[0].valid()) return true;
        owner_ = &d;
        constexpr std::uint32_t masks[3] = {3u, 15u, 11u};
        const char* labels[3] = {"SHATTER debris integrate", "SHATTER debris contact", "SHATTER debris apply"};
        for (int k = 0; k < 3; ++k) {
            const auto phase = static_cast<gpu_debris_detail::Phase>(k);
            const auto m = gpu_debris_detail::source(phase, true), g = gpu_debris_detail::source(phase, false);
            kernels_[std::size_t(k)] = spatial::gpu_query_detail::createKernel(d, m.c_str(), g.c_str(), labels[k], masks[k]);
            if (!kernels_[std::size_t(k)].valid()) {
                shutdown(d);
                return false;
            }
        }
        gfx::BufferDesc bd{};
        bd.type = gfx::BufferType::Storage;
        bd.size = sizeof(DebrisStatic) * 2;
        noBoxes_ = d.createBuffer(bd);
        if (!noBoxes_.valid()) {
            shutdown(d);
            return false;
        }
        return true;
    }
    // Encodes `ticks` ticks (three phases each) of debrisTickReference. `bodies`: DebrisState per body, `spins`:
    // DebrisSpin per body (both read and written in place), `statics`: DebrisStatic per box (limits[3] of them; may be
    // an invalid handle when there are none), `contacts`: DebrisContact per body (scratch). Params as validated by
    // validDebrisParams; limits[2] bodies.
    bool step(gfx::Device& d, gfx::BufferHandle bodies, gfx::BufferHandle spins, gfx::BufferHandle statics,
              gfx::BufferHandle contacts, const DebrisParams& params, std::uint32_t ticks = 1) {
        using spatial::gpu_query_detail::bufferFits;
        const auto count = static_cast<std::uint32_t>(params.limits[2]);
        const auto boxes = static_cast<std::uint32_t>(params.limits[3]);
        if (owner_ != &d || !d.frameSerial() || !kernels_[0].valid() || !validDebrisParams(params) || !count ||
            !bufferFits(d, bodies, std::size_t(count) * sizeof(DebrisState)) ||
            !bufferFits(d, spins, std::size_t(count) * sizeof(DebrisSpin)) ||
            !bufferFits(d, contacts, std::size_t(count) * sizeof(DebrisContact)) ||
            (boxes && !bufferFits(d, statics, std::size_t(boxes) * sizeof(DebrisStatic))))
            return false;
        const gfx::BufferHandle box = boxes ? statics : noBoxes_;  // bound but never read when there are no boxes
        for (std::uint32_t t = 0; t < ticks; ++t)
            for (int k = 0; k < 3; ++k) {
                if (!d.beginCompute(kernels_[std::size_t(k)])) return false;
                d.setComputeBuffer(0, bodies);
                d.setComputeBuffer(1, spins);
                if (k == 1) d.setComputeBuffer(2, box);
                if (k != 0) d.setComputeBuffer(3, contacts);
                d.setComputeUniforms(&params, sizeof params);
                const bool ok = d.dispatchChecked(count);
                d.endCompute();
                if (!ok) return false;
            }
        return true;
    }
    void shutdown(gfx::Device& d) {
        if (owner_ != &d) return;
        for (auto& k : kernels_)
            if (k.valid()) d.destroyCompute(k);
        kernels_ = {};
        if (noBoxes_.valid()) d.destroyBuffer(noBoxes_);
        noBoxes_ = {};
        owner_ = nullptr;
    }
};

}  // namespace aiverse::destruction
