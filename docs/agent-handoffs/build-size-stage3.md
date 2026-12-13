# Shipped build size — Stage 3 handoff (Vulkan under auto, Linux run)

Owner: build. Branch `claude/project-thread-6whn87`, commit `2b63eeb5` on top of Stage 2 (`ca1197c3`).

## What changed

- `tools/aiversebuild/BuildSize.h` `projectRequestsVulkan(game, target)`: game.json `"graphics"` (string or
  per-platform object, same reading as `engine/platform/GraphicsSettings.h`) asks for Vulkan on Windows, Linux or
  Android. `packaging.engineModules: ["auto"]` now links the Vulkan backend for such projects (before, auto never
  linked it and those games silently started on GL); every other auto project stays without it. An explicit
  module list without `vulkan` for such a project prints a warning.
- `docs/build-size.md`: Vulkan/glslang/SPIRV-Tools share measured on the Linux client.

## Measurements (real builds)

Linux client symbol attribution on main (unstripped `nm -S`): SPIRV-Tools 5.0 MB, glslang 1.9 MB, Vulkan backend
0.4 MB, RmlUi 2.8 MB, ImGui 0.9 MB, engine game 10.7 MB, render 8.6 MB.

| `demos/order-upgrade`, Linux Release | executable | content | total |
|---|---|---|---|
| main, no engineModules | 63,606,080 B | 2.1 MB | 65.7 MB |
| Stage 1, no engineModules | 49,664,696 B | 0.39 MB | 50.1 MB |
| Stages 1-3, `engineModules: ["auto"]` | 36,645,048 B | 0.39 MB | 37.0 MB (−44 %) |

The Stages 1-3 auto client was launched under Xvfb (Mesa llvmpipe, `--map 0 --spectate`): the pack mounts, the
match runs, HUD, minimap and the project's native rules buttons draw; capture after 35 s:
`docs/evidence/build-size/linux-auto-size-match.png`. Killed by the harness (exit 143), no crash.

## Tests

`bash tests/build/build-size/run.sh` PASS (settings now include the Vulkan cases).

## Next

Squash after the 4.0.0 tag (coordinator), Mac/Android checks on main, devlog. Later stages in `docs/build-size.md`.
