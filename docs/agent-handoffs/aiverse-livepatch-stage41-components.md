# LivePatch Stage 41 — add, change and remove any persistent ECS component of an object (2026-12-12)

Owner rule: docs/markup.md "no rebuild" (2026-12-12). User: "an object can be changed completely, add new
components, remove them".

## What changed
- `engine/core/Archive.h`: optional write trace (`trace`, `traceBlocked`), not part of bytes or hash.
- `engine/sim/PersistentEcs.h`: per-entity `get`/`put` for registered components; `componentValue`,
  `componentDefault`, `componentIds`, `componentsOf`, `editComponent` (staged copy, canonical round trip,
  load validators, commit).
- `engine/sim/LiveEdit.h`: `LiveEditOp` 5/6/7 (Add/Remove/SetComponent), `LiveEdit::bytes`, wire form, canonical decode.
- `engine/sim/Simulation.{h,cpp}`: check/run of the new ops, `liveEditWhy()`.
- `engine/livepatch/ObjectPatch.h`: `add-component` / `set-component` / `remove-component` ops (slots, value, hex),
  `objectComponentValues`, schema `components`.
- `apps/client/GameClientLivePatch.cpp`, `apps/client/MarkupDebugHost.h`: MARKUP task text and context (marked entities'
  fields and component slots, addable ids).
- `tests/livepatch/component_patch.cpp`, CMake `livepatch_component`.
- `docs/livepatch.md` Stage 41, `docs/features/aiverse-livepatch.json`.

## Evidence (Linux x86_64, Debug, Vulkan lavapipe under Xvfb)
- ctest `livepatch_(look|object|ui|logic|component)`: 5/5 passed.
- `tools/numeric/check_numeric_mode.py`: ok.
- MARKUP E2E through the real bridge and MCP agent: Kind Object `entity:0:0`
  `{"ops":[{"op":"add-component","component":"game.authored_pose","value":[0,0,0,1966080,163840,163840,163840]}]}`:
  the device listed the slots of the tower's pose and `game.authored_pose` as addable; preview verified on the
  refreshed paused frame (scout 2.5x larger), accepted, receipt DONE, resumed.

## Not run
Mac quick gate, Android/iOS, web. GPU twin: not applicable (control/IO path, no bulk computation).

## Next
.gltf upload with .bin and textures (packer builds a self-contained GLB), custom shader code in Shader Graph,
PRISMA stack enable/disable/reorder, a material on one object only.
