# Physical sky: other planets (2026-12-14)

Branch `claude/physical-sky-planets`, from `main` f707a82f1.

## What changed

- `engine/render/PhysicalSky.h`: `PhysicalSkySettings` gains `planetRadius`,
  `atmosphereHeight`, `rayleighHeight`, `mieHeight` (metres) and `mieTint`
  (aerosol albedo, `[r, g, b]`) and `groundAlbedo` (land below the horizon
  beyond the drawn scene, default off); parsed from `postfx.physicalSky`, sanitized
  (shell never thinner than 6 scale heights). Defaults are the former hard-coded
  Earth constants, so existing scenes render the same.
- `render::physicalSkyRadiance(settings, sunDir, dir, altitude)`: CPU twin of the
  clear-sky single scattering for hosts that match fog/ambient to the sky.
- `engine/render/PhysicalSkyShaders.h`, `PhysicalSky.cpp`: radii and scale heights
  come from a new `globe` uniform, aerosol albedo from `aero` (appended to the
  uniform block, 432 bytes); Mie in-scattering and god-ray haze use the albedo.
- `docs/physical-sky.md`: new parameters, "Other planets", the CPU twin.

## Evidence

- `tests/render/physical_sky.cpp` extended (parsing, sanitizing, uniforms, CPU
  twin: Earth zenith blue, thick/thin air, dust butterscotch, tall column). Built
  standalone on Linux against the branch (`physical_sky.cpp` + `PhysicalSky.cpp` +
  Json + Fixed) and passed; the dumped GLSL vertex/fragment shaders validate with
  `glslangValidator`.
- GPU frames: the AIVERSE GENESIS live scene renders the pass on GLES (llvmpipe)
  with these fields; captures are in that project's PR.
- Not run: Metal (MSL compiled only on a Mac), the merged-tree Mac quick gate.

## Next

Mac quick gate, then squash into `main`. Consumers (GENESIS) switch from their
fallback mapping once their engine pin includes this.
