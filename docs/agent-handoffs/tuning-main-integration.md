# Tuning and Compute main candidate · 2026-12-16

Branch integration/tuning_compute_516 over origin/main cec3f65ba501b99f70aa7642b6494677e40be8cb. The source branch feature/aiv20261216_tuning remains intact at c40030ea4737fa1087cf084c198e3b1ee2aa31d1. See docs/agent-handoffs/roadmap-acceptance.md and docs/agent-handoffs/tuning-compute-quick-mac.md for the combined code checks and earlier failures.

## Publication data

fb56782a68430adecd9eacb3ee0a3fc92de69073 updates nine delivered milestones in docs/devlog/systems.json, keeping their assigned release targets and leaving independent acceptance tasks open. New bilingual entries in docs/devlog/entries cover gameplay-difficulty-curve, agents-pulse-detail, compute-metal-orca and build-roadmap-verification on 2026-12-16. Regenerated docs/devlog/live with Python 3.12. All four entries and their eight linked captures were present on both the Russian and English system diaries. The local site build included nine languages, 1386 pages, 298 entries and 609 media files. No runtime, public API or serialization changes since the previous combined gate.

6c2304487a2c6383fce2d860c63a2274b0038c45 refreshes the 12 manifests with docs/evidence/tuning-main-mac.json and its paired log. Prior evidence remains under each tests check. Passed the site check, 10 site tests, Chromium parity and interaction checks, five COLLAB runs, native Meta summary of 400 simulated players, adaptive policies, full difficulty trials (173 seconds), 14 curve checks, 76 PULSE Python tests, three pipeline cases, MCP registry, Studio suites, 18 focused Release CTests and CPU/GPU checksum comparisons. Strict audit against origin/main reported zero errors.

## Mac gate

Ran ./run-tests.sh --quick --build-dir "$BUILD_ROOT/merged-quick" --jobs 16 --ctest-jobs 4 with Debug x86_64 on macOS. Initial run on fb56782a68 had 983 passes, seven skips and one lighting timeout in sun_vsm_renderer_casters_metal (180.42 seconds). Repeated the full suite with identical settings on 6c2304487a2c6383fce2d860c63a2274b0038c45, tree 0e478d2012d623023494e167d64417d7fe4c54ea. Configure, build and CTest passed. JUnit counted 984 passes, zero failures and seven skips out of 991. Total test time 1484.46 seconds. The lighting test passed in 86.63 seconds. All 23 tuning and Compute cases passed. Skips were museum_range_assets, video_clip_ops, material_technique_frame, model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame and lens_metal_frame.

This handoff is the only subsequent file change. Next squash this integration branch as one commit over the checked base, compare tree IDs, verify strict gates on the squash and check Site publication after push. Remote CI and production publication have not run at this checkpoint.
