# libopus (voice chat codec)

| Library | Version | License |
|---|---|---|
| libopus | github.com/xiph/opus @ v1.5.2 (ddbe483) | BSD-3-Clause — `COPYING` |

Used by `AIVERSE::voice` (engine/voice, docs/voice-chat.md) for 20 ms mono 48 kHz VOIP frames. Vendored: `include/`,
the float SILK/CELT/Opus sources listed in `sources.txt` (taken from `celt_sources.mk`, `silk_sources.mk`,
`opus_sources.mk`) and their headers. Not vendored: SIMD/RTCD (`celt/x86`, `celt/arm`, `silk/x86`, `silk/arm`),
fixed-point SILK, DNN extensions (`dnn/`, DRED, OSCE), tests, docs and the autotools/CMake/Meson build. Built with
`OPUS_BUILD USE_ALLOCA HAVE_LRINT HAVE_LRINTF` by the root CMakeLists.txt (target `aiverse_opus`).
