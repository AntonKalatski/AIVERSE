// LivePatch Stage 32: model and sound uploads (engine/livepatch/AssetPatch.h). CPU only: packet framing and
// bounds, addresses, the model adapter's override/reload transaction against a fake view owner with the real
// engine importer as validator, and the sound adapter against a real offline AudioEngine (replaceSoundClips).
#include "engine/livepatch/AssetPatch.h"
#include "engine/audio/Audio.h"
#include "engine/render/Model.h"
#include <cmath>
#include <iostream>
#include <map>

using namespace aiverse;
using namespace aiverse::livepatch;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::cerr << "FAIL: " << what << '\n'; ++failures; }
}
std::vector<uint8_t> packet(std::string_view magic, const std::string& header, const std::string& body) {
    std::vector<uint8_t> out(magic.begin(), magic.end());
    const auto n = uint32_t(header.size());
    for (int i = 0; i < 4; ++i) out.push_back(uint8_t(n >> (8 * i)));
    out.insert(out.end(), header.begin(), header.end());
    out.insert(out.end(), body.begin(), body.end());
    return out;
}
std::string makeWav(int rate, int channels, float seconds) {
    const uint32_t frames = uint32_t(float(rate) * seconds), bytes = frames * uint32_t(channels) * 2;
    std::string s;
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) s += char((v >> (8 * i)) & 0xFF); };
    auto u16 = [&](uint32_t v) { s += char(v & 0xFF); s += char((v >> 8) & 0xFF); };
    s += "RIFF"; u32(36 + bytes); s += "WAVEfmt "; u32(16); u16(1); u16(uint32_t(channels)); u32(uint32_t(rate));
    u32(uint32_t(rate * channels * 2)); u16(uint32_t(channels * 2)); u16(16); s += "data"; u32(bytes);
    for (uint32_t i = 0; i < frames; ++i)
        for (int c = 0; c < channels; ++c) u16(uint32_t(uint16_t(int16_t(std::lrint(std::sin(0.05 * i) * 12000)))));
    return s;
}
const Scope scope{std::string(40, 'a'), std::string(64, 'b'), std::string(32, 'c'), 9};
struct Allow final : Verifier {
    bool verify(const Envelope&, std::span<const uint8_t>) noexcept override { return true; }
};

const std::string kObj = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";

// Minimal GLB 2.0: one triangle, positions in the BIN chunk.
std::string triangleGlb() {
    const float pos[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    std::string bin(reinterpret_cast<const char*>(pos), sizeof pos);
    std::string json = R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":36}],)"
                       R"("bufferViews":[{"buffer":0,"byteLength":36}],)"
                       R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],)"
                       R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],"nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0})";
    while (json.size() % 4) json.push_back(' ');
    auto u32 = [](std::string& o, uint32_t v) { for (int i = 0; i < 4; ++i) o.push_back(char((v >> (8 * i)) & 0xff)); };
    std::string out = "glTF";
    u32(out, 2);
    u32(out, uint32_t(12 + 8 + json.size() + 8 + bin.size()));
    u32(out, uint32_t(json.size())); u32(out, 0x4E4F534Au); out += json;
    u32(out, uint32_t(bin.size())); u32(out, 0x004E4942u); out += bin;
    return out;
}

