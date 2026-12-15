// VOCE speech in the editor and over MCP (docs/speech.md): voices of the open game's audio.json "speech" section,
// preview of a line (audio, words with phonemes, mouth keys), and baked external voices (tools/speech/bake_lines.py).
//
//   speech_voices      presets, the "speech" section, every voice with its settings and baked folder
//   speech_preview     one line in a voice (saved or inline): WAV, words with times and phonemes, viseme keys; a
//                      "neural" voice renders through SYNAPSE (NeuralSpeechBackend, model kept loaded between calls)
//   speech_voice_set   add / replace / delete a voice in audio.json (checked by the engine's loader before saving)
//   speech_lines       the lines of "baked" voices (speech_lines.json + Lua sound.say literals) and which files exist
//   speech_bake        runs the voices' providers (audio/speech_providers.json) for missing lines
//
// The Studio Speech panel (apps/studio-web/src/panels/SpeechPanel.tsx) runs the same ops.
#include "SpeechOps.h"
#include "BrandingOps.h"
#include "ShellCommand.h"

#include "engine/audio/Audio.h"
#include "engine/audio/NeuralSpeechBackend.h"
#include "engine/audio/SpeechPlayer.h"
#include "engine/audio/gen/NoteRender.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace aiverse::editor {
namespace {
namespace fs = std::filesystem;
namespace speech = aiverse::audio::speech;

constexpr size_t kMaxPreviewBytes = 8u * 1024u * 1024u;

void needProject(const Workspace& ws) {
    if (ws.project.dir.empty()) throw std::runtime_error("no game is open: call open_game first");
}

std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

bool safeName(const std::string& n) {
    if (n.empty() || n.size() > 64) return false;
    for (char c : n)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return false;
    return n.find("..") == std::string::npos && n.front() != '.';
}

// Content-relative folder inside the game: no absolute paths, no "..".
bool safeFolder(const std::string& f) {
    if (f.empty() || f.size() > 200 || f.front() == '/' || f.front() == '\\' || f.find(':') != std::string::npos) return false;
    for (const auto& part : fs::path(f))
        if (part == ".." || part == ".") return false;
    return true;
}

Json readBank(const Workspace& ws, bool& existed) {
    const fs::path f = fs::path(ws.project.dir) / "audio.json";
    existed = fs::is_regular_file(f);
    if (!existed) return Json::object();
    try {
        Json j = Json::parse(readFile(f));
        if (!j.isObject()) throw std::runtime_error("audio.json must be an object");
        return j;
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("audio.json is not valid JSON, fix it first: ") + e.what());
    }
}

std::function<bool(const std::string&, std::string&)> projectReader(const Workspace& ws) {
    const fs::path dir = ws.project.dir;
    return [dir](const std::string& rel, std::string& out) {
        if (!safeFolder(rel)) return false;
        const fs::path p = (dir / rel).lexically_normal();
        if (!fs::is_regular_file(p)) return false;
        out = readFile(p);
        return true;
    };
}

// Neural voices stay loaded between previews of the same game (loading a Piper model takes about a second).
std::shared_ptr<audio::SpeechNeuralBackend> neuralFor(const Workspace& ws) {
    static std::string dir;
    static std::shared_ptr<audio::SpeechNeuralBackend> backend;
    if (!backend || dir != ws.project.dir) {
        dir = ws.project.dir;
        backend = audio::makeNeuralSpeechBackend(projectReader(ws));
    }
    return backend;
}

// A silent engine with the game's bank (and the speech section VOCE needs), as the game client loads it.
struct Probe {
    audio::AudioEngine engine;
    std::unique_ptr<audio::SpeechPlayer> player;
    Probe(const Workspace& ws, Json bank) {
        audio::AudioConfig cfg;
        cfg.openDevice = false;
        engine.init(cfg);
        if (!bank.has("speech")) bank.set("speech", Json::object());
        std::string err;
        if (!engine.loadBank(bank, projectReader(ws), &err)) throw std::runtime_error("the engine refuses audio.json: " + err);
        player = std::make_unique<audio::SpeechPlayer>(engine);
        player->setReader(projectReader(ws));
        if (!player->load(bank, &err)) throw std::runtime_error(err);
    }
    void neural(const Workspace& ws) { if (!player->hasNeural()) player->setNeural(neuralFor(ws)); }
};

