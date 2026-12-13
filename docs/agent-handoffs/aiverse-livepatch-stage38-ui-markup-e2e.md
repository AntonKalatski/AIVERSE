# LivePatch Stage 38 — UI LivePatch (Kind Ui) and MARKUP end-to-end check of live kinds

Branch: `claude/markup-livepatch-e2e`. Commit SHA: see the squash commit on main (this handoff ships in it).

## What changed
- `engine/livepatch/UiPatch.h`: `UiPatchAdapter` for `Kind::Ui` (target `ui:<name>`, whole UTF-8 text, rollback to the previous overlay entry).
- `engine/ui/UiLayer.{h,cpp}`: file overlay (`setFileOverlay`, `fileOverlay`, `readFile`) and `clearDocumentCaches`.
- `apps/client/ClientUi.cpp`: `GameClient::reloadUiForPatch` (fixed documents, `ui._reload`, `scriptui._reload`).
- `apps/client/GameClientLivePatch.cpp`: Ui adapter in `makeLivePatchMaterialAdapter`; UI targets in the MARKUP task context.
- `apps/client/MarkupDebugHost.h`: Ui grammar line in the task text; E2E driver optional comment and Resume step.
- `engine/assets/ui/lib/{meta,scriptui}.lua`: `_reload` functions.
- `tools/agent_bridge/e2e_agent.py`: `--kind/--target/--payload-file/--target-from-task/--note`; MCP SDK result fix.
- `tools/agent_bridge/native_module.py`: creates/extends `native/CMakeLists.txt`.
- `docs/livepatch.md` Stage 38, `docs/features/aiverse-livepatch.json`.

## Evidence (real runs, Linux container, Vulkan under Xvfb)
- `tests/livepatch/ui_patch.cpp` compiled with ASan/UBSan and run: `ui_patch: ok`.
- `python3 -m pytest tests/agent_bridge/test_native_module.py`: 8 passed.
- MARKUP E2E through the real bridge and MCP agent: Ui, Logic code hot swap, Logic rules, Logic native config, Object spawn: all reached "accepted; receipt recorded on the bridge" and "Resume pressed after accept"; the agent saw status `accepted`. Screenshots were taken before/preview/after (not committed).
- Not run: Mac quick gate, Windows, phone/tablet, Release build of these files (`UiLayer` changes are not Debug-guarded and are build-neutral; the adapter is under the bridge build like the other adapters).

## Next
- Mac quick gate on merged main (Mac thread), including `livepatch_ui`.
- Same E2E on a phone (Ui and Object; Logic code uses the relaunch path there).
