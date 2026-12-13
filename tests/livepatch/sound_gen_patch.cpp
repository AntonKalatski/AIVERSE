// LivePatch: generated sound and music edits on pause (engine/livepatch/SoundGenPatch.h + SoundGenHost.h) against a
// real offline AudioEngine: packet framing and bounds, addresses, sound-gen: (generate and synth), music-gen:,
// preview, rollback, refusal of unknown names / files / mixed packets, and the EitherAdapter routing next to the
// Stage 32 upload adapter.
#include "engine/livepatch/SoundGenHost.h"
#include <iostream>

using namespace aiverse;
using namespace aiverse::livepatch;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::cerr << "FAIL: " << what << '\n'; ++failures; }
}
std::vector<uint8_t> packet(const std::string& header, const std::string& body = {}) {
    std::vector<uint8_t> out(SoundGenPacketMagic.begin(), SoundGenPacketMagic.end());
    const auto n = uint32_t(header.size());
    for (int i = 0; i < 4; ++i) out.push_back(uint8_t(n >> (8 * i)));
    out.insert(out.end(), header.begin(), header.end());
    out.insert(out.end(), body.begin(), body.end());
    return out;
}
const Scope scope{std::string(40, 'a'), std::string(64, 'b'), std::string(32, 'c'), 9};
struct Allow final : Verifier {
    bool verify(const Envelope&, std::span<const uint8_t>) noexcept override { return true; }
};
} // namespace

