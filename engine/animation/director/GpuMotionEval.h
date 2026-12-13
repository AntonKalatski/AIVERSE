#pragma once
// Motion Director — GPU twin of the built-in provider's per-frame pose evaluation (StubMotionProvider.h
// evaluateStubFrame): reference clips, key-pose overrides and blend, root, then effectors (pelvis translation, two-bone
// IK keeping the bend plane, end rotation) with forward kinematics between steps. Vulkan / GLES 3.1 / Metal from one
// kernel body; one thread per frame. The sequential control values (clip phases, path distance, key-pose choice,
// effector targets) come from StubMotionProvider::plan() on the CPU and are packed per frame.
//
// Check: Tolerance. The output is a presentation clip (float), never simulation state. Differences come from the GPU
// math library (acos, sin, sqrt), fused multiply-add and the full forward-kinematics pass the kernel runs where the CPU
// refreshes a subtree. Stated bounds, checked by tests/render/motion_director_gpu_fixture.h: local translations
// <= 1e-4 m, local rotations <= 0.02 deg, scales <= 1e-5. Morph weights are not evaluated (clips bake TRS only).
// Large clips are dispatched in chunks of at most kMaxGpuQueryEntries frames.
#include "StubMotionProvider.h"
#include "engine/spatial/GpuComputeKernel.h"
#include <array>
#include <string>
#include <vector>

