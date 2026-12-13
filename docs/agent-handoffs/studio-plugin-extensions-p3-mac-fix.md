# studio-plugin-extensions — fix forward of the Mac gate on 2cc324eb (sandboxed P3/P4, nits)

Branch: claude/project-thread-yjy40b
Tested SHA: 04fb22c0b89ab06fd2dea2a6e9b84f5cec3a1f42

## Root cause
The Mac host's decidePolicyForNavigationAction (and the Linux WebKitGTK decide-policy) applied the shell-only
whitelist to every frame. A sandbox frame navigates to about:srcdoc, which was cancelled, so FRAME_BOOTSTRAP never ran
and activate(studio) timed out after 10 s. Windows filters only top-level navigations and was not affected.

## What changed
- apps/studio-native/StudioFramePolicy.h: studioChildFrameUrlAllowed (about:srcdoc, about:blank only).
- apps/studio-native/mac/Main.mm: child-frame navigations go through that rule; main frame and new windows unchanged.
- apps/studio-native/linux/StudioWebBridge.h: also admits about:srcdoc (cannot be a top-level target).
- apps/studio-web/src/pluginSandbox.ts: the frame probes its Blob URL and falls back to a data: URL; a module that
  throws is reported once, never loaded twice.
- Plugin tab of a disabled plugin says "off" (PluginWindowPanel MissingWindow reads local status).
- Version card "Running" follows the live runtime for UI plugins (none when off, skipped or failed).
- Disable no longer waits for the catalog: refresh downloads without the folder lock (manager.py) and the quiet
  background refresh no longer disables the buttons; a stale refresh reply rereads local status.

## Tests (Linux container)
Evidence studio-plugin-extensions-p3-mac-fix-linux (exit 0): manager test (incl. refresh while the lock is held),
loader, frame policy, op calls, Chromium sandbox frame (ready + plugin error, both Blob and data: paths), tsc,
test:dock 79/79. NOT RUN: Studio CMake build, WKWebView (Mac).

## Mac re-check
P3 sandboxed menu + window frame + entityDelete refusal; P4 sandbox slot; disabled plugin tab text; Version card when
off/safe mode; Disable speed right after opening Plugin Manager.

## Next
Per-plugin build signatures (P6b, replaces index.json.sig), then P5b.
