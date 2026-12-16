# Studio 5.0 acceptance

Follow-up to 9eb14e0b2b1568cac541156fe8abfdef6f1a7bff on the existing
project migration and plugin API branch. Roadmap is still in progress.
Use an isolated temporary project and profile, the current aiversemcp,
a native Studio host and the production frontend. Exercise migration
and plugin runtime through MCP, test legacy and opted-in activation and
capture the Studio window for devlog material. Windows CI is read only.

Expose the same migration review next to Open project in the Project panel.
After Later the user can rediscover the action from the project itself.
Route the request from a docked or detached Project panel through the
existing Studio UI broadcast to the main dialog for the same lifetime.

Project panel and acceptance script c4f56d50dc73ed3c8e12dc5a2f255daa2da21774,
plans c831ae71a40588b78dfbfd7b088f72a7bcdc19263 and b32b2c3fa4fb67739709063ba4f25e1ea96f03b5.
Updated apps/studio-web/src/App.tsx and panels/generated/ProjectPanel.tsx,
docs/api-versioning.md and tests/studio_plugins/project_compatibility.py.
Actual macOS desktop run with an isolated plugin profile and temporary
Harbor project passed through stdio MCP. The attached session exercised
legacy trusted, opted-in trusted and sandboxed operations. Studio rejected
a future minimum, deferred the upgrade and reopened the same review from
Project. External conflict blocked publication. A second review required
a new confirmation and reopened format 5 with no pending edits.
The initial harness sent a plugin reply during the project switch.
The corrected harness lets its control operation return first.
Two draft captures were discarded because the Project panel displayed
a path. It now shows the legacy format in the subtitle. Recaptured all
three states through view_screenshot, inspected the actual frames, ran
OCR and checked PNG chunks and bytes. Publication is deferred to main.

## Repeat on clean SHA

Tested 8fde4a8bad77b2aafdfe0602390372a54e007b6c with the isolated binaries
and production frontend built from the corresponding code. The local bundle
uses a distinct identifier and registers no document associations. It reuses
unchanged engine libraries from 7801d63e4e, with current Studio objects,
StudioPlugin and ProjectMigrate. Exact commands and results are in
docs/evidence/studio-5-acceptance.json and the matching log. Set $M to the
isolated build directory or run the script with the relevant binaries:

    python3 tests/studio_plugins/project_compatibility.py --mcp "$M/mcp"
    python3 tests/studio_plugins/project_compatibility.py --mcp "$M/mcp" --studio "$STUDIO_BIN" --frames "$CAPTURES"

Both MCP scenarios passed on Mac. Independent tools/call exercised
project_migrate and studio_plugin_runtime. The native run also used authenticated
agent calls to assert API values in live trusted and sandboxed plugins, operate
the actual HTML controls and verify the resulting descriptor and CMake file.
The standalone migrator, StudioSession migration, TypeScript, dock (108),
bridge (22), catalog and local site (293 entries, 0 errors) checks passed.
The entry and three screenshots are under docs/devlog/entries and
docs/devlog/media with ID 2026-12-16-studio-project-migration. This Studio file
operation requires desktop access, so the real Studio captures serve as its demo.
Generated docs/devlog/live/site.json and docs/devlog/live/entries/2026-12-16.json.
Roadmap remains in progress. No external publication, CI dispatch or main edit.

## Platforms and remaining handoff

MinGW-w64 GCC 16.2.0 cross-linked Windows x86-64 PE32+ binaries for
tests/project_migrate_test.cpp and tests/studio_plugins/loader_test.cpp
using the standalone test inputs. Ran the StudioHost, StudioSession and
StudioSessionTests syntax check after adding the actual CMake Lua and
other include directories. Example from the repository root:

    x86_64-w64-mingw32-g++ -std=c++20 -Wall -Wextra -Werror -I. tests/project_migrate_test.cpp tools/migrate/ProjectMigrate.cpp engine/data/Json.cpp engine/core/Fixed.cpp -o "$M/migrate-win.exe"
    x86_64-w64-mingw32-g++ -std=c++20 -I. -Iapps/editor/core -Iengine -Ilibraries/include tests/studio_plugins/loader_test.cpp apps/editor/core/StudioPlugin.cpp engine/data/Json.cpp engine/pack/Sha256.cpp engine/core/Fixed.cpp tests/studio_plugins/standalone_stubs.cpp -o "$M/plugin-win.exe"
    x86_64-w64-mingw32-g++ -std=c++20 -fsyntax-only -I. -Iengine -Ithird_party/box3d/include -Ithird_party/lua -Ithird_party/meshoptimizer/src -Ithird_party/rmlui/Include -Ithird_party/imgui -Ithird_party/xatlas -Ilibraries/include apps/studio-native/StudioSession.cpp apps/studio-native/StudioHost.cpp apps/studio-native/tests/StudioSessionTests.cpp

Windows execution and Linux desktop validation remain NOT RUN. No Windows
runtime on this Mac, no workflow results for the local branch. The existing
.github/workflows/studio-validation.yml matrix includes windows-2022, Ubuntu
and macOS. .github/workflows/ci.yml also covers MSVC and MinGW. No external
workflow was started. Run the native checks on those targets before release.
The main integrator owns the merged-tree Mac gate and site publication.
