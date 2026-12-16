# PRISMA mobile sky · 2026-12-16

Branch `feature/aiv616_mobile_sky` records the delivery plan at
`a994afd0bd75019a48cb13acdb4a50b3939b1744` after merging main into #616.
The original [device report](../agent-handoffs/physical-sky-mobile-limit-2026-12-16.md)
describes the Adreno 610 failure. The [PR](https://github.com/chromealex/AIVERSE/pull/616)
reports 398 of 400 frames presented with no GPU faults on the Galaxy A05s.
This addresses lost frames from the sky pass. The HDR scene still ran at
2.3 fps in that device test.

`998104dff6fd12b0b3ea675ff7e182003c174d1c` extends
`tests/render/physical_sky.cpp` to check the actual draw uniforms on six mock
devices. GLES3, Adreno Vulkan and WebGPU with 16 fragment texture slots use
the capped pass. GL33, desktop Vulkan and WebGPU with 17 slots keep the
requested Medium budget and shafts. Authored settings survive each call.
No further renderer, save or public interface changes in this test commit.

On macOS, built the standalone physical_sky test with AppleClang C++20 and
PhysicalSky, Json, Fixed and FixedMath. The run and a clean committed rerun
passed. See `docs/evidence/physical-sky-mobile-limit-616.json` for the
command and log digest. `python3 tools/site/build.py check` passed (293 entries).
These checks exercise CPU-side device probes. No physical GPU execution in
this rerun. CI on the previous tip hit HTTP 403 while installing packages
in the web and native export jobs. New CI pending.

Next, check the fresh CI run, capture the device result for the devlog and
run the combined Mac quick gate before squash. Full Mac gate NOT RUN in this
checkout because the shared volume lacks space for a second Debug tree.
