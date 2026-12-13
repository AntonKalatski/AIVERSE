#pragma once
// LivePatch Stage 38 — UI documents, styles and UI Lua (Kind::Ui). Owner rule: UI is content the existing UiLayer
// reads through its file interface; a patch never touches the simulation. The target names one UI content file
// "ui:<name>" where ':' separates folders ("ui:hud.rml" -> ui/hud.rml, "ui:hud:score.rml" -> ui/hud/score.rml).
// The payload is the whole new UTF-8 text of that file (RML, RCSS or Lua loaded by a document). Publish puts the
// text in the UI file overlay and reloads the open documents; rollback restores the previous overlay entry (or no
// entry) and reloads again. Nothing is written to disk: the agent records the source change separately
// (livepatch_record_project_patch). Gameplay Lua is never accepted (only files the UI loads).
#include "LivePatchSession.h"
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace aiverse::livepatch {
inline constexpr std::size_t MaxUiText = 256u * 1024u;

// "ui:<seg>[:<seg>...]" -> "ui/<seg>/<seg>". Segments: [A-Za-z0-9_-] plus dots, no "..", last one .rml/.rcss/.lua.
inline std::optional<std::string> parseUiAddress(std::string_view s) {
    if (!s.starts_with("ui:")) return {};
    s.remove_prefix(3);
    if (s.empty() || s.size() > 160) return {};
    std::string path = "ui/";
    std::size_t start = 0;
    while (true) {
        const auto colon = s.find(':', start);
        const auto seg = s.substr(start, colon == std::string_view::npos ? std::string_view::npos : colon - start);
        if (seg.empty() || seg.front() == '.' || seg.find("..") != std::string_view::npos) return {};
        for (char c : seg)
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
                return {};
        path.append(seg);
        if (colon == std::string_view::npos) break;
        path.push_back('/');
        start = colon + 1;
    }
    const auto ends = [&](std::string_view ext) {
        return path.size() > ext.size() + 3 && path.compare(path.size() - ext.size(), ext.size(), ext) == 0;
    };
    if (!ends(".rml") && !ends(".rcss") && !ends(".lua")) return {};
    if (path == "ui/main.lua") return {};   // the UI entry script runs once per session; not reloadable in place
    return path;
}

// Text only: no NUL, valid UTF-8, bounded.
inline bool validUiText(std::span<const std::uint8_t> b) noexcept {
    if (b.empty() || b.size() > MaxUiText) return false;
    for (std::size_t i = 0; i < b.size();) {
        const std::uint8_t c = b[i];
        if (c == 0) return false;
        std::size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
        if (!n || i + n > b.size()) return false;
        for (std::size_t k = 1; k < n; ++k) if ((b[i + k] >> 6) != 0x2) return false;
        i += n;
    }
    return true;
}

struct UiPatchHost {
    using Text = std::shared_ptr<const std::string>;
    std::function<bool()> barrier;                                 // owner pause barrier
    std::function<bool(const std::string& path)> exists;           // the UI can read this file now
    std::function<Text(const std::string& path)> overlay;          // current overlay entry (null = none)
    std::function<void(const std::string& path, Text)> setOverlay; // null removes the entry
    std::function<bool()> reload;                                  // reload open documents; false = they failed
};

class UiPatchAdapter final : public Adapter {
public:
    explicit UiPatchAdapter(UiPatchHost host) : host_(std::move(host)) {}
    bool supports(Kind k, std::string_view target) const noexcept override {
        try { return k == Kind::Ui && parseUiAddress(target).has_value(); } catch (...) { return false; }
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e, std::span<const std::uint8_t> bytes) override {
        if (e.kind != Kind::Ui || !host_.barrier || !host_.exists || !host_.overlay || !host_.setOverlay || !host_.reload)
            return {};
        auto path = parseUiAddress(e.target);
        if (!path || !validUiText(bytes) || !host_.barrier() || !host_.exists(*path)) return {};
        auto next = std::make_shared<const std::string>(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return std::make_unique<Change>(host_, std::move(*path), host_.overlay(*path), std::move(next));
    }

private:
    class Change final : public PreparedPatch {
    public:
        Change(UiPatchHost h, std::string path, UiPatchHost::Text old, UiPatchHost::Text next)
            : h_(std::move(h)), path_(std::move(path)), old_(std::move(old)), next_(std::move(next)) {}
        Mutation publish() noexcept override {
            if (applied_) return Mutation::Unchanged;
            try {
                if (!h_.barrier()) return Mutation::Unchanged;
                h_.setOverlay(path_, next_);
                if (!h_.reload()) {   // documents failed: put the previous text back, nothing changed
                    h_.setOverlay(path_, old_);
                    return h_.reload() ? Mutation::Unchanged : Mutation::Indeterminate;
                }
                applied_ = true;
                return Mutation::Done;
            } catch (...) { return Mutation::Indeterminate; }
        }
        Mutation rollback() noexcept override {
            if (!applied_) return Mutation::Unchanged;
            try {
                h_.setOverlay(path_, old_);
                if (!h_.reload()) return Mutation::Indeterminate;
                applied_ = false;
                return Mutation::Done;
            } catch (...) { return Mutation::Indeterminate; }
        }
    private:
        UiPatchHost h_;   // copied: the prepared patch may outlive the adapter
        std::string path_;
        UiPatchHost::Text old_, next_;
        bool applied_ = false;
    };
    UiPatchHost host_;
};
} // namespace aiverse::livepatch
