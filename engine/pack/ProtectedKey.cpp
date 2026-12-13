#include "ProtectedKey.h"

#include "Pack.h"
#include "Sha256.h"   // toHex
#include "http/HttpRequest.h"
#include "third_party/monocypher/monocypher.h"
#include "engine/core/Obfuscate.h"   // protected builds: no telltale strings / constants (Stage 6)

#include <atomic>
#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif
#include <cstdio>
#include <cstdlib>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/types.h>
#include <unistd.h>
#endif
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <cctype>

namespace aiverse::pack {

namespace {
// Fixed in-code secret. Not a secret from a determined reverse engineer (it is in the binary); its
// job is only to keep the scrambled key from being a usable constant that a scanner can lift whole.
// Bytes (little-endian words): 9e3779b97f4a7c15 f39cc0605cedc834 8d2e1b6a51a400ff 6213d729448be105. In a
// protected build the words are hidden (AIVERSE_OBF_U64), so the array is not a findable constant.
struct ScrambleSecret {
    uint8_t bytes[32];
    ScrambleSecret() {
        const uint64_t w[4] = {AIVERSE_OBF_U64(0x157c4a7fb9793799ull), AIVERSE_OBF_U64(0x34c8ed5c60c09cf3ull),
                               AIVERSE_OBF_U64(0xff00a4516a1b2e8dull), AIVERSE_OBF_U64(0x05e18b4429d71362ull)};
        for (int i = 0; i < 32; ++i) bytes[i] = uint8_t(w[i / 8] >> (8 * (i % 8)));
    }
    ~ScrambleSecret() { crypto_wipe(bytes, sizeof bytes); }
};
// msg = domain | tail (domains are AIVERSE_OBF strings: invisible to `strings` in a protected build).
std::string domainMessage(const std::string& domain, const uint8_t* tail, size_t size) {
    std::string msg = domain;
    msg.append(reinterpret_cast<const char*>(tail), size);
    return msg;
}
} // namespace

Key scrambleKey(const Key& k) {
    const ScrambleSecret secret;
    uint8_t stream[32];
    crypto_blake2b(stream, sizeof stream, secret.bytes, sizeof secret.bytes);
    Key out{};
    for (size_t i = 0; i < out.size(); ++i) out[i] = uint8_t(k[i] ^ stream[i]);
    return out;
}

namespace {
Key layoutPad(const Key& share) {
    std::string msg = domainMessage(AIVERSE_OBF("aiverse-protect-layout-v1"), share.data(), share.size());
    const ScrambleSecret secret;
    Key pad{};
    crypto_blake2b_keyed(pad.data(), pad.size(), secret.bytes, sizeof secret.bytes,
                         reinterpret_cast<const uint8_t*>(msg.data()), msg.size());
    wipeString(msg);
    return pad;
}
#if defined(AIVERSE_PROTECTED_KEY)
#if !defined(AIVERSE_PROTECT_SHARE) || !defined(AIVERSE_PROTECT_PERM)
#error "AIVERSE_PROTECTED_KEY needs AIVERSE_PROTECT_SHARE and AIVERSE_PROTECT_PERM (aiversebuild sets all three)"
#endif
// Compiled-in key material, read through volatile so the bytes stay data the optimizer cannot fold.
const volatile uint8_t kStored[] = {AIVERSE_PROTECTED_KEY};
const volatile uint8_t kShare[] = {AIVERSE_PROTECT_SHARE};
const volatile uint8_t kPerm[] = {AIVERSE_PROTECT_PERM};
static_assert(sizeof kStored == 32 && sizeof kShare == 32 && sizeof kPerm == 32, "protected key layout must be 32 bytes each");
bool compiledKey(Key& out) {
    KeyLayout layout;
    Key stored{};
    for (size_t i = 0; i < 32; ++i) { stored[i] = kStored[i]; layout.share[i] = kShare[i]; layout.perm[i] = kPerm[i]; }
    if (!validKeyLayout(layout)) return false;
    out = unwrapBuildKey(stored, layout);
    wipeBytes(stored.data(), stored.size());
    return true;
}
#endif
} // namespace

KeyLayout randomKeyLayout() {
    KeyLayout l;
    l.share = randomKey();
    for (size_t i = 0; i < 32; ++i) l.perm[i] = uint8_t(i);
    // Fisher-Yates with unbiased picks (rejection sampling over random bytes).
    Key r = randomKey();
    size_t used = 0;
    for (size_t i = 31; i > 0; --i) {
        const unsigned n = unsigned(i + 1), limit = 256 - 256 % n;
        unsigned v;
        do {
            if (used == r.size()) { r = randomKey(); used = 0; }
            v = r[used++];
        } while (v >= limit);
        std::swap(l.perm[i], l.perm[v % n]);
    }
    return l;
}

bool validKeyLayout(const KeyLayout& layout) {
    bool seen[32] = {};
    for (uint8_t p : layout.perm) { if (p >= 32 || seen[p]) return false; seen[p] = true; }
    return true;
}

Key wrapBuildKey(const Key& k, const KeyLayout& layout) {
    const Key pad = layoutPad(layout.share);
    Key stored{};
    for (size_t i = 0; i < 32; ++i) stored[layout.perm[i]] = uint8_t(k[i] ^ layout.share[i] ^ pad[i]);
    return stored;
}

Key unwrapBuildKey(const Key& stored, const KeyLayout& layout) {
    Key pad = layoutPad(layout.share);
    Key k{};
    for (size_t i = 0; i < 32; ++i) k[i] = uint8_t(stored[layout.perm[i]] ^ layout.share[i] ^ pad[i]);
    wipeBytes(pad.data(), pad.size());
    return k;
}

void maskWithLayout(uint8_t* data, size_t size, const KeyLayout& layout) {
    Key block{};
    for (size_t i = 0; i < size; ++i) {
        if (i % 32 == 0) {   // BLAKE2b-256(key = share, "aiverse-protect-mask-v1" | block index)
            std::string msg = AIVERSE_OBF("aiverse-protect-mask-v1");
            msg.push_back('\0');   // 24-byte domain field, as before
            const uint64_t n = i / 32;
            for (int b = 0; b < 8; ++b) msg.push_back(char(uint8_t(n >> (8 * b))));
            crypto_blake2b_keyed(block.data(), 32, layout.share.data(), 32, reinterpret_cast<const uint8_t*>(msg.data()), msg.size());
        }
        data[i] ^= block[i % 32];
    }
    wipeBytes(block.data(), block.size());
}

bool protectedBuildKey(Key& out) {
#if defined(AIVERSE_PROTECTED_KEY) && !defined(AIVERSE_PROTECT_SERVER_URL)
    return compiledKey(out);
#else
    (void)out;
    return false;
#endif
}

bool isProtectedBuild() {
#if defined(AIVERSE_PROTECTED_KEY)
    return true;
#else
    return false;
#endif
}

bool acceptProtectedPack(Pack& pack, std::string* why) {
    if (!isProtectedBuild()) return true;
    if (!pack.encrypted()) { if (why) *why = "this protected game refuses unencrypted content"; return false; }
#if defined(AIVERSE_PROTECT_CONTENT)
    const uint8_t expected[] = {AIVERSE_PROTECT_CONTENT};
    static_assert(sizeof expected == 32, "AIVERSE_PROTECT_CONTENT must be 32 bytes");
    if (crypto_verify32(expected, pack.tocDigest().data()) != 0) {
        if (why) *why = "content does not belong to this build";
        return false;
    }
#endif
    pack.setVerifyReads(true);
    return true;
}

bool protectedAntiDebug() {
#if defined(AIVERSE_PROTECT_ANTIDEBUG) && defined(AIVERSE_PROTECTED_KEY)
    return AIVERSE_PROTECT_ANTIDEBUG != 0;
#else
    return false;
#endif
}

bool debuggerAttached() {
#if defined(_WIN32)
    BOOL remote = FALSE;
    return IsDebuggerPresent() || (CheckRemoteDebuggerPresent(GetCurrentProcess(), &remote) && remote);
#elif defined(__APPLE__)
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
    struct kinfo_proc info {};
    size_t size = sizeof info;
    if (sysctl(mib, 4, &info, &size, nullptr, 0) != 0) return false;
    return (info.kp_proc.p_flag & P_TRACED) != 0;
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)   // Linux and Android
    std::FILE* f = std::fopen("/proc/self/status", "r");
    if (!f) return false;
    char line[256];
    bool traced = false;
    while (std::fgets(line, sizeof line, f)) {
        if (std::strncmp(line, "TracerPid:", 10) == 0) { traced = std::atoi(line + 10) != 0; break; }
    }
    std::fclose(f);
    return traced;
#else
    return false;
#endif
}

