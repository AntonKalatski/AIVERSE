# Stage 5v — actual portable Preview contract execution

2026-12-05; branch `feature/studio-preview-sessions`; parent `c4455244d1796ce6c15b2c482a77287ca79d5f51`.

## Changes
- `tools/studio/verify_headless.sh`: reuse four portable C++20 Release contract executables in the full headless runner and explicit focused `--preview-only` mode. Supports CXX compiler executable, strict warnings, NDEBUG-safe assertions, pthread and temporary cleanup. Unknown arguments fail closed.
- Architecture documentation and feature manifest updated, no readiness promotion.

## Actual verification
- GitHub generic CI run [47489251135](https://github.com/chromealex/AIVERSE/actions/runs/47489251135) queued at initial check; no completed Studio-specific run available.
- Direct git ls-remote in Linux container failed exit 128 (DNS); fetched exact source through GitHub API and reconstructed in a temporary directory.
- Actual git hash-object matched all 11 parent Git blobs:
  - tests/TestCheck.h: fd05bba9eac84629863a9892278c1e0ecc1745ca
  - StudioPreviewReadback.h: d16ee8dd29b6a6e9d6ef3df517c225266ff5568f
  - tests/StudioPreviewReadbackTests.cpp: 0d4a44445096fb7c9551ed6213de1291461b5210
  - StudioSceneDocument.h: 407bae56e5f464a3eae70945557b8dff5ace1a83
  - StudioPreviewSessions.h: 0e443f4825411075edc8f8f787fd5156bcb4de3a
  - StudioPreviewDelivery.h: 777ed1ea22d62f770f28d3f61bd7e4e61cd72a42
  - tests/StudioPreviewSessionsTests.cpp: 7b849fa78f88f99de434d8197d11790b99635476
  - StudioPreviewWebOwners.h: d2550a21b19794a522abacc5af19d1683a52a181
  - tests/StudioPreviewWebOwnersTests.cpp: 2072f48568f4fb2bae40ebdcc7a41192ed4c8f26
  - StudioSceneCaptureGeneration.h: d9de8bbf7c40d42968c39077a54e3bd275522cb3
  - tests/StudioSceneCaptureGenerationTests.cpp: 7517699ab55f06d40df154aa36b385dd28a76403
  Paths except root tests/TestCheck.h are relative to apps/studio-native.
- Actual isolated GCC 14.2 and Clang 17: four direct standalone executions per compiler PASS. Actual candidate `CXX=g++ bash tools/studio/verify_headless.sh --preview-only` and `CXX=clang++ bash tools/studio/verify_headless.sh --preview-only` both PASS 4/4 (8 additional executable runs). Not synthetic CTest commands.
- Actual candidate bash -n PASS; unknown option and missing compiler both exit 2. Candidate runner git blob 39550e19284d781077252d645ce59530dedadc33.
- Full headless suite, complete React/Studio build, integrated CTest, skill catalog runtime, actual WebView/device/Undo/Hospital/Metal acceptance NOT RUN. No runtime, SDK or GPU waiver changes; no main merge.

## Remaining
Review actual hosted CI outcomes, then run `bash tools/studio/verify_mac.sh` on BUILD_VOLUME and the manual Stage 5s matrix. Portable helper contracts do not prove linked Studio runtime behavior.
