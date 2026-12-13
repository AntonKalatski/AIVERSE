# VSM Stage 25 — native streamed terrain render barrier

Source a5a53991; native fixture 2cc40a2e. Branch feature/virtual-sun-shadow-maps.

TerraWeaveNativeDriver exposes opt-in prepareNativeTerrainSunVsm after owner publication and before caster submissions. It prepares the owner-bound certificate, validates complete authored bounds against a stable host-supplied scene envelope and sets renderer VSM source bounds. Host still certifies other owners, requests VSM and submits through the checked terrain draw. No automatic GameClient/Studio activation. Existing streaming planner, collision and GPU ownership unchanged.

Native fixture uses real TerrainMutationCoordinator publishVisible unload/reload and certified draw, fixed scene bounds and world epoch, combined and split modes (split capability gated). Checks roster completeness, excluded count, unchanged neighbor identity and local rather than full roster invalidation. Does not read back the actual page table in this new scenario. NOT RUN: compilation, CTest, Metal/Vulkan, catalog audit. No local checkout/build. Next: page-table and pixel validation across streaming, production composite host integration, page-local STRATA and deformable/vegetation parity. Main unchanged.
