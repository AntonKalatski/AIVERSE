#include "engine/render/StrataMetalFrameCost.h"
#include <cstdlib>
#include <limits>
using namespace aiverse::render::strata;
static void check(bool ok){if(!ok)std::abort();}
int main(){
    int device=0,scope=0,source=0,renderer=0,otherDevice=0;
    MetalFrameCostKey key{1,2,3,800,600,5,2};
    key.device=&device;key.scope=&scope;key.source=&source;key.renderer=&renderer;
    key.capacity=8;key.errorPixels=.01f;key.clipDepthZeroToOne=true;
    float matrix[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    key.setProjection(matrix);
    check(key.setProbe(0,123,matrix));matrix[12]=2;
    check(key.setProbe(1,124,matrix));check(key.valid());
    check(!key.setProbe(2,125,matrix));check(!key.setProbe(1,0,matrix));
    MetalFrameCostSample a{key,MetalFrameRoute::Legacy,1,4,8,0,0,true,true};
    MetalFrameCostSample b{key,MetalFrameRoute::SpatialIcb,2,4,5,2,0,true,true};
    MetalFrameCostPolicy p;
    check(!p.prefer(key,2,true));
    for(uint32_t i=0;i<5;++i){
        a.frame=2*i+1;b.frame=a.frame+1;
        check(p.record(a,b));check(!p.record(a,b));
        check(p.prefer(key,b.frame,true)==(i==4));
    }
    check(p.pairs()==5&&p.cpuRatio()==1&&p.gpuRatio()==.625);
    check(!p.prefer(key,10,false));check(!p.prefer(key,9,true));
    check(p.prefer(key,250,true));check(!p.prefer(key,251,true));
    auto other=key;++other.workloadEpoch;check(!p.prefer(other,10,true));
    auto reject=[&](MetalFrameCostKey k){check(!p.prefer(k,10,true));};
    auto k=key;k.device=&otherDevice;reject(k);k=key;k.scope=&otherDevice;reject(k);
    k=key;k.source=&otherDevice;reject(k);k=key;k.renderer=&otherDevice;reject(k);
    k=key;++k.capacity;reject(k);k=key;k.errorPixels=.02f;reject(k);
    k=key;k.clipDepthZeroToOne=false;reject(k);k=key;k.projection[0]=0;reject(k);
    k=key;k.worlds[1][12]=0;reject(k);k=key;k.tokens[1]=125;reject(k);
    k=key;k.tokens[1]=k.tokens[0];check(!k.valid());
    k=key;k.worlds[0][0]=std::bit_cast<uint32_t>(std::numeric_limits<float>::quiet_NaN());check(!k.valid());
    k=key;k.capacity=0;check(!k.valid());k=key;k.device=nullptr;check(!k.valid());
    a.frame=11;b.frame=12;
    auto bad=b;bad.physical=false;check(!p.record(a,bad));
    bad=b;bad.complete=false;check(!p.record(a,bad));
    bad=b;bad.submitted=1;check(!p.record(a,bad));
    bad=b;bad.hostFallbacks=1;check(!p.record(a,bad));
    bad=b;bad.gpuMs=std::numeric_limits<double>::quiet_NaN();check(!p.record(a,bad));
    bad=b;bad.cpuMs=0;check(!p.record(a,bad));
    bad=b;bad.key=other;check(!p.record(a,bad));
    bad=b;bad.frame=20;check(!p.record(a,bad));
    check(!p.record(b,a));check(p.pairs()==5);
    p.reset();b.cpuMs=8;
    for(uint32_t i=0;i<5;++i){a.frame=2*i+1;b.frame=a.frame+1;check(p.record(a,b));}
    check(!p.prefer(key,10,true));
    a.frame=300;b.frame=301;b.cpuMs=4;
    check(p.record(a,b)&&p.pairs()==1&&!p.prefer(key,301,true));
    a.frame=302;b.frame=303;a.key=b.key=other;
    check(p.record(a,b)&&p.pairs()==1&&!p.prefer(key,303,true));
    check(!p.record(a,b));
}
