# MARKUP Stage 12H-B2-C4 — Debug default enablement

Branch feature/markup-completion, PR #342.
Base 405d340637b50a48003bc903bf8068d8706e80c9.
Implementation 7cef190c4dda6362609ff18afc90c3f2885fb530.

Owner explicitly requested default enablement. Changed the CMake option AIVERSE_STUDIO_MARKUP_LOCAL_OBJECT from OFF to ON for fresh build configurations. Existing CMake cache entries keep their value; configure with -DAIVERSE_STUDIO_MARKUP_LOCAL_OBJECT=ON to update an existing OFF cache. Explicit OFF still works. Release/NDEBUG mutation guards, clean-build identity requirement, native scope, confirmation, view/frame checks, and existing owner authority are unchanged. No remote mutation permissions added.

Changed: apps/studio-native/CMakeLists.txt, docs/markup.md, docs/features/aiverse-markup.json.
Verification: fetched the committed CMake option and reviewed the unchanged source guard occurrences through GitHub. No CMake configure, native/HTML build, CTest, catalog or GPU/Metal acceptance run in this stage. Default enablement is the owner's decision, not a declaration of integrated readiness. Main unchanged.

Next: validate default-on Debug and explicit-off configurations, Release exclusion, and real native Object Preview/Accept/Rollback on the owner thread; retain the pending acceptance checklist from C3. Then continue persistent feedback history.
