# Studio 5.0 compatibility, 2026-12-16

Studio queue, claude/project-thread-fqlwc9, inherited 060d349e4b7e12ecff8c71b6f2fbe4dfda7ec951.
Sync 4465686e6221a4fde9cf885bd853930a114ac095 with origin/main 25a0faacfc.
Combined docs/agents/feature-policy.json, docs/devlog/systems.json and
docs/features/pulse.json, regenerated docs/runtime-flags.md and docs/devlog/live/.
python3.12 tools/site/build.py check passed (299 entries), runtime_flags.py --check
passed (383 flags). Python 3.10 could not parse the site generator, used 3.12.
The older PULSE checks retain their original scope.

## Plan before changes

Reuse the Studio package work at 1a9a42fed2e298711cd7fba32c600fb1fcc77b97
without either workflow change. Check standalone and linked activation with
the offline tools and a copied project from the 4.x template catalog. Compare
file contents before review, on conflict and after reopening. Check API
compatibility and remaining old names before considering ImGui retirement.
No editor removal, ECS, Lua, CI, publishing or main integration in this branch.

## Package baseline and defect reproduction

Plan ff64fe962d, package baseline 8dce4adc6773b36fa3dddbf48f72ae2cf109cd18.
The sources and tests in apps/editor/core/StudioPlugin.cpp,
apps/studio-native/win/StudioWindows.cmake and tests/studio_plugins/{bundle_tools,project_compatibility}.py
match 4881b1188d. No workflow files imported. The imported package handoff
and evidence describe that older source branch only.

On Mac, project_compatibility.py --packaged with the previous StudioAcceptance
MCP and again with its --studio passed the Harbor fixture including three
activated plugin APIs, refusal of 99.0, conflict and explicit apply.
bundle_tools.py --resources correctly failed the old manager.py (line endings).
The old tools/list and mcp_registry matched but audit_registry.py missed
eight balance_curve_* operations added on main. The first isolated npm build
omitted type-blocks.json. After staging that and mark.png, npm run build
passed with the existing chunk warning. Native targets are rebuilding.
No Windows, Linux or full Mac run.

Reproduction with standalone MCP on a disposable fps_survival catalog copy
beside a templates directory: project_migrate with no parameters planned
actor-mode, actor-royale and project-file. A string dryRun of "true" instead
returned applied=true and rewrote rules.json, rules/royale.json and the
descriptor. Folder prefix matching also mistook the copy for an installed
template. Regular folders without a descriptor get one at open before
review. Next fix the shared workspace guards, defer descriptor creation for
review-capable hosts, check real files through both host routes and retain
legacy editor opening behavior. Use the existing journal for Studio creation.

## Safe review and offline acceptance

Implementation 6377bf7987310246e723dd6675366635f604ea7c.
apps/editor/core/Workspace.h and Workspace.cpp now compare the actual
template directory with ancestors. A writable sibling named templates-copy
gets the ordinary project flow. StudioSession.cpp and tools/mcp/main.cpp
select deferred descriptor creation, including MCP open_game. The original
editor openGame overload keeps its create-on-open contract.
apps/studio-native/StudioProjectMigration.h fingerprints presence as well
as bytes. apps/editor/core/ProjectDocumentJournal.h permits create-only
publication of a root .aiverse. Studio rejects a changed plan, another
writer's descriptor or a dirty document. Standalone project_migrate
requires boolean false to write. A connected Studio requires confirmation
in its review dialog. Installed templates are preview-only for this operation.
See docs/api-versioning.md and docs/breaking-changes-5.0.md.

The original x86_64 tools stopped responding on this machine. Used a separate
native arm64 build of the narrow targets from this checkout, using the
cached CMake commands with the architecture changed. Generated art and
the bundled standard library from source. Linked GameCoreAccess.cpp and
SplatGltf.cpp missing from the older command list. Built 1140 objects and
91 archives, staged an isolated Mac test bundle with a separate application
identity, current Vite files and offline tools. This exercises the actual
binaries, without certifying the standard packaging process. The CMake
product version remains 4.2.0, shared API 5.0 and project format 5.

See docs/evidence/studio-compat-1216.json and its log. The native session
test in apps/studio-native/tests/StudioSessionTests.cpp covers stale
tickets, changed contents, dirty state and concurrent descriptor creation.
tests/studio_plugins/project_compatibility.py uses an empty engine directory,
temporary profiles and offline catalogs. Harbor exercises CMake links,
InputFlow contexts and rebindings. The copied fps_survival template starts
with 108 files. CLI, standalone MCP and native Studio preserve every other
file, replace the two legacy rule names in rules.json and rules/royale.json
and add one reviewed descriptor. Preview, Later, invalid parameter types,
conflicts and a second run leave the project bytes unchanged. The linked
test reopens the project. During cold startup a few native WebView replies
took over 30 s under storage contention. No timing acceptance claimed. Its trusted and sandboxed plugins report 5.0,
undeclared plugins retain numeric 1, and 99.0 is refused. MCP tools/list and
mcp_registry agree for 726 operations. The 27 web and 77 Studio tool tests
passed with the prepared bundle.

The strict UI migration audit found no new native ImGui calls. There are
still 51 old window sources and 5148 calls across 77 files. See
docs/studio-html5-parity.md, including the Game and Hierarchy gaps.
Keep ImGui until verified parity. Keep pre-review actor aliases and external
input profile readers. topDown remains in the rules and view loaders.
Coordinate data changes with their owners before removing these readers.
No edits to ECS, Lua, CI or the combined branch. Next verify Windows and
Linux hosts, native parity and the merged-tree Mac gate with the integrator.
No release, push or publication.
