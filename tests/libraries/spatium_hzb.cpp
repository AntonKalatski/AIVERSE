// SPATIUM HZB occlusion CPU reference: pyramid build and conservative box test.
#include "engine/spatial/HzbOcclusion.h"
#include <cstdlib>
#include <iostream>
#include <limits>

using namespace aiverse::spatial;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM HZB failure: "<<what<<"\n";std::exit(1);}}
static std::array<float,16> ortho(HzbConvention c){
    std::array<float,16> m{};
    m[0]=1.f/32;m[12]=-1;m[5]=1.f/32;m[13]=-1;m[15]=1;
    if(c.zeroToOneClip)m[10]=1.f/64;else{m[10]=1.f/32;m[14]=-1;}
    return m;
}
static void run(HzbConvention c){
    constexpr uint32_t w=64,h=64;
    std::vector<float> depth(w*h,1.f);
    for(uint32_t y=8;y<56;++y)for(uint32_t x=8;x<56;++x)depth[y*w+x]=0.25f; // occluder, depth 16/64
    const auto p=buildHzbPyramid(depth,w,h,c,8);
    check(p.levelCount()>=3,"levels");
    for(uint32_t l=1;l<p.levelCount();++l)
        for(uint32_t y=0;y<p.height[l];++y)for(uint32_t x=0;x<p.width[l];++x){
            const uint32_t b=1u<<c.levelShift;float m=0;
            for(uint32_t j=0;j<b;++j)for(uint32_t i=0;i<b;++i)
                if(x*b+i<p.width[l-1]&&y*b+j<p.height[l-1])m=std::max(m,p.at(l-1,x*b+i,y*b+j));
            check(p.at(l,x,y)==m,"level is the farthest of its footprint");
        }
    const auto m=ortho(c);
    // Box space: x,y in [0,64] == pixels; depth = z/64 (both conventions).
    check(hzbBoxHidden(p,m,{20,20,30},{30,30,40}),"behind occluder");
    check(!hzbBoxHidden(p,m,{20,20,4},{30,30,10}),"in front of occluder");
    check(!hzbBoxHidden(p,m,{2,20,30},{12,30,40}),"overlaps the far border");
    check(!hzbBoxHidden(p,m,{20,20,16},{30,30,40}),"touching occluder depth (bias)");
    check(!hzbBoxHidden(p,m,{20,20,-4},{30,30,40}),"crosses the near plane");
    check(!hzbBoxHidden(p,m,{30,20,30},{20,30,40}),"inverted box");
    check(!hzbBoxHidden(p,m,{std::numeric_limits<float>::quiet_NaN(),20,30},{30,30,40}),"NaN box");
    // A NaN depth sample becomes "far" and must reveal the box.
    auto holed=depth;holed[25*w+25]=holed[38*w+25]=std::numeric_limits<float>::quiet_NaN(); // both y conventions
    const auto q=buildHzbPyramid(holed,w,h,c,8);
    check(!hzbBoxHidden(q,m,{20,20,30},{30,30,40}),"NaN depth sample is a hole");
    // Monotonic: anything hidden stays hidden when pushed further back.
    for(float z=17;z<60;z+=3)check(hzbBoxHidden(p,m,{20,20,z},{30,30,z+1})==(z>16.1f),"depth monotonic");
}
int main(){
    run(HzbConvention::halving());
    run(HzbConvention::metalTiled());
    check(!buildHzbPyramid(std::vector<float>(3),2,2,HzbConvention::halving(),4).levelCount(),"size mismatch rejected");
    check(hzbHiddenGlsl(HzbConvention::halving()).find("HZB_DEPTH")!=std::string::npos,"GLSL source uses HZB_DEPTH");
    check(hzbHiddenMsl(HzbConvention::metalTiled()).find("HZB_PARAMS")!=std::string::npos,"MSL source uses HZB_PARAMS");
    std::cout<<"SPATIUM HZB CPU reference PASS\n";
}
