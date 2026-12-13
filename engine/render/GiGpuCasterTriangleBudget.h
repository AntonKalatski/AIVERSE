// Shared bounded triangle reservation arithmetic. No device or game-specific dependency.
#pragma once
#include <cstddef>

namespace aiverse::render {
class GiGpuCasterTriangleBudget {
public:
    explicit constexpr GiGpuCasterTriangleBudget(size_t limit)noexcept:limit_(limit){}
    constexpr size_t used()const noexcept{return used_;}
    constexpr size_t remaining()const noexcept{return limit_-used_;}
    constexpr bool add(size_t triangles)noexcept{
        if(!triangles||triangles>remaining())return false;
        used_+=triangles;return true;
    }
    constexpr bool addIndices(size_t indices)noexcept{
        return indices%3==0&&add(indices/3);
    }
private:
    size_t limit_=0,used_=0;
};
} // namespace aiverse::render
