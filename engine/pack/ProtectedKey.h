// Protected-build key (engine/pack/PackCrypto.h, docs/protected-build.md).
//
// Offline ("derived") key source: the build tool generates a random per-build key, seals the
// resource pack with it, and compiles a scrambled copy of it into the game binary. At runtime the
// pack mount reconstructs it through protectedBuildKey(). The key never ships next to the data.
//
// This is the inherent limit of an offline scheme: a key compiled into the binary can, with effort,
// be recovered by a determined reverse engineer. The scramble only raises the cost above reading a
// plain 32-byte constant. Projects that need more use the "server" key source below.
//
// Online ("server") key source — split key. The build generates the resource key K, a build secret S
// and a 16-byte build id. Only S (scrambled) goes into the binary; the key server stores a *grant*
// {nonce, wrapped} with wrapped = K XOR pad(S, build, nonce). The runtime asks the server for the grant
// and unwraps K. Neither the binary nor the server's data alone opens the pack, and a copied game must
// reach the server before its first run on a device. The grant is checked against an 8-byte key-check
// value compiled into the binary, so a wrong or tampered answer is rejected before any read.
#pragma once
#include "PackCrypto.h"
#include "Sha256.h"

#include <array>
#include <cstdint>
#include <string>

namespace aiverse::pack {

// XOR a key with a fixed in-code keystream. Symmetric: applying it twice returns the original, so
// the build tool scrambles and the runtime unscrambles with the same call. Used to avoid storing a
// usable key as a contiguous constant in the binary.
Key scrambleKey(const Key& k);

// Per-build key layout (Stage 5): a random 32-byte share and a byte permutation, drawn for every build. The
// binary stores stored[perm[i]] = k[i] ^ share[i] ^ pad[i], pad = BLAKE2b(fixed secret, "…layout-v1" | share), so
// the key bytes sit at different places with a different mask in every game: one generic "AIVERSE unpacker"
// that knows the engine's fixed secret does not lift the key out of another build.
struct KeyLayout {
    Key share{};
    std::array<uint8_t, 32> perm{};   // a permutation of 0..31
};
KeyLayout randomKeyLayout();                        // build side (OS entropy)
bool validKeyLayout(const KeyLayout& layout);
Key wrapBuildKey(const Key& k, const KeyLayout& layout);
Key unwrapBuildKey(const Key& stored, const KeyLayout& layout);
// Masks (and, applied again, unmasks) other build settings compiled in, such as the key server URL, with a
// keystream from the layout, so they do not show up in `strings` of the binary.
void maskWithLayout(uint8_t* data, size_t size, const KeyLayout& layout);

// The build's offline resource key, rebuilt into `out` from the layout compiled in (AIVERSE_PROTECTED_KEY +
// AIVERSE_PROTECT_SHARE / _PERM). False in an ordinary build and in server-key builds. Nothing keeps the key in
// the clear: callers wipe `out` (wipeBytes) when done.
bool protectedBuildKey(Key& out);

// True when this binary was built protected (offline or online key).
bool isProtectedBuild();
// Protected builds only accept their own content: an encrypted pack whose tocDigest() matches the digest
// compiled in (AIVERSE_PROTECT_CONTENT, per target). On success the pack also verifies every read against the
// entry hashes. Ordinary builds accept any pack. `why` explains a refusal.
bool acceptProtectedPack(class Pack& pack, std::string* why);
// Anti-debug (game.json protection.antiDebug, AIVERSE_PROTECT_ANTIDEBUG): when compiled in and a debugger is
// attached, the key is not handed out. A speed bump against casual attach and automated dumpers, not a wall.
bool protectedAntiDebug();
bool debuggerAttached();

// ---- online ("server") key source ----------------------------------------------------------------
using BuildId = std::array<uint8_t, 16>;
using GrantNonce = std::array<uint8_t, 24>;
using KeyCheck = std::array<uint8_t, 8>;

// What the key server returns for one build.
struct ServerGrant {
    GrantNonce nonce{};
    Key wrapped{};
};

// K XOR pad, pad = BLAKE2b-256 keyed with the build secret over ("aiverse-protect-grant-v1" | build |
// nonce). Symmetric: wraps on the build side and unwraps on the device.
Key wrapServerKey(const Key& buildSecret, const BuildId& build, const GrantNonce& nonce, const Key& k);
// First 8 bytes of BLAKE2b-256 over ("aiverse-protect-kcv-v1" | K): lets the device verify an unwrapped
// key without the pack. Reveals nothing usable about K.
KeyCheck keyCheck(const Key& k);

// Hex for the build tool, the cache and the wire format (toHex, lowercase, is in Sha256.h).
bool fromHex(const std::string& hex, uint8_t* out, size_t size);

// Grant JSON: {"schema":1,"build":"<32 hex>","nonce":"<48 hex>","wrapped":"<64 hex>"}. parseGrant
// accepts any JSON object holding "nonce" and "wrapped" (and checks "build" when present).
std::string grantJson(const BuildId& build, const ServerGrant& grant);
bool parseGrant(const std::string& body, const BuildId& build, ServerGrant& out, std::string* error);

// Accepted key server addresses: https://host..., or plain http only to this computer
// (http://localhost, http://127.0.0.1) for local testing. Shared by the build tool and Studio.
bool validKeyServerUrl(const std::string& url);

// Server-mode settings compiled into this binary (AIVERSE_PROTECT_SERVER_URL etc.), or nullptr.
struct ServerConfig {
    std::string url;
    BuildId build{};
    Key secret{};          // the build secret S (in `layout` form when secretInLayout)
    bool secretInLayout = false;
    KeyLayout layout{};
    KeyCheck check{};
    bool cache = true;   // keep the grant on the device after the first activation
};
const ServerConfig* protectedServerConfig();

// The online key once the platform layer has activated it (platform::protectedContentKey()), for readers that
// do not link the platform runtime (engine/platform/ContentReader). Set once, kept masked; false before activation.
void setActivatedContentKey(const Key& key);
bool activatedContentKey(Key& out);

// Unwraps a grant with the compiled build secret and verifies the key check.
bool unlockGrant(const ServerConfig& config, const ServerGrant& grant, Key& out, std::string* error);

// Blocking request for this build's grant: POST config.url {"schema":1,"build":"<hex>","game":...}.
// Native only (waits on the platform HTTP stack); the web build refuses. No redirects, small reply.
// Web: drop the grant protect-activate.js kept in localStorage (it did not unlock), so the next visit
// activates again. No-op on native.
void forgetWebGrant(const ServerConfig& config);
bool fetchServerGrant(const ServerConfig& config, const std::string& gameId, uint32_t timeoutMs,
                      ServerGrant& out, std::string* error);

} // namespace aiverse::pack
