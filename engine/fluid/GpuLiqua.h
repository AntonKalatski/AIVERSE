#pragma once
// GPU twin of the LIQUA substep (engine/fluid/Liqua.h): Vulkan, GLES 3.1 and Metal from one kernel body per pass.
// Each pass follows the CPU reference's operation order term by term; neighbour lists come from SPATIUM's
// GpuNeighborGrid on the same quantised points as gpuNeighborReference, so both sides visit the same neighbours.
//   deterministic mode (Fixed): bit for bit with BasicLiquaSolver<Fixed> after any number of substeps;
//   float mode (FloatReal on the CPU, float on the GPU): within a stated tolerance for one substep.
// Passes: predict (+ grid points) -> neighbour grid -> iterations x (lambda, delta, apply) -> velocity -> viscosity.
// Buffers stay on the GPU between substeps; read back only for parity checks or CPU consumers.
#include "Liqua.h"
#include "engine/compute/GpuReal.h"
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuNeighborGrid.h"
#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace aiverse::fluid {

// Real constants in the uniform word array (index of the real, not of the word).
enum GpuLiquaConst : uint32_t {
    kLqInvD0 = 0, kLqKg, kLqInvWdq, kLqInvDt, kLqDt, kLqRelax, kLqOpen, kLqTensileK,
    kLqGravity = 8, kLqLo = 11, kLqHi = 14, kLqSize = 17, kLqBoundary = 20, kLqSdfOrigin = 37, kLqSdfInvCell = 40,
    kLqRadius = 41, kLqAmbient = 42, kLqMaterials = 43, kLqMaterialReals = 10,
    kLqZone = kLqMaterials + kLqMaterialReals * kLiquaMaxMaterials,   // x z radius top bottom (kernel units)
    kLqConstCount = kLqZone + 5
};
static_assert(kLqZone == 123);
static_assert(kLqBoundary + kLiquaBoundarySamples + 1 == kLqSdfOrigin);
static_assert(kLqConstCount * 2 <= 64 * 4);
// Per-particle layouts (reals): state x y z vx vy vz temperature material; lam lambda ratio bgrad(3) cohesion phi;
// vtmp vx vy vz viscosity phi.
inline constexpr uint32_t kLqStateReals = 8, kLqLamReals = 7, kLqVtmpReals = 5;

struct alignas(16) GpuLiquaParams {
    std::array<uint32_t, 4> info{};                      // particles, maxNeighbors, bodies, first body real in sdf buffer
    std::array<uint32_t, 4> sdf{};                       // SDF samples per axis, enabled
    std::array<std::array<uint32_t, 4>, 64> c{};         // kLqConstCount reals as words
};
static_assert(sizeof(GpuLiquaParams) == 1056);

struct GpuLiquaBuffers {
    gfx::BufferHandle state;          // kLqStateReals per particle (gpuLiquaPackState)
    gfx::BufferHandle pred;           // 3 reals per particle
    gfx::BufferHandle lam;            // kLqLamReals per particle (gpuLiquaPackLam sets the cohesion slot)
    gfx::BufferHandle sdf;            // gpuLiquaPackSdf: SDF samples then bodies (16 reals each), kernel units
    gfx::BufferHandle contact;        // 4 reals per particle: body push xyz, body index + 1
    gfx::BufferHandle bodyOut;        // 6 reals per body: push sum xyz, moment sum xyz (BasicLiquaSolver::bodyPush)
    gfx::BufferHandle delta;          // 3 reals per particle (after the iterations: new temperature in slot 0)
    gfx::BufferHandle vtmp;           // kLqVtmpReals per particle
    spatial::GpuNeighborBuffers grid; // points / pairs / radix scratch / ranges / neighbour rows
};

template <class S>
inline GpuLiquaParams gpuLiquaParams(const BasicLiquaSolver<S>& s) {
    const auto& c = s.constants();
    const auto& p = s.params();
    std::vector<uint32_t> w;
    for (S v : {c.invD0, c.kg, c.invWdq, c.invDt, p.dt, p.relaxation, p.open ? S::fromInt(1) : S{}, p.tensileK,
                c.gravityDt.x, c.gravityDt.y, c.gravityDt.z, c.lo.x, c.lo.y, c.lo.z, c.hi.x, c.hi.y, c.hi.z,
                c.size.x, c.size.y, c.size.z})
        compute::gpuRealAppend(w, v);
    for (S v : c.boundary) compute::gpuRealAppend(w, v);
    const auto& sdf = s.sdf();
    for (S v : {sdf.origin.x, sdf.origin.y, sdf.origin.z, s.sdfInvCell(), p.particleRadius, p.ambientTemp})
        compute::gpuRealAppend(w, v);
    for (const auto& m : p.materials)
        for (S v : {m.viscosity, m.viscosityCold, m.hotTemp, m.coldTemp, m.cohesion, m.coolRate, m.diffusion, m.solidTemp,
                    m.yieldSpeed, m.solidifies ? S::fromInt(1) : S{}})
            compute::gpuRealAppend(w, v);
    for (S v : {c.zoneX, c.zoneZ, c.zoneR, c.zoneTop, c.zoneBottom}) compute::gpuRealAppend(w, v);   // 123..127
    GpuLiquaParams g;
    g.info = {uint32_t(s.size()), p.maxNeighbors, uint32_t(s.bodies().size()), uint32_t(sdf.values.size())};
    g.sdf = {sdf.dims[0], sdf.dims[1], sdf.dims[2], sdf.values.empty() ? 0u : 1u};
    for (size_t k = 0; k < w.size(); ++k) g.c[k / 4][k % 4] = w[k];
    return g;
}