void modelTests() {
    check(parseModelAddress("model:marine").has_value() && parseModelAddress("model:marine:2")->index == 2, "model address");
    check(!parseModelAddress("model:") && !parseModelAddress("model:a:01") && !parseModelAddress("model:a:x") &&
          !parseModelAddress("mesh:a"), "bad model addresses");
    const auto ok = packet(ModelPacketMagic, R"({"format":"obj","bytes":)" + std::to_string(kObj.size()) + "}", kObj);
    check(parseModelPacket(ok).has_value(), "obj packet");
    check(!parseModelPacket(packet(ModelPacketMagic, R"({"format":"gltf","bytes":38})", kObj)), "external-reference format refused");
    check(!parseModelPacket(packet(ModelPacketMagic, R"({"format":"obj","bytes":37})", kObj)), "length mismatch");
    check(!parseModelPacket(packet(ModelPacketMagic, R"({"format":"obj","bytes":38,"path":"x"})", kObj)), "extra header key");
    check(!parseModelPacket(packet(ModelPacketMagic, R"({"format":"glb","bytes":38})", kObj)), "glb magic");
    check(!parseModelPacket(packet(SoundPacketMagic, R"({"format":"obj","bytes":38})", kObj)), "wrong magic");

    // Fake view owner: override map + reload counter; validator is the real engine importer.
    std::map<std::string, std::shared_ptr<const std::string>> overrides;
    int reloads = 0;
    bool resident = true;
    ModelPatchHost host{
        [&](const ModelAddress& a) -> std::optional<std::string> {
            if (a.type != "crate" || a.index != 0 || !resident) return {};
            return std::string("models/crate.obj");
        },
        [](const std::string& path, const std::string& bytes) {
            std::vector<std::string> w;
            auto m = render::loadModel(path, [&](const std::string& p, std::string& out) {
                if (p != path) return false;
                out = bytes; return true;
            }, &w);
            return m && !m->meshes.empty();
        },
        [&](const std::string& p) { auto it = overrides.find(p); return it == overrides.end() ? nullptr : it->second; },
        [&](const std::string& p, std::shared_ptr<const std::string> b) {
            if (b) overrides[p] = std::move(b); else overrides.erase(p);
            return true;
        },
        [&](const std::string&) -> size_t { ++reloads; return resident ? 1 : 0; }};
    ModelPatchAdapter adapter(host);
    Session s;
    Barrier b{scope, 40, true, true, true};
    check(s.open(b) == Result::Ok, "open");
    Allow allow;
    Envelope e{scope, std::string(32, '1'), std::string(64, '2'), 0, 40, Kind::Model, "model:crate"};
    check(s.stage(b, e, ok, allow, adapter) == Result::Ok, "stage model");
    check(overrides.empty() && reloads == 0, "staging touches nothing");
    check(s.preview(b, e.patchId) == Result::Ok && overrides.size() == 1 && reloads == 1, "publish overrides + reloads");
    check(s.rollback(b, e.patchId) == Result::Ok && overrides.empty() && reloads == 2, "rollback removes + reloads");
    // Broken file refused at preparation by the importer; wrong extension refused.
    const std::string junk = "this is not a model at all";
    Envelope e2 = e; e2.patchId = std::string(32, '3'); e2.baseRevision = s.revision();
    check(s.stage(b, e2, packet(ModelPacketMagic, R"({"format":"obj","bytes":)" + std::to_string(junk.size()) + "}", junk),
                  allow, adapter) == Result::PrepareFailed, "importer refusal");
    const std::string ply = "ply\nformat ascii 1.0\nend_header\n";
    check(s.stage(b, e2, packet(ModelPacketMagic, R"({"format":"ply","bytes":)" + std::to_string(ply.size()) + "}", ply),
                  allow, adapter) == Result::PrepareFailed, "format must match the authored source");
    // Stage 41b: a .gltf source takes a self-contained GLB (what pack_asset.py builds from .gltf + .bin + textures).
    {
        std::map<std::string, std::shared_ptr<const std::string>> gOverrides;
        ModelPatchHost gltfHost = host;
        gltfHost.source = [](const ModelAddress& a) -> std::optional<std::string> {
            return a.type == "hero" ? std::optional<std::string>("models/hero.gltf") : std::nullopt;
        };
        gltfHost.current = [&](const std::string& p) { auto it = gOverrides.find(p); return it == gOverrides.end() ? nullptr : it->second; };
        gltfHost.setOverride = [&](const std::string& p, std::shared_ptr<const std::string> v) {
            if (v) gOverrides[p] = std::move(v); else gOverrides.erase(p);
            return true;
        };
        gltfHost.reload = [](const std::string&) -> size_t { return 1; };
        ModelPatchAdapter gltfAdapter(gltfHost);
        const std::string glb = triangleGlb();
        Envelope g = e; g.patchId = std::string(32, '5'); g.baseRevision = s.revision(); g.target = "model:hero";
        check(s.stage(b, g, packet(ModelPacketMagic, R"({"format":"glb","bytes":)" + std::to_string(glb.size()) + "}", glb),
                      allow, gltfAdapter) == Result::Ok, "glb accepted for a .gltf source");
        check(s.preview(b, g.patchId) == Result::Ok && gOverrides.count("models/hero.gltf") == 1, "glb override of the .gltf path");
        check(s.rollback(b, g.patchId) == Result::Ok && gOverrides.empty(), "glb rollback");
        Envelope g2 = g; g2.patchId = std::string(32, '6'); g2.baseRevision = s.revision();
        check(s.stage(b, g2, ok, allow, gltfAdapter) == Result::PrepareFailed, "obj still refused for a .gltf source");
        e2.baseRevision = s.revision();
    }
    // Not resident: reload invalidates nothing -> Unchanged, override restored.
    check(s.stage(b, e2, ok, allow, adapter) == Result::Ok, "stage again");
    resident = false;
    check(s.preview(b, e2.patchId) == Result::PublishFailed && overrides.empty(), "non-resident publish unchanged");
}