const char* langName(speech::Lang l) { return l == speech::Lang::Ru ? "ru" : l == speech::Lang::En ? "en" : "auto"; }
const char* visemeName(speech::Viseme v) {
    static const char* n[] = {"silence", "aa", "ee", "oh", "fv", "mbp"};
    return n[int(v)];
}

Json voiceJson(const audio::SpeechVoiceDef& d) {
    Json o = Json::object();
    o.set("name", Json::string(d.name));
    o.set("pitch", Json::number(double(d.voice.pitch), 2));
    o.set("pitchRange", Json::number(double(d.voice.pitchRange), 3));
    o.set("formantScale", Json::number(double(d.voice.formantScale), 3));
    o.set("rate", Json::number(double(d.voice.rate), 3));
    o.set("breathiness", Json::number(double(d.voice.breathiness), 3));
    o.set("roughness", Json::number(double(d.voice.roughness), 3));
    o.set("tilt", Json::number(double(d.voice.tilt), 3));
    o.set("volume", Json::number(double(d.voice.volume), 3));
    o.set("whisper", Json::fromBool(d.voice.whisper));
    o.set("robot", Json::fromBool(d.voice.robot));
    o.set("seed", Json::number(int64_t(d.voice.seed)));
    o.set("vary", Json::fromBool(d.vary));
    o.set("lang", Json::string(langName(d.lang)));
    if (!d.sound.empty()) o.set("sound", Json::string(d.sound));
    if (!d.baked.empty()) o.set("baked", Json::string(d.baked));
    if (!d.neural.empty()) o.set("neural", Json::string(d.neural));
    if (d.speaker) o.set("speaker", Json::number(int64_t(d.speaker)));
    if (!d.style.empty()) o.set("style", Json::string(d.style));
    return o;
}

std::string pythonExe() {
    if (const char* p = std::getenv("AIVERSE_PYTHON")) return p;
#if defined(_WIN32)
    return "python";
#else
    return "python3";
#endif
}

std::string quote(const std::string& s) {
#if defined(_WIN32)
    if (s.find('"') != std::string::npos) throw std::runtime_error("a command line argument cannot contain '\"'");
    return "\"" + s + "\"";
#else
    std::string o = "'";
    for (char c : s) { if (c == '\'') o += "'\\''"; else o += c; }
    return o + "'";
#endif
}

// tools/speech/bake_lines.py --json: the one implementation of line collection, keys and providers.
Json runBake(const Workspace& ws, const Json& p, bool dryRun) {
    const fs::path script = fs::path(ws.engineDir) / "tools" / "speech" / "bake_lines.py";
    std::error_code ec;
    if (!fs::is_regular_file(script, ec)) throw std::runtime_error("tools/speech/bake_lines.py not found in the engine folder");
    std::string cmd = quote(pythonExe()) + " " + quote(script.string()) + " " + quote(ws.project.dir) + " --json";
    if (dryRun) cmd += " --dry-run";
    if (p.getBool("force")) cmd += " --force";
    if (p.has("voice")) {
        const std::string v = p.getStr("voice");
        if (!safeName(v)) throw std::runtime_error("voice: letters, digits, _ - . (<= 64)");
        cmd += " --voice " + quote(v);
    }
#if defined(_WIN32)
    std::FILE* pipe = shellOpen("\"" + cmd + "\"");
#else
    std::FILE* pipe = shellOpen(cmd);
#endif
    if (!pipe) throw std::runtime_error("cannot start Python (set AIVERSE_PYTHON)");
    std::string out;
    char buf[4096];
    while (size_t n = std::fread(buf, 1, sizeof buf, pipe)) out.append(buf, n);
    shellClose(pipe);
    const size_t brace = out.rfind("\n{") != std::string::npos ? out.rfind("\n{") + 1 : (out.rfind('{', 0) == 0 ? 0 : std::string::npos);
    if (brace == std::string::npos) throw std::runtime_error("bake_lines.py failed (is Python 3 installed? set AIVERSE_PYTHON): " + out.substr(0, 2000));
    try { return Json::parse(out.substr(brace)); }
    catch (const std::exception&) { throw std::runtime_error("bake_lines.py failed: " + out.substr(0, 2000)); }
}

} // namespace

