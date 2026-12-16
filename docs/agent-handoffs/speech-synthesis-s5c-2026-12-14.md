# speech-synthesis (VOCE) — Stage S5c handoff, 2026-12-14

Owner: audio + platform. Branch `claude/project-thread-56mb4r` (main frozen until the v4.1.0 tag: land after the freeze). Tested commit `fd253e287dd37dfbf5631272b9d1c21dfd5728da`.

## Done
- Android system voice: `platform/android/template/app/src/main/java/com/aiverse/platform/SystemSpeech.java` (android.speech.tts, async init with a 16-line pending queue, QUEUE_FLUSH on interrupt, language from the UI tag), `AiverseActivity` methods `ttsAvailable`, `ttsSpeak`, `ttsStop`, `screenReaderActive` (AccessibilityManager touch exploration = TalkBack), shutdown in onDestroy. `engine/platform/android/PlatformAndroid.cpp` implements `SystemSpeech.h` over them (JNI on the game thread, exceptions cleared so an older activity just reports no voice); CMake adds no backend file for android.
- Main menu (`engine/assets/ui/menu.rml`) section «Доступность»: screen reader off / on, voice system / game (`screenReaderVoice`), read under pointer (`screenReaderHover`); keys `menu.accessibility`, `menu.reader_voice`, `menu.voice_system`, `menu.voice_engine`, `menu.reader_hover` in all 9 languages. Client binds them, applies, saves `accessibility.cfg` (`GameClient::saveScreenReader`), stops the system voice when switching to the game voice.
- Docs: `docs/speech.md`.

## Tests (real)
- Linux: `ctest -R "i18n_text|system_speech|aiverse_ui_viewport_tests"` 3/3 passed after merging the latest main; client objects GameClient.cpp.o and ClientUi.cpp.o compile; a Python check finds the 5 new keys in all 9 tables.
- NOT RUN: Android (no NDK / android.jar in the container: SystemSpeech.java and the JNI part are not compiled), TalkBack and device voices; Mac gate for S5b still pending with the coordinator.

## Next
- S6 external / neural voices, S7 Studio / MCP / skill, S8 web demo; land after the v4.1.0 freeze.
