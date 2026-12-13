#pragma once
// Protected build: hide marked string literals and constants in the compiled binary
// (docs/protected-build.md, "Native code obfuscation").
//
//   std::string s = AIVERSE_OBF("license-check");      // not visible to `strings`, decrypted on use
//   uint32_t k = AIVERSE_OBF_U32(0x5eed1234u);         // the constant is not in the code as is
//
// Active only when AIVERSE_OBFUSCATE is defined (aiversebuild sets it, with a per-build AIVERSE_OBF_SEED, for
// the engine's protection code and the project's native modules of a protected Release build). Otherwise the
// macros are the plain literal / constant: Debug builds and ordinary builds pay nothing.
//
// Each literal is XOR-encrypted at compile time with a keystream from the build seed, its line and a counter, so
// the same text looks different in every build and at every use. Decryption reads the key through a volatile so
// the optimizer cannot fold it back into a plain literal. This is obfuscation, not encryption: it defeats
// `strings`, grep and signature scans of the binary (what automated / AI-assisted unpacking starts from), not a
// person stepping through the code.
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace aiverse::obf {

constexpr uint64_t mix(uint64_t x) {   // splitmix64 finalizer
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}
constexpr uint8_t streamByte(uint64_t key, size_t i) { return uint8_t(mix(key + i * 0x632be59bd9b4e019ull) >> 24); }

template <size_t N, uint64_t Key>
class String {
public:
    consteval explicit String(const char (&s)[N]) {
        for (size_t i = 0; i < N; ++i) data_[i] = char(uint8_t(s[i]) ^ streamByte(Key, i));
    }
    std::string str() const {
        volatile uint64_t key = Key;   // runtime read: no constant folding back to the literal
        const uint64_t k = key;
        std::string out(N - 1, '\0');
        for (size_t i = 0; i + 1 < N; ++i) out[i] = char(uint8_t(data_[i]) ^ streamByte(k, i));
        return out;
    }
    operator std::string() const { return str(); }

private:
    std::array<char, N> data_{};
};

template <uint64_t Key, typename T>
inline T reveal(T hidden) {
    volatile uint64_t key = Key;
    return T(hidden ^ T(mix(key)));
}

} // namespace aiverse::obf

#if defined(AIVERSE_OBFUSCATE)
#ifndef AIVERSE_OBF_SEED
#error "AIVERSE_OBFUSCATE needs AIVERSE_OBF_SEED (aiversebuild sets both)"
#endif
#define AIVERSE_OBF_KEY_ (::aiverse::obf::mix(uint64_t(AIVERSE_OBF_SEED) ^ (uint64_t(__LINE__) << 32) ^ uint64_t(__COUNTER__)))
// One literal: an encrypted constant, decrypted into a std::string on use.
#define AIVERSE_OBF(literal) ([]() {                                                              \
        constexpr uint64_t k_ = AIVERSE_OBF_KEY_;                                                  \
        static constexpr ::aiverse::obf::String<sizeof(literal), k_> s_{literal};                  \
        return s_.str();                                                                           \
    }())
#define AIVERSE_OBF_U32(value) ([]() {                                                            \
        constexpr uint64_t k_ = AIVERSE_OBF_KEY_;                                                  \
        constexpr uint32_t h_ = uint32_t(value) ^ uint32_t(::aiverse::obf::mix(k_));               \
        return ::aiverse::obf::reveal<k_, uint32_t>(h_);                                           \
    }())
#define AIVERSE_OBF_U64(value) ([]() {                                                            \
        constexpr uint64_t k_ = AIVERSE_OBF_KEY_;                                                  \
        constexpr uint64_t h_ = uint64_t(value) ^ ::aiverse::obf::mix(k_);                         \
        return ::aiverse::obf::reveal<k_, uint64_t>(h_);                                           \
    }())
#else
#define AIVERSE_OBF(literal) std::string(literal)
#define AIVERSE_OBF_U32(value) uint32_t(value)
#define AIVERSE_OBF_U64(value) uint64_t(value)
#endif
