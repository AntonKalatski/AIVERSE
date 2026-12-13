# Museum Windows package with the licensed third-party assets (2026-11-30)

Branch `museum/windows-assets` from `origin/museum/windows-final` (40689b771). Follows
`museum-windows-build-2026-11-29.md`. Owner decision 2026-11-30: the MetaHuman characters (usable in any
engine since UE 5.6, credit "MetaHuman © Epic Games, Inc."), the Sketchfab weapons / hands (CC BY 4.0 with
attribution) and the CMU walk captures (may be included in products, not resold as raw data) ship inside
the museum app. The previous packager refused them; that refusal is gone. Raw files stay out of git.

## Commits

- 1a8653baa — assets in the package (code + workflow).
- dbd46f09f — the CMU walks are packaged and credited only when scene.json uses them (they drive only the
  MetaHuman walkers; without MetaHumans the procedural walkers use the generated walk).

## What changed

- `tools/renderbench/museum_assets.py` (new): `<downloads> <scene>`. Checks every `*.zip` /
  `*.contents.sha256` against the release's `SHA256SUMS` (unlisted or mismatched: stop), unpacks
  `museum-metahumans.zip` into `<scene>/metahumans` (exactly the 8 files whose SHA-256 is pinned in the
  script: ada, bo, bruce, taro `model.glb` + `mh_materials.json`; Draco must already be decoded) and writes
  `<scene>/metahumans/index.json` with paths relative to that folder; optional `museum-weapons.zip`
  (`fps_pistol_animations.glb`, `t77_handgun.glb`, `akm.glb`) into `<scene>/weapons`. Prints
  `export AIVERSE_MUSEUM_METAHUMANS=...` / `export AIVERSE_MUSEUM_WEAPONS=weapons`. Missing zips are logged.
- `tools/renderbench/museum_assets_release.sh` (new, owner side): zips the decoded MetaHumans from
  BUILD_VOLUME and the weapons from `demos/museum/assets-incoming`, writes the manifests, creates the draft
  release `museum-assets-2026-11-30` ("museum-assets (private build inputs)", target main) if missing and
  uploads / replaces the assets through `uploads.github.com`.
- `museum_rooms/range__vivid.py` (VIVID agent's file, path handling only): index.json paths resolve
  against the index's folder; a package / materials / mocap file inside the scene folder is written into
  scene.json relative to the scene (`metahumans/ada/model.glb`, `mocap/07_01.bvh`), outside it stays
  absolute (Mac run.command keeps BUILD_VOLUME paths, unchanged behaviour).
- `museum_rooms/range.py`: `AIVERSE_MUSEUM_WEAPONS` = weapon folder relative to the scene (default
  `../assets-incoming`, the Mac layout).
- `museum_package.py`: no refusal; drops `tooling/` (node decoder) if present; README section
  "Third-party content in this build" and THIRD-PARTY-NOTICES.txt entries are generated from what the
  packaged scene really carries (MetaHuman credit + terms, CMU acknowledgement + terms + trial URLs, CC BY
  4.0 title / author / URL / changes per weapon); size report per top-level part and scene sub-folder.
- `.github/workflows/museum-windows.yml`, job `scene`: `permissions: contents: write` (only there: drafts
  are visible only with write access; used read-only), lists releases via REST, downloads the assets of
  the `museum-assets-2026-11-30` release (`gh api -H "Accept: application/octet-stream"`), runs
  museum_assets.py and museum_mocap.py (pinned SHA-256) into `out/scene`, generates with them, fails on
  absolute `/home` / `/tmp` paths in scene.json. Scene artifact compression level 1.

## Path resolution in the Windows exe

`Bench.h` sets the content root to the scene.json folder. `VividHumans.h` already resolved `package`,
`materials` (line ~278) and the walker `mocap` (line ~193) relative to that folder when not absolute; the
weapons go through `platform::readContentFile` (content root + relative path). So
`AIVERSE-Museum-win64/scene/metahumans/...`, `scene/mocap/...`, `scene/weapons/...` are found after unzip
wherever the folder lands. No C++ change was needed.

## Evidence

- The four `model.glb` (BUILD_VOLUME upload): GLB v2, header length = file size, JSON + BIN chunks, no
  Draco / meshopt, embedded images; heights 1.633 / 1.83 / 1.965 / 1.754 m.
- Locally (Linux): museum_assets.py on the zip (SHA256SUMS, pinned per-file SHA-256 ok), museum_mocap.py
  (4 clips), museum_showcase.py with both: scene.json humans `metahumans/<name>/model.glb`, walkers
  `mocap/07_01.bvh`, `mocap/35_01.bvh`, no absolute paths; museum_package.py with a dummy exe: 339.6 MB
  uncompressed, README / notices list ada, bo, bruce, taro and 2 CMU trials; weapon credits checked on a
  scene copy with dummy weapon files.
- CI run 46352990519 (1a8653baa): scene job success, cancelled by the follow-up push.
- CI run 46353571561 (dbd46f09f): success (https://github.com/chromealex/AIVERSE/actions/runs/46353571561).
  Release not found -> warning, fallbacks; mocap fetched (4 clips, SHA-256 ok) but unused without the
  MetaHuman walkers, so the packager dropped it; artifact `AIVERSE-Museum-win64` 124.4 MB zip
  (226.2 MB unpacked, 179 files: strata 121.7, terra 37.1, lod 23.0, textures 22.2, exe 13.6 MB). Smoke
  check: exe + DLLs load, profile rejected (exit 1, expected). With the release the package grows by about
  266 MB unpacked (MetaHumans; zip 186.5 MB) + 1.1 MB mocap + the weapons.

## Blocked / not verified

- The draft release could NOT be created from the agent session: `POST /repos/.../releases` returns
  HTTP 403 "Creating, editing, or deleting releases is not permitted for this session type". Until the
  owner runs `tools/renderbench/museum_assets_release.sh` on the Mac (gh logged in), CI logs
  `release museum-assets-2026-11-30 not found` and packages the procedural fallbacks (no MetaHumans, so the
  CMU walks are not used either).
- Whether the workflow `GITHUB_TOKEN` with `contents: write` sees the draft release: expected per the
  GitHub docs, unverified until the release exists.
- No GPU in CI: MetaHuman upload / shading / walk on Vulkan on Windows is first seen by the owner.
- `origin/museum/vivid3` (533620841, 3 commits past 4f37e2b56) was NOT merged: it conflicts with
  windows-final in `apps/renderbench/VividHumans.h` (Package fields `mouthVertices` vs `weightsRepaired`
  / `follow`). The resolution is trivial (keep both) but the instruction was "only if it merges cleanly".

## Next

1. Owner: `tools/renderbench/museum_assets_release.sh` (Mac, BUILD_VOLUME mounted, weapons in
   `demos/museum/assets-incoming`), then re-run "Museum Windows test build" on `museum/windows-assets`.
2. Check the scene job log for `assets: ... SHA-256 ok`, `4 MetaHuman package(s)`, `weapons 3/3`, and the
   package size report; then the owner runs `Run Museum.bat` and sends `logs\walk.txt`.
3. VIVID agent / integrator: merge museum/vivid3 with the two-line conflict resolution above.