namespace aiverse::animation::director {

using GpuMotionVec4 = std::array<float, 4>;
using GpuMotionUVec4 = std::array<uint32_t, 4>;

struct alignas(16) GpuMotionParams {
    GpuMotionUVec4 info{};     // first frame, frame count in this dispatch, total frames, node count
    GpuMotionUVec4 counts{};   // clips, effectors, plan stride (vec4 per frame), root bone + 1 (0: none)
    GpuMotionUVec4 off{};      // meta offsets: order, clips, channels, key poses
    GpuMotionUVec4 off2{};     // meta offsets: overrides, effectors; root enabled; unused
};
static_assert(sizeof(GpuMotionParams) == 64);

// Packed plan (CPU side). Buffer element counts: meta (uvec4), data (float), plan (vec4); outputs
// pose / world = frames * nodes * 3 vec4 each.
struct GpuMotionPack {
    std::vector<GpuMotionUVec4> meta;
    std::vector<float> data;
    std::vector<GpuMotionVec4> plan;
    GpuMotionParams params;
    uint32_t frames = 0, nodes = 0;
    std::string error;   // empty when the plan fits the kernel
};

inline constexpr uint32_t kGpuMotionMaxNodes = 1024;

inline GpuMotionPack gpuPackMotionPlan(const StubPlan& plan) {
    GpuMotionPack pk;
    const render::Model& m = *plan.model;
    const uint32_t n = uint32_t(m.nodes.size()), clips = uint32_t(plan.clips.size()), effectors = uint32_t(plan.effectors.size());
    if (!n || n > kGpuMotionMaxNodes) { pk.error = "skeleton node count outside 1.." + std::to_string(kGpuMotionMaxNodes); return pk; }
    if (plan.frames.empty()) { pk.error = "plan has no frames"; return pk; }
    auto& meta = pk.meta;
    auto& data = pk.data;
    auto pushNode = [&](const render::NodePose& p) {
        data.insert(data.end(), {p.t.x, p.t.y, p.t.z, p.r.x, p.r.y, p.r.z, p.r.w, p.s.x, p.s.y, p.s.z});
    };
    for (uint32_t i = 0; i < n; ++i) { meta.push_back({uint32_t(m.nodes[i].parent + 1), 0, 0, 0}); pushNode(plan.bind[i]); }
    const uint32_t orderBase = uint32_t(meta.size());
    for (int o : m.order) meta.push_back({uint32_t(o), 0, 0, 0});
    // Clips: header per clip, then two entries per channel (translation, rotation and scale channels only).
    const uint32_t clipBase = uint32_t(meta.size());
    meta.resize(meta.size() + clips);
    std::vector<std::pair<const render::AnimChannel*, uint32_t>> channels;   // channel, clip
    for (uint32_t c = 0; c < clips; ++c) {
        uint32_t count = 0;
        const uint32_t first = uint32_t(channels.size());
        for (const auto& ch : plan.clips[c]->channels) {
            if (ch.node < 0 || uint32_t(ch.node) >= n || ch.times.empty() || ch.path == render::AnimChannel::Weights) continue;
            channels.push_back({&ch, c});
            ++count;
        }
        meta[clipBase + c] = {first, count, 0, 0};
    }
    const uint32_t chanBase = uint32_t(meta.size());
    for (const auto& [ch, clip] : channels) {
        const uint32_t comps = ch->path == render::AnimChannel::Rotation ? 4u : 3u;
        const bool cubic = ch->interp == render::AnimChannel::CubicSpline;
        const uint32_t stride = comps * (cubic ? 3u : 1u), keys = uint32_t(ch->times.size());
        if (ch->values.size() < size_t(stride) * keys) { pk.error = "clip channel has fewer values than keys"; return pk; }
        const uint32_t timeOff = uint32_t(data.size());
        data.insert(data.end(), ch->times.begin(), ch->times.end());
        const uint32_t valueOff = uint32_t(data.size());
        data.insert(data.end(), ch->values.begin(), ch->values.begin() + std::ptrdiff_t(size_t(stride) * keys));
        meta.push_back({uint32_t(ch->node), uint32_t(ch->path), uint32_t(ch->interp), keys});
        meta.push_back({timeOff, valueOff, stride, cubic ? comps : 0u});
    }
    const uint32_t kpBase = uint32_t(meta.size());
    meta.resize(meta.size() + plan.keyPoses.size());
    std::vector<GpuMotionUVec4> overrides;
    for (size_t k = 0; k < plan.keyPoses.size(); ++k) {
        meta[kpBase + k] = {uint32_t(overrides.size()), uint32_t(plan.keyPoses[k].size()), 0, 0};
        for (const auto& o : plan.keyPoses[k]) {
            overrides.push_back({uint32_t(o.node), uint32_t(o.mask), uint32_t(data.size()), 0});
            pushNode(o.value);
        }
    }
    const uint32_t ovBase = uint32_t(meta.size());
    meta.insert(meta.end(), overrides.begin(), overrides.end());
    const uint32_t effBase = uint32_t(meta.size());
    for (const auto& e : plan.effectors)
        meta.push_back({uint32_t(e.bone), uint32_t(std::max(e.mid, 0)), uint32_t(std::max(e.top, 0)), uint32_t(e.mode)});
    meta.push_back({});   // never empty

    const uint32_t stride = 2 + clips + 3 * effectors;
    for (const auto& fr : plan.frames) {
        pk.plan.push_back({float(fr.keyA), float(fr.keyB), fr.alpha, 0.f});
        pk.plan.push_back({fr.root.position.x, fr.root.position.y, fr.root.position.z, fr.root.yaw});
        for (uint32_t c = 0; c < clips; ++c) pk.plan.push_back({fr.clipTime[c], fr.clipWeight[c], 0.f, 0.f});
        for (uint32_t e = 0; e < effectors; ++e) {
            const auto& t = fr.targets[e];
            pk.plan.push_back({t.position.x, t.position.y, t.position.z, t.weight});
            pk.plan.push_back({t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w});
            pk.plan.push_back({t.rotate ? 1.f : 0.f, 0.f, 0.f, 0.f});
        }
    }
    if (data.empty()) data.push_back(0.f);
    pk.frames = uint32_t(plan.frames.size());
    pk.nodes = n;
    pk.params.info = {0, 0, pk.frames, n};
    pk.params.counts = {clips, effectors, stride, plan.rootBone >= 0 ? uint32_t(plan.rootBone + 1) : 0u};
    pk.params.off = {orderBase, clipBase, chanBase, kpBase};
    pk.params.off2 = {ovBase, effBase, plan.rootEnabled ? 1u : 0u, 0};
    return pk;
}

// Kernel output (pose buffer, frames * nodes * 3 vec4: translation, rotation, scale) back to poses.
inline void gpuUnpackMotionPoses(const std::vector<GpuMotionVec4>& v, uint32_t frames, uint32_t nodes, std::vector<render::Pose>& out) {
    out.assign(frames, render::Pose(nodes));
    for (uint32_t f = 0; f < frames; ++f)
        for (uint32_t n = 0; n < nodes; ++n) {
            const size_t b = (size_t(f) * nodes + n) * 3;
            auto& p = out[f][n];
            p.t = {v[b][0], v[b][1], v[b][2]};
            p.r = {v[b + 1][0], v[b + 1][1], v[b + 1][2], v[b + 1][3]};
            p.s = {v[b + 2][0], v[b + 2][1], v[b + 2][2]};
        }
}

namespace gpu_motion_detail {

// Pure helpers mirroring render::quat / mat4 (affine rows r0..r2 = row i: m(i,0..3)).
inline constexpr char kMath[] = R"S(
vec4 qmul(vec4 a,vec4 b){
    return vec4(a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
                a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z);
}
vec4 qconj(vec4 q){return vec4(-q.x,-q.y,-q.z,q.w);}
vec3 qrot(vec4 q,vec3 v){vec3 u=q.xyz;vec3 t=cross(u,v)*2.0;return v+t*q.w+cross(u,t);}
vec4 qnorm(vec4 q){float l=sqrt(dot(q,q));return l>1e-8?vec4(q.x/l,q.y/l,q.z/l,q.w/l):vec4(0.0,0.0,0.0,1.0);}
vec3 vnorm(vec3 a){float l=length(a);return l>1e-8?a*(1.0/l):vec3(0.0,1.0,0.0);}
vec4 qnlerp(vec4 a,vec4 b,float t){if(dot(a,b)<0.0)b=-b;return qnorm(a+(b-a)*t);}
vec4 qslerp(vec4 a,vec4 b,float t){
    float d=dot(a,b);
    if(d<0.0){b=-b;d=-d;}
    if(d>0.9995)return qnlerp(a,b,t);
    float th=acos(d);float s=sin(th);
    float wa=sin((1.0-t)*th)/s;float wb=sin(t*th)/s;
    return a*wa+b*wb;
}
vec4 qaxis(vec3 axis,float a){vec3 n=vnorm(axis);float s=sin(a*0.5);return vec4(n*s,cos(a*0.5));}
vec4 qbetween(vec3 from,vec3 to){
    from=vnorm(from);to=vnorm(to);
    float d=clamp(dot(from,to),-1.0,1.0);
    if(d< -0.99999){
        vec3 ax=abs(from.y)<0.9?vec3(0.0,1.0,0.0):vec3(1.0,0.0,0.0);
        return qaxis(vnorm(cross(from,ax)),3.14159265358979);
    }
    vec3 ax=cross(from,to);
    return qnorm(vec4(ax,1.0+d));
}
void trsRows(vec3 t,vec4 q,vec3 s,OUT(vec4) r0,OUT(vec4) r1,OUT(vec4) r2){
    float xx=q.x*q.x;float yy=q.y*q.y;float zz=q.z*q.z;float xy=q.x*q.y;float xz=q.x*q.z;float yz=q.y*q.z;
    float wx=q.w*q.x;float wy=q.w*q.y;float wz=q.w*q.z;
    r0=vec4((1.0-2.0*(yy+zz))*s.x,(2.0*(xy-wz))*s.y,(2.0*(xz+wy))*s.z,t.x);
    r1=vec4((2.0*(xy+wz))*s.x,(1.0-2.0*(xx+zz))*s.y,(2.0*(yz-wx))*s.z,t.y);
    r2=vec4((2.0*(xz-wy))*s.x,(2.0*(yz+wx))*s.y,(1.0-2.0*(xx+yy))*s.z,t.z);
}
vec4 mulRow(vec4 a,vec4 b0,vec4 b1,vec4 b2){
    return vec4(a.x*b0.x+a.y*b1.x+a.z*b2.x,a.x*b0.y+a.y*b1.y+a.z*b2.y,a.x*b0.z+a.y*b1.z+a.z*b2.z,a.x*b0.w+a.y*b1.w+a.z*b2.w+a.w);
}
vec4 rotOfRows(vec4 r0,vec4 r1,vec4 r2){
    vec3 c0=vnorm(vec3(r0.x,r1.x,r2.x));vec3 c1=vnorm(vec3(r0.y,r1.y,r2.y));vec3 c2=vnorm(vec3(r0.z,r1.z,r2.z));
    float tr=c0.x+c1.y+c2.z;
    vec4 q;
    if(tr>0.0){float k=sqrt(tr+1.0)*2.0;q=vec4((c1.z-c2.y)/k,(c2.x-c0.z)/k,(c0.y-c1.x)/k,k/4.0);}
    else if(c0.x>c1.y&&c0.x>c2.z){float k=sqrt(1.0+c0.x-c1.y-c2.z)*2.0;q=vec4(k/4.0,(c1.x+c0.y)/k,(c2.x+c0.z)/k,(c1.z-c2.y)/k);}
    else if(c1.y>c2.z){float k=sqrt(1.0+c1.y-c0.x-c2.z)*2.0;q=vec4((c1.x+c0.y)/k,k/4.0,(c2.y+c1.z)/k,(c2.x-c0.z)/k);}
    else{float k=sqrt(1.0+c2.z-c0.x-c1.y)*2.0;q=vec4((c2.x+c0.z)/k,(c2.y+c1.z)/k,k/4.0,(c0.y-c1.x)/k);}
    return qnorm(q);
}
#define PT(n) pose[PB+(n)*3u].xyz
#define PR(n) pose[PB+(n)*3u+1u]
#define PS(n) pose[PB+(n)*3u+2u].xyz
#define SETT(n,v) pose[PB+(n)*3u]=vec4((v),0.0)
#define SETR(n,v) pose[PB+(n)*3u+1u]=(v)
#define SETS(n,v) pose[PB+(n)*3u+2u]=vec4((v),0.0)
#define WPOS(n) vec3(world[WB+(n)*3u].w,world[WB+(n)*3u+1u].w,world[WB+(n)*3u+2u].w)
#define WROT(n) rotOfRows(world[WB+(n)*3u],world[WB+(n)*3u+1u],world[WB+(n)*3u+2u])
#define FK() for(uint k_=0u;k_<NN;++k_){ uint n_=meta[p.off.x+k_].x; int par_=int(meta[n_].x)-1; \
    vec4 a0_;vec4 a1_;vec4 a2_; trsRows(PT(n_),PR(n_),PS(n_),a0_,a1_,a2_); \
    if(par_>=0){ uint q_=WB+uint(par_)*3u; vec4 b0_=a0_;vec4 b1_=a1_;vec4 b2_=a2_; \
        a0_=mulRow(world[q_],b0_,b1_,b2_);a1_=mulRow(world[q_+1u],b0_,b1_,b2_);a2_=mulRow(world[q_+2u],b0_,b1_,b2_);} \
    world[WB+n_*3u]=a0_;world[WB+n_*3u+1u]=a1_;world[WB+n_*3u+2u]=a2_; }
#define VAL(base,k,cm) vec4(fd[(base)+(k)*stride],fd[(base)+(k)*stride+1u],fd[(base)+(k)*stride+2u],(cm)==4u?fd[(base)+(k)*stride+3u]:0.0)
)S";

