# PhysicalSky mobile limit (2026-12-16)

## Problem

GENESIS `genesis_wild` at the medium/high tiers on a Galaxy A05s (Adreno 610, GLES3, Android 15)
showed a frozen screen while its frame timer reported 115+ fps. SurfaceFlinger presented 5 of 900
frames.

## Root cause

With PRISMA HDR and the physical sky on, the "physical sky and volumetric clouds" pass took about
1.8 s at Medium (0.9 s at Low; up to 4.5 s with more post effects). The god-ray loop in
`PhysicalSkyShaders.h` samples the sun shadow, the cloud light march and the density noise at every
step of every pixel. A single frame that long trips the Adreno fault timer: logcat shows
`Adreno-GSL: IOCTL_KGSL_GPU_COMMAND failed: errno 35` and a GPU snapshot. After it the context is
dead, every draw and `eglSwapBuffers` returns without effect, and `glGetGraphicsResetStatus` stays 0
because the context is not robust.

Bisect on the device: god rays off brings the pass to 0.2 s at Medium and under 0.2 s at Low, with
no GPU faults. Clouds off, the Low budget alone or the half-res cloud layer did not stop the faults.

## Change

`physicalSkyMobileLimit` (`engine/render/PhysicalSky.h`) and its use in `PhysicalSky::draw`: on
`Renderer3D::mobileGlslBackend` the pass draws without shafts and with at most the Low budget.
Authored settings are untouched; desktop backends keep shafts and the asked quality.
`Renderer3D::mobileGlslBackend` moved inline into `Renderer3D.h` (same body) so `PhysicalSky.cpp` and
the standalone `aiverse_physical_sky_tests` use it without linking `Renderer3D.cpp`.

## Tests

CTest `physical_sky`: the limit itself, and a GLES3 device draws with options.x = 0 and the Low
budget while a GL33 device keeps both. The existing draw checks in that test now use a GL33 device.

## Open

- The HDR lit scene pass is about 1 s per frame on Adreno 610 (RGBA16F), so PRISMA HDR is still
  around 1 fps there; that is a separate cost.
- GLES contexts are not created robust, so a GPU reset is not detected or reported.
