// Sound generation in the editor and over MCP (engine/audio/gen): describe a sound or a piece of music in words,
// hear it, and put it into the game's audio.json.
//
//   audio_generate_providers   built-in providers plus the project's process providers (audio/providers.json)
//   audio_generate_preview     render without saving: summary, understood words, synth layers, WAV previews
//   audio_generate_sound       add / replace a sound: keep the description ("generate", rendered at load, deterministic)
//                              or bake WAV files (always for model providers)
//   audio_generate_music       add / replace music: "generate" (adaptive stems at load) or baked stem files + layers
//   audio_generate_livepatch   the LPSGEN1 payload for a MARKUP edit on pause (sound-gen: / music-gen:)
//
// Process providers plug learned text-to-audio models in without engine changes. audio/providers.json:
//   {"providers": [{"id": "my.model", "name": "...", "command": ["python3", "tools/my_model.py"],
//                   "kinds": ["effect", "ambient", "music"], "timeoutSeconds": 120}]}
// The command (run in the project folder, no shell expansion of the request) gets one argument: a request JSON file
// {kind, text, seed, duration, variations, bpm, bars, beatsPerBar, key, scale, sampleRate, outDir}. It writes WAV /
// OGG / FLAC / MP3 files into outDir and prints one JSON line {"stems": [{"name", "file", "intensity"}], "bpm",
// "beatsPerBar", "loopSeconds", "summary"}. The command is project content, trusted like the project's build
// commands; runtime banks never run it (its output is baked into files). Example: tools/audio/providers/.
#include "SoundGenOps.h"
#include "BrandingOps.h"
#include "ShellCommand.h"

#include "engine/audio/Audio.h"
#include "engine/audio/Synth.h"
#include "engine/audio/gen/ProceduralSound.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <stdexcept>

