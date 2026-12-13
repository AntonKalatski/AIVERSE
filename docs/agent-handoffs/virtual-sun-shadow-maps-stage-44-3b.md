# Stage 44.3b — plain PBR ModelDraw local VSM receiver

2026-12-07. Branch feature/virtual-sun-shadow-maps. Shader implementation 134061cf4b889ddb1a67f31e528c5d2bdf3566f4; shader handoff e0a8b584618dff0e048512e8b301400b4b26adbd; runtime implementation 250819c80300259fc9c3412b698f6198099d17b0.

Renderer3D.h/.cpp: existing requestLocalVsmSurfaceLighting opt-in now covers a qualified single ordinary rigid opaque PBR ModelDraw. The certified complete <=8-light packet is borrowed synchronously only for primary renderModels(1), with a scoped reset; no Hi-Z replay, G-buffer or auxiliary capture borrowing. Mesh pipeline must be available to admit the current view. LocalVsmSurfaceStats adds modelDraws (successful checked indexed encodes, not cache hits). No host activation or new scene format.

Renderer3DModels.cpp: independent localSurfaceReceiver ModelShaderKey and PSO permutation; U6/buffer7, tex25..27; current GPU fence and health check, refresh optional bindings on every eligible draw. Plain PBR only: excludes instancing/indirect, deformed or portable geometry, graph/VT, baked/probe/dynamic GI, environment, reflection probes, SSS/transmission, MACRO, auxiliary and advanced MRT. Existing ordinary pipeline built first; optional PSO failure leaves it intact; healthy checked draw refusal retries conventional pipeline, no retry after device loss. Luma GPU sidecar and directional VSM untouched; combined local/directional colour permutation remains excluded.

tests/render/sun_vsm_receiver_feedback.cpp covers shader injection source contracts and transactional refusal. tests/render/sun_vsm_renderer_casters_gpu.cpp extends existing legacyLocalSurface fixture to require one model and two Mesh draws and zero model draws for ordinary/refused/ninth-light cases. This is route acceptance, not equivalent geometry pixel parity. Feature manifest and plan updated; roadmap remains in-progress.

Evidence: remote source anchor and branch lease checks executed; code and fixture committed. No local checkout, no main sync, C++ compile, native shader compile, CTest, Metal/Vulkan, Mac quick gate and skill catalog generation/check NOT RUN. No visual or timing claims. Main unchanged.

Next: validate native GLSL/MSL and source/fixture compile; implement combined directional/local colour permutation with distinct resource slots and exact budget admission; add equivalent-geometry pixel A/B and wider host, GI and deformation coverage. Do not mark Stage 44.3 complete or request main integration until gates are met.
