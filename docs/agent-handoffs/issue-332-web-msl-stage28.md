# Issue #332 — stage 28: SpectraFX native compute storage

Base 4ec1b9ad7af745798c1225a87f86635328e31bdf. Stage 27 model source and terrain source workflows passed (47787263173 and 47787263178). Actual Emscripten benchmark remains in progress.

Exclude native-only SpectraFX compute GLSL (evolution, main particle simulation, compact allocation, particle deposition, gas drag, volume sorting), remaining Metal-only alpha-sort and live-slot compaction, and GPU-only dense/functional/hybrid/batched volume shader bodies and dynamically assembled sources on Emscripten. Native text unchanged. All excluded source APIs return non-null empty strings; volume factory returns an empty string on Web. Existing RHI capability gates and CPU twin remain unchanged. Preserve portable particle raster GLSL including procedural billboards, crystal particles and volumetric particle vertex/fragment. The functional sampler is used only by the compute volume factory.

Source storage test checks native presence and Web absence of compute sources and all volume variants, and preservation of portable raster GLSL. Raw literal body text newly excluded: 85616 bytes (not a measured linked binary saving). Native GPU and actual Emscripten validation for this commit pending. No change to native volume integration or CPU simulation. Keep PR draft until full CI and actual WASM comparison pass.
