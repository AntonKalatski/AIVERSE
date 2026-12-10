# Issue #332 — stage 25: shared MACRO and SpectraFX Metal payload exclusion

Base e935dfc4adae35e450ad67a49d8205ac00dcc7f1. Stage 24 dedicated CI 47785893795 passed 270 variants per run, including native full-source byte parity against stage 23 and native/Web opt-out GLSL parity. Model source CI also passed.

Exclude the native-only MSL literals for MACRO Appearance, Analytic, HeightRelief, Composite and Crystal, and SpectraFX CrystalParticleMetal on Emscripten. Native literal bytes unchanged. Web exposes non-null empty pointer/string interfaces and skips large dynamic string initialization. GLSL source and authored MSL-derived GLSL translation remain untouched. Direct Web requests for Metal model injection fail before mutation; direct Metal terrain/particle kernel requests return empty strings. The terrain factories were isolated in stage 24.

New source contract checks verify native presence, Web absence even with comment opt-out, crystal GLSL presence and fail-closed injection with unchanged input strings. Existing 270-variant terrain workflow remains active. Literal bytes excluded by preprocessor: 66300 (counts literal bodies once, does not measure linked WASM savings). No compiler/CI or GPU result for this commit yet.

Next: validate both dedicated workflows, audit remaining native-only clipmap headers and real Emscripten payload; measure raw/gzip/brotli. PR remains draft until validated.