template <class S>
inline std::vector<uint32_t> gpuLiquaPackState(const BasicLiquaSolver<S>& s) {
    std::vector<uint32_t> w;
    w.reserve(s.size() * kLqStateReals * compute::kGpuRealWords<S>);
    for (size_t i = 0; i < s.size(); ++i) {
        const auto& x = s.positions()[i];
        const auto& v = s.velocities()[i];
        for (S r : {x.x, x.y, x.z, v.x, v.y, v.z, s.temperatures()[i], S::fromInt(s.materials()[i])}) compute::gpuRealAppend(w, r);
    }
    return w;
}
// lam with the cohesion slot of every particle filled (the other slots are written by the solver).
template <class S>
inline std::vector<uint32_t> gpuLiquaPackLam(const BasicLiquaSolver<S>& s) {
    std::vector<uint32_t> w;
    for (size_t i = 0; i < s.size(); ++i)
        for (uint32_t k = 0; k < kLqLamReals; ++k)
            compute::gpuRealAppend(w, k == 5 ? s.params().materials[s.materials()[i]].cohesion : S{});
    return w;
}
// Positions, velocities and temperatures from a read-back state buffer.
template <class S>
inline void gpuLiquaUnpackState(const std::vector<uint32_t>& w, size_t count, std::vector<BasicVec3<S>>& x,
                                std::vector<BasicVec3<S>>& v, std::vector<S>& t) {
    x.resize(count); v.resize(count); t.resize(count);
    auto r = [&](size_t k) { return compute::gpuRealRead(w.data(), k, S{}); };
    for (size_t i = 0; i < count; ++i) {
        const size_t b = i * kLqStateReals;
        x[i] = {r(b), r(b + 1), r(b + 2)};
        v[i] = {r(b + 3), r(b + 4), r(b + 5)};
        t[i] = r(b + 6);
    }
}

template <class S>
inline std::vector<uint32_t> gpuLiquaPack(const std::vector<BasicVec3<S>>& v) {
    std::vector<uint32_t> w;
    w.reserve(v.size() * 3 * compute::kGpuRealWords<S>);
    for (const auto& e : v) { compute::gpuRealAppend(w, e.x); compute::gpuRealAppend(w, e.y); compute::gpuRealAppend(w, e.z); }
    return w;
}
template <class S>
inline std::vector<BasicVec3<S>> gpuLiquaUnpack(const std::vector<uint32_t>& w, size_t count) {
    std::vector<BasicVec3<S>> v(count);
    for (size_t i = 0; i < count; ++i)
        v[i] = {compute::gpuRealRead(w.data(), i * 3, S{}), compute::gpuRealRead(w.data(), i * 3 + 1, S{}),
                compute::gpuRealRead(w.data(), i * 3 + 2, S{})};
    return v;
}
template <class S>
inline std::vector<uint32_t> gpuLiquaPackSdf(const BasicLiquaSolver<S>& s) {
    std::vector<uint32_t> w;
    for (S v : s.sdf().values) compute::gpuRealAppend(w, v);
    for (const auto& b : s.bodies()) {
        compute::gpuRealAppend(w, S::fromInt(int64_t(b.shape)));
        for (const auto& v : {b.center, b.halfExtents, b.axes[0], b.axes[1], b.axes[2]}) {
            compute::gpuRealAppend(w, v.x); compute::gpuRealAppend(w, v.y); compute::gpuRealAppend(w, v.z);
        }
    }
    if (w.empty()) w.assign(4, 0u);
    return w;
}
// Bytes of one per-particle buffer holding `reals` reals per particle.
template <class S>
inline size_t gpuLiquaBytes(size_t particles, size_t reals) { return particles * reals * compute::kGpuRealWords<S> * 4; }

