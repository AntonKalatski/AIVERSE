# MARKUP Stage 12I-C6B2 — scoped HTML5 drawing and integrated input preparation

Owner Studio/client; branch feature/markup-completion; PR #342.
Prior native drawing stage 805d1342c1e17a452418141336471095dcb82a68.
Planning 31f775d4f58850470390a79f1928c7fe3bdfb80d.
Native scoped panel actions d2ceff49612444baad1952295c399d084ba0852d.
HTML5 semantic drawing e54ca22b25ab9107510da78eda9ab6c3be0db52b.
Node constructor compatibility 084d81e6bb3bc0c30e55961f7c94ab1f193a99d8.
Final tested transport source 9b43457594051b4a27ee8bc47ed0ff5f1032849d.

Both Game and Scene MARKUP SVGs now use the shared PanelInput normalizer and asynchronous transport. Existing typed capture RPCs accept drawingInput only through a per-surface native owner bound to initiating WebView, lease, exact native FrameKey and focus, reusing StudioPanelInput precise gesture mode and existing keyboard profile. Initial neutral handshake prevents held buttons from starting a stroke on replacement frames. The native resolver emits semantic dragStart/drag/dragEnd/dragCancel without the ordinary selection travel threshold. Browser maps those points to normalized image coordinates and maintains bounded draft strokes/redactions only. Existing native export validator, PauseGate, frame capture and LivePatch transaction authority remain unchanged. No second physical action resolver.

Shared transport ignores stale generation replies, clears pending state, cancels on error/overflow/focus loss, isolates the admitted pointer, and removes all attached listeners on detach. GameMarkup cancels on image resize/frame replacement/retirement and blocks conflicting work while input is pending. Actual GUI latency, resizing, focus/capture-loss, touch and remapping remain to be tested. No configurable drawing-button UI was introduced.

Changed native/UI integration: apps/studio-native/StudioPanelInput.h, StudioPanelInputHost.h, StudioHost.h, StudioHost.cpp, tests/StudioPanelInputTests.cpp (relative to apps/studio-native); apps/studio-web/src/types.ts, src/ui/panelInput.ts, src/panels/GameMarkup.tsx, tests/markupPanelInput.test.mjs, package.json (relative to apps/studio-web); tools/markup-stage12-mac.sh, docs/markup.md, docs/features/aiverse-markup.json, docs/devlog/systems.json (planning). Native client changes in C6B1 are documented in its own handoff.

Actual verification: first exact isolated Node test exposed unsupported TypeScript parameter properties; fixed by equivalent explicit fields. Final exact source blobs tested at 9b43457594051b4a27ee8bc47ed0ff5f1032849d: 3/3 Node 22.16.0, no failures or skipped; TypeScript 5.8.3 strict noEmit on transport PASS; see docs/evidence/markup/stage12ic6b2-panel-input.log. Static check confirms previous physical draw admission is gone and all 27 focused test names/targets are registered. Full checkout DNS failure confirmed. Full native/React/Vite, CMake/CTest, real UI gesture and Metal acceptance, catalog generation/check, strict gate and merged-tree Mac quick gate NOT RUN on this changed tree. Prior formal Mac report is historical, not proof of new source.

Next: use existing external BUILD_ROOT and run bash tools/markup-stage12-mac.sh --automated-only on clean branch. Review output for private paths or credentials before sharing; do not publish raw full logs. The attempted privacy filter update was not published, so fresh formal evidence should follow an independently verified sanitization procedure. Resolve compilation and regressions, then actual native/Studio focus/rebind and interactive workflow, Agent Bridge/MCP checks and remaining feature gate categories. Main unchanged.
