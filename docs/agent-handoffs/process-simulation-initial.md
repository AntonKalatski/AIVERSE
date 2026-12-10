# H10 · process simulation initial

Base AIVERSE main `27dae8195f409c3747f4b013b44a7ebf23071472`. Hospital SDK `3e0da3eccea8c411ad149b378655aee869e2c960` pins a diverged integration branch; do not silently repin.

Scope: pure bounded deterministic what-if computation over immutable inputs, not authoritative ECS or a replacement for live world state. No I/O. Host owns ECS, snapshots, authorization and persistence. First stage: finite FIFO resource pools, multi-step jobs, integer timestamps, seeded paired comparisons, explicit horizon/censoring. No medical assumptions in shared code.

Acceptance: deterministic tie-breaks, resource contention, multistage transitions, horizon accounting, invalid input rejection, unchanged input, common random numbers, headless fixture. Native and Mac acceptance NOT RUN. Subsequent stage: Hospital adapter and full SDK verification after engine pin reconciliation.
