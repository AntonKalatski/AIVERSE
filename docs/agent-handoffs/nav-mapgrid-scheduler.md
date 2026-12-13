# Handoff — map grid unit paths on the NAV path request scheduler (4.1.0)

Approved for 4.1.0 (2026-12-12): move MapGrid onto the path scheduler. Chosen form: a project option, default unchanged.

## Changed
- Rules `movement.pathRequests` (`"sync"` default, `"async"`), `movement.pathBudget` (searches per tick, default 8),
  `movement.pathAging` (default 30; 0 = no aging). Parsed in `engine/game/GameData.cpp`.
- `GameCore::unitPath` (Units.cpp): orders (`moveToVia`, priority 1) and re-paths (flow fallback, stuck re-paths in
  Units.cpp, Avoidance.cpp, Planets.cpp; priority 0). Sync: `findPath` now, the same arguments as before. Async: the
  unit keeps `moving`, clears its path and records `Mobile::pathWait` (sequence from `GameState::pathSeq`), submit
  tick, priority, nodes, clearance, soft. An order while waiting keeps the request's place and age.
- `GameCore::servePathWaits` (start of movement): waiting units (stopped ones drop their request) are submitted in
  request order to a fresh `nav::PathRequestQueue` (no cache), `tick()` runs `pathBudget` whole `findPath` searches
  from each unit's current position. Movement loops skip waiting units.
- Persistence: Mobile fields and `pathSeq` from save version 14 (`kSaveVersion` 14); async games always write 14
  (`minimumSaveVersion`), other games keep their old version and bytes. Checksums hash the waits only in async games.

## Evidence (Linux x64, this container)
- `aiverse_tests async_unit_paths_through_scheduler`: sync never waits; async with budget 4 serves at most 4 per
  tick (30 orders spread over ticks), all 30 units arrive in both modes; save/load with requests waiting continues
  with equal checksums and bytes; saving does not change the run; the option changes the outcome.
- Full `aiverse_tests`: 279655 checks, 0 failed (determinism goldens and NAV path goldens unchanged).

## Not run
- Mac quick gate and Android for this change (CPU only; Metal NAV gate on main passed before it, per the Mac thread).

## Next
- Optional: resumable jobs (tickJobs) for the simulation would need job progress in saves; whole searches keep it exact.
