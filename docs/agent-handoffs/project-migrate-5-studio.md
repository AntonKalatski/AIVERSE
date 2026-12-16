# Studio project migration · 2026-12-16

Owner build, project-migrate-5. Continued claude/project-thread-3z25bf from
05b3d99f36 after merging origin/main at 7801d63e4ed630f5ea8826b25b5687ffc54d5609.
The previous owner documented P0 in project-migrate-5-initial.md.
No active branch or PR for the Studio wizard was found. ECS E4 and Lua
are separate work. The Studio plugin compatibility change follows separately.

Use the CLI and MCP migration planner for one file-by-file preview per
legacy project. Require explicit confirmation, the same native workspace
lifetime and unchanged edits. Apply through the editor document journal.
Keep map edits, Play, collaboration, builds and hosted agent activity safe.
See docs/features/project-migrate-5.json for planned paths.

Baseline MCP registry audit against the matching 7801d63e4e code passed.
project_migrate is registered. Runtime mutation and Studio checks pending.

## Stage verified

Implementation def13e016fa7c73f651283cb1f22d864fc4d0daa, plan
3544a3818b19f7da12f7851fe47d0dd59ab5f701. Exact file list is in
docs/features/project-migrate-5.json. See docs/handoff/studio-html5/project-migrate-5.md
for the RPC and shell flow. The common planner in tools/migrate/ProjectMigrate.cpp
now reads one snapshot per candidate and rejects unreadable or linked candidate
files. The native session fingerprints a dry run, rechecks it, and delegates
publication to the editor project document journal.

An initial test fixture lacked a valid rule type. After fixing the fixture,
the focused Mac test passed. Compiled StudioHost.cpp with the Studio flags
for syntax only. Compiled the Studio session test sources with the new planner
and linked matching 7801d63e4e static libraries in isolation. Ran
aiverse_studio_session_tests --project-migration, standalone project_migrate_test
(0 failures), Studio Python tests (76 passed, 1 skipped), npm run typecheck and
npm run test:bridge (22 passed). See docs/evidence/project-migrate-5-studio.json.
The production web build passed with a chunk size warning. Used the declared
jsonc-parser 3.3.1 in an isolated dependency tree.

Next verify the native WebView and take captures on a disposable legacy project,
exercise cancellation and successful reopen, run the merged-tree Mac gate and
platform checks before marking the roadmap done. No publishing or main changes.

Plugin stage 8c28656ed31d8a97a5421f05bb3a43cd1da53202 also touches the Studio
types and API documentation. The joint report in
docs/evidence/api-version-policy-plugins.json repeats the focused migration
and web checks with those changes. The first report retains its original SHA.
