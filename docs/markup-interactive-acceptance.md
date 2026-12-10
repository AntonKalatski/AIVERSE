# MARKUP interactive acceptance — synthetic local project

This is an operator procedure, not a passed result. Use the clean Debug Studio and Release player built by tools/markup-stage12-mac.sh. Do not use a personal game, customer assets, production credentials or a network match. No agent should be launched without the operator's explicit review and native confirmation.

## 1. Prepare and launch

From the engine checkout, select an existing external scratch directory:

```bash
python3 -B tools/markup-prepare-acceptance.py --root $BUILD_VOLUME/AIVERSE-builds
```

Open the printed project directory in Studio. On macOS, if using the existing runner build:

```bash
open -na $BUILD_VOLUME/AIVERSE-builds/markup-stage12-arm64/native/apps/studio-native/AiverseStudioHTML5.app --args --project "$PROJECT"
```

Set PROJECT to the printed directory first. The exact application path can differ with the CMake generator. Open the Controls map and start a locally controlled game. The fixture derives from the existing client-command-controls demo, with one friendly scout at [8,8], a friendly tower at [14,8], and another tower at [21,12]. F6 selects/focuses the scout in the stock game. The deliberate authored discrepancy is scout [8,8] instead of intended [10,8]. No engine or original demo files are modified by preparation.

## 2. Capture and input

- G1: Start Game MARKUP while running. Wait for actual captured frame; confirm gameplay tick stays fixed. Draw pen, rectangle, ellipse and arrow; undo one. Draw a redaction and review the export. Marks must not start in letterboxing; cancellation while dragging, focus loss and resize must discard the unfinished gesture. Resume must restore the prior pause state. Repeat from an already paused game.
- G2: Refresh the frame; prior marks and preview must disappear. Close during a pending capture and confirm no stale overlay or unintended resume. Stop/restart while the old capture is active; a new game must not inherit the lease. Reject uncontrolled sessions if such a session is available; otherwise record not run.
- S1: Open the same map in Scene and repeat annotation/export/resize and cancel. Confirm no game mutation from Scene capture. Save a separate reviewed Scene record.
- G3: Save Game feedback about the scout's position. Use a comment identifying the expected coordinate and the map file; place a mark around the scout. Review redacted text/image, then Save local feedback. Open History without a running game; reopen both Game and Scene records, copy text and export a local JSON bundle. Verify redacted bytes and no automatic submission. Do not share the raw capture or exported file publicly.

## 3. Native Object preview and rollback/accept

- O1: In a fresh Game capture mark the visible scout and review export. If native certified opaque ownership is available, choose Inspect for the scout. Verify entity identity and current registered fields. Use Transform.pos (mobile only), preserving the displayed Y and changing X by a small valid amount, or Unit.hp to a positive in-range value as a fallback. Record the actual field and old/new values. If ownership, reader, or local Object scope is unavailable, record BLOCKED with the native reason; do not use projected-only candidates or bypass authority.
- O2: Review Object draft, then Preview local change and approve natively. Inspect Before/After and confirm paused tick, no unrelated edit, verified frame before Accept is enabled. Rollback and verify original value/presentation. If rollback cannot be verified, retain recovery/stop rather than resuming an unresolved world.
- O3: Repeat with a fresh reviewed draft; Accept explicitly after verified readback. Save metadata-only outcome, or independently redact the final frame, Review Before / Final and Save reviewed comparison. Reopen the read-only paired archive. Check no authored map write occurred. Stop/restart restores the authored scout position. No automatic agent send.

## 4. Agent and independent visual recheck

- A1: Open original Game feedback in MARKUP History, Prepare agent request, inspect the exact text. In the disposable project only, request: "Change only the local scout position in maps/controls.json from [8,8] to [10,8]. Do not modify the engine, other projects, or other map fields. Report the exact change." If necessary add this to the original feedback comment and save a new reviewed record. Select the configured local client and explicitly approve Send reviewed request. Record local run ID and state; no image is sent automatically.
- A2: Open Agent panel; confirm one launch, then Refresh runs after exit. Check the actual map diff locally; only the one coordinate should change. No automatic retry when submission confirmation is uncertain. Exit zero is not a visual pass. If CLI/project context is unavailable, record BLOCKED rather than claiming success.
- A3: Reload the changed map and restart local game. From the exited run, Arm fresh native capture and confirm; capture the same surface and reproduce the view within the two-minute intent. Mark, review and Save local feedback. Refresh History, verify native post-exit receipt, Load comparison, inspect both images and select your actual verdict. Confirm verdict natively. If the receipt expires, explicitly re-arm. Do not convert a manual archive into native evidence. Check duplicate/same-record/wrong-surface candidate refusal.
- A4: Optional GitHub reference only if a real authorized reference exists; do not create or invent an issue/PR for this fixture. Test retention: archive referenced by run should refuse deletion; receipt with verdict should refuse removal until verdict is removed. Remove verdict, then receipt, then run metadata using confirmations, and remove disposable records. Reopen History. No remote deletion or automatic cascade.

## 5. Standalone Debug, Release and measurement

Use the standalone player (Studio's Launch standalone player or the actual packaged Debug application). With default bindings F9 opens MARKUP and F10 toggles clip outside the modal; test close/Escape, redraw, clipboard text/image or documented fallback and prior pause. Browse an earlier clip frame, confirm marks/comment/pixel masks are cleared and text scrub terms preserved, confirm only local copy/save is available on historical frames, then return to the live frame. An outstanding live feedback/patch session must be closed before clip browsing. Check both directions of frame switching. For Release use a separately built packaged Release player with the same project: F9/F10 must not enable the development MARKUP overlay or bridge. A compile pass is not proof of runtime exclusion; inspect behavior without sending any data. If the runner built with content bundling disabled, use the normal packager with the disposable project rather than treating an incomplete bundle as a runtime failure.

Record Mac model, GPU/backend, build SHA/configuration, resolution, map and camera, and fixed render settings. For each of three repetitions use the same local game/camera: warm up, observe 30 seconds with clip off, then 30 seconds with clip on. Use existing renderer statistics and OS memory tools; record CPU/GPU frame time where available, process RSS and peak RGBA payload separately. Open Debug MARKUP and record clip requests/stored/discarded/timeouts, observed readback wall time, CPU downscale last/peak and peak ring payload. The default ring limit is 48 MiB of retained RGBA, not process RSS or transient GPU memory. Record actual observed overhead relative to the same Debug clip-off baseline; Release is a separate build baseline, not a claim that the difference is solely MARKUP. Do not infer frame timing from CTest wall time or claim a GPU duration from the readback wall-time counter. Report unavailable measurements explicitly. Check ring remains bounded and recording can be disabled. Any agreed performance thresholds must be set before classifying workload PASS; no universal FPS threshold is assumed.

## Evidence template

Record exact tested source SHA, project fixture source SHA, date, hardware/OS, configuration and operator. For G1–G3, S1, O1–O3, A1–A4, standalone Debug, Release exclusion and performance, record PASS / FAIL / BLOCKED / NOT RUN with observed result, exact native message and privacy-reviewed screenshots if appropriate. Separate a synthetic MCP pass from a real CLI launch. Include measured baseline and clip-on values, and whether the same scenario was reproduced. Do not publish private paths, raw logs, credentials or user data. Preserve any failure rather than retrying until a green screenshot appears.

This procedure does not cover Android/iOS clipboard, Vulkan native GPU parity, HTTP/TLS device bridge, cross-process archive locking or full merged-tree readiness. Track those independently. Remove the disposable project only when finished; preparation and this guide perform no deletion.
