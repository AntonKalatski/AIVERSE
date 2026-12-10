# SPATIUM Stage 31A — explicit scene-owned Metal probes

Task #341. Code commit 75b74ca6e512e4b7e9f8623aae297a1c27a4affa; previous 684bb868.

GeometryScene.h/.cpp: queueStrataSceneMetalProbes after all original draws, one staged source per frame, bounded 16-member roster, 1–256 selection capacity, separate physical Metal batch and per-ordinal probe owners. Independent host selection/raster/cost gates, strict source and view identity still checked by Renderer3D; partial admission leaves ordinary originals. No implicit draw, automatic routing or certificate. Shutdown/transaction adoption retain scene-owned leases and settle them before releasing borrowed metadata/models. HLOD, portable, temporal, inset, surface proxy configurations refused. Host must keep original placement and scene lifetime through render and GPU fence.

Actual checks: inspected exact current source and existing Vulkan scene ownership/retirement. Linux; xcrun absent; git ls-remote failed DNS (exit 128). GitHub tree/commit/ref operations succeeded. Native compile, Metal execution, CTest, catalog checks and performance NOT RUN. Next: ordinary batching reservation barriers and native scene integration fixture; do not enable production before hardware parity. No main merge.
