# Site roadmap refresh — 2026-12-10

Branch `claude/project-thread-nj16dq`, base `main` `e564f53cc`. Data-only update of `docs/devlog/systems.json`
(source of `roadmap.html` in all nine site languages) and the SPATIUM devlog entry.

## Changes

- `ecs`: new `done` item `spatium-library` (2026-12-10) for SPATIUM stages 39–42 in main; GPU paths verified on Metal
  (M3 Ultra, stage 42 GPU tests 15/15, reported by the owner), Vulkan (lavapipe) and GLES (llvmpipe).
  `spatium-adaptive-queries` stays `in-progress`, retitled to the remaining migrations and new algorithms
  (stages 43–44, GPU PLOC, compressed wide BVH; not on GitHub yet).
- `docs/devlog/entries/2026-12-10-ecs-spatium-algorithms.json`: Metal added to `verified`, removed from `limits`.
- `render/a05s-30fps`: text updated with stage 4 device results (`docs/agent-handoffs/a05s-30fps-stage4.md`).
- `build`: new `in-progress` item `web-payload-startup` for #332/#330/#323/#324/#329 work merged on 2026-12-09
  (issues still open; numbers from `issue-332-web-msl-stage31.md`).
- `import`: new `in-progress` item `forma-modeling` for open PR #382.

Reviewed and left as is: MARKUP, process simulation, BIM IFC, quality governor (#312 closed, device runs still
open per `quality-governor-absolute-materials-stage2.md`), Studio on Windows (Windows Release run still fails).

## Tests

`python3 tools/site/build.py check`: 159 entries, 0 errors. `python3 tools/site/build.py build --out <tmp>`:
9 languages, 756 pages; new items present in `ru/roadmap.html`, `roadmap.html`, `de/roadmap.html`.
No engine code changed; Mac quick gate not applicable to this data-only change and not run.

## Next

After merge the integrator runs `python3 tools/site/build.py publish` on clean `origin/main`.
When stages 43–44 land, add a `done` item and update `spatium-adaptive-queries`.

## Update after stage 43 landed (main `2f5045fc1`)

Merged `origin/main` into the branch; the conflict on `spatium-adaptive-queries` resolved in favour of the split
items. Added `done` item `spatium-private-copies` (2026-12-10, Linux/Vulkan/GLES; Metal not yet verified per
`spatium-stage43-migrations.md`). `spatium-adaptive-queries` stays `in-progress`, now titled for stage 44 only.
`build.py check`: 160 entries, 0 errors.
