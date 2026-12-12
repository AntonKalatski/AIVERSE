#pragma once
#include "compute_gpu_common.h"
#include "engine/fx/SpectraFxGpuEvolution.h"
#include <algorithm>

// fx.particle_evolution: the SpectraFX evolution kernel (one body for Metal, Vulkan and GLES 3.1,
// engine/fx/SpectraFxComputeShaders.h) against its C++ twin spectraFxEvolveParticle. Presentation-only float
// work, so the check is a tolerance (no fixed point): GPU compilers may contract a*b+c into one FMA, which moves
// the last bits; ground bounces and expiry flags may flip only for particles that sit exactly on a boundary.
namespace aiverse::computegpu::test {
namespace fxevo {
inline float unit(Rng& r){return float(r.next()%1000003u)/1000003.0f;}
}
inline void runFxEvolution(gfx::Device& d){
    using namespace aiverse::fx;
    const bool vulkan=d.info().backend==gfx::Backend::Vulkan;
    if(vulkan&&!d.supportsStorageTexture(gfx::PixelFormat::RGBA32F,gfx::TextureDimension::Texture2D)){
        std::cout<<"fx particle evolution: SKIP (no writable RGBA32F on this Vulkan device)\n";return;
    }
    const bool gles=d.info().backend==gfx::Backend::GLES3;
    const bool impacts=!vulkan;   // Vulkan refuses impact feedback (no readback route there)
    Rng r(0x5fe7u);
    // 3000 slots: live, dormant (lifetime 0), nearly expired and fresh particles, a third below the bounce plane.
    std::vector<SpectraFxGpuSeed> seeds(3000);
    for(size_t i=0;i<seeds.size();++i){
        auto& s=seeds[i];
        s.position={fxevo::unit(r)*40-20,fxevo::unit(r)*12-2,fxevo::unit(r)*40-20};
        s.velocity={fxevo::unit(r)*16-8,fxevo::unit(r)*20-6,fxevo::unit(r)*16-8};
        s.lifetime=i%11==0?0.0f:0.05f+fxevo::unit(r)*3;
        s.age=s.lifetime*fxevo::unit(r)*(i%5==0?0.98f:0.5f);
    }
    SpectraFxGpuEvolution gpu;
    require(gpu.init(d,seeds,impacts),"fx evolution init ("+gpu.lastError()+")",d);
    SpectraFxGpuEnvironment env;
    env.acceleration={0.5f,-9.81f,-0.25f};env.damping=0.985f;env.collideGround=true;env.groundHeight=0.25f;
    env.restitution=0.4f;env.tangentRetention=0.75f;env.reportImpacts=impacts;
    SpectraFxEvolutionParams p;
    p.dt=1.0f/60.0f;p.damping=env.damping;p.acceleration=env.acceleration;p.collideGround=true;
    p.groundHeight=env.groundHeight;p.restitution=env.restitution;p.tangentRetention=env.tangentRetention;
    std::vector<render::float4> pos(seeds.size()),vel(seeds.size());
    for(size_t i=0;i<seeds.size();++i){
        pos[i]={seeds[i].position.x,seeds[i].position.y,seeds[i].position.z,seeds[i].age};
        vel[i]={seeds[i].velocity.x,seeds[i].velocity.y,seeds[i].velocity.z,seeds[i].lifetime};
    }
    std::vector<float> remaining(seeds.size());
    std::vector<uint8_t> hit(seeds.size());
    constexpr int kSteps=90;
    for(int step=0;step<kSteps;++step){
        submit(d,[&]{return gpu.step(p.dt,env)||(std::cout<<gpu.lastError()<<'\n',false);});
        for(size_t i=0;i<seeds.size();++i)hit[i]=spectraFxEvolveParticle(pos[i],vel[i],p,remaining[i])?1:0;
    }
    std::vector<render::float4> gp(seeds.size()),gv(seeds.size());
    require(d.readBuffer(gpu.positionBuffer(),gp.data(),gp.size()*sizeof(render::float4)),"read positions",d);
    require(d.readBuffer(gpu.velocityBuffer(),gv.data(),gv.size()*sizeof(render::float4)),"read velocities",d);
    double maxErr=0;size_t over=0;
    auto cmp=[&](float g,float c){
        const double e=std::abs(double(g)-double(c));
        maxErr=std::max(maxErr,e);
        if(!std::isfinite(g)||e>2e-3+2e-4*std::abs(double(c)))++over;
    };
    for(size_t i=0;i<seeds.size();++i){
        cmp(gp[i].x,pos[i].x);cmp(gp[i].y,pos[i].y);cmp(gp[i].z,pos[i].z);cmp(gp[i].w,pos[i].w);
        cmp(gv[i].x,vel[i].x);cmp(gv[i].y,vel[i].y);cmp(gv[i].z,vel[i].z);cmp(gv[i].w,vel[i].w);
    }
    // Boundary particles (a bounce one step apart) may differ; never more than 0.5% of the components.
    if(over>seeds.size()*8/200)
        throw std::runtime_error("fx particle evolution: "+std::to_string(over)+" components beyond tolerance, max error "+std::to_string(maxErr));
    size_t flagDiff=0;
    if(impacts){
        std::vector<render::float4> ev(seeds.size());
        require(d.readBuffer(gpu.impactBuffer(),ev.data(),ev.size()*sizeof(render::float4)),"read impacts",d);
        for(size_t i=0;i<seeds.size();++i)if((ev[i].w>0.5f)!=(hit[i]!=0))++flagDiff;
        if(flagDiff>seeds.size()/200)throw std::runtime_error("fx particle evolution: impact flags differ for "+std::to_string(flagDiff)+" particles");
    }
    double maxRemaining=0;
    if(gles){
        std::vector<render::float4> out(seeds.size());
        require(d.readBuffer(gpu.renderBuffer(),out.data(),out.size()*sizeof(render::float4)),"read render output",d);
        for(size_t i=0;i<seeds.size();++i)maxRemaining=std::max(maxRemaining,std::abs(double(out[i].w)-double(remaining[i])));
        if(maxRemaining>1e-3)throw std::runtime_error("fx particle evolution: render output differs, max "+std::to_string(maxRemaining));
    }
    gpu.shutdown();
    std::cout<<"fx particle evolution: "<<seeds.size()<<" particles x "<<kSteps<<" steps, max error "<<maxErr
             <<", components over tolerance "<<over<<(impacts?", impact flag differences "+std::to_string(flagDiff):std::string())
             <<(gles?", render output max error "+std::to_string(maxRemaining):std::string())<<" OK\n";
}
} // namespace aiverse::computegpu::test
