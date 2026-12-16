# Physical sky, volumetric clouds and god rays

The optional `Prisma` atmosphere pass renders a spherical, exponential Earth
atmosphere with Rayleigh/Mie single scattering, a sun disk, ray-marched 3D
procedural clouds, Beer–Lambert extinction, cloud self-shadowing and
Henyey–Greenstein directional scattering. God rays march the view segment and
sample both cloud transmittance and the renderer's sun shadow map. This is
volumetric in-scattering, independent of the legacy screen-space `sunShafts` blur.

## Enable

Merge [the example](../examples/render/physical-sky.json) into the project's
`game.json` or map. `postfx.physicalSky` in the map overrides individual game
fields; `enabled:false` disables it. Old files remain unchanged. Use HDR (`hdr:on`)
and Medium or High post quality. Off/Low, unsupported RGBA16F, HDR explicitly off,
and target/shader failure retain the ordinary scene. The existing editor
post-processing preview must be enabled for Scene; Game uses its post chain.
There is no dedicated sky authoring panel in this stage.

The main sun direction, color and intensity come from `Renderer3D::lighting`.
Use a low sun angle and broken coverage for visible shafts; turn off the old
`sunShafts` effect and `ScreenLighting::VolumetricLight` when using this atmospheric
haze to avoid additive double scattering. Scene shadows are optional: cloud
shafts still work without them. Outside the sun shadow frustum, geometry
occlusion is unavailable and only cloud occlusion applies.

Native hosts link the existing runtime, include `engine/render/Prisma.h`, call
`Prisma::setPhysicalSky(settings)`, and pass that post processor to
`Renderer3D::render`; call `resolvePrisma` after scene rendering as usual. Any
host can use this API; clients without a PostProcess hook must explicitly wire
one. No FPS/RTS gameplay or ECS save format is changed.

## Parameters

| Field | Meaning / default |
|---|---|
| enabled / clouds / godRays | Overall opt-in (false), clouds (true), shafts/haze (true) |
| metersPerUnit / seaLevel | Metres per world unit (1); sea level in metres (0) |
| rayleigh / mie | Scattering coefficient multipliers (1 / 1) |
| sunRadiance | Solar radiance scale (20), multiplied by the main sun |
| cloudBase / cloudThickness | Layer base and thickness in metres (1500 / 1500) |
| cloudScale | Noise scale in metres (2400) |
| coverage | Procedural density threshold control, 0..1 (0.45); zero is cloud-free |
| extinction | Cloud extinction per metre (0.003) |
| anisotropy | Cloud phase asymmetry, -0.9..0.9 (0.65) |
| windX / windZ | Visual advection in metres per second (12 / 4) |
| haze / rayDistance | Air extinction per metre (0.00001); shaft reach cap (8000 m) |
| planetRadius / atmosphereHeight | Ground radius (6 360 000 m) and air shell thickness (100 000 m, never below 6 scale heights) |
| rayleighHeight / mieHeight | Exponential scale heights of the gas (8000 m) and of the aerosols (1200 m) |
| mieTint | Aerosol single-scattering albedo per channel, `[r, g, b]` 0..1 (`[1, 1, 1]` grey water haze); orange dust such as `[1, 0.75, 0.5]` scatters less blue than it absorbs, which also tints the god-ray haze |
| groundAlbedo | Albedo of the planet's ground where view rays end below the horizon (land beyond the drawn scene), `[r, g, b]` 0..1, lit by the transmitted sun; `[0, 0, 0]` (default) keeps the former dark band |

### Other planets

The defaults are Earth. A host that simulates another world sets the planet
fields from its physics: scale height `H = R T / (M g)` (temperature, mean molar
mass, gravity), `rayleigh` = surface number density times the gas mix's Rayleigh
cross section relative to Earth air (CO2 is about 2.5x N2), `mie` and `mieTint`
from water haze and mineral dust, and the star's colour through
`Renderer3D::lighting.sunColor` (the atmosphere is lit by it). The Rayleigh
spectral shape stays the lambda^-4 of any gas. The AIVERSE GENESIS plugin derives
all of these from its planet parameters.

`render::physicalSkyRadiance(settings, sunDir, dir, altitude)` is the CPU twin of
the clear-sky single scattering (same model and constants as the shader, before
the sun colour and intensity, times `sunRadiance`). Hosts use it to match the
forward renderer's fog, sky and ground ambient colours to the drawn sky, e.g.
`physicalSkyRadiance(s, sun, {0, 0.02, -1})` for the horizon fog colour.

