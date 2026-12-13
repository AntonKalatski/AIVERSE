// Voice chat in the editor and over MCP (docs/voice-chat.md):
//
//   voice_get       game.json "voice" (enabled, microphone prompt text, default mode / channel), the InputFlow actions,
//                   what packaging and the server need. Read-only.
//   voice_set       write game.json "voice" (validated, one History step, expectedVersion guard).
//   voice_simulate  offline: a synthetic talker in noise through the real capture chain (HPF, denoise, VAD, AGC), Opus,
//                   the shared VoiceRelay with simulated peers (team, position) and a lossy, jittery network into each
//                   listener's jitter buffer. Returns bitrate, noise reduction, who hears the speaker on the channel and
//                   per listener decoded / FEC / concealed frames; with includeAudio the microphone input and what the
//                   first listener hears as WAV (the panel's loopback). Nothing is saved; no device is opened.
#include "VoiceOps.h"
#include "BrandingOps.h"

#include "engine/audio/gen/NoteRender.h"
#include "engine/voice/JitterBuffer.h"
#include "engine/voice/VoiceRelay.h"
#include "engine/voice/VoiceTransmitter.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::editor {
namespace {
namespace vc = aiverse::voice;

void needProject(const Workspace& ws) {
    if (ws.project.dir.empty()) throw std::runtime_error("no game is open: call open_game first");
}

const char* const kModes[] = {"open", "ptt", "muted"};
const char* const kChannels[] = {"team", "all", "proximity"};

bool oneOf(const std::string& v, const char* const* list, size_t n) {
    for (size_t i = 0; i < n; ++i) if (v == list[i]) return true;
    return false;
}

// The block as the client and aiversebuild read it.
Json resolved(const Json& block) {
    Json r = Json::object();
    const bool on = block.isObject() ? block["enabled"].boolean(true) : block.boolean(false);
    r.set("enabled", Json::fromBool(on));
    r.set("microphoneReason", Json::string(block.isObject() && !block.getStr("microphoneReason").empty()
                                               ? block.getStr("microphoneReason") : "Talk to other players with voice chat."));
    r.set("mode", Json::string(block.isObject() ? block.getStr("mode", "ptt") : "ptt"));
    r.set("channel", Json::string(block.isObject() ? block.getStr("channel", "team") : "team"));
    return r;
}

void validate(const Json& block) {
    if (block.isNull() || block.type() == Json::Type::Bool) return;
    if (!block.isObject()) throw std::runtime_error("voice: expected true / false or an object");
    for (const auto& [key, _] : block.members())
        if (key != "enabled" && key != "microphoneReason" && key != "mode" && key != "channel")
            throw std::runtime_error("voice: unknown key '" + key + "' (enabled, microphoneReason, mode, channel)");
    if (block.has("enabled") && block["enabled"].type() != Json::Type::Bool) throw std::runtime_error("voice.enabled: expected true / false");
    if (block.has("microphoneReason") && (!block["microphoneReason"].isString() || block.getStr("microphoneReason").size() > 200))
        throw std::runtime_error("voice.microphoneReason: a sentence of at most 200 characters");
    if (block.has("mode") && !oneOf(block.getStr("mode"), kModes, 3)) throw std::runtime_error("voice.mode: open, ptt or muted");
    if (block.has("channel") && !oneOf(block.getStr("channel"), kChannels, 3))
        throw std::runtime_error("voice.channel: team, all or proximity");
}

// Synthetic voice: harmonic source with a slow pitch contour and a syllable envelope (seeded, deterministic).
struct Talker {
    double phase = 0, t = 0;
    void fill(float* x, int n, bool talking, float level) {
        for (int i = 0; i < n; ++i, t += 1.0 / vc::kVoiceSampleRate) {
            float v = 0.f;
            if (talking) {
                const double f0 = 130.0 + 30.0 * std::sin(2 * std::numbers::pi * 0.5 * t);
                phase += 2 * std::numbers::pi * f0 / vc::kVoiceSampleRate;
                for (int k = 1; k * f0 < 3500; ++k) v += float(std::sin(k * phase) / k);
                v *= level * float(0.6 + 0.4 * std::sin(2 * std::numbers::pi * 4 * t));
            }
            x[i] = v;
        }
    }
};

float rmsDb(const std::vector<float>& x, size_t from, size_t to) {
    double s = 0;
    to = std::min(to, x.size());
    if (to <= from) return -120.f;
    for (size_t i = from; i < to; ++i) s += double(x[i]) * x[i];
    return float(10.0 * std::log10(std::max(1e-12, s / double(to - from))));
}

std::vector<int16_t> pcm16(const std::vector<float>& x) {
    std::vector<int16_t> o(x.size());
    for (size_t i = 0; i < x.size(); ++i) o[i] = int16_t(std::lround(std::clamp(x[i], -1.f, 1.f) * 32767.f));
    return o;
}

uint8_t channelOf(const std::string& c) {
    if (c == "all") return uint8_t(vc::VoiceChannel::All);
    if (c == "proximity") return uint8_t(vc::VoiceChannel::Proximity);
    return uint8_t(vc::VoiceChannel::Team);
}

Json simulate(const Json& p) {
    const double seconds = std::clamp(p.has("seconds") ? p["seconds"].toDouble(6) : 6.0, 1.0, 20.0);
    const float noiseDb = float(std::clamp(p.has("noiseDb") ? p["noiseDb"].toDouble(-45) : -45.0, -90.0, -10.0));
    const double loss = std::clamp(p.has("lossPercent") ? p["lossPercent"].toDouble(5) : 5.0, 0.0, 50.0);
    const int jitterMs = int(std::clamp<int64_t>(p.getInt("jitterMs", 20), 0, 200));
    const int latencyMs = int(std::clamp<int64_t>(p.getInt("latencyMs", 40), 0, 500));
    const std::string channel = p.getStr("channel", "team");
    if (!oneOf(channel, kChannels, 3)) throw std::runtime_error("channel: team, all or proximity");
    vc::TransmitterSettings ts;
    ts.mode = vc::TalkMode::OpenMic;
    ts.channel = channelOf(channel);
    ts.capture.denoise = p.has("denoise") ? p.getBool("denoise") : true;
    if (p.has("denoiseDb")) ts.capture.denoiseDb = float(std::clamp(p["denoiseDb"].toDouble(24), 0.0, 40.0));
    if (p.has("bitrate")) ts.encoder.bitrate = int(std::clamp<int64_t>(p.getInt("bitrate"), 6000, 64000));
    vc::RelaySettings rs;
    if (p.has("proximityRadius")) rs.proximityRadius = float(std::clamp(p["proximityRadius"].toDouble(30), 1.0, 1000.0));
    rs.maxPacketsPerSec = 200;   // the simulation is not a flood test
    vc::VoiceRelay relay(rs);
    // Members: id 1 is the speaker; peers default to a teammate nearby, an enemy nearby and a teammate far away.
    struct Peer { uint32_t id; std::string name; uint8_t team; float x, y, z; };
    std::vector<Peer> peers;
    const Json& pj = p["peers"];
    if (pj.isArray() && pj.size() > 16) throw std::runtime_error("peers: at most 16");
    if (pj.isArray() && pj.size()) {
        for (size_t i = 0; i < pj.size(); ++i) {
            const Json& e = pj[i];
            peers.push_back({uint32_t(i + 2), e.getStr("name", "peer " + std::to_string(i + 1)), uint8_t(std::clamp<int64_t>(e.getInt("team", 1), 0, 255)),
                             float(e["x"].toDouble(0)), float(e["y"].toDouble(0)), float(e["z"].toDouble(0))});
        }
    } else {
        peers = {{2, "teammate, 5 m", 1, 5, 0, 0}, {3, "enemy, 8 m", 2, 8, 0, 0}, {4, "teammate, 80 m", 1, 80, 0, 0}};
    }
    const uint8_t speakerTeam = uint8_t(std::clamp<int64_t>(p.getInt("speakerTeam", 1), 0, 255));
    relay.addMember(1, 1, speakerTeam);
    relay.setPose(1, 0, 0, 0);
    for (const auto& pr : peers) { relay.addMember(pr.id, 1, pr.team); relay.setPose(pr.id, pr.x, pr.y, pr.z); }

    vc::VoiceTransmitter tx(1, ts);
    std::map<uint32_t, vc::JitterBuffer> jb;
    std::map<uint32_t, std::vector<float>> heardAudio;
    std::map<uint32_t, int> speechFrames;
    struct InFlight { uint64_t at; uint32_t to; std::vector<uint8_t> bytes; };
    std::vector<InFlight> net;
    std::mt19937 rng(uint32_t(p.getInt("seed", 7)));
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    std::normal_distribution<float> gauss(0.f, 1.f);
    const float noiseAmp = std::pow(10.f, noiseDb / 20.f);
    Talker talker;
    const int frames = int(seconds * 50.0);
    std::vector<float> mic, processed;
    std::vector<float> frame(vc::kVoiceFrameSamples), out(vc::kVoiceFrameSamples);
    std::vector<std::vector<uint8_t>> packets;
    uint64_t bytesSent = 0;
    int framesSent = 0, routed = 0;
    for (int f = 0; f < frames; ++f) {
        const double t = f / 50.0;
        const bool talking = t >= 1.0 && std::fmod(t - 1.0, 1.8) < 1.2;
        talker.fill(frame.data(), int(frame.size()), talking, 0.12f);
        for (auto& v : frame) v += noiseAmp * 1.7320508f * gauss(rng) * 0.577f;
        mic.insert(mic.end(), frame.begin(), frame.end());
        packets.clear();
        tx.process(frame, packets);
        processed.insert(processed.end(), frame.begin(), frame.end());
        const uint64_t now = uint64_t(f) * 20;
        for (const auto& pk : packets) {
            if (pk.size() > 12) { bytesSent += pk.size() - 12; ++framesSent; }
            relay.route(1, pk, now, [&](uint32_t l, std::span<const uint8_t> b) {
                ++routed;
                if (uni(rng) * 100.0 < loss) return;
                const uint64_t at = now + uint64_t(latencyMs) + uint64_t(uni(rng) * jitterMs);
                net.push_back({at, l, std::vector<uint8_t>(b.begin(), b.end())});
            });
        }
        for (auto it = net.begin(); it != net.end();) {
            if (it->at <= now) {
                if (auto vp = vc::decodeVoicePacket(it->bytes.data(), it->bytes.size())) jb[it->to].push(*vp, it->at);
                it = net.erase(it);
            } else ++it;
        }
        for (const auto& pr : peers) {
            auto& b = jb[pr.id];
            const auto kind = b.pull(out);
            if (kind == vc::FrameKind::Decoded || kind == vc::FrameKind::Fec) ++speechFrames[pr.id];
            auto& a = heardAudio[pr.id];
            a.insert(a.end(), out.begin(), out.end());
        }
    }
    // Noise reduction: first second is noise only (the suppressor converges in the first half).
    const size_t s0 = vc::kVoiceSampleRate / 2, s1 = vc::kVoiceSampleRate;
    const float before = rmsDb(mic, s0, s1), after = rmsDb(processed, s0, s1);
    const double talkSeconds = std::max(0.02, framesSent / 50.0);
    Json r = Json::object();
    r.set("seconds", Json::number(seconds, 2));
    r.set("channel", Json::string(channel));
    r.set("framesSent", Json::number(int64_t(framesSent)));
    r.set("bitrateKbps", Json::number(double(bytesSent) * 8.0 / talkSeconds / 1000.0, 1));
    r.set("noiseBeforeDb", Json::number(double(before), 1));
    r.set("noiseAfterDb", Json::number(double(after), 1));
    r.set("noiseReductionDb", Json::number(double(before - after), 1));
    Json ls = Json::array();
    for (uint32_t id : relay.listeners(1, ts.channel)) ls.push(Json::number(int64_t(id)));
    r.set("hearsSpeaker", ls);
    Json list = Json::array();
    for (const auto& pr : peers) {
        const auto& st = jb[pr.id].stats();
        Json o = Json::object();
        o.set("id", Json::number(int64_t(pr.id)));
        o.set("name", Json::string(pr.name));
        o.set("team", Json::number(int64_t(pr.team)));
        o.set("distance", Json::number(double(std::sqrt(pr.x * pr.x + pr.y * pr.y + pr.z * pr.z)), 1));
        o.set("framesHeard", Json::number(int64_t(speechFrames[pr.id])));
        o.set("decoded", Json::number(int64_t(st.decoded)));
        o.set("fec", Json::number(int64_t(st.fec)));
        o.set("concealed", Json::number(int64_t(st.concealed)));
        o.set("jitterMs", Json::number(double(st.jitterMs), 1));
        o.set("bufferFrames", Json::number(int64_t(st.targetFrames)));
        list.push(std::move(o));
    }
    r.set("listeners", list);
    if (p.getBool("includeAudio")) {
        r.set("micWav_base64", Json::string(base64Encode(audio::gen::encodeWav(pcm16(mic), 1, vc::kVoiceSampleRate))));
        r.set("sentWav_base64", Json::string(base64Encode(audio::gen::encodeWav(pcm16(processed), 1, vc::kVoiceSampleRate))));
        if (!peers.empty())
            r.set("heardWav_base64", Json::string(base64Encode(audio::gen::encodeWav(pcm16(heardAudio[peers.front().id]), 1, vc::kVoiceSampleRate))));
    }
    r.set("summary", Json::string(std::to_string(framesSent) + " frames at " +
                                  std::to_string(int(std::lround(double(bytesSent) * 8.0 / talkSeconds / 1000.0))) + " kbps, noise -" +
                                  std::to_string(int(std::lround(before - after))) + " dB, heard by " + std::to_string(ls.size()) + " of " +
                                  std::to_string(peers.size())));
    return r;
}
} // namespace

