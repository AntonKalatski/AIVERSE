// VOCE text front end: UTF-8 tokens, numbers as words, Russian and English letter-to-phoneme rules with stress,
// then prosody (durations, intonation, pauses) for plan(). See Speech.h.
// GPU-TWIN: exempt — text front end: sequential, branchy rules over a few hundred characters per line (control path,
// microseconds per line); catalog audio.speech_text, reason in docs/compute-gpu.md (Speech synthesis).
#include "Speech.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <unordered_map>

namespace aiverse::audio::speech {
namespace {

constexpr const char* kNames[kPhonemes] = {
    "_", "a", "e", "i", "o", "u", "y", "ae", "ah", "er", "ih", "uh", "aw",
    "j", "w", "l", "r", "rr", "m", "n", "ng",
    "p", "b", "t", "d", "k", "g",
    "f", "v", "s", "z", "sh", "zh", "h", "x", "th", "dh",
    "ch", "ts", "dj"};

bool phFromName(std::string_view s, Ph& out) {
    for (int i = 0; i < kPhonemes; ++i)
        if (s == kNames[i]) { out = Ph(i); return true; }
    return false;
}

// ---------------------------------------------------------------------------------------------- UTF-8
std::u32string decode(std::string_view s, std::vector<uint32_t>* offsets = nullptr) {
    std::u32string out;
    for (size_t i = 0; i < s.size();) {
        auto c = (unsigned char)s[i];
        char32_t cp = c;
        size_t n = 1;
        if (c >= 0xF0 && i + 3 < s.size()) { cp = char32_t(c & 7) << 18 | char32_t(s[i + 1] & 63) << 12 | char32_t(s[i + 2] & 63) << 6 | char32_t(s[i + 3] & 63); n = 4; }
        else if (c >= 0xE0 && i + 2 < s.size()) { cp = char32_t(c & 15) << 12 | char32_t(s[i + 1] & 63) << 6 | char32_t(s[i + 2] & 63); n = 3; }
        else if (c >= 0xC0 && i + 1 < s.size()) { cp = char32_t(c & 31) << 6 | char32_t(s[i + 1] & 63); n = 2; }
        if (offsets) offsets->push_back(uint32_t(i));
        out.push_back(cp);
        i += n;
    }
    if (offsets) offsets->push_back(uint32_t(s.size()));
    return out;
}
void encode(char32_t cp, std::string& out) {
    if (cp < 0x80) out += char(cp);
    else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 63)); out += char(0x80 | (cp & 63)); }
    else { out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 63)); out += char(0x80 | ((cp >> 6) & 63)); out += char(0x80 | (cp & 63)); }
}
std::string encode(const std::u32string& s) { std::string o; for (auto c : s) encode(c, o); return o; }

char32_t lower(char32_t c) {
    if (c >= U'A' && c <= U'Z') return c + 32;
    if (c >= 0x410 && c <= 0x42F) return c + 0x20;
    if (c == 0x401) return 0x451;
    return c;
}
bool cyr(char32_t c) { c = lower(c); return (c >= 0x430 && c <= 0x44F) || c == 0x451; }
bool lat(char32_t c) { c = lower(c); return c >= U'a' && c <= U'z'; }
bool digit(char32_t c) { return c >= U'0' && c <= U'9'; }

// ---------------------------------------------------------------------------------------------- numbers
const char* kRuOnes[] = {"ноль", "один", "два", "три", "четыре", "пять", "шесть", "семь", "восемь", "девять", "десять",
    "одиннадцать", "двенадцать", "тринадцать", "четырнадцать", "пятнадцать", "шестнадцать", "семнадцать", "восемнадцать", "девятнадцать"};
const char* kRuTens[] = {"", "", "двадцать", "тридцать", "сорок", "пятьдесят", "шестьдесят", "семьдесят", "восемьдесят", "девяносто"};
const char* kRuHundreds[] = {"", "сто", "двести", "триста", "четыреста", "пятьсот", "шестьсот", "семьсот", "восемьсот", "девятьсот"};
const char* kEnOnes[] = {"zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten",
    "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen"};
