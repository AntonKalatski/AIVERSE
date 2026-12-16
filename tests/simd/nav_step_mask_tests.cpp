// SIMD parity: gridStepMasks on every compiled backend equals gridStepMaskRef (the canStep/stepOk test of grid A*)
// for every cell, on random planes (full int8 level range and small cliff levels, ramps, blocked cells), whole grids
// and random dirty rectangles, with and without the cliff-level rule. Sphere grids: sphereStepMasks equals
// sphereStepMaskRef on random neighbour tables (missing neighbours, ranges that are not block multiples), and on a
// flat grid's own neighbour table the sphere masks equal the flat ones.
#include "engine/nav/GridStepMasks.h"
#include <cstdio>
#include <vector>

using namespace aiverse::nav;
using aiverse::simd::SimdBackend;
static uint32_t rng=0x1234567u;
static uint32_t next(){rng^=rng<<13u;rng^=rng>>17u;rng^=rng<<5u;return rng;}
int main(){
    int failures=0,runs=0;
    const SimdBackend backends[]={SimdBackend::Scalar,SimdBackend::Sse2,SimdBackend::Avx2,SimdBackend::Neon,SimdBackend::Wasm128,SimdBackend::Auto};
    for(int round=0;round<400;++round){
        const int w=1+int(next()%(round<200?40u:260u)),h=1+int(next()%(round<200?40u:90u));
        const size_t n=size_t(w)*size_t(h);
        std::vector<uint8_t> pass(n),ramp(n);std::vector<int8_t> level(n);
        const bool wide=round%3==0;
        for(size_t i=0;i<n;++i){
            pass[i]=next()%6u?0xFF:0;ramp[i]=next()%5u==0u?0xFF:0;
            level[i]=wide?int8_t(next()&0xFFu):int8_t(next()%4u);
        }
        GridStepPlanes g{w,h,pass.data(),level.data(),ramp.data(),round%4!=0};
        std::vector<uint8_t> want(n);
        for(int y=0;y<h;++y)for(int x=0;x<w;++x)want[size_t(y*w+x)]=gridStepMaskRef(g,x,y);
        for(auto be:backends){
            if(!aiverse::simd::simdBackendAvailable(be))continue;
            ++runs;
            std::vector<uint8_t> got(n,0x5A);
            gridStepMasks(g,got.data(),0,0,w-1,h-1,be);
            if(got!=want){++failures;std::printf("FAIL full %s %dx%d\n",aiverse::simd::simdBackendName(be),w,h);}
            // dirty rectangle: only cells inside change
            std::vector<uint8_t> part(n,0x5A);
            const int x0=int(next()%uint32_t(w))-2,y0=int(next()%uint32_t(h))-2,x1=x0+int(next()%40u),y1=y0+int(next()%20u);
            gridStepMasks(g,part.data(),x0,y0,x1,y1,be);
            for(int y=0;y<h;++y)for(int x=0;x<w;++x){
                const bool inside=x>=x0&&x<=x1&&y>=y0&&y<=y1;
                const uint8_t expect=inside?want[size_t(y*w+x)]:0x5A;
                if(part[size_t(y*w+x)]!=expect){++failures;std::printf("FAIL rect %s %dx%d at %d,%d\n",aiverse::simd::simdBackendName(be),w,h,x,y);y=h;break;}
            }
        }
    }
    for(int round=0;round<200;++round){
        const bool flatTable=round%4==1;
        const int w=1+int(next()%70u),h=1+int(next()%50u);
        const int n=flatTable?w*h:1+int(next()%3000u);
        const size_t sn=size_t(n);
        std::vector<uint8_t> pass(sn),ramp(sn);std::vector<int8_t> level(sn);std::vector<int32_t> nb(sn*8);
        const bool wide=round%3==0;
        for(int i=0;i<n;++i){
            pass[size_t(i)]=next()%6u?0xFF:0;ramp[size_t(i)]=next()%5u==0u?0xFF:0;
            level[size_t(i)]=wide?int8_t(next()&0xFFu):int8_t(next()%4u);
            for(int k=0;k<8;++k){
                if(flatTable){
                    const int x=i%w+kCellDx[k],y=i/w+kCellDy[k];
                    nb[size_t(i)*8+size_t(k)]=x>=0&&y>=0&&x<w&&y<h?y*w+x:-1;
                }else nb[size_t(i)*8+size_t(k)]=next()%9u==0u?-1:int32_t(next()%uint32_t(n));
            }
        }
        const bool rule=round%5!=0;
        SphereStepPlanes p{n,nb.data(),pass.data(),level.data(),ramp.data(),rule};
        std::vector<uint8_t> want(sn);
        for(int c=0;c<n;++c)want[size_t(c)]=sphereStepMaskRef(p,c);
        if(flatTable){
            GridStepPlanes g{w,h,pass.data(),level.data(),ramp.data(),rule};
            for(int c=0;c<n;++c)if(gridStepMaskRef(g,c%w,c/w)!=want[size_t(c)]){++failures;std::printf("FAIL sphere-vs-flat %dx%d at %d\n",w,h,c);break;}
        }
        for(auto be:backends){
            if(!aiverse::simd::simdBackendAvailable(be))continue;
            ++runs;
            std::vector<uint8_t> got(sn,0x5A);
            sphereStepMasks(p,got.data(),0,n,be);
            if(got!=want){++failures;std::printf("FAIL sphere %s n=%d\n",aiverse::simd::simdBackendName(be),n);}
            const int a=int(next()%uint32_t(n)),b=a+int(next()%400u);
            std::vector<uint8_t> part(sn,0x5A);
            sphereStepMasks(p,part.data(),a,b,be);
            for(int c=0;c<n;++c){
                const uint8_t expect=c>=a&&c<b?want[size_t(c)]:0x5A;
                if(part[size_t(c)]!=expect){++failures;std::printf("FAIL sphere range %s n=%d at %d\n",aiverse::simd::simdBackendName(be),n,c);break;}
            }
        }
    }
    std::printf("nav_step_mask_simd: widest=%s runs=%d failures=%d\n",aiverse::simd::simdBackendName(aiverse::simd::simdWidestBackend()),runs,failures);
    return failures?1:0;
}
