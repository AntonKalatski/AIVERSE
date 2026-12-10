# MARKUP Stage 12I-C3B1 — one-shot native capture intent gate

Owner Studio; branch feature/markup-completion; PR #342.
Base fb137135787d52519929786eb16aa531f26066d1.
Planning 93a155603517046fc33cd791d34e6029aab027e6.
Gate implementation a8f7211a57d4191c9d781ea84c51db9dcfc68c15.

StudioMarkupFreshRecheck is a native in-memory, bounded single intent, not a capture owner. It binds the initiating view, project, original content ID, run, surface and 120-second deadline. A successful new matching focused capture start binds its capture view and native lease. Only matching reviewed preview ID and valid native FrameKey can be consumed once by the save path. Wrong scope, stale key/preview, wrong view, focus, second start, retirement, cancellation and expiration fail closed. No archive bytes, prompts, credentials or provider task IDs are stored here.

Changed: apps/studio-native/StudioMarkupFreshRecheck.h, tests/markup/markup_fresh_recheck.cpp, CMakeLists.txt, docs/features/aiverse-markup.json; planning also changed docs/devlog/systems.json.
Actual isolated verification: 46/46 in default and -DNDEBUG -O2 GCC 14.2.0 C++20 with -Wall -Wextra -Werror; three exact source Git blobs, see docs/evidence/markup/stage12ic3b-fresh-capture.log. Full CMake/CTest and host/native GPU acceptance NOT RUN. The gate is separately testable and remains unchanged in C3B integration.
Next: connect existing native Game and Scene capture/preview/save paths, durable journal receipt and typed History UI (implemented in C3B continuation).
