# RmlUi 6.1 to 6.3

Base: upstream main 4dda601c6e. Branch `feature/rmlui-6.3`. Requested in issue #586 (roadmap target 4.2.0).

Commits:
- a47292e57e: RmlUi: vendored copy updated to 6.3 (local changes carried over)
- 0c836dd87d: UI: RmlUi 6.3 adaptations and tests
- 163d2cac6e: docs: manifest, roadmap and handoff for rmlui-6-3 (this handoff, `docs/features/rmlui-6-3.json`, feature-policy entry, roadmap entry `ui/rmlui-6-3`, regenerated `docs/devlog/live/site.json`)
- the follow-up docs commit that corrects this handoff and the manifest test note

## Swap

The subset was swapped mechanically, not hand-merged: the vendored directories were deleted and the same subset was extracted from the RmlUi tag `6.3` (`git archive 6.3`). The subset is unchanged:
- `Include/` without `Include/RmlUi/Lottie` and `Include/RmlUi/SVG`
- `Source/Core` without `Source/Core/FontEngineDefault`
- `Source/Debugger` and `Source/Lua`
- `LICENSE.txt`

The upstream `CMakeLists.txt` files are omitted as before, except the unused ones in `Source/Core/Elements` and `Source/Core/Layout`, which the 6.1 copy also kept. Then the local changes below were applied again.

`diff -rq <RmlUi 6.3 archive> third_party/rmlui` (acceptance list):

```
Only in rmlui-6.3: .appveyor.yml
Only in rmlui-6.3: .clang-format
Only in rmlui-6.3: .editorconfig
Only in rmlui-6.3: .github
Only in rmlui-6.3: .gitignore
Only in rmlui-6.3: Backends
Only in rmlui-6.3: CMake
Only in rmlui-6.3: CMakeLists.txt
Only in rmlui-6.3: CMakePresets.json
Only in rmlui-6.3: Dependencies
Only in rmlui-6.3/Include/RmlUi: Lottie
Only in rmlui-6.3/Include/RmlUi: SVG
Only in third_party/rmlui: README-vendor.txt
Only in rmlui-6.3: Samples
Only in rmlui-6.3/Source: CMakeLists.txt
Only in rmlui-6.3/Source/Core: CMakeLists.txt
Files rmlui-6.3/Source/Core/Element.cpp and third_party/rmlui/Source/Core/Element.cpp differ
Files rmlui-6.3/Source/Core/ElementMeta.h and third_party/rmlui/Source/Core/ElementMeta.h differ
Only in rmlui-6.3/Source/Core: FontEngineDefault
Only in rmlui-6.3/Source/Debugger: CMakeLists.txt
Only in rmlui-6.3/Source: Lottie
Only in rmlui-6.3/Source/Lua: CMakeLists.txt
Files rmlui-6.3/Source/Lua/ElementStyleProxy.cpp and third_party/rmlui/Source/Lua/ElementStyleProxy.cpp differ
Only in rmlui-6.3/Source/Lua/Elements: CMakeLists.txt
Files rmlui-6.3/Source/Lua/Interpreter.cpp and third_party/rmlui/Source/Lua/Interpreter.cpp differ
Only in rmlui-6.3: SVG
Only in rmlui-6.3: Tests
Only in rmlui-6.3: Utilities
Only in rmlui-6.3: changelog.md
Only in rmlui-6.3: contributing.md
Only in rmlui-6.3: readme.md
```

## Local changes

Kept. All of them are listed in `third_party/rmlui/README-vendor.txt`; before this change only the first was listed there.
1. Font engine: `FontEngineDefault` (FreeType) is not vendored, and engine/ui provides the stb_truetype engine.
2. `Source/Lua/Interpreter.cpp`: scripts load in text mode only (`luaL_loadbufferx(..., "t")`).
3. `Source/Core/Element.cpp` and `ElementMeta.h`: a new `style` attribute replaces the previous one, as in HTML (from 3e7157e9fb).
   - In 6.3 a style attribute can also set custom properties (`--x`) and `var()` shorthands.
   - `ElementMeta` now records all three kinds the last attribute set.
   - A new value drops the ones it no longer lists, and removing the attribute drops all of them.
   - Properties set through the style API are kept.
