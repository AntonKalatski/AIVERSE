#include "Encoding.h"
#include "../data/Base64.h"
#include "../data/Sha256.h"
#include <algorithm>
#include <cstring>

namespace aiverse::meta::enc {

std::string base64(const uint8_t* p, size_t n, bool url, bool pad) { return data::base64Encode(p, n, url, pad); }

std::optional<std::vector<uint8_t>> unbase64(std::string_view s) { return data::base64DecodeStrict(s); }

std::string hexUpper(const uint8_t* p, size_t n) {
    static const char* d = "0123456789ABCDEF";
    std::string out(n * 2, '0');
    for (size_t i = 0; i < n; ++i) { out[2 * i] = d[p[i] >> 4]; out[2 * i + 1] = d[p[i] & 15]; }
    return out;
}

std::optional<std::vector<uint8_t>> unhex(std::string_view s) {
    if (s.size() % 2) return std::nullopt;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::vector<uint8_t> out(s.size() / 2);
    for (size_t i = 0; i < out.size(); ++i) {
        const int h = nib(s[2 * i]), l = nib(s[2 * i + 1]);
        if (h < 0 || l < 0) return std::nullopt;
        out[i] = uint8_t(h << 4 | l);
    }
    return out;
}

std::array<uint8_t, 32> sha256(const void* data, size_t n) { return aiverse::data::sha256(data, n); }

std::array<uint8_t, 32> hmacSha256(std::string_view key, std::string_view message) {
    uint8_t k[64] = {};
    if (key.size() > 64) { auto d = sha256(key.data(), key.size()); std::memcpy(k, d.data(), 32); }
    else std::memcpy(k, key.data(), key.size());
    uint8_t ipad[64], opad[64];
    for (int i = 0; i < 64; ++i) { ipad[i] = k[i] ^ 0x36; opad[i] = k[i] ^ 0x5c; }
    aiverse::data::Sha256 inner;
    inner.update(ipad, 64);
    inner.update(reinterpret_cast<const uint8_t*>(message.data()), message.size());
    const auto ih = inner.finish();
    aiverse::data::Sha256 outer;
    outer.update(opad, 64);
    outer.update(ih.data(), ih.size());
    return outer.finish();
}

bool equalBytes(const uint8_t* a, size_t an, const uint8_t* b, size_t bn) {
    if (an != bn) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < an; ++i) diff |= uint8_t(a[i] ^ b[i]);
    return diff == 0;
}

} // namespace aiverse::meta::enc