void soundTests() {
    check(parseSoundAddress("sound:shot.big") == std::string("shot.big") && !parseSoundAddress("sound:"), "sound address");
    const std::string a = makeWav(22050, 1, 0.1f), b = makeWav(44100, 2, 0.05f);
    const auto two = packet(SoundPacketMagic, "{\"clips\":[" + std::to_string(a.size()) + "," + std::to_string(b.size()) + "]}", a + b);
    check(parseSoundPacket(two) && parseSoundPacket(two)->size() == 2, "two clips");
    check(!parseSoundPacket(packet(SoundPacketMagic, "{\"clips\":[" + std::to_string(a.size()) + "]}", a + b)), "trailing bytes");
    check(!parseSoundPacket(packet(SoundPacketMagic, R"({"clips":[16]})", "not audio data!!")), "unknown container");
    check(!parseSoundPacket(packet(SoundPacketMagic, R"({"clips":[]})", "")), "empty");

    audio::AudioEngine engine;
    audio::AudioConfig c; c.openDevice = false; c.sampleRate = 48000;
    engine.init(c);
    const std::string original = makeWav(22050, 1, 0.2f);
    std::string err;
    check(engine.loadBank(Json::parse(R"({"sounds":{"shot":{"file":"shot.wav"}}})"),
                          [&](const std::string& p, std::string& out) { if (p != "shot.wav") return false; out = original; return true; },
                          &err), "bank loads");
    const auto id = engine.find("shot");
    check(id != audio::kNoSound && engine.sound(id)->clips.size() == 1, "sound resident");
    const auto before = engine.sound(id)->clips;
    SoundPatchHost host{
        [&](const std::string& n) { return engine.find(n) != audio::kNoSound; },
        [](const std::string& encoded) -> std::shared_ptr<const audio::Clip> {
            auto clip = std::make_shared<audio::Clip>();
            std::string why;
            if (!audio::decodeClipAs(encoded, 0, 0, *clip, why) || clip->pcm.empty()) return nullptr;
            return clip;
        },
        [&](const std::string& n) { const auto* d = engine.sound(engine.find(n)); return d ? d->clips : SoundClips{}; },
        [&](const std::string& n, SoundClips clips) { return engine.replaceSoundClips(engine.find(n), std::move(clips)); }};
    SoundPatchAdapter adapter(host);
    Session s;
    Barrier bar{scope, 7, true, true, true};
    check(s.open(bar) == Result::Ok, "sound session");
    Allow allow;
    Envelope e{scope, std::string(32, '4'), std::string(64, '2'), 0, 7, Kind::Sound, "sound:shot"};
    check(s.stage(bar, e, two, allow, adapter) == Result::Ok, "stage sound");
    check(engine.sound(id)->clips == before, "staging touches nothing");
    check(s.preview(bar, e.patchId) == Result::Ok && engine.sound(id)->clips.size() == 2, "clips replaced");
    check(s.rollback(bar, e.patchId) == Result::Ok && engine.sound(id)->clips == before, "rollback restores the same clips");
    Envelope e2 = e; e2.patchId = std::string(32, '5'); e2.baseRevision = s.revision(); e2.target = "sound:nope";
    check(s.stage(bar, e2, two, allow, adapter) == Result::PrepareFailed, "unknown sound refused");
    check(!engine.replaceSoundClips(id, {}), "empty clip list refused");
    // Bank reloaded between preview and rollback: rollback refuses (no stale restore), preview retained.
    e2.target = "sound:shot";
    check(s.stage(bar, e2, two, allow, adapter) == Result::Ok && s.preview(bar, e2.patchId) == Result::Ok, "second preview");
    check(engine.loadBank(Json::parse(R"({"sounds":{"shot":{"file":"shot.wav"}}})"),
                          [&](const std::string&, std::string& out) { out = original; return true; }, &err), "bank reload");
    check(s.rollback(bar, e2.patchId) == Result::RollbackFailed, "stale rollback refused");
}
} // namespace

int main() {
    modelTests();
    soundTests();
    if (failures) { std::cerr << failures << " asset patch check(s) failed\n"; return 1; }
    std::cout << "livepatch_asset: ok\n";
    return 0;
}
