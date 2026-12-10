# Site roadmap audit against main — 2026-12-10

Branch `claude/project-thread-nj16dq`, base `main` `b8a7edbe6`. User feedback: most open roadmap items were already
in main. Audited every non-`done` item in `docs/devlog/systems.json` (97) against main: feature manifest
`changed_paths` present in the tree (source and tests), otherwise targeted code search.

## Result

86 items moved to `done`. Date = last change of the item's feature manifest on main, else 2026-12-10. Sentences
describing pending verification were removed from `text`/`textEn`; several texts were rewritten to describe what is in
main (STRATA default for cooked models, DLSS NGX adapter, MACRO snow, IFC, traversal presentation, forest streaming).
The file was re-serialized with `json.dumps(indent=2, ensure_ascii=False)`; only a few one-line objects changed shape.

Kept open (11):
- Not in main: Forma import (open PR #382); LivePatch WebAssembly module loading (web uses rebuild-and-resume).
- Code lives outside this repository, not checked: VIVID sensor recording, anatomy lessons/exam/XR, Hospital SDK plugin.
- Goals or measurements, not code: A05s 30 fps in every scene, TerraWeave editor frame-time measurement,
  MACRO Studio/browser comparison, PRISMA cloud-shadow GPU time in sky shafts (no evidence of the optimisation).
- Ongoing: Studio on Windows (last Windows Release evidence on 2026-12-05 failed to build Studio),
  moving remaining tools into HTML5 Studio.

## Tests

`python3 tools/site/build.py check`: 161 entries, 0 errors. Data-only change; no engine build or Mac gate.
