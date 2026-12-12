#include "MusicCompose.h"
#include "SoundDescribe.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <cctype>

namespace aiverse::audio::gen {

namespace {

struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 0x1B873593u) {}
    uint32_t u() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float f() { return float(u() >> 8) / float(1u << 24); }
    int range(int lo, int hi) { return lo + int(u() % uint32_t(hi - lo + 1)); }
};

const std::vector<std::pair<const char*, std::vector<int>>>& scales() {
    static const std::vector<std::pair<const char*, std::vector<int>>> k = {
        {"major", {0, 2, 4, 5, 7, 9, 11}}, {"minor", {0, 2, 3, 5, 7, 8, 10}}, {"dorian", {0, 2, 3, 5, 7, 9, 10}},
        {"phrygian", {0, 1, 3, 5, 7, 8, 10}}, {"lydian", {0, 2, 4, 6, 7, 9, 11}}, {"mixolydian", {0, 2, 4, 5, 7, 9, 10}},
        {"harmonic", {0, 2, 3, 5, 7, 8, 11}},
    };
    return k;
}
const std::vector<int>* scaleByName(const std::string& n) {
    for (const auto& [name, s] : scales()) if (n == name) return &s;
    return nullptr;
}

struct Mood {
    const char* name;
    float bpm;
    const char* scale;
    std::vector<int> progression;
    float melodyDensity;    // chance of a note per eighth
    int drumStyle;          // 0 soft, 1 pop, 2 driving, 3 epic toms, 4 pulse
    int bassStyle;          // 0 whole notes, 1 root-fifth, 2 eighths, 3 octaves
    const char* style;      // default style
    float drumsAt;          // adaptive intensity of the drum stem
};
const std::vector<Mood>& moods() {
    static const std::vector<Mood> k = {
        {"calm", 72, "major", {0, 5, 3, 4}, 0.35f, 0, 0, "soft", 0.75f},
        {"happy", 120, "major", {0, 4, 5, 3}, 0.6f, 1, 3, "soft", 0.55f},
        {"sad", 70, "minor", {0, 5, 2, 6}, 0.35f, 0, 0, "soft", 0.8f},
        {"tense", 104, "harmonic", {0, 0, 5, 4}, 0.4f, 4, 2, "electronic", 0.5f},
        {"epic", 88, "minor", {0, 5, 2, 6}, 0.45f, 3, 1, "orchestral", 0.55f},
        {"battle", 140, "minor", {0, 6, 5, 6}, 0.55f, 2, 2, "electronic", 0.45f},
        {"mysterious", 80, "dorian", {0, 3, 0, 6}, 0.35f, 0, 1, "ambient", 0.75f},
        {"victory", 128, "major", {0, 3, 4, 0}, 0.65f, 1, 3, "orchestral", 0.5f},
        {"menu", 100, "major", {0, 2, 5, 3}, 0.45f, 1, 1, "soft", 0.65f},
        {"explore", 96, "lydian", {0, 1, 0, 1}, 0.45f, 0, 1, "soft", 0.7f},
    };
    return k;
}
const Mood& moodByName(const std::string& n) {
    for (const auto& m : moods()) if (n == m.name) return m;
    return moods().front();
}

