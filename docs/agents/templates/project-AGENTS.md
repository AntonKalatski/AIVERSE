# AGENTS.md — <project name> (uses the AIVERSE engine)

<!-- Merge this into the project's existing AGENTS.md / CLAUDE.md; keep the project's own rules above it. -->

## Engine

- Location: `<engine path relative to this project, e.g. third_party/aiverse>` (or the `AIVERSE_ROOT` variable).
- Pinned revision: `<release tag or commit>`. Do not move it without being asked.
- Before the first edit of a session, run
  `python3 <engine path>/tools/agents/consumer_check.py --engine <engine path> --rev <pinned revision> --target <target>`
  and fix what it reports.

## Before writing code

1. Read `<engine path>/docs/agents/using-aiverse.md` completely. It says which engine rules apply to this project.
2. For each feature in the request, run `python3 <engine path>/tools/skills/catalog.py intent "<feature in the
   user's words>"` (or `search`). Use the engine feature it names before writing a shader, pass or system. Read only
   the skills and docs it links.
3. Say which features the target does not support and which substitute you chose, before choosing it.

## Rules

- Rendering goes through the engine's Renderer3D and PRISMA. No second renderer, no duplicate AO / shadow /
  reflection pass.
- All controls go through InputFlow. Platform events only capture and forward input.
- Simulation state is ECS. Scene objects are entities.
- An engine change is engine work: follow `<engine path>/AGENTS.md` for it, or file a capability request.
- No absolute machine paths in project files, commits or logs.

## Build and verify

- `<engine path>/build/.../aiversebuild --check-toolchain <target>` before the first build.
- Verify on a captured frame; check active effects and their inactive reasons instead of assuming them.