void registerVoiceOps(Workspace& ws) {
    Workspace* w = &ws;
    auto add = [&ws](const char* name, const char* desc, const std::string& schema, Workspace::OpFn fn) {
        ws.registerOp({name, desc, Json::parse(schema), std::move(fn), false});
    };
    add("voice_get",
        "Voice chat of the open game (docs/voice-chat.md): game.json 'voice' as written and as the client / packaging read it "
        "(enabled, microphoneReason shown in the iOS / macOS permission prompt, default talk mode and channel), the InputFlow "
        "actions with their default bindings, and what else is needed (server config \"voice\", or the standalone relay for "
        "party voice). Read-only.",
        R"({"properties":{},"additionalProperties":false})", [w](const Json&) {
            needProject(*w);
            const Json& block = w->project.manifest["voice"];
            Json r = Json::object();
            r.set("voice", block.isNull() ? Json() : block);
            r.set("resolved", resolved(block));
            r.set("version", Json::string(block.dump()));
            Json actions = Json::array();
            auto action = [&](const char* name, const char* keys, const char* what) {
                Json a = Json::object();
                a.set("action", Json::string(name));
                a.set("defaults", Json::string(keys));
                a.set("does", Json::string(what));
                actions.push(std::move(a));
            };
            action("Voice.PushToTalk", "V, gamepad D-pad down", "held: transmit (push-to-talk mode)");
            action("Voice.ToggleMute", "F7", "mute / unmute the microphone");
            action("Voice.CycleChannel", "F9", "team -> all -> proximity");
            r.set("context", Json::string("VoiceChat"));
            r.set("actions", actions);
            Json needs = Json::array();
            needs.push(Json::string("match / lobby server: config \"voice\": true (or {\"proximityRadius\": 30, ...})"));
            needs.push(Json::string("party voice outside a match: aiverse_voicerelay + tickets from the game's backend"));
            needs.push(Json::string("UI: Lua table voice.* (speakers, mute, mode, permission)"));
            r.set("needs", needs);
            const bool on = resolved(block)["enabled"].boolean(false);
            r.set("summary", Json::string(on ? "voice chat on (" + resolved(block).getStr("mode") + ", " + resolved(block).getStr("channel") + ")"
                                             : "voice chat off"));
            return r;
        });
    add("voice_set",
        "Turn voice chat on or off and set its defaults in game.json 'voice': {enabled, microphoneReason, mode: open|ptt|muted, "
        "channel: team|all|proximity}, true / false, or null to remove. Packaging then adds the microphone permission (iOS / macOS "
        "usage text, Android RECORD_AUDIO) and the Opus codec only for games with voice. Validated; one History step; pass "
        "expectedVersion from voice_get to refuse a stale edit.",
        R"({"properties":{"voice":{"type":["object","boolean","null"]},"expectedVersion":{"type":"string"}},"required":["voice"],"additionalProperties":false})",
        [w](const Json& p) {
            needProject(*w);
            Json m = w->project.manifest;
            if (p.has("expectedVersion") && p.getStr("expectedVersion") != m["voice"].dump())
                throw std::runtime_error("Voice settings changed. Read voice_get again before saving.");
            const Json& block = p["voice"];
            validate(block);   // throws: nothing saved
            const bool changed = m["voice"].dump() != block.dump();
            if (block.isNull()) m.erase("voice");
            else m.set("voice", block);
            if (changed) {
                Json previous = std::move(w->project.manifest);
                w->project.manifest = std::move(m);
                std::string err;
                if (!w->project.saveManifest(&err, "Edit voice chat")) {
                    w->project.manifest = std::move(previous);
                    throw std::runtime_error(err);
                }
                w->note({Change::Project, 0, 0, -1, -1, -1, "голосовой чат"});
            }
            Json r = Json::object();
            r.set("changed", Json::fromBool(changed));
            r.set("resolved", resolved(w->project.manifest["voice"]));
            r.set("version", Json::string(w->project.manifest["voice"].dump()));
            r.set("ok", Json::fromBool(true));
            r.set("summary", Json::string(changed ? "game.json: voice updated" : "game.json: voice unchanged"));
            return r;
        });
    add("voice_simulate",
        "Offline voice chat simulation, no microphone or network: a synthetic talker in white noise (noiseDb) goes through the "
        "engine's capture chain (high-pass, noise suppression, VAD, AGC) and Opus, the shared voice relay routes it on 'channel' "
        "to simulated peers [{name, team, x, y, z}] (default: teammate 5 m, enemy 8 m, teammate 80 m), and a network with "
        "lossPercent / latencyMs / jitterMs feeds each listener's jitter buffer. Returns bitrate, noise before / after the "
        "suppressor, who hears the speaker, per listener heard / FEC-recovered / concealed frames and jitter; includeAudio adds "
        "WAVs (base64) of the microphone, what was sent and what the first peer hears. Deterministic for a seed.",
        R"({"properties":{"seconds":{"type":"number","minimum":1,"maximum":20},"noiseDb":{"type":"number"},"lossPercent":{"type":"number","minimum":0,"maximum":50},
            "latencyMs":{"type":"integer","minimum":0,"maximum":500},"jitterMs":{"type":"integer","minimum":0,"maximum":200},
            "channel":{"enum":["team","all","proximity"]},"denoise":{"type":"boolean"},"denoiseDb":{"type":"number"},"bitrate":{"type":"integer"},
            "proximityRadius":{"type":"number"},"speakerTeam":{"type":"integer"},"seed":{"type":"integer"},"includeAudio":{"type":"boolean"},
            "peers":{"type":"array","items":{"type":"object"}}},"additionalProperties":false})",
        [](const Json& p) { return simulate(p); });
}

} // namespace aiverse::editor
