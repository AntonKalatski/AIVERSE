# MACRO Stage 18A1 — Mac link and strict skill audit repair

Branch: `feature/macro-microgeometry-20261130`; observed parent: `67dc090c03e8f0cb2bda0ff6dbe0f786d513c614`.

## User-provided Mac log
- aiverse_runtime built successfully.
- skill_catalog, skill_routing and genre_free_engine passed.
- skill_audit failed on building_generate and building_list_styles. Both are
  registered by Workspace::Workspace through registerBuildingBridgeOps in
  apps/editor/core/BuildingBridgeOps.cpp. The auditor missed whitespace
  after registerOp({. No Building Generator API change is needed.
- aiverse_macro_gpu_screen_metal failed to link for x86_64 because the
  standalone GfxMetal.mm references platform::readContentFile via
  MetalShaderAssets. Actual definition is in PlatformCommon.cpp.
- BuildingStructure/RuntimeBuildingGenerator facadeSign initializer
  warnings are unrelated and not addressed here.
- Studio build was still running in the supplied excerpt. No core CTest
  or final Studio/GPU result inferred.

## Fix
- Metal fixture links existing aiverse_client_runtime archive, which
  owns production Metal, platform, pack and plugin dependencies. Use
  aiverseMain for Metal, matching PlatformMac.mm main and existing
  material_technique_frame; Vulkan main unchanged. No duplicate backend
  translation unit or fake content reader.
- Recognize multiline/whitespace registration in the generic strict
  skill audit parser. Add parser regression CTest, run it in focused
  acceptance. No audit suppression or building/terrain changes.

## Rerun after current build exits
```sh
cd $BUILD_VOLUME/AIVERSE-macro-stage18
git pull --ff-only origin feature/macro-microgeometry-20261130
python3 tools/macro/acceptance.py $BUILD_VOLUME/AIVERSE-builds/macro-stage18 --backend metal --jobs 8
```

Existing build directory is preserved. The x86_64 architecture in the
reported linker failure is not itself the missing-symbol cause; do not
switch architectures inside the existing build cache.

## Verification
Source changes only; Mac linker, native GPU fixture, full skill audit
and parser CTest must be rerun. No claim of production visual/performance
or merge readiness.
