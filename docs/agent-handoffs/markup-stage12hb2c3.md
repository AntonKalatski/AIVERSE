# MARKUP Stage 12H-B2-C3 — experimental local Object review UI

Branch feature/markup-completion, PR #342.
Base 0d851dcf0ead66f245938f1b2640456da4f72bbc.
Implementation 7634ad01bb907d9eae2a7452400422b0aa5cc016.

Source implementation: explicit native shell Preview, Accept and Rollback actions, typed bridge contract and responsive local before/after comparison. A focused trusted WebView bound to the current MARKUP lease is required for a mutation. Preview consumes the stored one-shot canonical draft; the native dialog displays the target, component, field and exact before/proposed values. After approval, project hash, native scope, lease, runtime, frame and tick are checked again. Accept requires the verified frame to have been prepared for delivery to that same WebView and a separate native approval. Delivery is not human-attention evidence. Rollback does not need a current frame or project hash. The existing Session and authority adapter remain sole mutation owners. Recovery status survives missing frames and displays rollback/Stop guidance. Closing the owner WebView requests restoration. Local comparison images are not exported or sent to the agent.

Build guard: AIVERSE_STUDIO_MARKUP_LOCAL_OBJECT defaults OFF and only enables the new actions in non-NDEBUG builds. Leave OFF for regular builds. This is source integration, not runtime acceptance. No remote or Release mutation, no new authority or save behavior. Main unchanged.

Changed paths: apps/studio-native/StudioHost.cpp/.h, apps/studio-native/CMakeLists.txt, apps/studio-native/StudioMarkupFrameDelivery.h, CMakeLists.txt, tests/markup/markup_frame_delivery.cpp, apps/studio-web/src/types.ts, apps/studio-web/src/panels/GameMarkup.tsx/.css, docs/features/aiverse-markup.json, docs/devlog/systems.json, docs/markup.md.

Actual evidence: standalone C++20 frame delivery fixture 16/16 in default and -DNDEBUG -O2 with GCC 14.2.0 and -Wall -Wextra -Werror; three exact Git blob hashes checked. See docs/evidence/markup/stage12hb2c3-frame-delivery.log. Full checkout unavailable (DNS), integrated native/HTML compilation, actual Simulation/ObjectPatchAdapter, C2 native identity C++ fixture, CTest, GPU/Metal, UI capture, catalog and strict gate NOT RUN. No runtime patch publication attempted.

Next: clean checkout, build both default-off and explicitly opt-in Debug Studio, compile actual hosted GameClient and run focused MARKUP/LivePatch CTest. Verify real native dialog cancellation/reentry, view focus and destruction, hidden viewport/readback timeout, resize, stale receipt, close during preview, rollback on failure, and accepted replay/checksum parity. Exercise Studio/Metal with actual before/after captures; no default enablement until these pass. Then continue local feedback history and export.
