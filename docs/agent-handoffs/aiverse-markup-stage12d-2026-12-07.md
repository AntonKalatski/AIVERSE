# MARKUP Stage 12D — authored selection context

Branch feature/markup-completion, PR #342. Source e8b57a207a3469f1bad197a933506bdcf5ad12be; planning ffdeee7093ef5d22205e887b2cd5138ffabd0858.

Scene native lease now snapshots stable authored entity IDs from the current map at request admission. The bounded selection validator requires document owner resolution, limits 32 retained / 128 scanned / 128 bytes per ID, rejects duplicates, non-entity and unsafe identifiers. Selection is frozen; existing full document/revision guards still apply. The reviewed native export scrubs the context with the existing redaction pipeline. Both Studio Game and Scene report pixel ownership and runtime ECS/LivePatch targeting as unavailable. No new picking resolver, no ECS mutation, no new input binding, no external send. The selection is not evidence that an entity is visible or occupies a mark, and not a runtime generation.

Changed: apps/studio-native/StudioSceneMarkupCapture.h, StudioHost.h/.cpp; tests/markup/markup_scene_capture.cpp; docs/markup.md, docs/features/aiverse-markup.json, docs/devlog/systems.json.

Verification: Linux x86_64 GCC 14.2.0, five exact source blobs checked against Git; standalone C++20 with -Wall -Wextra -Werror -pthread, both ordinary and -DNDEBUG -O2 builds passed 24/24 assertions. See docs/evidence/markup/stage12d-scene-selection.log. No full checkout/strict evidence runner, integrated StudioHost build, CMake/CTest, catalog, feature gate, real viewport/clipboard/GPU or merged-tree Mac quick suite. Feature remains partial, main unchanged.

Next: bind actual same-frame render ownership to marks (do not reuse previous-frame Scene pick data), generation-checked Game ECS context and LivePatch owner, then local persistent history and reviewed issue/agent export. Complete integrated and platform acceptance before squash.