namespace gpu_liqua_detail {
enum class Pass : uint32_t { Predict, Lambda, Delta, Apply, Velocity, Viscosity, Clear, Bodies, Heat, Material, Total };

inline constexpr char kFunctions[] = R"S(
#define LDV(buf,k) mk3(LDR(buf,k),LDR(buf,(k)+1u),LDR(buf,(k)+2u))
#define STV(buf,k,v) {R3 sv_=(v);STR(buf,k,sv_.x);STR(buf,(k)+1u,sv_.y);STR(buf,(k)+2u,sv_.z);}
#define MAT(m,k) CR(43u+uint(m)*10u+(k))
RT lqPoly6(RT r2){if(!rLt(r2,rOne()))return rZero();RT t=rSub(rOne(),r2);return rMul(rMul(t,t),t);}
RT lqSpiky(RT r2,RT kg){
    if(!rLt(r2,rOne())||!rLt(rZero(),r2))return rZero();
    RT r=rSqrt(r2);
    if(!rLt(rZero(),r))return rZero();
    RT t=rSub(rOne(),r);
    return rDiv(rMul(rMul(kg,t),t),r);
}
RT lqClamp(RT v,RT lo,RT hi){return rLt(v,lo)?lo:(rLt(hi,v)?hi:v);}
R3 lqClampBox(R3 k,R3 lo,R3 hi){return mk3(lqClamp(k.x,lo.x,hi.x),lqClamp(k.y,lo.y,hi.y),lqClamp(k.z,lo.z,hi.z));}
RT lqLerp(RT a,RT b,RT f){return rAdd(a,rMul(rSub(b,a),f));}
)S";
// Boundary density (walls and SDF); these read the uniforms and the sdf buffer, so they follow "// @functions".
inline constexpr char kBoundaryFunctions[] = R"S(
// @functions
void lqAddBoundary(LQ_P RT dlt,R3 n,INOUT(RT) phi,INOUT(R3) grad){
    if(!rLt(dlt,rOne()))return;
    if(rLt(dlt,rZero()))dlt=rZero();
    RT scaled=rMul(dlt,rInt(16));
    int k=rFloorInt(scaled);
    if(k>15)k=15;
    RT f=rSub(scaled,rInt(k));
    RT t0=CR(20u+uint(k));
    RT dt=rSub(CR(21u+uint(k)),t0);
    phi=rAdd(phi,rAdd(t0,rMul(dt,f)));
    grad=r3Add(grad,r3Scale(n,rMul(dt,rInt(16))));
}
bool lqSdf(LQ_P LQ_S R3 k,OUT(RT) dist,OUT(R3) nrm){
    if(p.sdf.w==0u)return false;
    R3 g=r3Scale(r3Sub(k,mk3(CR(37u),CR(38u),CR(39u))),CR(40u));
    RT ga[3];ga[0]=g.x;ga[1]=g.y;ga[2]=g.z;
    uint dims[3];dims[0]=p.sdf.x;dims[1]=p.sdf.y;dims[2]=p.sdf.z;
    int ia[3];RT fa[3];
    for(int a=0;a<3;++a){
        if(rLt(ga[a],rZero())||rLt(rInt(int(dims[a])-1),ga[a]))return false;
        int q=rFloorInt(ga[a]);
        if(q>int(dims[a])-2)q=int(dims[a])-2;
        ia[a]=q;
        fa[a]=rSub(ga[a],rInt(q));
    }
    uint nx=dims[0],ny=dims[1];
    uint b0=uint(ia[0])+nx*(uint(ia[1])+ny*uint(ia[2]));
    uint sy=nx,sz=nx*ny;
    RT v000=LDR(sdf,b0),v100=LDR(sdf,b0+1u),v010=LDR(sdf,b0+sy),v110=LDR(sdf,b0+sy+1u);
    RT v001=LDR(sdf,b0+sz),v101=LDR(sdf,b0+sz+1u),v011=LDR(sdf,b0+sz+sy),v111=LDR(sdf,b0+sz+sy+1u);
    RT fx=fa[0],fy=fa[1],fz=fa[2];
    RT c0=lqLerp(lqLerp(v000,v100,fx),lqLerp(v010,v110,fx),fy);
    RT c1=lqLerp(lqLerp(v001,v101,fx),lqLerp(v011,v111,fx),fy);
    dist=lqLerp(c0,c1,fz);
    R3 gr=mk3(lqLerp(lqLerp(rSub(v100,v000),rSub(v110,v010),fy),lqLerp(rSub(v101,v001),rSub(v111,v011),fy),fz),
              lqLerp(lqLerp(rSub(v010,v000),rSub(v110,v100),fx),lqLerp(rSub(v011,v001),rSub(v111,v101),fx),fz),
              lqLerp(lqLerp(rSub(v001,v000),rSub(v101,v100),fx),lqLerp(rSub(v011,v010),rSub(v111,v110),fx),fy));
    RT len=rSqrt(r3Dot(gr,gr));
    if(!rLt(rZero(),len))return false;
    nrm=mk3(rDiv(gr.x,len),rDiv(gr.y,len),rDiv(gr.z,len));
    return true;
}
R3 lqBodyV(LQ_S uint at){return mk3(LDR(sdf,at),LDR(sdf,at+1u),LDR(sdf,at+2u));}
bool lqBody(LQ_P LQ_S uint b,R3 k,OUT(RT) dist,OUT(R3) nrm){
    uint at=p.info.w+b*16u;
    int shape=rFloorInt(LDR(sdf,at));
    R3 c=lqBodyV(LQ_SA at+1u),he=lqBodyV(LQ_SA at+4u);
    R3 r=r3Sub(k,c);
    if(shape==0){
        RT len=rSqrt(r3Dot(r,r));
        if(!rLt(rZero(),len))return false;
        dist=rSub(len,he.x);
        nrm=mk3(rDiv(r.x,len),rDiv(r.y,len),rDiv(r.z,len));
        return true;
    }
    R3 a0=lqBodyV(LQ_SA at+7u),a1=lqBodyV(LQ_SA at+10u),a2=lqBodyV(LQ_SA at+13u);
    RT l[3];l[0]=r3Dot(r,a0);l[1]=r3Dot(r,a1);l[2]=r3Dot(r,a2);
    RT h[3];h[0]=he.x;h[1]=he.y;h[2]=he.z;
    RT q[3],o[3];
    int best=0;
    for(int a=0;a<3;++a){
        q[a]=rSub(rAbs(l[a]),h[a]);
        o[a]=rLt(q[a],rZero())?rZero():q[a];
        if(rLt(q[best],q[a]))best=a;
    }
    RT outside=rSqrt(rAdd(rAdd(rMul(o[0],o[0]),rMul(o[1],o[1])),rMul(o[2],o[2])));
    R3 nl;
    if(rLt(rZero(),outside)){
        dist=outside;
        RT s0=rLt(l[0],rZero())?rNeg(o[0]):o[0],s1=rLt(l[1],rZero())?rNeg(o[1]):o[1],s2=rLt(l[2],rZero())?rNeg(o[2]):o[2];
        nl=mk3(rDiv(s0,outside),rDiv(s1,outside),rDiv(s2,outside));
    }else{
        dist=q[best];
        RT sg=rLt(l[best],rZero())?rNeg(rOne()):rOne();
        nl=mk3(best==0?sg:rZero(),best==1?sg:rZero(),best==2?sg:rZero());
    }
    nrm=r3Add(r3Add(r3Scale(a0,nl.x),r3Scale(a1,nl.y)),r3Scale(a2,nl.z));
    return true;
}
R3 lqCross(R3 a,R3 b){return mk3(rSub(rMul(a.y,b.z),rMul(a.z,b.y)),rSub(rMul(a.z,b.x),rMul(a.x,b.z)),rSub(rMul(a.x,b.y),rMul(a.y,b.x)));}
void lqBoundaries(LQ_P LQ_S R3 k,INOUT(RT) phi,INOUT(R3) grad){
    RT one=rOne(),zero=rZero();
    if(!rLt(zero,CR(6u))){   // container walls (an open volume has none: constant 6 = 1)
    lqAddBoundary(LQ_PA k.x,mk3(one,zero,zero),phi,grad);
    lqAddBoundary(LQ_PA rSub(CR(17u),k.x),mk3(rNeg(one),zero,zero),phi,grad);
    lqAddBoundary(LQ_PA k.y,mk3(zero,one,zero),phi,grad);
    lqAddBoundary(LQ_PA rSub(CR(18u),k.y),mk3(zero,rNeg(one),zero),phi,grad);
    lqAddBoundary(LQ_PA k.z,mk3(zero,zero,one),phi,grad);
    lqAddBoundary(LQ_PA rSub(CR(19u),k.z),mk3(zero,zero,rNeg(one)),phi,grad);
    }else if(rLt(zero,CR(125u))){   // particle zone: floor and side below the surface (Liqua.h boundaries)
        lqAddBoundary(LQ_PA rSub(k.y,CR(127u)),mk3(zero,one,zero),phi,grad);
        if(rLt(k.y,CR(126u))){
            RT dx=rSub(k.x,CR(123u)),dz=rSub(k.z,CR(124u));
            RT r2=rAdd(rMul(dx,dx),rMul(dz,dz));
            if(rLt(zero,r2)){
                RT r=rSqrt(r2);
                if(rLt(zero,r))lqAddBoundary(LQ_PA rSub(CR(125u),r),mk3(rNeg(rDiv(dx,r)),zero,rNeg(rDiv(dz,r))),phi,grad);
            }
        }
    }
    RT d;R3 n;
    if(lqSdf(LQ_PA LQ_SA k,d,n))lqAddBoundary(LQ_PA d,n,phi,grad);
}
)S";
inline constexpr char kBox[] = R"S(
    R3 lo=mk3(CR(11u),CR(12u),CR(13u)),hi=mk3(CR(14u),CR(15u),CR(16u));
)S";
// Particle zone: hard floor and side below the rim, after the box clamp (BasicLiquaSolver::clampBox). On q.
inline constexpr char kZoneClamp[] = R"S(
    if(rLt(rZero(),CR(125u))){
        RT zb=rAdd(CR(127u),CR(41u));
        if(rLt(q.y,zb))q.y=zb;
        if(rLt(q.y,CR(126u))){
            RT zdx=rSub(q.x,CR(123u)),zdz=rSub(q.z,CR(124u));
            RT zr2=rAdd(rMul(zdx,zdx),rMul(zdz,zdz));
            RT zlim=rSub(CR(125u),CR(41u));
            if(rLt(rMul(zlim,zlim),zr2)){
                RT zf=rDiv(zlim,rSqrt(zr2));
                q.x=rAdd(CR(123u),rMul(zdx,zf));
                q.z=rAdd(CR(124u),rMul(zdz,zf));
            }
        }
    }
)S";
inline constexpr char kRow[] = R"S(
    uint stride=p.info.y+1u,base=i*stride,cnt=min(rows[base],p.info.y);
)S";
inline constexpr char kFrozen[] = R"S(
    int mat=rFloorInt(LDR(state,i*8u+7u));
    RT temp=LDR(state,i*8u+6u);
    bool frozen=rLt(rZero(),MAT(mat,9u))&&rLt(temp,MAT(mat,7u));
)S";
inline constexpr char kPredict[] = R"S(
    if(i>=p.info.x)return;
)S";
inline constexpr char kPredict2[] = R"S(
    R3 x=LDV(state,i*8u);
    R3 q;
    if(frozen){
        STV(state,i*8u+3u,mk3(rZero(),rZero(),rZero()));
        q=x;
    }else{
        R3 v=r3Add(LDV(state,i*8u+3u),mk3(CR(8u),CR(9u),CR(10u)));
        STV(state,i*8u+3u,v);
        q=lqClampBox(r3Add(x,r3Scale(v,CR(4u))),lo,hi);
)S";
inline constexpr char kPredict3[] = R"S(
    }
    ST3(pred,i,q);
    RT g=rInt(4096);
    points[i]=ivec4(rFloorInt(rMul(q.x,g)),rFloorInt(rMul(q.y,g)),rFloorInt(rMul(q.z,g)),0);
)S";
inline constexpr char kLambda[] = R"S(
    if(i>=p.info.x)return;
    R3 pi=LD3(pred,i);
    RT invD0=CR(0u),kg=CR(1u);
    RT rho=rOne(),sumGrad2=rZero();
    R3 gradI=mk3(rZero(),rZero(),rZero());
    for(uint k=0u;k<cnt;++k){
        uint j=rows[base+1u+k];
        R3 d=r3Sub(pi,LD3(pred,j));
        RT r2=r3Dot(d,d);
        rho=rAdd(rho,lqPoly6(r2));
        R3 g=r3Scale(d,rMul(lqSpiky(r2,kg),invD0));
        gradI=r3Add(gradI,g);
        sumGrad2=rAdd(sumGrad2,r3Dot(g,g));
    }
    RT phi=rZero();
    R3 bg=mk3(rZero(),rZero(),rZero());
    lqBoundaries(LQ_PA LQ_SA pi,phi,bg);
    rho=rAdd(rho,phi);
    bg=r3Scale(bg,invD0);
    gradI=r3Sub(gradI,bg);
    RT ratio=rMul(rho,invD0);
    RT cst=rSub(ratio,rOne());
    RT coh=rNeg(LDR(lam,i*7u+5u));
    if(rLt(cst,coh))cst=coh;
    sumGrad2=rAdd(sumGrad2,r3Dot(gradI,gradI));
    STR(lam,i*7u,rDiv(rNeg(cst),rAdd(sumGrad2,CR(5u))));
    STR(lam,i*7u+1u,ratio);
    STR(lam,i*7u+2u,bg.x);STR(lam,i*7u+3u,bg.y);STR(lam,i*7u+4u,bg.z);
    STR(lam,i*7u+6u,phi);
)S";
inline constexpr char kDelta[] = R"S(
    if(i>=p.info.x)return;
    R3 pi=LD3(pred,i);
    RT kg=CR(1u),invWdq=CR(2u),tk=CR(7u),li=LDR(lam,i*7u);
    R3 acc=mk3(rZero(),rZero(),rZero());
    for(uint k=0u;k<cnt;++k){
        uint j=rows[base+1u+k];
        R3 d=r3Sub(pi,LD3(pred,j));
        RT r2=r3Dot(d,d);
        RT w=rMul(lqPoly6(r2),invWdq);
        RT w2=rMul(w,w);
        RT scorr=rNeg(rMul(tk,rMul(w2,w2)));
        acc=r3Add(acc,r3Scale(d,rMul(rAdd(rAdd(li,LDR(lam,j*7u)),scorr),lqSpiky(r2,kg))));
    }
    R3 bg=mk3(LDR(lam,i*7u+2u),LDR(lam,i*7u+3u),LDR(lam,i*7u+4u));
    ST3(delta,i,r3Add(r3Scale(acc,rNeg(CR(0u))),r3Scale(bg,li)));
)S";
inline constexpr char kApply[] = R"S(
    if(i>=p.info.x)return;
    R3 q=r3Add(LD3(pred,i),LD3(delta,i));
    RT d;R3 nrm;
    RT rad=CR(41u);
    if(lqSdf(LQ_PA LQ_SA q,d,nrm)&&rLt(d,rad))q=r3Add(q,r3Scale(nrm,rSub(rad,d)));
    if(p.info.z>0u){
        R3 cp=mk3(LDR(contact,i*4u),LDR(contact,i*4u+1u),LDR(contact,i*4u+2u));
        int cb=rFloorInt(LDR(contact,i*4u+3u));
        for(uint b=0u;b<p.info.z;++b){
            if(!lqBody(LQ_PA LQ_SA b,q,d,nrm)||!rLt(d,rad))continue;
            R3 push=r3Scale(nrm,rSub(rad,d));
            q=r3Add(q,push);
            if(cb==0)cb=int(b)+1;
            if(cb==int(b)+1)cp=r3Add(cp,push);
        }
        STR(contact,i*4u,cp.x);STR(contact,i*4u+1u,cp.y);STR(contact,i*4u+2u,cp.z);STR(contact,i*4u+3u,rInt(cb));
    }
    q=lqClampBox(q,lo,hi);
)S";
inline constexpr char kApply2[] = R"S(
    ST3(pred,i,q);
)S";
inline constexpr char kVelocity[] = R"S(
    if(i>=p.info.x)return;
)S";
inline constexpr char kVelocity2[] = R"S(
    R3 x=LDV(state,i*8u);
    R3 q=LD3(pred,i);
    R3 v=mk3(rZero(),rZero(),rZero());
    RT c=rZero();
    if(frozen){
        q=x;
        ST3(pred,i,q);
    }else{
        v=r3Scale(r3Sub(q,x),CR(3u));
        c=MAT(mat,0u);
        RT hot=MAT(mat,2u),cold=MAT(mat,3u);
        if(rLt(cold,hot)){
            RT t=lqClamp(rDiv(rSub(hot,temp),rSub(hot,cold)),rZero(),rOne());
            c=rAdd(c,rMul(rSub(MAT(mat,1u),c),t));
        }
    }
    STV(vtmp,i*5u,v);
    STR(vtmp,i*5u+3u,c);
    STR(vtmp,i*5u+4u,LDR(lam,i*7u+6u));
    STV(state,i*8u,q);
)S";
inline constexpr char kViscosity[] = R"S(
    if(i>=p.info.x)return;
    R3 pi=LD3(pred,i),vi=LDV(vtmp,i*5u);
    R3 acc=mk3(rZero(),rZero(),rZero());
    for(uint k=0u;k<cnt;++k){
        uint j=rows[base+1u+k];
        R3 d=r3Sub(pi,LD3(pred,j));
        acc=r3Add(acc,r3Scale(r3Sub(LDV(vtmp,j*5u),vi),lqPoly6(r3Dot(d,d))));
    }
    acc=r3Sub(acc,r3Scale(vi,LDR(vtmp,i*5u+4u)));
    STV(state,i*8u+3u,r3Add(vi,r3Scale(acc,rMul(LDR(vtmp,i*5u+3u),CR(0u)))));
)S";