4. `Source/Lua/ElementStyleProxy.cpp`: an empty Lua style value removes the inline property (from 3e7157e9fb).

Dropped, because they are already in 6.3:
- The #371 backport of RmlUi b744eb855b and the #573 backport of RmlUi 72437a0763 (RmlUi #968). `git merge-base --is-ancestor <sha> 6.3` succeeds for both. In 6.3, `SetOwnerDocument(document, force_set)`, `~ElementDocument` and the meta-before-children order in `~Element` are upstream code.
- The `#include <cstdint>` in `robin_hood.h` (c67a8b1c25). 6.3 has it at line 43.

## Build wiring and licences

- No new source directories between 6.1 and 6.3. The new files (`BoxShadowCache.cpp`, `ScriptInterface.cpp`, `Debugger/ElementDataModels.cpp`) are matched by the existing globs.
- The `Source/Core/CMakeLists.txt` diff only removes `RMLUI_CUSTOM_RTTI`, which the engine never set; RTTI support is now detected automatically.
- `RMLUI_VERSION` is now `"6.3"`.
- 6.3 removed the license header from every source file (RmlUi 80300021: the root LICENSE.txt covers all RmlUi code).
  - The ten embedded RmlUi notices in `third_party/notices.json` (Config.h, Animation.h, Matrix4.h and others) are removed, because that text no longer exists.
  - The OFL notice of the debugger font in `FontSource.h` moved: offset 14, new sha256.
  - `tests/notices/notices_test.py` no longer expects "Markus Schöngart", whose name was only in the old Matrix4.h header.
  - `docs/third-party-notices.md` is updated.
  - This is a licensing judgement that follows upstream; the owner may want to confirm it.

## API changes

- 6.2 lists no breaking changes. 6.3 lists: C++17, possible layout changes (scroll area of scroll containers, dp-scaled form controls), SDL/GLFW backends (not used), `RMLUI_CUSTOM_RTTI` removed (not used), and a new `Element::IterateLocalProperties` signature (not used).
- `FontEngineInterface` gained `LoadFontFace(file, face_index, family, style, weight, fallback)` for RCSS `@font-face`. `UiFontEngine` now implements it, and the old file overload forwards to it. Otherwise clang's `-Woverloaded-virtual` would flag the hidden overload, and `@font-face` would fail.
- The other interfaces the engine implements changed only in their comments and license headers: RenderInterface, SystemInterface, FileInterface, EventListener, Decorator, DecoratorInstancer. `Plugin` gained data-model callbacks with default implementations; the engine has no Plugin subclass.

## Touch scrolling (issue #586)

- No code outside `third_party` calls `Rml::Context::ProcessTouchStart/Move/End/Cancel`. This was checked across engine, apps, platform, libraries, demos, examples and tests.
- `UiLayer` turns touch into mouse moves and button 0 press/release. The pan and the fling are its own: `UiTouchScroll.h` plus `UiLayer::moveTouchScroll`, which calls `SetScrollLeft`/`SetScrollTop` on the box it picked.
- RmlUi's touch scrolling (`ScrollController::InstantScrollOnTarget`) and touch inertia (`ScrollController::ActivateInertia`) are reached only from `ProcessTouchMove` and `ProcessTouchEnd`. They are never active, so one gesture never has two scrollers.
- The other `ScrollController` modes are smooth scroll and autoscroll:
  - Autoscroll needs mouse button 2, and `UiLayer` only sends button 0.
  - Smooth scroll comes from the mouse wheel. `UiLayer` stops its own fling on a wheel event.
  - `ScrollIntoView` runs on `ElementDocument::Show` focus and on keyboard navigation, not on a pointer press.
