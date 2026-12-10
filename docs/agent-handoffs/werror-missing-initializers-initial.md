# gcc/clang -Werror: main builds again

Base: main at 27dae8195f. Code commits ce0726bb85 (initializers, optional) and deb280129b (test rules strings).

## Problem

A `-Werror` build of main fails on gcc, clang and Emscripten:

- missing field initializers: `engine/game/Native.cpp:68` (`NativeModules::Entry::code`), `examples/native/universal_ai_gather/native/CommunityStory.h:33-34` (`SceneChoice` `conditions`, `effects`, `cues`), `tests/livepatch/object_patch.cpp:168`, `:207` (`ObjectPatchHost::changed`), `tests/livepatch/logic_patch.cpp:177` (`LogicPatchHost::beforePrepare`);
- gcc `-Wmaybe-uninitialized` on the `incumbent` optional in `libraries/include/aiverselib/BehaviorGroupEcs.h:50`;
- gcc `-Wunused-variable` after the test split (37c35808ce): `tests/UnitTests.h` `kDungeonRules`, `kFxRules`, `kBwRules` and `tests/UnitTestsRaid.h` `kRaidRules` are defined in every test unit that includes the header and unused in most of them.

## Change

- `engine/game/Native.h`, `engine/livepatch/ObjectPatch.h`, `engine/livepatch/LogicPatch.h`, `libraries/include/aiverselib/mechanics/NarrativeScenes.h`: the members callers may leave out get a `{}` default initializer. Same values as before; callers unchanged.
- `libraries/include/aiverselib/BehaviorGroupEcs.h`: `updateAiGroupPlan` passes the optional straight to `proposeAiGroup`, as `BehaviorOrganization.h` already does.
- `tests/UnitTests.h`, `tests/UnitTestsRaid.h`: the four rules strings are `const char* const`. gcc does not report an unused const variable under `-Wall`; nothing assigns these pointers.

## Tests

No new test: the build is the check.

- Fork CI, WERROR ON, on main 61bf38b45 + ce0726bb85 (run 47571501462): Linux x64 gcc, Linux x64 clang, Linux arm64 gcc and web build and reach their tests.
- Fork CI on 27dae8195f + ce0726bb85 (run 47636643076): web builds, smoke passes; gcc stopped at the unused rules strings (fixed by deb280129b); clang built; its tests stopped at 156/697 when the run ended on the gcc failure (only `macro_appearance_shaders` failed up to there, as on main, #322).
- Fork CI on 27dae8195f + deb280129b (run 47640138126): gcc and clang build; 695 of 697 tests pass on each. `macro_appearance_shaders` (#322) and `aiverse_battle_tests` (aborts at start, also on main) fail. The first clang attempt was killed at test 156 (`rt_hit_lighting_vulkan` running); the re-run passed it.
- Tests failing on main without this change are listed in the PR (#326).

## Not run

macOS, Windows MSVC, Android.

## Next step

Mac quick gate on the merged tree.