namespace aiverse::editor {
namespace {
namespace fs = std::filesystem;
namespace gen = aiverse::audio::gen;

constexpr size_t kMaxPreviewBytes = 12u * 1024u * 1024u;

void needProject(const Workspace& ws) {
    if (ws.project.dir.empty()) throw std::runtime_error("no game is open: call open_game first");
}

std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

void writeFile(const fs::path& p, const std::string& bytes) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream o(p, std::ios::binary);
    if (!o) throw std::runtime_error("cannot write " + p.filename().string());
    o << bytes;
}

bool safeName(const std::string& n) {
    if (n.empty() || n.size() > 64) return false;
    for (char c : n)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return false;
    return n.find("..") == std::string::npos && n.front() != '.';
}

// ---------------------------------------------------------------- process providers
struct ProcessProviderDef {
    std::string id, name;
    std::vector<std::string> command;
    std::vector<std::string> kinds;
    int timeout = 120;
};

std::vector<ProcessProviderDef> processProviders(const Workspace& ws) {
    std::vector<ProcessProviderDef> out;
    if (ws.project.dir.empty()) return out;
    const fs::path f = fs::path(ws.project.dir) / "audio" / "providers.json";
    if (!fs::is_regular_file(f)) return out;
    Json j;
    try { j = Json::parse(readFile(f)); } catch (const std::exception& e) { throw std::runtime_error(std::string("audio/providers.json: ") + e.what()); }
    for (const auto& p : j["providers"].items()) {
        ProcessProviderDef d;
        d.id = p.getStr("id");
        d.name = p.getStr("name", d.id);
        for (const auto& c : p["command"].items()) d.command.push_back(c.str());
        for (const auto& k : p["kinds"].items()) d.kinds.push_back(k.str());
        d.timeout = int(std::clamp<int64_t>(p.getInt("timeoutSeconds", 120), 5, 1800));
        if (d.id.empty() || d.command.empty() || d.id == "sfx.procedural" || d.id == "music.procedural")
            throw std::runtime_error("audio/providers.json: every provider needs a unique id and a command");
        out.push_back(std::move(d));
    }
    return out;
}

std::string quoteArg(const std::string& a) {
#if defined(_WIN32)
    std::string q = "\"";
    for (char c : a) { if (c == '"') q += "\\\""; else q += c; }
    return q + "\"";
#else
    std::string q = "'";
    for (char c : a) { if (c == '\'') q += "'\\''"; else q += c; }
    return q + "'";
#endif
}

class ProcessSoundProvider final : public gen::SoundProvider {
public:
    ProcessSoundProvider(ProcessProviderDef def, std::string projectDir) : def_(std::move(def)), dir_(std::move(projectDir)) {}
    gen::SoundProviderInfo info() const override {
        gen::SoundProviderInfo i;
        i.id = def_.id;
        i.name = def_.name;
        i.version = "process";
        i.caps.remote = true;
        for (const auto& k : def_.kinds) {
            if (k == "effect") i.caps.effects = true;
            else if (k == "ambient") i.caps.ambient = true;
            else if (k == "music") i.caps.music = true;
        }
        return i;
    }
    gen::SoundResult generate(const gen::SoundRequest& q, gen::SoundProgress* progress) const override {
        gen::SoundResult r;
        r.provider = def_.id;
        const auto caps = info().caps;
        if ((q.kind == gen::SoundKind::Music && !caps.music) || (q.kind == gen::SoundKind::Effect && !caps.effects) ||
            (q.kind == gen::SoundKind::Ambient && !caps.ambient && !caps.effects)) {
            r.error = def_.id + " does not make " + gen::soundKindName(q.kind);
            return r;
        }
        std::mt19937_64 rng(uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()));
        const fs::path tmp = fs::temp_directory_path() / ("aiverse-soundgen-" + std::to_string(rng()));
        std::error_code ec;
        fs::create_directories(tmp / "out", ec);
        Json req = gen::soundRequestToJson(q);
        req.set("kind", Json::string(gen::soundKindName(q.kind)));
        req.set("variations", Json::number(int64_t(std::max(1, q.variations))));
        req.set("outDir", Json::string((tmp / "out").string()));
        writeFile(tmp / "request.json", req.dump(2));
        std::string cmd;
#if !defined(_WIN32)
        cmd = "cd " + quoteArg(dir_) + " && ";
#else
        cmd = "cd /d " + quoteArg(dir_) + " && ";
#endif
        for (const auto& a : def_.command) cmd += quoteArg(a) + " ";
        cmd += quoteArg((tmp / "request.json").string());
        std::FILE* pipe = shellOpen(cmd);
        if (!pipe) { r.error = "cannot start " + def_.id; fs::remove_all(tmp, ec); return r; }
        std::string out;
        char buf[4096];
        const auto start = std::chrono::steady_clock::now();
        while (size_t n = std::fread(buf, 1, sizeof buf, pipe)) {
            out.append(buf, n);
            if (out.size() > (1u << 20)) break;
            if (progress && progress->cancelled()) { shellCancel(pipe, true); r.cancelled = true; break; }
            if (std::chrono::steady_clock::now() - start > std::chrono::seconds(def_.timeout)) { shellCancel(pipe, true); r.error = def_.id + ": timed out"; break; }
        }
        const int status = shellClose(pipe);
        if (r.cancelled || !r.error.empty()) { fs::remove_all(tmp, ec); if (r.cancelled) r.error = "cancelled"; return r; }
        if (status != 0) { r.error = def_.id + " failed (exit " + std::to_string(status) + "): " + out.substr(0, 400); fs::remove_all(tmp, ec); return r; }
        Json res;
        try {
            const size_t brace = out.rfind("\n{");
            res = Json::parse(brace == std::string::npos ? out : out.substr(brace + 1));
        } catch (const std::exception& e) {
            r.error = def_.id + ": the provider must print one JSON line: " + e.what();
            fs::remove_all(tmp, ec);
            return r;
        }
        for (const auto& st : res["stems"].items()) {
            const fs::path f = (tmp / "out" / fs::path(st.getStr("file")).filename());
            if (!fs::is_regular_file(f) || fs::file_size(f) > (64u << 20)) { r.error = def_.id + ": missing output file " + st.getStr("file"); break; }
            auto clip = std::make_shared<audio::Clip>();
            std::string why;
            if (!audio::decodeClipAs(readFile(f), 0, 0, *clip, why) || clip->pcm.empty()) { r.error = def_.id + ": cannot decode " + st.getStr("file") + ": " + why; break; }
            clip->rms = audio::measureRms(*clip);
            r.stems.push_back({st.getStr("name", "take" + std::to_string(r.stems.size() + 1)), float(st["intensity"].toDouble(0)), std::move(clip)});
        }
        fs::remove_all(tmp, ec);
        if (!r.error.empty()) { r.stems.clear(); return r; }
        if (r.stems.empty()) { r.error = def_.id + ": no stems in the reply"; return r; }
        r.bpm = float(res["bpm"].toDouble(0));
        r.beatsPerBar = int(res["beatsPerBar"].toDouble(4));
        r.loopSeconds = float(res["loopSeconds"].toDouble(0));
        r.summary = res.getStr("summary", def_.name);
        r.ok = true;
        return r;
    }
private:
    ProcessProviderDef def_;
    std::string dir_;
};