- One remaining overlap existed in 6.1 too and is not changed here: a wheel smooth scroll still running when a finger starts a pan on the same box. At most it moves the box for the rest of that short animation; the pan then sets the position again.
- Proof: the code path above (nothing feeds `ProcessTouch*`), plus the existing checks in `tests/ui_touch_scroll.cpp` (part of `aiverse_ui_viewport_tests`). They check that a 120 px drag moves the list by 120 px, not twice that, and that a drag or flick over a button does not click it. Both pass on 6.3.
- New check: after a fling is caught mid-list, 20 more updates over about 100 ms leave the list in place. This only guards against regressions. It cannot tell the two scrollers apart, because a touch on the box would also stop RmlUi's inertia (`ProcessTouchStart` resets the scroll controller).

## Tests (Windows MSVC, Debug, local)

Built: `aiverse_ui_viewport_tests`, `aiverse_ui_sprite_tests` and `aiverse_client`, which compiles `ClientUi.cpp`, `Lobby.cpp` and the rest of the client UI. The build had no errors.

```
1/4 Test #268: ui_sprites .......................   Passed   14.51 sec
4/4 Test #272: aiverse_ui_viewport_tests ........   Passed    1.32 sec
screen reader: 0 failures
touch scroll: 0 failures
embedded UI: 0 failures
```

- `ui_constructor_review` and `ui_sprites_mcp` did not run, because their tools (`aiverse_ui_sprites`, `aiversemcp`) were not built. Neither links RmlUi.
- `livepatch_ui`, `xr_world_ui` and `markup_ui_coverage` do not link RmlUi either.
- The notices script itself only runs on POSIX (`os.uname`, `/` paths). Its inventory check was replayed on Windows with the same logic: 49 entries, 0 failures.
- `aiverse_ui_viewport_tests` logs one RmlUi debug assert: "RenderInterface is being destroyed, but it is still actively referenced". It comes from the multi-layer part of the test: a further layer's renderer is destroyed after `RemoveContext` while RmlUi still holds its render manager. The assert, `HasRenderManager` and `UiLayer::shutdown` are unchanged from 6.1, so this is believed to be pre-existing. A 6.1 build was not run to confirm it.

## Linux, MinGW and web CI (fork, with the then-open build fixes for main merged in)

- Linux clang with AddressSanitizer + UndefinedBehaviorSanitizer, full build, `ctest -R "(ui|rml|notices)"`: 31 of 31 pass
  (including `aiverse_ui_viewport_tests`, `ui_sprites`, `ui_sprites_mcp`, `ui_constructor_review`), no sanitizer report.
- Linux gcc, full build with `-Werror`, same ctest selection: 31 of 31 pass.
- Windows MinGW (cross, Wine): full build passes; `aiverse_tests` under Wine: 279958 checks, 0 failed.
- Web (Emscripten): build and web smoke test in Chromium pass. Size against the same CI build of main 4dda601c6e:
  `index.wasm` 15 324 057 -> 15 374 973 bytes (+50 916, +0.33 %; gzip -9 +18 097, +0.30 %); `index.data` and `index.js`
  unchanged. The growth is RmlUi's own new code (RCSS variables in `ElementStyle`, colour functions, touch handling in
  `Context`, the box-shadow cache): reachable, so LTO keeps it.

## Not run

- `tests/notices/notices_test.py` on Linux: it runs in the upstream `ci.yml`, not in the fork's verify run.
- macOS, iOS, Android: not run.
- Not compiled locally: `aiverse_editor` (`GameHud.cpp`), the library showcase, studio-native, `demos/xr-room`, `aiverse_app_rml_compile`. `AIVERSE_BUILD_EDITOR` and `AIVERSE_BUILD_LIBRARY_SHOWCASE` are off by default, so CI may not compile those two either. All `Rml::` names those files use exist in the 6.3 headers; member calls were not checked.
- The `@font-face` overload compiles but no test uses it. The Lua empty-value change (local change 4) has no test, as before.
- 6.3's layout changes (scroll container area, dp-scaled form controls) were not checked visually in the main menu, lobby or modals.

## Next step

Review; squash into main. A look at the main menu, lobby and modals on a touch device is still open.