Nonfinite settings are replaced with defaults; finite out-of-range values are
clamped. Wrong JSON types and unknown fields produce configuration issues.
`configure` resets settings and the animation epoch between maps/projects.
`setPhysicalSkyTime(seconds)` freezes animation for reproducible screenshots;
a negative value resumes the presentation clock. Sampling never advances PHYSIS.
The optional PHYSIS bridge below maps committed read-only weather snapshots.
Hosts explicitly attach it; no weather simulation is automatically installed.

## Rendering and cost

One full-resolution HDR pass runs before bloom, grading, underwater composition
and tone mapping, reading a separate scene color/depth target. Foreground depth
clips clouds and air. Near/far unprojection supports perspective and orthographic
views, with backend-specific texture orientation and clip depth. Cameras may be
below, inside or above the flat cloud layer. Intermediate targets share Prisma's
bounded size-cache lifecycle; sampled depth is never a writable attachment.

Medium uses 12 atmosphere / 48 cloud / 4 cloud-light / 16 air steps; High uses
20 / 96 / 6 / 32. Cloud integration exits early when opaque. The pass is expensive
at large resolutions; these are work bounds, not measured frame-time guarantees.
No temporal history is retained, avoiding ghosting and cross-view weather history.

This first implementation uses single scattering, a flat cloud slab and a
bounded 50 km visible cloud range. It has no multiple-scattering LUT, temporal
upsampling, planetary cloud shell, cloud shadows on surface materials, sky IBL
rebake or reflection-probe integration. Air/cloud compositing is an approximation,
not a fully coupled participating-media solver. Alpha-blended geometry without
usable scene depth cannot provide exact volume ordering. Existing fog/ambient
surface lighting remains host-owned. No weather simulation is implemented here.

## Verification

`./run-tests.sh --filter '^physical_sky$'` reaches the CPU configuration, quality,
resource lifetime, framebuffer-feedback and shader-failure regression test.
The ordinary HDR GPU fixture accepts `AIVERSE_PHYSICAL_SKY_TEST` values `clouds`,
`clear`, `no-rays`, `sunset`, `inside`, `above`, `medium`, `ortho`, `night`, `night-clear`, `night-wide`,
`night-moon`, `night-crescent`, `night-clouds`, `twilight`, with fixed animation time and
`AIVERSE_HDR_CAPTURE` as the output path. Build `aiverse_hdr_scene` with
`AIVERSE_BUILD_HDR_TESTS=ON`; run the same fixture on Metal and `aiverse_hdr_gl`
for GL. Exact executed results and remaining platforms are in
[the handoff](agent-handoffs/physical-sky-clouds-2026-11-20.md).

## Night sky: stars, Milky Way and moon

When the sun sets, the same pass draws a procedural night sky. Nothing is a texture:
stars, the Milky Way, the moon and the glow of the night air are computed per sky pixel.
They are on by default once `physicalSky.enabled` is true; see the
[night preset](../examples/render/physical-sky-night.json).

- **Stars**: three hashed layers with a steep magnitude curve (many faint, few
  bright), colour by temperature (blue-white to red), atmospheric extinction and
  reddening towards the horizon, twinkling that grows near the horizon. Each star is a
  gaussian of at least ~0.75 px, energy-normalised, so it does not flicker under TAA
  and keeps its brightness when resolution or field of view change.
- **Milky Way**: a band along the real galactic plane, a bulge towards the galactic
  centre, fbm star clouds and dark dust lanes; it also densifies faint stars.
- **Moon**: a lit sphere with maria, terminator, phase and faint earthshine; a halo
  scaled by the `mie` coefficient. Moonlight brightens the night air and lights
  clouds (silver linings, self-shadowed like sunlight). Moonlit tones are slightly
  blue (scotopic look).
- **Twilight**: a blue dome and warm belt towards the set sun (multiple scattering
  the single-scattering atmosphere lacks). Stars fade in from sunset to about -12°.
- **Fading**: stars vanish in a bright sky by contrast; airglow and moonlight
  terms are weighted by a night factor computed from sun elevation and sun
  luminance. A host that dims the sun at night instead of setting it (legacy
  day/night palettes) therefore also gets stars. Daytime renders are unchanged
  except for the moon, which stays faintly visible in a day sky as in reality.

Celestial motion has no clock of its own: it follows the main sun. The celestial
pole comes from `latitude` and `north`; the sky frame turns with the sun's hour
angle, so any day/night driver (time of day, scripts, PHYSIS-independent hosts)
moves stars and moon consistently. The moon sits on the great circle through the
sun at the elongation given by `moonPhase` (waxing moon east of the sun, full moon
opposite it with the opposite declination), tilted by `moonTilt`.