const char* kEnTens[] = {"", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"};

void ruBelow1000(unsigned n, bool feminine, std::string& out) {
    auto add = [&](const char* w) { if (!out.empty()) out += ' '; out += w; };
    if (n >= 100) { add(kRuHundreds[n / 100]); n %= 100; }
    if (n >= 20) { add(kRuTens[n / 10]); n %= 10; if (n == 0) return; }
    if (n == 0) return;
    if (feminine && n == 1) add("одна");
    else if (feminine && n == 2) add("две");
    else add(kRuOnes[n]);
}
const char* ruPlural(unsigned n, const char* one, const char* few, const char* many) {
    unsigned d = n % 100;
    if (d >= 11 && d <= 14) return many;
    switch (n % 10) { case 1: return one; case 2: case 3: case 4: return few; default: return many; }
}
void enBelow1000(unsigned n, std::string& out) {
    auto add = [&](const char* w) { if (!out.empty()) out += ' '; out += w; };
    if (n >= 100) { add(kEnOnes[n / 100]); add("hundred"); n %= 100; }
    if (n >= 20) { add(kEnTens[n / 10]); n %= 10; if (n == 0) return; }
    if (n == 0) return;
    add(kEnOnes[n]);
}

// ---------------------------------------------------------------------------------------------- word phones
struct WPhone { Ph ph; bool stressed = false, soft = false; float len = 1; };

bool obstruentVoiced(Ph p, Ph& pair) {
    switch (p) {
    case Ph::B: pair = Ph::P; return true; case Ph::V: pair = Ph::F; return true; case Ph::G: pair = Ph::K; return true;
    case Ph::D: pair = Ph::T; return true; case Ph::Z: pair = Ph::S; return true; case Ph::Zh: pair = Ph::Sh; return true;
    default: return false;
    }
}
bool obstruentVoiceless(Ph p, Ph& pair) {
    switch (p) {
    case Ph::P: pair = Ph::B; return true; case Ph::F: pair = Ph::V; return true; case Ph::K: pair = Ph::G; return true;
    case Ph::T: pair = Ph::D; return true; case Ph::S: pair = Ph::Z; return true; case Ph::Sh: pair = Ph::Zh; return true;
    default: return false;
    }
}
bool voicelessAny(Ph p) { Ph x; return obstruentVoiceless(p, x) || p == Ph::X || p == Ph::Ts || p == Ph::Ch || p == Ph::H; }

// ---- Russian
bool ruVowel(char32_t c) { return c == U'а' || c == U'е' || c == U'ё' || c == U'и' || c == U'о' || c == U'у' || c == U'ы' || c == U'э' || c == U'ю' || c == U'я'; }

// Stress (0-based vowel index) of common words; the rest falls back to the penultimate vowel.
const std::unordered_map<std::string, int>& ruStressDict() {
    static const std::unordered_map<std::string, int> d = {
        {"привет", 1}, {"дела", 1}, {"хорошо", 2}, {"спасибо", 1}, {"пожалуйста", 1}, {"здравствуйте", 0}, {"сейчас", 1},
        {"человек", 2}, {"время", 0}, {"город", 0}, {"работа", 1}, {"вода", 1}, {"голова", 2}, {"молоко", 2}, {"игра", 1},
        {"меню", 1}, {"настройки", 1}, {"начать", 1}, {"выход", 0}, {"продолжить", 1}, {"громкость", 0}, {"назад", 1},
        {"уровень", 0}, {"новая", 0}, {"игру", 1}, {"сохранить", 2}, {"загрузить", 2}, {"тебя", 1}, {"меня", 1}, {"его", 1},
        {"она", 1}, {"оно", 1}, {"они", 1}, {"было", 0}, {"была", 1}, {"можно", 0}, {"нужно", 0}, {"только", 0}, {"очень", 0},
        {"тоже", 0}, {"потом", 1}, {"сегодня", 1}, {"завтра", 0}, {"вчера", 1}, {"скоро", 0}, {"давай", 1}, {"иди", 1},
        {"сюда", 1}, {"туда", 1}, {"куда", 1}, {"когда", 1}, {"почему", 2}, {"зачем", 1}, {"конечно", 1}, {"может", 0},
        {"знаю", 0}, {"говорить", 3}, {"говорю", 2}, {"слушай", 0}, {"смотри", 1}, {"помощь", 0}, {"помоги", 2},
        {"опасно", 1}, {"враги", 1}, {"вперёд", 1}, {"готово", 1}, {"задание", 1}, {"золото", 0}, {"деньги", 0},
        {"солнце", 0}, {"сердце", 0}, {"чтобы", 0}, {"что", 0}, {"этот", 0}, {"эта", 0}, {"это", 0}, {"здесь", 0},
        {"там", 0}, {"добрый", 0}, {"день", 0}, {"утро", 0}, {"вечер", 0}, {"друг", 0}, {"друзья", 1}, {"мама", 0},
        {"папа", 0}, {"окно", 1}, {"дорога", 1}, {"сказать", 1}, {"скажи", 1}, {"пойдём", 1}, {"пора", 1}, {"нет", 0},
        {"да", 0}, {"озвучка", 1}, {"интерфейса", 2}, {"голос", 0}, {"голоса", 2}, {"персонаж", 2}, {"синтез", 1},
        {"речи", 0}, {"кнопка", 0}, {"выбрать", 0}, {"включено", 2}, {"выключено", 0}, {"громче", 0}, {"тише", 0}};
    return d;
}
bool ruClitic(const std::u32string& w) {
    static const char* k[] = {"и", "в", "во", "не", "ни", "на", "с", "со", "к", "ко", "по", "за", "но", "а", "о", "об", "у", "из",
        "от", "до", "бы", "же", "ли", "то", "под", "над", "без", "для", "при", "про", "через"};
    auto s = encode(w);
    for (auto* c : k) if (s == c) return true;
    return false;
}

void replaceAll(std::u32string& s, const std::u32string& from, const std::u32string& to) {
    for (size_t p = 0; (p = s.find(from, p)) != std::u32string::npos; p += to.size()) s.replace(p, from.size(), to);
}

std::vector<WPhone> ruWord(std::u32string w) {
    // stress marker
    int stressV = -1, vi = 0;
    std::u32string letters;
    for (size_t i = 0; i < w.size(); ++i) {
        if (w[i] == U'+') { stressV = vi; continue; }
        char32_t c = lower(w[i]);
        if (ruVowel(c)) ++vi;
        if (c == U'ъ' || c == U'ь' || cyr(c)) letters.push_back(c);
    }
    int vowels = vi;
    if (stressV < 0) for (int i = 0, v = 0; i < int(letters.size()); ++i) if (ruVowel(letters[i])) { if (letters[i] == U'ё') stressV = v; ++v; }
    bool clitic = ruClitic(letters);
    if (stressV < 0 && !clitic) {
        auto it = ruStressDict().find(encode(letters));
        stressV = it != ruStressDict().end() ? it->second : (vowels >= 2 ? vowels - 2 : 0);
    }
    if (clitic) stressV = -1;
    // pronunciation exceptions (vowel count unchanged, so stressV stays valid)
    std::u32string s = letters;
    static const std::pair<std::u32string, std::u32string> kRep[] = {
        {U"ться", U"ца"}, {U"тся", U"ца"}, {U"здравствуй", U"здраствуй"}, {U"солнц", U"сонц"}, {U"сердц", U"серц"},
        {U"чтобы", U"штобы"}, {U"конечно", U"конешно"}, {U"скучно", U"скушно"}, {U"сегодня", U"севодня"}};
    for (auto& r : kRep) replaceAll(s, r.first, r.second);
    if (s == U"что") s = U"што";
    if (s.size() >= 3 && (s.ends_with(U"ого") || s.ends_with(U"его")) && s != U"много" && s != U"дорого" && s != U"строго" && s != U"убого")
        s[s.size() - 2] = U'в';

    std::vector<WPhone> out;
    auto consonant = [](char32_t c, Ph& p) {
        switch (c) {
        case U'б': p = Ph::B; return true; case U'в': p = Ph::V; return true; case U'г': p = Ph::G; return true; case U'д': p = Ph::D; return true;
        case U'ж': p = Ph::Zh; return true; case U'з': p = Ph::Z; return true; case U'й': p = Ph::J; return true; case U'к': p = Ph::K; return true;
        case U'л': p = Ph::L; return true; case U'м': p = Ph::M; return true; case U'н': p = Ph::N; return true; case U'п': p = Ph::P; return true;
        case U'р': p = Ph::Rr; return true; case U'с': p = Ph::S; return true; case U'т': p = Ph::T; return true; case U'ф': p = Ph::F; return true;
        case U'х': p = Ph::X; return true; case U'ц': p = Ph::Ts; return true; case U'ч': p = Ph::Ch; return true; case U'ш': p = Ph::Sh; return true;
        case U'щ': p = Ph::Sh; return true;
        default: return false;
        }
    };
    int v = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        char32_t c = s[i];
        char32_t next = i + 1 < s.size() ? s[i + 1] : 0;
        Ph p;
        if (consonant(c, p)) {
            WPhone wp{p};
            bool alwaysHard = c == U'ж' || c == U'ш' || c == U'ц';
            if (c == U'ч' || c == U'щ' || c == U'й') wp.soft = true;
            else if (!alwaysHard && (next == U'е' || next == U'ё' || next == U'ю' || next == U'я' || next == U'и' || next == U'ь')) wp.soft = true;
            if (c == U'щ') wp.len = 1.5f;
            // double consonant -> one longer phone
            if (!out.empty() && out.back().ph == p && i > 0 && s[i - 1] == c) { out.back().len += 0.5f; out.back().soft = wp.soft; continue; }
            out.push_back(wp);
            continue;
        }
        if (!ruVowel(c)) continue;   // ь ъ handled through context
        bool stressed = v == stressV;
        bool preStress = stressV >= 0 && v == stressV - 1;
        bool wordStart = out.empty();
        char32_t prev = i > 0 ? s[i - 1] : 0;
        bool iotated = c == U'е' || c == U'ё' || c == U'ю' || c == U'я';
        bool afterVowelOrSign = i == 0 || ruVowel(prev) || prev == U'ь' || prev == U'ъ';
        bool prevHardHush = prev == U'ж' || prev == U'ш' || prev == U'ц';
        if (iotated && afterVowelOrSign) out.push_back({Ph::J, false, true});
        bool softBefore = !out.empty() && out.back().soft;
        Ph ph = Ph::A;
        switch (c) {
        case U'а': case U'я': ph = Ph::A; break;
        case U'о': case U'ё': ph = Ph::O; break;
        case U'у': case U'ю': ph = Ph::U; break;
        case U'ы': ph = Ph::Y; break;
        case U'и': ph = prevHardHush ? Ph::Y : Ph::I; break;
        case U'э': case U'е': ph = (c == U'е' && prevHardHush) ? Ph::Y : Ph::E; break;
        default: break;
        }
        if (c == U'е' && prevHardHush && stressed) ph = Ph::E;
        if (!stressed) {
            if (ph == Ph::O || (ph == Ph::A && !softBefore)) ph = (preStress || wordStart) ? Ph::A : Ph::Ah;
            else if ((ph == Ph::E || ph == Ph::A) && softBefore) ph = Ph::Ih;
            else if (ph == Ph::E) ph = Ph::Ih;
        }
        out.push_back({ph, stressed, false, stressed ? 1.f : 0.8f});
        ++v;
    }
    // voicing: final devoicing, then regressive assimilation right to left
    for (int i = int(out.size()) - 1; i >= 0; --i) {
        Ph pair;
        bool last = i == int(out.size()) - 1;
        Ph next = last ? Ph::Sil : out[size_t(i) + 1].ph;
        if (obstruentVoiced(out[size_t(i)].ph, pair) && (last || voicelessAny(next))) out[size_t(i)].ph = pair;
        else if (!last && obstruentVoiceless(out[size_t(i)].ph, pair)) {
            Ph vp;
            if (obstruentVoiced(next, vp) && next != Ph::V) out[size_t(i)].ph = pair;
        }
    }
    return out;
}

