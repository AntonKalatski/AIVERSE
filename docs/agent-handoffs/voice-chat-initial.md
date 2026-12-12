# voice-chat — V0 handoff (plan)

Owner: network (with audio). Branch: `claude/project-thread-lou7fx`.
Plan: [docs/voice-chat.md](../voice-chat.md) — architecture, reuse map, GPU twin table, stages V0–V7.
Roadmap: `network/voice-chat` in-progress, target 4.2.0. Policy entry `voice-chat` in docs/agents/feature-policy.json.
Changed paths: docs/voice-chat.md, docs/features/voice-chat.json, docs/devlog/systems.json, docs/devlog/live/site.json.
Tests: `python3 tools/agents/check_feature.py docs/features/voice-chat.json` (0 errors); `python3 tools/site/build.py check` (0 errors). No code yet.
Risks: libopus vendoring size (~2 MB source, DNN off); software AEC out of scope for 4.2.0; mobile/web permission flows need device checks via coordinator.
Next: V1 — vendor third_party/opus, engine/voice core (DSP, codec, packets, jitter buffer) with WAV-fixture CTests.
