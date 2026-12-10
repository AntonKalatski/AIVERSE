# MARKUP Stage 12I-C6C — capture and remapping lifecycle

Base 1ad9fe17cafbfeb36747a15cf2c8b4472603ec85; branch feature/markup-completion; PR #342.

Shared PanelInput now releases browser pointer capture on local reset (including unfocused/rejected RPC, explicit cancel, blur, overflow and detach). Clear logical ownership first, so resulting lostpointercapture cannot recursively cancel. Normal pointerup continues to rely on browser implicit capture release. Native MARKUP owner now requires both keyboard and button levels neutral following profile, frame or focus transitions; an explicit cancel handshake continues to establish a new neutral baseline. No physical-action interpretation added to the browser. View/lease/frame validation and native InputFlow authority unchanged.

Changed files:
- apps/studio-web/src/ui/panelInput.ts
- apps/studio-web/tests/markupPanelInput.test.mjs
- apps/studio-native/StudioPanelInputHost.h
- apps/studio-native/tests/StudioPanelInputTests.cpp
- docs/features/aiverse-markup.json
- This handoff.

Prior isolated evidence at 9b434575: 3/3 web regression tests and strict TypeScript reported in committed stage12ic6b2-panel-input.log; not evidence for this revision. New regression covers capture release after refusal, ignored stale movement, neutral handshake on next press, explicit cancel and detach; native fixture tests held remapped Cancel key until release and new press. Source inspection only; new test execution, full React/native builds, CTest, Metal, catalog and strict feature gate NOT RUN in this session. CI at base observed pending. No new skill or catalog change.

Next: run focused Mac automated acceptance with the existing external BUILD_ROOT, then real Studio Game/Scene gesture/focus/remap and packaged Debug client. Main unchanged.