const std::vector<std::pair<const char*, const char*>>& moodWords() {
    static const std::vector<std::pair<const char*, const char*>> k = {
        {"calm", "calm"}, {"peace", "calm"}, {"relax", "calm"}, {"chill", "calm"}, {"gentle", "calm"},
        {"спокой", "calm"}, {"умиротвор", "calm"}, {"расслаб", "calm"}, {"тих", "calm"},
        {"happy", "happy"}, {"cheer", "happy"}, {"joy", "happy"}, {"fun", "happy"}, {"bright", "happy"},
        {"весел", "happy"}, {"радост", "happy"}, {"бодр", "happy"}, {"позитив", "happy"},
        {"sad", "sad"}, {"melanchol", "sad"}, {"sorrow", "sad"}, {"grief", "sad"},
        {"грус", "sad"}, {"печал", "sad"}, {"меланхол", "sad"}, {"тоск", "sad"},
        {"tense", "tense"}, {"suspense", "tense"}, {"tension", "tense"}, {"horror", "tense"}, {"scary", "tense"}, {"stealth", "tense"},
        {"напряж", "tense"}, {"тревож", "tense"}, {"страш", "tense"}, {"ужас", "tense"}, {"стелс", "tense"},
        {"epic", "epic"}, {"heroic", "epic"}, {"hero", "epic"}, {"boss", "epic"}, {"grand", "epic"},
        {"эпич", "epic"}, {"героич", "epic"}, {"геро", "epic"}, {"босс", "epic"}, {"величеств", "epic"},
        {"battle", "battle"}, {"combat", "battle"}, {"fight", "battle"}, {"action", "battle"}, {"chase", "battle"}, {"war", "battle"},
        {"битв", "battle"}, {"бой", "battle"}, {"боев", "battle"}, {"сражен", "battle"}, {"драк", "battle"}, {"погон", "battle"}, {"экшн", "battle"}, {"войн", "battle"},
        {"myster", "mysterious"}, {"magic", "mysterious"}, {"dream", "mysterious"}, {"dark", "mysterious"},
        {"загадоч", "mysterious"}, {"таинствен", "mysterious"}, {"мистич", "mysterious"}, {"волшеб", "mysterious"}, {"мрачн", "mysterious"},
        {"victory", "victory"}, {"triumph", "victory"}, {"win", "victory"}, {"fanfare", "victory"},
        {"побед", "victory"}, {"триумф", "victory"}, {"фанфар", "victory"},
        {"menu", "menu"}, {"title", "menu"}, {"lobby", "menu"}, {"меню", "menu"}, {"заставк", "menu"}, {"лобби", "menu"},
        {"explor", "explore"}, {"adventure", "explore"}, {"travel", "explore"}, {"world", "explore"},
        {"исследов", "explore"}, {"приключ", "explore"}, {"путешеств", "explore"}, {"мир", "explore"},
    };
    return k;
}
const std::vector<std::pair<const char*, const char*>>& styleWords() {
    static const std::vector<std::pair<const char*, const char*>> k = {
        {"retro", "retro"}, {"chiptune", "retro"}, {"8bit", "retro"}, {"arcade", "retro"}, {"pixel", "retro"},
        {"ретро", "retro"}, {"8бит", "retro"}, {"аркад", "retro"}, {"пиксел", "retro"}, {"чиптюн", "retro"},
        {"electro", "electronic"}, {"synth", "electronic"}, {"techno", "electronic"}, {"cyber", "electronic"},
        {"электрон", "electronic"}, {"синт", "electronic"}, {"техно", "electronic"}, {"кибер", "electronic"},
        {"orchestr", "orchestral"}, {"cinematic", "orchestral"}, {"strings", "orchestral"},
        {"оркестр", "orchestral"}, {"кинемат", "orchestral"}, {"струнн", "orchestral"},
        {"ambient", "ambient"}, {"atmospher", "ambient"}, {"drone", "ambient"}, {"space", "ambient"},
        {"эмбиент", "ambient"}, {"атмосфер", "ambient"}, {"космос", "ambient"}, {"космич", "ambient"},
        {"lofi", "lofi"}, {"jazz", "lofi"}, {"лофай", "lofi"}, {"джаз", "lofi"},
        {"soft", "soft"}, {"piano", "soft"}, {"мягк", "soft"}, {"пианин", "soft"}, {"фортепиан", "soft"},
    };
    return k;
}