// ---- English
const std::unordered_map<std::string, const char*>& enLexicon() {
    static const std::unordered_map<std::string, const char*> d = {
        {"the", "dh ah"}, {"a", "ah"}, {"an", "ah n"}, {"of", "ah v"}, {"to", "t u"}, {"and", "ae n d"}, {"in", "ih n"},
        {"is", "ih z"}, {"it", "ih t"}, {"you", "j u"}, {"your", "j aw r"}, {"was", "w ah z"}, {"are", "a r"}, {"were", "w er"},
        {"one", "w ah n"}, {"two", "t u"}, {"said", "s e d"}, {"says", "s e z"}, {"have", "h ae v"}, {"has", "h ae z"},
        {"do", "d u"}, {"does", "d ah z"}, {"done", "d ah n"}, {"what", "w ah t"}, {"where", "w e r"}, {"there", "dh e r"},
        {"their", "dh e r"}, {"they", "dh e i"}, {"this", "dh ih s"}, {"that", "dh ae t"}, {"these", "dh i z"},
        {"those", "dh o u z"}, {"then", "dh e n"}, {"than", "dh ae n"}, {"them", "dh e m"}, {"with", "w ih dh"},
        {"from", "f r ah m"}, {"some", "s ah m"}, {"come", "k ah m"}, {"give", "g ih v"}, {"live", "l ih v"},
        {"move", "m u v"}, {"love", "l ah v"}, {"gone", "g aw n"}, {"any", "'e n i"}, {"many", "m 'e n i"},
        {"people", "p 'i p ah l"}, {"water", "w 'aw t er"}, {"hello", "h ah l 'o u"}, {"okay", "o u k 'e i"},
        {"menu", "m 'e n j u"}, {"settings", "s 'e t ih ng z"}, {"options", "'a p sh ah n z"},
        {"continue", "k ah n t 'ih n j u"}, {"i", "a i"}, {"be", "b i"}, {"he", "h i"}, {"me", "m i"}, {"we", "w i"},
        {"she", "sh i"}, {"good", "g uh d"}, {"book", "b uh k"}, {"look", "l uh k"}, {"took", "t uh k"}, {"foot", "f uh t"},
        {"how", "h a u"}, {"now", "n a u"}, {"who", "h u"}, {"could", "k uh d"}, {"would", "w uh d"}, {"should", "sh uh d"},
        {"eye", "a i"}, {"great", "g r e i t"}, {"friend", "f r e n d"}, {"again", "ah g 'e n"}, {"been", "b ih n"},
        {"or", "aw r"}, {"for", "f aw r"}, {"by", "b a i"}, {"my", "m a i"}, {"so", "s o u"}, {"no", "n o u"},
        {"go", "g o u"}, {"get", "g e t"}, {"yes", "j e s"}, {"enemy", "'e n ah m i"}, {"enemies", "'e n ah m i z"},
        {"voice", "v aw i s"}, {"quit", "k w ih t"}, {"level", "l 'e v ah l"}, {"player", "p l 'e i er"},
        {"volume", "v 'a l j u m"}, {"speech", "s p i ch"}, {"character", "k 'ae r ih k t er"}, {"welcome", "w 'e l k ah m"},
        {"traveler", "t r 'ae v ah l er"}, {"there's", "dh e r z"}, {"it's", "ih t s"}, {"don't", "d o u n t"},
        {"can't", "k ae n t"}, {"i'm", "a i m"}, {"you're", "j aw r"}, {"we're", "w ih r"}, {"world", "w er l d"},
        {"button", "b 'ah t ah n"}, {"selected", "s ih l 'e k t ih d"}, {"back", "b ae k"}, {"new", "n u"},
        {"game", "g e i m"}, {"save", "s e i v"}, {"load", "l o u d"}, {"start", "s t a r t"}, {"music", "m j 'u z ih k"}};
    return d;
}
bool enFunction(const std::string& w) {
    static const char* k[] = {"the", "a", "an", "of", "to", "and", "in", "is", "it", "as", "at", "by", "for", "from", "or", "but",
        "if", "on", "with", "was", "are", "be", "he", "she", "we", "you", "they", "i", "his", "her", "its", "our", "their",
        "that", "this", "than", "then", "my", "me", "him", "them", "us", "your", "were", "has", "have", "do", "does", "can"};
    for (auto* c : k) if (w == c) return true;
    return false;
}
bool enV(char c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y'; }

std::vector<WPhone> parsePhoneString(const char* s) {
    std::vector<WPhone> out;
    std::string_view v(s);
    bool any = false;
    for (size_t i = 0; i < v.size();) {
        while (i < v.size() && v[i] == ' ') ++i;
        size_t j = i;
        while (j < v.size() && v[j] != ' ') ++j;
        if (j > i) {
            auto tok = v.substr(i, j - i);
            bool st = tok[0] == '\'';
            if (st) tok.remove_prefix(1);
            Ph p;
            if (phFromName(tok, p)) { out.push_back({p, st}); any |= st; }
        }
        i = j;
    }
    if (!any) for (auto& p : out) if (isVowel(p.ph)) { p.stressed = true; break; }
    return out;
}

std::vector<WPhone> enRules(const std::string& w, int stressSyl) {
    std::vector<WPhone> out;
    const size_t n = w.size();
    auto at = [&](size_t i) { return i < n ? w[i] : '\0'; };
    auto starts = [&](size_t i, const char* p) { return i <= n && w.compare(i, std::strlen(p), p) == 0; };   // i can pass the end
    auto push = [&](std::initializer_list<Ph> ps) { for (auto p : ps) out.push_back({p}); };
    auto pushV = [&](std::initializer_list<Ph> ps) { bool first = true; for (auto p : ps) { out.push_back({p}); out.back().len = ps.size() > 1 ? (first ? 0.75f : 0.55f) : 1.f; first = false; } };
    // final silent e: vowel + consonant(s) + e at the end ("make", "these"); also +es / +ed
    auto magicE = [&](size_t i) {
        size_t j = i + 1;
        if (j >= n || enV(at(j)) || at(j) == 'r' || at(j) == 'w') return false;
        size_t k = j + 1;
        if (k < n && at(k) == 'e' && (k + 1 == n || ((at(k + 1) == 's' || at(k + 1) == 'd') && k + 2 == n))) return true;
        return false;
    };
    for (size_t i = 0; i < n;) {
        char c = w[i];
        if (i == 0 && (starts(0, "kn") || starts(0, "gn"))) { push({Ph::N}); i = 2; continue; }
        if (i == 0 && starts(0, "wr")) { push({Ph::R}); i = 2; continue; }
        if (i == 0 && starts(0, "ps")) { push({Ph::S}); i = 2; continue; }
        if (starts(i, "tion")) { push({Ph::Sh, Ph::Ah, Ph::N}); i += 4; continue; }
        if (starts(i, "sion")) { push({i > 0 && enV(at(i - 1)) ? Ph::Zh : Ph::Sh, Ph::Ah, Ph::N}); i += 4; continue; }
        if (starts(i, "ture")) { push({Ph::Ch, Ph::Er}); i += 4; continue; }
        if (starts(i, "ought")) { push({Ph::Aw, Ph::T}); i += 5; continue; }
        if (starts(i, "igh")) { pushV({Ph::A, Ph::I}); i += 3; continue; }
        if (starts(i, "ough")) { pushV({Ph::O, Ph::U}); i += 4; continue; }
        if (i + 2 == n && starts(i, "le") && i > 0 && !enV(at(i - 1))) { push({Ph::Ah, Ph::L}); i += 2; continue; }
        if (i + 2 == n && starts(i, "ed") && i > 1) {
            char p = at(i - 1);
            if (p == 't' || p == 'd') push({Ph::Ih, Ph::D});
            else if (p == 'p' || p == 'k' || p == 's' || p == 'f' || p == 'x' || (p == 'h' && (at(i - 2) == 's' || at(i - 2) == 'c'))) push({Ph::T});
            else push({Ph::D});
            i += 2; continue;
        }
        if (starts(i, "th")) { push({Ph::Th}); i += 2; continue; }
        if (starts(i, "sh")) { push({Ph::Sh}); i += 2; continue; }
        if (starts(i, "tch")) { push({Ph::Ch}); i += 3; continue; }
        if (starts(i, "ch")) { push({Ph::Ch}); i += 2; continue; }
        if (starts(i, "ph")) { push({Ph::F}); i += 2; continue; }
        if (starts(i, "wh")) { push({Ph::W}); i += 2; continue; }
        if (starts(i, "ck")) { push({Ph::K}); i += 2; continue; }
        if (starts(i, "dg")) { push({Ph::Dj}); i += 2; continue; }
        if (starts(i, "qu")) { push({Ph::K, Ph::W}); i += 2; continue; }
        if (starts(i, "nk")) { push({Ph::Ng, Ph::K}); i += 2; continue; }
        if (starts(i, "ng") && (i + 2 == n || !enV(at(i + 2)))) { push({Ph::Ng}); i += 2; continue; }
        if (starts(i, "gh")) { if (i == 0) push({Ph::G}); i += 2; continue; }
        // r-coloured vowels
        if (starts(i, "air") || (starts(i, "are") && i + 3 == n)) { pushV({Ph::E, Ph::R}); i += 3; continue; }
        if (starts(i, "ear") || starts(i, "eer")) { pushV({Ph::I, Ph::R}); i += 3; continue; }
        if (starts(i, "ar") && !enV(at(i + 2))) { pushV({Ph::A, Ph::R}); i += 2; continue; }
        if (starts(i, "or") && !enV(at(i + 2))) { pushV({Ph::Aw, Ph::R}); i += 2; continue; }
        if ((starts(i, "er") || starts(i, "ir") || starts(i, "ur")) && !enV(at(i + 2))) { push({Ph::Er}); i += 2; continue; }
        // vowel teams
        if (starts(i, "ee") || starts(i, "ea")) { push({Ph::I}); i += 2; continue; }
        if (starts(i, "oo")) { push({Ph::U}); i += 2; continue; }
        if (starts(i, "ou")) { pushV({Ph::A, Ph::U}); i += 2; continue; }
        if (starts(i, "ow")) { if (i + 2 == n) pushV({Ph::O, Ph::U}); else pushV({Ph::A, Ph::U}); i += 2; continue; }
        if (starts(i, "ai") || starts(i, "ay")) { pushV({Ph::E, Ph::I}); i += 2; continue; }
        if (starts(i, "oa")) { pushV({Ph::O, Ph::U}); i += 2; continue; }
        if (starts(i, "oi") || starts(i, "oy")) { pushV({Ph::Aw, Ph::I}); i += 2; continue; }
        if (starts(i, "au") || starts(i, "aw")) { push({Ph::Aw}); i += 2; continue; }
        if (starts(i, "ie")) { if (i + 2 == n) pushV({Ph::A, Ph::I}); else push({Ph::I}); i += 2; continue; }
        if (starts(i, "ue") || starts(i, "ew")) { push({Ph::U}); i += 2; continue; }
        if (starts(i, "ei") || starts(i, "ey")) { if (i + 2 == n) push({Ph::I}); else pushV({Ph::E, Ph::I}); i += 2; continue; }
        if (c == 'e' && i + 1 == n && !out.empty()) { ++i; continue; }   // silent final e
        if (c == 'e' && i + 2 == n && (at(i + 1) == 's' || at(i + 1) == 'd') && i > 1 && !enV(at(i - 1))) {
            char p = at(i - 1);
            if (at(i + 1) == 's' && (p == 's' || p == 'z' || p == 'x' || p == 'g')) { push({Ph::Ih, Ph::Z}); i += 2; continue; }
            ++i; continue;   // "makes" / "moved": e silent, s / d follow
        }
        if (enV(c) && c != 'y') {
            bool longV = magicE(i) || (i + 1 == n && n <= 3) || starts(i + 2, "ion") || starts(i + 2, "ia");
            switch (c) {
            case 'a': if (longV) pushV({Ph::E, Ph::I}); else out.push_back({Ph::Ae}); break;
            case 'e': out.push_back({longV ? Ph::I : Ph::E}); break;
            case 'i': if (longV) pushV({Ph::A, Ph::I}); else out.push_back({Ph::Ih}); break;
            case 'o': if (longV) pushV({Ph::O, Ph::U}); else out.push_back({Ph::A}); break;
            case 'u': if (longV) { out.push_back({Ph::J}); out.push_back({Ph::U}); } else out.push_back({Ph::Ah}); break;
            }
            ++i; continue;
        }
        if (c == 'y') {
            if (i == 0) push({Ph::J});
            else if (i + 1 == n) { bool other = false; for (size_t k = 0; k + 1 < n; ++k) other |= enV(w[k]) && w[k] != 'y'; if (other && n > 3) push({Ph::I}); else pushV({Ph::A, Ph::I}); }
            else push({Ph::Ih});
            ++i; continue;
        }
        if (i > 0 && c == w[i - 1]) { ++i; continue; }   // doubled consonant
        switch (c) {
        case 'b': push({Ph::B}); break; case 'd': push({Ph::D}); break; case 'f': push({Ph::F}); break;
        case 'h': push({Ph::H}); break; case 'j': push({Ph::Dj}); break; case 'k': push({Ph::K}); break;
        case 'l': push({Ph::L}); break; case 'm': push({Ph::M}); break; case 'n': push({Ph::N}); break;
        case 'p': push({Ph::P}); break; case 'r': push({Ph::R}); break; case 't': push({Ph::T}); break;
        case 'v': push({Ph::V}); break; case 'w': push({Ph::W}); break; case 'z': push({Ph::Z}); break;
        case 'x': push({Ph::K, Ph::S}); break;
        case 'c': { char nx = at(i + 1); push({nx == 'e' || nx == 'i' || nx == 'y' ? Ph::S : Ph::K}); break; }
        case 'g': { char nx = at(i + 1); push({(nx == 'e' || nx == 'i' || nx == 'y') && i + 2 < n ? Ph::Dj : Ph::G}); break; }
        case 's': {
            bool between = i > 0 && enV(at(i - 1)) && enV(at(i + 1));
            bool finalVoiced = i + 1 == n && i > 0 && !out.empty() && !voicelessAny(out.back().ph);
            push({between || finalVoiced ? Ph::Z : Ph::S});
            break;
        }
        default: break;
        }
        ++i;
    }
    // stress: syllable index (vowel nuclei; a diphthong counts once), unstressed short vowels reduce to schwa
    std::vector<size_t> nuclei;
    for (size_t i = 0; i < out.size(); ++i)
        if (isVowel(out[i].ph) && !(i > 0 && isVowel(out[i - 1].ph) && out[i].len < 0.7f)) nuclei.push_back(i);
    if (nuclei.empty()) return out;
    int s = std::clamp(stressSyl, 0, int(nuclei.size()) - 1);
    for (size_t k = 0; k < nuclei.size(); ++k) {
        auto& p = out[nuclei[k]];
        if (int(k) == s) { p.stressed = true; continue; }
        if (nuclei.size() > 1 && (p.ph == Ph::Ae || p.ph == Ph::E || p.ph == Ph::A || p.ph == Ph::Ah) && !(nuclei[k] + 1 < out.size() && isVowel(out[nuclei[k] + 1].ph)))
            p.ph = Ph::Ah, p.len = 0.7f;
    }
    return out;
}

std::vector<WPhone> enWord(const std::string& raw) {
    std::string w;
    int stressV = -1, vi = 0;
    for (char ch : raw) {
        if (ch == '+') { stressV = vi; continue; }
        char c = char(std::tolower((unsigned char)ch));
        if ((c >= 'a' && c <= 'z') || c == '\'') { if (enV(c)) ++vi; w += c; }
    }
    if (auto it = enLexicon().find(w); it != enLexicon().end()) {
        auto ps = parsePhoneString(it->second);
        if (enFunction(w)) for (auto& p : ps) p.stressed = false;
        return ps;
    }
    std::string bare;
    for (char c : w) if (c != '\'') bare += c;
    // stress heuristic: unstressable prefixes push it to the second syllable
    int syl = 0;
    static const char* kPrefix[] = {"a", "be", "de", "re", "un", "pre", "con", "com", "ex", "in", "pro", "dis", "mis", "for"};
    if (vi >= 2) for (auto* p : kPrefix) if (bare.rfind(p, 0) == 0 && bare.size() > std::strlen(p) + 2) { syl = 1; break; }
    if (bare.size() > 4 && (bare.ends_with("tion") || bare.ends_with("sion"))) syl = 1 << 20;   // penultimate, clamped below
    auto ps = enRules(bare, syl);
    if (syl == (1 << 20)) {   // recompute: penultimate nucleus
        int nuc = 0;
        for (size_t i = 0; i < ps.size(); ++i) if (isVowel(ps[i].ph) && ps[i].len >= 0.7f) ++nuc;
        ps = enRules(bare, std::max(0, nuc - 2));
    }
    if (stressV >= 0) ps = enRules(bare, stressV);
    if (enFunction(bare)) for (auto& p : ps) p.stressed = false;
    return ps;
}

std::vector<WPhone> wordPhones(const std::u32string& w, Lang lang) {
    if (lang == Lang::Ru) return ruWord(w);
    return enWord(encode(w));
}

// ---------------------------------------------------------------------------------------------- acoustics for timing
float baseDuration(Ph p, bool stressed) {
    switch (p) {
    case Ph::Sil: return 0.1f;
    case Ph::A: case Ph::E: case Ph::I: case Ph::O: case Ph::U: case Ph::Y: case Ph::Ae: case Ph::Aw: case Ph::Er:
        return stressed ? 0.135f : 0.08f;
    case Ph::Ah: case Ph::Ih: case Ph::Uh: return stressed ? 0.11f : 0.055f;
    case Ph::J: case Ph::W: return 0.055f;
    case Ph::L: case Ph::R: return 0.06f;
    case Ph::Rr: return 0.065f;
    case Ph::M: case Ph::N: case Ph::Ng: return 0.065f;
    case Ph::P: case Ph::T: case Ph::K: return 0.085f;
    case Ph::B: case Ph::D: case Ph::G: return 0.07f;
    case Ph::S: case Ph::Sh: return 0.1f;
    case Ph::F: case Ph::Th: case Ph::X: return 0.085f;
    case Ph::Z: case Ph::Zh: case Ph::V: case Ph::Dh: return 0.07f;
    case Ph::H: return 0.06f;
    case Ph::Ch: case Ph::Ts: case Ph::Dj: return 0.11f;
    default: return 0.08f;
    }
}

struct Token {
    enum Kind { Word, Pause, Rate, Pitch, Emph, Punct } kind = Word;
    std::u32string text;
    uint32_t b = 0, e = 0;    // byte range
    float value = 0;          // pause seconds, rate, pitch
    char32_t punct = 0;
    Lang lang = Lang::En;
};

} // namespace

