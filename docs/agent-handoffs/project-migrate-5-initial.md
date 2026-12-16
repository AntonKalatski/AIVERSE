# project-migrate-5 + api-version-policy — stage P0 (5.0)

Owner: build (release 5.0 thread). Branch `claude/project-thread-3z25bf`, tested commit fdde693d04 (docs/evidence/project-migrate-5-linux.json). Plan: docs/release-5.0-plan.md (P0).
Split with the ECS migration thread: it owns E1-E9, `ecs/native-lua-api-v2`, `render/renderer3d-split` and the save
version; E4 adopts `engine/core/ApiVersion.h` for native modules and Lua.

## What landed in this stage
- `engine/core/ApiVersion.h`: one API version (5.0), `kApiVersion`, `apiCompatible()`.
- `tools/migrate/ProjectMigrate.{h,cpp}` (library `aiverse_project_migrate`): `migrateProject(dir, dryRun, engineVersion)`;
  steps `map-royale` (top-level map key royale -> lastStanding, text edit, comments kept), `native-target`
  (CMake aiverse_fps -> aiverse_actor), `project-file` (format 5 + engine version, or a new .aiverse);
  conflicts block all writes; Builds/, build/, hidden folders and node_modules are skipped; notices for 4.x saves and
  rules "topDown".
- `aiversebuild --migrate [--dry-run] [--json]`, `aiversebuild --version [--json]`.
- MCP `project_migrate {dryRun}` (default dry run); `initialize` serverInfo.version = engine version, + apiVersion.
- Project file: `kProjectFormat` = API major (5) for new projects; `kLegacyProjectFormat` = 1; a missing "format"
  reads as 1; `ensureProjectFile` (opening an old project without a project file) writes format 1, so only the
  migration moves a project to 5. Importer `tools/importers/lib/port/emit.py` writes format 5.
- Docs: docs/api-versioning.md (policy, surfaces, migration), docs/breaking-changes-5.0.md; skill
  aiverse-release-build step 0.

## Tests (Linux x86_64, gcc Release, build tree reused from the PR #610 landing)
- `aiverse_project_migrate_tests` (ctest project_migrate): 0 failures.
- `aiverse_tests`: 280058 checks, 0 failed (one new check in tests_editor: an opened old project stays format 1).
- ctest skill_catalog, skill_routing, skill_audit, skill_audit_parser, ecs_only_engine, numeric_mode_debt,
  compute_twin_catalog, mods_mcp: pass. lockstep_mcp fails only because aiverse_headless was not built in this tree.
- `tools/mcp/audit_registry.py aiversemcp`: tools/list == mcp_registry, PASS.
- By hand: `aiversebuild --version [--json]`, `--migrate --dry-run` / apply on a temp project; aiversemcp initialize
  shows serverInfo apiVersion 5.0; open_game + project_migrate dry run and apply on a copy of examples/world/streamed.

## Not done / next
- Studio wizard (offer the migration with the dry-run report when a format-1 project opens) — next stage.
- Studio plugins `studio.apiVersion` 1 -> shared version with a manifest minimum (coordinate with the Studio plugins
  owner); native/Lua version in E4 (ECS thread).
- Refusing unmigrated projects at load: decide at P5 (now they still open).
- macOS / Windows: Mac quick gate after landing.

## 2026-12-16: E4.2 follow-up
- ECS E4.2 (main c9f5d38f) retired the native gameplay hooks and Lua twin hook functions (save version 18).
  docs/breaking-changes-5.0.md has the row; `--migrate` / `project_migrate` now add a notice naming the project's
  .cpp/.h/.lua files that still use `kHook*` / `kNativeHook*` or define a retired Lua hook (hand port, no edit).
- Tested commit d221eeb39e (docs/evidence/project-migrate-5-e42-notice.json): aiverse_project_migrate_tests 0 failures;
  clang and gcc -Werror syntax checks of the changed files pass.
