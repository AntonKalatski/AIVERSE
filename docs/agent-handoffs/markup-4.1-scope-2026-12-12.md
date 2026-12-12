# MARKUP 4.1.0 scope recorded (2026-12-12)

User request (thread "Проверить фичу markup"): on pause change absolutely everything (meshes, textures, materials,
shaders, game logic; a whole new game could be written there); after the agent fixes Lua it ports the same edit to
C++; in multiplayer any client's MARKUP pauses everyone with an on-screen notice and only that client can resume.

Recorded in: docs/markup.md "4.1.0 scope"; roadmap items `markup-change-everything`, `markup-lua-to-cpp`,
`markup-multiplayer-pause` (docs/devlog/systems.json, target 4.1.0, planned).

Proposed order: per-object material, PRISMA stack, Lua to C++ step with parity gate, new types/meshes/components
from scratch on pause, multiplayer pause, "new game from an empty project" E2E.

No code changed; no tests run for this note.
