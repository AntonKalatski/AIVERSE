#include "SoundDescribe.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <cmath>
#include <functional>
#include "../../data/Json.h"

namespace aiverse::audio::gen {

namespace {

struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 0x6C8E9CF5u) {}
    float next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return float(s >> 8) / float(1u << 24); }
    float jitter(float amount) { return 1.0f + (next() * 2.0f - 1.0f) * amount; }
};
uint32_t hashText(const std::string& t) {
    uint32_t h = 2166136261u;
    for (unsigned char c : t) { h ^= c; h *= 16777619u; }
    return h;
}

// ---------------------------------------------------------------- modifiers
struct Mods {
    float pitch = 1, length = 1, volume = 1, attack = 1;
    float lowpassScale = 1;    // > 1 brighter, < 1 darker
    float lowpassCap = 0;      // > 0: no layer brighter than this
    bool retro = false, metallic = false, sub = false;
};

using Layers = std::vector<SynthLayer>;
SynthLayer L(Wave w, float f0, float f1, float dur, float vol, float release = -1, float attack = 0.005f) {
    SynthLayer l;
    l.wave = w; l.freqStart = f0; l.freqEnd = f1; l.duration = dur; l.volume = vol;
    l.attack = attack; l.release = release < 0 ? std::min(0.1f, dur) : release;
    return l;
}
SynthLayer& lp(SynthLayer& l, float hz) { l.lowpass = hz; return l; }
SynthLayer& at(SynthLayer& l, float delay) { l.delay = delay; return l; }
SynthLayer& vib(SynthLayer& l, float rate, float depth) { l.vibratoRate = rate; l.vibratoDepth = depth; return l; }
float note(int semitonesFromA4) { return 440.0f * std::pow(2.0f, float(semitonesFromA4) / 12.0f); }

struct Archetype {
    const char* name;
    bool loop;
    std::function<Layers(Rng&)> build;
};

