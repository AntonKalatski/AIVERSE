// No system text-to-speech on this platform yet: the screen reader uses the engine voice (VOCE).
#include "engine/platform/SystemSpeech.h"

namespace aiverse::platform {
bool systemSpeechAvailable() { return false; }
bool systemSpeak(const std::string&, const std::string&, bool) { return false; }
void systemSpeechStop() {}
bool systemScreenReaderActive() { return false; }
} // namespace aiverse::platform
