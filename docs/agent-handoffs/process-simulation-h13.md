# H13 — bounded exact resource optimizer

Parent H12b 3bda18e35de8993a06f7014531c086b708d42e17; plan 9fc61643a5c670925f157fa6835afe4854375fdc; implementation 18e3c9cf3dd345c32e07a610ed394bf1e923abe5. Engine feature branch feature/process-simulation-h13; engine main unchanged.

ProcessOptimizer.h wraps the same isolated analytical solver. Explicit pool alternatives replace capacity and calendar, each with integer cost. Deterministic canonical enumeration, common random seeds, hard budget and per-run completion/population wait/priority-group mean wait constraints. Ranks cheapest feasible or lowest mean wait, no feasible explicit, no scenario mutation. Costs are input weights, not actual financial claims. Limits: 512 combinations, 100 repeats, conservative 2M work cap; existing per-run dispatch budget still applies.

Changed ProcessOptimizer.h, tests/libraries/process_optimizer_tests.cpp, root and standalone CTest wiring, docs/process-simulation.md, skill, library catalog version 0.4.0 and feature manifest. No duplicate package target.

Actual Linux isolated evidence: git hash-object verified ProcessOptimizer.h 8a720941009655ca6ff486152adfb9560041280e, optimizer_tests.cpp 962a95c8de21dc1b2292cb29d5be4dcd3cacf97b, ProcessSimulation.h b722778e32f47b58353fea720a30b511197a7963, Random.h 6576f72e3d2548f2b6810012c6622d076597c287. Commands g++ -std=c++20 -Wall -Wextra -Werror -pedantic -I. optimizer_tests.cpp -o optimizer-test && ./optimizer-test; clang++ same flags with -fsanitize=address,undefined -fno-omit-frame-pointer then ./optimizer-san. Both PASS. Existing process_simulation_tests.cpp compiled and ran GCC PASS. Cases cover budget, no solution, cost vs wait, canonical ordering, calendar reopen, repeat reproducibility and invalid calendar.

NOT RUN: full CMake/CTest, catalog generator/check, clean-checkout evidence, performance stress, Mac/Windows and downstream native integration. No production acceptance. Next: exact header on SDK pin, JSON API and synthetic optimizer panel. Later: spatial optimization, richer objective metrics, independent validation and performance.
