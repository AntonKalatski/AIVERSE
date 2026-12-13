# MACRO surface catalog
2026-12-03. Base af42162a4. Extend the existing Texture Graph catalog from eight to sixteen metric materials. Verify native profiles, periodic relief, non-flat deterministic sampling and MCP discovery. No new texture assets or render passes. Status in progress.

Stage 07b6d079ce39793ef4145b0c1d03e4f50bc21c0f registered the scope in docs/devlog/systems.json and docs/features/macro-microgeometry.json.
Implementation 67e582a3ac7f420a44597732250e60eecde88ca7 updates engine/render/graph/TextureGraph{,Templates,MacroSurface}.h, tests/render/macro_material.cpp, tools/macro/check_material_authoring.py, docs/macro.md and skills/visuals/aiverse-macro/SKILL.md.
Initial one-off link against the in-progress integration cache exited 139. Rebuilt aiverse_macro_material_tests and aiversemcp in $BUILD_VOLUME/AIVERSE-builds/macro-surfaces-dec03 and repeated both after the final scatter change. CTest ^macro_material$ passed 1/1 in 4.88s. MCP authoring fixture passed with 16 unique metric starters and bark save/reload. Separately validated all eight new graphs via MCP and baked their height and normal maps at 256x256 in a temporary showcase copy. Sampled all 16 native SurfaceRay fields on a 384-square grid under raking light. These are CPU relief previews only. Partial manifest audit against af42162a4 passed. Next, compare the new materials at matched grazing angles on GPU and review the parent integration audit before main.

2026-12-03. 1b326a8ee01544e6e70f961d7c4a2f86c6c357bf, skills/visuals/aiverse-macro/SKILL.md. The merged-tree audit mistook a literal starter name for an MCP tool. Quoted all starter names as data. CTest ^skill_audit$ passed 1/1 (59.14 s) on the surface branch. Parent strict readiness still pending.

Custom surfaces, 2026-12-03. Extend the existing Texture Graph operations with metric validation, analytical eligibility and guarded saves. Reuse the native project document and material variant. Fixture and registry checks pending.

2026-12-03. Render/editor, codex/macro-surfaces-dec03, 85ac2b2012feb70dcf3c1dfced9287284b3cf400.
Files: apps/editor/core/MaterialOps.cpp, docs/agent-handoffs/macro-surface-catalog.md, docs/devlog/systems.json, docs/features/macro-microgeometry.json, docs/macro.md, skills/catalog.json, skills/visuals/aiverse-macro/SKILL.md, skills/visuals/aiverse-texture-rhi/SKILL.md, tools/macro/check_material_authoring.py, tools/mcp/audit_registry.py, tools/mcp/main.cpp, tools/skills/catalog.py.
Built aiversemcp and aiverse_editor on Mac. The standalone registry audit matched tools/list and mcp_registry, including macro_surface_validate and macro_surface_save. tools/macro/check_material_authoring.py against a temporary examples/meta/forwardtest copy passed direct and baked-only diagnostics, invalid metric and stale edit rejection, save/reopen and baked variant. All sixteen templates separately validated, saved and reopened using the built server. CTest macro_material 1/1, catalog check (310), strict skills audit (0 errors, 0 warnings). Local logs in $BUILD_VOLUME/AIVERSE-builds/macro-surfaces-dec03/{post-registry.log,custom-final.json,surface-validation-all.log,custom-skill.log,host-build.log}. No linked Studio session, UI history, rendered asset equivalence or merged-tree gate tested. Source saves share Texture Graph asset publication, separate from material assignment. Next verify linked Studio and complete parent integration gates. Standalone preview shaders and showcase meshes outside Git are not runtime changes.

## Integration on 2026-12-03
Stage 8485682277c0831b6503b2f1b4ddc73b3b46690e combines the museum, catalog and MCP authoring with main 41cf5f3b6. Add the standalone Metal comparison capture under tools/macro/showcase, separate from runtime rendering. Recheck merged Mac tests and shared API readiness.