const char* phonemeName(Ph p) { return int(p) < kPhonemes ? kNames[int(p)] : "?"; }
bool isVowel(Ph p) { return p >= Ph::A && p <= Ph::Aw; }
Viseme phonemeViseme(Ph p) {
    switch (p) {
    case Ph::Sil: return Viseme::Silence;
    case Ph::A: case Ph::Ae: case Ph::Ah: case Ph::Aw: return Viseme::Aa;
    case Ph::E: case Ph::I: case Ph::Y: case Ph::Ih: case Ph::J: case Ph::S: case Ph::Z: case Ph::T: case Ph::D:
    case Ph::N: case Ph::L: case Ph::K: case Ph::G: case Ph::Ng: case Ph::Ts: case Ph::H: case Ph::X: case Ph::Th: case Ph::Dh:
        return Viseme::Ee;
    case Ph::O: case Ph::U: case Ph::Uh: case Ph::W: case Ph::Er: case Ph::R: case Ph::Rr: case Ph::Sh: case Ph::Zh: case Ph::Ch: case Ph::Dj:
        return Viseme::Oh;
    case Ph::F: case Ph::V: return Viseme::Fv;
    case Ph::M: case Ph::P: case Ph::B: return Viseme::Mbp;
    default: return Viseme::Aa;
    }
}

