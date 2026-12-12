# VFX editor 4.1.0 — stage 1 handoff (2026-12-12)

Feature: docs/features/vfx-editor-gpu-twin-markup.json, roadmap spectrafx/vfx-editor-gpu-twin-markup (target 4.1.0).
Branch claude/project-thread-12i8op. Code commit 03a66173 (base main fc3ce176); the next commit adds a diagnostic
line, evidence, manifest and this handoff.

## Survey (what already existed, not rebuilt)
SpectraFX already has the Studio VFX editor (emitters, Graph v2, typed curves and gradients, Scene/FX GPU previews,
`fx_graph_*` MCP) and MARKUP edits of effects that already play (`effect:`, `gpu-effect:`, `volume-effect:`,
`emission-effect:`, `spawn-effect:`, `program-effect:`, `graph-effect:`). Gaps found: the evolution kernel had two
bodies (Metal, Vulkan GLSL), no GLES, and a Metal-only CPU comparison; MARKUP could not add or remove an object's effect.

## Done
- `engine/fx/SpectraFxComputeShaders.h`: one body `AIVERSE_SPFX_EVOLUTION_BODY` + Metal / Vulkan / GLES preludes. Metal
  and Vulkan strings keep names and bindings. `SpectraFxGpuEvolution` runs GLES via storage buffer + copy into the
  RGBA32F texture. `chooseSpectraFxBackend`: GLES opt-in (explicit GPU), Auto unchanged. Hybrid playback does not share
  a program on GLES. Catalog row `fx.particle_evolution` (Tolerance).
- Twin fixture `tests/render/compute_gpu_fx_fixture.h` in `compute_gpu_vulkan` / `_gles` / `_metal`.
- LivePatch Stage 49 `fx-entities` (`engine/livepatch/EntityEffectsPatch.h`, `ClientFx` live layer,
  `GameClient::prepareLivePatchEntityEffects`, MARKUP task text and help line, `SpectraFxEntityEffects::configure(...,
  liveEdit)` quiet re-adopt). Test `livepatch_entity_effects`.
- Docs: livepatch.md Stage 49, spectrafx-entity-effects.md, compute-gpu.md, agent-bridge.md, agents/spectrafx.md;
  skills aiverse-spectrafx and aiverse-hot-reload.

## Real test evidence (Linux x86_64, GCC, lavapipe / llvmpipe)
- `BUILD_ROOT=<Release tree> bash tests/spectrafx/vfx_twin_markup_check.sh`: compute_twin_catalog OK; compute_gpu_vulkan
  and compute_gpu_gles PASS ("fx particle evolution: 3000 particles x 90 steps, max error 0"; GLES also impact flags
  and render output exact); vulkan_backend PASS (existing kernel_parity 4096 x 180, max error 0 with the new body);
  livepatch_entity_effects, livepatch_effect, spectrafx_entity_effects, compute_profile PASS. Report:
  docs/evidence/vfx-editor-gpu-twin-markup-linux.json.
- Negative check: multiplying damping by 1.001 in the body only makes compute_gpu_vulkan FAIL (13513 components, max
  error 12.18), so the fixture catches kernel drift.
- MARKUP E2E (Debug AiverseGame + bridge + MCP agent, Xvfb, Vulkan): agent `livepatch_propose` Effect `fx-entities`
  attaching `embers` to `type:scout` and `type:tower`; preview verified, accepted, receipt recorded, after Resume the
  embers rise from the scout and both towers. Rollback run: rolled back, original frame refreshed. A first run with an
  invalid effect file (scalar gravity) was refused before any change. Log and frame:
  docs/evidence/vfx-editor-gpu-twin-markup/.
- check_layers OK, numeric mode debt OK, genre-free check unchanged, `tools/site/build.py check` 0 errors.

## Not run
Metal (compute_gpu_metal fixture, spectrafx_cpu_gpu_parity, MSL compile of the new prelude), Mac quick gate (asked
through the coordinator), Android GLES device, Windows, web (no compute on WebGL2; strings are empty there).

## Next
Mac results; then squash to main with devlog entry 2026-12-12-vfx-editor-gpu-twin-markup and roadmap flip. Later
candidates: port the SpectraGpuParticles graph kernel (separate kMetal/kGLSL) to one body; let GLES Auto pick the
GPU after an Adreno/Mali device run.
