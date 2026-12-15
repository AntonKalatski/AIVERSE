# ecs-only-migration — stage E2.6 handoff (mode point counters are components; E2 closed)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (E2.5 landed in main as 1317a574). Target release 5.0.0.
Plan: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md), finding "per-entity vectors in *Store resources".

## What changed

- `engine/game/ModesData.h`: `ModesState::pointProduced/pointKills` (by entity index without generation) →
  component `ModePointStats{produced, kills}` on the garrison point.
- `engine/game/Hypnosis.cpp` (`notePointProduced`), `engine/game/Modes.cpp` (kills, reset on capture, hash, save
  `ioByIndex`), `games/bunker-wars/native/bw-ai/BwAIWorld.cpp` and `BwAITests.inc` read the component.
- `Save.cpp kModulePoolList` + `ModePointStats`; `kModuleComponentCount` = 14.
- Behaviour: a point whose entity index was reused no longer inherits the old point's counters.
- E2 is closed. The two remaining `entity_store` hits are derived caches in the GameCore host
  (`gatherCount_`, Vision cache entries) and move with E3.

## Tests (Linux x86_64 GCC Release, -j3)

- `aiverse_tests`: 279947 checks, 0 failed (modes, bunker-wars point stats via aiverse_bunker_wars_tests, save / replay).
- `aiverse_bunker_wars_tests`: 44 checks, 0 failed.
- Full CTest: 990/995. Environment failures: `aiverse_net_tests` (no IPv6) and three GPU tests without a device. Also
  `compute_twin_catalog`, which fails on main since 7162e9fe (Taiga hooks): `engine/game/ColliderShape.h` has a
  `GPU-TWIN: exempt` marker that ComputeTwinCatalog.h does not name. Not from this stage; reported.
- Not run: Mac, Windows, Android, iOS, HTML5.

## Next

E3: split GameCore (systems out of the host object, host subsystems behind GameHost → resources + systems), with the
derived caches `gatherCount_` and the Vision cache; `Strategic::treasury_`.
