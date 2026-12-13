// Sound generation: word splitting shared by the effect vocabulary and the music planner (no other dependencies,
// so the GPU twin fixtures can compile the composer without the engine's data library).
#include "SoundDescribe.h"
#include <cctype>

namespace aiverse::audio::gen {

namespace {

// ---------------------------------------------------------------- words
// Folds ASCII A-Z and Cyrillic А-Я / Ё (UTF-8) to lower case; everything that is not a letter or digit splits.
void appendLower(std::string& w, const std::string& s, size_t& i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) { w += char(std::tolower(c)); ++i; return; }
    if (c == 0xD0 && i + 1 < s.size()) {
        const unsigned char d = static_cast<unsigned char>(s[i + 1]);
        if (d >= 0x90 && d <= 0x9F) { w += char(0xD0); w += char(d + 0x20); }          // А-П -> а-п
        else if (d >= 0xA0 && d <= 0xAF) { w += char(0xD1); w += char(d - 0x20); }     // Р-Я -> р-я
        else if (d == 0x81) { w += char(0xD0); w += char(0xB5); }                       // Ё -> е
        else { w += char(c); w += char(d); }
        i += 2; return;
    }
    if (c == 0xD1 && i + 1 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0x91) {  // ё -> е
        w += char(0xD0); w += char(0xB5); i += 2; return;
    }
    w += char(c); ++i;
}
bool isWordByte(unsigned char c) { return c >= 0x80 || std::isalnum(c); }

} // namespace

std::vector<std::string> describeWords(const std::string& text) {
    std::vector<std::string> out;
    std::string w;
    size_t i = 0;
    while (i < text.size()) {
        if (isWordByte(static_cast<unsigned char>(text[i]))) appendLower(w, text, i);
        else { if (!w.empty()) out.push_back(std::move(w)); w.clear(); ++i; }
    }
    if (!w.empty()) out.push_back(std::move(w));
    return out;
}

} // namespace aiverse::audio::gen
