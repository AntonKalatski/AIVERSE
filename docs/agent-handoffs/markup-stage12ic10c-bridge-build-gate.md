# MARKUP Stage 12I-C10C — conditional Bridge build gate

Base 55fbb8e9cde998a8becf9a80821f3183b03d08b3; branch feature/markup-completion; draft PR #342.

Regular Debug client build does not compile AIVERSE_BRIDGE_ORIGIN branches. Add opt-in --with-bridge-build, using a distinct build cache, current clean Git SHA, a synthetic project hash and reserved .invalid hostname. This is compile/link only; no launch/pairing/network. Extend --with-mcp to run existing Agent Bridge Python unit tests after the stdio audit. Source-reviewed against existing CMake Debug definitions; shell validation/build/tests NOT RUN in this session. Native code changed in C10B, so rerun focused Debug/Release gates, both MCP checks and conditional build. Existing user-reported green results remain historical. Main unchanged.

Remaining: real interactive tests per docs/markup-interactive-acceptance.md, device/platform coverage, workload measurements, formal evidence and strict/merged-tree readiness. Do not waive these gates.
