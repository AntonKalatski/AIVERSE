# LivePatch Stage 40 — whole-object edits (type look, one object's look, type and owner)

Branch: `claude/markup-object-appearance`. SHA: the squash commit on main that ships this handoff.

## Changed
- `engine/livepatch/LookPatch.h`: `LookPatchAdapter` (look:<type>, staged readiness poll) and `EntityLookAdapter` (entity-look:I:G).
- `engine/livepatch/LivePatchSession.h`: `EitherAdapter` (two owners of one Kind by target).
- `engine/view/game/GameView.h`, `GameLook.cpp`: `stageAppearanceTypes` (stage-only reload), `materialLibraryNames`, entity look table; `GameAnimate.cpp`: pinned model choice and `applyEntityLooks`.
- `apps/client/GameClientLivePatch.cpp`: Material kind = look / entity-look / scalar PBR; task text lists look targets and library materials. `GameClient.cpp`, `GameClientMatch.cpp`, `Lobby.cpp`: apply entity looks after scene extraction.
- `engine/game/LiveEdits.cpp`: Object fields `Unit.type`, `Owner.player`.
- `apps/client/MarkupDebugHost.h`: Look grammar line in the task text.
- docs: livepatch.md Stage 40, markup.md owner rule (no rebuild), feature manifest.

## Evidence (real runs, Linux container)
- `ctest -R livepatch_(look|object|ui|logic)`: 4/4 passed.
- Release (`-DNDEBUG`, no bridge) syntax check of GameClient.cpp, GameClientLivePatch.cpp, Lobby.cpp, LiveEdits.cpp: ok.
- MARKUP E2E through the real bridge and MCP agent on Vulkan/Xvfb: look:tower, entity-look:0:0 scale, Object Owner.player: accepted and resumed.
- Not run: Mac quick gate, phones, Windows.

## Next
Per-object material, .gltf uploads, arbitrary component add/remove, custom shader code, PRISMA stack topology.
