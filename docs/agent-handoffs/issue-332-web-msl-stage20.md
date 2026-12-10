# Issue #332 — stage 20: anchored GLSL model vertex storage

Base: 466bbd7bf0fe588d9d35eb63d0cc07d2167d19e2. Introduce AIVERSE_WEB_ANCHORED_SHADER_SOURCE for explicitly audited single-line comment anchors. Exact matching preserves the full comment and original line ending; ordinary comments follow the existing conservative compactor. Native and AIVERSE_WEB_KEEP_SHADER_COMMENTS still expand to the original literal.

Adopt only for kModelVS and kModelShadowVS. Their SG_VERTEX marker is used by Renderer3DModels.cpp; code-only anchors used by SubsurfaceShaders, MacroTileModelShaders, MacroParticleMixShaders and SurfaceGBuffer remain byte-identical. Model fragment and MACRO source chains are not compacted: SG_COLOR/SG_SURFACE, mixed code/comment matches and the MACRO relief extraction anchors require separate coverage.

Regression: shader_source_storage.cpp tests exact preservation, CRLF, quoted marker, prefix collision and ordinary comment removal. Static edit validation confirmed that both raw literal definitions are unchanged except for wrapping. Compiler, CTest, WebGL/native GPU acceptance and actual WASM size measurements remain unrun. Before merge, verify native and Web builds, authored vertex graphs in color/shadow passes, and MACRO tile/particle variants. Issue #332 stays open.
