# Issue #332: Web shader payload trimming, stage 5 — model permutation assembly

## Implementation
The ordinary and graph-only model shader permutations on Emscripten no longer construct or inject Metal source. GLSL vertex/fragment graph, subsurface and G-buffer injection still execute. Native code still builds both stages. The existing paired-source contracts for VT, MACRO appearance/surface/slab/sediment, tile replay and particle mix explicitly retain their MSL input on Web; no features intentionally disabled. The static ModelShaders MSL storage and shadow feedback paths are not removed in this stage. This is a startup allocation/work reduction, not a measured binary size reduction.

## Verification
Static review of Renderer3DModels.cpp paired injection branches and shader descriptor assembly. No native/Web builds, browser rendering or performance measurement performed. Verify ordinary and graph models, shadows, subsurface/G-buffer, VT and MACRO permutations, then split paired injectors before removing MSL literals. Issue remains open.
