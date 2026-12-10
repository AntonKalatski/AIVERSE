// SPATIUM CPU occlusion raster: conservative occluder depth + HZB box tests.
#include "engine/spatial/CpuOcclusionRaster.h"
#include <cstdlib>
#include <iostream>
#include <random>

using namespace aiverse::spatial;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM CPU occlusion failure: "<<what<<"\n";std::exit(1);}}
// Orthographic: x,y in [0,128] -> clip [-1,1], depth = z/128.
static std::array<float,16> ortho(){std::array<float,16> m{};m[0]=1.f/64;m[12]=-1;m[5]=1.f/64;m[13]=-1;m[10]=1.f/64;m[14]=-1;m[15]=1;return m;}
// Perspective (GL): camera at origin looking down -z, near 1, far 1000.
static std::array<float,16> perspective(){
    const float n=1,f=1000;std::array<float,16> m{};
    m[0]=1;m[5]=1;m[10]=-(f+n)/(f-n);m[11]=-1;m[14]=-2*f*n/(f-n);return m;
}
static void quad(std::vector<std::array<float,3>>& p,std::vector<uint32_t>& idx,float x0,float y0,float x1,float y1,float z){
    const uint32_t b=uint32_t(p.size());
    p.push_back({x0,y0,z});p.push_back({x1,y0,z});p.push_back({x1,y1,z});p.push_back({x0,y1,z});
    for(uint32_t k:{0u,1u,2u,0u,2u,3u})idx.push_back(b+k);
}
// Exact visibility oracle for the ortho scene: a box is truly hidden iff its
// screen rectangle is inside an occluder rectangle that is in front of it.
int main(){
    {
        CpuOcclusionRaster r(128,128);
        std::vector<std::array<float,3>> p;std::vector<uint32_t> idx;
        quad(p,idx,20,20,100,90,32);   // wall at depth 0.25
        check(r.addOccluder(p,idx,ortho())==2,"two triangles drawn");
        const auto h=r.pyramid();
        const auto m=ortho();
        check(hzbBoxHidden(h,m,{40,40,64},{60,60,80}),"box behind wall hidden");
        check(!hzbBoxHidden(h,m,{40,40,10},{60,60,20}),"box in front visible");
        check(!hzbBoxHidden(h,m,{95,40,64},{110,60,80}),"box past the wall edge visible");
        // Partial-pixel edges never claim occlusion: wall at fractional coords.
        CpuOcclusionRaster f(128,128);
        std::vector<std::array<float,3>> q;std::vector<uint32_t> qi;
        quad(q,qi,20.5f,20.5f,40.5f,40.5f,32);
        f.addOccluder(q,qi,m);
        for(uint32_t y=0;y<128;++y)for(uint32_t x=0;x<128;++x){
            const bool full=x>=21&&x<40&&y>=21&&y<40;
            check((f.depth()[y*128+x]<1.f)==full,"only fully covered pixels written");
        }
        // Randomised soundness: never report hidden if any part is uncovered.
        std::mt19937 rng(3);
        size_t hidden=0;
        for(int i=0;i<20000;++i){
            const float x=float(rng()%120),y=float(rng()%120),z=float(1+rng()%126);
            const float w=float(1+rng()%20),hgt=float(1+rng()%20);
            const bool isHidden=hzbBoxHidden(h,m,{x,y,z},{x+w,y+hgt,std::min(z+4.f,127.f)});
            const bool inside=x>=20&&y>=20&&x+w<=100&&y+hgt<=90&&z>32;
            if(isHidden)check(inside,"hidden implies fully behind the wall");
            hidden+=isHidden;
        }
        check(hidden>1000,"occlusion actually culls");
    }
    {
        // Near-plane crossing occluders are skipped; perspective walls work.
        CpuOcclusionRaster r(256,256);
        std::vector<std::array<float,3>> p;std::vector<uint32_t> idx;
        quad(p,idx,-50,-50,50,50,-10);       // wall 10 units ahead
        quad(p,idx,-50,-50,50,50,5);         // behind the camera: skipped
        check(r.addOccluder(p,idx,perspective())==2,"only the front wall drawn");
        const auto h=r.pyramid();
        check(hzbBoxHidden(h,perspective(),{-2,-2,-60},{2,2,-50}),"box behind wall hidden (perspective)");
        check(!hzbBoxHidden(h,perspective(),{-2,-2,-8},{2,2,-5}),"box in front visible (perspective)");
        check(!hzbBoxHidden(h,perspective(),{-2,-2,-60},{2,2,3}),"box crossing near plane visible");
    }
    std::cout<<"SPATIUM CPU occlusion raster PASS\n";
}
