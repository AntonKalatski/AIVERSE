# Project migration and E4.2 integration on 2026-12-16

Local branch `codex/verify-5-migrate-e42` merged
`1bd874ccf6fba6be38d0b3322132cb2d87fb186d` into
`6627814451b14a6fb3a9bb79fa22bb3b9f4a835b`.
The merge is `583dac5621360ce193095cdec31876057e26c9e6`.
Evidence commit `75410c0db6c294b60d3133a3b13fcef93099cef4` updates
`docs/features/project-migrate-5.json` and adds
`docs/evidence/combined-5-migrate-e42-1216.json` with its paired log.
The earlier Mac, Linux and Studio reports remain in the test evidence list.

## Changes

- `tools/migrate/ProjectMigrate.cpp` uses the common sorted scan, read checks and
  review plan for both branches. The main E4.2 lists of eight retired native
  identifiers and eight Lua hooks report project-relative filenames for manual
  ports. Source files never enter the edit list. The InputFlow, CMake, map,
  actor and project edits still share one preview. Errors block every edit.
- `tests/project_migrate_test.cpp` combines both fixture sets and checks that
  hooks survive unchanged after applying an upgrade. Their notice disappears
  after manual porting. Command and scene hooks remain supported.
- `docs/api-versioning.md` and `docs/breaking-changes-5.0.md` describe the
  automatic and manual steps. `skills/world/aiverse-genesis-world/SKILL.md`
  is byte-identical to the verified SDK reference on 6627814451.
- The resolution adds no API or project-format changes. Format 5 and explicit
  Studio confirmation remain in effect. E4.2 save version 18 and gameplay
  component changes are inherited from main. See
  `docs/agent-handoffs/ecs-only-migration-e4-2.md`.

## Verification

On macOS, `python3 tools/agents/evidence.py --id combined-5-migrate-e42-1216`
recorded the full shell command on clean 583dac5621. Clang C++20 with
`-Wall -Wextra -Werror -pedantic` built the merged planner and linked it
separately with the unmodified tests extracted from each parent and the
combined suite. All three printed zero failures. Node bridge and project
migration tests passed 22/22 with zero skips. GENESIS matched the first
parent. The changed migration paths passed `git diff --check`. The incoming
`docs/agents/ecs.md` has a trailing blank line and was left identical to main.

`python3 tools/agents/check_feature.py docs/features/project-migrate-5.json`
passed. Adding `--ready` reported one unresolved item, platform checks marked
`not_run`. The native Studio application, full Mac gate and external CI were
**NOT RUN** by this focused merge task. The next step is for the integrator
to collect the platform results on the new tree, record only verified checks
and rerun the strict gate. No publication or changes to main were made here.
