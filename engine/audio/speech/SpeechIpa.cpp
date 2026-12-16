// Planned VOCE phones -> espeak-style IPA symbols for neural voices (Piper / VITS phoneme_id_map).
//
// The symbol choices follow what espeak-ng produces for the same words ("ru" and "en-us" voices), which the Piper
// models were trained on: Russian stressed а -> ɑ (a after й), ё -> ɵ, unstressed а / о -> ʌ (a at the word end, ə in
// an unstressed monosyllable), final unstressed и -> ɪ, ы -> y, hard л -> ɭ, ч -> tʃʲ, щ -> ɕ; English diphthongs
// (oʊ, eɪ, aɪ, aʊ, ɔɪ), ɹ, ɚ, long vowels with ː. The model accepts any symbol of its map, so small differences
// against espeak change the pronunciation only slightly; symbols missing from a voice's map are skipped.
#include "Speech.h"

namespace aiverse::audio::speech {
namespace {

bool hasStress(const Utterance& u, int word) {
    for (const Phone& p : u.phones)
        if (p.word == word && p.stressed && isVowel(p.ph)) return true;
    return false;
}

// Last phone of its word (vowel at the word end).
bool wordFinal(const Utterance& u, size_t i) {
    return i + 1 >= u.phones.size() || u.phones[i + 1].word != u.phones[i].word;
}

const char* ruSymbol(const Utterance& u, size_t i, bool& softMark) {
    const Phone& p = u.phones[i];
    const Phone* prev = i > 0 && u.phones[i - 1].word == p.word ? &u.phones[i - 1] : nullptr;
    const bool fin = wordFinal(u, i);
    softMark = p.soft;
    switch (p.ph) {
        case Ph::A:
        case Ph::Ah:
            if (p.stressed) return prev && prev->ph == Ph::J ? "a" : "ɑ";
            if (fin) return hasStress(u, p.word) ? "a" : "ə";
            return "ʌ";
        case Ph::O:
            if (p.stressed) return prev && (prev->soft || prev->ph == Ph::J) ? "ɵ" : "o";
            return "ʌ";
        case Ph::E: return p.stressed ? "e" : "ɪ";
        case Ph::I:
        case Ph::Ih: return !p.stressed && fin ? "ɪ" : "i";
        case Ph::U: return "u";
        case Ph::Y: return "y";
        case Ph::J: softMark = false; return "j";
        case Ph::L: return "ɭ";
        case Ph::R:
        case Ph::Rr: return "r";
        case Ph::W: return "v";
        case Ph::Ng: return "n";
        case Ph::G: return "ɡ";
        case Ph::H:
        case Ph::X: return "x";
        case Ph::Sh: if (p.soft) { softMark = false; return "ɕ"; } return "ʃ";
        case Ph::Zh: if (p.soft) { softMark = false; return "ʑ"; } return "ʒ";
        case Ph::Ch: softMark = true; return "tʃ";
        case Ph::Ts: softMark = false; return "ts";
        case Ph::Dj: return "dʒ";
        default: return nullptr;
    }
}

const char* enSymbol(const Utterance& u, size_t i, bool& softMark) {
    const Phone& p = u.phones[i];
    const Phone* next = i + 1 < u.phones.size() && u.phones[i + 1].word == p.word ? &u.phones[i + 1] : nullptr;
    const Phone* prev = i > 0 && u.phones[i - 1].word == p.word ? &u.phones[i - 1] : nullptr;
    softMark = false;
    // Diphthong halves (VOCE writes oʊ as O U, eɪ as E I, aɪ as A I, aʊ as A U, ɔɪ as Aw I).
    const bool offglide = prev && (prev->ph == Ph::O || prev->ph == Ph::E || prev->ph == Ph::A || prev->ph == Ph::Aw) &&
                          (p.ph == Ph::U || p.ph == Ph::I) && !p.stressed;
    if (offglide) return p.ph == Ph::U ? "ʊ" : "ɪ";
    const bool glideNext = next && (next->ph == Ph::U || next->ph == Ph::I) && !next->stressed;
    switch (p.ph) {
        case Ph::A: return glideNext ? "a" : "ɑː";
        case Ph::E: return glideNext && next->ph == Ph::I ? "e" : "ɛ";
        case Ph::I: return p.stressed ? "iː" : "i";
        case Ph::O: return glideNext && next->ph == Ph::U ? "o" : "ɑː";
        case Ph::U: return "uː";
        case Ph::Y:
        case Ph::Ih: return "ɪ";
        case Ph::Ae: return "æ";
        case Ph::Ah: return p.stressed ? "ʌ" : "ə";
        case Ph::Er: return p.stressed ? "ɜː" : "ɚ";
        case Ph::Uh: return "ʊ";
        case Ph::Aw: return glideNext && next->ph == Ph::I ? "ɔ" : "ɔː";
        case Ph::J: return "j";
        case Ph::W: return "w";
        case Ph::L: return "l";
        case Ph::R:
        case Ph::Rr: return "ɹ";
        case Ph::Ng: return "ŋ";
        case Ph::G: return "ɡ";
        case Ph::H:
        case Ph::X: return "h";
        case Ph::Sh: return "ʃ";
        case Ph::Zh: return "ʒ";
        case Ph::Th: return "θ";
        case Ph::Dh: return "ð";
        case Ph::Ch: return "tʃ";
        case Ph::Ts: return "ts";
        case Ph::Dj: return "dʒ";
        default: return nullptr;
    }
}

// Lower-case ASCII letter for the plain phonemes both languages share.
const char* plainSymbol(Ph p) {
    switch (p) {
        case Ph::M: return "m";
        case Ph::N: return "n";
        case Ph::P: return "p";
        case Ph::B: return "b";
        case Ph::T: return "t";
        case Ph::D: return "d";
        case Ph::K: return "k";
        case Ph::F: return "f";
        case Ph::V: return "v";
        case Ph::S: return "s";
        case Ph::Z: return "z";
        case Ph::Th: return "θ";
        case Ph::Dh: return "ð";
        default: return "";
    }
}

void pushSymbols(std::vector<IpaToken>& out, std::string_view s, int phone) {
    for (size_t k = 0; k < s.size();) {
        const unsigned char c = (unsigned char)s[k];
        const size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
        out.push_back({std::string(s.substr(k, n)), phone});
        k += n;
    }
}

// Punctuation of the text between two words, as Piper symbols (",", ".", "!", "?", ":", ";").
std::string punctuation(std::string_view gap) {
    std::string out;
    for (size_t k = 0; k < gap.size(); ++k) {
        const char c = gap[k];
        if (c == ',' || c == '.' || c == '!' || c == '?' || c == ':' || c == ';') {
            if (out.empty() || out.back() != c) out += c;
        } else if (gap.compare(k, 3, "\xE2\x80\x94") == 0 || gap.compare(k, 3, "\xE2\x80\x93") == 0) {   // — –
            if (out.empty()) out += ',';
            k += 2;
        } else if (gap.compare(k, 3, "\xE2\x80\xA6") == 0) {   // …
            if (out.empty()) out += '.';
            k += 2;
        }
    }
    return out;
}

} // namespace

std::vector<IpaToken> ipaTokens(const Utterance& u, std::string_view text) {
    std::vector<IpaToken> out;
    int word = -1;
    auto closeWord = [&](int next) {
        if (word < 0) return;
        const Word& w = u.words[size_t(word)];
        size_t end = text.size();
        if (next >= 0 && size_t(next) < u.words.size()) end = u.words[size_t(next)].byteBegin;
        if (w.byteEnd < end && w.byteEnd <= text.size()) pushSymbols(out, punctuation(text.substr(w.byteEnd, end - w.byteEnd)), -1);
        if (next >= 0) out.push_back({" ", -1});
    };
    for (size_t i = 0; i < u.phones.size(); ++i) {
        const Phone& p = u.phones[i];
        if (p.ph == Ph::Sil || p.word < 0 || size_t(p.word) >= u.words.size()) continue;
        if (p.word != word) {
            closeWord(p.word);
            word = p.word;
        }
        const bool ru = u.words[size_t(p.word)].lang == Lang::Ru;
        bool soft = false;
        const char* s = ru ? ruSymbol(u, i, soft) : enSymbol(u, i, soft);
        if (!s) s = plainSymbol(p.ph);
        if (isVowel(p.ph) && p.stressed) pushSymbols(out, "ˈ", int(i));
        pushSymbols(out, s, int(i));
        if (soft && !isVowel(p.ph)) pushSymbols(out, "ʲ", int(i));
    }
    closeWord(-1);
    return out;
}

std::string ipaString(std::span<const IpaToken> tokens) {
    std::string s;
    for (const IpaToken& t : tokens) s += t.symbol;
    return s;
}

} // namespace aiverse::audio::speech
