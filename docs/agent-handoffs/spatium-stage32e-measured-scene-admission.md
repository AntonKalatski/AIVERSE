# SPATIUM Stage 32E — exact measured scene admission

Task #341. Code commit c9e1e12f96c0937f2388049ffe11e9e616ae93f5; previous 3b6fa3e0.

StrataMetalFrameCost.h now binds evidence to Device, scene/fixture scope, source, Renderer3D, source revisions, capacity, threshold, clip convention, exact projection bits and ordered probe tokens/transforms. Host workload epoch remains responsible for non-probed draws, lighting, build, policy and recycled object lifetimes. No serialization or trusted attestation. GeometryScene.h/.cpp expose describeStrataSceneMetalCost and queueStrataSceneMetalProbesMeasured; independent selection/raster acceptance and a current profitable policy key required before calling the existing guarded budgeted queue. Renderer3D.h exposes bounded roster count. Native raster cost fixture populates full key, so fixture evidence is not transferable into a scene. Manifest and ledger updated.

Actual evidence: standalone GCC and Clang -std=c++20 -O2 -Wall -Wextra -Werror -pedantic and Clang ASan/UBSan compiled and ran PASS (3/3). Exact tested Git blobs header 668459208d2fc723e941eceabba3e28f675422b5, test cb4c013258ace6e04f6014360137ad23d12e171a matched committed content. Linux, no xcrun; git ls-remote exit128 DNS failure observed this turn. Full CMake, CTest, native renderer/Metal and catalog checks NOT RUN.

Limits: explicit measured adapter only, no automatic live timing producer or automatic production enablement. Source pose/selection identity bound; other workload changes require host epoch. No performance gain asserted. Next native Mac single/multi/batched/mixed/cost tests, scene-owned lifecycle and measured admission integration, then broader consumers. No main merge.