## 85de7ecb1bc9ae5b65598944e19885be9c1c10f5

Combined code with main 41cf5f3b6961e56814f6cce23fdf9c6e32124e2a in PR #304.
Mac quick results in docs/evidence/museum-dec03-mac-quick.json and its log.
622 passed, 6 skipped, 0 failed. The offline tools/macro/showcase/capture.py
smoke run with --frames 1 produced 17 frames verified by ffprobe at 1920x1080.
The feature_api.py comparison against main for engine/render/GpuMaterialState.h
and engine/render/graph/{TextureGraph,TextureGraphTemplates,TextureGraphGpu}.h
reported three apparent removals in TextureGraphGpu. All three are instantiations
of pointwiseExpression identified by absolute lambda locations. Comparing those
signatures without locations left only the added metricHeightByte helper.
This is a focused source check, not an ABI guarantee. The 24-manifest partial
audit passed. Strict readiness remains blocked. Refresh dependency evidence
and complete the outstanding platform and authoring checks before squash.

## Combined stage 6237050d0b059de63511fa26abba3b34f85412b5

Synced main 587126223. On M3 Ultra both runs of tests/render/macro_renderer_materials_metal.cpp failed the dual planar accumulation assertion. The original 3 mm crop produced 0 and 2 changed samples in a diagnostic run. An 8 mm crop covers four grain periods. Preserve the exact owner, root, depth, colour and shared budget assertions and verify both allocation modes.

## Stage 74c2dc837eaeb72fce0044fd18d10349f6cd78d2

tests/render/macro_renderer_materials_metal.cpp verified on Metal with the identical diagnostic copy in both modes, 1844 scheduled sites, 2 changed samples for each owner. Dedicated completed. Pooled failed the next 16-command MDI assertion. With AIVERSE_ICB_TRACE=1, Metal rejected argument buffer ID 26 after 48. Fix the field order without moving any runtime bindings, add a regression and rerun.

## Metal field ordering bced4795ce762ccd092de6536767db56a213a043

engine/render/ModelShaders.h and tests/render/macro_appearance_shaders.cpp.
The new check failed on the old source at tex13 before farShadow. Rebuilding
aiverse_macro_appearance_shaders_tests passed on the reordered source. No
binding indices changed. Combined with main 46aa2a080 at 6c1565953b17ea52b69cd3d02fc78065293fe594.
Linux ARM64 job 144550327689 rejected a missing optional member initializer in
tests/render/macro_frustum_estimate.cpp. Verify a complete aggregate with warnings as errors.

## 51d7511546be0125f4cad9399835d69c617a42c5

Strict frustum compilation and execution passed with AppleClang and warnings as errors. GCC CI recheck pending. On a fresh 12-patch vegetation export the field built by tools/renderbench/museum_meadow.py retained the planter material name. tools/renderbench/verify_museum_macro.py failed its first rebinding digest, then tried to read atrium UV names from the distant coastal instances. Give that field its own material identity and verify its geometry stays unchanged on repeat binding.

## Museum integration fe7818848c887640d088f755d44fba78fa0426f6

Base 46aa2a080c710bdf8863632c38e1c76fa783a995. The separate coastal field
material in tools/renderbench/museum_meadow.py passed repeat binding with
tools/renderbench/verify_museum_macro.py on regenerated vegetation. Nine
planter patches retained the MACRO material. Coastal instances retained LOD.
The tier captures used by the verifier were reused, not freshly recorded.

The Mac quick run on this tree completed all three stages, 622 passed,
6 skipped, 0 failed. Exact command and raw output are in
docs/evidence/museum-dec03-mac-quick.json and its linked log.
Earlier focused checks on 51d7511546be0125f4cad9399835d69c617a42c5 passed
24 CTests and Studio Web materials (15), graphs (114), lighting (9).
The relinked tests/render/macro_renderer_materials_metal.cpp fixture after
6c1565953b17ea52b69cd3d02fc78065293fe594 passed dedicated and pooled runs
on M3 Ultra, including the pooled indirect submission check.