bool startsWith(const std::string& w, const char* stem) { return w.rfind(stem, 0) == 0; }
int pitchClass(const std::string& k) {
    if (k.empty()) return -1;
    static const int base[] = {9, 11, 0, 2, 4, 5, 7};   // a b c d e f g
    const char c = char(std::tolower(static_cast<unsigned char>(k[0])));
    if (c < 'a' || c > 'g') return -1;
    int pc = base[c - 'a'];
    for (size_t i = 1; i < k.size(); ++i) {
        if (k[i] == '#' || k[i] == 's') ++pc;
        else if (k[i] == 'b') --pc;
        else break;
    }
    return (pc % 12 + 12) % 12;
}
uint32_t fnv(const std::string& t) {
    uint32_t h = 2166136261u;
    for (unsigned char c : t) { h ^= c; h *= 16777619u; }
    return h;
}
float midiHz(float midi) { return 440.0f * std::pow(2.0f, (midi - 69.0f) / 12.0f); }

} // namespace

std::vector<std::string> musicMoods() {
    std::vector<std::string> out;
    for (const auto& m : moods()) out.push_back(m.name);
    return out;
}
std::vector<std::string> musicStyles() { return {"soft", "retro", "electronic", "orchestral", "ambient", "lofi"}; }

std::string MusicPlan::summary() const {
    static const char* kNames[] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    char buf[160];
    std::snprintf(buf, sizeof buf, "%s %s, %d bpm, %d bars of %d/4, %s / %s", kNames[root % 12], scaleName.c_str(), int(std::lround(bpm)),
                  bars, beatsPerBar, mood.c_str(), style.c_str());
    return buf;
}

MusicPlan planMusic(const SoundRequest& req) {
    MusicPlan p;
    std::string mood, style, mode;
    int bpm = 0, bars = 0, metre = 0;
    const auto words = describeWords(req.text);
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        const std::string next = i + 1 < words.size() ? words[i + 1] : std::string();
        bool used = false;
        if (std::isdigit(static_cast<unsigned char>(w[0]))) {
            const int n = std::atoi(w.c_str());
            const bool bpmWord = w.find("bpm") != std::string::npos || startsWith(next, "bpm") || startsWith(next, "уд") || startsWith(next, "темп");
            const bool barWord = startsWith(next, "bar") || startsWith(next, "такт");
            if (bpmWord && n >= 40 && n <= 240) { bpm = n; used = true; }
            else if (barWord && n >= 1 && n <= 64) { bars = n; used = true; }
            else if (w == "8bit" || w == "8бит") { style = "retro"; used = true; }
        } else if (w == "bpm" || startsWith(w, "уд") || w == "bars" || w == "bar" || startsWith(w, "такт")) {
            used = i > 0 && std::isdigit(static_cast<unsigned char>(words[i - 1][0]));
        } else if (startsWith(w, "waltz") || startsWith(w, "вальс")) {
            metre = 3; used = true;
        } else if (w == "minor" || startsWith(w, "минор")) {
            mode = "minor"; used = true;
        } else if (w == "major" || startsWith(w, "мажор")) {
            mode = "major"; used = true;
        } else {
            for (const auto& [stem, name] : moodWords()) if (startsWith(w, stem) && mood.empty()) { mood = name; used = true; break; }
            if (!used) for (const auto& [stem, name] : styleWords()) if (startsWith(w, stem)) { style = name; used = true; break; }
            if (!used) for (const auto& [stem, name] : moodWords()) if (startsWith(w, stem)) { used = true; break; }   // second mood word
        }
        (used ? p.matched : p.ignored).push_back(w);
    }
    const Mood& m = moodByName(mood.empty() ? "calm" : mood);
    p.mood = m.name;
    p.style = !style.empty() ? style : m.style;
    p.bpm = req.bpm > 0 ? std::clamp(req.bpm, 40.0f, 240.0f) : bpm > 0 ? float(bpm) : m.bpm;
    p.beatsPerBar = req.beatsPerBar > 0 ? std::clamp(req.beatsPerBar, 2, 7) : metre > 0 ? metre : 4;
    p.scaleName = !req.scale.empty() && scaleByName(req.scale) ? req.scale : !mode.empty() ? mode : m.scale;
    if (!mode.empty() && req.scale.empty()) {
        // "minor" asked for a major-mode mood (or the reverse): keep the progression, swap the mode
        if (mode == "minor" && (p.scaleName == "major" || p.scaleName == "lydian" || p.scaleName == "mixolydian")) p.scaleName = "minor";
        if (mode == "major" && (p.scaleName == "minor" || p.scaleName == "harmonic" || p.scaleName == "dorian" || p.scaleName == "phrygian")) p.scaleName = "major";
    }
    p.scale = *scaleByName(p.scaleName);
    p.progression = m.progression;
    const int keyPc = pitchClass(req.key);
    p.root = keyPc >= 0 ? keyPc : int((fnv(p.mood) + req.seed) % 12u);
    if (req.bars > 0) bars = req.bars;
    if (bars <= 0 && req.duration > 0) bars = int(std::lround(req.duration * p.bpm / 60.0f / float(p.beatsPerBar)));
    p.bars = std::clamp(bars > 0 ? bars : 8, 2, 64);
    // keep a loop within the renderer's limit at 48 kHz (~170 s)
    const float barSeconds = 60.0f / p.bpm * float(p.beatsPerBar);
    while (p.bars > 2 && float(p.bars) * barSeconds > 150.0f) --p.bars;
    p.swing = p.style == "lofi" ? 0.18f : 0.0f;
    p.drums = p.style != "ambient";
    return p;
}

