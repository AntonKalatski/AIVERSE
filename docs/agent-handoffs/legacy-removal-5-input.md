# L2 • 5.0 project data

Base L1 handoff `58fd6f47b3276f8ffc55322c4f6c40366144a806`. Roadmap `legacy-removal-5` remains in progress.

Use the existing InputFlow v1 reader for project-owned contexts and rebindings under `input/`. Keep working fallbacks for external profiles, templates and opening a 4.x project before review. No adapter, gameplay or ECS changes. Verify conflicts and idempotence in the planner, CLI and Studio, plus nested actor names on a disposable copy of the installed survival template.

## Implementation and verification

Plan 0fc91e7853220f1fd7cdc8e2d03019be7be885b7.
Implementation f6bc59158257e79a0dd6e474029a85ca79437113.
The same clean commit was tested for docs/evidence/legacy-removal-5-input.json.

- tools/migrate/ProjectMigrate.cpp and .h reuse the v1 readers from engine/platform/EnhancedInputConfig.h. Only input asset and rebinding context strings change. Existing aliases still work when opening legacy projects before review or loading player preferences outside the project.
- tests/project_migrate_test.cpp passed with strict Clang warnings. Checks include exact comments, whitespace, haptic settings, action names, unrelated JSON, unsupported versions and both duplicate-context and duplicate-rebinding conflicts without writes. MinGW cross-compiled a PE32+ test binary. No Windows execution.
- tests/project_migrate_template.py checked a disposable 108-file copy of fps_survival using the linked aiversebuild. The dry run left all files unchanged. Apply updated rules.json and rules/royale.json and created the project descriptor. A second apply was byte-stable.
- tests/studio_plugins/project_compatibility.py passed on standalone MCP and native Studio with a linked WebView. Both reviewed six changes, rejected a conflict without changing InputFlow files and applied the clean preview. Plugin API admission and linked trusted, sandboxed and legacy plugin activation were checked again.
- docs/api-versioning.md and docs/breaking-changes-5.0.md describe the scope. Runtime flag catalog, Vulkan syntax and site checks ran again. In the evidence command M denotes an isolated build folder and T the configured templates directory.

Next steps require Windows and Linux execution and Vulkan runtime coverage. Keep the 4.x alias readers until template and external profile updates and the pre-review loading path are coordinated. Stage L2 does not cover the topDown rules rename, gameplay fallbacks, ECS or editor removal. Main integration still needs the merged-tree Mac gate.
