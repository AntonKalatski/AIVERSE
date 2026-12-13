# Stage 44.5f10d1 — independent rigid road and shore surface receipts (partial)

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base 185028cbeb7948fa41ece0b0e73095282b354fd3.

- Generic SunShadowSurfaceSource proof for immutable ordinary rigid opaque ModelDraw, validates actually referenced materials instead of rejecting an unused alpha slot copied from a shared material kit. Exact model/handle/revision/transform/bounds and same-device/fence receipt.
- RoadView and GameShoreView preflight committed or actual staged replacement geometry, full chunk/prop lists without frustum cuts; missing prop/chunk generation poisons eligibility, source revision validated for pending rebuild, exact postcommit state required at draw. Road shift included; temporary private candidate draws explicitly refuse.
- Deliberately excludes road weather/decals/verges/ghost, shore foam, alpha/animated/custom materials and weather-only pending road replacements. No new GPU allocations or geometry copies. Existing normal draws unchanged.
- CPU receipt identity and unused-material regression added, NOT RUN.

Next: connect independent receipts to explicit geometry+terrain benchmark after owner commit; qualify noncasting overlays separately (no arbitrary custom callback bypass), local terrain receiver, ground/actor/FX and finite forest. General gameplay and secondary LENS remain unadmitted. No production host invocation yet.

Evidence: source-only; native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog and merged-tree Mac gate NOT RUN. Main unchanged.
