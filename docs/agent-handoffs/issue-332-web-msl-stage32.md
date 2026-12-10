# Issue #332 — stage 32: isolate MSVC compactor signature

Base 07b5f45c754d71389c2ff40b33127eb35a1ed057. Stage 31 Linux model and terrain source contracts passed (47803545648 Linux job 146575477702, terrain run 47803545518). Windows source job 146575478392 reproduced C2182/C2065/C2275 at the standalone WebShaderSource.h visitor despite /Zc:preprocessor and renamed template identifiers. Therefore the preprocessing flag alone is insufficient. New full CI and linked WASM comparison were queued/in progress.

Replace visitor's dependent array-reference/default-brace signature with pointer + explicit extent and explicit anchor parameter. Keep array extent deduction in the public compactSize/compact wrappers, but remove their braced default arguments using explicit no-anchor overloads. The algorithm, literal length (including embedded NUL), anchors and source storage macros remain unchanged. No native runtime behavior change intended. Add small isolated compiler contract exercising no-anchor, single/multiple anchor and embedded NUL cases on GCC, Clang and MSVC before the full shader tests. MSVC root cause remains a hypothesis until the new isolated test passes; no claim of passing Windows or actual latest-head WASM reduction. No merge.

Other branch checks: #330 and #340 exact-head workflows remain queued, no new confirmed test results.
