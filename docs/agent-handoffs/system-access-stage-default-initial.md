# SystemAccess::stageName has a default initializer

Base: main at 53d665a716. Branch `fix/system-access-stage-default`, code commit
1b8a6a7f4d7090511b63d1b1294096f8f0a8c395.

## Problem

bc306be56d added `std::string stageName;` as the last field of `SystemAccess` (`engine/sim/SystemAccess.h`). Eight tests
aggregate-initialize `SystemAccess` without that field (`tests/ecs_cow_parallel_test.cpp`,
`tests/ecs_experiments_test.cpp`, `tests/ecs_guarded_failure_test.cpp`, `tests/ecs_guarded_parallel_test.cpp`,
`tests/ecs_guarded_world_test.cpp`, `tests/ecs_simulation_bridge_test.cpp`, `tests/ecs_wave_executor_test.cpp`,
`tests/ecs_wave_replay_test.cpp`) and fail every clang and gcc build that uses `-Werror`:

```
error: missing field 'stageName' initializer [-Werror,-Wmissing-field-initializers]          (clang)
error: missing initializer for member 'aiverse::SystemAccess::stageName' [-Werror=missing-field-initializers]   (gcc)
```

Seen in Linux CI (x64 clang, arm64 gcc) on main at 7d8b7b3cdd.

## Change

- `engine/sim/SystemAccess.h`: `std::string stageName = {};`. Clang and gcc do not report
  `-Wmissing-field-initializers` for a field with a default member initializer, so every existing aggregate
  initialization stays valid. The value is the same empty string as before.
- No test edits.

## Test

The build itself: the eight ECS test targets must compile with `-Werror`, then pass.

Linux CI on the fork with this change: x64 clang and arm64 gcc built all eight targets and all eight tests passed;
an earlier run built four of them (`ecs_wave_executor_test`, `ecs_guarded_world_test`, `ecs_experiments_test`,
`ecs_wave_replay_test`) on x64 gcc and x64 clang, all passed.

## Not run

- Windows, macOS, iOS, Android, web; the Mac quick gate.

## Next step

Review; squash into main.
