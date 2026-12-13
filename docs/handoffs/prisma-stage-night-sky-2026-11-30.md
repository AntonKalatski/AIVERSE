# PRISMA stage: night sky in PhysicalSky (2026-11-30)

Branch `agent-night-sky`, from `origin/main` 9e27fbef3f02dad945a32ab6b9ca1a54c7de7b89.
Code commit: **8704ebd33c6641eded429558424b0b04da8e4fee**. Feature manifest: `docs/features/night-sky.json` (partial, not ready).

## What changed
- `engine/render/PhysicalSky.h`: night fields in `PhysicalSkySettings` (`stars`, `moon`, `starBrightness`,
  `starDensity`, `twinkle`, `milkyWay`, `nightGlow`, `latitude`, `north`, `starRotation`, `moonPhase`,
  `moonSize`, `moonBrightness`, `moonTilt`) with sanitize/parse; `PhysicalSkyCelestial`,
  `physicalSkyRotate`, `evaluatePhysicalSkyCelestial(settings, sunDir)`.
- `engine/render/PhysicalSky.cpp`: 7 appended vec4 uniforms (384 bytes; earlier offsets unchanged),
  night weight from sun elevation × luminance, wrapped twinkle clock.
- `engine/render/PhysicalSkyShaders.h`: `skyStarLayer`, `skyMilkyWay`, `skyMoonDisk`, `skyLunar`,
  `skyNight`; twilight dome/belt; moonlit cloud lighting with the existing light-march budget.
- Tests: `tests/render/physical_sky.cpp` (parse, clamping, pole, phases, sky rotation invariance,
  east = -X for north = +Z, waxing moon east of the sun); `tests/render/HdrScene.h` cases
  `night-clear`, `night-wide`, `night-moon`, `night-crescent`, `night-clouds`, `twilight` and the
  `AIVERSE_PHYSICAL_SKY_OVERLAY` JSON knob for look development.
- Docs: `docs/physical-sky.md` (night section), `docs/agents/lighting.md`, skill
  `skills/visuals/aiverse-physical-sky/SKILL.md`, example `examples/render/physical-sky-night.json`,
  roadmap entry `prisma/night-sky` (in-progress), feature policy entry.

## Conventions
North = +Z by default, Y up, so east = -X and west = +X. Stars and moon have no clock of their own:
the sky frame turns with the sun's hour angle around the pole. Waxing moon is east of the sun;
full moon is opposite it with the opposite declination.

## Real runs (Linux x86_64 container, gcc, Release, `-DAIVERSE_BUILD_HDR_TESTS=ON`, origin/main 9e27fbef3 + this patch)
- `ninja aiverse_physical_sky_tests aiverse_physis_sky_tests aiverse_physis_presentation_test aiverse_hdr_policy aiverse_hdr_scene`: built, 0 warnings in changed files
  (the pre-existing `unused variable 'retired'` warning in HdrScene.h is not from this change).
- `ctest -R '^(physical_sky|physis_sky|physis_presentation|hdr_policy)$'`: 4/4 passed.
- `aiverse_physical_sky_tests /tmp/sky` dumped shaders; `glslangValidator` accepts the fragment as GLSL 330 and as ESSL 300.
- GPU fixture on Xvfb, Mesa llvmpipe, GLES 3.2: `AIVERSE_PHYSICAL_SKY_TEST=<case> AIVERSE_HDR_CAPTURE=<file> aiverse_hdr_scene`,
  exit 0 for night, night-clear, night-wide, night-moon, night-crescent, night-clouds, twilight, clouds, sunset.
  Captures: `docs/evidence/night-sky/*.jpg` (milkyway uses overlay `{"starRotation":90}`, milkyway-zenith `{"starRotation":150,"latitude":20}`).
- Day regression: `clouds` with defaults vs `{"stars":false,"moon":false,"nightGlow":0}`: max pixel difference 2/255, mean 6e-5.

## Not run / limits
- Metal: the MSL is generated from the same body and was **not compiled**. Vulkan, Android, WebGL: not run.
- No `tools/agents/evidence.py` report, no Mac quick gate (`./run-tests.sh --quick` on BUILD_VOLUME) yet.
- No GPU timing. No MCP operation, Studio panel or inspector for the physical sky (pre-existing gap).
- Low/WebGL2 tiers and the planet starfield (`engine/view/game/GamePlanetShaders.h`) still use their own backgrounds.

## Next step
1. On the Mac: build `aiverse_hdr_scene` and `aiverse_hdr_gl` on BUILD_VOLUME, run the night cases on Metal and GL,
   compare with `docs/evidence/night-sky/`, then the quick gate and `evidence.py` for the manifest.
2. Typed MCP `postfx_physical_sky_get/set` + Studio sky section (time of day, moon phase, latitude).
3. Share the star/moon helpers with the Low/WebGL2 background and the planet starfield.
