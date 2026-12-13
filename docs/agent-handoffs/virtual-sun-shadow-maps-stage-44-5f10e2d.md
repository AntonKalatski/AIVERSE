# Stage 44.5f10e2d — exact baked texture row bounds

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base e65c70f859172d850fd5adde3ceb491cc430bdc6.

- Publish a compact per-row model-space bound from the exact successful RGBA32F baked joint texture upload before discarding pending CPU rows. Union the original palette slot boxes per actual atlas joint; bound transformed points and normalized skin blending. Bounded 8192 rows and 4M joint-row work; no retained CPU mesh/atlas, no new GPU resources.
- Shared checked row resolver matches existing rounding, looping, clamping and bind row. Actor admission uses endpoint hull of actual sampled rows; existing baked shader packet records exact row pair/blend. Immutable atlas generation, Model/geometry/texture/clip metadata and skin catalog provenance checked. Geometry changes revoke both catalogs.
- Dedicated opaque baked skinning without morph on baked primitives. Ordinary mixed rigid/current-palette companions retain their existing bounds checks. No change to ordinary animation bake/render. VIVID dedicated GPU vertex streams and baked+morph still excluded.
- CPU regression covers row selection, looping, crossfade, texture replacement and invalidation. NOT RUN.
- Next: VIVID native deformation owner certificate, additional actors/FX/NEREID/local terrain/forest and native acceptance. No production activation.

Evidence: GitHub source update only. Native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog and merged-tree Mac gate NOT RUN. Main unchanged.
