# Scans · G8 garden capture on Metal

Implementation 1841bc6f07534bed3b272d9f29e1cd46b0999aa8 on claude/project-thread-gn64qd.
The command, SHA, log and digest are in docs/evidence/gaussian-splat-scenes-g8-metal.json.
The garden capture is docs/evidence/gaussian-splat-scenes-g8-metal.png. The report includes its SHA-256.

Mac x86_64 debug with concurrent build traffic. The fixed camera draws only
the synthetic garden scan using SplatRenderer. The frame timer includes
preparation, encoding, submission and a wait for GPU completion. It excludes
I/O, uploading, readback and PNG encoding. Timing is indicative and there is
no performance threshold. In-game timing and GPU time alone remain unmeasured.

```text
splat garden GPU 40000 at 960x540, covered=154075 warmup=10 samples=60 submit+wait median_ms=8.3631 p95_ms=11.1943
```

All four focused CTests, the Metal parity fixture, native StudioSessionTests
--splats, MCP registration and splat_ops, CLI edit and refusal tests, TypeScript,
Vite, layers, twin catalog, skills and site checks passed. Older stage reports
remain in checks.tests.evidence for history. Only the combined Mac rerun is
current in test_reports. Vulkan and GLES results belong to earlier revisions.

Next measure the garden on Android and in the client. Verify the web demo,
Studio window, Inspector and ambient effect in a real project. Shadows cast
by meshes onto scans, automatic proxy instance placement, view-driven page
eviction, the full Mac gate, CI and publication are open.

Changed paths
- demos/splat-scene/README.md
- docs/devlog/live/site.json
- docs/devlog/systems.json
- docs/features/gaussian-splat-scenes.json
- docs/splats.md
- tests/render/splat_gpu_fixture.h