namespace {

struct Palette { Instrument pad, bass, lead, kick, snare, hat, tom; };

Palette palette(const std::string& style) {
    Palette k;
    auto inst = [](uint32_t h, uint32_t odd, float roll, float a, float d, float s, float r, float vol) {
        Instrument i; i.harmonics = h; i.oddOnly = odd; i.rolloff = roll; i.attack = a; i.decay = d; i.sustain = s; i.release = r; i.volume = vol; return i;
    };
    if (style == "retro") {
        k.pad = inst(7, 1, 1.0f, 0.01f, 0.1f, 0.6f, 0.08f, 0.18f);
        k.bass = inst(5, 1, 1.6f, 0.005f, 0.05f, 0.8f, 0.04f, 0.5f);
        k.lead = inst(9, 1, 1.0f, 0.005f, 0.05f, 0.7f, 0.05f, 0.3f);
        k.lead.vibratoRate = 6; k.lead.vibratoDepth = 0.008f;
    } else if (style == "electronic") {
        k.pad = inst(10, 0, 1.3f, 0.3f, 0.5f, 0.7f, 0.6f, 0.16f);
        k.bass = inst(8, 0, 1.2f, 0.005f, 0.12f, 0.6f, 0.06f, 0.5f);
        k.lead = inst(10, 0, 1.1f, 0.01f, 0.15f, 0.6f, 0.15f, 0.26f);
        k.lead.vibratoRate = 5; k.lead.vibratoDepth = 0.006f;
    } else if (style == "orchestral") {
        k.pad = inst(8, 0, 1.6f, 0.6f, 0.4f, 0.85f, 1.0f, 0.2f);
        k.pad.vibratoRate = 5; k.pad.vibratoDepth = 0.003f;
        k.bass = inst(6, 0, 1.6f, 0.08f, 0.3f, 0.8f, 0.4f, 0.55f);
        k.lead = inst(7, 0, 1.4f, 0.12f, 0.3f, 0.8f, 0.3f, 0.3f);
        k.lead.vibratoRate = 5.5f; k.lead.vibratoDepth = 0.006f;
    } else if (style == "ambient") {
        k.pad = inst(6, 0, 1.8f, 1.2f, 1.0f, 0.8f, 2.0f, 0.22f);
        k.pad.vibratoRate = 0.3f; k.pad.vibratoDepth = 0.003f;
        k.bass = inst(3, 0, 2.0f, 0.5f, 0.8f, 0.7f, 1.5f, 0.45f);
        k.lead = inst(4, 0, 2.0f, 0.2f, 0.8f, 0.4f, 1.2f, 0.22f);
    } else {   // soft / lofi: plucked keys
        k.pad = inst(6, 0, 1.8f, 0.2f, 0.6f, 0.6f, 0.8f, 0.18f);
        k.bass = inst(4, 0, 1.8f, 0.01f, 0.3f, 0.5f, 0.2f, 0.55f);
        k.lead = inst(6, 0, 1.6f, 0.004f, 0.35f, 0.25f, 0.3f, 0.32f);
    }
    k.kick = inst(1, 0, 1, 0.001f, 0.22f, 0.0f, 0.05f, 0.9f);
    k.kick.pitchDrop = 3.0f; k.kick.dropTime = 0.03f;
    k.snare = inst(2, 0, 1, 0.001f, 0.14f, 0.0f, 0.05f, 0.45f);
    k.snare.noise = 0.75f; k.snare.pitchDrop = 0.5f; k.snare.dropTime = 0.02f;
    k.hat = inst(1, 0, 1, 0.001f, 0.035f, 0.0f, 0.02f, 0.18f);
    k.hat.noise = 1.0f;
    k.tom = inst(2, 0, 2, 0.002f, 0.4f, 0.0f, 0.1f, 0.7f);
    k.tom.pitchDrop = 1.0f; k.tom.dropTime = 0.06f;
    if (style == "retro") { k.snare.harmonics = 1; k.hat.volume = 0.14f; }
    return k;
}

int degreeMidi(const MusicPlan& p, int degree, int baseMidi) {
    const int n = int(p.scale.size());
    const int oct = degree >= 0 ? degree / n : -((-degree + n - 1) / n);
    const int d = degree - oct * n;
    return baseMidi + p.root + oct * 12 + p.scale[size_t(d)];
}

} // namespace

