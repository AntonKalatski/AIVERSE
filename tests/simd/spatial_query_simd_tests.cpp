// SIMD parity: spatialQueryFlags / spatialQueryCollect on every compiled backend equal the scalar oracle
// (gpuQueryVisible, validGpuBounds) per element, bit for bit, including NaN, infinities, inverted and huge bounds.
#include "engine/spatial/SpatialSimd.h"
#include <cmath>
#include <cstdio>
#include <limits>

using namespace aiverse::spatial;
using aiverse::simd::SimdBackend;
static uint32_t rng=0x9e3779b9u;
static uint32_t next(){rng^=rng<<13u;rng^=rng>>17u;rng^=rng<<5u;return rng;}
static float coord(){
    switch(next()%64u){
        case 0: return std::numeric_limits<float>::quiet_NaN();
        case 1: return std::numeric_limits<float>::infinity();
        case 2: return -std::numeric_limits<float>::infinity();
        case 3: return 2e15f;
        case 4: return -0.f;
        case 5: return kGpuCoordinateLimit;
        default: return float(int32_t(next()%200001u)-100000)*0.01f;
    }
}
int main(){
    int failures=0; size_t checked=0;
    const SimdBackend backends[]={SimdBackend::Scalar,SimdBackend::Sse2,SimdBackend::Avx2,SimdBackend::Neon,SimdBackend::Wasm128,SimdBackend::Auto};
    for(int round=0;round<400;++round){
        const size_t n=size_t(next()%67u);
        std::vector<GpuBounds> b(n);
        for(auto& x:b){
            for(int a=0;a<3;++a){
                float lo=coord(),hi=coord();
                if(next()%4u!=0u&&lo>hi)std::swap(lo,hi);
                if(next()%8u==0u){lo=float(int(next()%100))*.5f;hi=lo;}   // touching / degenerate
                x.lo[a]=lo;x.hi[a]=hi;
            }
            x.lo[3]=coord();x.hi[3]=coord();   // padding lane is ignored
        }
        GpuQueryParams p{};p.info[0]=uint32_t(n);
        if(round%2==0){
            p.info[1]=uint32_t(QueryMode::Aabb);
            for(int a=0;a<3;++a){float lo=float(int(next()%400)-200)*2.5f;p.box.lo[a]=lo;p.box.hi[a]=lo+float(next()%800)*.5f;}
        }else{
            p.info[1]=uint32_t(QueryMode::Frustum);p.info[2]=1u+next()%6u;
            for(uint32_t i=0;i<p.info[2];++i)
                for(int c=0;c<4;++c){
                    float v=float(int32_t(next()%20001u)-10000)*(c==3?.37f:1e-4f);
                    if(next()%16u==0u)v=c==3?0.f:-0.f;
                    p.planes[i][c]=v;
                }
        }
        std::vector<uint8_t> want(n);
        for(size_t i=0;i<n;++i)
            want[i]=uint8_t((gpuQueryVisible(b[i],p)?kSpatialQueryVisible:0u)|(validGpuBounds(b[i])?0u:kSpatialQueryInvalid));
        for(auto be:backends){
            if(!aiverse::simd::simdBackendAvailable(be))continue;
            std::vector<uint8_t> got(n,0xff);
            spatialQueryFlags(b,p,got,be);
            std::vector<uint32_t> ids;const uint32_t inv=spatialQueryCollect(b,p,ids,be);
            std::vector<uint32_t> wantIds;uint32_t wantInv=0;
            for(size_t i=0;i<n;++i){if(want[i]&kSpatialQueryVisible)wantIds.push_back(uint32_t(i));wantInv+=(want[i]&kSpatialQueryInvalid)?1u:0u;}
            if(got!=want||ids!=wantIds||inv!=wantInv){
                ++failures;
                for(size_t i=0;i<n;++i)if(got[i]!=want[i]){std::printf("FAIL %s round %d item %zu got %u want %u\n",aiverse::simd::simdBackendName(be),round,i,got[i],want[i]);break;}
                if(ids!=wantIds||inv!=wantInv)std::printf("FAIL %s round %d collect\n",aiverse::simd::simdBackendName(be),round);
            }
            checked+=n;
        }
    }
    std::printf("spatial_query_simd: widest=%s checked=%zu failures=%d\n",
                aiverse::simd::simdBackendName(aiverse::simd::simdWidestBackend()),checked,failures);
    return failures?1:0;
}
