// The platform's own text-to-speech (VOCE S5, docs/speech.md "Screen reader"): the voice the player chose in the OS
// (rate, language, Braille-free). The screen reader uses it when the player picks the system voice, and to read the
// UI in games without audio.json. Presentation only; every call returns at once (speech is asynchronous).
//   macOS / iOS: AVSpeechSynthesizer (VoiceOver state from the OS)   Windows: SAPI 5 (Narrator state from the OS)
//   Web: Web Speech API (speechSynthesis)                             Linux: speech-dispatcher (`spd-say`) when installed
//   Android: android.speech.tts through AiverseActivity (TalkBack state from AccessibilityManager)
//   Others: none (systemSpeechAvailable() == false, the engine voice is used)
#pragma once
#include <string>

namespace aiverse::platform {

bool systemSpeechAvailable();
// lang: BCP-47 tag of the UI language ("ru", "en-US"); "" = the system default. interrupt cuts what is being said.
// Returns false when there is no system voice (the caller falls back to the engine voice).
bool systemSpeak(const std::string& text, const std::string& lang, bool interrupt);
void systemSpeechStop();
// The OS screen reader is running (VoiceOver, Narrator): games may turn their own reader on by default.
bool systemScreenReaderActive();

} // namespace aiverse::platform
