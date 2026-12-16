# 5.0 sound and SDK integration

On codex/ready-50-audio-sdk, efc90b3b134a064446cd2f1b428f1969fd8d18b8
registered both roadmap items and retained their individual evidence.
b0423e41f3e9d1d67f2a71a474a7a136bce7579b takes the phase and harmonic
corrections in engine/audio/gen, tests/audio/sound_gen_core.cpp and
tests/render/compute_gpu_audio_fixture.h, docs/compute-gpu.md and the
GENESIS source links in skills/world/aiverse-genesis-world/SKILL.md
from e3ac5359c8. No API, file format or simulation changes.

The Debug audio_sound_gen_core CTest passed in 14.89 seconds. The
strict skills audit, three audit tests, catalog validation and test
corpus, numeric audit and twin catalog passed. Initial strict checks
identified the unlisted policy edit and a changed documentation path
in the existing Compute report. Both manifest path lists now include
docs/agents/feature-policy.json. Next repeat the Compute tests, retain
historical device results and run the merged Mac gate. No CI dispatched.

On 90d26e3d453c8767c5b80726158ca3e8e8b31cfd the first group build
stopped before CTest because the default Debug cache has optional cloth
and Metal targets disabled. The failure is preserved in
docs/evidence/ready-50-sound-compute-sdk.json and its log. Reconfigure
with both optional groups for the focused checks.

On b626f6af9d42e0a37efd766a405c652381a99473 the refreshed report in docs/evidence/ready-50-sound-compute-sdk-repeat.json covers nine passing Debug tests and the skill and numeric checks. Earlier reports remain linked by scope. Release shader packaging is still pending. Both fixes have bilingual entries in docs/devlog/entries. Next check the exact combined tree on Mac before the single main push.