int main() {
    // addresses and packets
    check(parseSoundGenAddress("sound-gen:boom").has_value() && parseSoundGenAddress("sound-gen:boom")->name == "boom", "sound-gen address");
    check(parseSoundGenAddress("music-gen:battle")->kind == SoundGenTarget::Music, "music-gen address");
    check(!parseSoundGenAddress("sound:boom") && !parseSoundGenAddress("sound-gen:") && !parseSoundGenAddress("music-gen:" + std::string(129, 'x')),
          "bad addresses refused");
    check(parseSoundGenPacket(packet(R"({"generate":"boom"})")).has_value(), "generate packet");
    check(parseSoundGenPacket(packet(R"({"synth":{"wave":"sine"},"preview":true})")).has_value(), "synth packet");
    check(!parseSoundGenPacket(packet(R"({"generate":"boom","synth":{}})")), "two sources refused");
    check(!parseSoundGenPacket(packet(R"({"generate":"boom"})", "RIFF")), "body refused (JSON only)");
    check(!parseSoundGenPacket(packet(R"({"generate":"boom","file":"x.wav"})")), "unknown key refused");
    check(!parseSoundGenPacket(packet(R"({})")), "empty header refused");

    audio::AudioEngine engine;
    audio::AudioConfig cfg;
    cfg.openDevice = false;
    cfg.sampleRate = 48000;
    engine.init(cfg);
    std::string err;
    check(engine.loadBank(Json::parse(R"({"sounds":{"boom":{"generate":"explosion"},"amb":{"generate":"wind","bus":"ambient","loop":true}},
                                          "music":{"theme":{"generate":{"text":"calm","bars":2}}}})"), nullptr, &err), "bank loads");
    SoundGenAdapter gen(makeSoundGenHost(engine));
    SoundPatchAdapter upload(SoundPatchHost{[](const std::string&) { return false; }, [](const std::string&) { return nullptr; },
                                            [](const std::string&) { return SoundClips{}; }, [](const std::string&, SoundClips) { return false; }});
    check(gen.supports(Kind::Sound, "sound-gen:boom") && !gen.supports(Kind::Sound, "sound:boom") && !gen.supports(Kind::Model, "sound-gen:boom"),
          "adapter targets");
    EitherAdapter both(std::make_unique<SoundGenAdapter>(makeSoundGenHost(engine)), std::make_unique<SoundPatchAdapter>(upload));
    check(both.supports(Kind::Sound, "sound-gen:boom") && both.supports(Kind::Sound, "sound:boom"), "either adapter routes both prefixes");

    Session s;
    Barrier bar{scope, 7, true, true, true};
    check(s.open(bar) == Result::Ok, "session");
    Allow allow;
    const auto id = engine.find("boom");
    const auto before = engine.sound(id)->clips;
    {   // sound-gen: generate, 3 takes, preview plays it
        Envelope e{scope, std::string(32, '1'), std::string(64, '2'), 0, 7, Kind::Sound, "sound-gen:boom"};
        const auto p = packet(R"({"generate":{"text":"small distant explosion","variations":3},"preview":true})");
        check(s.stage(bar, e, p, allow, both) == Result::Ok, "stage sound-gen");
        check(engine.sound(id)->clips == before, "staging touches nothing");
        check(s.preview(bar, e.patchId) == Result::Ok && engine.sound(id)->clips.size() == 3, "three new takes published");
        std::vector<float> buf(4800 * 2);
        engine.render(buf.data(), 4800);
        float pk = 0;
        for (float v : buf) pk = std::max(pk, std::fabs(v));
        check(pk > 0.01f, "preview played the new sound");
        check(s.rollback(bar, e.patchId) == Result::Ok && engine.sound(id)->clips == before, "rollback restores the old clips");
    }
    {   // sound-gen: synth layers
        Envelope e{scope, std::string(32, '3'), std::string(64, '2'), s.revision(), 7, Kind::Sound, "sound-gen:boom"};
        check(s.stage(bar, e, packet(R"({"synth":[{"wave":"square","freq":[880,220],"duration":0.2}]})"), allow, both) == Result::Ok, "stage synth");
        check(s.preview(bar, e.patchId) == Result::Ok && engine.sound(id)->clips.size() == 1 && engine.sound(id)->clips != before, "synth published");
        check(s.rollback(bar, e.patchId) == Result::Ok, "synth rollback");
    }
    {   // refusals
        Envelope e{scope, std::string(32, '4'), std::string(64, '2'), s.revision(), 7, Kind::Sound, "sound-gen:nope"};
        check(s.stage(bar, e, packet(R"({"generate":"boom"})"), allow, both) == Result::PrepareFailed, "unknown sound refused");
        e.target = "sound-gen:boom";
        check(s.stage(bar, e, packet(R"({"synth":{"wave":"banana"}})"), allow, both) == Result::PrepareFailed, "bad synth refused");
        check(s.stage(bar, e, packet(R"({"generate":{"text":"x","provider":"cloud.model"}})"), allow, both) == Result::PrepareFailed,
              "non-runtime provider refused on the device");
        e.target = "music-gen:theme";
        check(s.stage(bar, e, packet(R"({"music":{"files":["music/a.ogg"]}})"), allow, both) == Result::PrepareFailed, "music files never read from a packet");
        check(s.stage(bar, e, packet(R"({"synth":{"wave":"sine"}})"), allow, both) == Result::PrepareFailed, "synth refused for music");
    }
    {   // music-gen: replaces the playing playlist, rollback restores it
        engine.playMusic("theme", 0.01f);
        const auto old = engine.musicPlaylist("theme");
        Envelope e{scope, std::string(32, '5'), std::string(64, '2'), s.revision(), 7, Kind::Sound, "music-gen:theme"};
        check(s.stage(bar, e, packet(R"({"generate":{"text":"tense battle 150 bpm","bars":2}})"), allow, both) == Result::Ok, "stage music-gen");
        check(engine.musicPlaylist("theme") == old, "music staging touches nothing");
        check(s.preview(bar, e.patchId) == Result::Ok && engine.musicPlaylist("theme") != old, "music replaced");
        check(engine.musicHasLayers("theme") && engine.currentMusic() == "theme", "still the adaptive theme, still playing");
        std::vector<float> buf(9600 * 2);
        engine.update(0.1);
        engine.render(buf.data(), 9600);
        float pk = 0;
        for (float v : buf) pk = std::max(pk, std::fabs(v));
        check(pk > 0.01f, "new music audible");
        check(s.rollback(bar, e.patchId) == Result::Ok && engine.musicPlaylist("theme") == old, "music rollback restores the playlist");
    }
    if (failures) { std::cerr << failures << " failure(s)\n"; return 1; }
    std::cout << "livepatch sound-gen: PASS\n";
    return 0;
}