// ---- online ("server") key source ----------------------------------------------------------------
namespace {

// Value of a top-level string field "name":"..." in a small JSON object (no escapes needed: hex only).
bool jsonString(const std::string& body, const char* name, std::string& out) {
    const std::string key = std::string("\"") + name + "\"";
    size_t at = body.find(key);
    if (at == std::string::npos) return false;
    at = body.find_first_not_of(" \t\r\n", at + key.size());
    if (at == std::string::npos || body[at] != ':') return false;
    at = body.find_first_not_of(" \t\r\n", at + 1);
    if (at == std::string::npos || body[at] != '"') return false;
    const size_t end = body.find('"', at + 1);
    if (end == std::string::npos) return false;
    out = body.substr(at + 1, end - at - 1);
    return true;
}
void fail(std::string* error, const std::string& why) { if (error) *error = why; }
} // namespace

Key wrapServerKey(const Key& buildSecret, const BuildId& build, const GrantNonce& nonce, const Key& k) {
    std::string msg = domainMessage(AIVERSE_OBF("aiverse-protect-grant-v1"), build.data(), build.size());
    msg.append(reinterpret_cast<const char*>(nonce.data()), nonce.size());
    uint8_t pad[32];
    crypto_blake2b_keyed(pad, sizeof pad, buildSecret.data(), buildSecret.size(), reinterpret_cast<const uint8_t*>(msg.data()), msg.size());
    Key out{};
    for (size_t i = 0; i < out.size(); ++i) out[i] = uint8_t(k[i] ^ pad[i]);
    crypto_wipe(pad, sizeof pad);
    return out;
}