const std::vector<Archetype>& archetypes() {
    static const std::vector<Archetype> k = {
        {"explosion", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Noise, 2400 * r.jitter(.1f), 300, 1.2f * r.jitter(.1f), 1.0f, 1.0f); lp(a, 1800); v.push_back(a);
            v.push_back(L(Wave::Sine, 90 * r.jitter(.08f), 32, 0.9f, 0.9f, 0.8f));
            auto c = L(Wave::Noise, 6000, 1500, 0.25f, 0.35f, 0.2f); at(c, 0.02f); v.push_back(c);
            return v; }},
        {"laser", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Square, 1800 * r.jitter(.1f), 200, 0.22f * r.jitter(.1f), 0.55f); a.duty = 0.25f; vib(a, 30, 0.04f); v.push_back(a);
            auto b = L(Wave::Saw, 1200 * r.jitter(.1f), 150, 0.2f, 0.3f); lp(b, 5000); v.push_back(b);
            return v; }},
        {"shot", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Noise, 5000 * r.jitter(.1f), 800, 0.18f * r.jitter(.1f), 0.9f, 0.15f, 0.001f); lp(a, 6000); v.push_back(a);
            v.push_back(L(Wave::Sine, 160 * r.jitter(.1f), 50, 0.15f, 0.8f, 0.12f, 0.001f));
            return v; }},
        {"hit", false, [](Rng& r) {
            Layers v;
            v.push_back(L(Wave::Sine, 140 * r.jitter(.12f), 45, 0.16f * r.jitter(.1f), 1.0f, 0.14f, 0.001f));
            auto b = L(Wave::Noise, 3000 * r.jitter(.15f), 600, 0.07f, 0.5f, 0.06f, 0.001f); lp(b, 3000); v.push_back(b);
            return v; }},
        {"whoosh", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Noise, 400, 2500 * r.jitter(.15f), 0.18f, 0.6f, 0.04f, 0.08f); lp(a, 3000); v.push_back(a);
            auto b = L(Wave::Noise, 2500 * r.jitter(.15f), 600, 0.2f, 0.6f, 0.18f, 0.01f); lp(b, 3000); at(b, 0.14f); v.push_back(b);
            return v; }},
        {"sword", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Noise, 600, 3500 * r.jitter(.1f), 0.15f, 0.5f, 0.05f, 0.05f); lp(a, 4000); v.push_back(a);
            const float f = 2200 * r.jitter(.08f);
            auto b = L(Wave::Sine, f, f * 0.98f, 0.45f, 0.35f, 0.4f, 0.002f); at(b, 0.12f); v.push_back(b);
            auto c = L(Wave::Sine, f * 2.76f, f * 2.7f, 0.3f, 0.15f, 0.28f, 0.002f); at(c, 0.12f); v.push_back(c);
            return v; }},
        {"coin", false, [](Rng& r) {
            Layers v;
            const float j = r.jitter(.03f);
            auto a = L(Wave::Square, note(14) * j, note(14) * j, 0.07f, 0.45f, 0.02f, 0.001f); v.push_back(a);
            auto b = L(Wave::Square, note(19) * j, note(19) * j, 0.25f, 0.45f, 0.2f, 0.001f); at(b, 0.07f); v.push_back(b);
            return v; }},
        {"jump", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Square, 300 * r.jitter(.08f), 700 * r.jitter(.08f), 0.18f, 0.5f, 0.08f); a.duty = 0.4f; v.push_back(a);
            return v; }},
        {"powerup", false, [](Rng& r) {
            Layers v;
            const int steps[] = {3, 7, 10, 15, 19};
            const float j = r.jitter(.02f);
            for (int i = 0; i < 5; ++i) {
                auto a = L(Wave::Triangle, note(steps[i]) * j, note(steps[i]) * j, i == 4 ? 0.35f : 0.09f, 0.5f, i == 4 ? 0.3f : 0.03f);
                at(a, 0.07f * float(i));
                if (i == 4) vib(a, 7, 0.02f);
                v.push_back(a);
            }
            return v; }},
        {"click", false, [](Rng& r) {
            Layers v;
            v.push_back(L(Wave::Sine, 1500 * r.jitter(.1f), 1200, 0.025f, 0.5f, 0.02f, 0.001f));
            v.push_back(L(Wave::Square, 3000, 3000, 0.01f, 0.15f, 0.008f, 0.0005f));
            return v; }},
        {"error", false, [](Rng& r) {
            Layers v;
            const float j = r.jitter(.02f);
            v.push_back(L(Wave::Square, 220 * j, 220 * j, 0.12f, 0.45f, 0.03f));
            auto b = L(Wave::Square, 165 * j, 165 * j, 0.22f, 0.45f, 0.15f); at(b, 0.13f); v.push_back(b);
            return v; }},
        {"success", false, [](Rng& r) {
            Layers v;
            const int steps[] = {3, 7, 10, 15};
            const float j = r.jitter(.02f);
            for (int i = 0; i < 4; ++i) {
                auto a = L(Wave::Triangle, note(steps[i]) * j, note(steps[i]) * j, i == 3 ? 0.6f : 0.12f, 0.5f, i == 3 ? 0.5f : 0.05f);
                at(a, 0.1f * float(i)); v.push_back(a);
            }
            return v; }},
        {"lose", false, [](Rng& r) {
            Layers v;
            const int steps[] = {-2, -3, -4, -5};
            const float j = r.jitter(.02f);
            float t = 0;
            for (int i = 0; i < 4; ++i) {
                const float d = i == 3 ? 0.8f : 0.22f + 0.04f * float(i);
                auto a = L(Wave::Triangle, note(steps[i]) * j, note(steps[i]) * j * (i == 3 ? 0.97f : 1.0f), d, 0.5f, i == 3 ? 0.6f : 0.05f);
                at(a, t); if (i == 3) vib(a, 5, 0.015f);
                v.push_back(a); t += d;
            }
            return v; }},
        {"alarm", true, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Triangle, 600 * r.jitter(.05f), 1200, 1.5f, 0.6f, 0.05f, 0.02f); vib(a, 1.3f, 0.25f); v.push_back(a);
            return v; }},
        {"footstep", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Noise, 1200 * r.jitter(.2f), 300, 0.09f * r.jitter(.15f), 0.7f, 0.07f, 0.002f); lp(a, 1500); v.push_back(a);
            v.push_back(L(Wave::Sine, 90 * r.jitter(.1f), 60, 0.06f, 0.5f, 0.05f, 0.002f));
            return v; }},
        {"door", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Saw, 180 * r.jitter(.1f), 140, 0.45f, 0.3f, 0.1f, 0.05f); lp(a, 900); vib(a, 11, 0.06f); v.push_back(a);
            auto b = L(Wave::Sine, 80, 50, 0.2f, 0.9f, 0.18f, 0.002f); at(b, 0.42f); v.push_back(b);
            auto c = L(Wave::Noise, 900, 200, 0.12f, 0.4f, 0.1f, 0.002f); lp(c, 1200); at(c, 0.42f); v.push_back(c);
            return v; }},
        {"engine", true, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Saw, 55 * r.jitter(.1f), 55, 2.0f, 0.6f, 0.05f, 0.05f); lp(a, 600); vib(a, 8, 0.03f); v.push_back(a);
            auto b = L(Wave::Square, 110 * r.jitter(.05f), 110, 2.0f, 0.3f, 0.05f, 0.05f); b.duty = 0.3f; lp(b, 400); v.push_back(b);
            return v; }},
        {"wind", true, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Noise, 400 * r.jitter(.2f), 700, 3.0f, 0.7f, 1.2f, 0.8f); lp(a, 900); vib(a, 0.3f, 0.4f); v.push_back(a);
            return v; }},
        {"rain", true, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Noise, 8000, 8000, 3.0f, 0.45f, 0.5f, 0.5f); lp(a, 5000 * r.jitter(.1f)); v.push_back(a);
            auto b = L(Wave::Noise, 3000, 3000, 3.0f, 0.3f, 0.5f, 0.5f); lp(b, 2000); v.push_back(b);
            return v; }},
        {"fire", true, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Noise, 900, 900, 3.0f, 0.5f, 0.5f, 0.4f); lp(a, 1200); v.push_back(a);
            for (int i = 0; i < 9; ++i) {
                auto p = L(Wave::Noise, 7000, 3000, 0.03f, 0.35f * r.jitter(.4f), 0.025f, 0.001f); at(p, 2.8f * r.next()); v.push_back(p);
            }
            return v; }},
        {"splash", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Noise, 3000 * r.jitter(.15f), 500, 0.4f, 0.7f, 0.35f, 0.002f); lp(a, 2500); v.push_back(a);
            auto b = L(Wave::Sine, 600 * r.jitter(.15f), 1400, 0.12f, 0.35f, 0.1f); at(b, 0.05f); v.push_back(b);
            return v; }},
        {"thunder", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Noise, 300 * r.jitter(.2f), 60, 2.5f, 1.0f, 2.0f, 0.05f); lp(a, 500); v.push_back(a);
            auto b = L(Wave::Noise, 3000, 800, 0.3f, 0.6f, 0.25f, 0.002f); v.push_back(b);
            return v; }},
        {"bird", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Sine, 2500 * r.jitter(.1f), 4200, 0.07f, 0.5f, 0.03f, 0.005f); v.push_back(a);
            auto b = L(Wave::Sine, 3800 * r.jitter(.1f), 2600, 0.08f, 0.45f, 0.04f, 0.005f); at(b, 0.1f); vib(b, 40, 0.03f); v.push_back(b);
            return v; }},
        {"magic", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Triangle, 600 * r.jitter(.1f), 1800, 0.6f, 0.5f, 0.4f, 0.05f); vib(a, 9, 0.05f); v.push_back(a);
            auto b = L(Wave::Sine, 1200 * r.jitter(.1f), 2400, 0.5f, 0.3f, 0.4f, 0.05f); at(b, 0.1f); v.push_back(b);
            auto c = L(Wave::Noise, 9000, 9000, 0.6f, 0.1f, 0.4f, 0.2f); lp(c, 8000); v.push_back(c);
            return v; }},
        {"bell", false, [](Rng& r) {
            Layers v;
            const float f = 880 * r.jitter(.03f);
            v.push_back(L(Wave::Sine, f, f, 1.6f, 0.6f, 1.5f, 0.002f));
            v.push_back(L(Wave::Sine, f * 2.76f, f * 2.76f, 1.0f, 0.25f, 0.95f, 0.002f));
            v.push_back(L(Wave::Sine, f * 5.4f, f * 5.4f, 0.5f, 0.12f, 0.45f, 0.002f));
            return v; }},
        {"beep", false, [](Rng& r) {
            Layers v;
            v.push_back(L(Wave::Square, 1000 * r.jitter(.02f), 1000, 0.15f, 0.4f, 0.03f, 0.002f));
            return v; }},
        {"heartbeat", true, [](Rng& r) {
            Layers v;
            v.push_back(L(Wave::Sine, 70 * r.jitter(.05f), 45, 0.12f, 1.0f, 0.1f, 0.003f));
            auto b = L(Wave::Sine, 65, 45, 0.1f, 0.8f, 0.09f, 0.003f); at(b, 0.22f); v.push_back(b);
            auto pad = L(Wave::Sine, 40, 40, 0.9f, 0.0f, 0.0f, 0.0f); v.push_back(pad);   // silent tail: loop period
            return v; }},
        {"glass", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Noise, 9000, 4000, 0.3f, 0.5f, 0.25f, 0.001f); v.push_back(a);
            const float f[] = {3100, 4700, 6300};
            for (int i = 0; i < 3; ++i) { auto s = L(Wave::Sine, f[i] * r.jitter(.05f), f[i], 0.5f, 0.2f, 0.45f, 0.001f); at(s, 0.02f * float(i)); v.push_back(s); }
            return v; }},
        {"growl", false, [](Rng& r) {
            Layers v;
            auto a = L(Wave::Saw, 90 * r.jitter(.1f), 70, 0.9f, 0.7f, 0.3f, 0.08f); lp(a, 800); vib(a, 25, 0.15f); v.push_back(a);
            auto b = L(Wave::Noise, 500, 300, 0.9f, 0.3f, 0.3f, 0.08f); lp(b, 700); v.push_back(b);
            return v; }},
        {"drone", true, [](Rng& r) {
            Layers v;
            const float f = 110 * r.jitter(.03f);
            auto a = L(Wave::Saw, f, f, 3.0f, 0.4f, 0.8f, 0.8f); lp(a, 700); vib(a, 0.2f, 0.004f); v.push_back(a);
            auto b = L(Wave::Triangle, f * 1.5f, f * 1.5f, 3.0f, 0.3f, 0.8f, 0.8f); vib(b, 0.27f, 0.003f); v.push_back(b);
            return v; }},
        {"blip", false, [](Rng& r) {
            Layers v;
            v.push_back(L(Wave::Square, 660 * r.jitter(.1f), 880, 0.1f, 0.45f, 0.06f));
            return v; }},
    };
    return k;
}

