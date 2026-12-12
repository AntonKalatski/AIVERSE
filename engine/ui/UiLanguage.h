// UI side of a language switch: fallback fonts and text direction from the language's tables, and the
// text-fit report used by the localization check (engine/i18n/README.md).
//
// Language tables may carry
//   "@font": "fonts/NotoSansSC-Regular.otf"            one content path, or several separated by ','
//   "@direction": "rtl"                                 only to override the language's own direction
// Fonts load once and stay (switching back and forth costs nothing); the UI uses them only for code
// points the game and engine fonts lack, so Latin text keeps the game's look.
//
// AIVERSE_UI_TEXT_REPORT=<file.json> (with AIVERSE_EXIT_AFTER_FRAMES=N): during the last frames the
// client writes every text that overflows or is clipped (UiLayer::textOverflows) to that file.
#pragma once
#include "engine/i18n/GameLanguage.h"
#include "engine/i18n/Localization.h"
#include "engine/i18n/TextDirection.h"
#include "engine/ui/UiLayer.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace aiverse::ui {

// `pickerFonts`: fonts of the game's other languages (i18n::languageFonts), registered lazily so the
// language picker can draw every language's own name; they are read only once some text needs them.
inline void applyUiLanguage(UiLayer& ui, const i18n::Localization& loc, const std::vector<std::string>& pickerFonts = {}) {
    for (auto& f : i18n::splitFontList(loc.meta("@font"))) ui.addFallbackFont(f);
    for (auto& f : pickerFonts) ui.addLazyFallbackFont(f);
    ui.setTextDirection(i18n::languageDirection(loc.language(), loc.meta("@direction")) == i18n::Direction::Rtl);
    ui.setKeyboardLanguage(loc.language());
}

namespace text_report_detail {
inline void jsonString(std::string& o, const std::string& s) {
    o += '"';
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += char(c); }
        else if (c == '\n') o += "\\n";
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += char(c);
    }
    o += '"';
}
} // namespace text_report_detail

// Call once per frame after UiLayer::update(); does nothing unless AIVERSE_UI_TEXT_REPORT is set.
inline void writeUiTextReport(const UiLayer& ui, const std::string& language, long frame) {
    static const char* path = std::getenv("AIVERSE_UI_TEXT_REPORT");
    if (!path || !*path) return;
    static const long last = [] { const char* n = std::getenv("AIVERSE_EXIT_AFTER_FRAMES"); return n ? std::atol(n) : 0L; }();
    if (last > 0 && frame < last - 4) return;   // the screen has settled: the last few frames only
    using text_report_detail::jsonString;
    std::string o = "{\n  \"language\": ";
    jsonString(o, language);
    o += ",\n  \"rtl\": " + std::string(ui.rightToLeft() ? "true" : "false") + ",\n  \"frame\": " + std::to_string(frame) + ",\n  \"overflows\": [";
    bool first = true;
    for (const auto& t : ui.textOverflows()) {
        o += first ? "\n    {" : ",\n    {";
        first = false;
        o += "\"document\": "; jsonString(o, t.document);
        o += ", \"element\": "; jsonString(o, t.element);
        o += ", \"text\": "; jsonString(o, t.text);
        char nums[96];
        std::snprintf(nums, sizeof nums, ", \"overflowX\": %.1f, \"overflowY\": %.1f, \"clipped\": %s}", double(t.overflowX), double(t.overflowY),
                      t.clipped ? "true" : "false");
        o += nums;
    }
    o += first ? "]\n}\n" : "\n  ]\n}\n";
    if (FILE* f = std::fopen(path, "wb")) {
        std::fwrite(o.data(), 1, o.size(), f);
        std::fclose(f);
    }
}

} // namespace aiverse::ui
