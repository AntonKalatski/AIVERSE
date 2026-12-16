// Diagnostic correlation only. These fingerprints do not authenticate content.
#pragma once
#include "engine/core/HashPrimitives.h"
#include <string>
#include <string_view>

namespace aiverse::pulse {
// GPU-TWIN: exempt — once per loaded document, diagnostic metadata only.
inline std::string identity(std::string_view bytes) {
    uint64_t hash = fnv1a64(bytes);
    std::string text(16, '0');
    for (int i = 15; i >= 0; --i, hash >>= 4) text[i] = "0123456789abcdef"[hash & 15];
    return text;
}
} // namespace aiverse::pulse
