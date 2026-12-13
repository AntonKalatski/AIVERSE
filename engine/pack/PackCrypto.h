// Payload encryption for resource packs (protected builds, docs/protected-build.md).
//
// Neutral primitive used by the pack writer (seal) and reader (open): XChaCha20-Poly1305 AEAD
// (Monocypher underneath, the same library the battle transport uses — shared via aiverse_crypto,
// never a second copy). This is host/packaging code; it never touches the simulation or ECS.
//
// A pack carries no key and no salt. The nonce is derived deterministically from the pack's content
// hash and the blob's location (chunk + offset), which is unique per distinct blob within a build and
// shared by de-duplicated blobs, so the same (key, nonce) never seals two different plaintexts as long
// as the key is bound to the build (see key derivation, Stage 2). The key lives outside the pack.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace aiverse::pack {

using Key = std::array<uint8_t, 32>;
constexpr size_t kPackMacSize = 16;   // Poly1305 tag appended after the ciphertext

// A fresh 32-byte key from OS entropy (build tool: one per protected build). Never seeded from time.
Key randomKey();
// Overwrites memory that held plaintext or key bytes (not removed by the optimizer).
void wipeBytes(void* data, size_t size);
inline void wipeString(std::string& s) { if (!s.empty()) wipeBytes(s.data(), s.size()); }

// Nonce for the blob at (chunk, offset) of a build identified by contentHash. Deterministic, so the
// reader reproduces it from the TOC entry alone.
std::array<uint8_t, 24> deriveNonce(uint64_t contentHash, uint8_t chunk, uint64_t offset);
// Nonce of the sealed table of contents (kFlagTocEncrypted): its own domain, never equal to a blob nonce.
std::array<uint8_t, 24> tocNonce(uint64_t contentHash);

// out = ciphertext(plain.size()) || mac(16). Returns plain.size() + kPackMacSize bytes.
std::string sealBytes(const Key& key, const std::array<uint8_t, 24>& nonce, const std::string& plain);

// Inverse of sealBytes. On success fills `plain` (sealed.size() - kPackMacSize bytes) and returns true;
// on a wrong key or altered data returns false and clears `plain`.
bool openBytes(const Key& key, const std::array<uint8_t, 24>& nonce, const std::string& sealed, std::string& plain);

} // namespace aiverse::pack
