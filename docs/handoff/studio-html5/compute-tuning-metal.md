# Compute Profiler • macOS verification

Stage 9cd052d96e741e7e3f56152846e7befdb61c56e6. The panel is apps/studio-web/src/panels/generated/ComputeProfilerPanel.tsx. The native MCP contract lives in apps/editor/core/StudioPlayTools.cpp and apps/studio-native/tests/StudioSessionTests.cpp.

1. Run the ORCA fixture in examples/compute/README.md. Keep its AIVERSE_COMPUTE_REPORT_OUT output. The captured report is docs/evidence/compute-profiler/game-orca-metal-report.json.
2. In an isolated Studio web harness render the actual component with a selected project and serve that recorded response to studio.computeProfile status calls. In Chromium at 810 × 830 use the three tab buttons. Live displayed Metal, 96 elements, 30 captured GPU calls. Switches showed nav.orca changing from CPU to GPU at frame 120 by request. Coverage listed 205 rows, 115 GPU twins. See metal-live.png, metal-switches.png and metal-coverage.png in the same evidence directory.
3. Separately run the native StudioSession contract suite. The registered studio_compute_profile operation routed a valid GPU request and refused both a 601-frame capture and an invalid mode before dispatch. The suite, tsc --noEmit and test:dock passed. See docs/evidence/compute-tuning-metal.log.txt.

The panel used the recorded report in Chromium. This checks rendering and inspection independently of native command validation. A capture from the packaged Studio window during a live match remains unverified. Next run the complete Mac integration suite.
