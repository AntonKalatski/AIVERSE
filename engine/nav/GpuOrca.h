#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include "Orca.h"
#include <array>
#include <string>
#include <vector>

namespace aiverse::nav {

// GPU kernel scaffolding shared with SPATIUM (engine/spatial/GpuComputeKernel.h).
using spatial::GpuKernelBinding;
using spatial::GpuKernelSet;
using spatial::gpuBuffersDistinct;
using spatial::gpuKernelSource;
using spatial::gpuKernelSupported;
using spatial::kMaxGpuQueryEntries;
namespace gpu_query_detail = spatial::gpu_query_detail;
using spatial::kGpuFixedFunctions;

// GPU twin of ORCA (Orca.h, SPATIUM stage 46): one thread per agent builds the
// half-plane of every listed neighbour with orcaAgentLine and solves RVO2's
// linear program (orcaSolve: lp2, then lp3 when infeasible) in the same Q47.16
// fixed point as the CPU (GpuFixedPoint.h), so the new velocities are
// bit-identical to the simulation's.
// Inputs per agent (4 x uvec4, Fixed raw values as lo/hi words):
//   position (x, y), velocity (x, y), (radius, max speed), preferred velocity.
// Neighbour list per agent: K + 1 uints (count, then index | 0x80000000 for
// reciprocal responsibility 1/2; without the bit the agent takes it all (1),
// as for static or non-reacting obstacles).
// Output per agent: 2 x uvec4: new velocity, (index lp2 failed at, line count, 0, 0).
struct GpuOrcaAgent {std::array<uint32_t,4> position,velocity,radiusSpeed,preferred;};
struct alignas(16) GpuOrcaParams {
    std::array<uint32_t,4> info{};    // agents, K (max neighbours, <= 32), 0, 0
    std::array<uint32_t,4> horizon{}; // invTimeHorizon lo/hi, invDt lo/hi (Fixed raw)
};
inline std::array<uint32_t,2> gpuFixedWords(Real f){return {uint32_t(uint64_t(q16(f))),uint32_t(uint64_t(q16(f))>>32)};}
inline Real gpuFixedFromWords(uint32_t lo,uint32_t hi){return fromQ16(int64_t(uint64_t(lo)|(uint64_t(hi)<<32)));}
inline std::array<uint32_t,4> gpuFixedVec(Vec2 v){const auto x=gpuFixedWords(v.x),y=gpuFixedWords(v.y);return {x[0],x[1],y[0],y[1]};}
inline GpuOrcaAgent packGpuOrcaAgent(Vec2 pos,Vec2 vel,Real radius,Real speed,Vec2 preferred){
    const auto r=gpuFixedWords(radius),s=gpuFixedWords(speed);
    return {gpuFixedVec(pos),gpuFixedVec(vel),{r[0],r[1],s[0],s[1]},gpuFixedVec(preferred)};
}
inline constexpr uint32_t kGpuOrcaMaxNeighbours=32;

namespace gpu_orca_detail {
inline constexpr char kGlslArgs[]="#define LB\n#define LA\n";
inline constexpr char kMetalArgs[]="#define LB device uvec4* lines,\n#define LA lines,\n";
inline constexpr char kOrca[]=R"S(
uvec2 kEps(){return uvec2(16u,0u);}
uvec2 kOneX(){return uvec2(65536u,0u);}
uvec2 kHalfX(){return uvec2(32768u,0u);}
uvec2 oDet(uvec4 a,uvec4 b){return xSub(xMul(vX(a),vY(b)),xMul(vY(a),vX(b)));}
uvec4 oNormalize(uvec4 v){uvec2 l=vLen(v);return xPositive(l)?vDivS(v,l):uvec4(0u,0u,0u,0u);}
bool oLp1(LB uint base,uint i,uvec2 radius,uvec4 opt,bool dirOpt,INOUT(uvec4) result){
    uvec4 lp=lines[base+2u*i],ld=lines[base+2u*i+1u];
    uvec2 dt=vDot(lp,ld);
    uvec2 disc=xSub(xAdd(xMul(dt,dt),xMul(radius,radius)),vLenSq(lp));
    if(xNegative(disc))return false;
    uvec2 sq=xSqrt(disc);
    uvec2 tLeft=xSub(xNeg(dt),sq),tRight=xAdd(xNeg(dt),sq);
    for(uint j=0u;j<i;++j){
        uvec4 jp=lines[base+2u*j],jd=lines[base+2u*j+1u];
        uvec2 den=oDet(ld,jd),num=oDet(jd,vSub(lp,jp));
        if(xLe(xAbs(den),kEps())){
            if(xNegative(num))return false;
            continue;
        }
        uvec2 t=xDiv(num,den);
        if(!xNegative(den))tRight=xMin(tRight,t);else tLeft=xMax(tLeft,t);
        if(xLt(tRight,tLeft))return false;
    }
    if(dirOpt)result=vAdd(lp,vScale(ld,xPositive(vDot(opt,ld))?tRight:tLeft));
    else result=vAdd(lp,vScale(ld,xClamp(vDot(ld,vSub(opt,lp)),tLeft,tRight)));
    return true;
}
uint oLp2(LB uint base,uint count,uvec2 radius,uvec4 opt,bool dirOpt,INOUT(uvec4) result){
    if(dirOpt)result=vScale(opt,radius);
    else if(xLt(xMul(radius,radius),vLenSq(opt)))result=vScale(oNormalize(opt),radius);
    else result=opt;
    for(uint i=0u;i<count;++i){
        uvec4 lp=lines[base+2u*i],ld=lines[base+2u*i+1u];
        if(xPositive(oDet(ld,vSub(lp,result)))){
            uvec4 keep=result;
            if(!oLp1(LA base,i,radius,opt,dirOpt,result)){result=keep;return i;}
        }
    }
    return count;
}
void oLp3(LB uint base,uint count,uint begin,uvec2 radius,INOUT(uvec4) result,uint proj){
    uvec2 distance=uvec2(0u,0u);
    for(uint i=begin;i<count;++i){
        uvec4 ip=lines[base+2u*i],id=lines[base+2u*i+1u];
        if(xLe(oDet(id,vSub(ip,result)),distance))continue;
        uint pc=0u;
        for(uint j=0u;j<i;++j){
            uvec4 jp=lines[base+2u*j],jd=lines[base+2u*j+1u];
            uvec4 pt;
            uvec2 d=oDet(id,jd);
            if(xLe(xAbs(d),kEps())){
                if(xPositive(vDot(id,jd)))continue;
                pt=vScale(vAdd(ip,jp),kHalfX());
            }else{
                pt=vAdd(ip,vScale(id,xDiv(oDet(jd,vSub(ip,jp)),d)));
            }
            lines[proj+2u*pc]=pt;
            lines[proj+2u*pc+1u]=oNormalize(vSub(jd,id));
            pc=pc+1u;
        }
        uvec4 keep=result;
        if(oLp2(LA proj,pc,radius,v2(xNeg(vY(id)),vX(id)),true,result)<pc)result=keep;
        distance=oDet(id,vSub(ip,result));
    }
}
void oAgentLine(uvec4 pa,uvec4 va,uvec2 ra,uvec4 pb,uvec4 vb,uvec2 rb,uvec2 invTH,uvec2 invDt,uvec2 resp,INOUT(uvec4) point,INOUT(uvec4) dir){
    uvec4 relPos=vSub(pb,pa),relVel=vSub(va,vb);
    uvec2 distSq=vLenSq(relPos),r=xAdd(ra,rb),rSq=xMul(r,r);
    uvec4 u;
    if(xLt(rSq,distSq)){
        uvec4 w=vSub(relVel,vScale(relPos,invTH));
        uvec2 wLenSq=vLenSq(w),dot1=vDot(w,relPos);
        if(xNegative(dot1)&&xLt(xMul(rSq,wLenSq),xMul(dot1,dot1))){
            uvec2 wLen=xSqrt(wLenSq);
            uvec4 unitW=xPositive(wLen)?vDivS(w,wLen):v2(kOneX(),uvec2(0u,0u));
            dir=v2(vY(unitW),xNeg(vX(unitW)));
            u=vScale(unitW,xSub(xMul(r,invTH),wLen));
        }else{
            uvec2 leg=xSqrt(xSub(distSq,rSq));
            uvec2 px=vX(relPos),py=vY(relPos);
            if(xPositive(oDet(relPos,w)))dir=vDivS(v2(xSub(xMul(px,leg),xMul(py,r)),xAdd(xMul(px,r),xMul(py,leg))),distSq);
            else dir=vDivS(v2(xNeg(xAdd(xMul(px,leg),xMul(py,r))),xNeg(xAdd(xMul(xNeg(px),r),xMul(py,leg)))),distSq);
            uvec2 dot2=vDot(relVel,dir);
            u=vSub(vScale(dir,dot2),relVel);
        }
    }else{
        uvec4 w=vSub(relVel,vScale(relPos,invDt));
        uvec2 wLen=vLen(w);
        uvec4 unitW=xPositive(wLen)?vDivS(w,wLen):v2(kOneX(),uvec2(0u,0u));
        dir=v2(vY(unitW),xNeg(vX(unitW)));
        u=vScale(unitW,xSub(xMul(r,invDt),wLen));
    }
    point=vAdd(va,vScale(u,resp));
}
)S";
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    uint K=p.info.y,lb=i*4u*K;
    uvec4 pa=agents[4u*i],va=agents[4u*i+1u],rs=agents[4u*i+2u],pref=agents[4u*i+3u];
    uvec2 ra=uvec2(rs.x,rs.y),speed=uvec2(rs.z,rs.w);
    uvec2 invTH=uvec2(p.horizon.x,p.horizon.y),invDt=uvec2(p.horizon.z,p.horizon.w);
    uint cnt=min(neighbours[i*(K+1u)],K);
    for(uint j=0u;j<cnt;++j){
        uint nb=neighbours[i*(K+1u)+1u+j],b=nb&0x7fffffffu;
        uvec4 pb=agents[4u*b],vb=agents[4u*b+1u],rb=agents[4u*b+2u];
        uvec4 pt=uvec4(0u,0u,0u,0u),dr=uvec4(0u,0u,0u,0u);
        oAgentLine(pa,va,ra,pb,vb,uvec2(rb.x,rb.y),invTH,invDt,(nb&0x80000000u)!=0u?kHalfX():kOneX(),pt,dr);
        lines[lb+2u*j]=pt;lines[lb+2u*j+1u]=dr;
    }
    uvec4 res=uvec4(0u,0u,0u,0u);
    uint fail=oLp2(LA lb,cnt,speed,pref,false,res);
    if(fail<cnt)oLp3(LA lb,cnt,fail,speed,res,lb+2u*K);
    velocities[2u*i]=res;
    velocities[2u*i+1u]=uvec4(fail,cnt,0u,0u);
)S";
inline std::vector<GpuKernelSet::Source> sources(){
    const std::string params="uvec4 info; uvec4 horizon;";
    const std::initializer_list<GpuKernelBinding> b{{"uvec4","agents"},{"uint","neighbours"},{"uvec4","lines",false},{"uvec4","velocities",false}};
    const std::string fn=std::string("// @functions\n")+kGpuFixedFunctions+kOrca;
    return {{gpuKernelSource(true,b,params,std::string(kMetalArgs)+fn,kBody),gpuKernelSource(false,b,params,std::string(kGlslArgs)+fn,kBody),4}};
}
} // namespace gpu_orca_detail

