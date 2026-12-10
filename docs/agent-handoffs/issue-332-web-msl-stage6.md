# Issue #332: Web shader payload trimming, stage 6 — virtual texture injection

## Implementation
Split the canonical model virtual texture source transformation into independent GLSL and MSL entry points. Keep the existing paired API, now committing both candidate strings only after success. Renderer3DModels selects GLSL-only VT injection on Web when no other paired permutation requires MSL. Atlas/table slot rules, trilinear lookup and native shader text are preserved; the slot check avoids integer overflow on invalid input. No feature or backend intentionally disabled.

## Verification
Added independent-vs-paired exact source comparisons for both filter modes, invalid-slot checks and failed-paired-injection atomicity. Static source review only: C++ compilation, CTest, WebGL/native Metal rendering and WASM size are not run. MACRO paired source injection and model MSL storage remain outstanding; issue #332 stays open.
