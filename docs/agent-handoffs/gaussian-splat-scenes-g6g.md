# Gaussian scan Inspector G6g

2026-12-16 · claude/project-thread-gn64qd · gaussian-splat-scenes

Synced 7db41ee051ee26db75aa43ffd7a4668ffccb3c91 with origin/main
25a0faacfc5449aeab361aedf61a7bbc0989a699 in
1da54560874c37e34903ad273d71ab455ded1c37. The only conflict was
docs/devlog/live/site.json. Regenerated the feed from the combined records
with python3.12 tools/site/build.py feed after Python 3.10 rejected an
existing f-string. git diff --cached --check passed. No change to scan
APIs or map schema. CI and full Mac gate NOT RUN in this local checkout.

Next check the real Studio WKWebView with an isolated garden copy, edit all
nine fields, undo, redo, save and reopen. Keep the migration work separate.

## Mac WebView verification

Plan and tested checkout 126b45dc8f7b76e2d36214f4090787e47df4703a
updated docs/splats.md, docs/devlog/systems.json, docs/devlog/live/site.json
and docs/features/gaussian-splat-scenes.json. Evidence and manifest commit
69f316fd8f45a45c98c4c46abd0e8e52fae1d6a4 adds
docs/evidence/gaussian-splat-scenes-g6g-webview.{js,json,log.txt,png}.
No production change or migration edit was necessary.

npm run build passed including tsc in the isolated frontend mirror. The first
MCP link lacked the eight new difficulty tools. Relinking with current BalanceOps
and SplatOps passed tools/mcp/audit_registry.py (726 tools, 36 families),
tests/render/splat_ops.py and the G6f gs-session --splats check passed.
An initial dedicated CMake generation was stopped before the costly rebuild.
Mixed x86 Studio objects caused bad_alloc and crashes, and further x86 launches
stalled. A first arm64 link with current SplatOps required newer Simulation
symbols. Mixing Simulation headers crashed at selection. The successful arm64
Studio used the cached Release host and libraries, rebuilding mac/Main.mm and
StudioSession.cpp against the corresponding 7801d63e4e headers with the branch
StudioTools.h, StudioSession.cpp and Web bundle. This is a focused Inspector
verification with prebuilt dependencies, not full-tree or Scans window acceptance.

The verification shell used a nonpersistent WKWebView, isolated preferences,
a saved Hierarchy and Inspector dock and a didFinishNavigation observer running
the recorded JS via evaluateJavaScript. It polled testStatus, then took the
testRect using WKSnapshotConfiguration. Inactive inputs needed focusout.
Undo and Redo intentionally clear selection, so select entity:0 again.
The first capture was dimmed by the welcome tour. The recorded run closes it
and checks hit testing before capturing the card.

python3 tools/agents/evidence.py --id gaussian-splat-scenes-g6g-webview
passed on an isolated garden. Eight numeric edits, visibility, undo and redo
of visibility, Save, fresh process reopen, unchanged scan digest and soldier,
identical PNG on both runs. Eight design checks and site check (298 entries)
passed. check_feature.py passed without --ready. Full Mac, other platforms,
CI, shadow and ambient acceptance and publishing NOT RUN. Hand back the remaining
Scans window and renderer work for the integrated build. Next queue item XR.

## Repeat with XR and REEL

Tested c2a088a123a8bdcd301b0a090be71ac62c868fbb after shared Studio
files changed. Reused the arm64 ScanXR test host with the original web
bundle, Hierarchy and Inspector dock and G6g widget probe. The XR replay
shim was absent. docs/evidence/gaussian-splat-scenes-g6g-final.json and
its log record the same nine fields, visibility undo and redo, save and
fresh launch. Both PNG digests matched the original G6g frame and cmp
passed on the reopened view. Eight design checks and all 298 site
entries passed. The manifest retains the prior runs as historical evidence.
Scans window and renderer acceptance still need the integrated build.
