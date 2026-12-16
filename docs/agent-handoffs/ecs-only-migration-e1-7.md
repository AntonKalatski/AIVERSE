# ecs-only-migration — stage E1.7 handoff (hero pilots are components on the seats)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (E1.6 landed in main as b60e9ff9). Target release 5.0.0.
Plan: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md), findings 2.3 / 2.4.

## What changed

- `engine/game/DirectControl.h`: `DirectControlStore::pilots` removed (the store is the active marker);
  `DirectControlPilot` is a component on the seat entities, assigned at setup with the first hero type.
- `engine/game/GameState.h`: `allSides<T>(w)` range over slots 0..N of a dense side component.
- Rewritten (script, then by hand): DirectControl.cpp, Driving, Arsenal, Traffic, TrafficCity, ServiceCustody,
  ServicesApi, city net (CityNet, CityMirror), GameView weapon aim, direct-control and raid tests.
- Hash and save keep the slot order; `Save.cpp kSidePoolList` + DirectControlPilot; `kSideComponentCount` = 19.

## Tests (Linux x86_64 GCC Release, -j3)

- `aiverse_tests`: 279895 checks, 0 failed.
- Full CTest: 990/994; failures are environment only: `aiverse_net_tests` (no IPv6), `terraweave_vulkan_forest`,
  `terraweave_gles3_forest`, `studio_vulkan_panel` (no GPU).
- Not run: Mac, Windows, Android, iOS, HTML5.

## Next

E1 is closed. E2: per-entity vectors in *Store resources (Encounter, Progression units, Arsenal, Traffic, FieldOps,
Raid uses/channels, EnvState units/autos, Modes point counters) → components; Commerce accounts.
