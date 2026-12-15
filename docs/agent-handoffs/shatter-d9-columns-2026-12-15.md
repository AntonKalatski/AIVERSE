# SHATTER D9 — columns, shared gravity load, split on impact (2026-12-15)

Branch `claude/project-thread-d75g8s`, stage commits df4a7dc63, 9df8fa003, 8f95bb78e, merge of main 25b07ca41.

User (2026-12-15): "здание разваливается не по вороному, я просил сделать колонны"; "колонны должны держать
конструкцию"; "нужна разная нагрузка для разных мест"; then "для первой версии пойдет. Не забудь скилл и мсп".

## Done
- `Settings::sharedLoad`: load shared over all supports, supports only from below (heights), unsupported chunks
  tear their bonds. GPU twin: `AccumulateShared` + directed BFS in `GpuDestructionLoad.h`.
- `DebrisSettings::splitOnDetach`, `splitOnImpact`; bond clean-up (split parents, pulverized chunks, brittle
  bodies); wake of bodies above a body that breaks up; contact tie between bodies broken by index (CPU + GPU).
- `applySettingsJson` (Asset.h), MCP `destruction_preview` `"settings"`, skill `skills/world/aiverse-shatter`.
- Demo frame building (columns per storey, slab cells per column line, non-bearing infill, bonds from shared load).

## Evidence (Linux, merged tree)
- `ctest -R ^destruction`: 11/11 pass (new: shared/gravity load, hung tower, splitOnImpact, settings JSON, MCP).
- `aiverse_compute_gpu_vulkan` (lavapipe) and `aiverse_compute_gpu_gles` (llvmpipe): SHATTER twins bit-exact,
  incl. shared load with and without heights.
- Demo `--layout` frame: collapse tick 93, checksum 8328821942650806159 (330 ticks).

## Next
- Mac quick gate for the Metal twins (load AccumulateShared, debris tie rule).
- Photoreal video re-render on the Mac from the refreshed scene; add it to the devlog entry.
- Engine candidates: debris impact damage on standing chunks (still demo logic), torque/bending for columns.