// word stems -> archetype; a word matches when it starts with the stem
const std::vector<std::pair<const char*, const char*>>& archetypeWords() {
    static const std::vector<std::pair<const char*, const char*>> k = {
        {"explos", "explosion"}, {"boom", "explosion"}, {"blast", "explosion"}, {"bomb", "explosion"}, {"grenade", "explosion"},
        {"взрыв", "explosion"}, {"бум", "explosion"}, {"бомб", "explosion"}, {"граната", "explosion"},
        {"laser", "laser"}, {"zap", "laser"}, {"blaster", "laser"}, {"pew", "laser"}, {"лазер", "laser"}, {"бластер", "laser"},
        {"shot", "shot"}, {"gun", "shot"}, {"pistol", "shot"}, {"rifle", "shot"}, {"fire", "shot"},
        {"выстрел", "shot"}, {"пистолет", "shot"}, {"ружь", "shot"}, {"винтовк", "shot"}, {"стрел", "shot"},
        {"hit", "hit"}, {"punch", "hit"}, {"impact", "hit"}, {"thud", "hit"}, {"kick", "hit"}, {"slam", "hit"},
        {"удар", "hit"}, {"пинок", "hit"}, {"стук", "hit"},
        {"whoosh", "whoosh"}, {"swing", "whoosh"}, {"swoosh", "whoosh"}, {"dash", "whoosh"}, {"свист", "whoosh"}, {"взмах", "whoosh"}, {"рывок", "whoosh"},
        {"sword", "sword"}, {"blade", "sword"}, {"slash", "sword"}, {"knife", "sword"}, {"меч", "sword"}, {"клинок", "sword"}, {"нож", "sword"},
        {"coin", "coin"}, {"pickup", "coin"}, {"collect", "coin"}, {"gem", "coin"}, {"монет", "coin"}, {"подбор", "coin"}, {"кристалл", "coin"},
        {"jump", "jump"}, {"hop", "jump"}, {"прыж", "jump"},
        {"powerup", "powerup"}, {"power", "powerup"}, {"levelup", "powerup"}, {"upgrade", "powerup"}, {"бонус", "powerup"}, {"усилен", "powerup"}, {"улучшен", "powerup"},
        {"click", "click"}, {"tap", "click"}, {"button", "click"}, {"ui", "click"}, {"menu", "click"}, {"клик", "click"}, {"кнопк", "click"}, {"нажат", "click"},
        {"error", "error"}, {"fail", "error"}, {"wrong", "error"}, {"denied", "error"}, {"ошибк", "error"}, {"отказ", "error"}, {"нельзя", "error"},
        {"success", "success"}, {"win", "success"}, {"victory", "success"}, {"complete", "success"}, {"успех", "success"}, {"побед", "success"}, {"готов", "success"},
        {"lose", "lose"}, {"gameover", "lose"}, {"defeat", "lose"}, {"death", "lose"}, {"поражен", "lose"}, {"проигр", "lose"}, {"смерт", "lose"},
        {"alarm", "alarm"}, {"siren", "alarm"}, {"alert", "alarm"}, {"тревог", "alarm"}, {"сирен", "alarm"},
        {"footstep", "footstep"}, {"step", "footstep"}, {"walk", "footstep"}, {"шаг", "footstep"}, {"поступь", "footstep"},
        {"door", "door"}, {"creak", "door"}, {"двер", "door"}, {"скрип", "door"},
        {"engine", "engine"}, {"motor", "engine"}, {"car", "engine"}, {"мотор", "engine"}, {"двигател", "engine"}, {"машин", "engine"},
        {"wind", "wind"}, {"breeze", "wind"}, {"storm", "wind"}, {"ветер", "wind"}, {"ветр", "wind"}, {"бур", "wind"},
        {"rain", "rain"}, {"дожд", "rain"}, {"ливень", "rain"},
        {"campfire", "fire"}, {"flame", "fire"}, {"crackl", "fire"}, {"огон", "fire"}, {"огн", "fire"}, {"костер", "fire"}, {"пламя", "fire"},
        {"splash", "splash"}, {"water", "splash"}, {"drop", "splash"}, {"всплеск", "splash"}, {"вод", "splash"}, {"капл", "splash"},
        {"thunder", "thunder"}, {"гром", "thunder"}, {"молни", "thunder"},
        {"bird", "bird"}, {"chirp", "bird"}, {"tweet", "bird"}, {"птиц", "bird"}, {"чирик", "bird"},
        {"magic", "magic"}, {"spell", "magic"}, {"heal", "magic"}, {"teleport", "magic"}, {"маги", "magic"}, {"заклинан", "magic"}, {"лечен", "magic"}, {"телепорт", "magic"},
        {"bell", "bell"}, {"chime", "bell"}, {"ding", "bell"}, {"колокол", "bell"}, {"звон", "bell"},
        {"beep", "beep"}, {"signal", "beep"}, {"писк", "beep"}, {"сигнал", "beep"},
        {"heart", "heartbeat"}, {"сердц", "heartbeat"}, {"сердечн", "heartbeat"},
        {"glass", "glass"}, {"shatter", "glass"}, {"стекл", "glass"}, {"разбит", "glass"},
        {"growl", "growl"}, {"monster", "growl"}, {"roar", "growl"}, {"рык", "growl"}, {"рев", "growl"}, {"монстр", "growl"}, {"чудовищ", "growl"},
        {"drone", "drone"}, {"hum", "drone"}, {"ambient", "drone"}, {"гул", "drone"}, {"фон", "drone"}, {"эмбиент", "drone"},
    };
    return k;
}