// The registry for one call: built-ins plus the project's process providers.
std::unique_ptr<gen::SoundProviderRegistry> registryFor(const Workspace& ws) {
    auto reg = std::make_unique<gen::SoundProviderRegistry>();
    gen::registerBuiltinSoundProviders(reg.get());
    for (auto& d : processProviders(ws)) reg->add(std::make_shared<ProcessSoundProvider>(d, ws.project.dir));
    for (const auto& i : gen::SoundProviderRegistry::global().list())   // plugins that registered globally
        if (!reg->find(i.id)) reg->add(gen::SoundProviderRegistry::global().find(i.id));
    return reg;
}

gen::SoundKind kindOf(const Json& p, gen::SoundKind def) {
    gen::SoundKind k = def;
    if (p.has("kind") && !gen::soundKindFromName(p.getStr("kind"), k)) throw std::runtime_error("kind must be effect, ambient or music");
    return k;
}

gen::SoundRequest requestOf(const Json& p, gen::SoundKind kind) {
    Json spec = Json::object();
    for (const char* k : {"text", "seed", "variations", "duration", "bpm", "bars", "beatsPerBar", "key", "scale", "sampleRate"})
        if (p.has(k)) spec.set(k, p[k]);
    gen::SoundRequest q;
    std::string provider, err;
    if (!gen::soundRequestFromJson(spec, kind, q, provider, err)) throw std::runtime_error(err);
    return q;
}

Json stemInfo(const gen::SoundStem& s, bool audioData) {
    Json o = Json::object();
    o.set("name", Json::string(s.name));
    o.set("intensity", Json::number(double(s.intensity), 3));
    o.set("seconds", Json::number(double(s.clip->seconds()), 3));
    o.set("channels", Json::number(int64_t(s.clip->channels)));
    o.set("sampleRate", Json::number(int64_t(s.clip->sampleRate)));
    int peak = 0;
    for (auto v : s.clip->pcm) peak = std::max(peak, std::abs(int(v)));
    o.set("peak", Json::number(double(peak) / 32768.0, 4));
    o.set("rms", Json::number(double(s.clip->rms), 4));
    if (audioData) o.set("wav_base64", Json::string(base64Encode(gen::encodeWav(s.clip->pcm, s.clip->channels, s.clip->sampleRate))));
    return o;
}

Json words(const std::vector<std::string>& w) {
    Json a = Json::array();
    for (const auto& x : w) a.push(Json::string(x));
    return a;
}

gen::SoundResult run(const Workspace& ws, const gen::SoundRequest& q, const std::string& provider) {
    auto reg = registryFor(ws);
    gen::SoundResult r = gen::generateSound(q, provider, nullptr, reg.get());
    if (!r.ok) throw std::runtime_error(r.error.empty() ? "generation failed" : r.error);
    return r;
}

Json readBank(const Workspace& ws, std::string& before, bool& existed) {
    const fs::path f = fs::path(ws.project.dir) / "audio.json";
    existed = fs::is_regular_file(f);
    if (!existed) { before.clear(); return Json::object(); }
    before = readFile(f);
    try {
        Json j = Json::parse(before);
        if (!j.isObject()) throw std::runtime_error("audio.json must be an object");
        return j;
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("audio.json is not valid JSON, fix it first: ") + e.what());
    }
}

