// Player mods (engine/mods, docs/mods.md): signatures, manifest rules, trust, order, conflicts, overlay.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "engine/mods/Ed25519.h"
#include "engine/mods/Mods.h"
#include "engine/pack/Sha256.h"
#include "third_party/monocypher/monocypher.h"

using namespace aiverse;
using namespace aiverse::mods;
namespace fs = std::filesystem;

static int g_fail = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_fail; std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static std::string hex(const uint8_t* p, size_t n) { return pack::toHex(p, n); }
static std::array<uint8_t, 32> unhex32(const char* h) {
    std::array<uint8_t, 32> r{};
    for (size_t i = 0; i < 32; ++i) { unsigned v; std::sscanf(h + 2 * i, "%2x", &v); r[i] = uint8_t(v); }
    return r;
}
static std::string b64(const uint8_t* p, size_t n) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = uint32_t(p[i]) << 16 | (i + 1 < n ? uint32_t(p[i + 1]) << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        o += t[v >> 18 & 63]; o += t[v >> 12 & 63];
        o += i + 1 < n ? t[v >> 6 & 63] : '='; o += i + 2 < n ? t[v & 63] : '=';
    }
    return o;
}

// RFC 8032 Ed25519 signing for the tests (the engine only verifies; authors sign with tools/mods/aiverse_mod.py).
struct TestKey { std::array<uint8_t, 32> seed, pub; };
static TestKey makeKey(const std::array<uint8_t, 32>& seed) {
    TestKey k{seed, {}};
    auto h = sha512(seed.data(), 32);
    uint8_t a[32];
    crypto_eddsa_trim_scalar(a, h.data());
    crypto_eddsa_scalarbase(k.pub.data(), a);
    return k;
}
static Signature sign(const TestKey& k, const std::string& msg) {
    auto h = sha512(k.seed.data(), 32);
    uint8_t a[32];
    crypto_eddsa_trim_scalar(a, h.data());
    std::string rin(reinterpret_cast<const char*>(h.data() + 32), 32);
    rin += msg;
    auto rh = sha512(rin.data(), rin.size());
    uint8_t r[32];
    crypto_eddsa_reduce(r, rh.data());
    Signature sig{};
    crypto_eddsa_scalarbase(sig.data(), r);
    std::string kin(reinterpret_cast<const char*>(sig.data()), 32);
    kin.append(reinterpret_cast<const char*>(k.pub.data()), 32);
    kin += msg;
    auto kh = sha512(kin.data(), kin.size());
    uint8_t kk[32];
    crypto_eddsa_reduce(kk, kh.data());
    crypto_eddsa_mul_add(sig.data() + 32, kk, a, r);
    return sig;
}

static std::string sha(const std::string& s) { auto d = pack::sha256(s.data(), s.size()); return hex(d.data(), d.size()); }
static void put(const fs::path& p, const std::string& s) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << s; }

struct ModFiles { std::string id; std::vector<std::pair<std::string, std::string>> files; std::string extra; std::vector<std::string> perms; };
static std::string writeMod(const fs::path& root, const ModFiles& m, const TestKey* signer = nullptr, const char* game = "demo") {
    const fs::path dir = root / m.id;
    std::string files, perms;
    for (auto& [p, c] : m.files) { put(dir / p, c); files += std::string(files.empty() ? "" : ",") + "\"" + p + "\":\"" + sha(c) + "\""; }
    for (auto& p : m.perms) perms += std::string(perms.empty() ? "" : ",") + "\"" + p + "\"";
    const std::string manifest = std::string("{\"abi\":\"aiverse-game-mod-1\",\"id\":\"") + m.id + "\",\"version\":\"1.0.0\",\"game\":{\"id\":\"" + game +
                                 "\",\"version\":\">=1.0.0 <2.0.0\"},\"permissions\":[" + perms + "],\"files\":{" + files + "}" + m.extra + "}";
    put(dir / "mod.json", manifest);
    if (signer) {
        auto s = sign(*signer, signedMessage(game, m.id, "1.0.0", sha(manifest)));
        put(dir / "mod.sig", "{\"key\":\"" + b64(signer->pub.data(), 32) + "\",\"signature\":\"" + b64(s.data(), 64) + "\"}");
    }
    return manifest;
}

