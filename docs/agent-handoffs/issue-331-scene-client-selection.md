# Issue #331: explicit scene client selection

## Decision and architecture
Preserve the documented legacy/default game client for manifests without a module. Only an explicit module of "scene" selects the minimal scene runtime. The Studio "empty" template is not an empty scene: Projects.cpp creates rules, a map with entities, and a game manifest, so switching that template or every missing module to SceneMain would discard authored gameplay. SceneMain deliberately has no simulation, renderer, UI, scripting or audio. Correct the misleading CMake comment to match aiversebuild::sceneClient and docs/game-format.md.

## Changed files
- CMakeLists.txt: clarify the explicit opt-in.

## Verification
Static inspection at 63d7e9a512619f638500ae3c1a844eb6cf3fec34: tools/aiversebuild/main.cpp, apps/editor/core/Projects.cpp, apps/client/SceneMain.cpp (selection contract from source search), docs/game-format.md and CMakeLists.txt. No executable behavior or ABI changed; no build or device test run.

## Limitations and next steps
A true minimal scene authoring template can be provided independently without changing existing game defaults. The small scene client is not a substitute for the full interactive 3D client.
