# MARKUP Stage 12I-C9B — Studio panel input linker repair

Base c8e57677dfa4398475dfd78d498d52634f83cc9b; branch feature/markup-completion; PR #342.

User-reported macOS arm64 build: Studio, aiversemcp, markup_opaque_metal and studio_scene_capture_generation linked successfully. The next target aiverse_studio_panel_input_tests failed with undefined aiverse::editor::speech::cancel(), referenced by StudioPanelInputOwners::closeSender. WebKit WKProcessPool deprecation warnings are unrelated. No CTest execution shown.

Root cause: the standalone input fixture compiles the real shared owner but lacked its speech backend translation unit. Add EditorSpeech_mac.mm and Foundation/AVFoundation/Speech framework dependencies on Apple; non-Apple builds use the existing EditorSpeech.cpp backend. The existing per-source ARC setting for EditorSpeech_mac.mm in this same CMake directory is retained. Production Studio and tests use the same platform implementation; no test assertion removed or bypassed. Fixture does not start a microphone session.

Changed apps/studio-native/CMakeLists.txt and feature manifest. Static source verification only. Mac reconfigure/link, focused CTest, Release and catalog NOT RUN after this change. Previous evidence remains historical. Re-run the existing --automated-only --with-release runner from a clean checkout and reuse the external build cache. Main unchanged.