struct GpuOrcaBuffers {
    gfx::BufferHandle agents;      // 4 x uvec4 per agent (GpuOrcaAgent)
    gfx::BufferHandle neighbours;  // K + 1 uint per agent
    gfx::BufferHandle lines;       // 4 * K uvec4 per agent (lines + lp3 projection)
    gfx::BufferHandle velocities;  // 2 x uvec4 per agent
};
class GpuOrca {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,4);}
    // Results read back asynchronously only (OrcaGpuBatch::submit): also WebGPU in the web game.
    static bool residentSupported(const gfx::Device& d){return gpuKernelSupported(d,4,true);}
    bool initialize(gfx::Device& d,bool resident=false){
        if(!(resident?residentSupported(d):supported(d)))return false;
        return set_.initialize(d,gpu_orca_detail::sources(),"SPATIUM GPU ORCA");
    }
    bool encode(gfx::Device& d,const GpuOrcaBuffers& b,const GpuOrcaParams& p){
        if(!p.info[0]||!p.info[1]||p.info[1]>kGpuOrcaMaxNeighbours||p.info[0]>kMaxGpuQueryEntries)return false;
        if(!gpuBuffersDistinct({b.agents,b.neighbours,b.lines,b.velocities}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,b.agents,size_t(p.info[0])*64)||!bufferFits(d,b.neighbours,size_t(p.info[0])*(p.info[1]+1)*4)||
           !bufferFits(d,b.lines,size_t(p.info[0])*p.info[1]*64)||!bufferFits(d,b.velocities,size_t(p.info[0])*32))return false;
        return set_.encode(d,0,{b.agents,b.neighbours,b.lines,b.velocities},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::nav
