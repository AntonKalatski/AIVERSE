// FontSet: an ordered list of TrueType/OpenType fonts used as one fallback chain, for tools that
// need to know whether a translation can be drawn and how wide it is, without a renderer.
//
//   FontSet fonts;
//   fonts.add(readFile("fonts/ui.ttf"), "fonts/ui.ttf");
//   fonts.add(readFile("fonts/NotoSansSC-Regular.otf"), "fonts/NotoSansSC-Regular.otf");   // CJK fallback
//   fonts.missing("开始游戏");              // code points no font has (would draw as empty boxes)
//   fonts.measure("Start", 16.0f);          // advance width in pixels at 16 px (shaped, bidi-reordered)
//
// Each glyph comes from the first font that has it, the same rule the UI font engine uses
// (engine/ui/UiFont.cpp). Presentation-only. GPU-TWIN: exempt — tool-side text metrics, not bulk compute.
#pragma once
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::i18n {

class FontSet {
public:
    FontSet();
    ~FontSet();
    FontSet(FontSet&&) noexcept;
    FontSet& operator=(FontSet&&) noexcept;

    // Adds a font at the end of the chain. False (and nothing added) when the bytes are not a font.
    bool add(std::string bytes, std::string name);
    size_t size() const;
    const std::string& name(size_t i) const;

    // Index of the first font that has a glyph for `cp`, -1 when none has.
    int fontFor(char32_t cp) const;
    // Code points of `utf8` that no font can draw, sorted and unique. Whitespace and controls are skipped.
    std::vector<char32_t> missing(std::string_view utf8) const;
    // Width in pixels of one line at `px` (em size), after Arabic shaping and bidi reorder.
    // Missing glyphs count as the first font's .notdef box.
    float measure(std::string_view utf8, float px) const;

private:
    struct Font;
    std::vector<std::unique_ptr<Font>> fonts_;
};

// A font family that covers a language's script, for messages ("add Noto Sans SC for zh-CN").
// Empty for Latin, Cyrillic and Greek (covered by the engine's Noto Sans UI font).
const char* suggestedFont(std::string_view languageTag);

} // namespace aiverse::i18n