KeyCheck keyCheck(const Key& k) {
    std::string msg = domainMessage(AIVERSE_OBF("aiverse-protect-kcv-v1"), k.data(), k.size());
    uint8_t h[32];
    crypto_blake2b(h, sizeof h, reinterpret_cast<const uint8_t*>(msg.data()), msg.size());
    wipeString(msg);
    KeyCheck out{};
    std::memcpy(out.data(), h, out.size());
    return out;
}

bool fromHex(const std::string& hex, uint8_t* out, size_t size) {
    if (hex.size() != size * 2) return false;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < size; ++i) {
        const int hi = nib(hex[2 * i]), lo = nib(hex[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = uint8_t(hi << 4 | lo);
    }
    return true;
}

std::string grantJson(const BuildId& build, const ServerGrant& grant) {
    return "{\"schema\":1,\"build\":\"" + toHex(build.data(), build.size()) + "\",\"nonce\":\"" +
           toHex(grant.nonce.data(), grant.nonce.size()) + "\",\"wrapped\":\"" +
           toHex(grant.wrapped.data(), grant.wrapped.size()) + "\"}";
}

bool parseGrant(const std::string& body, const BuildId& build, ServerGrant& out, std::string* error) {
    std::string nonce, wrapped, forBuild;
    if (!jsonString(body, "nonce", nonce) || !jsonString(body, "wrapped", wrapped))
        return fail(error, "key server reply has no nonce/wrapped"), false;
    if (jsonString(body, "build", forBuild) && forBuild != toHex(build.data(), build.size()))
        return fail(error, "key server answered for another build"), false;
    ServerGrant g;
    if (!fromHex(nonce, g.nonce.data(), g.nonce.size()) || !fromHex(wrapped, g.wrapped.data(), g.wrapped.size()))
        return fail(error, "key server reply is malformed"), false;
    out = g;
    return true;
}

bool validKeyServerUrl(const std::string& url) {
    if (url.size() > 2048) return false;
    for (unsigned char c : url) if (c <= ' ' || c >= 0x7f || c == '"' || c == '\'' || c == '\\' || c == '<' || c == '>') return false;
    if (url.rfind("https://", 0) == 0) return url.size() > 8 && url[8] != '/';
    for (const char* local : {"http://localhost", "http://127.0.0.1"}) {
        const size_t n = std::strlen(local);
        if (url.rfind(local, 0) == 0 && (url.size() == n || url[n] == ':' || url[n] == '/')) return true;
    }
    return false;
}

const ServerConfig* protectedServerConfig() {
#if defined(AIVERSE_PROTECT_SERVER_URL) && defined(AIVERSE_PROTECTED_KEY) && defined(AIVERSE_PROTECT_BUILD_ID) && defined(AIVERSE_PROTECT_KCV)
    static const ServerConfig config = [] {
        ServerConfig c;
        static const volatile uint8_t url[] = {AIVERSE_PROTECT_SERVER_URL};   // masked with the layout
        const uint8_t secret[] = {AIVERSE_PROTECTED_KEY};
        const uint8_t build[] = {AIVERSE_PROTECT_BUILD_ID};
        const uint8_t check[] = {AIVERSE_PROTECT_KCV};
        static_assert(sizeof secret == 32 && sizeof build == 16 && sizeof check == 8, "protected server settings");
        c.secretInLayout = true;
        std::memcpy(c.secret.data(), secret, 32);   // stays in the per-build layout until unlockGrant
        const uint8_t share[] = {AIVERSE_PROTECT_SHARE};
        const uint8_t perm[] = {AIVERSE_PROTECT_PERM};
        std::memcpy(c.layout.share.data(), share, 32);
        std::memcpy(c.layout.perm.data(), perm, 32);
        std::string u(sizeof url, '\0');
        for (size_t i = 0; i < sizeof url; ++i) u[i] = char(url[i]);
        maskWithLayout(reinterpret_cast<uint8_t*>(u.data()), u.size(), c.layout);
        c.url = std::move(u);
        std::memcpy(c.build.data(), build, 16);
        std::memcpy(c.check.data(), check, 8);
#ifdef AIVERSE_PROTECT_CACHE
        c.cache = AIVERSE_PROTECT_CACHE != 0;
#endif
        return c;
    }();
    return &config;
#else
    return nullptr;
#endif
}

namespace {
Key g_activatedKey{};    // the key XOR g_activatedMask
Key g_activatedMask{};
std::atomic<bool> g_activated{false};
std::mutex g_activatedMutex;
} // namespace

void setActivatedContentKey(const Key& key) {
    std::lock_guard<std::mutex> lock(g_activatedMutex);
    if (g_activated.load(std::memory_order_acquire)) return;   // set once
    g_activatedMask = randomKey();
    for (size_t i = 0; i < key.size(); ++i) g_activatedKey[i] = uint8_t(key[i] ^ g_activatedMask[i]);
    g_activated.store(true, std::memory_order_release);
}

bool activatedContentKey(Key& out) {
    if (!g_activated.load(std::memory_order_acquire)) return false;
    for (size_t i = 0; i < out.size(); ++i) out[i] = uint8_t(g_activatedKey[i] ^ g_activatedMask[i]);
    return true;
}

bool unlockGrant(const ServerConfig& config, const ServerGrant& grant, Key& out, std::string* error) {
    if (config.secretInLayout && !validKeyLayout(config.layout)) return fail(error, "corrupt key layout"), false;
    Key secret = config.secretInLayout ? unwrapBuildKey(config.secret, config.layout) : config.secret;
    Key k = wrapServerKey(secret, config.build, grant.nonce, grant.wrapped);
    wipeBytes(secret.data(), secret.size());
    if (keyCheck(k) != config.check) { wipeBytes(k.data(), k.size()); return fail(error, "key server grant does not match this build"), false; }
    out = k;
    wipeBytes(k.data(), k.size());
    return true;
}

#if defined(__EMSCRIPTEN__)
namespace {
// Web: platform/web/protect-activate.js (--pre-js) activates before main() and leaves the key server's
// reply in Module.aiverseGrant, or the reason in Module.aiverseGrantError. Both are read once and cleared.
EM_JS_DEPS(aiverse_protect_grant, "$stringToNewUTF8,$UTF8ToString");
EM_JS(char*, aiverse_take_grant, (int wantError), {
    var key = wantError ? 'aiverseGrantError' : 'aiverseGrant';
    var v = (typeof Module !== 'undefined' && typeof Module[key] === 'string') ? Module[key] : '';
    if (Module) Module[key] = undefined;
    return stringToNewUTF8(v);
});
EM_JS(void, aiverse_forget_grant, (const char* build), {
    try { localStorage.removeItem('aiverse-grant-' + UTF8ToString(build)); } catch (e) {}
});
std::string takeGrant(bool error) {
    char* s = aiverse_take_grant(error ? 1 : 0);
    std::string out = s ? s : "";
    std::free(s);
    return out;
}
} // namespace
#endif

void forgetWebGrant(const ServerConfig& config) {
#if defined(__EMSCRIPTEN__)
    aiverse_forget_grant(toHex(config.build.data(), config.build.size()).c_str());
#else
    (void)config;
#endif
}

bool fetchServerGrant(const ServerConfig& config, const std::string& gameId, uint32_t timeoutMs,
                      ServerGrant& out, std::string* error) {
#if defined(__EMSCRIPTEN__)
    (void)gameId; (void)timeoutMs;
    const std::string body = takeGrant(false);
    if (body.empty()) {
        const std::string why = takeGrant(true);
        return fail(error, why.empty() ? "this web build was not activated (missing protect-activate.js)" : why), false;
    }
    return parseGrant(body, config.build, out, error);
#else
    struct Wait { std::mutex m; std::condition_variable cv; bool done = false; HttpReply reply; };
    auto wait = std::make_shared<Wait>();
    HttpCall call;
    call.method = "POST";
    call.url = config.url;
    call.headers = {{"Content-Type", "application/json"}, {"Accept", "application/json"}};
    std::string game;
    for (char c : gameId) if (std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-') game += c;
    call.body = "{\"schema\":1,\"build\":\"" + toHex(config.build.data(), config.build.size()) + "\",\"game\":\"" + game + "\"}";
    call.timeoutMs = timeoutMs;
    call.forbidRedirects = true;
    call.maxReplyBytes = 4096;
    const bool started = httpRequest(call, [wait](HttpReply r) {
        std::lock_guard<std::mutex> lock(wait->m);
        wait->reply = std::move(r);
        wait->done = true;
        wait->cv.notify_all();
    });
    if (!started) return fail(error, "this build has no HTTP stack"), false;
    std::unique_lock<std::mutex> lock(wait->m);
    if (!wait->cv.wait_for(lock, std::chrono::milliseconds(timeoutMs + 2000), [&] { return wait->done; }))
        return fail(error, "key server did not answer in time"), false;
    const HttpReply& r = wait->reply;
    if (r.status == 0) return fail(error, r.timeout ? "key server did not answer in time" : "no connection to the key server" + (r.error.empty() ? std::string() : ": " + r.error)), false;
    if (r.status != 200) return fail(error, "key server refused activation (HTTP " + std::to_string(r.status) + ")"), false;
    return parseGrant(r.body, config.build, out, error);
#endif
}

} // namespace aiverse::pack
