# Issue #332: Web shader payload trimming, stage 2 — particles

## Implementation
Exclude default particle, multiply and display-referred Metal shader literals under __EMSCRIPTEN__. Keep non-null empty placeholders. ParticleSystem::Impl::batchFor now skips all MSL-specific vertex edits, texture declarations, fragment construction and display-stage edits at compile time on Web. In particular it never calls erase(npos) on the empty Metal placeholder. GLSL generation and native shader text/assembly remain unchanged. Other shader graph owners and the generic graph compiler are not yet pruned.

## Verification
Static review of ordinary/display graph assembly and known direct descriptor call sites (FxRender, ParticleSystem, SpectraGpuParticles). No native or Web build or browser render run here. Verify plain/multiply and graph particles in both blend spaces on WebGL and compare raw/gzip/brotli wasm, plus native Metal shader parity. Do not claim measured byte savings or close #332 yet.