std::string numberToWords(uint64_t n, Lang lang) {
    std::string out;
    if (n > 999999999999ull) n = 999999999999ull;
    if (lang == Lang::Ru) {
        if (n == 0) return kRuOnes[0];
        unsigned bil = unsigned(n / 1000000000ull), mil = unsigned(n / 1000000ull % 1000), th = unsigned(n / 1000 % 1000), rest = unsigned(n % 1000);
        auto group = [&](unsigned g, bool fem, const char* one, const char* few, const char* many) {
            if (!g) return;
            ruBelow1000(g, fem, out);
            out += ' '; out += ruPlural(g, one, few, many);
        };
        group(bil, false, "миллиард", "миллиарда", "миллиардов");
        group(mil, false, "миллион", "миллиона", "миллионов");
        group(th, true, "тысяча", "тысячи", "тысяч");
        ruBelow1000(rest, false, out);
        return out;
    }
    if (n == 0) return kEnOnes[0];
    unsigned bil = unsigned(n / 1000000000ull), mil = unsigned(n / 1000000ull % 1000), th = unsigned(n / 1000 % 1000), rest = unsigned(n % 1000);
    auto group = [&](unsigned g, const char* name) { if (!g) return; enBelow1000(g, out); out += ' '; out += name; };
    group(bil, "billion");
    group(mil, "million");
    group(th, "thousand");
    enBelow1000(rest, out);
    return out;
}

