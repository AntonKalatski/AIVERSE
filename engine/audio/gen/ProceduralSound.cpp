#include "ProceduralSound.h"
#include <algorithm>
#include <cmath>
#include "../../data/Json.h"

namespace aiverse::audio::gen {

const char* soundKindName(SoundKind k) {
    switch (k) {
    case SoundKind::Effect: return "effect";
    case SoundKind::Ambient: return "ambient";
    case SoundKind::Music: return "music";
    }
    return "effect";
}

bool soundKindFromName(std::string_view n, SoundKind& out) {
    if (n == "effect" || n == "sfx") { out = SoundKind::Effect; return true; }
    if (n == "ambient") { out = SoundKind::Ambient; return true; }
    if (n == "music") { out = SoundKind::Music; return true; }
    return false;
}

namespace {

uint32_t fnv(const std::string& t) {
    uint32_t h = 2166136261u;
    for (unsigned char c : t) { h ^= c; h *= 16777619u; }
    return h;
}
float num(const Json& j, float def) { return j.isNumber() ? float(j.fx().toDouble()) : def; }

} // namespace

SoundProviderInfo ProceduralEffectProvider::info() const {
    SoundProviderInfo i;
    i.id = "sfx.procedural";
    i.name = "Procedural effects (built-in)";
    i.version = "1";
    i.caps.effects = i.caps.ambient = true;
    i.caps.deterministic = i.caps.runtime = true;
    return i;
}

SoundResult ProceduralEffectProvider::generate(const SoundRequest& req, SoundProgress* progress) const {
    SoundResult r;
    r.provider = info().id;
    if (req.kind == SoundKind::Music) { r.error = "sfx.procedural makes effects and ambience; use music.procedural for music"; return r; }
    const int rate = req.sampleRate > 0 ? std::clamp(req.sampleRate, 8000, 96000) : kEffectSampleRate;
    const int takes = std::clamp(req.variations, 1, kMaxVariations);
    for (int v = 0; v < takes; ++v) {
        if (progress && progress->cancelled()) { r.cancelled = true; r.error = "cancelled"; return r; }
        EffectRecipe recipe = describeEffect(req.text, req.seed, v, req.duration);
        if (req.kind == SoundKind::Ambient && !recipe.loop && req.duration <= 0) {
            // ambience asked for a one-shot word: stretch it into a bed of a few seconds
            recipe = describeEffect(req.text, req.seed, v, 3.0f);
        }
        auto clip = std::make_shared<Clip>();
        clip->channels = 1;
        clip->sampleRate = rate;
        clip->pcm = renderSynth(recipe.layers, rate, req.seed * 0x9E3779B9u + uint32_t(v) + 1u);
        clip->rms = measureRms(*clip);
        if (v == 0) {
            r.matched = recipe.matched;
            r.ignored = recipe.ignored;
            r.summary = recipe.archetype + (recipe.loop ? " (loop)" : "") + ", " + std::to_string(recipe.layers.size()) + " layers";
        }
        r.stems.push_back({"take" + std::to_string(v + 1), 0.0f, std::move(clip)});
        if (progress) progress->set(float(v + 1) / float(takes));
    }
    r.ok = true;
    return r;
}

SoundProviderInfo ProceduralMusicProvider::info() const {
    SoundProviderInfo i;
    i.id = "music.procedural";
    i.name = "Procedural music (built-in)";
    i.version = "1";
    i.caps.music = true;
    i.caps.deterministic = i.caps.runtime = true;
    return i;
}

SoundResult ProceduralMusicProvider::generate(const SoundRequest& req, SoundProgress* progress) const {
    SoundResult r;
    r.provider = info().id;
    if (req.kind != SoundKind::Music) { r.error = "music.procedural makes music; use sfx.procedural for effects"; return r; }
    const int rate = req.sampleRate > 0 ? std::clamp(req.sampleRate, 8000, 48000) : kMusicSampleRate;
    const MusicPlan plan = planMusic(req);
    MusicScore score = composeMusic(plan, req.seed, rate);
    if (!score.loopFrames || score.stems.empty()) { r.error = "empty composition"; return r; }
    // render every stem, then one common gain so the full mix peaks at -1 dBFS and the stem balance is kept
    std::vector<std::vector<float>> mixed;
    for (size_t i = 0; i < score.stems.size(); ++i) {
        if (progress && progress->cancelled()) { r.cancelled = true; r.error = "cancelled"; return r; }
        std::string why;
        if (!validateScore(score.stems[i].score, why)) { r.error = score.stems[i].name + ": " + why; return r; }
        std::vector<float> raw = render_ ? render_(score.stems[i].score) : renderScore(score.stems[i].score);
        if (raw.size() != size_t(score.stems[i].score.frames) * 2) { r.error = score.stems[i].name + ": renderer returned a wrong length"; return r; }
        mixed.push_back(foldLoop(raw, score.loopFrames));
        if (progress) progress->set(float(i + 1) / float(score.stems.size() + 1));
    }
    float peak = 0;
    for (size_t f = 0; f < size_t(score.loopFrames) * 2; ++f) {
        float s = 0;
        for (auto& m : mixed) s += m[f];
        peak = std::max(peak, std::fabs(s));
    }
    const float gain = peak > 1e-6f ? 0.89f / peak : 1.0f;
    for (size_t i = 0; i < score.stems.size(); ++i) {
        for (auto& v : mixed[i]) v *= gain;
        auto clip = std::make_shared<Clip>();
        clip->channels = 2;
        clip->sampleRate = rate;
        clip->pcm = toPcm16(mixed[i], 0);
        clip->rms = measureRms(*clip);
        r.stems.push_back({score.stems[i].name, score.stems[i].intensity, std::move(clip)});
    }
    r.bpm = plan.bpm;
    r.beatsPerBar = plan.beatsPerBar;
    r.loopSeconds = float(double(score.loopFrames) / double(rate));
    r.matched = plan.matched;
    r.ignored = plan.ignored;
    std::string stems;
    for (const auto& s : r.stems) stems += (stems.empty() ? "" : ", ") + s.name;
    r.summary = plan.summary() + ": " + stems;
    r.ok = true;
    if (progress) progress->set(1);
    return r;
}

void registerBuiltinSoundProviders(SoundProviderRegistry* registry) {
    auto& reg = registry ? *registry : SoundProviderRegistry::global();
    if (!reg.find("sfx.procedural")) reg.add(std::make_shared<ProceduralEffectProvider>());
    if (!reg.find("music.procedural")) reg.add(std::make_shared<ProceduralMusicProvider>());
}

SoundResult generateSound(const SoundRequest& request, const std::string& providerId, SoundProgress* progress, SoundProviderRegistry* registry) {
    auto& reg = registry ? *registry : SoundProviderRegistry::global();
    registerBuiltinSoundProviders(&reg);
    const std::string id = !providerId.empty() ? providerId : request.kind == SoundKind::Music ? "music.procedural" : "sfx.procedural";
    auto p = reg.find(id);
    if (!p) {
        SoundResult r;
        r.error = "unknown sound provider '" + id + "'";
        return r;
    }
    return p->generate(request, progress);
}

bool soundRequestFromJson(const Json& spec, SoundKind kind, SoundRequest& out, std::string& provider, std::string& error) {
    out = SoundRequest{};
    out.kind = kind;
    provider.clear();
    if (spec.isString()) { out.text = spec.str(); return true; }
    if (!spec.isObject()) { error = "\"generate\" must be a description or {\"text\": ...}"; return false; }
    static const char* kKeys[] = {"text", "seed", "variations", "duration", "bpm", "bars", "beatsPerBar", "key", "scale", "sampleRate", "provider", "kind"};
    for (const auto& [k, unused] : spec.members())
        if (std::find_if(std::begin(kKeys), std::end(kKeys), [&](const char* s) { return k == s; }) == std::end(kKeys)) {
            error = "\"generate\": unknown key '" + k + "'";
            return false;
        }
    out.text = spec.getStr("text");
    if (spec.has("kind") && !soundKindFromName(spec.getStr("kind"), out.kind)) { error = "\"generate\": kind must be effect, ambient or music"; return false; }
    out.seed = uint32_t(std::clamp<int64_t>(spec.getInt("seed", 0), 0, 0xFFFFFFFFll));
    out.variations = int(std::clamp<int64_t>(spec.getInt("variations", 1), 1, kMaxVariations));
    out.duration = std::clamp(num(spec["duration"], 0), 0.0f, 150.0f);
    out.bpm = std::clamp(num(spec["bpm"], 0), 0.0f, 240.0f);
    out.bars = int(std::clamp<int64_t>(spec.getInt("bars", 0), 0, 64));
    out.beatsPerBar = int(std::clamp<int64_t>(spec.getInt("beatsPerBar", 0), 0, 7));
    out.key = spec.getStr("key");
    out.scale = spec.getStr("scale");
    out.sampleRate = int(std::clamp<int64_t>(spec.getInt("sampleRate", 0), 0, 96000));
    provider = spec.getStr("provider");
    if (out.text.empty()) { error = "\"generate\": text is empty"; return false; }
    if (out.text.size() > 1024) { error = "\"generate\": text is longer than 1024 bytes"; return false; }
    return true;
}

Json soundRequestToJson(const SoundRequest& r, const std::string& provider) {
    Json o = Json::object();
    o.set("text", Json::string(r.text));
    if (r.kind == SoundKind::Ambient) o.set("kind", Json::string("ambient"));
    if (r.seed) o.set("seed", Json::number(int64_t(r.seed)));
    if (r.variations > 1) o.set("variations", Json::number(int64_t(r.variations)));
    if (r.duration > 0) o.set("duration", Json::number(double(r.duration), 3));
    if (r.bpm > 0) o.set("bpm", Json::number(double(r.bpm), 1));
    if (r.bars > 0) o.set("bars", Json::number(int64_t(r.bars)));
    if (r.beatsPerBar > 0) o.set("beatsPerBar", Json::number(int64_t(r.beatsPerBar)));
    if (!r.key.empty()) o.set("key", Json::string(r.key));
    if (!r.scale.empty()) o.set("scale", Json::string(r.scale));
    if (r.sampleRate > 0) o.set("sampleRate", Json::number(int64_t(r.sampleRate)));
    if (!provider.empty()) o.set("provider", Json::string(provider));
    return o;
}

SoundResult generateForBank(const Json& spec, SoundKind kind, const std::string& name, std::string& error) {
    SoundRequest req;
    std::string provider;
    if (!soundRequestFromJson(spec, kind, req, provider, error)) return {};
    if (!spec.isObject() || !spec.has("seed")) req.seed = fnv(name);
    if (!provider.empty() && provider != "sfx.procedural" && provider != "music.procedural") {
        auto p = SoundProviderRegistry::global().find(provider);
        if (!p || !p->info().caps.runtime) {
            error = "provider '" + provider + "' cannot run in a game build; bake it into files with the editor (audio_generate_sound)";
            return {};
        }
    }
    if (kind == SoundKind::Music && provider == "sfx.procedural") { error = "music needs a music provider"; return {}; }
    if (kind != SoundKind::Music && provider == "music.procedural") { error = "effects need an effect provider"; return {}; }
    SoundResult r = generateSound(req, provider);
    if (!r.ok) error = r.error;
    return r;
}

} // namespace aiverse::audio::gen
