// Web: the Web Speech API (speechSynthesis), available in Chrome, Edge, Firefox and Safari. Browsers do not tell a
// page whether a screen reader runs (systemScreenReaderActive() == false).
#include "engine/platform/SystemSpeech.h"

#include <emscripten.h>

namespace aiverse::platform {
namespace {
EM_JS(int, aiverse_web_tts_available, (), { return (typeof speechSynthesis !== 'undefined' && typeof SpeechSynthesisUtterance !== 'undefined') ? 1 : 0; });
EM_JS(void, aiverse_web_tts_speak, (const char* text, const char* lang, int interrupt), {
    if (typeof speechSynthesis === 'undefined') return;
    if (interrupt) speechSynthesis.cancel();
    var u = new SpeechSynthesisUtterance(UTF8ToString(text));
    var l = UTF8ToString(lang);
    if (l) u.lang = l;
    speechSynthesis.speak(u);
});
EM_JS(void, aiverse_web_tts_stop, (), { if (typeof speechSynthesis !== 'undefined') speechSynthesis.cancel(); });
} // namespace

bool systemSpeechAvailable() { return aiverse_web_tts_available() != 0; }
bool systemSpeak(const std::string& text, const std::string& lang, bool interrupt) {
    if (text.empty() || !systemSpeechAvailable()) return false;
    aiverse_web_tts_speak(text.c_str(), lang.c_str(), interrupt ? 1 : 0);
    return true;
}
void systemSpeechStop() { aiverse_web_tts_stop(); }
bool systemScreenReaderActive() { return false; }
} // namespace aiverse::platform
