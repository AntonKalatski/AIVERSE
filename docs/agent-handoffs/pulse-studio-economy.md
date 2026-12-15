# Studio player counts after ECS side migration · 2026-12-15

Owner Studio integration, branch `feature/aiv20261215_pulse_client`, implementation
`06d138827d83416fb7896d59afa2d153edb6c8bd`, coordinated plan `1bafd80d28` on feature/aiv20261215_pulse.

Only apps/studio-native/StudioGameSurface.cpp changed. The previous Studio build failed because
`playerCounts` still read the removed `GameState::players` vector. See ecs-only-migration-e1-2.md.
Read stock from the const overload of game::sideEconomy once per player. Remove the unused private
helper parameter at both calls. Preserve module and state checks, six-decimal history, integer live
counts, resource keys and player order. No simulation, schema, persistence or CMake changes.

Mac arm64 syntax check PASS on that source. Used the mac configuration's compile_commands.json
entry for apps/studio-native/StudioGameSurface.cpp, redirecting its source root to this checkout,
removing -c and -o with the object path, adding -fsyntax-only and the checkout include root.
Compiler returned 0 with no diagnostics. Build temporary files and Clang cache were on the configured
external build volume. git diff --cached --check passed. Full Studio link, live history comparison,
CI and merged-tree Mac quick gate NOT RUN in this branch. Next rebuild Studio on the combined tree
and check a local match's player history and current resources.
