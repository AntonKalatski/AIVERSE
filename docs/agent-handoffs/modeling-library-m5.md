# modeling-library — Stage M5 handoff (Lua scripts, live edits on pause)

Owner: studio. Branch `claude/project-thread-c1zkqs`. Stage commit `70bfccac9569e45b4a67fdaf654cce93630b53ef`. Target 4.1.0; landing held until
4.0.0 is tagged.

## What changed

- `libraries/modeling/Script.cpp`: `runModelingScript(source, parameters, &log)` runs a sandboxed Lua 5.4 chunk
  (`aiverse_lua`; base/string/table/math/utf8, no load/dofile/require/os/io/string.dump; 256 KiB source, 64 MiB
  allocator cap, 50M-instruction count hook). Prelude: `node`, `material`, `part`, `clip`, `skin`, `instance`,
  `parameter` (caller value or default, recorded in `parameters`), `set`, `print` (to `log`), read-only `parts`.
  Tables become JSON with sorted object keys (deterministic text); the result is validated with
  `evaluateDocument(expandParts(doc))`. Floats allowed (LuaCtx noFloats = 0: authoring, not simulation).
- Same file: `livePatchModelPacket(glb)` frames a GLB as LivePatch `LPMDL1` (constants from
  `engine/livepatch/AssetPatch.h`, engine layer, so no layer edge issue); `liveModelTarget` uses `parseModelAddress`.
- `apps/editor/core/ModelingOps.cpp`: MCP `modeling_script` (return document, or save/create by `name` with
  `expectedRevision`) and `modeling_live_packet` (`name` or `document`, optional `parameters` override, `target`
  `model:TYPE[:INDEX]`) returning `kind`/`target`/`payload_base64` for the bridge's `livepatch_propose`.
- The device side is unchanged: it already applies Model patches (validate with the engine importer, hot-reload).
  Game builds still never link the modeling library.
- No GPU twin: scripting and packet framing are control/I/O (out of scope of the twin rule).
- Docs: `docs/modeling.md` "Lua scripts and live edits on pause"; skill; manifest.

## Tests (real, Linux GCC Release, container, CPU)

Record `docs/evidence/modeling-library-m5-70bfccac.json`: ctest `modeling|model_inspector|surface_proxy|
compute_twin_catalog` 12/12 PASS, including new `modeling_script` (27 checks: loops/parameters/overrides, deterministic
text, returned keys, document parts from Lua, auto ids, sandbox blocks load/os/io/require/string.dump/dofile, instruction
and memory budgets, validation errors; packet accepted by `livepatch::parseModelPacket` and reloaded by
`render::loadModel`; target syntax) and `modeling_authoring` (636 checks, new MCP checks for both operations). Static:
check_feature 0 errors, check_layers OK, check_twin_catalog OK, contracts 0, skills catalog OK.
NOT RUN: a live paused game receiving the packet end to end through the bridge (covered piecewise: packet parser +
importer here, Model patch adapter by existing LivePatch tests); Mac/Windows/Android; full suite.

## Next

M6 Studio: InputFlow gizmos, ray face selection, part panel, live parameter sliders (sliders can drive
`modeling_live_packet`).
