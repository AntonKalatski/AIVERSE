#include "engine/spatial/LegacyClipEnvelope.h"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <random>

using namespace aiverse::spatial;
static void check(bool ok){if(!ok){std::cerr<<"SPATIUM clip envelope failure\n";std::abort();}}
static void identity(float (&m)[16]){
    for(size_t i=0;i<16;++i)m[i]=i%5==0?1.f:0.f;
}
static bool legacyOutside(const float (&vp)[16],const LegacyClipInstance& instance){
    float clip[16]{};
    for(size_t c=0;c<4;++c)
        for(size_t r=0;r<4;++r)
            for(size_t k=0;k<4;++k)
                clip[c*4+r]+=vp[k*4+r]*instance.objectToWorld[c*4+k];
    unsigned mask=63;
    for(unsigned corner=0;corner<8;++corner){
        float p[4]={0,0,0,1},q[4]{};
        for(size_t a=0;a<3;++a)p[a]=(corner&(1u<<a))?instance.local.hi[a]:instance.local.lo[a];
        for(size_t r=0;r<4;++r)
            for(size_t k=0;k<4;++k)q[r]+=clip[k*4+r]*p[k];
        unsigned flags=0;
        for(size_t a=0;a<3;++a){
            if(q[a]<-q[3])flags|=1u<<(2*a);
            if(q[a]>q[3])flags|=1u<<(2*a+1);
        }
        mask&=flags;
    }
    return mask!=0;
}
static void verifyCorners(const LegacyClipInstance& instance,const GpuBounds& world){
    for(unsigned c=0;c<8;++c)
        for(size_t r=0;r<3;++r){
            double x=instance.objectToWorld[12+r];
            for(size_t a=0;a<3;++a)
                x+=double(instance.objectToWorld[a*4+r])*
                    ((c&(1u<<a))?instance.local.hi[a]:instance.local.lo[a]);
            check(x>=world.lo[r]&&x<=world.hi[r]);
        }
}
int main(){
    float vp[16];identity(vp);
    LegacyClipInstance instance;
    identity(instance.objectToWorld);
    instance.local.lo={-0.5f,-0.5f,-0.5f,0};
    instance.local.hi={0.5f,0.5f,0.5f,0};
    GpuBounds world;
    GpuQueryParams query;
    auto verify=[&](){
        check(affineWorldBounds(instance.local,instance.objectToWorld,world));
        verifyCorners(instance,world);
        check(legacyClipEnvelope(vp,std::span(&instance,1),query));
        check(gpuQueryVisible(world,query)||legacyOutside(vp,instance));
    };
    verify();check(gpuQueryVisible(world,query));
    instance.objectToWorld[12]=1.5f;
    verify();check(gpuQueryVisible(world,query)); // exact clip boundary
    instance.objectToWorld[12]=3.f;
    verify();check(!gpuQueryVisible(world,query));
    instance.objectToWorld[12]=0.f;
    instance.objectToWorld[0]=0.f;
    instance.objectToWorld[5]=-2.f;
    instance.objectToWorld[4]=3.f;
    verify(); // singular, mirrored and sheared
    std::mt19937 rng(341);
    std::uniform_real_distribution<float> d(-4.f,4.f),e(0.f,2.f);
    unsigned visible=0,rejected=0;
    for(unsigned i=0;i<20000;++i){
        identity(instance.objectToWorld);
        identity(vp);
        for(size_t c=0;c<4;++c)
            for(size_t r=0;r<3;++r)instance.objectToWorld[c*4+r]=d(rng);
        for(size_t a=0;a<3;++a){
            instance.local.lo[a]=d(rng);
            instance.local.hi[a]=instance.local.lo[a]+e(rng);
        }
        if(i%2){
            vp[0]=0.7f;vp[5]=1.2f;vp[10]=-1.01f;
            vp[11]=-1.f;vp[14]=-0.2f;vp[15]=0.f;
        }
        verify();
        if(gpuQueryVisible(world,query))++visible;else ++rejected;
    }
    check(visible&&rejected);
    const auto old=world;
    instance.objectToWorld[3]=0.5f;
    check(!affineWorldBounds(instance.local,instance.objectToWorld,world));
    check(world.lo==old.lo&&world.hi==old.hi);
    const auto oldQuery=query;
    check(!legacyClipEnvelope(vp,std::span(&instance,1),query));
    check(query.info==oldQuery.info&&query.planes==oldQuery.planes);
    identity(instance.objectToWorld);
    vp[0]=std::numeric_limits<float>::quiet_NaN();
    check(!legacyClipEnvelope(vp,std::span(&instance,1),query));
    for(auto& x:vp)x=0;
    check(!legacyClipEnvelope(vp,std::span(&instance,1),query));
    std::cout<<"SPATIUM legacy clip envelope PASS cases=20000 visible="<<visible
             <<" rejected="<<rejected<<"\n";
}
