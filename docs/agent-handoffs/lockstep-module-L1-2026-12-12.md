# lockstep-module L1 — numeric mode guard and Replay v2

Owner: network. Branch: claude/project-thread-pe2gdo. Stage commit: e893da74265ef3b133ee5c633e98b159b04e4cb7 (base origin/main 694d6a93).

## What changed
- `engine/net/LockstepMode.h` (new): `lockstepSupported`, `lockstepRefusal`, `LockstepModeError`, `requireLockstepMode` over `kNumericMode` (`engine/core/NumericMode.h`).
- `RollbackSession` constructor throws `LockstepModeError` in a float build; `NetClient::attach` emits `NetEvent::Error` `net.error.numeric_mode` and builds no session; the lockstep `Server` answers every Hello with `ErrorCode::NumericMode` (new enum value appended) in a float build.
- `compatibilityKey` appends `|numeric:float` in a float build; the deterministic key is unchanged (external matchmaking format kept).
- `Replay` v2: `numericMode` + `buildId` (`aiverse-<version>|<compiler>|<os>-<arch>|<mode>`, version from CMake `PROJECT_VERSION` on Replay.cpp only), `playableHere()`. v1 files decode as deterministic; `version` is kept so `encode()` round-trips byte for byte (ScenarioTimeline archives compare re-encoded tapes).
- `aiverse_headless --replay` and the community LLM host refuse replays that this build cannot reproduce.
- Lang key `net.error.numeric_mode` in en/ru.

Agreed with the fixed-point thread: these protocol marks belong to this feature; save/persistence marks stay with numeric-mode.

## Tests (Linux x64, clang, Release, deterministic build, tested SHA e893da74265ef3b133ee5c633e98b159b04e4cb7)
- `aiverse_net_tests`: 323 checks, 1 failed. New `lockstep_refuses_the_float_numeric_mode` and `replay_v2_records_numeric_mode_and_build` pass; `net_desync_is_detected`, `net_server_verdict_matches_offline_on_a_tile_map` pass. The one failure is `transport_udp_survives_packet_loss`, IPv6 echo to `[::1]`: the cloud container has no IPv6 (/proc/net/if_inet6 empty); unrelated to this change (no transport code touched), failed 3/3 reruns.
- `aiverse_headless --project skirmish --seed 3 --record` then `--replay`: "Replay OK: 8271 ticks, 218 commands, 413 checkpoints" with a v2 file.
- `tools/numeric/check_numeric_mode.py`: ok. `tools/genre/check_engine_genre_free.py`: unchanged (ident 0, game 0, word 5).
- NOT RUN: float build (a whole-engine float build does not compile yet, docs/numeric-mode.md), Mac quick gate, Windows/Android/web.

## Next
L2: per-section state hashes (`Hasher::section`, `Simulation::checksumSections`), desync dump and `aiverse_desync diff`.
