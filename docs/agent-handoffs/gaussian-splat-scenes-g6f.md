# Gaussian scan Inspector · G6f

2026-12-16 · claude/project-thread-gn64qd

Before editing, checked the linked worktrees, remote tips, recent work
and open PRs. Resumed the existing scans branch. Merged main cec3f65ba5
in 48a764f7fd5dbc951086615f672b35d6016cd473 and regenerated the shared
feed from the merged records. The plan in docs/splats.md, the roadmap
and the feature manifest preceded the source edits.

Implementation ae31e2706b1ceb2d33b456d1b81f4486dc7d7e54.
The existing Studio Inspector displays the scan path and nine editable
fields. A scoped studio.setProperties request validates the complete edit
against SplatSceneDocument before changing a map. The map keeps its normal
undo, redo and save path. No new input bindings or schema. The scan asset
and existing baked collision and navigation assets are unchanged.
Refresh the visible placement and rebake when a scan moves.

Changed StudioSession.cpp and tests/StudioSessionTests.cpp under
apps/studio-native. Updated docs/splats.md, demos/splat-scene/README.md,
skills/visuals/aiverse-splats/SKILL.md, docs/features/gaussian-splat-scenes.json
and the Gaussian entry in docs/devlog/systems.json and docs/devlog/live/site.json.

## Verification

The native session test used the Inspector and test patch applied to
76d1b48ce4b0b8690b7bee7a83fe17ec8a6ba20f. A clean recording checks both
patched translation units and the separate web source mirror. Rebuilt all
five Studio session test objects serially with the Mac target flags and
-O0 -g0. Linked to the synchronized Mac libraries. No rebuild or writes
to the shared build tree. See docs/evidence/gaussian-splat-scenes-g6f.json
and its companion log for the exact command, checkout SHA and exit code.

StudioSessionTests --splats opened a temporary copy of demos/splat-scene.
Verified the path lock, default visibility, invalid edits, selection with
a missing component, stale scope, all nine edits in one Undo, Redo,
rejected stale proxy token, save and reopen with the soldier intact.
Studio Web passed 526 tests with the local collaboration test host,
typecheck and Vite build with the prior large chunk warning. The eight
Studio design system checks, skill catalog, layer guard and local site
check also passed.

The first standalone native link used older branch headers while common
libraries were changing. It exited with SIGSEGV after the first local proxy
before reaching the new edit checks. The integration header mirror initially
missed the Lua include directory and project migration header. The web
mirror initially missed type-blocks.json, the native test sources and the
brand mark. Included those dependencies and reran. The initial web run
without the collaboration host skipped five checks. The recorded run
included that host. No threshold or test exemption was added.

## Next

Repeat the native WebView garden inspection with the new controls. Earlier
evidence in d1737f5f45 shows only the read-only fields. Keep the integrated
Scans preview and older reports when combining the manifest. Mesh shadows,
visual ambient acceptance, camera-driven eviction, Android measurements,
web demo, platform and merged-tree gates remain open. No publication.
