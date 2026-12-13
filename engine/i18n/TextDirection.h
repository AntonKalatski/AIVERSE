// Right-to-left text for UI: Arabic contextual shaping and a line-level bidi reorder.
//
// The UI font engine has no shaping library. Text arrives in logical order (as typed and stored in
// lang/<tag>.json) and is drawn left to right glyph by glyph, so Arabic and Hebrew need two steps
// before drawing a line:
//   1. shapeArabic(): letters take their isolated / initial / medial / final presentation forms
//      (U+FE70..U+FEFF, U+FB50..U+FDFF), lam + alef become one ligature;
//   2. visualOrder(): a simplified UAX #9 reorder of one line - right-to-left runs are reversed,
//      numbers and Latin words inside them keep their own left-to-right order, brackets mirror.
// Line breaking happens on logical text first; the UI then reorders each line, which is what the
// Unicode algorithm asks for. Not covered: explicit embedding controls (LRE/RLE/LRI...), which are
// dropped, and spans split into several elements (each element is reordered on its own).
//
// Presentation-only. GPU-TWIN: exempt — per-string text layout, control code, not bulk compute.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace aiverse::i18n {

enum class Direction : uint8_t { Auto, Ltr, Rtl };

// Languages written right to left: ar, he (iw), fa, ur, ps, sd, yi, dv, ug, ckb.
bool isRtlLanguage(std::string_view tag);
// Direction of a language: the "@direction" metadata wins ("rtl"/"ltr"), else isRtlLanguage().
Direction languageDirection(std::string_view tag, std::string_view directionMeta = "");

// UTF-8 <-> UTF-32. Invalid bytes become U+FFFD.
std::u32string decodeUtf8(std::string_view s);
std::string encodeUtf8(std::u32string_view s);

bool isRtlChar(char32_t c);            // Hebrew, Arabic, Syriac, Thaana, NKo and their presentation forms
bool hasRtl(std::string_view utf8);    // any right-to-left character (cheap pre-check)
// Direction of the first strong character (UAX #9 P2/P3); Ltr when there is none.
Direction firstStrong(std::u32string_view s);

std::u32string shapeArabic(std::u32string_view logical);
std::u32string visualOrder(std::u32string_view logical, Direction base = Direction::Auto);
// Both steps on one line of UTF-8. Text without right-to-left characters is returned unchanged
// unless base is Rtl (then neutral punctuation at the ends moves to the right side).
std::string toVisual(std::string_view utf8, Direction base = Direction::Auto);

} // namespace aiverse::i18n
