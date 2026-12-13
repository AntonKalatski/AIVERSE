# MACRO crystal identity integration on macOS

PR #274 merged base `5d4240976f0546ab8ee77604c9492119b03c201e` into crystal Stage 20H2 at `972e7a4019f969f9bd1137cefe5b0f79b7f37446`. The tested merge commit is `cdc64817f0f8bedfec5de9173abb97a863e68860`.

- `engine/render/Model.cpp` retains both ray alpha coverage and the source generation used by normal-derived relief in the texture cache.
- `engine/render/Renderer3D.cpp` and `engine/render/Renderer3DModels.cpp` retain the MACRO tile paths, the main branch's AO replay state and pipeline keys, and its visible triangle accounting. Both production renderer objects compiled with AppleClang 17.
- `tools/skills/audit.py` retains the whitespace-aware registration matcher. Strict skill audit for aiverse-macro and aiverse-spectrafx returned zero errors and zero warnings.
- Configured Release on BUILD_VOLUME using Unix Makefiles. Built `aiverse_spectrafx_contract_tests`, `aiverse_spectrafx_metal_rhi_test`, `aiverse_macro_analytic_tests` and `aiverse_macro_appearance_shaders_tests`. The focused CTest run passed all four on Mac, including the Metal device test. See [command and digest](../evidence/macro-pr274-crystal-identity-mac-20261202.json) and [full output](../evidence/macro-pr274-crystal-identity-mac-20261202.log.txt).
- Stage 20I has already progressed in `feature/macro-microgeometry-20261130`. Keep that work in its existing branch.

The full merged-tree Mac quick suite, broader renderer regression and Vulkan acceptance are still pending. Before integration, run those gates and compare indirect compaction image coverage against the crystal identity reference.
