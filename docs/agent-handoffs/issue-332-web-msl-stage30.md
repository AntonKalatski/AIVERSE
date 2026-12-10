# Issue #332 — stage 30: native AO assist storage and linked payload audit

Base 983b25d93b59ae518f221833b176889a48dcf7b9. Stage 29 dedicated model and terrain source workflows passed (47788662302 and 47788662341). Main remained 466bbd7b and PR 346 was mergeable but draft. Emscripten comparison jobs were still compiling; no linked size or startup memory result was available.

Exclude the remaining narrowly scoped hardware AO assistance shader text: opaque staging pack, global validity reduction, opaque hardware query, software/native comparison, prefix generation, prefix decision reduction and diagnostics. Empty Web source stubs and fail-closed creation functions avoid materializing unused source strings. Preserve native bodies and ABI; leave portable software AO/SDF and screen/raster shading unchanged. Newly excluded raw literal bodies: 11513 bytes (not a measured linked binary saving).

Extend source contract test for native presence and Web absence of native AO literals and factories. Add linked WASM code/data section payload sizes and conservative exact repeated shader-like printable NUL-terminated text detection to the existing comparison script; include synthetic parser tests. This is a heuristic, not exhaustive duplicate inventory or runtime heap measurement. Native/host compile, CI and actual WebGL GPU checks for this commit pending.

Before integration: require updated source workflows, actual Emscripten build and Chromium smoke, native checks and final candidate report. Do not equate aggregate source text bytes with linked size savings. No main merge performed.
