# speech-synthesis (VOCE) — Stage S5b handoff, 2026-12-13

Owner: audio + platform (system voices). Branch `claude/project-thread-56mb4r`. Tested commit `f1209db81fde459ba0950d2e4b3446615384f63b`. S5 is in main (#531).

## Done
- `engine/platform/SystemSpeech.h` + `engine/platform/speech/`: `systemSpeechAvailable`, `systemSpeak(text, lang, interrupt)`, `systemSpeechStop`, `systemScreenReaderActive`. Backends: Apple (AVSpeechSynthesizer, voice for the UI language; VoiceOver state via UIAccessibilityIsVoiceOverRunning / NSWorkspace isVoiceOverEnabled), Windows (SAPI 5 ISpVoice async, SPF_PURGEBEFORESPEAK; Narrator via SPI_GETSCREENREADER; links ole32), Web (speechSynthesis), Linux (`spd-say` via posix_spawnp, no shell, cancel waited for so it lands before the next line, only own children reaped), None (Android and others). CMake picks one per AIVERSE_PLATFORM next to haptics.
- Client: narrator tries the system voice first when `settings.systemVoice` (default; `game.json` `accessibility.screenReaderVoice: "engine"` or `accessibility.cfg` `screenReaderSystemVoice 0` turns it off), else VOCE. With no saved choice and VoiceOver / Narrator running, the reader starts on.
- Engine pause menu (`engine/assets/ui/hud.rml`): row "Screen reader: off / on" bound to `screenReader`; keys `pause.on`, `pause.screen_reader` in all 9 engine languages.
- `UiScreenReader`: `aria-describedby` text read last (trailing colon dropped).
- Docs: `docs/speech.md`, `docs/game-format.md`; devlog entry `2026-12-13-voce-screen-reader` updated.

## Tests (real)
- `python3 tools/agents/evidence.py --id speech-synthesis-s5b-system-speech -- $BUILD_ROOT/aiverse_system_speech_tests`: 7 passed (fake `spd-say` records argv: text with shell metacharacters is one argument, `-l ru`, `-C` before the next line, empty text refused).
- `python3 tools/agents/evidence.py --id speech-synthesis-s5b-ui-tests -- $BUILD_ROOT/aiverse_ui_viewport_tests`: screen reader 0 failures (adds the aria-describedby check).
- `i18n_text` passed; a Python check confirms `pause.on` / `pause.screen_reader` in all 9 tables. Client objects (GameClient, ClientUi, GameClientInput, ClientScript) and `aiverse_runtime` (Linux backend) compile.
- After landing (main 3edf6ae0): Windows backend compiles with MinGW-w64 g++ (`-std=c++20 -c`), undefined imports only CoCreateInstance / CoInitializeEx (ole32, linked) and MultiByteToWideChar / SystemParametersInfoW (default libs). Web backend compiles and links with emsdk latest; a test program in node reports no system voice (fallback path), in headless Chromium (Playwright) `systemSpeechAvailable() == 1`, `systemSpeak` returns true.
- NOT RUN: Apple backend (Mac quick gate queued by the coordinator), MSVC build, real voices on devices.

## Next
- Android TextToSpeech backend (needs a Java listener in the Android activity glue), then S6 external / SYNAPSE voices, S7 Studio / MCP / skill, S8 web demo.
