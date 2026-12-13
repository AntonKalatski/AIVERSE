# VSM Stage 23 — bounded Earthworks mutation journal

Source commits 53060cfd and 9c93f494; fixture 616a6a31. Branch feature/virtual-sun-shadow-maps.

EarthworksLayer now exposes a transient mutation cursor and bounded 64-entry dirty-region journal. Actual commits append a region; snapshot restore and state exchange append full invalidation markers even at identical authoritative revisions. Cursors use process-wide atomic allocation; exhaustion disables reuse. Persistent snapshot and replay schema are unchanged. TerrainMutationCoordinator consumes the journal to invalidate intersecting lattice footprints, including interpolation halo; missing history triggers a full height-cache clear. Removes the duplicated sparse override map from Stage 22. Base sampler remains immutable by contract. No production host integration, native page-table unload/reload or measured performance yet.

Changed engine/world/TerraWeaveEarthworks.h, engine/world/TerraWeaveTerrainRuntime.h, tests/render/sun_vsm_renderer_casters_gpu.cpp. Added fixture assertions for local region, restore and history overflow. NOT RUN: compilation, CTest, Metal/Vulkan, skill catalog audit. No local checkout/build. Next: verify stale manifest identity at draw barrier, integrate real streaming owner and stable envelope, add native combined/split unload/reload checks. Main unchanged.
