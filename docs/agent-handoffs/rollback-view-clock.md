# Network presentation clock and Lua follow cameras

Branch `codex/rollback-view-clock`, owner network and client presentation.
Base main cec3f65ba501b99f70aa7642b6494677e40be8cb. Also reproduced by source
inspection in v4.2.0. The game used in the original report is external.

## Plan

Use the current rollback accumulator for network rendering only. Clamp
backlog without extrapolation. Keep simulation checksums and tick scheduling
unchanged. Bind the existing view.visual_position reader to the interpolated
and predicted scene, excluding invisible and remembered positions. Test
20 Hz ticks at 60 Hz render cadence, rate changes, waits and corrections,
plus Lua camera samples and visibility. Publish no external project code.

## Engine patch

Plan 9ac1b4b324bc86953ca9f5ff75229ab02df38f0a. Implementation
e64e49eb30b2a3aa81ccfb7cb0dcf38b2ad631d1. The patch for
engine/net/Rollback.h, apps/client/GameClient.cpp, engine/view/game/GameView.h,
tests/net_tests.cpp, tests/tests_script_commands.cpp, docs/lockstep.md and
docs/scripting.md applied cleanly to the corresponding Git blobs from
v4.2.0. No release build or third-party game was run. The separate branch
build was superseded by testing in the 5.0 tree as requested.

Integration 4bed13e8bcf7fe2b838c614cb3541a23d7c8e7b2 and
691db3bee72e3d8c1ec416c6f852b570a6bcbcb0, feed
735fe847385e82131d19c2f0dd397353d1fec0b2. The two net_render_alpha
tests passed 129 checks in the 5.0 Mac executable. The first compute
catalog check caught an unregistered exemption for the presentation lookup.
The follow-up registers it in engine/compute/ComputeTwinCatalog.h.
Next run the Lua fixture, client build and platform tests on the combined tree.

## Focused Mac checks on the combined source

Catalog fix 6d547c4d81f57a8b310f85a20284af71785e3b36, integration
e7ae84216ed67f05faba40bd4de8fc83f72e2f76. The catalog guard passed
with 218 entries. The eight-file code, tests, catalog and documentation
patch (including source change ea0ee8d60001c47d9fb66f02f3d82002efbacf03)
also passed git apply --check on the v4.2.0 blobs. The tag is unchanged.

At fa2b075b8f10a56fff168777c1ff949d66598747, docs/evidence/combined-5-clock-platforms.json
and its .log.txt record 129 network assertions and 47/47 focused CTests,
including XR mapping, Studio plugins, migration, file mocap, LIQUA,
splat scenes, season cover, video, camera behavior and PULSE recovery.
The site check passed for 294 entries. No layer inversions were detected.
These are selected cases and do not certify device performance or Mac quick.
The separate nav_sparse_hierarchy retry timed out at 240.35 seconds.
Next verify the rebuilt Lua follow-camera, visibility guards and client.

## Lua and visibility checks, 865a08f9a4accc2106c9f3ef263c0c9439a34697

Rebuilt aiverse_tests. See docs/evidence/combined-5-clock-view.json and
its .log.txt. All 91 checks passed across six tests. The new Lua case
covers five interpolation fractions, a final position offset, x/z/y order,
absence of a reader, generation mismatch, hidden, remembered and blip targets,
and invariant simulation state. The remaining cases cover existing Lua camera
and selection behavior, fog memory and the adaptive STRATA budget.
The navigation executable finished successfully outside CTest in 410.84 s
(168.37 user, 2.30 system), with 432 valid routes and 48 unreachable queries.
Both CTest timeouts remain failures. No timeout or acceptance threshold changed.

New focused reports replace stale primary references only for the cases
listed under checks.tests in the affected feature manifests. Prior reports
remain linked as historical evidence, including device, browser and Studio
results. These checks do not certify new platform coverage. This Mac quick
configuration has standalone client disabled, so the standalone target was
unavailable. Build the shared GameClient via aiverse_hosted_view_tests and
aiverse_client_controls_frame, then verify both with CTest.

## Linked client, 688a52ec2a6d9bf10311ba9cd46d71c1d32111dc

The configured Mac targets aiverse_hosted_view_tests and
aiverse_client_controls_frame built the shared GameClient.cpp. Both CTests
passed in 23.63 s. See docs/evidence/combined-5-clock-host.json and its
.log.txt. These cover the client host and controls. The dedicated Lua and
network cases above verify the intermediate positions and clock behavior.

The concurrent network PR #627 for issue #624 implements the same bounded
fraction as renderAlpha(). Keep one implementation when integrating that PR.
Its COW regression and the Lua reader here have different coverage. Do not
attribute the external game script or a live match capture to either branch.

## Integration follow-up

Network handoff 24ef557b85634104a7d9404d7cea575aba5e5748. Main cec3f65ba5
synchronized at 63789f80e58bc9febb7a7f1fb8fbcc0c95670bf2 using the reviewed
merge 0aa01cdb92. The resulting tree passed the site check (295 entries),
24 manifest structure checks and diff whitespace validation. Earlier Mac
results predate this sync.

Adopt the exact session owner and COW regression from the reviewed source
of PR #627, cf28df0a740d44cb4b205f396edf310a1765e498. Use renderAlpha
as the only API, retain the Lua callback and 60-frame validation. Keep
the original PR branch and delivery history intact. Rebuild the COW case
and both network presentation tests after the sync.

## Post-sync network regressions

89c3bd0e4a74a83282f10bdac98e4460f95d20e6 planned convergence.
76d1b48ce4b0b8690b7bee7a83fe17ec8a6ba20f replaced the local name with
the renderAlpha implementation and the extra snapshot test from PR #627.
At 129cd08ddbab741d7b23b41909127ec1794e44e2 the rebuilt Mac aiverse_net_tests
passed all 129 checks including input arriving late, half rate, pause and
backlog. Both modes in ecs_cow_rollback_session_test passed too. See
docs/evidence/combined-5-627-network.json and its .log.txt. The earlier
Lua and hosted view results cover their original commits only.

## Rebuilt view tests after the shared clock change

At 31216e4135fbb57646d7114e37e3ce5f11493f81, all six rebuilt view, selection,
memory and geometry cases passed again, 91 checks. The new Lua case
contributed 17. See docs/evidence/combined-5-sync-view.json and .log.txt.
The linked client after the sync is a separate check.
