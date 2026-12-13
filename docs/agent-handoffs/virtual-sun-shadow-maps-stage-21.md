# VSM Stage 21 — generated terrain manifest

Source 9d430c73; fixture 9eb79a73. Branch feature/virtual-sun-shadow-maps.

TerrainMutationCoordinator::buildSunVsmStreamManifest derives occupancy from SparseTerrainAuthoring sharing the same EarthworksLayer and tile size. It enumerates all influencing grid corners including the +1 interpolation halo, bounds height extrema and adds 5 cm slack in rebased presentation coordinates. Output is transactional and tagged with soil revision. A one-million corner sample budget, invalid extent, unsupported surface epoch or invalid origin refuses. Caller must hold the owner barrier and regenerate after occupancy, soil or origin changes; immutable base sampler assumed. The stage 20 draw API remains explicit. No caching or production host wiring yet.

Changed engine/world/TerraWeaveTerrainRuntime.h and tests/render/sun_vsm_renderer_casters_gpu.cpp. Added generated manifest and stale soil revision assertions after excavation. NOT RUN: compilation, CTest, native Metal/Vulkan, catalog audit. No local checkout/build. Next: host integration, stable envelope policy, bounded caching, native unload/reload and combined/split coverage. Main unchanged.
