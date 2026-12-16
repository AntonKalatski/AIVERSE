// SIMD before/after measurements (docs/simd.md). "before" is the scalar reference path that the code ran until
// the SIMD pass; every vector result is checked against it before timing. Timings are diagnostic, median of runs.
#include "engine/spatial/SpatialSimd.h"
#include "libraries/include/aiverselib/algorithms/GridFields.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>

using namespace aiverse;
using aiverse::simd::SimdBackend;
using Clock=std::chrono::steady_clock;
static uint32_t rng=12345u;
static uint32_t next(){rng^=rng<<13u;rng^=rng>>17u;rng^=rng<<5u;return rng;}
static double medianUs(int runs,const std::function<void()>& fn){
    std::vector<double> t;
    for(int r=0;r<runs;++r){auto s=Clock::now();fn();t.push_back(std::chrono::duration<double,std::micro>(Clock::now()-s).count());}
    std::sort(t.begin(),t.end());return t[t.size()/2];
}
static const SimdBackend kVector[]={SimdBackend::Sse2,SimdBackend::Avx2,SimdBackend::Neon,SimdBackend::Wasm128};
static int bad=0;
static void row(const char* kernel,const char* size,double before,SimdBackend be,double after){
    std::printf("%s,%s,%.1f,%s,%.1f,%.2fx\n",kernel,size,before,aiverse::simd::simdBackendName(be),after,before/after);
}
int main(){
    std::printf("kernel,size,scalar_us,backend,simd_us,speedup\n");
    // SPATIUM flat query scan: 65536 boxes, AABB query and 6-plane frustum.
    {
        const uint32_t n=65536;std::vector<spatial::GpuBounds> b(n);
        for(auto& x:b)for(int a=0;a<3;++a){float v=float(next()%100000u)*.1f-5000.f;x.lo[a]=v;x.hi[a]=v+float(next()%50u)*.1f;}
        for(int mode=0;mode<2;++mode){
            spatial::GpuQueryParams p{};p.info[0]=n;
            if(mode==0){p.info[1]=0;p.box={{-1500,-1500,-1500,0},{1500,1500,1500,0}};}
            else{p.info[1]=1;p.info[2]=6;
                const float pl[6][4]={{1,0,0,2000},{-1,0,0,2000},{0,1,0,2000},{0,-1,0,2000},{.6f,0,.8f,1500},{-.6f,0,-.8f,3000}};
                for(int i=0;i<6;++i)for(int c=0;c<4;++c)p.planes[i][c]=pl[i][c];}
            std::vector<uint32_t> want,got;
            const double before=medianUs(15,[&]{want.clear();for(uint32_t i=0;i<n;++i)if(spatial::spatialVisibleSimd(b[i],p))want.push_back(i);});
            for(auto be:kVector){
                if(!aiverse::simd::simdBackendAvailable(be))continue;
                const double after=medianUs(15,[&]{got.clear();spatial::spatialQueryCollect(b,p,got,be);});
                if(got!=want){++bad;std::printf("MISMATCH spatial %d %s\n",mode,aiverse::simd::simdBackendName(be));}
                row(mode==0?"spatium_query_aabb":"spatium_query_frustum6","65536",before,be,after);
            }
        }
    }
    // Exact grid fields: 512x512 (the validGrid maximum), 16 propagation passes, 4 morphology passes.
    {
        const size_t w=512,h=512;std::vector<uint8_t> pass(w*h),mask(w*h);std::vector<uint32_t> src(w*h);
        for(size_t i=0;i<w*h;++i){pass[i]=next()%10u!=0u;mask[i]=next()%6u==0u;src[i]=next()%97u==0u?60000u+next()%5000u:0u;}
        for(auto mode:{lib::GridConnectivity::Four,lib::GridConnectivity::Eight}){
            const char* m=mode==lib::GridConnectivity::Four?"4":"8";
            std::optional<std::vector<uint32_t>> wantP,gotP;
            const double before=medianUs(7,[&]{wantP=lib::gridPropagate(w,h,pass,src,500,16,mode,SimdBackend::Scalar);});
            std::optional<std::vector<uint8_t>> wantD,gotD;
            const double beforeD=medianUs(7,[&]{wantD=lib::gridMorphology(w,h,mask,lib::GridMorphology::Dilate,4,mode,SimdBackend::Scalar);});
            for(auto be:kVector){
                if(!aiverse::simd::simdBackendAvailable(be))continue;
                const double after=medianUs(7,[&]{gotP=lib::gridPropagate(w,h,pass,src,500,16,mode,be);});
                if(gotP!=wantP){++bad;std::printf("MISMATCH propagate\n");}
                row(mode==lib::GridConnectivity::Four?"grid_propagate_4":"grid_propagate_8","512x512x16",before,be,after);
                const double afterD=medianUs(7,[&]{gotD=lib::gridMorphology(w,h,mask,lib::GridMorphology::Dilate,4,mode,be);});
                if(gotD!=wantD){++bad;std::printf("MISMATCH morphology\n");}
                row(mode==lib::GridConnectivity::Four?"grid_dilate_4":"grid_dilate_8","512x512x4",beforeD,be,afterD);
            }
            (void)m;
        }
    }
    return bad?1:0;
}
