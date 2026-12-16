# SHATTER: photoreal collapse pipeline and landing of D5-D8 (2026-12-14)

Branch `claude/project-thread-d75g8s`, squashed into `main` after the v4.1.0 unfreeze.

## What changed since the building-demo handoff
- `examples/destruction/building_demo.cpp`: `--layout` (place the building and car to match another scene; `"frame"`
  column-frame building with perimeter and interior columns per floor, slabs between the column lines, non-bearing
  infill, open front ground floor; `"debris"` overrides) and `--export` (cell planes, parent and region per drawn
  chunk; per tick view, shot and moving poses). Default run unchanged (330 ticks: checksum 17470938685591835796,
  collapse tick 114, the same before and after the change).
- `tools/renderbench/shatter_street.py` (`--shatter`, `--frame`), `fetch_street_car.py` (Khronos CarConcept,
  CC-BY 4.0, logos blanked), `shatter_collapse.py` (real geometry cut into the simulated cells, rebar, glass shards,
  animated glTF, first-person `tour.json`). Recipe in `docs/agents/destruction.md`.
- `tests/terraweave_caverns_volume_collision_nav_test.cpp`: `fromQ16` qualified (did not compile on merged main).
- Devlog summary shortened under 280 characters; roadmap `shatter-destruction` done (2026-12-14).

## Evidence (Linux, merged tree before the squash)
- Full CTest: 1029/1035 passed. Failures outside SHATTER: `aiverse_net_tests` (UDP loss, known), `skill_audit`
  (`video_ended` in skills/visuals/aiverse-video, from main), `sun_vsm_renderer_casters_vulkan` (timeout on lavapipe),
  `rt_deform_visibility_vulkan` (dispatchChecked on llvmpipe), `lighting_native_host` / `lighting_animated_host` (no X
  display; both pass under xvfb-run).
- After the last main merge: `ctest -R ^destruction` 11/11; `aiverse_compute_gpu_vulkan` and `aiverse_compute_gpu_gles`:
  SHATTER twins bit-exact PASS; numeric guard ok; check_feature 0 errors; site check 0 errors.
- Not run: Mac quick gate (requested), Windows, web/MinGW/arm64 cross builds.

## Next
- Video of the frame-building collapse from the first-person tour on a GPU (Mac): `shatter_street.py <d> --shatter
  --frame`, `fetch_street_car.py <d>`, demo with `--layout/--export`, `shatter_collapse.py <d>`, then
  `aiverse_renderbench --scene <d>/scene_collapse.json --profile full --video <out> --tour <d>/tour.json --video-fps 30`.
- Dust (SpectraFX) is not in the renderbench recipe yet; engine candidates: debris impact damage, splitting a flying body.