Next step is strict feature review, including platform, performance and
publishing evidence. Mac quick alone does not establish release readiness.

## Main sync d1f46f7b2349d80309bbd132fb26409fbae8de1d

Mac quick against e9002c897 passed 622 tests, 6 skipped, no failures.
Web job 144585838830 rejected the signed count_if result compared with an
unsigned variant budget in engine/render/Renderer3DModels.cpp:733. Use the
non-negative container size type for this comparison and repeat Mac quick.
Android SDK plugin job 144585838781 reported runner shutdown.

## Integration with PR 299 at ab646dd0a071511b9c3f48ceb159a41363b13043

Preserved the platform, Metal fixture, optimized museum loop and AlwaysCheck
updates from main 0b1ac9cf5. Ported tests/render/macro_material.cpp to that
check style, retained the engine/render/Renderer3DModels.cpp wasm32 correction
from 4ce403ddf50b398d36b117b8b381b42256f0b622, and combined the coastal LOD
assertions with the new binder exclusion in tools/renderbench/verify_museum_macro.py.
The owner requested integration without tests after approving a one-time
readiness exception for PR 304. No test result is claimed for this resolution.
Next step is a fresh quick suite and platform verification on main.

## Verification on main after #304, 2026-12-04

53aaf571d02431b64a4218565eb02a85d3f1fbe9 records docs/evidence/pr304-main-authoring.json and its log against 34658b521191a0d8c17d9cea3598aabd458a5dbd. Verified all 16 metric starters and 33 source hashes, the dedicated Metal comparison with 17 frames at 1920x1080 (two wood views), the 1,673-instance regenerated coastal field, nine distinct planter patches, three earlier render readbacks, MCP registry and guarded editing, 31 Studio tests, 310 skills and 121 site entries. See docs/evidence/pr304-comparison.jpg for the offline chapters. This comparison is a standalone illustration. The packaged scene verifier reused earlier camera captures. No new production publication or Android driver claim.

The strict MACRO check initially rejected a pending implementation field and two obsolete reports on a pre-squash branch. Replace only the active report list after the merged Mac run and retain the older evidence as history. GitHub job 144610741731 for the Android SDK plugin build received HTTP 429 while resolving Gradle dependencies. The local native suite does not cover this download.

### Mac and Metal results
4ba7d1a6a6e6b9e598ceb8e51d6795d952829323 records docs/evidence/pr304-main-mac.json and log for main 34658b521191a0d8c17d9cea3598aabd458a5dbd. Built aiversemcp, aiverse_editor, aiverse_macro_material_tests and aiverse_macro_renderer_materials_metal. Four focused CTests including dedicated, pooled and GPU ICB passed on Metal, followed by tools/list and mcp_registry parity, guarded authoring and baking. The standard ./run-tests.sh --quick --build-dir $BUILD_VOLUME/AIVERSE-builds/aiv292/all-tests --jobs 8 --ctest-jobs 4 passed 623 of 629 tests in 1144.08 seconds with zero failures. Six skips were museum_range_assets, material_technique_frame, model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame and lens_metal_frame. Review the active reports and strict MACRO gate next.

### Manifest verification
0dc72257e48fbd2a33c522280413b03f6fcca216 updates docs/features/macro-microgeometry.json from the two merged receipts, includes the new MCP tools and retains the previous material history. Next run check_feature.py --ready and audit_compliance.py against the merged main commit.

### Final readiness
At af39a89e060a67ebe203f28a99dbf3bf5d507fe1, python3 tools/agents/check_feature.py docs/features/macro-microgeometry.json --ready and python3 tools/agents/audit_compliance.py --base 34658b521 both passed with one manifest and zero errors. This follow-up contains only the two reports, their logs, comparison sheet, feature manifest and handoff.