inline constexpr char kBody[] = R"S(
    if(i>=p.info.y)return;
    uint f=p.info.x+i;
    if(f>=p.info.z)return;
    uint NN=p.info.w;
    uint PB=f*NN*3u;
    uint WB=PB;
    uint NC=p.counts.x;uint NE=p.counts.y;
    uint FP=f*p.counts.z;
    // bind pose
    for(uint n=0u;n<NN;++n){
        uint b=n*10u;
        SETT(n,vec3(fd[b],fd[b+1u],fd[b+2u]));
        SETR(n,vec4(fd[b+3u],fd[b+4u],fd[b+5u],fd[b+6u]));
        SETS(n,vec3(fd[b+7u],fd[b+8u],fd[b+9u]));
    }
    // 1. reference clips
    for(uint c=0u;c<NC;++c){
        vec4 cu=plan[FP+2u+c];
        if(cu.y<=0.0)continue;
        float ct=cu.x;float w=cu.y;
        uvec4 cl=meta[p.off.y+c];
        for(uint h=0u;h<cl.y;++h){
            uint ci=p.off.z+(cl.x+h)*2u;
            uvec4 ca=meta[ci];uvec4 cb=meta[ci+1u];
            uint node=ca.x;uint path=ca.y;uint interp=ca.z;uint nk=ca.w;
            if(nk==0u||path>2u||node>=NN)continue;
            uint cm=path==1u?4u:3u;
            uint stride=cb.z;uint vb=cb.y+cb.w;
            vec4 v;
            if(ct<=fd[cb.x]||nk==1u){v=VAL(vb,0u,cm);}
            else if(ct>=fd[cb.x+nk-1u]){v=VAL(vb,nk-1u,cm);}
            else{
                uint lo=0u;uint hi=nk;
                while(lo<hi){uint mid=(lo+hi)/2u;if(ct<fd[cb.x+mid])hi=mid;else lo=mid+1u;}
                uint k=lo-1u;
                float t0=fd[cb.x+k];float t1=fd[cb.x+k+1u];float dt=t1-t0;
                float u=dt>0.0?(ct-t0)/dt:0.0;
                vec4 a=VAL(vb,k,cm);vec4 b=VAL(vb,k+1u,cm);
                if(interp==0u)v=a;
                else if(interp==2u){
                    float u2=u*u;float u3=u2*u;
                    float h00=2.0*u3-3.0*u2+1.0;float h10=u3-2.0*u2+u;float h01=-2.0*u3+3.0*u2;float h11=u3-u2;
                    vec4 m0=VAL(cb.y+2u*cm,k,cm)*dt;vec4 m1=VAL(cb.y,k+1u,cm)*dt;
                    v=h00*a+h10*m0+h01*b+h11*m1;
                    if(path==1u)v=qnorm(v);
                }
                else if(path==1u)v=qnlerp(a,b,u);
                else v=a+(b-a)*u;
            }
            if(path==0u){vec3 cur=PT(node);SETT(node,w>=1.0?v.xyz:cur+(v.xyz-cur)*w);}
            else if(path==2u){vec3 cur=PS(node);SETS(node,w>=1.0?v.xyz:cur+(v.xyz-cur)*w);}
            else{vec4 cur=PR(node);SETR(node,w>=1.0?v:qnlerp(cur,v,w));}
        }
    }
    // 2. key poses: overrides of A (and B), blended
    vec4 kp=plan[FP];
    int ka=int(kp.x);int kb=int(kp.y);float al=kp.z;
    if(ka>=0){
        bool single=ka==kb||al<=0.0;
        uvec4 ha=meta[p.off.w+uint(ka)];
        uvec4 hb=meta[p.off.w+uint(max(kb,0))];
        for(uint n=0u;n<NN;++n){
            vec3 ta=PT(n);vec4 ra=PR(n);vec3 sa=PS(n);
            vec3 tb=ta;vec4 rb=ra;vec3 sb=sa;
            for(uint o=0u;o<ha.y;++o){
                uvec4 ov=meta[p.off2.x+ha.x+o];
                if(ov.x!=n)continue;
                uint d=ov.z;
                if((ov.y&1u)!=0u)ta=vec3(fd[d],fd[d+1u],fd[d+2u]);
                if((ov.y&2u)!=0u)ra=vec4(fd[d+3u],fd[d+4u],fd[d+5u],fd[d+6u]);
                if((ov.y&4u)!=0u)sa=vec3(fd[d+7u],fd[d+8u],fd[d+9u]);
            }
            if(single){SETT(n,ta);SETR(n,ra);SETS(n,sa);continue;}
            for(uint o=0u;o<hb.y;++o){
                uvec4 ov=meta[p.off2.x+hb.x+o];
                if(ov.x!=n)continue;
                uint d=ov.z;
                if((ov.y&1u)!=0u)tb=vec3(fd[d],fd[d+1u],fd[d+2u]);
                if((ov.y&2u)!=0u)rb=vec4(fd[d+3u],fd[d+4u],fd[d+5u],fd[d+6u]);
                if((ov.y&4u)!=0u)sb=vec3(fd[d+7u],fd[d+8u],fd[d+9u]);
            }
            SETT(n,ta+(tb-ta)*al);SETR(n,qslerp(ra,rb,al));SETS(n,sa+(sb-sa)*al);
        }
    }
    // 3. root
    if(p.off2.z!=0u&&p.counts.w>0u){
        uint rn=p.counts.w-1u;
        vec4 rt=plan[FP+1u];
        uint b=rn*10u;
        vec3 cur=PT(rn);
        SETT(rn,vec3(fd[b]+rt.x,cur.y+rt.y,fd[b+2u]+rt.z));
        SETR(rn,qnorm(qmul(qaxis(vec3(0.0,1.0,0.0),rt.w),PR(rn))));
    }
    // 4. effectors
    FK();
    for(uint e=0u;e<NE;++e){
        uvec4 ef=meta[p.off2.y+e];
        uint eb=FP+2u+NC+e*3u;
        vec4 tg=plan[eb];
        if(tg.w<=0.0)continue;
        uint bn=ef.x;
        int par=int(meta[bn].x)-1;
        if(ef.w==0u){
            vec3 delta=(tg.xyz-WPOS(bn))*tg.w;
            vec4 pr=par>=0?WROT(uint(par)):vec4(0.0,0.0,0.0,1.0);
            SETT(bn,PT(bn)+qrot(qconj(pr),delta));
            FK();
        }else if(ef.w==1u){
            uint A=ef.z;uint B=ef.y;
            vec3 target=tg.xyz;
            vec3 pa=WPOS(A);vec3 pb=WPOS(B);vec3 pc=WPOS(bn);
            vec3 pole=pb+(pb-(pa+pc)*0.5);
            float upper=length(pb-pa);float lower=length(pc-pb);
            if(upper>=1e-5&&lower>=1e-5){
                vec3 dir=target-pa;
                if(length(dir)<1e-6)dir=pc-pa;
                if(length(dir)<1e-6)dir=pb-pa;
                dir=vnorm(dir);
                float dist=clamp(length(target-pa),abs(upper-lower)+1e-6,upper+lower-1e-6);
                vec3 bend=pole-pa-dir*dot(pole-pa,dir);
                if(length(bend)<1e-6)bend=pb-pa-dir*dot(pb-pa,dir);
                if(length(bend)<1e-6){vec3 ax=abs(dir.y)<0.9?vec3(0.0,1.0,0.0):vec3(1.0,0.0,0.0);bend=ax-dir*dot(ax,dir);}
                bend=vnorm(bend);
                float along=(upper*upper-lower*lower+dist*dist)/(2.0*dist);
                float height=sqrt(max(0.0,upper*upper-along*along));
                vec3 knee=pa+dir*along+bend*height;vec3 endp=pa+dir*dist;
                vec4 oldA=PR(A);vec4 oldB=PR(B);
                {vec4 g=WROT(A);vec4 dq=qbetween(pb-pa,knee-pa);SETR(A,qnorm(qmul(qmul(qmul(PR(A),qconj(g)),dq),g)));FK();}
                {vec3 pB=WPOS(B);vec3 pC=WPOS(bn);vec4 g=WROT(B);vec4 dq=qbetween(pC-pB,endp-pB);SETR(B,qnorm(qmul(qmul(qmul(PR(B),qconj(g)),dq),g)));FK();}
                float wc=clamp(tg.w,0.0,1.0);
                SETR(A,qnlerp(oldA,PR(A),wc));SETR(B,qnlerp(oldB,PR(B),wc));
                FK();
            }
        }
        if(plan[eb+2u].x>0.0){
            vec4 pr=par>=0?WROT(uint(par)):vec4(0.0,0.0,0.0,1.0);
            SETR(bn,qslerp(PR(bn),qnorm(qmul(qconj(pr),plan[eb+1u])),tg.w));
            FK();
        }
    }
)S";

