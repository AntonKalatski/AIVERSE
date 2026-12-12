// Ed25519 signature check (RFC 8032) for player mods (docs/mods.md).
//
// The same signatures as tools/pkg/aiverse_signing.py, which Studio plugins and the publisher tools use, so one
// author key signs Studio plugins and game mods alike. Monocypher (third_party/monocypher) checks the curve equation;
// this file adds the SHA-512 that RFC 8032 Ed25519 hashes with (Monocypher's own EdDSA uses BLAKE2b).
// GPU-TWIN: exempt — signature checks of a few files at start-up (control / I/O, not bulk computation).
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace aiverse::mods {

using PublicKey = std::array<uint8_t, 32>;
using Signature = std::array<uint8_t, 64>;

std::array<uint8_t, 64> sha512(const void* data, size_t n);
// True when `sig` is a valid RFC 8032 Ed25519 signature of `message` by `key`.
bool ed25519Verify(const PublicKey& key, std::string_view message, const Signature& sig);
// Standard base64 (RFC 4648, padded) of exactly N bytes; nullopt for anything else.
std::optional<PublicKey> publicKeyFromBase64(std::string_view text);
std::optional<Signature> signatureFromBase64(std::string_view text);

} // namespace aiverse::mods
