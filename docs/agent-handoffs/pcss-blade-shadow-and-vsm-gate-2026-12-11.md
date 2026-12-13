# PCSS blade shadow polygon and VSM Metal gate tests — 2026-12-11

Branch: `claude/project-thread-xccao3`.

## Commits
- `19d94683bd` Shadows: the PCSS blocker search in `shadowAtSurfaceNear`
  (engine/render/Shaders.h, GLSL and MSL) is bounded to six shadow texels with
  16 disk taps plus the centre. The old search used the full world softness
  radius (about 32 texels on the fine local MACRO sun map) with 9 taps, so thin
  casters such as grass blades were hit or missed in a fixed disk pattern and
  produced a dark stepped polygon over lit blades. The penumbra filter radius
  is unchanged.
- `63876d2b68` Evidence: docs/evidence/soil-artefacts-20261211/pcss-search/
  (museum renderbench soil scenes, cameras 0-3, before/after, GPU ms).
- `b5783bcf78` Tests: `certifiedCombinedVividReceiver` waits for the local spot
  VSM to settle before the combined/noLegacy pixel parity check
  (sun_vsm_renderer_casters_gpu.cpp:1051). Not an engine bug: the legacy morph
  is already suppressed with a vertex override stream.
- `f8b8e0f37c` Tests: the `residentStrataSources` probe offsets its second quad
  diagonally. STRATA orders leaf triangles by per-axis normalised Morton keys,
  so an x-only offset on a 5x1 mesh interleaved both quads in every leaf.

## Evidence (Mac Studio, Apple M3 Ultra, real runs)
- Blade polygon gone on cameras 0, 1 and 3 (both soil scenes); soil contact
  shadows kept; GPU ms within run-to-run noise (up to 37 ms between identical
  runs), all at or below about 120 ms. One short stepped shadow edge remains
  on one blade in v-r06 camera 3.
- aiverse_sun_vsm_renderer_casters_metal exit 0 ("PASS Renderer3D VSM caster
  pages Metal Apple M3 Ultra"), aiverse_sun_vsm_depth_atlas_metal exit 0,
  sun_vsm sampling, caster_roster, clipmap, depth_atlas and receiver_feedback
  tests exit 0.

## Next
- Optional STRATA owner work: normalise the leaf Morton key by the largest
  extent (keeps clusters compact on elongated meshes; changes cooked layouts,
  needs its own regression run).
- The merged-tree Mac quick gate on main must be rerun after integration.