| Field | Meaning / default |
|---|---|
| stars / moon | Star field with Milky Way (true); moon disk and moonlight (true) |
| starBrightness / starDensity | Star radiance (1, 0..20); star count (1, 0..4) |
| twinkle / milkyWay / nightGlow | Scintillation (1, 0..4); Milky Way radiance (1, 0..8); airglow (1, 0..10) |
| latitude / north | Observer latitude in degrees (45); azimuth of north from +Z towards +X (0). East is -X when north is +Z |
| starRotation | Extra rotation of the sky around the pole, degrees (0): season / sidereal offset |
| moonPhase | 0 new, 0.25 first quarter, 0.5 full, 0.75 last quarter (0.4) |
| moonSize / moonBrightness / moonTilt | Angular size relative to the real moon (2.5, artistic default); radiance (1); tilt off the sun's great circle, degrees (5) |

`render::evaluatePhysicalSkyCelestial(settings, sunDir)` returns the pole, the
rotating sky frame, the moon direction, its lit fraction and angular radius on the
CPU. Hosts can use it to aim a moonlight key light (`Renderer3D::lighting`) so that
shadows match the visible moon; the sky pass itself never changes scene lighting.

Limits: only on Medium/High with HDR (like the rest of the pass); Low/WebGL2 and
the planet-map starfield (`GamePlanetShaders.h`) still use their own backgrounds.
Orthographic cameras get only airglow (no stars or moon, the view has one sky
direction). No star catalogue, eclipses, lunar libration or planets. Exposure is
host-owned: with auto exposure enabled night skies are brightened accordingly.
Captures of every fixture case are in `docs/evidence/night-sky/`.

## PHYSIS weather binding

Include `engine/world/PhysisSkyBridge.h` at the host boundary. PHYSIS core does
not depend on the renderer, and the renderer does not install PHYSIS. Keep one
`world::PhysisSkyBinding` per independent scene/view. Retain the original authored
settings separately; never feed the last mapped settings back as the baseline.

```cpp
// Once after project configuration:
auto authoredSky = post.physicalSky();
world::PhysisSkyBinding skyWeather;

// Render owner thread, after the committed World read barrier:
auto frame = skyWeather.update(sim.world(), probePositionInFixedMeters,
                               worldGeneration, secondsPerPhysisTick,
                               authoredSky);
world::applyPhysisSkyFrame(post, frame);
// Then render/resolve the ordinary Prisma chain.
```

`worldGeneration` is a host-owned nonzero source token: change it after replacing
or loading a World, including same-tick restores. `secondsPerPhysisTick` is the
host's actual PHYSIS update interval, not frame delta. The probe uses Fixed metres
in PHYSIS coordinates; convert renderer units/origin explicitly. At one probe
this controls the entire visible cloud layer, not a spatial weather texture.

PHYSIS has humidity, rain/snow and wind but no canonical cloud coverage field.
`PhysisSkyPolicy` supplies an artistic transfer function: humidity interpolates
`dryCoverage` (0.15) to `humidCoverage` (0.65); maximum rain/snow/storm boost blends
towards `stormCoverage` (0.9), scales extinction up to 2x and haze up to 3x.
Rain is not converted to water volume. Wind uses the existing 3D sampler,
including zones and storms, projected to X/Z. Coverage, extinction and haze
changes are immediate; no claim of physically calibrated cloud formation.

The binding integrates previous committed wind over elapsed climate ticks and
publishes a metre displacement through `Prisma::setPhysicalSkyAdvection`.
Repeated renders of the same tick do not move clouds; changing wind does not
retroactively multiply all elapsed time. Decreasing ticks, source-token changes,
changed tick duration/cloud scale and gaps above 60 seconds reset cosmetic phase.
A valid sample overrides the manual sky time; otherwise manual animation remains.
The transient displacement is not a persisted replay state: rollback intentionally
resets cloud phase instead of claiming exact historical visual reconstruction.

Missing PHYSIS, out-of-grid atmosphere, zero source token or invalid tick duration
restores the supplied authored settings and clears advection. On explicit detach,
restore those settings and call `post.clearPhysicalSkyAdvection()`; reset the
binding. `Prisma::configure` and shutdown also clear advection. No change enables
sky/clouds/god rays when the author disabled them. There is no automatic editor
or RTS/FPS host attachment in this stage; the real native GPU fixture demonstrates
the complete World -> bridge -> Prisma path with `physis-dry` / `physis-storm`.

Tests: `./run-tests.sh --filter '^(physical_sky|physis_sky|physis_presentation)$'`.

### Mobile GPUs: no god rays, Low budget at most