void registerSpeechOps(Workspace& ws) {
    Workspace* w = &ws;
    auto add = [&ws](const char* name, const char* desc, const std::string& schema, Workspace::OpFn fn) {
        ws.registerOp({name, desc, Json::parse(schema), std::move(fn), false});
    };
    add("speech_voices",
        "VOCE speech voices of the open game (audio.json \"speech\" section, docs/speech.md): every voice with its resolved "
        "settings (preset applied), the presets, voice keys, the playback sound and line cache, and loader warnings. "
        "\"default\" always exists. Voices with \"baked\" play files made by speech_bake; \"neural\" voices run a Piper / VITS "
        "or Kokoro model on the device (SYNAPSE).",
        R"({"properties":{},"additionalProperties":false})", [w](const Json&) {
            needProject(*w);
            bool existed = false;
            Probe probe(*w, readBank(*w, existed));
            Json list = Json::array();
            const auto names = probe.player->voiceNames();
            if (std::find(names.begin(), names.end(), "default") == names.end()) {
                audio::SpeechVoiceDef def;
                def.name = "default";
                list.push(voiceJson(def));
            }
            for (const auto& n : names)
                if (const auto* d = probe.player->voice(n)) list.push(voiceJson(*d));
            Json presets = Json::array();
            for (auto n : speech::voicePresetNames()) presets.push(Json::string(std::string(n)));
            Json warn = Json::array();
            for (const auto& x : probe.player->warnings()) warn.push(Json::string(x));
            Json r = Json::object();
            r.set("voices", list);
            r.set("presets", presets);
            r.set("keys", Json::parse(R"(["preset","pitch","pitchRange","formantScale","rate","breathiness","roughness","tilt","volume","whisper","robot","seed","vary","sound","lang","baked","neural","speaker","style"])"));
            r.set("warnings", warn);
            r.set("audioJson", Json::fromBool(existed));
            r.set("summary", Json::string(std::to_string(list.size()) + " voice(s)"));
            return r;
        });
    add("speech_preview",
        "Speak one line without saving: in a voice of audio.json ('voice') or an inline voice ('define', same keys as "
        "audio.json, e.g. {\"preset\":\"female\",\"pitch\":210}). VOCE markup works: +stress, *emphasis*, [pause 300]. "
        "Returns seconds, the source ('synth', 'baked' when a baked file exists, 'neural' for a Piper / VITS voice rendered "
        "on the device, with 'ipa' = the symbols sent to the model), words with times and phonemes, mouth "
        "keys in vivid::Viseme order and, unless includeAudio is false, a mono 16-bit WAV (wav_base64).",
        R"({"properties":{"text":{"type":"string"},"voice":{"type":"string"},"define":{"type":"object"},
            "characterSeed":{"type":"integer","minimum":0},"includeAudio":{"type":"boolean"}},"required":["text"],"additionalProperties":false})",
        [w](const Json& p) {
            needProject(*w);
            const std::string text = p.getStr("text");
            if (text.empty() || text.size() > 2000) throw std::runtime_error("text: 1..2000 bytes");
            bool existed = false;
            Probe probe(*w, readBank(*w, existed));
            std::string voice = p.getStr("voice", "default");
            if (p.has("define")) {
                audio::SpeechVoiceDef d;
                if (auto bad = audio::parseSpeechVoice(p["define"], d); !bad.empty()) throw std::runtime_error("define: " + bad);
                d.name = "__preview";
                probe.player->defineVoice(d);
                voice = d.name;
            } else if (voice != "default" && !probe.player->voice(voice)) {
                throw std::runtime_error("unknown voice '" + voice + "' (speech_voices lists them)");
            }
            const size_t bakedBefore = probe.player->bakedHits();
            const auto* vdef = probe.player->voice(voice);
            const bool neuralVoice = vdef && !vdef->neural.empty();
            if (neuralVoice) probe.neural(*w);
            const size_t warnBefore = probe.player->warnings().size();
            auto ln = probe.player->line(voice, text, uint32_t(p.getInt("characterSeed", 0)));
            if (!ln || !ln->clip) throw std::runtime_error("nothing to say");
            Json words = Json::array();
            for (const auto& wd : ln->utterance.words) {
                Json o = Json::object();
                o.set("text", Json::string(wd.text));
                o.set("start", Json::number(double(wd.start), 3));
                o.set("end", Json::number(double(wd.end), 3));
                o.set("lang", Json::string(langName(wd.lang)));
                o.set("phonemes", Json::string(speech::transcribe(wd.text, wd.lang)));
                words.push(std::move(o));
            }
            Json keys = Json::array();
            for (const auto& k : ln->visemes) {
                Json o = Json::object();
                o.set("time", Json::number(double(k.time), 3));
                o.set("viseme", Json::string(visemeName(k.viseme)));
                o.set("weight", Json::number(double(k.weight), 3));
                keys.push(std::move(o));
            }
            Json r = Json::object();
            const bool baked = probe.player->bakedHits() > bakedBefore;
            const bool neural = neuralVoice && probe.player->warnings().size() == warnBefore;
            const char* source = neural ? "neural" : baked ? "baked" : "synth";
            r.set("voice", Json::string(voice == "__preview" ? "" : voice));
            r.set("source", Json::string(source));
            if (neural) {
                speech::SpeakOptions so;
                so.lang = vdef->lang;
                r.set("ipa", Json::string(speech::ipaString(speech::ipaTokens(speech::plan(text, vdef->voice, so), text))));
            }
            if (baked) r.set("bakedKey", Json::string(audio::bakedLineKey(text)));
            r.set("seconds", Json::number(double(ln->clip->seconds()), 3));
            r.set("sampleRate", Json::number(int64_t(ln->clip->sampleRate)));
            r.set("words", words);
            r.set("visemes", keys);
            if (p.getBool("includeAudio", true)) {
                const std::string wav = audio::gen::encodeWav(ln->clip->pcm, ln->clip->channels, ln->clip->sampleRate);
                if (wav.size() <= kMaxPreviewBytes) r.set("wav_base64", Json::string(base64Encode(wav)));
            }
            Json warn = Json::array();
            for (const auto& x : probe.player->warnings()) warn.push(Json::string(x));
            r.set("warnings", warn);
            char s[96];
            std::snprintf(s, sizeof s, "%.2f s, %zu words (%s)", double(ln->clip->seconds()), ln->utterance.words.size(), source);
            r.set("summary", Json::string(s));
            return r;
        });
    add("speech_voice_set",
        "Add, replace or delete (voice: null) a VOCE voice in the open game's audio.json \"speech\".\"voices\". Keys: preset "
        "(male, female, child, elder, robot, giant, whisper), pitch (Hz), pitchRange, formantScale, rate, breathiness, "
        "roughness, tilt, volume, whisper, robot, seed, vary, sound, lang (ru, en, auto), baked (content folder of lines "
        "made by speech_bake), neural (content path of a Piper or Kokoro .onnx with its .onnx.json next to it), speaker (multi-speaker "
        "neural model), style (Kokoro: content path of the voice's style pack .bin). The engine's loader checks the result before it is written; the change is undoable.",
        R"({"properties":{"name":{"type":"string"},"voice":{"type":["object","null"]}},"required":["name","voice"],"additionalProperties":false})",
        [w](const Json& p) {
            needProject(*w);
            const std::string name = p.getStr("name");
            if (!safeName(name) || name == "default") throw std::runtime_error("name: letters, digits, _ - . (<= 64), not 'default'");
            bool existed = false;
            Json bank = readBank(*w, existed);
            Json& sp = bank.member("speech");
            if (!sp.isObject()) sp = Json::object();
            Json& voices = sp.member("voices");
            if (!voices.isObject()) voices = Json::object();
            const bool had = voices.has(name);
            std::string what;
            if (p["voice"].isNull()) {
                if (!had) throw std::runtime_error("no voice '" + name + "' in audio.json");
                voices.erase(name);
                what = "Голос удалён: " + name;
            } else {
                audio::SpeechVoiceDef d;
                if (auto bad = audio::parseSpeechVoice(p["voice"], d); !bad.empty()) throw std::runtime_error(name + ": " + bad);
                if (!d.baked.empty() && !safeFolder(d.baked)) throw std::runtime_error("baked: a folder inside the game, e.g. speech/" + name);
                voices.set(name, p["voice"]);
                what = std::string(had ? "Голос изменён: " : "Голос добавлен: ") + name;
            }
            Probe probe(*w, bank);   // the client's loader must accept it
            const fs::path f = fs::path(w->project.dir) / "audio.json";
            std::ofstream o(f, std::ios::binary);
            if (!o) throw std::runtime_error("cannot write audio.json");
            o << bank.dump(2) << "\n";
            o.close();
            w->note({Change::Project, 0, 0, -1, -1, -1, what});
            Json warn = Json::array();
            for (const auto& x : probe.player->warnings()) warn.push(Json::string(x));
            Json r = Json::object();
            r.set("ok", Json::fromBool(true));
            r.set("name", Json::string(name));
            r.set("deleted", Json::fromBool(p["voice"].isNull()));
            if (const auto* d = probe.player->voice(name)) r.set("resolved", voiceJson(*d));
            r.set("warnings", warn);
            r.set("summary", Json::string("audio.json: " + what));
            return r;
        });
    add("speech_lines",
        "Lines of the open game's \"baked\" voices: audio/speech_lines.json ({voice: [line, ...]}) plus every literal "
        "sound.say(\"...\", {voice = \"x\"}) in its Lua. Each line has its file key and status: kept (file exists), pending "
        "(a provider will make it), no-provider (add the voice to audio/speech_providers.json). Lines without a file are "
        "synthesized by the game. Needs Python 3 (AIVERSE_PYTHON).",
        R"({"properties":{"voice":{"type":"string"}},"additionalProperties":false})", [w](const Json& p) {
            needProject(*w);
            Json r = runBake(*w, p, true);
            size_t pending = 0;
            for (const auto& l : r["lines"].items()) pending += l.getStr("status") != "kept";
            r.set("summary", Json::string(std::to_string(r["lines"].size()) + " line(s), " + std::to_string(pending) + " without a file"));
            return r;
        });
    add("speech_bake",
        "Bake the missing lines of the open game's \"baked\" voices with their providers (audio/speech_providers.json: "
        "{\"voices\": {name: {\"command\": [..., \"{out}\"], \"stdin\": \"{text}\"}}}, e.g. Piper or a cloud TTS script). Runs "
        "without a shell in the game folder; existing files are kept unless force. Each line reports baked / kept / failed "
        "(with the provider's error). Editor-time only: games never run providers.",
        R"({"properties":{"voice":{"type":"string"},"force":{"type":"boolean"}},"additionalProperties":false})", [w](const Json& p) {
            needProject(*w);
            Json r = runBake(*w, p, false);
            const int64_t made = r["baked"].integer(0);
            if (made > 0) w->note({Change::Project, 0, 0, -1, -1, -1, "Реплики озвучены: " + std::to_string(made)});
            r.set("summary", Json::string("baked " + std::to_string(made) + ", kept " + std::to_string(r["kept"].integer(0)) +
                                          ", failed " + std::to_string(r["failed"].integer(0))));
            return r;
        });
}

} // namespace aiverse::editor
