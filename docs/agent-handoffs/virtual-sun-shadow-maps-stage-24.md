# VSM Stage 24 — owner-bound streamed terrain certificate

Source ffd5c7f7; fixture 34e2d3f7. Branch feature/virtual-sun-shadow-maps.

TerrainMutationCoordinator now exposes SunVsmStreamCertificate with private manifest, owner/authoring identity, exact occupancy, soil revision, transient Earthworks mutation cursor, GPU presentation revision and rebase origin. prepareSunVsmStreamCertificate performs generated bounds and resident preflight. drawSunVsmStreamed overload rechecks certificate and existing bounds preflight before ordinary terrain submission; invalid certificate refuses VSM. Call at owner barrier with live authoring/coordinator, immutable base sampler. The original explicit manifest API retains its external host certification contract. No production host wiring or stable world envelope policy yet.

Changed engine/world/TerraWeaveTerrainRuntime.h and tests/render/sun_vsm_renderer_casters_gpu.cpp. Added certificate fixture assertions for same-count occupancy change, rebase and soil edit. NOT RUN: compilation, CTest, Metal/Vulkan, catalog audit. No local checkout/build. Next: wire real finite streamed host, retain stable projection envelope, test native combined/split unload/reload and stale draw refusal. Main unchanged.
