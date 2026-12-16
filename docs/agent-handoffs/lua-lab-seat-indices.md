# lua_lab checksum investigation, 2026-12-16

## Cause

The reference in tests/checksums/baseline.txt dates from b6cbc31330 (2026-11-25).
The fixture in tests/checksums/games/lua_lab has no diff from that revision.
E1.1 (22901fff76bbfc757695369a0e022bc3399ffee5) calls setPlayerSeats before module setup.
The two player entities take indices 0 and 1. Units now start at index 2. GameCore hashes packed
handles directly. Units.cpp, Combat.cpp and Avoidance.cpp also stagger work by tick plus entity index.
This affects gameplay, including match duration. See ecs-only-migration-e1-1.md, Compatibility.

## Controlled replay of the old allocation order

Local experiment on the deterministic Mac arm64 runner from the E4.3a handoff. The reference build uses
the same engine sources as 595623f0f72f5354d27713efc08327545026fb5d. Recompiled a temporary copy of
engine/sim/Simulation.cpp into the test runner, leaving all match code, scripts, hashes and RNG alone.
No diagnostic switch or allocator changes are in the product.

To repeat the experiment, immediately before setPlayerSeats in Simulation::setup, initialize a valid empty
World::EntityState with 4096 plus seat-count dead, generation-zero slots. Push 4095 through 0 onto its
free list, then 4096 + seat-count - 1 through 4096. Check World::validEntityState and call restoreEntityState.
The LIFO allocator assigns the two seats 4096 and 4097, then issues 0, 1, ... for the game, recycling
destroyed entities normally. With the probe disabled, the full seed 1 checksum log matched the unmodified
runner byte for byte. Run each with the fixture, --seed 1, 2 and 3, --quiet and --checksum-log "$LOG".

| Seed | Original golden | Old unit indices | E1.1 seat indices | First logged tick, old / current |
|---|---|---|---|---|
| 1 | 83641ec906094002 | 83641ec906094002 | fb4eba5b78b09493 | 20, 6cb9da3feb138b5b / 9e9aa38ac4fd5023 |
| 2 | 54be03adc4f9c9af | 54be03adc4f9c9af | b137b821323ec7e4 | 20, cfe7e3df813c4ba1 / aa2f25953da1cb11 |
| 3 | 96bd5e21f9a3ef7f | 96bd5e21f9a3ef7f | 9e268bd3d0da00af | 20, 6747287eccc6c95a / 8a1a45d9ff43caa2 |

Seed 1 changed from 396 simulated seconds and 333 commands to 461 seconds and 396 commands.
Restoring only the old allocation order recovered all three historical sums. E4.3a and the first native key
query match the normal control on all 2629 checksum rows. The historical baseline remains unchanged.
Review any future golden refresh against the full suite, including other games affected by E1.1.

## Targeted 5.0 reference decision

After E4.3b and the v2 query migration, compared each of the 2629 checksum records with the
pre-E4.3a control, E4.3b and the seat-query build. All four logs per seed are byte-identical.
The historical seat probe finished at ticks 7921, 11871 and 9161 with the exact previous goldens
above. The normal games finish at ticks 9221, 30531 and 12781. E1.1 is the accepted breaking change
in docs/agents/ecs-only-audit.md and ecs-only-migration-e1-1.md, Compatibility.

Only the three lua_lab lines in tests/checksums/baseline.txt now use the E1.1 seat allocation results.
The previous values remain in the table for reproduction. No bulk --record, tolerance, fixture, runner
or allocator change. The other 93 lines were left intact. They require their own investigation if they drift.
