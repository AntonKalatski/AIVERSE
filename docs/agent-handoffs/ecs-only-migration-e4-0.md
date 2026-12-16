# ECS-only migration E4.0: every native module source compiles in the Linux build (2026-12-16)

Branch `claude/project-thread-pmoarn`. Plan: `docs/agents/ecs-only-audit.md` (stage E4: native and Lua API).

- 24 native module sources under `demos/`, `examples/` and `games/` were compiled by no Linux target (aiversebuild
  builds them per project). `examples/native/income/Income.cpp` had not compiled since E2 (it read
  `GameState::players`; now `sideEconomy(world, slot)`), and `CommunityServerExtension.cpp` kept an unused variable from E3.6.
- CMake target `aiverse_native_sources_check` (OBJECT, compile-only, part of `all` when tests are built) compiles them
  with the engine flags plus each file's own folder and its parent on the include path. A module API change in E4
  fails the Linux build here instead of in a user's project. `VoxelHostDisabled.cpp` is left out (a stub that
  conflicts with the voxel game's own targets when named here).
- Survey for E4: the 29 native modules in the repository use `setup`, `tick`, `command`, `scriptCommand`,
  `liveConfig`, `inspectComponents`, `viewSnapshot` and `openLua`; none overrides the 15 gameplay hooks
  (`damage`, `unitDied`, `unitSpeed`, `allowSend`, `garrisonGrowth`, `upgradeOrder`, `assault`, `allowDefeat`,
  `filterCommand`, `sceneBodies`, …), which only the Lua twin adapter (`NativeLua.cpp`) forwards.
