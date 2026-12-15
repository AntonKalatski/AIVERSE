# PULSE 5.0.0 • exact local replay admission

2026-12-15. Branch codex/pulse-repro-420. Stage 40e9873107f984e2a1805dc18076cde22c186c69.

apps/client/{GameClientMatch.cpp,MatchFiles.h} open the selected local replay
at the exact absolute path. Existing slot-name, extension, size, content, map
and build restrictions remain. The optional AIVERSE_PULSE_REPLAY_SHA256
checks the file bytes before the shared decoder sees them. GPU-TWIN
exemption covers local file admission. No physical input mappings changed.

Compiled tests/pulse/match.cpp in an isolated build-volume directory using
clang++ -std=c++20 -I . -Wl,-dead_strip with engine/sim/{Replay,Simulation}.cpp,
engine/data/{JsonCompose,Json}.cpp, engine/core/Fixed.cpp and
engine/pack/Sha256.cpp. Initial link without Simulation.cpp lacked command
serialization. The corrected link and test passed on Mac arm64. Verified
.rpl and .avreplay reads, same-stem files, mismatched digest, appended bytes,
relative and double-extension names, and a symlink when creation is permitted.
git diff --cached --check passed. Next, integrator to register with
aiverse_engine and aiverse_pack and exercise the full standalone client.
Python launchers will provide the optional pin. No push.