using ModFn = void (*)(Mods&);
const std::vector<std::pair<const char*, ModFn>>& modifierWords() {
    static const std::vector<std::pair<const char*, ModFn>> k = {
        {"short", [](Mods& m) { m.length *= 0.6f; }}, {"quick", [](Mods& m) { m.length *= 0.7f; }}, {"fast", [](Mods& m) { m.length *= 0.7f; }},
        {"корот", [](Mods& m) { m.length *= 0.6f; }}, {"быстр", [](Mods& m) { m.length *= 0.7f; }},
        {"long", [](Mods& m) { m.length *= 1.6f; }}, {"slow", [](Mods& m) { m.length *= 1.5f; }},
        {"длин", [](Mods& m) { m.length *= 1.6f; }}, {"долг", [](Mods& m) { m.length *= 1.6f; }}, {"медлен", [](Mods& m) { m.length *= 1.5f; }},
        {"high", [](Mods& m) { m.pitch *= 1.5f; }}, {"высок", [](Mods& m) { m.pitch *= 1.5f; }}, {"тонк", [](Mods& m) { m.pitch *= 1.4f; }},
        {"low", [](Mods& m) { m.pitch *= 0.65f; }}, {"низк", [](Mods& m) { m.pitch *= 0.65f; }},
        {"heavy", [](Mods& m) { m.pitch *= 0.7f; m.length *= 1.3f; m.sub = true; }}, {"big", [](Mods& m) { m.pitch *= 0.75f; m.length *= 1.25f; m.sub = true; }},
        {"deep", [](Mods& m) { m.pitch *= 0.6f; m.sub = true; }}, {"huge", [](Mods& m) { m.pitch *= 0.6f; m.length *= 1.5f; m.sub = true; }},
        {"powerful", [](Mods& m) { m.pitch *= 0.8f; m.sub = true; }},
        {"тяжел", [](Mods& m) { m.pitch *= 0.7f; m.length *= 1.3f; m.sub = true; }}, {"больш", [](Mods& m) { m.pitch *= 0.75f; m.length *= 1.25f; m.sub = true; }},
        {"глубок", [](Mods& m) { m.pitch *= 0.6f; m.sub = true; }}, {"мощн", [](Mods& m) { m.pitch *= 0.8f; m.sub = true; }}, {"огромн", [](Mods& m) { m.pitch *= 0.6f; m.length *= 1.5f; m.sub = true; }},
        {"small", [](Mods& m) { m.pitch *= 1.3f; m.length *= 0.8f; m.volume *= 0.8f; }}, {"light", [](Mods& m) { m.pitch *= 1.25f; m.length *= 0.8f; }},
        {"tiny", [](Mods& m) { m.pitch *= 1.6f; m.length *= 0.6f; }},
        {"маленьк", [](Mods& m) { m.pitch *= 1.3f; m.length *= 0.8f; m.volume *= 0.8f; }}, {"легк", [](Mods& m) { m.pitch *= 1.25f; m.length *= 0.8f; }},
        {"крошечн", [](Mods& m) { m.pitch *= 1.6f; m.length *= 0.6f; }},
        {"soft", [](Mods& m) { m.volume *= 0.6f; m.attack *= 3; m.lowpassScale *= 0.6f; }}, {"quiet", [](Mods& m) { m.volume *= 0.5f; }},
        {"gentle", [](Mods& m) { m.volume *= 0.6f; m.attack *= 3; }},
        {"мягк", [](Mods& m) { m.volume *= 0.6f; m.attack *= 3; m.lowpassScale *= 0.6f; }}, {"тих", [](Mods& m) { m.volume *= 0.5f; }}, {"нежн", [](Mods& m) { m.volume *= 0.6f; m.attack *= 3; }},
        {"loud", [](Mods& m) { m.volume *= 1.3f; }}, {"громк", [](Mods& m) { m.volume *= 1.3f; }},
        {"retro", [](Mods& m) { m.retro = true; }}, {"8bit", [](Mods& m) { m.retro = true; }}, {"chiptune", [](Mods& m) { m.retro = true; }}, {"arcade", [](Mods& m) { m.retro = true; }},
        {"pixel", [](Mods& m) { m.retro = true; }},
        {"ретро", [](Mods& m) { m.retro = true; }}, {"8бит", [](Mods& m) { m.retro = true; }}, {"аркад", [](Mods& m) { m.retro = true; }}, {"пиксел", [](Mods& m) { m.retro = true; }},
        {"distant", [](Mods& m) { m.lowpassCap = 900; m.length *= 1.4f; m.volume *= 0.6f; }}, {"far", [](Mods& m) { m.lowpassCap = 900; m.length *= 1.4f; m.volume *= 0.6f; }},
        {"muffled", [](Mods& m) { m.lowpassCap = 700; }},
        {"далек", [](Mods& m) { m.lowpassCap = 900; m.length *= 1.4f; m.volume *= 0.6f; }}, {"издалек", [](Mods& m) { m.lowpassCap = 900; m.length *= 1.4f; m.volume *= 0.6f; }},
        {"глух", [](Mods& m) { m.lowpassCap = 700; }}, {"приглуш", [](Mods& m) { m.lowpassCap = 700; }},
        {"metal", [](Mods& m) { m.metallic = true; }}, {"metallic", [](Mods& m) { m.metallic = true; }}, {"robot", [](Mods& m) { m.metallic = true; m.retro = true; }},
        {"металл", [](Mods& m) { m.metallic = true; }}, {"железн", [](Mods& m) { m.metallic = true; }}, {"робот", [](Mods& m) { m.metallic = true; m.retro = true; }},
        {"bright", [](Mods& m) { m.lowpassScale *= 2.0f; m.pitch *= 1.1f; }}, {"sharp", [](Mods& m) { m.lowpassScale *= 2.0f; m.attack *= 0.3f; }},
        {"ярк", [](Mods& m) { m.lowpassScale *= 2.0f; m.pitch *= 1.1f; }}, {"резк", [](Mods& m) { m.lowpassScale *= 2.0f; m.attack *= 0.3f; }},
        {"dark", [](Mods& m) { m.lowpassScale *= 0.5f; m.pitch *= 0.9f; }}, {"dull", [](Mods& m) { m.lowpassScale *= 0.5f; }},
        {"темн", [](Mods& m) { m.lowpassScale *= 0.5f; m.pitch *= 0.9f; }}, {"мрачн", [](Mods& m) { m.lowpassScale *= 0.5f; m.pitch *= 0.85f; }},
        {"gravel", [](Mods& m) { m.lowpassScale *= 2.0f; }}, {"гравий", [](Mods& m) { m.lowpassScale *= 2.0f; }}, {"щебен", [](Mods& m) { m.lowpassScale *= 2.0f; }},
        {"snow", [](Mods& m) { m.lowpassCap = 900; m.volume *= 0.7f; }}, {"снег", [](Mods& m) { m.lowpassCap = 900; m.volume *= 0.7f; }},
        {"wood", [](Mods& m) { m.pitch *= 1.6f; }}, {"дерев", [](Mods& m) { m.pitch *= 1.6f; }},
        {"sci", [](Mods& m) { m.retro = false; m.metallic = true; }}, {"space", [](Mods& m) { m.metallic = true; m.length *= 1.2f; }},
        {"космич", [](Mods& m) { m.metallic = true; m.length *= 1.2f; }}, {"фантаст", [](Mods& m) { m.metallic = true; }},
    };
    return k;
}

