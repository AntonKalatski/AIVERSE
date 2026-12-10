# Issue #332: Web shader payload trimming, stage 3 — fixed renderer and sprites

## Implementation
Exclude kLitMSLStorage construction and built-in lit, blit, shadow, color, ImGui, sprite/lit/water/caster MSL sources from Emscripten. Keep shared descriptor pointers valid and non-null. Native code and GLSL bytes are unchanged. Audited kLitMSL production consumers: baseline descriptor; NEREID dual reflection is Metal-only; MACRO local tiles require Metal/Vulkan and storage/compute. Other listed shader sources are direct descriptor inputs. ModelShaders.h and general graph/injection paths not changed because they have independent construction/validation contracts.

## Verification
Static source and caller review only; native and Web compilation, browser rendering and WASM size measurements not run. Native shader-source storage and HDR/SSR/Metal parity gates remain necessary. #332 remains open.
