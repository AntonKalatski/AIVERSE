# LivePatch Stage 44 — PRISMA stack on pause (handoff)

Branch `claude/project-thread-c97vtr`. Item 2 of the MARKUP 4.1.0 order (docs/markup.md "4.1.0 scope").

## What changed
- `engine/render/PrismaLiveTuning.h`: `PrismaStackOp`, `PrismaStackOverride`, `prismaStackAddable`, `prismaCatalogIndex`, `applyPrismaStack`, `PrismaStackLiveTarget`; tuning `publishStack`/`restoreStack`/`stackTarget`/`completeInactive`, stack pending in `ready()`.
- `engine/render/Prisma.{h,cpp}`: `publishLiveStack`/`restoreLiveStack`; `clearCameraVolumes()` closes the receipt when the post chain did not run.
- `engine/livepatch/PrismaPatch.h`: `prisma-stack:` address, `parsePrismaStackCandidate`, adapter callback.
- `apps/client/GameClient{.h,LivePatch.cpp}`: transaction, MARKUP context lines (stack + addable ids).
- `apps/client/MarkupDebugHost.h`: task text for the new target.
- Docs: docs/livepatch.md Stage 44, docs/markup.md.

## Evidence (real runs)
- `ctest -R "prisma_volume|livepatch_(look|object|material)"`: 4/4 passed.
- `GameClientLivePatch.cpp` syntax check with `-DNDEBUG`: no errors.
- E2E Linux/Vulkan (Xvfb, bridge, `tools/agent_bridge/e2e_agent.py`): add three effects to an empty profile, accepted; disable colorGrade + remove vignette on an authored profile, accepted. Frames in project files `markup-livepatch/13-prisma-add-effects.png`, `14-prisma-disable-remove.png`.
- Not run: Mac/Metal, GLES, web, phones.

## Next
Item 3: Lua to C++ carry-over step with the per-tick parity gate.
