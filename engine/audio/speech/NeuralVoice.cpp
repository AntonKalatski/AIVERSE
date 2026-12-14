#include "NeuralVoice.h"

#include "engine/data/Json.h"
#include "engine/neural/NeuralSession.h"
#include "engine/neural/OnnxReader.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace aiverse::audio::speech {

bool parsePiperConfig(const std::string& json, PiperConfig& out, std::string& error) {
    Json j;
    try {
        j = Json::parse(json);
    } catch (const std::exception& e) {
        error = std::string("voice config: ") + e.what();
        return false;
    }
    if (!j.isObject()) { error = "voice config: must be an object"; return false; }
    const Json& map = j["phoneme_id_map"];
    if (!map.isObject() || map.size() == 0) { error = "voice config: no phoneme_id_map (not a Piper voice?)"; return false; }
    out = PiperConfig{};
    for (auto& [sym, ids] : map.members()) {
        std::vector<int64_t> v;
        if (ids.isArray()) for (const Json& x : ids.items()) v.push_back(x.integer(0));
        else if (ids.isNumber()) v.push_back(ids.integer(0));
        if (!v.empty()) out.ids[sym] = std::move(v);
    }
    for (const char* need : {"_", "^", "$"})
        if (!out.ids.count(need)) { error = std::string("voice config: phoneme_id_map lacks '") + need + "'"; return false; }
    out.sampleRate = int(j["audio"].getInt("sample_rate", 22050));
    out.hop = int(j.getInt("hop_length", 256));
    out.speakers = int(std::max<int64_t>(1, j.getInt("num_speakers", 1)));
    const Json& inf = j["inference"];
    out.noiseScale = float(inf["noise_scale"].toDouble(out.noiseScale));
    out.lengthScale = float(inf["length_scale"].toDouble(out.lengthScale));
    out.noiseW = float(inf["noise_w"].toDouble(out.noiseW));
    out.espeakVoice = j["espeak"].getStr("voice");
    if (out.sampleRate <= 0 || out.hop <= 0) { error = "voice config: bad sample_rate / hop_length"; return false; }
    return true;
}

std::vector<int64_t> piperIds(std::span<const IpaToken> tokens, const PiperConfig& cfg, std::vector<int>* owner,
                              std::vector<std::string>* missing) {
    std::vector<int64_t> ids;
    if (owner) owner->clear();
    auto add = [&](const std::string& sym, int who) {
        auto it = cfg.ids.find(sym);
        if (it == cfg.ids.end()) return false;
        for (int64_t id : it->second) { ids.push_back(id); if (owner) owner->push_back(who); }
        return true;
    };
    add("^", -1);
    add("_", -1);
    for (size_t i = 0; i < tokens.size(); ++i) {
        if (!add(tokens[i].symbol, int(i))) {
            if (missing && std::find(missing->begin(), missing->end(), tokens[i].symbol) == missing->end()) missing->push_back(tokens[i].symbol);
            continue;
        }
        add("_", int(i));
    }
    add("$", -1);
    return ids;
}

