#pragma once
#include <array>
#include <cstdint>
#include <stdexcept>

namespace aiverse::spatial {

// Space-filling curve keys (SPATIUM stage 42). Morton (Z-order) is cheap;
// Hilbert keeps consecutive keys spatially adjacent (better cache and
// streaming locality, no Z jumps). Both are bijective on [0,2^bits)^N with
// N*bits <= 64. Hilbert uses Skilling's transpose algorithm (2004).
template<std::size_t N>
constexpr uint64_t mortonKey(const std::array<uint32_t,N>& c,unsigned bits){
    static_assert(N>=1&&N<=8);
    uint64_t key=0;
    for(unsigned b=bits;b-->0;)
        for(std::size_t i=0;i<N;++i)key=(key<<1)|((c[i]>>b)&1u);
    return key;
}
// Bit-spread fast path, identical to mortonKey<3>({x,y,z},21) for inputs
// below 2^21 (higher bits are ignored): x takes the top bit of each triplet.
constexpr uint64_t mortonSpread3(uint32_t v){
    uint64_t x=v&0x1fffffu;
    x=(x|x<<32)&0x1f00000000ffffull;
    x=(x|x<<16)&0x1f0000ff0000ffull;
    x=(x|x<<8)&0x100f00f00f00f00full;
    x=(x|x<<4)&0x10c30c30c30c30c3ull;
    x=(x|x<<2)&0x1249249249249249ull;
    return x;
}
constexpr uint64_t mortonKey3(uint32_t x,uint32_t y,uint32_t z){
    return mortonSpread3(x)<<2|mortonSpread3(y)<<1|mortonSpread3(z);
}
template<std::size_t N>
constexpr std::array<uint32_t,N> mortonDecode(uint64_t key,unsigned bits){
    std::array<uint32_t,N> c{};
    for(unsigned b=0;b<bits;++b)
        for(std::size_t i=N;i-->0;){c[i]|=uint32_t(key&1u)<<b;key>>=1;}
    return c;
}
template<std::size_t N>
constexpr uint64_t hilbertKey(std::array<uint32_t,N> x,unsigned bits){
    static_assert(N>=2&&N<=8);
    if(!bits||bits>32||N*bits>64)throw std::invalid_argument("hilbert bits");
    const uint32_t M=uint32_t(1)<<(bits-1);
    for(uint32_t Q=M;Q>1;Q>>=1){
        const uint32_t P=Q-1;
        for(std::size_t i=0;i<N;++i){
            if(x[i]&Q)x[0]^=P;
            else{const uint32_t t=(x[0]^x[i])&P;x[0]^=t;x[i]^=t;}
        }
    }
    for(std::size_t i=1;i<N;++i)x[i]^=x[i-1];
    uint32_t t=0;
    for(uint32_t Q=M;Q>1;Q>>=1)if(x[N-1]&Q)t^=Q-1;
    for(std::size_t i=0;i<N;++i)x[i]^=t;
    return mortonKey<N>(x,bits);
}
template<std::size_t N>
constexpr std::array<uint32_t,N> hilbertDecode(uint64_t key,unsigned bits){
    static_assert(N>=2&&N<=8);
    if(!bits||bits>32||N*bits>64)throw std::invalid_argument("hilbert bits");
    auto x=mortonDecode<N>(key,bits);
    const uint64_t Nn=uint64_t(2)<<(bits-1);
    uint32_t t=x[N-1]>>1;
    for(std::size_t i=N-1;i>0;--i)x[i]^=x[i-1];
    x[0]^=t;
    for(uint64_t Q=2;Q!=Nn;Q<<=1){
        const uint32_t P=uint32_t(Q-1);
        for(std::size_t i=N;i-->0;){
            if(x[i]&uint32_t(Q))x[0]^=P;
            else{t=(x[0]^x[i])&P;x[0]^=t;x[i]^=t;}
        }
    }
    return x;
}

} // namespace aiverse::spatial