void saveBank(Workspace& ws, const Json& bank, const std::string& what) {
    // the engine must accept the result: load it into a silent engine before saving
    audio::AudioEngine probe;
    audio::AudioConfig cfg;
    cfg.openDevice = false;
    probe.init(cfg);
    const fs::path dir = ws.project.dir;
    std::string err;
    if (!probe.loadBank(bank, [&](const std::string& rel, std::string& out) {
            const fs::path p = (dir / rel).lexically_normal();
            if (!fs::is_regular_file(p)) return false;
            out = readFile(p);
            return true;
        }, &err))
        throw std::runtime_error("not saved, the engine refuses the bank: " + err);
    writeFile(dir / "audio.json", bank.dump(2) + "\n");
    ws.note({Change::Project, 0, 0, -1, -1, -1, what});
}

std::string bakeStem(const Workspace& ws, const std::string& folder, const std::string& file, const gen::SoundStem& st) {
    const std::string rel = folder + "/" + file;
    writeFile(fs::path(ws.project.dir) / rel, gen::encodeWav(st.clip->pcm, st.clip->channels, st.clip->sampleRate));
    return rel;
}

const char* kGenProps =
    R"("text":{"type":"string","description":"what it should sound like, any of the supported languages - English, Russian"},)"
    R"("seed":{"type":"integer","minimum":0},"duration":{"type":"number","minimum":0,"maximum":150},)"
    R"("provider":{"type":"string","description":"provider id from audio_generate_providers; default: built-in procedural"},)";

} // namespace

