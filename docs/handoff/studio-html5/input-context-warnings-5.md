# InputFlow 5.0 • Same-context binding warnings

Continued the registered inputflow-xr branch claude/project-thread-0lvhp4 at 50546cf22678fa64a5ec4dd519b3f412a0e063bb. A fresh merge of origin/main 5e16bb08056b090641b4e183bd44704665a82990 confirmed it was already included. No matching work in 198 registered trees or four open PRs. Roadmap inputflow/xr-ar remains in progress.

The parity inventory links Input to apps/editor/windows/InputWindow.cpp. It flags duplicate controls within each context even when that context is disabled. The WebView manual report considers active contexts together and misses this case. Add a scoped read using studio.inputConflicts on an isolated active copy. Keep the existing binding resolver, context states and manual cross-context diagnostics. Verify inactive XR.UI, left and right hands, draft updates and persistence with an isolated native Studio profile, without devices.

## Verification

Plan 826ffe063eee4bc604c500a07a385dc54ea9f99a. Code 415c5e0512e9e386c3538a5b0232065c1aa8f144.
The recorded checks on this clean commit are in docs/evidence/inputflow-xr-contexts.json.

- apps/studio-web/src/panels/ContextBindingWarnings.tsx debounces one scoped native request per changed context and drops stale replies. It shows the first three matching pairs and a count for the rest. The manual report still checks only active contexts. No runtime binding or dispatch changes.
- apps/studio-web/src/panels/ProjectToolPanels.tsx and ProjectToolPanels.css keep the four selectors usable in narrow docks. The first capture revealed overlapping fields. The final [Mac capture](captures/mac-input-xr-context.png) is a crop of the native Studio window after correcting the layout. docs/studio-html5-parity.md and docs/enhanced-input.md track this path.
- tests/studio_plugins/input_context_warnings.py opens a throwaway project with two left-hand pinch bindings under inactive XR.UI. It checks warning text, widget geometry, an empty manual report, separation by hand, no implicit writes, revert and explicit save preserving inactive status. The test plugin is limited to this profile. Early attempts used a mismatched plugin prefix and selected a preview settings disclosure. Both were fixed before acceptance.
- Reused the Mac Studio host and linked MCP from the migration stage with unchanged InputFlow bridge methods. The WebView bundle was built from this checkout in an isolated mirror using cached dependencies. Initial mirror runs missed type-blocks.json and the brand mark. Including both in their original relative locations fixed the build. npm run build passed including tsc. M denotes the local XR build, W the verified source mirror and P the compatible native host build.
- The strict migration audit counted 51 legacy window sources, 77 ImGui files, 5148 calls, no native Studio violations. These counts do not measure feature parity. The script exercised no camera, microphone, mobile device or headset. Windows and Linux UI verification, hardware testing, performance checks and main-side publishing remain pending. The legacy editor is unchanged.
