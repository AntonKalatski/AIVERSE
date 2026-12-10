# Issue #332 — stage 27: native RT and GI source isolation

Base 4e767eba63f4d8568cfe05a1ec6b2805843f89a9. Stage 26 model and terrain source workflows passed (47786763327 and 47786763315); actual Emscripten comparison 47786763437 remains in progress.

Exclude native-only RT reflection GLSL/Vulkan and MSL source factories, RT debug compute and private blit shader sources, and Metal GI Small Scene compute on Emscripten. Native text unchanged, Web source interfaces empty; native GPU-only initialization explicitly rejects Web without allocation. GI preserves existing CPU fallback. Do not remove shared RtGeometryShaders/RtTraversalShaders or RtHitShading: LumaWeaveHybridMaterialQuery also consumes them. STRATA Vulkan culling and several LumaWeave Vulkan/Metal kernels were already excluded in prior stages; do not duplicate that work. No changes to raster SSR/PRISMA or portable shader paths.

Extend source storage test with both native and Web ray-query and GI checks. Static edit review confirmed unmodified native literal bodies and native initialization code. Raw literal bodies newly excluded: 74259 bytes (not linked WASM measurement, excludes ordinary C++ string fragments). New compiler/CI and GPU acceptance not yet available. The stage 26 Emscripten benchmark measures its own candidate, not this new commit. Before final merge run updated comparison and full CI. PR stays draft.
