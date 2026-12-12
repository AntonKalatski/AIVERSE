# renderbench-scene-check — stage 1 handoff

Owner: build (renderbench host). Issue: #486 (item 2, recipe schema and offline validator), also #485.
Roadmap: build/renderbench-scene-check, target 4.1.0. Branch: claude/project-thread-mm3bcr-scene.
Stage commit: 3f918f198a.

## What changed

- `apps/renderbench/RecipeCheck.h`: `checkRecipe(recipe, profile)` returns every error and warning at once:
  top-level types and unknown keys (closest key suggested), `model` required, `webProfile`, `materialQuality`,
  `cameras[].eye/target`, `walk.*`, `pointLights[]`, `dynamicGI` (incl. not with `probeGI`), `volumetricLight`;
  `interiorVolumes` entries, PRISMA `postfx` and `physicalSky` through their engine parsers (clamps are
  warnings); keys the profile switches off. `recipeReferenceMarkdown()` writes the reference page.
- `tools/renderbench/scene_check.cpp` → `aiverse_scene_check` (tools build): text or `--json`, `--profile`,
  `--reference`; exit 1 on errors. Default profile follows the recipe's `webProfile`, else hdr.
- `Bench.h`: prints the same list at load (`[recipe] error|warning ...`), keeps `ignoredSettings` in the
  report; the stage-2 profile rules moved into the shared table, the environment rule (auto exposure) stays.
- `docs/renderbench-scene-reference.md` generated; CTest `renderbench_scene_check`.

## Test evidence

- `python3 tests/renderbench/scene_check_test.py <tool> .` against the Linux tools build: passed
  (10 repository recipes clean for baseline/hdr/full/low; broken recipe: 14 errors, typo hint, PRISMA unknown
  parameter and effect type, profile warning; key table covers every key Bench reads; reference current).
- Web `aiverse_renderbench` (Emscripten 6.0.13) rebuilt; headless Chromium SwiftShader with a `fogDensty`
  typo in the test recipe printed `[recipe] warning fogDensty: unknown key, ignored (did you mean
  "fogDensity"?)` and still produced the walk still.
- Not run: CTest through ctest (the local tools tree has tests OFF), Windows/macOS builds, Mac quick gate.

## Next

Stage 4: dynamic GI on WebGL2 (maxProbesPerFrame, progress, show while converging, indirect multiplier).
