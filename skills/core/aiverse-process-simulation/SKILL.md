---
name: aiverse-process-simulation
description: Run bounded deterministic discrete-event what-if scenarios with finite resources, FIFO queues, multistep jobs and paired seeded comparisons.
---
Use `<aiverselib/process/ProcessSimulation.h>` and link `AIVERSE::lib_process_simulation`. See [API guide](../../../docs/process-simulation.md).
Build an immutable Scenario from an authorized snapshot, then call `run(scenario, seed)` or `compare(baseline, variant, repeats, seed)`. Never use the transient model as a second live ECS authority. The host owns authentication, persistence, calibration and presentation. All time values use one integer unit; no clinical assumptions or I/O exist in this library.
H10 core only: oldest eligible (FIFO for a single pool), fixed capacity, uniform duration jitter, fixed arrival population, clipped horizon. Paired p05/p95 are empirical scenario deltas, not validated predictive intervals. Do not promise operational or medical outcomes.

H11c: use `Step.additionalPools` for atomic one-slot bundles and `Job.retainedPools` for whole-job leases (retained IDs disjoint from all transient pools). Include cleanup as the final step to hold a bed or asset through cleanup. No partial acquisition; retained occupancy includes waiting. Do not treat auxiliary resources as independent clinical decisions.

H12b: `Pool.calendar` changes the dispatch limit at explicit timestamps; zero closes a resource, never cancels active work. Inspect scheduled slot time and over-capacity slot time separately. `Job.priority` 0..100 selects the highest eligible request without preemption; equal priorities keep queue order. Never infer a clinical priority.

H13: use `ProcessOptimizer.h` for exact bounded enumeration over explicitly priced capacity/calendar options. Supply hard completion and wait constraints (including per-priority-group bound). All candidates use common seeds. Do not equate synthetic feasibility with clinical or financial validation.

H13b: when inserting deterministic transport steps, give stochastic service steps stable sampleKey values (original index+1); duplicate effective stochastic keys are invalid. Use lowestElapsed and completion constraints when travel time matters, rather than queue wait alone. Elapsed duration is observed and censored at horizon.

H13c: use ProcessValidation.h to validate already selected candidates on separate deterministic seed domains, nominal arrival jitter and compressed peak arrivals. Do not select or rerank on the holdout; report failures and empirical uncertainty. Fixed demand volume is not increased by compression.
