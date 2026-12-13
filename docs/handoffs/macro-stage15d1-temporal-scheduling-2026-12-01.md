# MACRO Stage 15D1 — temporal scheduling and scratch pressure

Branch: `feature/macro-microgeometry-20261130`.
Base: `7006629a400cff68c61c0a2e619814837ace60bb`.
TerraWeave integration remains delegated; no terrain files changed.
No merge to main.

## Delivered

- `ScreenTileHistory` stores only CPU scheduling preferences for
  actually encoded tiles. Separate staged/previous lists; no stored
  colour, depth, resource handle or geometry. Resize, frame gap,
  repeated/reversed serial and unfinished transaction invalidate
  old history. Failed or merely planned tiles never enter the next
  preference list. Sorted bounded history validates input.
- `planScreenTiles` and demand collector accept optional history.
  Descending material priority remains primary; centre-first ties
  use a bounded retention bias of 4096 in squared doubled-pixel
  coordinates. After a rate-2 encode, retain 2x2 until two consecutive
  low-rate frames are encoded before allowing requested 4x4 promotion.
  No missing demand is restored. Current jobs/sample budgets remain
  authoritative. No-history callers keep legacy order and rates.
- PRISMA owns up to 16 independent CPU histories keyed by stable view
  identity. Forward through existing PRISMA ScreenLighting and
  LumaWeave wrappers. Clear on camera cut, global motion/profile reset,
  view retirement, unregistered view retirement and shutdown. Providers
  without history remain stateless. Renderer automatic callback borrows
  history for one view; updates only after successful full tile encode.
- Scratch pool stays at eight slots; automatic route limits to two
  acquisitions per renderer per GPU submission across its views and
  to free/completed slots. Actual completion remains required for reuse.
  A partial acquisition failure consumes capacity as before.
  Explicit external callbacks preserve their existing budget policy.
  This conservative choice reserves capacity across current Metal
  (three) and Vulkan (two) in-flight frames, at the cost of at most two
  32x32 native tiles per submission. Multi-view fairness is not solved.
- Added diagnostics retainedTiles, deferredPromotions and
  submissionJobLimit, repository CPU and recording scratch fixtures,
  docs and skill.

## Source commits

- `f7c505de76dec99c7e9c933fe06fb1d2d9cd11a7`, `9754b66bcb2c09a56770a472ed7ad7b04fbc8fe9`:
  scheduling state and demand collector.
- `f5b3475c3100b3e0fc610c41d8a9489ffb5e6e3b`, `ca69135a32f92cc138a7beb0079ff9c396d52720`,
  `752d45587a928feecc4e5eec1eb3a95c9a07f59a`: pool budget and renderer integration.
- `33e1c022c398cb3901b28cfc25a54f295cd33bfd`, `589b454b079bc43b261bfe8be98c7935527ba95a`,
  `96414f3efac792bcd9d280340a77672b7a076a53`, `29aafbba8e7d6b5318fc88063f48d77c3562e81b`:
  PRISMA lifecycle and post wrappers.
- `42368a04998b78ce2f6590d9a288fb5314d085d1`, `5991e812cc788e3431338ca4dc4e88137181fbd7`:
  unfinished transaction and explicit callback replacement.
- `802b0254ea2efecd1d08e9a36226b4cc53880c61`, `7141504da8efb2d060626fe51d925e2fc4391cda`:
  repository fixtures (not run).
- `de4a2fab026ac7038a3a953372773708d28babcd`, `bb4e3f6f94f54f8d7d2a46726a9aa97f0cc81cee`:
  documentation and skill.

## Actual verification

Copied exact excerpts of repository code and checked FNV-1a:
- Previous unchanged tile extent/geometry excerpt: 1858 bytes,
  2461186816 (Stage 15C3d).
- Current temporal planner/history excerpt: 7751 bytes, 204816176.
- Current availableStableJobs method: 575 bytes, 617624107.

Executed in isolated Linux container with minimal unused screen-grid
and Gfx fence/slot metadata stubs:
```sh
clang++ -std=c++20 -Wall -Wextra -Werror -O2 /tmp/macro15d/check.cpp -o /tmp/macro15d/check
/tmp/macro15d/check
```
PASS: 35583 independent view frames, 71166 plans (original/shuffled),
189575 selected tiles, 22963 retained selections, 4894 deferred
promotions, 151596 simulated successful encodes, 7117 history reset
events. Independent map/sorted-tuple oracle checks priority, retention,
rate, clipping, budget, missing/failed work, frame gaps and separate
view state. 100000 randomized scratch availability cases matched
independent counting; 10000 simulated submissions with three in
flight maintained two acquisitions without exhausting eight slots.
This tests scheduler/availability logic only, not GPU completion,
rendered colour, actual visual flicker or native device performance.

Repository CPU/recording fixtures authored but NOT RUN.
Full engine build, CTest, catalog check/generate, feature audit,
actual native Metal/Vulkan graphics/compute, ICB parity, camera-motion
captures, GPU timings and final merge gate NOT RUN.

## Remaining

15D is not complete. Next: improve actual tile throughput and spatial
transition/temporal behaviour under extreme zoom, verify visible output
on native hardware; integrate with the existing temporal resolve only
with proven per-pixel reprojection and disocclusion protection.
The scheduling policy does not provide colour history or seam removal.
Automatic cap trades coverage for stability; multi-view fairness and
timing-based adaptation remain pending. TerraWeave is not in this
agent's scope. Material/Studio integration, optimization and final
QA remain subsequent stages.

Focused commands in configured BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_screen_tests aiverse_macro_gpu_screen_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(screen|gpu_screen)$' --output-on-failure
python3 tools/skills/catalog.py check
```