inline std::string source(bool metal) {
    using B = spatial::GpuKernelBinding;
    return spatial::gpuKernelSource(metal, {B{"uvec4", "meta"}, B{"float", "fd"}, B{"vec4", "plan"}, B{"vec4", "pose", false}, B{"vec4", "world", false}},
                                    "uvec4 info; uvec4 counts; uvec4 off; uvec4 off2;", kMath, kBody);
}

} // namespace gpu_motion_detail

// The compiled kernel. evaluate() records its dispatches into the current frame (true = encoding accepted, not GPU
// completion; false = use the CPU path). Buffers: meta / data / plan uploaded from gpuPackMotionPlan, pose and world
// frames * nodes * 3 vec4 each (world is scratch).
class GpuMotionEval {
    spatial::GpuKernelSet set_;

public:
    static constexpr uint32_t kBuffers = 5;
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, kBuffers); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        return set_.initialize(d, {{gpu_motion_detail::source(true), gpu_motion_detail::source(false), kBuffers}}, "Motion Director frame eval");
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
    bool evaluate(gfx::Device& d, const GpuMotionPack& pk, gfx::BufferHandle meta, gfx::BufferHandle data, gfx::BufferHandle plan,
                  gfx::BufferHandle pose, gfx::BufferHandle world) {
        if (!pk.error.empty() || !pk.frames || !set_.ready(d) || !d.frameSerial() || !spatial::gpuBuffersDistinct({meta, data, plan, pose, world}))
            return false;
        GpuMotionParams p = pk.params;
        for (uint32_t first = 0; first < pk.frames; first += spatial::kMaxGpuQueryEntries) {
            const uint32_t count = std::min(spatial::kMaxGpuQueryEntries, pk.frames - first);
            p.info[0] = first; p.info[1] = count;
            if (!set_.encode(d, 0, {meta, data, plan, pose, world}, &p, sizeof(p), count)) return false;
        }
        return true;
    }
};

} // namespace aiverse::animation::director
