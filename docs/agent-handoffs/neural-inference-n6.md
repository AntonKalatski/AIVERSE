# neural-inference — N6 handoff (MCP, Studio, skill)

Branch: claude/project-thread-xz5vd8. Tested SHA: dcc30831 (ops 9df67e1f + window).

## What changed
- `apps/editor/core/NeuralModelOps.cpp/.h` (registered in Workspace.cpp, editor core links aiverse_neural):
  `neural_model_list`, `neural_model_info` (plan or unsupported list, deterministic flag, locomotion sidecar),
  `neural_run` (CPU reference, outputs first 4096 values), `neural_benchmark` (CPU; GPU reported unavailable in a
  headless host), `neural_dataset_info` (SYNDS1 stats). Read-only; project-relative paths, `..` / absolute refused.
- `tools/mcp/audit_registry.py`: family `neural`. Test `tests/neural_mcp.py` (CTest `neural_mcp`, label MCP).
- Studio web: `NeuralModelsPanel.tsx/.css`, panel id `neural_models` (Runtime group, dock-right, on demand) in
  nestedDock.ts, windowGroups.ts, StudioPanelRenderer.tsx, tests/nested-dock.mjs.
- Skill `skills/ai/aiverse-neural/SKILL.md`, registered in tools/skills/catalog.py (SHARED_RECIPES), catalog regenerated.
- Capture harness `tools/neural/capture_studio_panel.mjs` (vite dev server + shim; neural_* from a real aiversemcp).
- Devlog entry `docs/devlog/entries/2026-12-13-ecs-synapse-neural.json` (status in-progress; roadmap item stays
  in-progress until N7), media in `docs/devlog/media/2026-12-13-ecs-synapse-neural/`.

## Tests (real, this container)
- `neural_mcp`: OK (report docs/evidence/neural-inference-n6-mcp.json). `audit_registry.py`: PASS.
- Studio web: `tsc --noEmit` clean; `npm run test:dock` 80 pass / 0 fail (report n6-studio-web).
- `tools/skills/audit.py --strict`: 0 errors; `catalog.py check`: OK; search "обучить нейросеть" finds aiverse-neural.
- Native Studio window (ImGui / macOS host): NOT RUN.

## Next
N7: Metal run (Mac thread via coordinator), Android, web (CPU path; WebGPU when available), profiler rows,
roadmap done + devlog status done.

## Layer fix (CI "Layer dependencies")
The neural locomotion provider moved from engine/neural/NeuralMotion.{h,cpp} (simulation-core tier) to
engine/animation/director/NeuralLocomotionProvider.{h,cpp} (presentation tier), so the animation code depends on
engine/neural and not the other way round. `check_layers.py`: no SYNAPSE edges left; neural_motion_test PASS. The
remaining new inversion engine/platform/web/WebXrHost.h -> engine/xr belongs to the XR work.

## N7 Metal (reported by the Mac thread through the coordinator, 2026-12-13 03:40 UTC, fresh main)
compute_gpu_metal SYNAPSE: dense 9.54e-7, conv 7.15e-7 (split 7.15e-7), norms 9.54e-7, pointwise 2.38e-7, recurrent
2.09e-7, quantized deterministic bit-exact max err 0 (also split dispatch). neural_tests, neural_policy_test,
neural_motion_test, neural_image_test: PASS. Android: NOT RUN yet.
