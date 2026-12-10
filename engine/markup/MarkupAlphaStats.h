#pragma once
// Shared bounded UNORM8 mask diagnostics. A channel's meaning belongs to
// its producer: UI alpha is not the PRISMA reactive mask or an entity ID.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace aiverse::markup {
inline constexpr std::size_t MaxUiAlphaPixels=2304000;
inline bool validUiAlphaSize(std::uint32_t w,std::uint32_t h) noexcept {
    return w&&h&&w<=MaxUiAlphaPixels/h;
}
inline std::optional<std::vector<std::uint8_t>> decodeUnorm8Channel(
        std::uint32_t w,std::uint32_t h,std::span<const std::uint8_t> rgba,unsigned channel) {
    if(channel>=4||!validUiAlphaSize(w,h)||rgba.size()!=std::size_t(w)*h*4)return {};
    std::vector<std::uint8_t> out(std::size_t(w)*h);
    for(std::size_t i=0;i<out.size();++i)out[i]=rgba[4*i+channel];
    return out;
}
inline std::optional<std::vector<std::uint8_t>> decodeUiAlpha(
        std::uint32_t w,std::uint32_t h,std::span<const std::uint8_t> rgba) {
    return decodeUnorm8Channel(w,h,rgba,3);
}
struct Unorm8RegionStats {
    std::uint64_t pixels=0,intermediate=0,saturated=0,sum=0;
    std::uint8_t maxValue=0;
};
// Half-open pixel rectangle. A rejected query returns no partial
// statistics and does not spend the caller's shared work budget.
inline std::optional<Unorm8RegionStats> inspectUnorm8Region(std::uint32_t w,std::uint32_t h,
        std::span<const std::uint8_t> mask,std::uint32_t x0,std::uint32_t y0,
        std::uint32_t x1,std::uint32_t y1,std::uint64_t& budget) noexcept {
    if(!validUiAlphaSize(w,h)||mask.size()!=std::size_t(w)*h||
       x0>=x1||y0>=y1||x1>w||y1>h)return {};
    const auto work=std::uint64_t(x1-x0)*(y1-y0);
    if(work>budget)return {};
    budget-=work;
    Unorm8RegionStats out;out.pixels=work;
    for(auto y=y0;y<y1;++y)for(auto x=x0;x<x1;++x) {
        const auto v=mask[std::size_t(y)*w+x];
        if(v==255)++out.saturated;
        else if(v)++out.intermediate;
        out.sum+=v;out.maxValue=std::max(out.maxValue,v);
    }
    return out;
}
struct UiAlphaStats {
    std::uint64_t pixels=0,partial=0,opaque=0,alphaSum=0;
    std::uint8_t maxAlpha=0;
};
inline std::optional<UiAlphaStats> inspectUiAlpha(std::uint32_t w,std::uint32_t h,
        std::span<const std::uint8_t> alpha,std::uint32_t x0,std::uint32_t y0,
        std::uint32_t x1,std::uint32_t y1,std::uint64_t& budget) noexcept {
    const auto s=inspectUnorm8Region(w,h,alpha,x0,y0,x1,y1,budget);
    if(!s)return {};
    return UiAlphaStats{s->pixels,s->intermediate,s->saturated,s->sum,s->maxValue};
}
} // namespace aiverse::markup
