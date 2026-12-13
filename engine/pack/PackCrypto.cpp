#include "PackCrypto.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "third_party/monocypher/monocypher.h"
#include "engine/core/Obfuscate.h"

#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__)
#include <stdlib.h>
#elif defined(__linux__) && !defined(__ANDROID__)
#include <sys/random.h>
#endif

namespace aiverse::pack {

namespace {
void put64(uint8_t* p, uint64_t v) { for (int i = 0; i < 8; ++i) p[i] = uint8_t(v >> (8 * i)); }

// OS entropy for build-time key generation (host tool). Never seeded from time; fatal on failure,
// because a weak key would silently undermine the whole protection.
void secureRandom(void* out, size_t n) {
    auto* p = static_cast<uint8_t*>(out);
#if defined(_WIN32)
    if (BCryptGenRandom(nullptr, p, ULONG(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) std::abort();
#elif defined(__APPLE__)
    arc4random_buf(p, n);
#elif defined(__linux__) && !defined(__ANDROID__)
    size_t got = 0;
    while (got < n) {
        ssize_t r = getrandom(p + got, n - got, 0);
        if (r > 0) { got += size_t(r); continue; }
        FILE* f = std::fopen("/dev/urandom", "rb");
        if (!f || std::fread(p, 1, n, f) != n) std::abort();
        std::fclose(f);
        return;
    }
#else
    FILE* f = std::fopen("/dev/urandom", "rb");
    if (!f || std::fread(p, 1, n, f) != n) std::abort();
    std::fclose(f);
#endif
}
} // namespace

Key randomKey() {
    Key k{};
    secureRandom(k.data(), k.size());
    return k;
}

std::array<uint8_t, 24> deriveNonce(uint64_t contentHash, uint8_t chunk, uint64_t offset) {
    // BLAKE2b over (contentHash, chunk, offset) → 24-byte nonce. Structure keeps it unique per
    // distinct blob location within one build; a de-duplicated blob has one (chunk, offset) and so
    // one nonce, which is what lets the single stored ciphertext decode for every entry that shares it.
    uint8_t msg[17];
    put64(msg, contentHash);
    msg[8] = chunk;
    put64(msg + 9, offset);
    std::array<uint8_t, 24> nonce{};
    crypto_blake2b(nonce.data(), nonce.size(), msg, sizeof msg);
    return nonce;
}

std::array<uint8_t, 24> tocNonce(uint64_t contentHash) {
    std::string msg = AIVERSE_OBF("aiverse-pack-toc-nonce-v1");
    uint8_t tail[8];
    put64(tail, contentHash);
    msg.append(reinterpret_cast<const char*>(tail), sizeof tail);
    std::array<uint8_t, 24> nonce{};
    crypto_blake2b(nonce.data(), nonce.size(), reinterpret_cast<const uint8_t*>(msg.data()), msg.size());
    return nonce;
}

std::string sealBytes(const Key& key, const std::array<uint8_t, 24>& nonce, const std::string& plain) {
    std::string out(plain.size() + kPackMacSize, '\0');
    auto* cipher = reinterpret_cast<uint8_t*>(out.data());
    uint8_t* mac = cipher + plain.size();
    crypto_aead_lock(cipher, mac, key.data(), nonce.data(), nullptr, 0,
                     reinterpret_cast<const uint8_t*>(plain.data()), plain.size());
    return out;
}

bool openBytes(const Key& key, const std::array<uint8_t, 24>& nonce, const std::string& sealed, std::string& plain) {
    if (sealed.size() < kPackMacSize) { plain.clear(); return false; }
    const size_t n = sealed.size() - kPackMacSize;
    plain.assign(n, '\0');
    const auto* cipher = reinterpret_cast<const uint8_t*>(sealed.data());
    const uint8_t* mac = cipher + n;
    if (crypto_aead_unlock(reinterpret_cast<uint8_t*>(plain.data()), mac, key.data(), nonce.data(),
                           nullptr, 0, cipher, n) != 0) {
        plain.clear();
        return false;
    }
    return true;
}

void wipeBytes(void* data, size_t size) { if (data && size) crypto_wipe(data, size); }

} // namespace aiverse::pack
