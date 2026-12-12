#include "TextDirection.h"

#include <algorithm>
#include <vector>

namespace aiverse::i18n {

namespace {

std::string lowerBase(std::string_view tag) {
    std::string b;
    for (char c : tag) {
        if (c == '-' || c == '_') break;
        b += char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    return b;
}

// ---- Arabic presentation forms: isolated, final, initial, medial (0 = the letter has no such form)
struct ArabicForms { char32_t cp; char16_t iso, fin, ini, med; };
constexpr ArabicForms kArabic[] = {
    {0x0621, 0xFE80, 0, 0, 0},           {0x0622, 0xFE81, 0xFE82, 0, 0},      {0x0623, 0xFE83, 0xFE84, 0, 0},
    {0x0624, 0xFE85, 0xFE86, 0, 0},      {0x0625, 0xFE87, 0xFE88, 0, 0},      {0x0626, 0xFE89, 0xFE8A, 0xFE8B, 0xFE8C},
    {0x0627, 0xFE8D, 0xFE8E, 0, 0},      {0x0628, 0xFE8F, 0xFE90, 0xFE91, 0xFE92}, {0x0629, 0xFE93, 0xFE94, 0, 0},
    {0x062A, 0xFE95, 0xFE96, 0xFE97, 0xFE98}, {0x062B, 0xFE99, 0xFE9A, 0xFE9B, 0xFE9C}, {0x062C, 0xFE9D, 0xFE9E, 0xFE9F, 0xFEA0},
    {0x062D, 0xFEA1, 0xFEA2, 0xFEA3, 0xFEA4}, {0x062E, 0xFEA5, 0xFEA6, 0xFEA7, 0xFEA8}, {0x062F, 0xFEA9, 0xFEAA, 0, 0},
    {0x0630, 0xFEAB, 0xFEAC, 0, 0},      {0x0631, 0xFEAD, 0xFEAE, 0, 0},      {0x0632, 0xFEAF, 0xFEB0, 0, 0},
    {0x0633, 0xFEB1, 0xFEB2, 0xFEB3, 0xFEB4}, {0x0634, 0xFEB5, 0xFEB6, 0xFEB7, 0xFEB8}, {0x0635, 0xFEB9, 0xFEBA, 0xFEBB, 0xFEBC},
    {0x0636, 0xFEBD, 0xFEBE, 0xFEBF, 0xFEC0}, {0x0637, 0xFEC1, 0xFEC2, 0xFEC3, 0xFEC4}, {0x0638, 0xFEC5, 0xFEC6, 0xFEC7, 0xFEC8},
    {0x0639, 0xFEC9, 0xFECA, 0xFECB, 0xFECC}, {0x063A, 0xFECD, 0xFECE, 0xFECF, 0xFED0}, {0x0640, 0x0640, 0x0640, 0x0640, 0x0640},
    {0x0641, 0xFED1, 0xFED2, 0xFED3, 0xFED4}, {0x0642, 0xFED5, 0xFED6, 0xFED7, 0xFED8}, {0x0643, 0xFED9, 0xFEDA, 0xFEDB, 0xFEDC},
    {0x0644, 0xFEDD, 0xFEDE, 0xFEDF, 0xFEE0}, {0x0645, 0xFEE1, 0xFEE2, 0xFEE3, 0xFEE4}, {0x0646, 0xFEE5, 0xFEE6, 0xFEE7, 0xFEE8},
    {0x0647, 0xFEE9, 0xFEEA, 0xFEEB, 0xFEEC}, {0x0648, 0xFEED, 0xFEEE, 0, 0},      {0x0649, 0xFEEF, 0xFEF0, 0, 0},
    {0x064A, 0xFEF1, 0xFEF2, 0xFEF3, 0xFEF4},
    // Persian / Urdu letters
    {0x067E, 0xFB56, 0xFB57, 0xFB58, 0xFB59}, {0x0686, 0xFB7A, 0xFB7B, 0xFB7C, 0xFB7D}, {0x0698, 0xFB8A, 0xFB8B, 0, 0},
    {0x06A9, 0xFB8E, 0xFB8F, 0xFB90, 0xFB91}, {0x06AF, 0xFB92, 0xFB93, 0xFB94, 0xFB95}, {0x06CC, 0xFBFC, 0xFBFD, 0xFBFE, 0xFBFF},
};

const ArabicForms* arabicForms(char32_t c) {
    if (c < 0x0621 || c > 0x06CC) return nullptr;
    auto it = std::lower_bound(std::begin(kArabic), std::end(kArabic), c, [](const ArabicForms& f, char32_t v) { return f.cp < v; });
    return it != std::end(kArabic) && it->cp == c ? &*it : nullptr;
}
bool joinsBoth(const ArabicForms* f) { return f && f->ini; }          // dual-joining (and tatweel)
bool joinsPrevious(const ArabicForms* f) { return f && f->fin; }      // right-joining or dual

bool isTransparent(char32_t c) {   // combining marks: do not break joining, take the previous direction
    return (c >= 0x0300 && c <= 0x036F) || (c >= 0x0591 && c <= 0x05BD) || c == 0x05BF || c == 0x05C1 || c == 0x05C2 ||
           c == 0x05C4 || c == 0x05C5 || c == 0x05C7 || (c >= 0x0610 && c <= 0x061A) || (c >= 0x064B && c <= 0x065F) ||
           c == 0x0670 || (c >= 0x06D6 && c <= 0x06DC) || (c >= 0x06DF && c <= 0x06E4) || c == 0x06E7 || c == 0x06E8 ||
           (c >= 0x06EA && c <= 0x06ED) || (c >= 0x20D0 && c <= 0x20FF) || (c >= 0xFE20 && c <= 0xFE2F);
}

char32_t lamAlef(char32_t alef, bool final) {
    switch (alef) {
    case 0x0622: return final ? 0xFEF6 : 0xFEF5;
    case 0x0623: return final ? 0xFEF8 : 0xFEF7;
    case 0x0625: return final ? 0xFEFA : 0xFEF9;
    case 0x0627: return final ? 0xFEFC : 0xFEFB;
    default: return 0;
    }
}

// ---- bidi classes (a reduced UAX #9 set)
enum class Bc : uint8_t { L, R, EN, CS, ET, WS, ON, NSM, BN };

Bc classify(char32_t c) {
    if (c >= '0' && c <= '9') return Bc::EN;
    if ((c >= 0x0660 && c <= 0x0669) || (c >= 0x06F0 && c <= 0x06F9) || (c >= 0xFF10 && c <= 0xFF19)) return Bc::EN;
    if (c == ' ' || c == '\t' || c == 0x00A0 || (c >= 0x2000 && c <= 0x200A) || c == 0x3000 || c == 0x1680) return Bc::WS;
    if (c == 0x200E) return Bc::L;
    if (c == 0x200F || c == 0x061C) return Bc::R;
    if ((c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069) || (c >= 0x200B && c <= 0x200D) || c == 0xFEFF || c < 0x20)
        return Bc::BN;
    if (isTransparent(c)) return Bc::NSM;
    if (c == '.' || c == ',' || c == ':' || c == '/' || c == 0x060C || c == 0x066B || c == 0x066C) return Bc::CS;
    if (c == '+' || c == '-' || c == '%' || c == '#' || c == '$' || c == 0x00B0 || c == 0x2030 || c == 0x2212 ||
        (c >= 0x20A0 && c <= 0x20CF) || c == 0x00A2 || c == 0x00A3 || c == 0x00A5 || c == 0x066A)
        return Bc::ET;
    if (isRtlChar(c)) return Bc::R;
    if (c < 0x80) return ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) ? Bc::L : Bc::ON;
    if ((c >= 0x00A1 && c <= 0x00BF && c != 0xAA && c != 0xB5 && c != 0xBA) || c == 0xD7 || c == 0xF7) return Bc::ON;
    if ((c >= 0x2010 && c <= 0x2029) || (c >= 0x2030 && c <= 0x205E) || (c >= 0x2100 && c <= 0x2BFF && !(c >= 0x2160 && c <= 0x2188)) ||
        (c >= 0x3001 && c <= 0x3004) || (c >= 0x3008 && c <= 0x3020) || (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFE50 && c <= 0xFE6B) ||
        (c >= 0xFF01 && c <= 0xFF0F) || (c >= 0xFF1A && c <= 0xFF20) || (c >= 0xFF3B && c <= 0xFF40) || (c >= 0xFF5B && c <= 0xFF65) ||
        (c >= 0x1F000 && c <= 0x1FAFF))
        return Bc::ON;
    return Bc::L;
}

char32_t mirror(char32_t c) {
    switch (c) {
    case '(': return ')'; case ')': return '(';
    case '[': return ']'; case ']': return '[';
    case '{': return '}'; case '}': return '{';
    case '<': return '>'; case '>': return '<';
    case 0x00AB: return 0x00BB; case 0x00BB: return 0x00AB;
    case 0x2039: return 0x203A; case 0x203A: return 0x2039;
    default: return c;
    }
}

} // namespace

bool isRtlLanguage(std::string_view tag) {
    const std::string b = lowerBase(tag);
    for (const char* l : {"ar", "he", "iw", "fa", "ur", "ps", "sd", "yi", "dv", "ug", "ckb"})
        if (b == l) return true;
    return false;
}

Direction languageDirection(std::string_view tag, std::string_view meta) {
    if (meta == "rtl") return Direction::Rtl;
    if (meta == "ltr") return Direction::Ltr;
    return isRtlLanguage(tag) ? Direction::Rtl : Direction::Ltr;
}

std::u32string decodeUtf8(std::string_view s) {
    std::u32string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        if (n < 0 || i + size_t(n) >= s.size()) { out += U'�'; ++i; continue; }
        char32_t cp = n == 0 ? c : n == 1 ? (c & 0x1F) : n == 2 ? (c & 0x0F) : (c & 0x07);
        bool ok = true;
        for (int k = 1; k <= n; ++k) {
            const unsigned char d = static_cast<unsigned char>(s[i + size_t(k)]);
            if ((d & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (d & 0x3F);
        }
        if (!ok) { out += U'�'; ++i; continue; }
        out += cp;
        i += size_t(n) + 1;
    }
    return out;
}

std::string encodeUtf8(std::u32string_view s) {
    std::string o;
    o.reserve(s.size());
    for (char32_t c : s) {
        if (c < 0x80) o += char(c);
        else if (c < 0x800) { o += char(0xC0 | (c >> 6)); o += char(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { o += char(0xE0 | (c >> 12)); o += char(0x80 | ((c >> 6) & 0x3F)); o += char(0x80 | (c & 0x3F)); }
        else { o += char(0xF0 | (c >> 18)); o += char(0x80 | ((c >> 12) & 0x3F)); o += char(0x80 | ((c >> 6) & 0x3F)); o += char(0x80 | (c & 0x3F)); }
    }
    return o;
}

bool isRtlChar(char32_t c) {
    return (c >= 0x0590 && c <= 0x08FF) || (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFE) ||
           (c >= 0x10800 && c <= 0x10FFF) || (c >= 0x1E800 && c <= 0x1EFFF);
}

bool hasRtl(std::string_view s) {
    // Every right-to-left block starts at U+0590 or above: lead bytes 0xD6..0xDF (2-byte), 0xEF (FB1D..),
    // 0xF0 (supplementary). Only decode when such a byte is present.
    bool candidate = false;
    for (unsigned char c : s)
        if ((c >= 0xD6 && c <= 0xDF) || c == 0xEF || c == 0xF0) { candidate = true; break; }
    if (!candidate) return false;
    for (char32_t c : decodeUtf8(s))
        if (isRtlChar(c) && classify(c) == Bc::R) return true;
    return false;
}

Direction firstStrong(std::u32string_view s) {
    for (char32_t c : s) {
        const Bc t = classify(c);
        if (t == Bc::L) return Direction::Ltr;
        if (t == Bc::R) return Direction::Rtl;
    }
    return Direction::Ltr;
}

std::u32string shapeArabic(std::u32string_view in) {
    std::u32string out;
    out.reserve(in.size());
    const size_t n = in.size();
    // Neighbours across combining marks.
    auto prevLetter = [&](size_t i) -> const ArabicForms* {
        while (i > 0) { --i; if (!isTransparent(in[i])) return arabicForms(in[i]); }
        return nullptr;
    };
    auto nextIndex = [&](size_t i) -> size_t {
        for (++i; i < n; ++i) if (!isTransparent(in[i])) return i;
        return n;
    };
    for (size_t i = 0; i < n; ++i) {
        const char32_t c = in[i];
        const ArabicForms* f = arabicForms(c);
        if (!f) { out += c; continue; }
        const ArabicForms* p = prevLetter(i);
        const bool joinPrev = joinsBoth(p) && joinsPrevious(f);
        const size_t ni = nextIndex(i);
        const ArabicForms* nf = ni < n ? arabicForms(in[ni]) : nullptr;
        if (c == 0x0644 && ni == i + 1 && nf) {   // lam + alef -> one ligature
            if (char32_t lig = lamAlef(in[ni], joinPrev)) { out += lig; ++i; continue; }
        }
        const bool joinNext = joinsBoth(f) && joinsPrevious(nf);
        char32_t g = f->iso;
        if (joinPrev && joinNext && f->med) g = f->med;
        else if (joinPrev && f->fin) g = f->fin;
        else if (joinNext && f->ini) g = f->ini;
        out += g;
    }
    return out;
}

std::u32string visualOrder(std::u32string_view logical, Direction base) {
    std::u32string s;
    std::vector<Bc> t;
    s.reserve(logical.size());
    for (char32_t c : logical) {
        const Bc b = classify(c);
        if (b == Bc::BN) continue;   // embedding controls are not supported: drop them
        s += c;
        t.push_back(b);
    }
    const size_t n = s.size();
    if (base == Direction::Auto) base = firstStrong(s);
    const bool rtl = base == Direction::Rtl;
    const Bc sos = rtl ? Bc::R : Bc::L;
    // W1: combining marks take the class of what they follow.
    for (size_t i = 0; i < n; ++i)
        if (t[i] == Bc::NSM) t[i] = i ? t[i - 1] : sos;
    // W4: one separator between two numbers joins them; W5: terminators next to numbers join them.
    for (size_t i = 1; i + 1 < n; ++i)
        if (t[i] == Bc::CS && t[i - 1] == Bc::EN && t[i + 1] == Bc::EN) t[i] = Bc::EN;
    for (size_t i = 0; i < n; ++i) {
        if (t[i] != Bc::ET) continue;
        size_t j = i;
        while (j < n && t[j] == Bc::ET) ++j;
        const bool touches = (i > 0 && t[i - 1] == Bc::EN) || (j < n && t[j] == Bc::EN);
        for (size_t k = i; k < j; ++k) t[k] = touches ? Bc::EN : Bc::ON;
        i = j - 1;
    }
    for (auto& b : t) if (b == Bc::CS || b == Bc::ET) b = Bc::ON;   // W6
    // W7: numbers after a left-to-right letter (or at the start of an LTR line) are left-to-right text.
    Bc strong = sos;
    for (size_t i = 0; i < n; ++i) {
        if (t[i] == Bc::L || t[i] == Bc::R) strong = t[i];
        else if (t[i] == Bc::EN && strong == Bc::L) t[i] = Bc::L;
    }
    // N1/N2: neutrals between two strong runs of one direction take it; otherwise the line's direction.
    for (size_t i = 0; i < n; ++i) {
        if (t[i] != Bc::WS && t[i] != Bc::ON) continue;
        size_t j = i;
        while (j < n && (t[j] == Bc::WS || t[j] == Bc::ON)) ++j;
        auto dir = [](Bc b) { return b == Bc::L ? Bc::L : Bc::R; };   // EN counts as R here
        const Bc before = i ? dir(t[i - 1]) : sos, after = j < n ? dir(t[j]) : sos;
        const Bc res = before == after ? before : sos;
        for (size_t k = i; k < j; ++k) t[k] = res == Bc::L ? Bc::L : Bc::R;   // marks stay neutral-resolved
        i = j - 1;
    }
    std::vector<uint8_t> level(n);
    for (size_t i = 0; i < n; ++i) {
        if (!rtl) level[i] = t[i] == Bc::L ? 0 : t[i] == Bc::R ? 1 : 2;
        else level[i] = t[i] == Bc::R ? 1 : 2;
    }
    // L1: trailing whitespace goes to the paragraph level.
    for (size_t i = n; i > 0 && classify(s[i - 1]) == Bc::WS; --i) level[i - 1] = rtl ? 1 : 0;
    // L4: mirrored glyphs at right-to-left levels; L2: reverse from the highest level down to 1.
    for (size_t i = 0; i < n; ++i) if (level[i] & 1) s[i] = mirror(s[i]);
    const uint8_t top = n ? *std::max_element(level.begin(), level.end()) : 0;
    for (uint8_t k = top; k >= 1; --k) {
        for (size_t i = 0; i < n;) {
            if (level[i] < k) { ++i; continue; }
            size_t j = i;
            while (j < n && level[j] >= k) ++j;
            std::reverse(s.begin() + std::ptrdiff_t(i), s.begin() + std::ptrdiff_t(j));
            std::reverse(level.begin() + std::ptrdiff_t(i), level.begin() + std::ptrdiff_t(j));
            i = j;
        }
    }
    return s;
}

std::string toVisual(std::string_view utf8, Direction base) {
    if (base != Direction::Rtl && !hasRtl(utf8)) return std::string(utf8);
    return encodeUtf8(visualOrder(shapeArabic(decodeUtf8(utf8)), base));
}

} // namespace aiverse::i18n
