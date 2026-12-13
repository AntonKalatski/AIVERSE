# VSM Stage 27 — streamed combined/split native page-table readback

Source 1c845f9a; fixture e9dfc27c; feature manifest dc24fc34. Branch feature/virtual-sun-shadow-maps.

The native Renderer3D terrain fixture widens the camera to frame both authored cells, settles the atlas, reads all RGBA8 table layers for each active domain, unloads one cell and renders with zero new jobs, then reloads and settles. It compares exact frame windows and projection revision, maps wrapped entries back to absolute pages, checks every excluded page is invalid, requires previously valid affected pages, byte-identical unaffected entries and recovered affected pages in each domain. Both combined and split are exercised; split is device-capability gated. Readback result lifetime is shared with callbacks. Added a const roster accessor for diagnostics. No shader or raster policy change, no actual pixel A/B readback added in this stage. Feature manifest updated for stages 20–27.

NOT RUN: compile, CTest, Metal/Vulkan, catalog generation/check. No local checkout/build. The new camera framing and nonvacuous recovery assertions require native verification. Next: page-local STRATA full-resolution leaf selection and checked fallback; deformable/vegetation parity and production composite host integration. Main unchanged.