inline constexpr char kHeat[] = R"S(
    if(i>=p.info.x)return;
    int mat=rFloorInt(LDR(state,i*8u+7u));
    R3 pi=LD3(pred,i);
    RT ti=LDR(state,i*8u+6u);
    RT acc=rZero();
    for(uint k=0u;k<cnt;++k){
        uint j=rows[base+1u+k];
        R3 d=r3Sub(pi,LD3(pred,j));
        acc=rAdd(acc,rMul(rSub(LDR(state,j*8u+6u),ti),lqPoly6(r3Dot(d,d))));
    }
    RT tn=rSub(rAdd(ti,rMul(acc,rMul(MAT(mat,6u),CR(0u)))),rMul(rMul(MAT(mat,5u),CR(4u)),rSub(ti,CR(42u))));
    STR(delta,i*3u,tn);
)S";
inline constexpr char kMaterial[] = R"S(
    if(i>=p.info.x)return;
    int mat=rFloorInt(LDR(state,i*8u+7u));
    RT temp=LDR(delta,i*3u);
    STR(state,i*8u+6u,temp);
    bool frozen=rLt(rZero(),MAT(mat,9u))&&rLt(temp,MAT(mat,7u));
    R3 v=LDV(state,i*8u+3u);
    RT y=MAT(mat,8u);
    if(frozen||(rLt(rZero(),y)&&rLt(r3Dot(v,v),rMul(y,y))))STV(state,i*8u+3u,mk3(rZero(),rZero(),rZero()));
)S";
inline constexpr char kClear[] = R"S(
    if(i>=p.info.x)return;
    for(uint k=0u;k<4u;++k)STR(contact,i*4u+k,rZero());
)S";
inline constexpr char kBodies[] = R"S(
    if(i>=p.info.z)return;
    R3 c=lqBodyV(LQ_SA p.info.w+i*16u+1u);
    R3 push=mk3(rZero(),rZero(),rZero()),torque=mk3(rZero(),rZero(),rZero());
    for(uint k=0u;k<p.info.x;++k){
        if(rFloorInt(LDR(contact,k*4u+3u))!=int(i)+1)continue;
        R3 cp=mk3(LDR(contact,k*4u),LDR(contact,k*4u+1u),LDR(contact,k*4u+2u));
        push=r3Add(push,cp);
        torque=r3Add(torque,lqCross(r3Sub(LD3(pred,k),c),cp));
    }
    ST3(bodyOut,i*2u,push);
    ST3(bodyOut,i*2u+1u,torque);
)S";
inline uint32_t bufferCount(Pass pass) {
    switch (pass) {
    case Pass::Predict: return 3;
    case Pass::Lambda: return 4;
    case Pass::Delta: return 4;
    case Pass::Apply: return 4;
    case Pass::Velocity: return 4;
    case Pass::Clear: return 1;
    case Pass::Material: return 2;
    default: return 4;
    }
}
inline std::string source(Pass pass, bool metal, bool deterministic) {
    using spatial::GpuKernelBinding;
    const std::string macros = metal ? "#define LQ_P constant Params& p,\n#define LQ_PA p,\n#define LQ_S device const uint* sdf,\n#define LQ_SA sdf,\n"
                                     : "#define LQ_P\n#define LQ_PA\n#define LQ_S\n#define LQ_SA\n";
    const std::string decl = macros + compute::gpuRealFunctions(deterministic) + kFunctions;
    const std::string declSdf = decl + kBoundaryFunctions;
    const std::string params = "uvec4 info; uvec4 sdf; uvec4 c[64];";
    switch (pass) {
    case Pass::Predict:
        return spatial::gpuKernelSource(metal, {{"uint", "state", false}, {"uint", "pred", false}, {"ivec4", "points", false}},
                                        params, decl, std::string(kBox) + kPredict + kFrozen + kPredict2 + kZoneClamp + kPredict3);
    case Pass::Lambda:
        return spatial::gpuKernelSource(metal, {{"uint", "pred"}, {"uint", "rows"}, {"uint", "lam", false}, {"uint", "sdf"}}, params,
                                        declSdf, std::string(kRow) + kLambda);
    case Pass::Delta:
        return spatial::gpuKernelSource(metal, {{"uint", "pred"}, {"uint", "rows"}, {"uint", "lam"}, {"uint", "delta", false}},
                                        params, decl, std::string(kRow) + kDelta);
    case Pass::Apply:
        return spatial::gpuKernelSource(metal, {{"uint", "pred", false}, {"uint", "delta"}, {"uint", "sdf"}, {"uint", "contact", false}},
                                        params, declSdf, std::string(kBox) + kApply + kZoneClamp + kApply2);
    case Pass::Clear:
        return spatial::gpuKernelSource(metal, {{"uint", "contact", false}}, params, decl, kClear);
    case Pass::Bodies:
        return spatial::gpuKernelSource(metal, {{"uint", "pred"}, {"uint", "contact"}, {"uint", "sdf"}, {"uint", "bodyOut", false}},
                                        params, declSdf, kBodies);
    case Pass::Velocity:
        return spatial::gpuKernelSource(metal, {{"uint", "pred", false}, {"uint", "state", false}, {"uint", "vtmp", false}, {"uint", "lam"}},
                                        params, decl, std::string(kVelocity) + kFrozen + kVelocity2);
    case Pass::Heat:
        return spatial::gpuKernelSource(metal, {{"uint", "pred"}, {"uint", "rows"}, {"uint", "state"}, {"uint", "delta", false}},
                                        params, decl, std::string(kRow) + kHeat);
    case Pass::Material:
        return spatial::gpuKernelSource(metal, {{"uint", "state", false}, {"uint", "delta"}}, params, decl, kMaterial);
    default:
        return spatial::gpuKernelSource(metal, {{"uint", "pred"}, {"uint", "vtmp"}, {"uint", "rows"}, {"uint", "state", false}},
                                        params, decl, std::string(kRow) + kViscosity);
    }
}
} // namespace gpu_liqua_detail