static const ModState* mod(const ModSet& s, const std::string& id) {
    for (auto& m : s.mods) if (m.manifest.id == id) return &m;
    return nullptr;
}
static bool conflict(const ModSet& s, const std::string& kind, const std::string& target, const std::string& winner) {
    for (auto& c : s.conflicts) if (c.kind == kind && c.target == target && c.winner == winner) return true;
    return false;
}

int main(int argc, char** argv) {
    // tools/mods/test_aiverse_mod.py: aiverse_mods_tests --resolve MODS_FOLDER GAME_JSON -> 0 when every mod there is
    // active and trusted (the engine accepts what the author tool signed).
    if (argc == 4 && std::string(argv[1]) == "--resolve") {
        std::string game;
        diskReader()(argv[3], game);
        ModSet s = resolve(policyFromGame(Json::parse(game), ""), {argv[2]}, {});
        std::printf("%s\n", s.report().dump(2).c_str());
        bool ok = !s.mods.empty();
        for (auto& m : s.mods) ok = ok && m.active && m.trust == Trust::Trusted;
        return ok ? 0 : 1;
    }
    // SHA-512 (FIPS 180-4 "abc") and RFC 8032 Ed25519 test vectors 1 and 2.
    auto d = sha512("abc", 3);
    CHECK(hex(d.data(), 64) == "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");
    auto big = std::string(1000, 'a');
    d = sha512(big.data(), big.size());
    CHECK(hex(d.data(), 64).substr(0, 16) == "67ba5535a46e3f86");
    {
        auto k1 = makeKey(unhex32("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"));
        CHECK(hex(k1.pub.data(), 32) == "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
        auto s1 = sign(k1, "");
        CHECK(hex(s1.data(), 64) == "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
        CHECK(ed25519Verify(k1.pub, "", s1));
        auto k2 = makeKey(unhex32("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb"));
        auto s2 = sign(k2, std::string(1, char(0x72)));
        CHECK(hex(s2.data(), 64).substr(0, 32) == "92a009a9f0d4cab8720e820b5f642540");
        CHECK(ed25519Verify(k2.pub, std::string(1, char(0x72)), s2));
        CHECK(!ed25519Verify(k2.pub, std::string(1, char(0x73)), s2));
        CHECK(!ed25519Verify(k1.pub, std::string(1, char(0x72)), s2));
        auto bad = s2; bad[63] ^= 0x10;   // S >= L or a different S
        CHECK(!ed25519Verify(k2.pub, std::string(1, char(0x72)), bad));
        CHECK(publicKeyFromBase64(b64(k1.pub.data(), 32)) == std::optional<PublicKey>(k1.pub));
        CHECK(!publicKeyFromBase64("abc"));
        CHECK(!signatureFromBase64(b64(k1.pub.data(), 32)));
        // A signature made by tools/pkg/aiverse_signing.py (seed 32 x 0x01, message "aiverse").
        auto pyKey = publicKeyFromBase64("iojj3XQJ8ZX9UtstPLpdcspnCb8dlBIb83SIAbQPb1w=");
        auto pySig = signatureFromBase64("ugHpCO46OWS+2hkpcXGtiPE7wjdbVfZp+Q0jhlYImZh/f6QXqYlc1RP16bG2mHFLMXf0FB795b0b1XWYvKfrCw==");
        CHECK(pyKey && pySig && ed25519Verify(*pyKey, "aiverse", *pySig));
    }
    // Versions and ranges (Studio plugin syntax).
    CHECK(versionInRange("1.2.3", ">=1.0.0 <2.0.0"));
    CHECK(!versionInRange("2.0.0", ">=1.0.0 <2.0.0"));
    CHECK(versionInRange("1.0.0", ""));
    CHECK(versionInRange("1.4", "=1.4.0"));
    CHECK(!validRange(">=x"));
    // Manifest rules.
    {
        Manifest m; std::string why;
        auto make = [](const std::string& files, const std::string& perms) {
            return "{\"abi\":\"aiverse-game-mod-1\",\"id\":\"m\",\"version\":\"1.0.0\",\"game\":\"demo\",\"permissions\":[" + perms + "],\"files\":{" + files + "}}";
        };
        const std::string z(64, '0');
        CHECK(parseManifest(make("\"files/models/a.glb\":\"" + z + "\"", "\"assets\""), m, &why));
        CHECK(!parseManifest(make("\"files/game.json\":\"" + z + "\"", "\"data\""), m, &why));
        CHECK(!parseManifest(make("\"files/native/x/x.cpp\":\"" + z + "\"", "\"assets\""), m, &why));
        CHECK(!parseManifest(make("\"files/scripts/ai.lua\":\"" + z + "\"", "\"data\",\"assets\""), m, &why));
        CHECK(parseManifest(make("\"files/ui/menu.lua\":\"" + z + "\"", "\"ui\""), m, &why));
        CHECK(!parseManifest(make("\"files/ui/menu.lua\":\"" + z + "\"", "\"assets\""), m, &why));
        CHECK(why.find("'ui'") != std::string::npos);
        CHECK(!parseManifest(make("\"files/../x.png\":\"" + z + "\"", "\"assets\""), m, &why));
        CHECK(!parseManifest(make("\"patches/rules.txt\":\"" + z + "\"", "\"data\""), m, &why));
        CHECK(parseManifest(make("\"logic/income.twin.lua\":\"" + z + "\"", "\"logic\""), m, &why) && m.logic.at("income") == "logic/income.twin.lua");
        CHECK(!parseManifest(make("\"other/x.png\":\"" + z + "\"", "\"assets\""), m, &why));
        CHECK(parseManifest(make("\"README.md\":\"" + z + "\"", ""), m, &why));
        CHECK(!parseManifest(make("\"files/a.png\":\"xyz\"", "\"assets\""), m, &why));
        CHECK(!parseManifest(make("\"files/content.rpak\":\"" + z + "\"", "\"assets\""), m, &why));
    }
    // Merge patch (RFC 7386) and logic injection.
    {
        Json t = Json::parse(R"({"a":1,"b":{"c":2,"d":3},"e":[1,2]})");
        Json r = mergePatch(t, Json::parse(R"({"a":null,"b":{"c":5},"e":[9],"f":"x"})"));
        CHECK(r.dump(-1) == R"({"b":{"c":5,"d":3},"e":[9],"f":"x"})");
        std::string rules = R"({"nativeModules":[{"id":"income","config":{"amount":5}},{"id":"other"}]})";
        CHECK(injectLogic({{"income", "function tick(s) end"}}, rules));
        CHECK(Json::parse(rules)["nativeModules"][size_t(0)].getStr("modTwin") == "function tick(s) end");
        CHECK(!Json::parse(rules)["nativeModules"][size_t(1)].has("modTwin"));
        std::string none = R"({"types":{}})";
        CHECK(!injectLogic({{"income", "x"}}, none));
    }
    // Policy from game.json.
    auto author = makeKey(unhex32("0101010101010101010101010101010101010101010101010101010101010101"));
    auto stranger = makeKey(unhex32("0202020202020202020202020202020202020202020202020202020202020202"));
    const std::string gameJson = std::string(R"({"id":"demo","version":"1.3.0","mods":{"enabled":true,"sandbox":["assets","data"],"authors":[{"name":"Studio","keys":[")") +
                                 b64(author.pub.data(), 32) + R"("]}]}})";
    Policy policy = policyFromGame(Json::parse(gameJson), "");
    CHECK(policy.enabled && policy.authors.size() == 1 && policy.sandbox == (kAssets | kData) && policy.allow == kAllPermissions);
    {
        std::string why;
        CHECK(!validPolicyBlock(Json::parse(R"({"enabled":true,"allow":["code"]})"), &why));
        CHECK(!validPolicyBlock(Json::parse(R"({"enable":true})"), &why));
        CHECK(validPolicyBlock(Json::parse(R"({"enabled":true,"trust":"mods-trust.json"})"), &why));
        Policy fromFile = policyFromGame(Json::parse(R"({"id":"demo","mods":{"enabled":true,"trust":"t.json"}})"),
                                         "{\"schema\":3,\"authors\":[{\"github\":\"someone\",\"keys\":[\"" + b64(author.pub.data(), 32) + "\"]}]}");
        CHECK(fromFile.authors.size() == 1 && fromFile.authors[0].name == "someone");
    }
    // Resolution on disk.
    const fs::path root = fs::temp_directory_path() / ("aiverse_mods_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::remove_all(root);
    const fs::path game = root / "game", mods = root / "mods";
    put(game / "rules.json", R"({"types":{"tank":{"hp":100,"speed":3}},"nativeModules":[{"id":"income","config":{"amount":5}}]})");
    put(game / "models/tank.glb", "base tank");
    put(game / "game.json", gameJson);
    writeMod(mods, {"alpha", {{"files/models/tank.glb", "alpha tank"}, {"patches/rules.json", R"({"types":{"tank":{"hp":150}}})"}}, "", {"assets", "data"}});
    writeMod(mods, {"beta", {{"patches/rules.json", R"({"types":{"tank":{"hp":90,"armor":2}}})"}, {"files/maps/new.json", "{\"name\":\"new\"}"}}, "", {"data"}});
    writeMod(mods, {"gamma", {{"logic/income.twin.lua", "function tick(s) s.v.x = 1 end"}, {"files/models/tank.glb", "gamma tank"}}, "", {"logic", "assets"}}, &author);
    writeMod(mods, {"delta", {{"logic/income.twin.lua", "function tick(s) end"}}, "", {"logic"}});                    // unsigned logic: refused
    writeMod(mods, {"eps", {{"files/a.png", "x"}}, ",\"requires\":{\"missing\":\">=1.0.0\"}", {"assets"}});        // missing requirement
    writeMod(mods, {"zeta", {{"files/b.png", "x"}}, ",\"conflicts\":[\"alpha\"]", {"assets"}});                     // declared conflict
    writeMod(mods, {"eta", {{"files/c.png", "x"}}, ",\"loadBefore\":[\"alpha\"]", {"assets"}}, &stranger);          // unknown key: sandboxed
    writeMod(mods, {"theta", {{"files/d.png", "x"}}, "", {"assets"}});
    put(mods / "theta/files/d.png", "tampered");                                                                       // digest mismatch
    writeMod(mods, {"iota", {{"files/e.png", "x"}}, "", {"assets"}}, nullptr, "other-game");                          // other game
    writeMod(mods, {"kappa", {{"files/f.png", "x"}}, "", {"assets"}}, &author);
    put(mods / "kappa/mod.sig", "{\"key\":\"" + b64(author.pub.data(), 32) + "\",\"signature\":\"" + std::string(86, 'A') + "==\"}");   // bad signature
    UserOrder order;
    order.order = {"gamma", "beta", "alpha"};
    ModSet set = resolve(policy, {mods.string()}, order);
    auto active = [&](const char* id) { auto m = mod(set, id); return m && m->active; };
    CHECK(active("alpha") && active("beta") && active("gamma") && active("eta"));
    CHECK(!active("delta") && mod(set, "delta")->error.find("only to signed mods") != std::string::npos);
    CHECK(!active("eps") && mod(set, "eps")->error.find("missing") != std::string::npos);
    CHECK(!active("zeta") && mod(set, "zeta")->error.find("conflicts") != std::string::npos);
    CHECK(!active("theta") && mod(set, "theta")->error.find("SHA-256") != std::string::npos);
    CHECK(!active("iota") && mod(set, "iota")->error.find("other-game") != std::string::npos);
    CHECK(!active("kappa") && mod(set, "kappa")->error.find("mod.sig") != std::string::npos);
    CHECK(mod(set, "gamma")->trust == Trust::Trusted && mod(set, "gamma")->signedBy == "Studio");
    CHECK(mod(set, "eta")->trust == Trust::Sandboxed && !mod(set, "eta")->warnings.empty());
    // Order: gamma, beta, then eta before alpha (loadBefore), alpha.
    std::vector<std::string> ids;
    for (auto& m : set.mods) if (m.active) ids.push_back(m.manifest.id);
    CHECK((ids == std::vector<std::string>{"gamma", "beta", "eta", "alpha"}));
    // Conflicts: alpha replaces gamma's tank model; alpha's hp patch overlaps beta's.
    CHECK(conflict(set, "file", "models/tank.glb", "alpha"));
    CHECK(conflict(set, "key", "rules.json#/types/tank/hp", "alpha"));
    CHECK(!set.setHash.empty());
    // Overlay reads.
    FileReader base = [&](const std::string& rel, std::string& out) { return diskReader()((game / rel).string(), out); };
    std::string out;
    CHECK(set.read("models/tank.glb", base, out) && out == "alpha tank");
    CHECK(set.read("rules.json", base, out));
    {
        Json r = Json::parse(out);
        CHECK(r["types"]["tank"].getInt("hp") == 150 && r["types"]["tank"].getInt("armor") == 2 && r["types"]["tank"].getInt("speed") == 3);
        CHECK(r["nativeModules"][size_t(0)].getStr("modTwin") == "function tick(s) s.v.x = 1 end");
    }
    CHECK(set.read("maps/new.json", base, out) && Json::parse(out).getStr("name") == "new");
    CHECK(!set.read("models/other.glb", base, out));
    CHECK(set.logic().count("income") == 1);
    Json report = set.report();
    CHECK(report.getInt("active") == 4 && report["conflicts"].size() >= 2);
    CHECK(report.dump().find(root.string()) == std::string::npos);   // the report names folders, not local paths
    // The player's order changes the winner and the identity; disabling removes the mod.
    UserOrder order2;
    order2.order = {"alpha", "beta", "gamma"};
    ModSet set2 = resolve(policy, {mods.string()}, order2);
    CHECK(set2.read("models/tank.glb", base, out) && out == "gamma tank");
    CHECK(set2.setHash != set.setHash);
    order2.disabled = {"gamma"};
    ModSet set3 = resolve(policy, {mods.string()}, order2);
    CHECK(!mod(set3, "gamma")->active && !mod(set3, "gamma")->enabled && set3.logic().empty());
    // Same input, same result.
    CHECK(resolve(policy, {mods.string()}, order).setHash == set.setHash);
    // A game that does not accept mods, or only signed mods.
    Policy off = policy; off.enabled = false;
    CHECK(resolve(off, {mods.string()}, order).empty());
    Policy signedOnly = policy; signedOnly.unsigned_ = false;
    ModSet so = resolve(signedOnly, {mods.string()}, order);
    CHECK(so.activeCount() == 1 && mod(so, "gamma")->active);
    // Circular load order.
    const fs::path cyc = root / "cyc";
    writeMod(cyc, {"one", {{"files/1.png", "1"}}, ",\"loadAfter\":[\"two\"]", {"assets"}});
    writeMod(cyc, {"two", {{"files/2.png", "2"}}, ",\"loadAfter\":[\"one\"]", {"assets"}});
    ModSet c = resolve(policy, {cyc.string()}, {});
    CHECK(c.empty() && mod(c, "one")->error.find("circular") != std::string::npos);
    // Player order file round trip.
    UserOrder rt = parseUserOrder(dumpUserOrder(order2));
    CHECK(rt.order == order2.order && rt.disabled == order2.disabled);
    CHECK(parseUserOrder("garbage").order.empty());
    CHECK(reservedContentPath("game.json") && reservedContentPath("Native/x.cpp") && !reservedContentPath("rules.json"));
    fs::remove_all(root);
    std::printf("mods_test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