bool startsWith(const std::string& w, const char* stem) { return w.rfind(stem, 0) == 0; }

const Archetype* archetypeByName(const std::string& name) {
    for (const auto& a : archetypes()) if (name == a.name) return &a;
    return nullptr;
}

} // namespace

std::vector<std::string> effectArchetypes() {
    std::vector<std::string> out;
    for (const auto& a : archetypes()) out.push_back(a.name);
    return out;
}

EffectRecipe describeEffect(const std::string& text, uint32_t seed, int variation, float duration) {
    EffectRecipe r;
    Mods m;
    std::vector<const Archetype*> picked;
    for (const auto& w : describeWords(text)) {
        bool used = false;
        // modifiers first: "fire" is a shot, "campfire" a fire; longest stem wins among archetypes
        const char* best = nullptr;
        size_t bestLen = 0;
        for (const auto& [stem, name] : archetypeWords())
            if (startsWith(w, stem) && std::strlen(stem) > bestLen && (std::strlen(stem) >= 3 || w == stem)) { best = name; bestLen = std::strlen(stem); }
        size_t modLen = 0;
        ModFn mod = nullptr;
        for (const auto& [stem, fn] : modifierWords())
            if (startsWith(w, stem) && std::strlen(stem) > modLen) { mod = fn; modLen = std::strlen(stem); }
        if (mod && modLen >= bestLen) { mod(m); used = true; }
        else if (best) {
            const Archetype* a = archetypeByName(best);
            if (a && std::find(picked.begin(), picked.end(), a) == picked.end() && picked.size() < 2) picked.push_back(a);
            used = true;
        }
        (used ? r.matched : r.ignored).push_back(w);
    }
    if (picked.empty()) picked.push_back(archetypeByName("blip"));
    Rng rng(hashText(text) ^ (seed * 0x9E3779B9u) ^ (uint32_t(variation) * 0x85EBCA6Bu));
    for (size_t k = 0; k < picked.size(); ++k) {
        Layers part = picked[k]->build(rng);
        const float gain = picked.size() > 1 ? (k == 0 ? 0.75f : 0.5f) : 1.0f;
        for (auto& l : part) { l.volume *= gain; r.layers.push_back(l); }
        r.loop = r.loop || picked[k]->loop;
    }
    r.archetype = picked[0]->name;
    for (size_t k = 1; k < picked.size(); ++k) r.archetype += std::string("+") + picked[k]->name;

    // modifiers
    if (m.sub) {
        float len = 0;
        for (auto& l : r.layers) len = std::max(len, l.delay + l.duration);
        r.layers.push_back(L(Wave::Sine, 70, 38, std::min(1.2f, std::max(0.2f, len)), 0.6f, std::min(1.0f, std::max(0.15f, len * 0.8f)), 0.003f));
    }
    if (m.metallic) {
        const SynthLayer& first = r.layers.front();
        auto ring = L(Wave::Sine, first.freqStart * 2.76f, first.freqEnd * 2.76f, std::max(0.15f, first.duration), 0.2f, std::max(0.1f, first.duration * 0.9f), 0.002f);
        ring.delay = first.delay;
        r.layers.push_back(ring);
    }
    for (auto& l : r.layers) {
        l.freqStart = std::clamp(l.freqStart * m.pitch, 15.0f, 16000.0f);
        l.freqEnd = std::clamp(l.freqEnd * m.pitch, 15.0f, 16000.0f);
        l.duration *= m.length;
        l.release *= m.length;
        l.delay *= m.length;
        l.attack = std::min(l.duration * 0.5f, l.attack * m.attack);
        l.volume *= m.volume;
        if (l.lowpass > 0) l.lowpass *= m.lowpassScale;
        else if (m.lowpassScale < 1) l.lowpass = 6000 * m.lowpassScale;
        if (m.lowpassCap > 0) l.lowpass = l.lowpass > 0 ? std::min(l.lowpass, m.lowpassCap) : m.lowpassCap;
        if (m.retro) {
            if (l.wave == Wave::Sine || l.wave == Wave::Triangle || l.wave == Wave::Saw) l.wave = Wave::Square;
            l.crush = 6;
            if (m.lowpassCap <= 0) l.lowpass = 0;
        }
    }
    if (duration > 0) {
        float len = 0;
        for (auto& l : r.layers) len = std::max(len, l.delay + l.duration);
        const float k = std::clamp(duration, 0.01f, 10.0f) / std::max(0.001f, len);
        for (auto& l : r.layers) { l.duration *= k; l.release *= k; l.delay *= k; l.attack = std::min(l.attack * k, l.duration * 0.5f); }
    }
    for (auto& l : r.layers) {
        l.duration = std::clamp(l.duration, 0.001f, 10.0f);
        l.delay = std::clamp(l.delay, 0.0f, 10.0f);
        l.release = std::clamp(l.release, 0.0f, l.duration);
        l.volume = std::clamp(l.volume, 0.0f, 4.0f);
    }
    // keep the summed peak in range: renderSynth clips at full scale
    float sum = 0;
    for (auto& l : r.layers) sum += l.volume;
    if (sum > 1.2f) for (auto& l : r.layers) l.volume *= 1.2f / sum;
    return r;
}

