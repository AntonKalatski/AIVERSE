# Issue #332: Web shader payload trimming, stage 4 — PRISMA common builder

## Implementation
Prisma::buildProgram keeps the GLSL output and skips Metal wrapper, resource declarations and local uniform construction on Emscripten. Composite graph injection no longer searches the empty MSL output for SG_CODE. Native builders and common shader bodies remain unchanged. The shared GLSL/MSL bodies in PrismaShaders.h are intentionally retained. Specialized MACRO helper construction and model shader source storage remain separate audit work; the model path has multiple coupled GLSL/MSL injection contracts and must not be blindly emptied.

## Verification
Static inspection only; no build, Web rendering, native Metal acceptance or size comparison run. Check normal and graph composites, bloom, exposure, temporal resolve and native source parity. Issue remains open.
