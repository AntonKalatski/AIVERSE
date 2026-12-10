# H12b — capacity calendars and non-preemptive priorities

Parent H11c feature tip a42d268fb6d3c3ab23192d203947cecb15312a82; plan 07698cc6a3c3bd5f0b793d50aa90e13a246345dd; implementation c76f245706841e8267787d9bff136369c128ff30. Engine feature branch feature/process-simulation-h12b; main untouched.

Same isolated analytical solver. Pool.calendar is ordered explicit capacity changes, including zero; Job.priority 0..100 selects highest eligible, then FIFO and stable ID. Calendar and completion events apply before dispatch. No preemption/revocation. availableSlotTime and overCapacitySlotTime integrate scheduled capacity and excess occupancy; availableAtEnd records final schedule. Old initializers remain valid. Calendar entries included in work budget.

Changed ProcessSimulation.h, process_simulation_tests.cpp, docs/process-simulation.md, skill, library catalog version 0.3.0 and manifest. Existing root/standalone CTest target unchanged.

Actual isolated Linux test: copied exact sources and verified git hash-object: ProcessSimulation.h b722778e32f47b58353fea720a30b511197a7963, Random.h 6576f72e3d2548f2b6810012c6622d076597c287, process_simulation_tests.cpp 80af3355fb121e8006f210a0d32a08d4406157fe. Commands: g++ -std=c++20 -Wall -Wextra -Werror -pedantic -I. process_simulation_tests.cpp -o test && ./test; clang++ -std=c++20 -Wall -Wextra -Werror -pedantic -I. -fsanitize=address,undefined -fno-omit-frame-pointer process_simulation_tests.cpp -o sanitized && ./sanitized. Both returned PASS. Prior H10/H11c regression included; new cases for reopening without pending service, zero capacity, calendar overlap in bundles, excess occupancy, priority without preemption, stable ordering and invalid calendars. Network git checkout failed DNS; full CMake/CTest, catalog generator/check, clean-checkout evidence, performance, Mac and Windows NOT RUN.

Limits: aggregate capacity calendar, not real individual staffing, hard end-of-shift fit, aging/preemption, clinical triage or stochastic arrival distributions. No production readiness claim. Next: exact header on SDK development pin and synthetic scenario UI/API.
