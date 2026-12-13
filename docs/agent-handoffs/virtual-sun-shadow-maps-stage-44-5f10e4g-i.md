# Stages 44.5f10e4g–i — Checked game benchmark, diagnostics, native pixel gates

2026-12-07; branch feature/virtual-sun-shadow-maps.
Base: be7bb0ae0390cd1f9ec6d093380fcb936b6ea893.
Plan: 50d7608293f3d8538faada2827e501c6675c1628.
Implementation: ef29b150d18f374a55e17b1ac222be6ec2074e56.
Pixel fixture: c14eb0c71d3401d165549a5dc4d607af9248c175.

## g — Checked GameClient benchmark replay
AIVERSE_VSM_CHECKED_LENS=1 plus AIVERSE_VSM_FIXED_TERRAIN=1 opt in only inside the existing native deferred terrain benchmark. Current primary caster proof and colour admission are mandatory; publish using the actual committed GameView visual epoch. The restricted eligibility check requires ordinary fixed terrain, no static GeometryScene instances, no WorldScene/caverns, no optional surface/ground benchmark owners, unrestricted audience and existing source eligibility. Existing actor benchmark proof may qualify only with complete finalized model packets. The secondary uses a scoped model policy (LOD/MDI/GPU selection disabled), independently enumerates terrain and replays finalized model/mesh packets exactly once. Renderer checked comparison still decides actual admission. Incompatible views retain existing conventional/feedback path. Ordinary production admission guard is unchanged; static and streamed source owners remain outside this benchmark.

## h — Ownership and refusal diagnostics
Checked borrowing requires the exact publication object of the same renderer's primary page owner, not merely a matching device/fence. Cohort comparison returns distinct unavailable, fence, refusal, count, invalid-record, record, exclusion and allocation outcomes. Already ordered records avoid the temporary sort. Exact multiset comparison retained otherwise. CPU fixture asserts reason categories.

## i — Performance instrumentation and native pixel gate
Renderer reports compare_us, record count, exclusion count, and CPU record-vector storage bytes; AIVERSE_LENS_LOG emits per-camera diagnostics. These are comparison-only elapsed CPU time and vector capacity estimates, not total CPU frame cost or GPU VRAM. Native combined/split fixture adds actual RGBA8 readback comparisons for primary versus same-transform checked replay, and extra-caster rejected replay versus matching conventional baseline; per-channel tolerance one quantization step. Shifted-camera routing and zero extra page rendering remain asserted.

## Verification and next
Implementation diff inspected; native/CPU compilation, CTest, Metal/Vulkan, actual GameClient benchmark, pixel parity, GPU timings, VRAM and catalog/manifest checker NOT RUN. No measured performance numbers or screenshots. Main unchanged; not synced from main. The benchmark opt-in is not production enablement, nor is passing the model packet gate alone proof of complete caster enumeration.
Next: run native focused tests (sun_vsm_caster_roster, sun_vsm_renderer_casters_metal/vulkan, lens_sprite_gpu_faults, camera_model_snapshot), then real benchmark with both opt-ins and AIVERSE_LENS_LOG. Establish actual static GeometryScene source replay, omitted/streamed/terrain mutation cases and full owner proof before lifting production guard. Measure GPU frame/page work and allocation budget, inspect real captures. Only after acceptance integrate via the documented main gate.
