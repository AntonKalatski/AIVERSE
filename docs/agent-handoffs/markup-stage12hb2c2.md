# MARKUP Stage 12H-B2-C2 — native scope provenance

Branch feature/markup-completion, PR #342.
Base 1bf6a88eaa5af61b503f63553ae4178b68649469.
Implementation 62d5e7da8fafc7db013ac75afdde77cfbaa50932.
Final code 55f1a086f859082e84fbc3265c0cc4b02ce68a62.

Implemented exact-byte game.json SHA-256 matching Agent Bridge, bounded native manifest read, per-capture 128-bit nonce from native random_device (fail closed if unavailable or entropy reports zero), and a build-time generated Git SHA for clean source roots only. No fallback identity or WebView-supplied scope. Scope is bound to the launch manifest and current runtime epoch; reset on start/restart/stop/close/lease expiry, and invalidated on manifest mismatch during draft review. Browser receives only a read-only availability flag; no nonce or raw scope. The clean Git source identity is not a binary attestation: a build must use an unchanged tree and correctly tracked dependencies. Native random_device behavior on Mac/Windows remains to be verified.

Changed: apps/studio-native/StudioHost.cpp/.h, apps/studio-native/CMakeLists.txt, StudioMarkupNativeIdentity.h, StudioMarkupBuildIdentity.cmake, CMakeLists.txt, tests/markup/markup_native_identity.cpp, docs/features/aiverse-markup.json, docs/devlog/systems.json, docs/markup.md. C1 coverage added to the manifest.

Actual checks: C1 reviewed-draft fixture re-executed from three matching Git blobs, GCC 14.2.0 Linux x86_64, 42/42 ordinary and optimized (-DNDEBUG -O2). C2 final exact CMake script blob verified and executed with CMake 3.31.6 -Werror=dev: 5/5 clean/dirty/missing Git/nested export/archive checks passed. See docs/evidence/markup/stage12hb2c2-native-identity.log. C2 C++ identity fixture authored and registered, NOT RUN. Full checkout blocked by DNS; integrated native Studio/HTML, CTest, catalog, strict gate, actual Simulation/ObjectPatchAdapter and GPU/Metal acceptance NOT RUN.

Next: validate native source build and actual Simulation fixture; replace availability-only status with explicit local Preview/Accept/Rollback controls only after approval provenance and scope consumption are checked on the actual owner thread. Recheck manifest hash immediately before Preview, bind one-shot reviewed draft and real frame, retain local before/after images, keep frame-null transaction status and fail-closed recovery. No remote or Release mutation, no new authority, no main integration.
