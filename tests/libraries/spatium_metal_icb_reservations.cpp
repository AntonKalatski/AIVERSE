#include "engine/render/StrataMetalIcbRoster.h"
#include <array>
#include <cstdlib>
using namespace aiverse::render::strata;
static void check(bool ok){if(!ok)std::abort();}
int main(){
    constexpr uint32_t n=kMetalIcbMaxRoster;
    static_assert(n==16);
    for(uint32_t bits=0;bits<(uint32_t(1)<<n);++bits){
        MetalIcbReservations reservations;
        for(uint32_t i=0;i<n;++i)if(bits&(uint32_t(1)<<i)){
            check(reservations.reserve(i));check(!reservations.reserve(i));
        }
        check(reservations.mask==bits);
        check(!reservations.reserve(n));check(!reservations.reserve(UINT32_MAX));
        check(!reservations.contains(n));check(!reservations.contains(UINT32_MAX));
        for(uint32_t i=0;i<n;++i)for(uint32_t j=0;j<n;++j){
            check(reservations.contains(i)==bool(bits&(uint32_t(1)<<i)));
            check(reservations.canGroup(i,j)==!(bits&((uint32_t(1)<<i)|(uint32_t(1)<<j))));
        }
        // Sorted order need not match source order. Both successful probes
        // and individual host fallbacks occupy exactly one reserved slot.
        for(uint32_t limit: {1u,2u,4u,16u}){
            std::array<uint32_t,n> seen{};
            for(uint32_t i=0;i<n;){
                const uint32_t first=(i*5u)%n;
                uint32_t end=i+1;
                while(end<n&&end-i<limit&&reservations.canGroup(first,(end*5u)%n))++end;
                for(uint32_t k=i;k<end;++k){
                    const uint32_t item=(k*5u)%n;
                    ++seen[item];
                    if(reservations.contains(item))check(end-i==1);
                }
                i=end;
            }
            for(auto count:seen)check(count==1);
        }
    }
}
