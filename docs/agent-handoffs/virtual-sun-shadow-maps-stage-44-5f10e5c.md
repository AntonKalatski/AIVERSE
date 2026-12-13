# Stage 44.5f10e5c — Native probe and planar mirror source isolation

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `eaa7a3501e1831f0c0b9a2478a40237dab8d5bae`.
Implementation: `eb441c929b125f9cfa36723a07db6d7e7254522e`.

- `tests/render/sun_vsm_renderer_casters_gpu.cpp`: independent same-fence borrowed split view requests an actual six-face probe bake and planar mirror. Asserts actual activation plus original-only probe shadow/colour and mirror indexed counts; coarse receiver only in camera, no unexpected passes or checked draw failures. Both culling settings. Restore fixture probe/mirror settings before original water/depth baseline.
- Updated STRATA contract, skill, VSM manifest and roadmap.

Verification: GitHub diff and source API anchors inspected, JSON parsed, expected-ref non-force update. C++ build, CTest, Metal/Vulkan, actual probe/mirror raster acceptance and skill/feature checks NOT RUN. These are execution/count assertions, not probe/mirror pixel parity. Main unchanged and not synchronized.

Next: bounded explicit coarse packet selection in GeometryScene using existing resident owner pool and detach/retirement; no automatic host route. Native verification required before enabling production.
