#pragma once
#include <cstdint>

namespace aiverse::markup {
struct FrameKey {
    std::uint64_t epoch{}, serial{};
    std::uint32_t width{}, height{};
    friend bool operator==(const FrameKey&, const FrameKey&) = default;
    bool valid() const noexcept {
        return epoch && serial && width && height && width <= 16384 && height <= 16384;
    }
};
} // namespace aiverse::markup
