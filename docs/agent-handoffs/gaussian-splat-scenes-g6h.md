# G6h · Studio Scans window

2026-12-16. Resumed 4f9a916dda029cf6df7e7069f166d78c1dabe2c2.
Fetched origin/main 67f600ec70bdb2fa0ddcb474bcec596bf4272d1b.
Merge 5acb881b1ba7e629578ebc463cccf97e4faf31be combines both roadmaps.
Regenerated the only conflicting path docs/devlog/live/site.json with
python3 tools/site/build.py feed. Staged diff and privacy checks passed.
No changes to Studio, video or XR sources from this sync. No new or
modified computational loops. No CI, full build or device use.

Next verify the Scans panel with native dispatch using a temporary copy
of the garden. Check the preview, output files, placement, save and a
fresh process, then collect frames and prepare bilingual site material.

Plan commit 6ced4dee0e96a0b29abe10ea01aec5cc2fab2f93 updated
docs/splats.md, the manifest and the bilingual roadmap and feed.
The original cached Studio host lacked map placement in splat_info.
Recompiled apps/editor/core/SplatOps.cpp and engine/render/splat/
Splat{Import,Aspl,Gltf}.cpp with current splat headers, reused G6g
arm64 StudioSession, WKWebView observer and the cached Release libraries.
The first placement check expected integer coordinates. The scan is a
1x1 structure so entity_place snaps (4,5) to (4.5,5.5). Verified on disk.
A later capture failed the hit test after baking a probe changed the layout.
Scroll the placement row into view before taking the snapshot. Next run
the committed probe, validate output files and restart the app.

## Native panel result

Probe and tested checkout e99863c3d4aad2d4ebfb13c25050b4bef717d50d.
See docs/evidence/gaussian-splat-scenes-g6h.js and the two frames
-save.png / -reopen.png. Real Studio WKWebView with test-only launch
layout and snapshot observer. No mocked operations. Opened an isolated
demos/splat-scene, turned the preview, checked invalid scale feedback,
saved a 0.75 scale copy, placed it as scan #2 and called studio.save.
Fresh launch recovered (4.5, 5.5). Original scan and both original
entities preserved. The map-space mesh has 5110 triangles and the
ambient bake has one probe. Digests of map, copy, mesh, lightmap and
probe bytes matched after relaunch. Both frames visually inspected. The first run printed trailing spaces
on the reopen line. Re-record with stripped status on the site commit.
Eight design tests and site check passed. The flat map serializer
correctly omits all-dot terrain rows. This tests export, not the
appearance of shadows or ambient lighting in the game.

## Bilingual materials and integrated repeat

Site commit 844f5ed377e5f1cd2fa5989be361c3d19be4ed81 updates
docs/devlog/systems.json, docs/devlog/live/ and the 2026-12-16 entries
splats-scans-studio, xr-recording-ray and reel-metal-recording. Seven
real frames, including the two new Scans captures. No publication.
python3 tools/site/build.py check passed with 301 entries. The Russian
and English cards mark the unmerged work in progress.

docs/evidence/gaussian-splat-scenes-g6h.json and companion log cover
that same checkout. Both Scans images matched the site bytes. Repeated
the Inspector edits, visibility undo and redo, save and fresh-process
inspection with the same ScanPanel host. Eight design checks passed.
The local Mac window scope is complete. Hand back renderer, device and
publication checks separately. No CI or full build.
