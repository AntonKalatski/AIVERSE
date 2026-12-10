# Issue #332 — stage 24: Geometry Clipmap backend source isolation

Base cf2cf013cebf956f38d09968c67e7cf4828d2a2a. Stage 23 dedicated CI run 47785126483 passed. Geometry Clipmap PBR/VT/far/appearance/replay/grain/relief/residual/detail/receiver/local-light factories previously generated and specialized both shader languages. Gate the Metal assembly and exact-anchor rewrites out of Emscripten; Web returns a complete GLSL pair with an empty metal string, while native factories preserve the existing dual-source interface. No shared native-only shader literals removed yet. Standalone depth and transition shaders remain unchanged.

Tests: add host-only factory matrix for regular/seam, direct/VT/feedback, far, appearance, receiver, local-light, replay, grain, relief, residual and detail routes. The dedicated workflow checks native and simulated Web (normal and comment opt-out), opt-out GLSL byte parity, and native full-source byte parity against stage 23. Static edit validation confirmed original native factory operations are unchanged except for declaration grouping. No compiler/CI or GPU result for this commit yet.

Next: validate matrix, then exclude shared native-only MACRO kernels, audit SpectraFX crystal particle Metal initialization and direct MSL-helper callers, and measure real WASM. PR stays draft.
