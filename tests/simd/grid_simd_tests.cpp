// SIMD parity: gridPropagate and gridMorphology on every compiled backend equal the Scalar reference bit for bit
// (random grids including widths/heights below and around the vector width, both connectivities).
#include "libraries/include/aiverselib/algorithms/GridFields.h"
#include <cstdio>

using namespace aiverse::lib;
using aiverse::simd::SimdBackend;
static uint32_t rng=0x2545f491u;
static uint32_t next(){rng^=rng<<13u;rng^=rng>>17u;rng^=rng<<5u;return rng;}
int main(){
    int failures=0,runs=0;
    const SimdBackend backends[]={SimdBackend::Sse2,SimdBackend::Avx2,SimdBackend::Neon,SimdBackend::Wasm128,SimdBackend::Auto};
    for(int round=0;round<300;++round){
        const size_t w=1+next()%(round<150?40u:300u),h=1+next()%(round<150?40u:120u);
        std::vector<uint8_t> pass(w*h),mask(w*h);std::vector<uint32_t> src(w*h);
        for(size_t i=0;i<w*h;++i){
            pass[i]=next()%5u!=0u?uint8_t(1+next()%3u):0u;    // nonzero values other than 1 also mean passable
            mask[i]=next()%3u==0u?uint8_t(next()%4u):0u;      // nonzero values other than 1 also mean set
            const uint32_t r=next();src[i]=r%7u==0u?r:(r%11u==0u?0xffffffffu-r%64u:r%1000u);
        }
        const uint32_t loss=round%9==0?0u:(round%13==0?0xfffffff0u:next()%300u);
        const size_t iters=1+next()%12u;
        for(auto mode:{GridConnectivity::Four,GridConnectivity::Eight}){
            const auto wantP=gridPropagate(w,h,pass,src,loss,iters,mode,SimdBackend::Scalar);
            for(auto op:{GridMorphology::Dilate,GridMorphology::Erode}){
                const auto wantM=gridMorphology(w,h,mask,op,1+next()%3u,mode,SimdBackend::Scalar);
                (void)wantM;
            }
            for(auto be:backends){
                if(!aiverse::simd::simdBackendAvailable(be))continue;
                ++runs;
                if(gridPropagate(w,h,pass,src,loss,iters,mode,be)!=wantP){++failures;std::printf("FAIL propagate %s %zux%zu\n",aiverse::simd::simdBackendName(be),w,h);}
                for(auto op:{GridMorphology::Dilate,GridMorphology::Erode})
                    for(size_t it:{size_t(1),size_t(3)})
                        if(gridMorphology(w,h,mask,op,it,mode,be)!=gridMorphology(w,h,mask,op,it,mode,SimdBackend::Scalar)){
                            ++failures;std::printf("FAIL morphology %s %zux%zu op %d\n",aiverse::simd::simdBackendName(be),w,h,int(op));}
            }
        }
    }
    std::printf("grid_simd: widest=%s runs=%d failures=%d\n",aiverse::simd::simdBackendName(aiverse::simd::simdWidestBackend()),runs,failures);
    return failures?1:0;
}