void registerSoundGenOps(Workspace& ws) {
    Workspace* w = &ws;
    auto add = [&ws](const char* name, const char* desc, const std::string& schema, Workspace::OpFn fn) {
        ws.registerOp({name, desc, Json::parse(schema), std::move(fn), false});
    };
    add("audio_generate_providers",
        "Sound generation providers: the built-in deterministic ones (sfx.procedural: effects and ambience from words; "
        "music.procedural: adaptive music from words) and the open game's process providers (audio/providers.json, e.g. a "
        "learned text-to-audio model). Lists ids, capabilities, whether a provider may run inside a game build (runtime) "
        "or is baked into files by the editor, the effect archetypes, music moods and styles the built-ins understand.",
        R"({"properties":{},"additionalProperties":false})", [w](const Json&) {
            auto reg = registryFor(*w);
            Json list = Json::array();
            for (const auto& i : reg->list()) {
                Json o = Json::object();
                o.set("id", Json::string(i.id));
                o.set("name", Json::string(i.name));
                Json kinds = Json::array();
                if (i.caps.effects) kinds.push(Json::string("effect"));
                if (i.caps.ambient) kinds.push(Json::string("ambient"));
                if (i.caps.music) kinds.push(Json::string("music"));
                o.set("kinds", kinds);
                o.set("deterministic", Json::fromBool(i.caps.deterministic));
                o.set("runtime", Json::fromBool(i.caps.runtime));
                o.set("remote", Json::fromBool(i.caps.remote));
                list.push(std::move(o));
            }
            Json r = Json::object();
            r.set("providers", list);
            r.set("archetypes", words(gen::effectArchetypes()));
            r.set("moods", words(gen::musicMoods()));
            r.set("styles", words(gen::musicStyles()));
            r.set("summary", Json::string(std::to_string(list.size()) + " provider(s)"));
            return r;
        });
    add("audio_generate_preview",
        "Render a sound or a piece of music from a description without saving anything. Returns the provider's summary, the "
        "words it understood and ignored, per stem (effect: one per variation; music: pad, bass, melody, drums with the adaptive "
        "intensity at which each fades in) length / peak / loudness and, with includeAudio, a WAV as base64 for listening "
        "(effects include it by default). For built-in effects also returns the editable synth layers (audio.json 'synth').",
        std::string(R"({"properties":{)") + kGenProps +
            R"("kind":{"enum":["effect","ambient","music"]},"variations":{"type":"integer","minimum":1,"maximum":8},
            "bpm":{"type":"number"},"bars":{"type":"integer","minimum":1,"maximum":64},"beatsPerBar":{"type":"integer"},"key":{"type":"string"},
            "scale":{"type":"string"},"includeAudio":{"type":"boolean"}},"required":["text"],"additionalProperties":false})",
        [w](const Json& p) {
            const gen::SoundKind kind = kindOf(p, gen::SoundKind::Effect);
            const gen::SoundRequest q = requestOf(p, kind);
            const gen::SoundResult res = run(*w, q, p.getStr("provider"));
            const bool audioData = p.has("includeAudio") ? p.getBool("includeAudio") : kind != gen::SoundKind::Music;
            size_t bytes = 0;
            Json stems = Json::array();
            for (const auto& s : res.stems) {
                bytes += s.clip->pcm.size() * 2;
                stems.push(stemInfo(s, audioData && bytes <= kMaxPreviewBytes));
            }
            Json r = Json::object();
            r.set("provider", Json::string(res.provider));
            r.set("summary", Json::string(res.summary));
            r.set("matched", words(res.matched));
            r.set("ignored", words(res.ignored));
            r.set("stems", stems);
            if (res.bpm > 0) { r.set("bpm", Json::number(double(res.bpm), 2)); r.set("beatsPerBar", Json::number(int64_t(res.beatsPerBar))); }
            if (res.loopSeconds > 0) r.set("loopSeconds", Json::number(double(res.loopSeconds), 3));
            if (res.provider == "sfx.procedural") r.set("synth", gen::synthToJson(gen::describeEffect(q.text, q.seed, 0, q.duration).layers));
            r.set("generate", gen::soundRequestToJson(q, p.getStr("provider")));
            if (audioData && bytes > kMaxPreviewBytes) r.set("note", Json::string("audio omitted for stems past 12 MB; bake to listen"));
            return r;
        });
    add("audio_generate_sound",
        "Add or replace a sound of the open game's audio.json from a description. mode 'describe' (default for the built-in "
        "provider) stores {\"generate\": ...}: tiny, deterministic, rendered when the bank loads and editable on pause in MARKUP "
        "(sound-gen:NAME). mode 'bake' writes WAV files to sounds/gen/NAME_N.wav and stores \"files\" (always used for model "
        "providers, whose output never runs in a game build). mode 'synth' stores the built-in recipe as editable synth layers. "
        "Other keys of an existing entry (volume, pitch, groups, distances) are kept; bus / volume / loop / spatial may be set. "
        "The engine checks the bank before it is saved.",
        std::string(R"({"properties":{"name":{"type":"string"},)") + kGenProps +
            R"("kind":{"enum":["effect","ambient"]},"variations":{"type":"integer","minimum":1,"maximum":8},
            "mode":{"enum":["describe","bake","synth"]},"bus":{"enum":["sfx","ui","voice","ambient"]},"volume":{"type":"number"},
            "loop":{"type":"boolean"},"spatial":{"type":"boolean"}},"required":["name","text"],"additionalProperties":false})",
        [w](const Json& p) {
            needProject(*w);
            const std::string name = p.getStr("name");
            if (!safeName(name)) throw std::runtime_error("name: letters, digits, _ - . (<= 64)");
            const std::string provider = p.getStr("provider");
            const gen::SoundKind kind = kindOf(p, p.getStr("bus") == "ambient" || p.getBool("loop") ? gen::SoundKind::Ambient : gen::SoundKind::Effect);
            const gen::SoundRequest q = requestOf(p, kind);
            const bool builtin = provider.empty() || provider == "sfx.procedural";
            const std::string mode = p.getStr("mode", builtin ? "describe" : "bake");
            if (!builtin && mode != "bake") throw std::runtime_error("model providers are baked into files: use mode 'bake'");
            const gen::SoundResult res = run(*w, q, provider);   // also validates the description for 'describe'
            std::string before;
            bool existed = false;
            Json bank = readBank(*w, before, existed);
            Json& sounds = bank.member("sounds");
            Json entry = sounds.has(name) && sounds[name].isObject() ? sounds[name] : Json::object();
            for (const char* k : {"file", "files", "synth", "generate"}) entry.erase(k);
            Json files = Json::array();
            if (mode == "describe") {
                entry.set("generate", gen::soundRequestToJson(q));
            } else if (mode == "synth") {
                entry.set("synth", gen::synthToJson(gen::describeEffect(q.text, q.seed, 0, q.duration).layers));
            } else {
                for (size_t i = 0; i < res.stems.size(); ++i)
                    files.push(Json::string(bakeStem(*w, "sounds/gen", name + "_" + std::to_string(i + 1) + ".wav", res.stems[i])));
                entry.set("files", files);
            }
            if (p.has("bus")) entry.set("bus", Json::string(p.getStr("bus")));
            if (p.has("volume")) entry.set("volume", p["volume"]);
            if (p.has("loop")) entry.set("loop", Json::fromBool(p.getBool("loop")));
            if (p.has("spatial")) entry.set("spatial", Json::fromBool(p.getBool("spatial")));
            const bool replaced = sounds.has(name);
            sounds.set(name, entry);
            saveBank(*w, bank, std::string(replaced ? "Звук заменён: " : "Звук создан: ") + name);
            Json r = Json::object();
            r.set("ok", Json::fromBool(true));
            r.set("name", Json::string(name));
            r.set("mode", Json::string(mode));
            r.set("entry", entry);
            r.set("files", files);
            r.set("provider", Json::string(res.provider));
            r.set("matched", words(res.matched));
            r.set("ignored", words(res.ignored));
            r.set("summary", Json::string("audio.json: sound '" + name + "' " + (replaced ? "replaced" : "added") + " (" + mode + "): " + res.summary));
            return r;
        });
    add("audio_generate_music",
        "Add or replace music of the open game's audio.json from a description (mood, style, tempo, bars, key, mode). mode "
        "'describe' (default for the built-in provider) stores {\"generate\": ...}: adaptive stems (pad, bass, melody, drums) "
        "rendered at load with their bpm grid, seamless loop and intensity layers (setMusicIntensity), editable on pause in "
        "MARKUP (music-gen:NAME). mode 'bake' writes the stems to music/gen/NAME_STEM.wav and stores them as \"layers\" with "
        "bpm and loop points (always for model providers). Volume / transition of an existing entry are kept.",
        std::string(R"({"properties":{"name":{"type":"string"},)") + kGenProps +
            R"("bpm":{"type":"number","minimum":40,"maximum":240},"bars":{"type":"integer","minimum":1,"maximum":64},
            "beatsPerBar":{"type":"integer","minimum":2,"maximum":7},"key":{"type":"string"},"scale":{"type":"string"},
            "mode":{"enum":["describe","bake"]},"volume":{"type":"number"}},"required":["name","text"],"additionalProperties":false})",
        [w](const Json& p) {
            needProject(*w);
            const std::string name = p.getStr("name");
            if (!safeName(name)) throw std::runtime_error("name: letters, digits, _ - . (<= 64)");
            const std::string provider = p.getStr("provider");
            const gen::SoundRequest q = requestOf(p, gen::SoundKind::Music);
            const bool builtin = provider.empty() || provider == "music.procedural";
            const std::string mode = p.getStr("mode", builtin ? "describe" : "bake");
            if (!builtin && mode != "bake") throw std::runtime_error("model providers are baked into files: use mode 'bake'");
            const gen::SoundResult res = run(*w, q, provider);
            std::string before;
            bool existed = false;
            Json bank = readBank(*w, before, existed);
            Json& music = bank.member("music");
            Json entry = music.has(name) && music[name].isObject() ? music[name] : Json::object();
            for (const char* k : {"files", "layers", "generate", "loopStart", "loopEnd", "bpm", "beatsPerBar"}) entry.erase(k);
            Json layers = Json::array();
            if (mode == "describe") {
                entry.set("generate", gen::soundRequestToJson(q));
            } else {
                for (const auto& st : res.stems) {
                    Json l = Json::object();
                    l.set("file", Json::string(bakeStem(*w, "music/gen", name + "_" + st.name + ".wav", st)));
                    l.set("intensity", Json::number(double(st.intensity), 3));
                    layers.push(std::move(l));
                }
                if (res.stems.size() == 1) {
                    Json one = Json::array();
                    one.push(layers[0]["file"]);
                    entry.set("files", std::move(one));
                } else {
                    entry.set("layers", layers);
                }
                if (res.bpm > 0) { entry.set("bpm", Json::number(double(res.bpm), 2)); entry.set("beatsPerBar", Json::number(int64_t(res.beatsPerBar))); }
                if (res.loopSeconds > 0) { entry.set("loopStart", Json::number(int64_t(0))); entry.set("loopEnd", Json::number(double(res.loopSeconds), 4)); }
            }
            if (p.has("volume")) entry.set("volume", p["volume"]);
            const bool replaced = music.has(name);
            music.set(name, entry);
            saveBank(*w, bank, std::string(replaced ? "Музыка заменена: " : "Музыка создана: ") + name);
            Json r = Json::object();
            r.set("ok", Json::fromBool(true));
            r.set("name", Json::string(name));
            r.set("mode", Json::string(mode));
            r.set("entry", entry);
            r.set("provider", Json::string(res.provider));
            r.set("matched", words(res.matched));
            r.set("ignored", words(res.ignored));
            r.set("summary", Json::string("audio.json: music '" + name + "' " + (replaced ? "replaced" : "added") + " (" + mode + "): " + res.summary));
            return r;
        });
    add("audio_generate_livepatch",
        "The LivePatch payload that changes a sound or music of the running game on pause (MARKUP), rendered on the device by "
        "the built-in providers: target sound-gen:NAME (a description or synth layers; preview plays it once) or music-gen:NAME. "
        "Returns {kind: \"Sound\", target, payload_base64} for livepatch_propose and the audio.json value to carry over after Accept "
        "(audio_generate_sound / audio_generate_music with mode 'describe', or game_file_write).",
        R"({"properties":{"target":{"enum":["sound","music"]},"name":{"type":"string"},"text":{"type":"string"},"synth":{},
            "seed":{"type":"integer","minimum":0},"variations":{"type":"integer","minimum":1,"maximum":8},"duration":{"type":"number"},
            "bpm":{"type":"number"},"bars":{"type":"integer"},"key":{"type":"string"},"scale":{"type":"string"},"preview":{"type":"boolean"}},
            "required":["target","name"],"additionalProperties":false})",
        [](const Json& p) {
            const bool music = p.getStr("target") == "music";
            const std::string name = p.getStr("name");
            if (!safeName(name)) throw std::runtime_error("name: letters, digits, _ - . (<= 64)");
            Json header = Json::object();
            if (p.has("synth")) {
                if (music) throw std::runtime_error("synth layers are for sounds");
                std::vector<audio::SynthLayer> layers;
                std::string err;
                if (!audio::parseSynth(p["synth"], layers, err)) throw std::runtime_error(err);
                header.set("synth", p["synth"]);
            } else {
                const gen::SoundRequest q = requestOf(p, music ? gen::SoundKind::Music : gen::SoundKind::Effect);
                header.set("generate", gen::soundRequestToJson(q));
            }
            if (!music && p.getBool("preview")) header.set("preview", Json::fromBool(true));
            const std::string h = header.dump(-1);
            if (h.size() > 4096) throw std::runtime_error("payload header larger than 4096 bytes");
            std::string raw = "LPSGEN1\n";
            for (int i = 0; i < 4; ++i) raw += char((h.size() >> (8 * i)) & 0xFF);
            raw += h;
            Json r = Json::object();
            r.set("kind", Json::string("Sound"));
            r.set("target", Json::string((music ? "music-gen:" : "sound-gen:") + name));
            r.set("payload_base64", Json::string(base64Encode(raw)));
            r.set("carry_over", header.has("synth") ? header["synth"] : header["generate"]);
            r.set("summary", Json::string("LivePatch " + std::string(music ? "music-gen:" : "sound-gen:") + name + " (" + std::to_string(raw.size()) + " bytes)"));
            return r;
        });
}

} // namespace aiverse::editor
