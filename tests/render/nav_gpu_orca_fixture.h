#pragma once
#include "spatium_gpu45_common.h"
#include "engine/nav/GpuOrca.h"

// NAV GPU twin of ORCA: new velocities must equal Orca.h bit for bit.
namespace aiverse::nav::test {
using spatial::test45::Buffers;
using spatial::test45::Rng;
using spatial::test45::require;
using spatial::test45::submit;

inline Fixed orcaFx(Rng& r,int lo,int hi){return Fixed::fromRaw(int64_t(lo)*Fixed::kOne+int64_t(r.next()%uint32_t(int64_t(hi-lo)*Fixed::kOne)));}
inline void runOrca(gfx::Device& d){
    if(!GpuOrca::supported(d)){std::cout<<"NAV GPU ORCA SKIP\n";return;}
    GpuOrca orca;require(orca.initialize(d),"compile ORCA kernel",d);
    size_t agentsTotal=0,infeasible=0;
    for(uint32_t sc=0;sc<3;++sc){
        Rng r(4900+sc);
        const uint32_t A=sc==0?16:sc==1?600:2000,K=sc==2?16:10;
        const Fixed invTH=Fixed::fromRatio(1,int64_t(1+sc)),invDt=Fixed::fromInt(int64_t(10+sc*10));
        std::vector<Vec2> pos(A),vel(A),pref(A);std::vector<Fixed> rad(A),speed(A);
        const int span=sc==0?3:sc==1?10:20;
        for(uint32_t a=0;a<A;++a){
            pos[a]={orcaFx(r,-span,span),orcaFx(r,-span,span)};vel[a]={orcaFx(r,-3,3),orcaFx(r,-3,3)};
            pref[a]={orcaFx(r,-4,4),orcaFx(r,-4,4)};rad[a]=orcaFx(r,0,1)+Fixed::fromRatio(1,4);speed[a]=orcaFx(r,0,4)+Fixed::fromRatio(1,8);
        }
        std::vector<GpuOrcaAgent> agents(A);
        for(uint32_t a=0;a<A;++a)agents[a]=packGpuOrcaAgent(pos[a],vel[a],rad[a],speed[a],pref[a]);
        std::vector<uint32_t> nb(size_t(A)*(K+1),0);
        std::vector<Vec2> want(A);std::vector<uint32_t> wantFail(A),wantCount(A);
        for(uint32_t a=0;a<A;++a){
            const uint32_t cnt=r.next()%(K+1);
            nb[size_t(a)*(K+1)]=cnt;
            std::vector<OrcaLine> lines;
            for(uint32_t j=0;j<cnt;++j){
                uint32_t b=r.next()%A;if(b==a)b=(b+1)%A;
                const bool half=r.next()%3!=0;
                nb[size_t(a)*(K+1)+1+j]=b|(half?0x80000000u:0u);
                lines.push_back(orcaAgentLine(pos[a],vel[a],rad[a],pos[b],vel[b],rad[b],invTH,invDt,half?Fixed::fromRatio(1,2):Fixed::fromInt(1)));
            }
            Vec2 res;
            const size_t fail=orcaLinearProgram2(lines,speed[a],pref[a],false,res);
            if(fail<lines.size()){orcaLinearProgram3(lines,fail,speed[a],res);++infeasible;}
            want[a]=res;wantFail[a]=uint32_t(fail);wantCount[a]=cnt;
            require(res.x.raw==orcaSolve(lines,speed[a],pref[a]).x.raw,"ORCA CPU orcaSolve",d);
        }
        Buffers b(d);GpuOrcaBuffers ob;
        ob.agents=b.upload(agents);ob.neighbours=b.upload(nb);ob.lines=b.make(size_t(A)*K*64);ob.velocities=b.make(size_t(A)*32);
        GpuOrcaParams p;p.info={A,K,0,0};
        const auto th=gpuFixedWords(invTH),dt=gpuFixedWords(invDt);p.horizon={th[0],th[1],dt[0],dt[1]};
        submit(d,[&]{return orca.encode(d,ob,p);});
        const auto out=b.read<std::array<uint32_t,4>>(ob.velocities,size_t(A)*2);
        for(uint32_t a=0;a<A;++a){
            const auto& v=out[2*a];const auto& s=out[2*a+1];
            const Vec2 got{gpuFixedFromWords(v[0],v[1]),gpuFixedFromWords(v[2],v[3])};
            require(s[0]==wantFail[a]&&s[1]==wantCount[a],"ORCA GPU lp2 failure index vs CPU",d);
            require(got.x.raw==want[a].x.raw&&got.y.raw==want[a].y.raw,"ORCA GPU velocity vs CPU",d);
        }
        agentsTotal+=A;
    }
    orca.shutdown(d);
    std::cout<<"NAV GPU ORCA parity PASS ("<<agentsTotal<<" agents, "<<infeasible<<" infeasible -> lp3; fixed-point velocities bit-identical)\n";
}
} // namespace aiverse::nav::test
