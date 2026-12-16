#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace aiverse::game {
// Each module owns one namespace. Use Fixed::raw / fromRaw for fixed-point values,
// Entity::packed / fromPacked for entity references. No raw pointers in state.
struct NativeState {
    std::map<std::string, int64_t> values;
    std::map<std::string, std::vector<int64_t>> arrays;
};
struct NativeStore { std::vector<NativeState> modules; };
} // namespace aiverse::game
