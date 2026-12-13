# PCSS blocker search bounded to six texels (19d94683bd): verification

Before: 47a315b2b3. After: 19d94683bd ("bound the PCSS blocker search to six texels with 16 taps", engine/render/Shaders.h).
Metal, Release, Apple M3 Ultra. Runs were interleaved before/after per camera:
`AIVERSE_PRISMA_TEMPORAL=1 AIVERSE_PRISMA_JITTER=1 AIVERSE_PRISMA_AUTO_EXPOSURE=1 AIVERSE_BENCH_QUICK=1 aiverse_renderbench --scene <scene> --profile hdr --camera N --warmup 25 --samples 4 --freeze-time 0`.

- `sheet-c3-crops.png`: blade crop (400x300 at 520,260, 2x nearest), soil-daylight and v-r06, before/after.
- `sheet-c3-full.png`, `sheet-c012-full.png`: full frames.
- `frames/`, `reports/` (font path scrubbed), `gpu-ms.txt` (median/min/max of the 4 samples).

## Result
- The dark stepped polygon over the lit blades is gone in camera 3 of both scenes. The same spot now shows a soft, blade-shaped shadow band.
- The same stepped dark polygons at the left edge of cameras 0 and 1 are also replaced by blade-shaped shadows.
- Soil contact shadows under the blades are kept. At full-frame scale there are no new light leaks or noise.
- Residual: v-r06 c3 shows a short stair-stepped edge on one blade shadow, right of the crop centre.
- GPU ms: within run-to-run noise (4 samples per camera; two c3 runs of the same binary differ by up to 37 ms median).
