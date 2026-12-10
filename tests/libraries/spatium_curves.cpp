// SPATIUM space-filling curves: bijection and Hilbert adjacency.
#include "engine/spatial/SpaceFillingCurve.h"
#include <cstdlib>
#include <iostream>
#include <random>
#include <vector>

using namespace aiverse::spatial;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM curves failure: "<<what<<"\n";std::exit(1);}}
template<std::size_t N>
static void exhaustive(unsigned bits){
    const uint64_t total=uint64_t(1)<<(N*bits);
    std::vector<uint8_t> seen(total);
    std::array<uint32_t,N> prev{};
    for(uint64_t k=0;k<total;++k){
        const auto c=hilbertDecode<N>(k,bits);
        check(hilbertKey<N>(c,bits)==k,"hilbert round trip");
        check(mortonKey<N>(mortonDecode<N>(k,bits),bits)==k,"morton round trip");
        uint64_t linear=0;for(std::size_t i=0;i<N;++i)linear=(linear<<bits)|c[i];
        check(!seen[linear]++,"hilbert bijective");
        if(k){uint32_t manhattan=0;for(std::size_t i=0;i<N;++i)manhattan+=c[i]>prev[i]?c[i]-prev[i]:prev[i]-c[i];
            check(manhattan==1,"consecutive hilbert keys are face neighbours");}
        prev=c;
    }
}
int main(){
    exhaustive<2>(1);exhaustive<2>(5);exhaustive<3>(4);exhaustive<4>(3);
    std::mt19937_64 rng(1);
    for(int i=0;i<200000;++i){
        const std::array<uint32_t,3> c{uint32_t(rng()&0x1fffffu),uint32_t(rng()&0x1fffffu),uint32_t(rng()&0x1fffffu)};
        check(mortonKey3(c[0],c[1],c[2])==mortonKey<3>(c,21),"mortonKey3 fast path");
    }
    for(int i=0;i<100000;++i){
        std::array<uint32_t,3> c{uint32_t(rng()&0x1fffff),uint32_t(rng()&0x1fffff),uint32_t(rng()&0x1fffff)};
        check(hilbertDecode<3>(hilbertKey<3>(c,21),21)==c,"3D 21-bit round trip");
        std::array<uint32_t,2> d{uint32_t(rng()),uint32_t(rng())};
        check(hilbertDecode<2>(hilbertKey<2>(d,32),32)==d,"2D 32-bit round trip");
        check(mortonDecode<2>(mortonKey<2>(d,32),32)==d,"2D morton round trip");
    }
    static_assert(mortonKey<2>({1u,0u},1)==2);
    std::cout<<"SPATIUM space-filling curves PASS\n";
}
