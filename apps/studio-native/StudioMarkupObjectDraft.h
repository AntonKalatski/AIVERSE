#pragma once
// Portable admission rules for a read-only Object patch draft.
// The registered LiveEdit owner remains responsible for publication.
#include <cstddef>
#include <string_view>

namespace aiverse::studio {
inline constexpr std::size_t kStudioMarkupObjectMaxFields=128;
inline constexpr std::size_t kStudioMarkupObjectMaxValueBytes=128;
inline bool studioMarkupObjectCurrentMatches(std::string_view expected,std::string_view actual) noexcept {
    return !expected.empty()&&expected.size()<=kStudioMarkupObjectMaxValueBytes&&expected==actual;
}
inline bool studioMarkupObjectDecimal(std::string_view value) noexcept {
    // Match ObjectEditBuilder's plain decimal UI precision, without silently rounding.
    if(value.empty()||value.size()>16)return false;
    if(value.front()=='-')value.remove_prefix(1);
    if(value.empty())return false;
    const auto dot=value.find('.');
    const auto whole=value.substr(0,dot);
    if(whole.empty()||whole.size()>10||(whole.size()>1&&whole.front()=='0'))return false;
    for(char c:whole)if(c<'0'||c>'9')return false;
    if(dot!=std::string_view::npos) {
        const auto fraction=value.substr(dot+1);
        if(fraction.empty()||fraction.size()>4)return false;
        for(char c:fraction)if(c<'0'||c>'9')return false;
    }
    return true;
}
} // namespace aiverse::studio