// One GpuLiquaSolver compiles the kernels for one numeric mode (deterministic: Fixed words, else float words).
class GpuLiquaSolver {
    using Pass = gpu_liqua_detail::Pass;
    spatial::GpuKernelSet set_;
    spatial::GpuNeighborGrid grid_;
    bool deterministic_ = true;

public:
    static bool supported(const gfx::Device& d) {
        return spatial::gpuKernelSupported(d, 4) && spatial::GpuNeighborGrid::supported(d);
    }
    bool deterministic() const { return deterministic_; }
    bool initialize(gfx::Device& d, bool deterministic) {
        if (!supported(d)) return false;
        if (set_.ready(d) && deterministic_ != deterministic) return false;
        deterministic_ = deterministic;
        std::vector<spatial::GpuKernelSet::Source> sources;
        for (uint32_t k = 0; k < uint32_t(Pass::Total); ++k)
            sources.push_back({gpu_liqua_detail::source(Pass(k), true, deterministic),
                               gpu_liqua_detail::source(Pass(k), false, deterministic), gpu_liqua_detail::bufferCount(Pass(k))});
        if (!set_.initialize(d, sources, "LIQUA GPU solver")) return false;
        if (!grid_.initialize(d)) { set_.shutdown(d); return false; }
        return true;
    }
    // Encodes one substep (no completion). `grid` comes from BasicLiquaSolver::neighborParams() for the same
    // particle count; `iterations` from its params. False: nothing usable was written.
    bool step(gfx::Device& d, const GpuLiquaBuffers& b, const GpuLiquaParams& p, const spatial::GpuNeighborParams& grid,
              int iterations) {
        const uint32_t n = p.info[0];
        if (!set_.ready(d) || !d.frameSerial() || !n || n > spatial::kMaxGpuQueryEntries || grid.info[0] != n ||
            grid.info[3] != p.info[1] || iterations < 1 || iterations > 16) return false;
        if (!spatial::gpuBuffersDistinct({b.state, b.pred, b.lam, b.delta, b.vtmp, b.sdf, b.contact, b.bodyOut, b.grid.points,
                                          b.grid.neighbors}))
            return false;
        using spatial::gpu_query_detail::bufferFits;
        const size_t real = deterministic_ ? 8 : 4;
        const size_t sdfCount = p.sdf[3] ? size_t(p.sdf[0]) * p.sdf[1] * p.sdf[2] : 0;
        if (p.sdf[3] && (p.sdf[0] < 2 || p.sdf[1] < 2 || p.sdf[2] < 2)) return false;
        const uint32_t bodies = p.info[2];
        if (bodies > kLiquaMaxBodies || (sdfCount && p.info[3] != sdfCount)) return false;
        if (!bufferFits(d, b.sdf, std::max<size_t>((sdfCount + size_t(bodies) * 16) * real, 16)) ||
            !bufferFits(d, b.contact, n * 4 * real) || !bufferFits(d, b.bodyOut, std::max<size_t>(size_t(bodies) * 6 * real, 16)))
            return false;
        if (!bufferFits(d, b.state, n * kLqStateReals * real) || !bufferFits(d, b.pred, n * 3 * real) ||
            !bufferFits(d, b.lam, n * kLqLamReals * real) || !bufferFits(d, b.delta, n * 3 * real) ||
            !bufferFits(d, b.vtmp, n * kLqVtmpReals * real))
            return false;
        const auto rows = b.grid.neighbors;
        if (!set_.encode(d, size_t(Pass::Predict), {b.state, b.pred, b.grid.points}, &p, sizeof p, n)) return false;
        if (bodies && !set_.encode(d, size_t(Pass::Clear), {b.contact}, &p, sizeof p, n)) return false;
        if (!grid_.build(d, b.grid, grid)) return false;
        for (int it = 0; it < iterations; ++it) {
            if (!set_.encode(d, size_t(Pass::Lambda), {b.pred, rows, b.lam, b.sdf}, &p, sizeof p, n)) return false;
            if (!set_.encode(d, size_t(Pass::Delta), {b.pred, rows, b.lam, b.delta}, &p, sizeof p, n)) return false;
            if (!set_.encode(d, size_t(Pass::Apply), {b.pred, b.delta, b.sdf, b.contact}, &p, sizeof p, n)) return false;
        }
        if (!set_.encode(d, size_t(Pass::Velocity), {b.pred, b.state, b.vtmp, b.lam}, &p, sizeof p, n)) return false;
        if (!set_.encode(d, size_t(Pass::Viscosity), {b.pred, b.vtmp, rows, b.state}, &p, sizeof p, n)) return false;
        if (!set_.encode(d, size_t(Pass::Heat), {b.pred, rows, b.state, b.delta}, &p, sizeof p, n)) return false;
        if (!set_.encode(d, size_t(Pass::Material), {b.state, b.delta}, &p, sizeof p, n)) return false;
        return !bodies || set_.encode(d, size_t(Pass::Bodies), {b.pred, b.contact, b.sdf, b.bodyOut}, &p, sizeof p, bodies);
    }
    void shutdown(gfx::Device& d) {
        set_.shutdown(d);
        grid_.shutdown(d);
    }
};

} // namespace aiverse::fluid