void retimePlan(Utterance& u, std::span<const IpaToken> tokens, std::span<const double> begin, std::span<const double> end,
                double totalSamples, int sampleRate) {
    const double rate = double(std::max(1, sampleRate));
    const size_t n = u.phones.size();
    std::vector<double> b(n, -1), e(n, -1);
    for (size_t t = 0; t < tokens.size() && t < begin.size() && t < end.size(); ++t) {
        const int p = tokens[t].phone;
        if (p < 0 || size_t(p) >= n || begin[t] < 0) continue;
        b[size_t(p)] = b[size_t(p)] < 0 ? begin[t] : std::min(b[size_t(p)], begin[t]);
        e[size_t(p)] = std::max(e[size_t(p)], end[t]);
    }
    // Voiced phones without symbols (none in the map) sit at the end of the phone before them.
    double cursor = 0;
    for (size_t i = 0; i < n; ++i) {
        if (u.phones[i].ph == Ph::Sil) continue;
        if (b[i] < 0) { b[i] = e[i] = cursor; continue; }
        b[i] = std::max(b[i], cursor);
        e[i] = std::max(e[i], b[i]);
        cursor = e[i];
    }
    // Pauses fill the gaps; a gap between two words without a pause stays with the earlier phone.
    for (size_t i = 0; i < n; ++i) {
        double prevEnd = 0, nextBegin = totalSamples;
        for (size_t k = i; k-- > 0;) if (u.phones[k].ph != Ph::Sil) { prevEnd = e[k]; break; }
        for (size_t k = i + 1; k < n; ++k) if (u.phones[k].ph != Ph::Sil) { nextBegin = b[k]; break; }
        if (u.phones[i].ph == Ph::Sil) {
            b[i] = prevEnd;
            e[i] = std::max(prevEnd, nextBegin);
        } else if (i + 1 < n && u.phones[i + 1].ph != Ph::Sil && nextBegin > e[i]) {
            e[i] = nextBegin;
        }
    }
    // Several pauses in a row share their gap.
    for (size_t i = 0; i < n;) {
        if (u.phones[i].ph != Ph::Sil) { ++i; continue; }
        size_t j = i;
        while (j < n && u.phones[j].ph == Ph::Sil) ++j;
        const double s = b[i], len = e[i] - b[i];
        for (size_t k = i; k < j; ++k) { b[k] = s + len * double(k - i) / double(j - i); e[k] = s + len * double(k - i + 1) / double(j - i); }
        i = j;
    }
    for (size_t i = 0; i < n; ++i) {
        u.phones[i].start = float(b[i] / rate);
        u.phones[i].duration = float(std::max(0.0, e[i] - b[i]) / rate);
    }
    for (size_t w = 0; w < u.words.size(); ++w) {
        double ws = -1, we = -1;
        for (size_t i = 0; i < n; ++i)
            if (u.phones[i].word == int(w)) { if (ws < 0) ws = b[i]; we = std::max(we, e[i]); }
        if (ws >= 0) { u.words[w].start = float(ws / rate); u.words[w].end = float(we / rate); }
    }
    u.seconds = float(totalSamples / rate);
}

NeuralVoice::NeuralVoice() = default;
NeuralVoice::~NeuralVoice() = default;

uint32_t NeuralVoice::plansMade() const { return session_ ? session_->plansMade() : 0; }

bool NeuralVoice::load(std::span<const uint8_t> onnx, const std::string& configJson, std::string& error, const NeuralVoiceOptions& o) {
    session_.reset();
    durations_.clear();
    opt_ = o;
    opt_.maxIds = std::max(16, opt_.maxIds);
    if (!parsePiperConfig(configJson, cfg_, error)) return false;
    neural::NeuralModel m;
    if (!neural::loadOnnx(onnx, m, error)) return false;
    if (!m.input("input") || !m.input("input_lengths") || !m.input("scales")) {
        error = "voice model: inputs input / input_lengths / scales expected (Piper VITS export)";
        return false;
    }
    bool hasOutput = false;
    for (const auto& out : m.outputs) hasOutput |= out.name == "output";
    if (!hasOutput) { error = "voice model: no output 'output'"; return false; }
    hasSid_ = m.input("sid") != nullptr;
    // Per-id durations: the only Ceil of a Piper graph (piper_tts.patch_voice_with_alignment looks for the same).
    std::string ceil;
    int ceils = 0;
    for (const auto& node : m.nodes)
        if (node.opType == "Ceil" && !node.outputs.empty()) { ceil = node.outputs[0]; ++ceils; }
    if (ceils == 1) {
        bool already = false;
        for (const auto& out : m.outputs) already |= out.name == ceil;
        if (!already) {
            neural::ValueInfo vi;
            vi.name = ceil;
            vi.type = neural::DType::Float;
            vi.shape = {1, 1, -1};
            m.outputs.push_back(vi);
        }
        durations_ = ceil;
    }
    neural::SessionOptions so;
    so.workers = opt_.workers;
    so.seed = opt_.seed;
    so.maxPlans = std::max(1u, opt_.maxPlans);
    so.inputShapes = {{"input", {1, opt_.maxIds}}, {"input_lengths", {1}}, {"scales", {3}}};
    if (hasSid_) so.inputShapes.push_back({"sid", {1}});
    auto s = std::make_unique<neural::NeuralSession>();
    if (!s->create(m, so, error)) { error = "voice model: " + error; durations_.clear(); return false; }
    session_ = std::move(s);
    return true;
}

