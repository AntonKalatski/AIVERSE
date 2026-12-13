# LivePatch Stage 41b (.gltf upload) and MARKUP per-mark delete (2026-12-12)

- `tools/agent_bridge/pack_asset.py`: .gltf + referenced .bin/data URIs/images -> one self-contained GLB.
- `engine/livepatch/AssetPatch.h`: GLB accepted for a .gltf model source.
- `engine/view/game/GameLook.cpp`: `modelSourcesOf` puts `view.model` at index 0 (a portrait listed first
  was replaced instead; the change did not show).
- `engine/markup/MarkupSession.h` `removeStroke`; `apps/client/MarkupDebugHost.h` × button beside each mark note.

Evidence (Linux Debug, Vulkan lavapipe, Xvfb): `tests/agent_bridge/test_asset_patch.py` 4/4,
`livepatch_asset` ok, `aiverse_markup_session_tests` passed; MARKUP E2E `model:tower` from a textured
.gltf + .bin + .png accepted with the new model on the paused frame; × button visible on the mark tag
(click covered by the session unit test, not by the E2E driver). Not run: Mac, phones, web.
