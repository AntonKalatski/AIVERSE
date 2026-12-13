# sun_vsm_renderer_casters_vulkan green on lavapipe (2026-12-13)

Branch `claude/project-thread-6b4iaz` on main 99abd3f84, with 3619d55f (predeformed receiver: own VB/IB, Storage stream on Vulkan)
from `claude/project-thread-ncmjjt`.

## Causes and fixes (in run order)
1. Wind receiver (`certifiedWindReceiver`, windModelDraws 0 for 90 frames): Vulkan has shared indexed MDI, so the
   test model went into a geometry-pool page and `sunVsmCertifiedShaderAnimation` refuses pooled models (Metal has no
   pool). Test: `allowGeometryPool=false`, as in 3619d55f.
2. Forest wind (`finiteForestWindReceiver`, roster draw with an unknown instance): the static fixed caster (214) shared
   the pooled VB with the impostor card, so `r.vertex==cardModel->vb` matched it. Test: a card is a non-static draw on that VB.
3. Forest impostors were refused on Vulkan (engine): `ArborForestAdapter::uploadModels` let cards (and wind prototypes)
   into the geometry pool, so `prepareSunVsmImpostorSource` never produced a proof and `submitSunVsmFinite` fell back.
   Proven uploads now keep their own VB/IB (`engine/render/TerraWeaveForestAdapter.h`).
4. LumaWeave hybrid VSM GGX kernel returned black on Vulkan (engine): `pow(1.0-vdh,5.0)` with vdh rounding above 1 is
   undefined in GLSL (NaN on llvmpipe) for a head-on light. Clamped in GLSL (`LumaWeaveVulkanShaders.h`) and MSL
   (`LumaWeavePbrMetalShader.h`).
5. Planar reflection colour readback was unimplemented on Vulkan (engine): `VulkanDevice::readColorTextureAsync`
   now wraps the existing `readTextureAsync` (RGBA8 2D only, top-down rows).

## Evidence (Linux container, Mesa lavapipe/llvmpipe 1.4.318, linux-release preset)
- `aiverse_sun_vsm_renderer_casters_vulkan`: exit 0, "PASS Renderer3D VSM caster pages Vulkan llvmpipe ... static=1, moved=2, removed=1, resident=32".
- `aiverse_sun_vsm_depth_atlas_vulkan`: PASS. `aiverse_vulkan_tests`: 0 errors.
- NOT RUN: Metal (the MSL change is the same clamp), real Vulkan GPUs, Android.