MusicScore composeMusic(const MusicPlan& plan, uint32_t seed, int sampleRate) {
    MusicScore out;
    const Mood& mood = moodByName(plan.mood);
    const Palette pal = palette(plan.style);
    Rng rng(seed * 0x9E3779B9u ^ 0x2545F491u);
    const double beat = 60.0 / double(plan.bpm) * double(sampleRate);
    const double bar = beat * double(plan.beatsPerBar);
    out.loopFrames = uint32_t(std::lround(bar * double(plan.bars)));
    const uint32_t tail = uint32_t(2.5 * sampleRate);
    auto frameAt = [&](double beats) { return uint32_t(std::lround(beats * beat)); };
    auto swung = [&](double eighths) {   // position of an eighth with swing on off-beats
        const double b = eighths * 0.5;
        const bool off = (int(std::floor(eighths + 1e-9)) % 2) == 1;
        return off ? b + plan.swing : b;
    };
    auto makeScore = [&](std::vector<Instrument> inst) {
        Score s; s.sampleRate = sampleRate; s.frames = out.loopFrames + tail; s.instruments = std::move(inst); return s;
    };
    const int bpb = plan.beatsPerBar;

    // ---- pad: chord per bar (triad, 7th for lofi / ambient), voiced around C4
    Score pad = makeScore({pal.pad});
    for (int b = 0; b < plan.bars; ++b) {
        const int deg = plan.progression[size_t(b) % plan.progression.size()];
        const bool seventh = plan.style == "lofi" || plan.style == "ambient";
        const int tones = seventh ? 4 : 3;
        const bool split = plan.style == "soft" || plan.style == "lofi" || plan.style == "retro";
        const int hits = split ? (bpb % 2 == 0 ? 2 : 1) : 1;
        for (int h = 0; h < hits; ++h) {
            for (int t = 0; t < tones; ++t) {
                Note n;
                const double startBeat = double(b * bpb) + double(h) * double(bpb) / double(hits);
                n.start = frameAt(startBeat);
                n.gate = uint32_t(beat * double(bpb) / double(hits) * 0.95);
                n.freq = midiHz(float(degreeMidi(plan, deg + t * 2, 55)));
                n.velocity = 0.75f + 0.1f * rng.f();
                n.pan = (float(t) - float(tones - 1) * 0.5f) * 0.25f;
                n.seed = rng.u();
                pad.notes.push_back(n);
            }
        }
    }
    out.stems.push_back({"pad", 0.0f, std::move(pad)});

    // ---- bass
    Score bass = makeScore({pal.bass});
    for (int b = 0; b < plan.bars; ++b) {
        const int deg = plan.progression[size_t(b) % plan.progression.size()];
        const int root = degreeMidi(plan, deg, 36);
        auto add = [&](double beatPos, double lenBeats, int midi, float vel) {
            Note n; n.start = frameAt(double(b * bpb) + beatPos); n.gate = uint32_t(lenBeats * beat * 0.9);
            n.freq = midiHz(float(midi)); n.velocity = vel; n.seed = rng.u(); bass.notes.push_back(n);
        };
        switch (mood.bassStyle) {
        case 0: add(0, bpb, root, 0.9f); break;
        case 1: for (int k = 0; k < bpb; ++k) add(k, 1, (k % 2 == 1) ? degreeMidi(plan, deg + 4, 36) : root, k == 0 ? 0.95f : 0.8f); break;
        case 2: for (int k = 0; k < bpb * 2; ++k) add(swung(k), 0.5, root + ((k % 8 == 6) ? 12 : 0), (k % 2 == 0) ? 0.9f : 0.7f); break;
        default: for (int k = 0; k < bpb; ++k) add(k, 1, root + (k % 2 ? 12 : 0), k == 0 ? 0.95f : 0.8f); break;
        }
    }
    out.stems.push_back({"bass", 0.15f, std::move(bass)});

    // ---- melody: a two-bar motif (rhythm + contour), restated over each chord, cadence on the tonic at the end
    Score lead = makeScore({pal.lead});
    {
        const int steps = bpb * 2 * 2;   // eighths in two bars
        std::vector<int> rhythm(size_t(steps), 0), contour(size_t(steps), 0);
        int level = 0;
        for (int k = 0; k < steps; ++k) {
            const bool strong = k % 4 == 0;
            rhythm[size_t(k)] = (strong ? rng.f() < 0.85f : rng.f() < mood.melodyDensity) ? 1 : 0;
            level += rng.range(-2, 2);
            level = std::clamp(level, -3, 5);
            contour[size_t(k)] = level;
        }
        rhythm[0] = 1;
        for (int b = 0; b < plan.bars; b += 2) {
            const bool last = b + 2 >= plan.bars;
            for (int k = 0; k < steps; ++k) {
                if (!rhythm[size_t(k)]) continue;
                const int barInPair = k / (bpb * 2);
                const int bi = b + barInPair;
                if (bi >= plan.bars) break;
                const int deg = plan.progression[size_t(bi) % plan.progression.size()];
                int d = deg + contour[size_t(k)];
                if (k % 4 == 0) {   // strong beats land on a chord tone
                    const int rel = ((d - deg) % 7 + 7) % 7;
                    if (rel != 0 && rel != 2 && rel != 4) d += (rel == 1 || rel == 3 || rel == 5) ? -1 : 1;
                }
                if (b >= 4 && (b / 2) % 2 == 1 && rng.f() < 0.3f) d += 1;   // variation in the answering phrase
                int len = 1;
                while (k + len < steps && !rhythm[size_t(k + len)] && len < 4) ++len;
                const bool cadence = last && k + len >= steps;
                if (cadence) d = contour[size_t(k)] >= 3 ? 7 : 0;
                Note n;
                n.start = frameAt(double((b + barInPair) * bpb) + swung(k % (bpb * 2)));
                n.gate = uint32_t(double(len) * 0.5 * beat * (cadence ? 1.6 : 0.85));
                n.freq = midiHz(float(degreeMidi(plan, d, 72)));
                n.velocity = (k % 4 == 0 ? 0.9f : 0.72f) + 0.08f * rng.f();
                n.pan = 0.1f;
                n.seed = rng.u();
                lead.notes.push_back(n);
            }
        }
    }
    out.stems.push_back({"melody", 0.4f, std::move(lead)});

    // ---- drums
    if (plan.drums) {
        Score dr = makeScore({pal.kick, pal.snare, pal.hat, pal.tom});
        auto hit = [&](int b, double beatPos, uint32_t inst, float freq, float vel, float pan = 0) {
            Note n; n.start = frameAt(double(b * bpb) + beatPos); n.gate = uint32_t(0.1 * sampleRate); n.instrument = inst;
            n.freq = freq; n.velocity = std::clamp(vel * (0.92f + 0.08f * rng.f()), 0.0f, 1.0f); n.pan = pan; n.seed = rng.u(); dr.notes.push_back(n);
        };
        for (int b = 0; b < plan.bars; ++b) {
            const bool fill = b % 4 == 3;
            switch (mood.drumStyle) {
            case 0:   // soft: kick on 1, rim on the middle beat, quarter hats
                hit(b, 0, 0, 50, 0.7f);
                if (bpb >= 3) hit(b, bpb / 2 + (bpb % 2), 1, 200, 0.35f);
                for (int k = 0; k < bpb; ++k) hit(b, k, 2, 1, 0.4f, 0.3f);
                break;
            case 1:   // pop: kick 1 and 3, snare 2 and 4, eighth hats
                for (int k = 0; k < bpb; ++k) {
                    if (k % 2 == 0) hit(b, k, 0, 50, 0.9f);
                    else hit(b, k, 1, 190, 0.75f);
                }
                if (fill) hit(b, bpb - 0.5, 0, 50, 0.7f);
                for (int k = 0; k < bpb * 2; ++k) hit(b, swung(k), 2, 1, k % 2 ? 0.35f : 0.5f, 0.3f);
                break;
            case 2:   // driving: four-on-the-floor, backbeat, sixteenth hats
                for (int k = 0; k < bpb; ++k) {
                    hit(b, k, 0, 52, 0.95f);
                    if (k % 2 == 1) hit(b, k, 1, 200, 0.85f);
                }
                for (int k = 0; k < bpb * 4; ++k) hit(b, k * 0.25, 2, 1, k % 4 == 0 ? 0.5f : 0.3f, 0.3f);
                if (fill) for (int k = 0; k < 4; ++k) hit(b, bpb - 1 + k * 0.25, 1, 200, 0.5f + 0.1f * float(k));
                break;
            case 3:   // epic: toms on the beat, crash-like noise every 4 bars
                hit(b, 0, 0, 45, 1.0f);
                for (int k = 0; k < bpb; ++k) hit(b, k, 3, k % 2 ? 110.0f : 82.0f, 0.65f + (fill ? 0.1f * float(k) : 0.0f), k % 2 ? 0.3f : -0.3f);
                if (bpb >= 4) hit(b, 2, 1, 180, 0.8f);
                if (b % 4 == 0) hit(b, 0, 2, 1, 0.8f);
                break;
            default:  // pulse: kick on 1 and the "and" of 2, eighth hats, sparse snare
                hit(b, 0, 0, 50, 0.9f);
                if (bpb >= 3) hit(b, 1.5, 0, 50, 0.7f);
                if (b % 2 == 1) hit(b, bpb - 1, 1, 210, 0.6f);
                for (int k = 0; k < bpb * 2; ++k) hit(b, k * 0.5, 2, 1, k % 2 ? 0.45f : 0.3f, 0.3f);
                break;
            }
        }
        out.stems.push_back({"drums", mood.drumsAt, std::move(dr)});
    }
    for (auto& s : out.stems)
        std::stable_sort(s.score.notes.begin(), s.score.notes.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
    return out;
}

std::vector<float> foldLoop(const std::vector<float>& stereo, uint32_t loopFrames) {
    std::vector<float> out(size_t(loopFrames) * 2, 0.0f);
    const size_t frames = stereo.size() / 2;
    for (size_t f = 0; f < frames; ++f) {
        const size_t dst = loopFrames ? f % loopFrames : 0;
        out[dst * 2] += stereo[f * 2];
        out[dst * 2 + 1] += stereo[f * 2 + 1];
    }
    return out;
}

} // namespace aiverse::audio::gen
