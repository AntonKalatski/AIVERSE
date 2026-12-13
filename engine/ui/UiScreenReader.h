// Screen reader for the in-game UI (VOCE stage S5, docs/speech.md "Screen reader"): reads the focused or hovered
// element of RmlUi documents and live regions aloud for blind and low-vision players. Presentation only.
//
// What is read: role and name of the element ("Play, button" / «Играть, кнопка»), its value and state (checked,
// disabled, slider value, chosen option). The name comes from aria-label, then the text of the element named by
// aria-labelledby, alt, title, then the element's own text. aria-hidden="true" hides an element and its children;
// role="..." overrides the role from the tag. Elements with aria-live="polite|assertive" are read when their text
// changes ("assertive" interrupts). aria-describedby adds a description read last. Speech goes through a narrator callback set by the host (the game client sends
// it to VOCE, engine/audio/SpeechPlayer.h, or to the platform's own text-to-speech).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace Rml { class Context; class Element; }

namespace aiverse::ui {

// One UI element as the screen reader sees it (filled from RmlUi by describeElement, or by hand in tests).
struct UiNodeInfo {
    std::string role;        // button, link, checkbox, radio, slider, textbox, combobox, heading, image, text, ...
    std::string name;        // accessible name
    std::string value;       // text field contents, slider value, chosen option
    std::string description; // aria-describedby text, read last ("Off, button, Screen reader")
    bool checkable = false, checked = false, disabled = false, password = false;
    int level = 0;           // heading level 1..6
};

// "Play, button" in the given UI language ("ru" or "en"; other languages read English role words).
std::string describeNode(const UiNodeInfo& node, std::string_view lang);
// The role word alone ("button" / «кнопка»), "" for plain text.
std::string roleWord(std::string_view role, std::string_view lang);

struct ScreenReaderSettings {
    bool enabled = false;
    bool hover = true;        // also read what the pointer moves onto (mouse players with low vision)
    bool live = true;         // read aria-live regions when they change
    std::string lang = "en";  // role words: "ru" or "en"
    bool systemVoice = true;  // host hint: speak with the OS voice when it has one (engine/platform/SystemSpeech.h)
};

class ScreenReader {
public:
    using Narrator = std::function<void(const std::string& text, bool interrupt)>;
    void setNarrator(Narrator n) { narrator_ = std::move(n); }
    void setSettings(const ScreenReaderSettings& s);
    const ScreenReaderSettings& settings() const { return settings_; }
    bool enabled() const { return settings_.enabled; }

    // Once per frame after the RmlUi context updated: focus / hover changes and live regions.
    void update(Rml::Context* context);
    // Speaks text through the narrator when the reader is on (game messages, Lua ui.announce). Returns false when off.
    bool announce(const std::string& text, bool interrupt = false);
    void readAgain();                    // repeats the last element read
    void readScreen(Rml::Context* context);   // all visible text of the shown documents, front document first
    void forget(const Rml::Element* e);  // an element is being destroyed (documents closed)
    void reset();                        // documents reloaded

    const std::string& lastSpoken() const { return last_; }
    static UiNodeInfo describeElement(Rml::Element* e);
    static bool hidden(Rml::Element* e);

private:
    void speak(const std::string& text, bool interrupt);
    ScreenReaderSettings settings_;
    Narrator narrator_;
    Rml::Element* focus_ = nullptr;
    Rml::Element* hover_ = nullptr;
    std::string focusText_, last_, lastElement_;
    std::unordered_map<const Rml::Element*, std::string> live_;
    bool primed_ = false;
};

} // namespace aiverse::ui
