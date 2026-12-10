# MARKUP Stage 12I-C6A — standalone InputFlow shortcuts

Owner Studio/client; branch feature/markup-completion; PR #342.
Review base 7cbbfbd4fbdadd4d11fa818f317bba3a971cb40d.
Plan 0f5cfcfda329feb9afe10dd25ce8858322cef103.
Implementation efbdde74c5ca38f6814431551fa4d43dd6d37910.
Skill and clip label update a47fffb1616fe952e1f9ccb9e9cee7acb1d7685a.

## Implementation and boundaries

Added `apps/client/MarkupShortcutInput.h` as a presentation-only owner of canonical InputFlow actions. It uses `InputFlowAdapter`, separate shortcut/clip/modal/entry contexts, Pressed triggers, stable mapping IDs, context activation seeding and exact admission of the entry widget touch. Host dispatch consumes semantic commands; the existing native PauseGate, pause callbacks, frame readback, simulation and LivePatch transaction owners are unchanged. Physical keyboard comparisons for F9/F10/Escape removed from MarkupDebugHost dispatch. Key releases and repeats for consumed shortcut presses are captured; focus loss resets adapter state and cancels unfinished stroke/redaction. Touch button hit-testing admits a single finger to its entry context; terminal events remain owned after entering/leaving.

Default toggle/clip/close bindings remain F9/F10/Escape. Optional local user-data `markup-input-profile.json` uses existing InputFlow Profile reader and stable keyboard mapping IDs (Markup.Shortcuts/1, Markup.Clip/2, Markup.Modal/3). Validated distinct keyboard keys, bounded profile file, transactional rebind; unknown/malformed profile keeps defaults. No UI for editing this profile and no change to project/gameplay profiles. Clip checkbox no longer claims F10 when customized. Native ImGui annotation drawing and HTML5 annotation gestures still require migration to semantic InputFlow ownership; do not mark Architecture ready.

Extended existing `aiverse-markup-bridge` skill with the distinct local Studio workflow, archive, reviewed agent launch, references, fresh native recheck, retention and input profile. No new skill or catalog metadata was introduced.

## Changed paths

- apps/client/MarkupShortcutInput.h
- apps/client/MarkupDebugHost.h
- tests/markup/markup_shortcut_input.cpp
- CMakeLists.txt
- tools/markup-stage12-mac.sh
- docs/markup.md
- skills/workflow/aiverse-markup-bridge/SKILL.md
- docs/features/aiverse-markup.json
- docs/devlog/systems.json (planning)

## Actual verification

Fetched the exact published source and checked that native host dispatch no longer compares platform KeyDown F9/F10/Escape, that the existing pause owner call remains, and that every runner target has matching CMake declarations (25 required CTest names, including the new markup_shortcut_input). GitHub branch updates succeeded. This is static source inspection only.

New fixture covers default press/release, repeats, held keys on context activation, focus loss and regain, independent entry touch, unrelated keys, invalid/duplicate bindings and successful remapping. C++ compilation and test execution NOT RUN. Full checkout still fails DNS resolution in this environment. Packaged Debug client, Studio native/HTML, CMake/CTest, real input/focus/rebind/touch, catalog generation/check, Metal and strict gate NOT RUN on the new code. The previous formal report remains historical and unmodified; retired its active index and reset tests/native_api to not_run because code changed. No claim of current green tests.

## Next

C6B: migrate native and Studio HTML5 annotation drawing admission/drag/cancel to shared InputFlow contexts, with exact surface/lease scope and semantic gesture tests; preserve ordinary widget/text editing. Then run a fresh full focused Mac build including the 25 cases and catalog, using privacy-safe evidence output. Review optional profile UX and actual focus/rebinding on a packaged Debug client. Existing Agent Bridge/standalone MCP audit, interactive workflow, other platforms, performance, publishing and strict/merged-tree gates are still outstanding. Main unchanged.
