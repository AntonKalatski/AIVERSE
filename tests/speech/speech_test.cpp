// VOCE speech synthesis (Stage S1): text front end, prosody, control track and the closed-form renderer.
// Usage: aiverse_speech_tests [--wav <dir>]   (--wav writes listening samples)
#include "engine/audio/speech/Speech.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace aiverse::audio::speech;

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ_STR(a, b) do { std::string _a = (a), _b = (b); if (_a == _b) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d %s == \"%s\" (got \"%s\")\n", __FILE__, __LINE__, #a, _b.c_str(), _a.c_str()); } } while (0)

// Energy of `x` around `hz` (Goertzel), normalised by length.
static double band(const std::vector<float>& x, size_t a, size_t b, int sr, double hz) {
    double w = 2 * 3.141592653589793 * hz / sr, c = 2 * std::cos(w), s1 = 0, s2 = 0;
    for (size_t i = a; i < b; ++i) { double s = x[i] + c * s1 - s2; s2 = s1; s1 = s; }
    return (s1 * s1 + s2 * s2 - c * s1 * s2) / double(b - a);
}
static double bandSum(const std::vector<float>& x, size_t a, size_t b, int sr, double lo, double hi) {
    double e = 0;
    for (double f = lo; f <= hi; f += 50) e += band(x, a, b, sr, f);
    return e;
}
static double rms(const std::vector<float>& x, size_t a, size_t b) {
    double e = 0;
    for (size_t i = a; i < b; ++i) e += double(x[i]) * x[i];
    return b > a ? std::sqrt(e / double(b - a)) : 0;
}
// Samples of the first phone `p` in the utterance (middle 60 %).
static bool phoneRange(const SpeechAudio& s, Ph p, size_t& a, size_t& b, int nth = 0) {
    for (auto& ph : s.utterance.phones)
        if (ph.ph == p && nth-- == 0) {
            a = size_t((ph.start + 0.2f * ph.duration) * s.sampleRate);
            b = size_t((ph.start + 0.8f * ph.duration) * s.sampleRate);
            return b > a + 64 && b <= s.pcm.size();
        }
    return false;
}

static void writeWav(const std::string& path, const SpeechAudio& a) {
    auto pcm = toPcm16(a.pcm);
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    uint32_t bytes = uint32_t(pcm.size() * 2);
    std::fwrite("RIFF", 1, 4, f); u32(36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f); u32(16); u16(1); u16(1);
    u32(uint32_t(a.sampleRate)); u32(uint32_t(a.sampleRate * 2)); u16(2); u16(16); std::fwrite("data", 1, 4, f); u32(bytes);
    std::fwrite(pcm.data(), 2, pcm.size(), f);
    std::fclose(f);
}

int main(int argc, char** argv) {
    // --- Russian letter-to-sound
    CHECK_EQ_STR(transcribe("молок+о", Lang::Ru), "m ah l a k 'o");
    CHECK_EQ_STR(transcribe("молоко", Lang::Ru), "m ah l a k 'o");            // dictionary stress
    CHECK_EQ_STR(transcribe("хлеб", Lang::Ru), "x l 'e p");                    // final devoicing
    CHECK(!transcribe("auto", Lang::En).empty() && !transcribe("data", Lang::En).empty());   // rules looked past the word end (threw)
    CHECK_EQ_STR(transcribe("его", Lang::Ru), "j ih v 'o");                    // г -> в, iotated е
    CHECK_EQ_STR(transcribe("ёлка", Lang::Ru), "j 'o l k ah");                 // ё always stressed
    CHECK_EQ_STR(transcribe("сделать", Lang::Ru), "z d 'e l ah t");            // voicing before д; ть final
    CHECK_EQ_STR(transcribe("учиться", Lang::Ru), "u ch 'i ts ah");             // ться -> ца
    CHECK_EQ_STR(transcribe("жизнь", Lang::Ru), "zh 'y z n");                  // жи -> ы
    CHECK_EQ_STR(transcribe("что", Lang::Ru), "sh t 'o");
    CHECK(transcribe("в", Lang::Ru) == "f");                                   // clitic, devoiced alone
    // --- English
    CHECK_EQ_STR(transcribe("the", Lang::En), "dh ah");
    CHECK_EQ_STR(transcribe("make", Lang::En), "m 'e i k");                    // magic e
    CHECK_EQ_STR(transcribe("ship", Lang::En), "sh 'ih p");
    CHECK_EQ_STR(transcribe("night", Lang::En), "n 'a i t");
    CHECK_EQ_STR(transcribe("station", Lang::En), "s t 'e i sh ah n");
    CHECK_EQ_STR(transcribe("city", Lang::En), "s 'ih t i");
    CHECK_EQ_STR(transcribe("hello", Lang::En), "h ah l 'o u");
    // --- numbers
    CHECK_EQ_STR(numberToWords(12, Lang::Ru), "двенадцать");
    CHECK_EQ_STR(numberToWords(2021, Lang::Ru), "две тысячи двадцать один");
    CHECK_EQ_STR(numberToWords(1000000, Lang::Ru), "один миллион");
    CHECK_EQ_STR(numberToWords(342, Lang::En), "three hundred forty two");

    // --- plan: words, timing, markup, mixed languages
    Voice male;
    {
        auto u = plan("Привет, мир! Hello world.", male);
        CHECK(u.words.size() == 4);
        CHECK(u.words.size() == 4 && u.words[0].lang == Lang::Ru && u.words[2].lang == Lang::En);
        bool mono = true;
        for (size_t i = 1; i < u.words.size(); ++i) mono &= u.words[i].start >= u.words[i - 1].end - 1e-5f;
        CHECK(mono);
        CHECK(u.seconds > 1.0f && u.seconds < 4.0f);
        float t = 0;
        bool contiguous = true;
        for (auto& p : u.phones) { contiguous &= std::abs(p.start - t) < 1e-4f; t = p.start + p.duration; }
        CHECK(contiguous);
        CHECK(std::abs(t - u.seconds) < 1e-3f);
        auto slow = plan("Привет, мир! Hello world.", [] { Voice v; v.rate = 0.5f; return v; }());
        CHECK(slow.seconds > u.seconds * 1.6f);
        auto pause = plan("один [pause 500] два", male);
        auto nopause = plan("один два", male);
        CHECK(pause.seconds - nopause.seconds > 0.45f);
        auto digits = plan("Уровень 3", male);
        CHECK(digits.words.size() == 2 && digits.words[1].text == "три");
        CHECK(digits.words.size() == 2 && digits.words[1].byteBegin < digits.words[1].byteEnd);
        // question rises at the end, statement falls
        auto q = plan("Ты идёшь?", male), s = plan("Ты идёшь.", male);
        float qmax = 0, smax = 0;
        for (auto& p : q.phones) if (p.stressed) qmax = std::max(qmax, p.pitch);
        for (auto& p : s.phones) if (p.stressed) smax = std::max(smax, p.pitch);
        CHECK(qmax > smax * 1.2f);
    }

    // --- voices
    {
        Voice v;
        CHECK(voicePreset("female", v) && v.pitch > 180 && v.formantScale > 1.1f);
        CHECK(!voicePreset("nope", v));
        CHECK(validate(v).empty());
        Voice bad; bad.pitch = 5;
        CHECK(validate(bad) == "pitch");
        Voice a = varied(male, 1), b = varied(male, 2);
        CHECK(a.pitch != b.pitch && a.seed != b.seed);
        CHECK(std::abs(a.pitch / male.pitch - 1) <= 0.081f);
    }

    // --- rendering: determinism, level, formants, frication
    {
        auto a = synthesize("Привет, как дела?", male), b = synthesize("Привет, как дела?", male);
        CHECK(!a.pcm.empty() && a.pcm == b.pcm);
        Voice other = male; other.seed = 99;
        auto c = synthesize("Привет, как дела?", other);
        CHECK(c.pcm.size() == a.pcm.size() && c.pcm != a.pcm);
        float peak = 0;
        bool finite = true;
        for (float x : a.pcm) { peak = std::max(peak, std::abs(x)); finite &= std::isfinite(x); }
        CHECK(finite);
        CHECK(peak > 0.1f && peak < 1.0f);
        CHECK(std::abs(a.seconds() - a.utterance.seconds) < 0.01f);
        // first and last 40 ms are (near) silent
        CHECK(rms(a.pcm, 0, size_t(0.04 * a.sampleRate)) < 0.01);

        // vowel formants: "и" has F2 energy around 2.2 kHz, "а" / "у" do not; "а" has F1 near 700 Hz
        auto s = synthesize("ии аа уу", male);
        size_t ia = 0, ib = 0, aa = 0, ab = 0, ua = 0, ub = 0;
        CHECK(phoneRange(s, Ph::I, ia, ib) && phoneRange(s, Ph::A, aa, ab) && phoneRange(s, Ph::U, ua, ub));
        double iF2 = bandSum(s.pcm, ia, ib, s.sampleRate, 2000, 2500) / bandSum(s.pcm, ia, ib, s.sampleRate, 100, 2500);
        double aF2 = bandSum(s.pcm, aa, ab, s.sampleRate, 2000, 2500) / bandSum(s.pcm, aa, ab, s.sampleRate, 100, 2500);
        double uF2 = bandSum(s.pcm, ua, ub, s.sampleRate, 2000, 2500) / bandSum(s.pcm, ua, ub, s.sampleRate, 100, 2500);
        CHECK(iF2 > 4 * aF2 && iF2 > 4 * uF2);
        double aF1 = bandSum(s.pcm, aa, ab, s.sampleRate, 600, 850) / bandSum(s.pcm, aa, ab, s.sampleRate, 100, 2500);
        double iF1 = bandSum(s.pcm, ia, ib, s.sampleRate, 600, 850) / bandSum(s.pcm, ia, ib, s.sampleRate, 100, 2500);
        CHECK(aF1 > 3 * iF1);
        std::printf("formants: i F2 %.3f, a F2 %.3f, u F2 %.3f; a F1 %.3f, i F1 %.3f\n", iF2, aF2, uF2, aF1, iF1);

        // "с" is noise above 4 kHz, "ш" lower; voiced "з" keeps low-frequency voicing
        auto f = synthesize("асса ашша азза", male);
        size_t sa = 0, sb = 0, ha = 0, hb = 0, za = 0, zb = 0;
        CHECK(phoneRange(f, Ph::S, sa, sb) && phoneRange(f, Ph::Sh, ha, hb) && phoneRange(f, Ph::Z, za, zb));
        double sHi = bandSum(f.pcm, sa, sb, f.sampleRate, 4500, 8000) / bandSum(f.pcm, sa, sb, f.sampleRate, 1000, 8000);
        double shHi = bandSum(f.pcm, ha, hb, f.sampleRate, 4500, 8000) / bandSum(f.pcm, ha, hb, f.sampleRate, 1000, 8000);
        CHECK(sHi > 0.6 && sHi > 1.5 * shHi);
        double zLow = bandSum(f.pcm, za, zb, f.sampleRate, 100, 400), sLow = bandSum(f.pcm, sa, sb, f.sampleRate, 100, 400);
        CHECK(zLow > 5 * sLow);
        std::printf("fricatives: s hi %.3f, sh hi %.3f; z/s low %.1f\n", sHi, shHi, zLow / std::max(1e-12, sLow));

        // female preset is higher: autocorrelation pitch of a sustained vowel
        Voice fem; voicePreset("female", fem);
        auto pitchOf = [](const SpeechAudio& x) {
            size_t a0 = 0, b0 = 0;
            if (!phoneRange(x, Ph::A, a0, b0)) return 0.0;
            // smallest lag whose autocorrelation reaches 85 % of the maximum (avoids octave errors)
            std::vector<double> ac;
            int lo = x.sampleRate / 500, hi = x.sampleRate / 60;
            double bv = 0;
            for (int lag = lo; lag < hi; ++lag) {
                double c = 0;
                for (size_t i = a0; i + size_t(lag) < b0; ++i) c += double(x.pcm[i]) * x.pcm[i + size_t(lag)];
                ac.push_back(c / double(b0 - a0 - size_t(lag)));
                bv = std::max(bv, ac.back());
            }
            for (size_t k = 1; k + 1 < ac.size(); ++k)
                if (ac[k] >= 0.85 * bv && ac[k] >= ac[k - 1] && ac[k] >= ac[k + 1]) return double(x.sampleRate) / double(lo + int(k));
            return 0.0;
        };
        Voice flatM = male, flatF = fem;   // no intonation: measure the base pitch
        flatM.pitchRange = flatF.pitchRange = 0;
        double pm = pitchOf(synthesize("аа", flatM)), pf = pitchOf(synthesize("аа", flatF));
        std::printf("pitch: male %.0f Hz, female %.0f Hz\n", pm, pf);
        CHECK(pm > 80 && pm < 170 && pf > 160 && pf < 300);
    }

    // --- independent samples: rendering a slice equals the same samples of the whole render
    {
        Voice v; voicePreset("child", v);
        auto u = plan("Сорок четыре", v);
        auto t = controls(u, v);
        std::vector<float> whole(t.samples), part(1000);
        render(t, whole);
        render(t, part, 5000);
        bool same = true;
        for (size_t i = 0; i < part.size(); ++i) same &= part[i] == whole[5000 + i];
        CHECK(same);
        CHECK(t.frames() * size_t(t.frameSamples) >= t.samples);
        bool wrapped = true;
        for (float p : t.phase0) wrapped &= p >= 0 && p < 6.2832f;
        CHECK(wrapped);
    }

    // --- visemes: lips close on м/п/б, open on а, keys are time-ordered and end silent
    {
        auto a = synthesize("мама папа", male);
        bool mbp = false, aa = false, ordered = true;
        for (size_t i = 0; i < a.visemes.size(); ++i) {
            mbp |= a.visemes[i].viseme == Viseme::Mbp;
            aa |= a.visemes[i].viseme == Viseme::Aa;
            if (i) ordered &= a.visemes[i].time >= a.visemes[i - 1].time;
        }
        CHECK(mbp && aa && ordered);
        CHECK(a.visemes.back().viseme == Viseme::Silence);
        // at the middle of the first "м" the lips are closed
        float tm = 0;
        for (auto& p : a.utterance.phones) if (p.ph == Ph::M) { tm = p.start + 0.3f * p.duration; break; }
        auto w = sampleVisemes(a.visemes, tm);
        CHECK(w[size_t(Viseme::Mbp)] > 0.6f);
        float sum = 0;
        for (float x : w) sum += x;
        CHECK(std::abs(sum - 1) < 1e-4f);
    }

    // --- listening samples
    for (int i = 1; i + 1 < argc; ++i)
        if (!std::strcmp(argv[i], "--wav")) {
            std::string dir = argv[i + 1];
            struct S { const char* file; const char* preset; const char* text; };
            const S samples[] = {
                {"ru-male.wav", "male", "Привет, путник! Добро пожаловать в наш город. Сегодня на рынке двенадцать торговцев."},
                {"ru-female.wav", "female", "Осторожно, впереди враги. Ты готов идти дальше?"},
                {"ru-child.wav", "child", "Мама, смотри! Там большая собака."},
                {"ru-elder.wav", "elder", "Давным-давно, когда горы были молодыми, здесь жили великаны."},
                {"ru-robot.wav", "robot", "Система готова. Уровень заряда девяносто процентов."},
                {"en-male.wav", "male", "Hello traveler! Welcome to our city. There are twelve merchants at the market today."},
                {"en-female.wav", "female", "Careful, enemies ahead. Are you ready to go on?"},
                {"en-giant.wav", "giant", "Who dares to enter my cave?"},
                {"ui-menu-ru.wav", "female", "Меню. Новая игра, кнопка. Настройки, кнопка. Громкость, восемьдесят."},
            };
            for (auto& s : samples) {
                Voice v; voicePreset(s.preset, v);
                writeWav(dir + "/" + s.file, synthesize(s.text, v));
            }
            std::printf("wrote listening samples to the given directory\n");
        }

    std::printf("speech tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
