# Issue #332: Web shader payload trimming, stage 1

## Implementation
Exclude built-in terrain, planet, sky and atmosphere Metal shader literals under __EMSCRIPTEN__. Keep non-null empty placeholders so common string concatenation and ShaderDesc assignments remain valid. Native shader text and GLSL are unchanged. Scope intentionally limited to audited direct descriptor uses; particle graph currently calls erase(find(fragment marker)) on MSL even on non-Metal, so it cannot use an empty placeholder until backend-specific generation is separated. No global shader comment removal.

## Verification
Static review of definition boundaries and direct call sites. No native or Web build run, no measured size or memory claim. Next: audit all MSL construction/injection call sites, split backend-specific builders, build identical Web project before/after, compare raw/gzip/brotli and verify terrain/planet rendering; native Metal and shader-contract suites. Issue remains open.
