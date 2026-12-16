# ecs-only-migration — stage E1.4 handoff (per-slot module stores are components)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (E1.3 landed in main as 11f29473). Target release 5.0.0.
Plan: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md), findings 2.3 / 2.4.

## What changed

- `engine/game/GameState.h`: sparse per-side access `sideIf<T>(w, slot)` and the range `sidesWith<T>(w)` (seats that
  have T, slot order; skipping uses `has<>` so no change notifications).
- Career: `CareerStore::players` → `SideCareer{careers}` on all seats (`assignSides`).
- Prompts: `PromptStore::players` → `SidePrompt{prompt}`; `PromptStore` keeps `picks`.
- Raid: `RaidStore::players` / `receipts` / `find()` → `RaidPlayer` component (new `receipt` field) on the seats of
  raid players, removed from all seats on setup. Raid.cpp, RaidApi, RaidBot, ComputerPlayer, editor RaidOps,
  headless receipts.
- Services: `ServiceLedger::players` / `player()` → `CustodyPlayer` on the held player's seat via
  `custodyOf(w, seat)`; persistent component `traffic.custody_player` v1, `traffic.service_ledger` bumped to v2.
- Save streams of Career, Prompts and Raid and all hashes keep their former layout and order.
- `Save.cpp kSidePoolList` adds SideCareer, SidePrompt, RaidPlayer; `kSideComponentCount` = 13.
- Commerce left for E2: its accounts are records bound to slots (rebindable), not per-slot data.

## Tests (Linux x86_64 GCC Release, full build clean with -j3)

- `aiverse_tests`: 279895 checks, 0 failed (raid tests read `RaidPlayer` through `raidPlayers()` / `sideIf`).
- Full CTest (before the last main merge): 987/994. Failures not from this change: `aiverse_net_tests` (no IPv6),
  `skill_audit`, `compute_twin_catalog`, GPU tests without a device (`terraweave_vulkan_forest`,
  `terraweave_gles3_forest`, `studio_vulkan_panel`), and `ecs_only_engine`, which fails on main since XR X8f added a
  virtual to `engine/xr/ArSession.h` (10 hits, limit 9; reported to the XR owner, limit not raised here).
- After merging origin/main: `aiverse_tests` rebuilt, 279895 checks, 0 failed.
- Not run: Mac, Windows, Android, iOS, HTML5.

## Next

E1.5: remaining per-slot lists (EnvState fogSeen, Modes zone/outcome, Mech decks, Strategic treasury, Progression
magnet/kills, Trigger fired/edge, DirectControl pilots). Mac quick gate on the merged tree via the coordinator.
