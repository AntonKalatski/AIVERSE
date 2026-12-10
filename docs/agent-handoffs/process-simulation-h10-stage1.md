# H10 stage 1 — shared analytical process core

Implementation: 88df49a2d887c4f74933a5e1bc882e869aa1bc16. Root CTest wiring: 5eaf1753b2b6b7851dfaef07a0118f3d21f929ec. Planning commit 49973f62806c8dd002fc17f4b01293917f8e89a7. Base main 27dae8195f409c3747f4b013b44a7ebf23071472.

Changed: libraries/include/aiverselib/process/ProcessSimulation.h, library/skill catalogs, skills/core/aiverse-process-simulation/SKILL.md, docs/process-simulation.md, tests/libraries/process_simulation_tests.cpp, standalone and root CMakeLists.txt, feature manifest/policy/roadmap.

API: immutable Scenario -> run(seed) / compare(repeats,seed); finite pools, sequential steps, event-time batches, ID tie-break, paired PCG streams from existing random library, explicit censoring and busy-time accounting. No I/O, no live state mutation or parallel authority.

Actual evidence (Linux container, isolated copied files; verified git hash-object against fetched blobs): ProcessSimulation.h fdafdc7c75317aa384e54b24a5046b636af8569f, Random.h 6576f72e3d2548f2b6810012c6622d076597c287, process_simulation_tests.cpp aef572af878e113bf9eb20caf61829158e60368b. Both GCC and Clang commands `<compiler> -std=c++20 -Wall -Wextra -Werror -pedantic -O2 -I. process_simulation_tests.cpp -o process-test` then `./process-test` returned PASS. Checks: deterministic FIFO, input order independence, multistep, censoring, horizon boundary, 32 paired repeats and invalid inputs. Network checkout unavailable; full CMake/CTest, catalog generator/check, evidence.py clean-checkout provenance, performance, native module, Mac gate, Windows NOT RUN. No strict readiness claim.

Limits: single-resource steps, fixed capacities, FIFO, no travel/shift schedule or real-world calibration. p05/p95 describe sampled deltas, not validated prediction intervals. No release or main merge. Next: Hospital read-only synthetic pathway adapter, development engine pin compatibility; then graph, calibration, full native/Studio integration.
