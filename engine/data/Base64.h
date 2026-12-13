// Base64 / base64url (RFC 4648). The one copy for the engine (moved from meta/Encoding, grpc/GrpcUtil,
// net/WebSocket and render/ModelGltf; outputs bit for bit the same). Decoders accept both alphabets.
// No GPU twin (outside the GPU-twin rule): text encoding (I/O).
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::data {

inline std::string base64Encode(const uint8_t* p, size_t n, bool url = false, bool pad = true) {
    const char* abc = url ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"
                          : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((n + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < n; i += 3) {
        const uint32_t v = uint32_t(p[i]) << 16 | uint32_t(p[i + 1]) << 8 | p[i + 2];
        out += abc[v >> 18 & 63]; out += abc[v >> 12 & 63]; out += abc[v >> 6 & 63]; out += abc[v & 63];
    }
    if (i < n) {
        uint32_t v = uint32_t(p[i]) << 16;
        if (i + 1 < n) v |= uint32_t(p[i + 1]) << 8;
        out += abc[v >> 18 & 63];
        out += abc[v >> 12 & 63];
        if (i + 1 < n) out += abc[v >> 6 & 63];
        else if (pad) out += '=';
        if (pad) out += '=';
    }
    return out;
}
inline std::string base64Encode(std::string_view s, bool url = false, bool pad = true) {
    return base64Encode(reinterpret_cast<const uint8_t*>(s.data()), s.size(), url, pad);
}

// 0..63 for a character of either alphabet, -1 otherwise.
constexpr int base64Value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

// Lenient: stops at the first '=', ignores trailing bits; any other character fails, except '\n', '\r' and
// ' ' when skipWhitespace (data URIs). `out` holds the bytes decoded so far.
inline bool base64DecodeLenient(std::string_view in, std::string& out, bool skipWhitespace = false) {
    out.clear();
    out.reserve(in.size() * 3 / 4);
    uint32_t acc = 0;
    int bits = 0;
    for (char c : in) {
        if (c == '=') break;
        if (skipWhitespace && (c == '\n' || c == '\r' || c == ' ')) continue;
        const int v = base64Value(c);
        if (v < 0) return false;
        acc = (acc << 6) | uint32_t(v);
        bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back(char(uint8_t(acc >> bits))); }
    }
    return true;
}

// Strict: at most two '=' and only at the end, no partial sextet; nullopt otherwise.
inline std::optional<std::vector<uint8_t>> base64DecodeStrict(std::string_view s) {
    std::vector<uint8_t> out;
    out.reserve(s.size() * 3 / 4);
    uint32_t acc = 0;
    int bits = 0;
    size_t padding = 0;
    for (char c : s) {
        if (c == '=') { ++padding; continue; }
        const int v = base64Value(c);
        if (v < 0) return std::nullopt;
        if (padding) return std::nullopt;   // data after padding
        acc = acc << 6 | uint32_t(v);
        bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back(uint8_t(acc >> bits & 0xff)); }
    }
    if (padding > 2 || bits >= 6) return std::nullopt;
    return out;
}

} // namespace aiverse::data