bool NeuralVoice::runIds(const std::vector<int64_t>& ids, float lengthScale, int speaker, std::vector<float>& pcm,
                         std::vector<float>& widths, std::string& error) {
    auto in = session_->input("input");
    std::fill(in.begin(), in.end(), 0.f);
    for (size_t i = 0; i < ids.size() && i < in.size(); ++i) in[i] = float(ids[i]);
    session_->input("input_lengths")[0] = float(std::min(ids.size(), in.size()));
    auto sc = session_->input("scales");
    sc[0] = cfg_.noiseScale;
    sc[1] = lengthScale;
    sc[2] = cfg_.noiseW;
    if (hasSid_) session_->input("sid")[0] = float(std::clamp(speaker, 0, cfg_.speakers - 1));
    if (!session_->run()) { error = "voice model: " + session_->lastError(); return false; }
    auto y = session_->output("output");
    pcm.assign(y.begin(), y.end());
    widths.clear();
    if (!durations_.empty()) {
        auto w = session_->output(durations_);
        widths.assign(w.begin(), w.begin() + std::min(w.size(), ids.size()));
    }
    return true;
}

bool NeuralVoice::speak(std::string_view text, const Voice& v, const SpeakOptions& o, int speaker, SpeechAudio& out, std::string& error) {
    const auto t0 = std::chrono::steady_clock::now();
    out = SpeechAudio{};
    missing_.clear();
    if (!session_) { error = "voice not loaded"; return false; }
    Utterance u = plan(text, v, o);
    const std::vector<IpaToken> tokens = ipaTokens(u, text);
    out.sampleRate = cfg_.sampleRate;
    std::vector<double> tb(tokens.size(), -1), te(tokens.size(), -1);
    const float lengthScale = cfg_.lengthScale / std::clamp(v.rate, 0.25f, 4.f);
    // Pieces that fit the id capacity: cut after a sentence end, else after a comma, else at a space.
    const size_t cap = size_t(opt_.maxIds);
    size_t first = 0;
    while (first < tokens.size()) {
        while (first < tokens.size() && tokens[first].symbol == " ") ++first;
        if (first >= tokens.size()) break;
        size_t last = first, used = 3, cutSentence = 0, cutComma = 0, cutSpace = 0;
        while (last < tokens.size()) {
            const bool known = cfg_.ids.count(tokens[last].symbol) != 0;
            if (known && used + 2 > cap) break;
            used += known ? 2 : 0;
            const std::string& sym = tokens[last].symbol;
            ++last;
            if (sym == "." || sym == "!" || sym == "?") cutSentence = last;
            else if (sym == "," || sym == ";" || sym == ":") cutComma = last;
            else if (sym == " ") cutSpace = last;
        }
        if (last < tokens.size()) last = cutSentence > first ? cutSentence : cutComma > first ? cutComma : cutSpace > first ? cutSpace : last;
        const std::span<const IpaToken> piece(tokens.data() + first, last - first);
        std::vector<int> owner;
        const auto ids = piperIds(piece, cfg_, &owner, &missing_);
        std::vector<float> pcm, widths;
        if (!runIds(ids, lengthScale, speaker, pcm, widths, error)) return false;
        const double base = double(out.pcm.size());
        double frames = 0;
        for (float w : widths) frames += std::max(0.f, w);
        const double perFrame = frames > 0 ? double(pcm.size()) / frames : 0.0;
        double at = base;
        for (size_t i = 0; i < widths.size() && i < owner.size(); ++i) {
            const double len = double(std::max(0.f, widths[i])) * perFrame;
            if (owner[size_t(i)] >= 0) {
                const size_t t = first + size_t(owner[i]);
                if (tb[t] < 0) tb[t] = at;
                te[t] = at + len;
            }
            at += len;
        }
        if (widths.empty()) {   // no durations: spread the piece's tokens evenly (lips approximate)
            for (size_t t = first; t < last; ++t) {
                tb[t] = base + double(pcm.size()) * double(t - first) / double(last - first);
                te[t] = base + double(pcm.size()) * double(t - first + 1) / double(last - first);
            }
        }
        out.pcm.insert(out.pcm.end(), pcm.begin(), pcm.end());
        first = last;
    }
    float peak = 0;
    for (float x : out.pcm) peak = std::max(peak, std::fabs(x));
    if (peak > 1e-8f) {
        const float g = std::clamp(v.volume, 0.f, 1.f) / peak;
        for (float& x : out.pcm) x *= g;
    }
    retimePlan(u, tokens, tb, te, double(out.pcm.size()), out.sampleRate);
    out.utterance = std::move(u);
    out.visemes = visemeKeys(out.utterance);
    lastSeconds_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return true;
}

} // namespace aiverse::audio::speech