Json synthToJson(const std::vector<SynthLayer>& layers) {
    static const char* kWaves[] = {"sine", "square", "saw", "triangle", "noise"};
    Json arr = Json::array();
    for (const auto& l : layers) {
        Json o = Json::object();
        o.set("wave", Json::string(kWaves[size_t(l.wave)]));
        if (l.freqStart == l.freqEnd) o.set("freq", Json::number(double(l.freqStart), 2));
        else { Json f = Json::array(); f.push(Json::number(double(l.freqStart), 2)); f.push(Json::number(double(l.freqEnd), 2)); o.set("freq", std::move(f)); }
        o.set("duration", Json::number(double(l.duration), 4));
        o.set("attack", Json::number(double(l.attack), 4));
        o.set("release", Json::number(double(l.release), 4));
        o.set("volume", Json::number(double(l.volume), 3));
        if (l.wave == Wave::Square && l.duty != 0.5f) o.set("duty", Json::number(double(l.duty), 3));
        if (l.vibratoRate > 0) { Json v = Json::array(); v.push(Json::number(double(l.vibratoRate), 3)); v.push(Json::number(double(l.vibratoDepth), 4)); o.set("vibrato", std::move(v)); }
        if (l.lowpass > 0) o.set("lowpass", Json::number(double(l.lowpass), 1));
        if (l.crush > 0) o.set("crush", Json::number(int64_t(l.crush)));
        if (l.delay > 0) o.set("delay", Json::number(double(l.delay), 4));
        arr.push(std::move(o));
    }
    return arr;
}

} // namespace aiverse::audio::gen
