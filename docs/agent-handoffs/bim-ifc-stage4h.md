# H15c.2h — opt-in ECS static collision resource reconciliation

Base 8ceea52dfc3a35536b2d78e2846a04ea50770aa3; plan 11ecf29598a3e6b1a2d05069a6d74c60fa2414f5; implementation 8b5c810a593c6b6c89d37f203009fd47f073a3a7. Adds engine/physics/StaticBoxBindings.h and StaticBoxEcs.h. StaticBoxAssetRef is copyable data-only immutable asset ID/revision and translation in Y-up metres; host resolves a unique token and boxes. Existing World::eachExistingConst and full Entity::packed generation/index are used by the opt-in wrapper; reconciliation removes stale or changed leases and creates replacements with the existing StaticBoxBatch. Missing assets or ordinary registration refusal leave no old fallback. Duplicate entity/token input clears this adapter's leases and returns failure. Owner lookup rejects dead generations and changed asset references; actual detach happens on explicit sync after structural writes/flush, before physics queries or step. Before World clear, assignment, restore or scene unload, host MUST call beforeWorldReset (packed IDs can recur); World and Scene must outlive the adapter. No external destruction of leased handles. No second world or authority. Cache is transient, not serializable; host scheduling, token namespace, immutable catalog, persistence/rollback registration and world-reset hook integration remain open. No IFC slab completeness, native export, access-policy or Hospital runtime change. Full scan and linear body owner lookup; no performance measurement. Per-entity registration rollback is not an atomic world transaction or exception safety guarantee for Scene internals.

Actual isolated Linux: git ls-remote failed DNS. Reconstructed previous StaticBoxBatch.h matched Git blob 4c2d07f96d0bf62f0f808679afdf80c8a20c4d46. Compiled exact new standalone header and fake-backend fixture with:
```sh
g++ -std=c++20 -Wall -Wextra -Werror -pedantic -DNDEBUG -I. tests/physics/static_box_bindings.cpp -o "$BUILD_ROOT/batch-gcc"
"$BUILD_ROOT/batch-gcc"
clang++ -std=c++20 -Wall -Wextra -Werror -pedantic -fsanitize=address,undefined -fno-omit-frame-pointer -I. tests/physics/static_box_bindings.cpp -o "$BUILD_ROOT/batch-clang"
"$BUILD_ROOT/batch-clang"
```
Both executables ran and printed PASS for 3 groups: generation reuse/order/unchanged/removal; changed revision/failure rollback/missing assets/duplicate tokens; explicit reset/scope teardown. Exact tested Git blobs StaticBoxBindings.h 4fab559963a02d4dd34e5934dfd66475b2012f66 and static_box_bindings.cpp 32bde5d7d5496a948d67ce23047fc45c5f174299, verified against uploaded objects. StaticBoxEcs.h a90ac0b185cf7d15eabd709673390fde118dbfac and actual World+Scene fixture 27f00729b4b2e40011fd7218b7668f44e2aba0f6 authored, NOT COMPILED or RUN. Full checkout, clean-commit evidence harness, catalog check, IFC, Studio, native/ECS, Box3D, Metal and Mac merged-tree acceptance NOT RUN. Manifest remains not_run; main unchanged.

Next verification on full checkout configured with AIVERSE_ENABLE_PHYSICS and AIVERSE_BUILD_TESTS:
```sh
cmake --build "$BUILD_ROOT" --target aiverse_static_box_batch_test aiverse_static_box_scene_test aiverse_static_box_bindings_test aiverse_static_box_ecs_test
ctest --test-dir "$BUILD_ROOT" -R '^static_box_(batch|scene|bindings|ecs)$' --output-on-failure
python3 tools/skills/catalog.py check
```
Then wire to the existing host scheduler/reset hooks, register immutable reference persistence and asset catalog resolution, verify real contacts and teardown, prove complete IFC slab inventory, and only then pin a compatible SDK revision. No release claim.
