# Engine tiers: voice, fluid, GpuFixedPoint (2026-12-13)

- Branch: claude/layers-voice-gpureal-1797140383, stage commit 60332eb09423889624522f4b23450c8bb45449bc
- Cause: main CI "Layer dependencies" failed on f01af85e and 6172989e: engine/voice and engine/fluid
  had no tier; engine/compute/GpuReal.h (device) included engine/spatial/GpuFixedPoint.h (simulation-core).
- Change: voice -> host, fluid -> presentation in tools/layers/engine_tiers.json; GpuFixedPoint.h moved
  to engine/compute (namespace unchanged), engine/spatial/GpuFixedPoint.h forwards.
- Evidence: check_layers.py "layers: OK", 72 inversions (debt 72). g++ -std=c++20 -Wall -Wextra -Werror
  -fsyntax-only of a TU including GpuReal.h, the forwarding header and GpuCubeSphere.h: OK.
- Not run: full builds and CTest (main CI runs them). Mac quick gate not run.
- Next: owners of VOICE/LIQUA may move the tiers if they prefer; callers can switch to the compute path.