std::string transcribe(std::string_view word, Lang lang) {
    auto w = decode(word);
    if (lang == Lang::Auto) { lang = Lang::En; for (auto c : w) if (cyr(c)) { lang = Lang::Ru; break; } }
    std::string out;
    for (auto& p : wordPhones(w, lang)) {
        if (!out.empty()) out += ' ';
        if (p.stressed) out += '\'';
        out += phonemeName(p.ph);
    }
    return out;
}

Utterance plan(std::string_view text, const Voice& v, const SpeakOptions& o) {
    Utterance u;
    std::vector<uint32_t> offs;
    auto s = decode(text, &offs);
    Lang defLang = o.lang;
    if (defLang == Lang::Auto) { defLang = Lang::En; for (auto c : s) if (cyr(c)) { defLang = Lang::Ru; break; } }

    // tokens
    std::vector<Token> toks;
    for (size_t i = 0; i < s.size();) {
        char32_t c = s[i];
        if (c == U'[') {
            size_t j = s.find(U']', i);
            if (j != std::u32string::npos) {
                auto cmd = encode(s.substr(i + 1, j - i - 1));
                float val = 0;
                char name[16] = {};
                if (std::sscanf(cmd.c_str(), "%15s %f", name, &val) == 2) {
                    Token t;
                    t.b = offs[i]; t.e = offs[j + 1]; t.value = val;
                    if (!std::strcmp(name, "pause")) { t.kind = Token::Pause; t.value = std::clamp(val, 0.f, 10000.f) / 1000.f; toks.push_back(t); }
                    else if (!std::strcmp(name, "rate")) { t.kind = Token::Rate; t.value = std::clamp(val, 0.25f, 4.f); toks.push_back(t); }
                    else if (!std::strcmp(name, "pitch")) { t.kind = Token::Pitch; t.value = std::clamp(val, 0.25f, 4.f); toks.push_back(t); }
                }
                i = j + 1;
                continue;
            }
        }
        if (c == U'*') { Token t; t.kind = Token::Emph; t.b = offs[i]; t.e = offs[i + 1]; toks.push_back(t); ++i; continue; }
        if (digit(c)) {
            size_t j = i;
            uint64_t n = 0;
            while (j < s.size() && digit(s[j])) { if (n < 1000000000000ull) n = n * 10 + uint64_t(s[j] - U'0'); ++j; }
            Lang l = defLang;
            for (size_t k = i; k-- > 0;) { if (cyr(s[k])) { l = Lang::Ru; break; } if (lat(s[k])) { l = Lang::En; break; } }
            auto words = decode(numberToWords(n, l));
            size_t a = 0;
            for (size_t k = 0; k <= words.size(); ++k)
                if (k == words.size() || words[k] == U' ') {
                    if (k > a) { Token t; t.kind = Token::Word; t.text = words.substr(a, k - a); t.b = offs[i]; t.e = offs[j]; t.lang = l; toks.push_back(t); }
                    a = k + 1;
                }
            i = j;
            continue;
        }
        if (cyr(c) || lat(c) || c == U'+') {
            size_t j = i;
            bool hasCyr = false, hasLat = false;
            while (j < s.size() && (cyr(s[j]) || lat(s[j]) || s[j] == U'+' || ((s[j] == U'\'' || s[j] == U'-' || s[j] == 0x2019) && j + 1 < s.size() && (cyr(s[j + 1]) || lat(s[j + 1]))))) {
                hasCyr |= cyr(s[j]); hasLat |= lat(s[j]); ++j;
            }
            Token t;
            t.kind = Token::Word; t.b = offs[i]; t.e = offs[j];
            t.lang = hasCyr ? Lang::Ru : hasLat ? Lang::En : defLang;
            if (o.lang != Lang::Auto) t.lang = o.lang;
            for (size_t k = i; k < j; ++k) t.text.push_back(s[k] == 0x2019 ? U'\'' : s[k]);
            // hyphenated words are read as separate words
            size_t a = 0;
            auto whole = t.text;
            for (size_t k = 0; k <= whole.size(); ++k)
                if (k == whole.size() || whole[k] == U'-') {
                    if (k > a) { Token p = t; p.text = whole.substr(a, k - a); toks.push_back(p); }
                    a = k + 1;
                }
            i = j;
            continue;
        }
        if (c == U',' || c == U';' || c == U':' || c == U'.' || c == U'!' || c == U'?' || c == 0x2026 || c == 0x2014 || c == 0x2013 || (c == U'-' && i + 1 < s.size() && s[i + 1] == U' ')) {
            Token t; t.kind = Token::Punct; t.punct = c; t.b = offs[i]; t.e = offs[i + 1]; toks.push_back(t);
        }
        ++i;
    }

    // phrases: runs of words up to a phrase punctuation; intonation type from the closing mark
    float rate = std::max(0.25f, v.rate), pitchMul = 1;
    bool emph = false;
    float t = 0;
    auto pushSil = [&](float d) {
        if (d <= 0) return;
        if (!u.phones.empty() && u.phones.back().ph == Ph::Sil) { u.phones.back().duration += d; t += d; return; }
        Phone p; p.ph = Ph::Sil; p.start = t; p.duration = d; p.amp = 0; u.phones.push_back(p); t += d;
    };
    pushSil(0.05f);
    size_t i = 0;
    while (i < toks.size()) {
        // collect one phrase
        size_t j = i;
        while (j < toks.size() && toks[j].kind != Token::Punct) ++j;
        char32_t close = j < toks.size() ? toks[j].punct : U'.';
        bool question = close == U'?', exclaim = close == U'!', cont = close == U',' || close == U';' || close == U':' || close == 0x2014 || close == 0x2013 || close == U'-';
        size_t phraseFirst = u.phones.size();
        int lastStressedPhone = -1;
        for (size_t k = i; k < j; ++k) {
            const auto& tk = toks[k];
            if (tk.kind == Token::Pause) { pushSil(tk.value); continue; }
            if (tk.kind == Token::Rate) { rate = std::max(0.25f, v.rate * tk.value); continue; }
            if (tk.kind == Token::Pitch) { pitchMul = tk.value; continue; }
            if (tk.kind == Token::Emph) { emph = !emph; continue; }
            if (tk.kind != Token::Word) continue;
            auto ps = wordPhones(tk.text, tk.lang);
            if (ps.empty()) continue;
            Word w;
            std::u32string clean;
            for (auto c : tk.text) if (c != U'+') clean.push_back(c);
            w.text = encode(clean); w.byteBegin = tk.b; w.byteEnd = tk.e; w.lang = tk.lang; w.start = t;
            int wi = int(u.words.size());
            for (auto& wp : ps) {
                Phone p;
                p.ph = wp.ph; p.stressed = wp.stressed; p.soft = wp.soft; p.word = wi;
                p.duration = baseDuration(wp.ph, wp.stressed) * wp.len * (emph && wp.stressed ? 1.3f : 1.f) / rate;
                p.start = t;
                p.pitch = pitchMul;
                p.amp = emph ? 1.15f : 1.f;
                if (wp.stressed) { lastStressedPhone = int(u.phones.size()); if (emph) p.pitch *= 1.25f; }
                t += p.duration;
                u.phones.push_back(p);
            }
            w.end = t;
            u.words.push_back(w);
        }
        size_t phraseEnd = u.phones.size();
        if (phraseEnd > phraseFirst) {
            // declination + accents
            float t0 = u.phones[phraseFirst].start, t1 = u.phones[phraseEnd - 1].start + u.phones[phraseEnd - 1].duration;
            float span = std::max(0.05f, t1 - t0);
            float range = exclaim ? 1.4f : 1.f;
            for (size_t k = phraseFirst; k < phraseEnd; ++k) {
                auto& p = u.phones[k];
                if (p.ph == Ph::Sil) continue;
                float x = (p.start + 0.5f * p.duration - t0) / span;
                float decl = 1.08f - 0.18f * x;
                float accent = p.stressed ? 0.12f * range : 0.f;
                p.pitch *= decl + accent;
            }
            // phrase-final lengthening of the last syllable
            for (size_t k = phraseEnd; k-- > phraseFirst;) {
                auto& p = u.phones[k];
                float add = p.duration * 0.35f;
                p.duration += add;
                for (size_t m = k + 1; m < phraseEnd; ++m) u.phones[m].start += add;
                t += add;
                if (isVowel(p.ph)) break;
            }
            for (size_t k = phraseFirst; k < phraseEnd; ++k)
                if (int wi = u.phones[k].word; wi >= 0) { u.words[size_t(wi)].start = 1e9f; u.words[size_t(wi)].end = 0; }
            for (size_t k = phraseFirst; k < phraseEnd; ++k)
                if (int wi = u.phones[k].word; wi >= 0) {
                    auto& w = u.words[size_t(wi)];
                    w.start = std::min(w.start, u.phones[k].start);
                    w.end = std::max(w.end, u.phones[k].start + u.phones[k].duration);
                }
            if (lastStressedPhone >= 0) {
                if (question) {
                    // yes/no question: high rise on the last stress, fall after it
                    u.phones[size_t(lastStressedPhone)].pitch *= 1.35f;
                    for (size_t k = size_t(lastStressedPhone) + 1; k < phraseEnd; ++k) u.phones[k].pitch *= 0.95f;
                } else if (cont) {
                    for (size_t k = size_t(lastStressedPhone); k < phraseEnd; ++k) u.phones[k].pitch *= 1.1f;
                } else {
                    for (size_t k = size_t(lastStressedPhone) + 1; k < phraseEnd; ++k) u.phones[k].pitch *= 0.88f;
                }
            }
        }
        if (j < toks.size()) {
            float pause = cont ? 0.18f : (close == 0x2026 ? 0.5f : 0.35f);
            pushSil(pause / rate);
        }
        i = j + 1;
    }
    pushSil(0.08f);
    u.seconds = t;
    return u;
}

} // namespace aiverse::audio::speech
