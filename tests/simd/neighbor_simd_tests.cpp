#include "engine/spatial/GpuNeighborGrid.h"
#include <cstdio>
#include <random>
using namespace aiverse;
using namespace spatial;

// Independent all-pairs oracle. One cell forces tied distances and truncated rows.
static bool check(simd::SimdBackend backend) {
    std::mt19937 rng(312);
    GpuNeighborScratch scratch;
    std::vector<uint32_t> result;
    for (uint32_t r : {1u,4112u,32767u}) for (unsigned count=0;count<=33;++count) {
        GpuNeighborParams p{{-5,-3,-1,0},{1,1,1,1},{count,r,r,count%9}};
        std::vector<neighbor_detail::Point> points(count);
        for (auto& q:points)
            for (auto& x:q) x=int(rng()%(r*2+1))-int(r);
        if(count>7) {
            points[0]={}; points[1]={int(r),0,0,9}; points[2]={-int(r),0,0,8};
            points[3]={int(r)+1,0,0,0}; points[4]={1<<30,0,0,0}; points[5]={-(1<<30),0,0,0};
            points[6]=points[7];
        }
        for (bool nearest:{true,false}) {
            gpuNeighborReferenceInto(points,p,result,scratch,nearest,backend);
            const auto stride=p.info[3]+1;
            std::vector<uint32_t> expected(count*stride);
            for (unsigned i=0;i<count;++i) {
                std::vector<std::pair<uint64_t,unsigned>> hits;
                for (unsigned j=0;j<count;++j) {
                    uint64_t d2=0;
                    for (int k=0;k<3;++k) {
                        auto d=int64_t(points[i][k])-points[j][k];
                        d2+=uint64_t(d*d);
                    }
                    if(i!=j && d2<=r*r) hits.emplace_back(d2,j);
                }
                if(nearest) std::sort(hits.begin(),hits.end());
                expected[i*stride]=uint32_t(hits.size());
                for(size_t j=0;j<hits.size() && j<p.info[3];++j) expected[i*stride+j+1]=hits[j].second;
            }
            if(expected!=result)return false;
            auto multi=p; multi.dims={3,4,5,60};
            std::vector<uint32_t> scalar;
            gpuNeighborReferenceInto(points,multi,scalar,scratch,nearest,simd::SimdBackend::Scalar);
            gpuNeighborReferenceInto(points,multi,result,scratch,nearest,backend);
            if(result!=scalar)return false;
        }
    }
    return true;
}
int main(){
    using B=simd::SimdBackend;
    for(auto backend:{B::Scalar,B::Sse2,B::Avx2,B::Neon,B::Wasm128,B::Auto}){
        if(!simd::simdBackendAvailable(backend) && backend!=B::Auto)continue;
        if(!check(backend))return 1;
        std::printf("neighbor parity %s PASS\n",simd::simdBackendName(backend));
    }
}