With HDR active at Medium or High, the sky uses at most the Low sampling budget on
GLES3, Android Vulkan, Vulkan on a recognized mobile GPU, iOS and iPadOS Metal,
and WebGPU with up to 16 fragment texture slots. This means 8 atmosphere,
24 cloud and 3 cloud-light steps. The shaft loop and its transmission texture
are skipped. The limit applies to both the cloud layer and the final pass.
Desktop Metal, desktop Vulkan on a desktop GPU, GL33 and the explicit WebGPU
desktop tier keep the requested quality and shaft setting. The native mobile
target takes precedence over device names, including M-series iPads. This
selection only affects PhysicalSky. The separate screen-space sunShafts effect
keeps its own settings.

The shafts march the sun shadow and the cloud light at every
step of every pixel. On an Adreno 610 (Galaxy A05s, 1200×540) the Medium pass took 1.8 s and the
Low one 0.9 s. A frame that long trips the GPU fault timer (`IOCTL_KGSL_GPU_COMMAND failed:
errno 35`); the driver drops the context, later draws and swaps do nothing and the screen stays
on the last presented frame while the app's own frame timer reports high rates. Without shafts the
Low pass takes under 0.2 s. Atmosphere, clouds, stars and moon are drawn as before; authored
settings are not changed, so desktop backends keep the shafts.

Local sphere/OBB fog with runtime reveal is a separate opt-in pass; see
[local volumetric fog](local-volumetric-fog.md). It works with or without sky.

The legacy `PostFx` alias forwards to `Prisma` and retains these APIs. On main,
atmosphere/fog feed exposure metering, motion/temporal resolve and bloom.
New targets use PRISMA roles 200/201 (DoF retains role 50).


### Cloud transmission for atmospheric shafts

On native-sized views of at least 786,432 pixels, the physical sky can reuse below-cloud sunlight transmission for its volumetric shafts. Parallel sun rays entering the cloud deck at the same point cross the same density field. A 512 by 512 linear HDR texture stores those integrals at world-space spacing of one sixty-fourth of the authored cloud scale. Wind advection moves the lookup coordinates. Changes to the sun, cloud profile, integration budget or covered area refresh the field. Receivers outside the grid, within or above the deck, and clipped sun rays use the direct integral. The primary cloud march, its light samples, terrain shadow lookups and atmospheric output remain at their authored quality.

At 1024×768 and above, a perspective view of the cloud deck from below evaluates its radiance and transmission on a half-width, half-height grid each frame. The grid uses the original view and light marches, weather, elapsed time and quality budget. The native pass still reads scene depth per pixel. Opaque foreground, the solar disk, the immediate horizon and rays with potential local shadow-map intersections retain a direct native calculation for the daytime field. The latter test bounds the interval from the first to the last shaft sample in shadow clip space. At lower sun or night only the cloud slab is reconstructed. The stars and lunar disk always use the native angular pixel footprint. Downward views, cameras inside or above the deck, small targets and resource allocation failure use the original full-resolution integration. The angular grid carries no history between frames.

### Night controls in Studio and MCP

Open **Post FX → Night sky** and select **Game** or **This map**. Physical sky enables the atmospheric pass. Stars and Moon can be switched independently. Adjust latitude and north in degrees, star density, brightness and rotation, twinkle, the Milky Way, airglow, and the Moon's phase, size, brightness and tilt. Phase runs from new at 0 through full at 0.5 and back to new at 1. The existing scene sun drives the celestial frame. Reset removes the individual override and displays the value inherited from the game or renderer defaults.

Read settings and ranges with `postfx_physical_sky_get {"scope":"map"}`. For example, `postfx_physical_sky_set {"scope":"map","settings":{"enabled":true,"moonPhase":0.5}}` changes two fields. `postfx_physical_sky_set {"scope":"map","inherit":["moonPhase"]}` restores the game phase. Map edits use normal map save and undo; game edits save the project manifest. Invalid fields and out-of-range values are rejected together.

### Try the mobile limit in WebGL 2

Build the [standalone view](../demos/physical-sky-mobile/web/) with Emscripten using `sh demos/physical-sky-mobile/web/build.sh "$OUT"` in the repository root. Choose an empty output directory on the build volume. The standalone build enables WebAssembly SIMD128 by default. Use `AIVERSE_WEB_SIMD=OFF` for the fallback build in a second directory. Run the pixel check below on both builds with the same browser and adapter and compare the four scene hashes. Serve that directory over local HTTP with the WebAssembly MIME type. The demo needs WebGL 2 and renderable RGBA16F. It renders a fixed instant through the GLES3 backend, even on a desktop browser. Change the sun and clouds, then compare High with shafts requested against Low with shafts off. The rendered sky should stay identical for a fixed view.

With Chrome installed and Playwright available to Node, run `AIVERSE_SKY_WEB_DIR="$OUT" python3 tests/site_web_demos.py MobileSky`. The test serves the build on loopback and compares RGBA8 readbacks across four scenes, reset and cold and repeat visits. Its touch layout uses the host GPU.
