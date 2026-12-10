#pragma once
#include <compare>
#include <cstdint>

namespace aiverse::spatial {

// Portable exact integer metric helpers. Floating-point (including long
// double, which is 80-bit on x86 GCC/Clang but 64-bit on MSVC and Apple
// arm64) cannot represent squared int64 distances, so results depended on
// the platform. Everything here is plain uint64 arithmetic with carries.
struct ExactU128 {
    uint64_t high=0,low=0;
    friend constexpr auto operator<=>(const ExactU128&,const ExactU128&)=default;
};
inline constexpr ExactU128 exactMul64(uint64_t a,uint64_t b) noexcept {
    const uint64_t a0=a&0xffffffffu,a1=a>>32,b0=b&0xffffffffu,b1=b>>32;
    const uint64_t p00=a0*b0,p01=a0*b1,p10=a1*b0,p11=a1*b1;
    const uint64_t mid=(p00>>32)+(p01&0xffffffffu)+(p10&0xffffffffu);
    return {p11+(p01>>32)+(p10>>32)+(mid>>32),(mid<<32)|(p00&0xffffffffu)};
}
// Caller guarantees the 128-bit sum does not wrap.
inline constexpr ExactU128 exactAdd(ExactU128 a,ExactU128 b) noexcept {
    const uint64_t low=a.low+b.low;
    return {a.high+b.high+(low<a.low?1u:0u),low};
}
// Caller guarantees the 128-bit product does not wrap.
inline constexpr ExactU128 exactMulSmall(ExactU128 a,uint32_t m) noexcept {
    const auto low=exactMul64(a.low,m);
    return {a.high*m+low.high,low.low};
}
// Sum of up to 2^64 squares of uint64 magnitudes: 192 bits, never wraps.
struct ExactSquaredDistance {
    uint64_t carry=0,high=0,low=0;
    friend constexpr auto operator<=>(const ExactSquaredDistance&,const ExactSquaredDistance&)=default;
    constexpr void addSquare(uint64_t magnitude) noexcept {
        const auto s=exactMul64(magnitude,magnitude);
        const uint64_t l=low+s.low;
        const uint64_t c0=l<low?1u:0u;
        const uint64_t h=high+s.high;
        const uint64_t c1=h<high?1u:0u;
        const uint64_t h2=h+c0;
        const uint64_t c2=h2<h?1u:0u;
        low=l;high=h2;carry+=c1+c2;
    }
    static constexpr ExactSquaredDistance square(uint64_t magnitude) noexcept {
        ExactSquaredDistance d;d.addSquare(magnitude);return d;
    }
};
// Exact |x-y| for any int64 pair (the difference always fits in uint64).
inline constexpr uint64_t exactAbsDiff(int64_t x,int64_t y) noexcept {
    return x>=y?uint64_t(x)-uint64_t(y):uint64_t(y)-uint64_t(x);
}
// Signed rational with a positive denominator; magnitudes up to 2^64-1.
// Comparison is exact via 128-bit cross products.
struct ExactRatio {
    bool negative=false;
    uint64_t numerator=0,denominator=1;
    // (x-y)/d for int64 x,y and a nonzero signed int64 difference d=to-from,
    // given as sign + magnitude.
    static constexpr ExactRatio of(int64_t x,int64_t y,bool denominatorNegative,uint64_t denominator) noexcept {
        const uint64_t n=exactAbsDiff(x,y);
        return {n!=0&&((x<y)!=denominatorNegative),n,denominator};
    }
    friend constexpr std::strong_ordering operator<=>(const ExactRatio& a,const ExactRatio& b) noexcept {
        if(a.negative!=b.negative)return a.negative?std::strong_ordering::less:std::strong_ordering::greater;
        const auto l=exactMul64(a.numerator,b.denominator),r=exactMul64(b.numerator,a.denominator);
        return a.negative?r<=>l:l<=>r;
    }
    friend constexpr bool operator==(const ExactRatio& a,const ExactRatio& b) noexcept {
        return (a<=>b)==0;
    }
};

} // namespace aiverse::spatial
