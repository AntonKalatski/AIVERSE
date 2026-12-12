# LivePatch Stage 45 — Lua twin edit to C++ port (handoff)

Branch `claude/project-thread-c97vtr`. Item 3 of the MARKUP 4.1.0 order (docs/markup.md "4.1.0 scope").

## What changed
- `tools/agent_bridge/store.py`: `lua_twin_module`, `twin_payload`, `twin_parity_ok`, `MIN_TWIN_PARITY_TICKS`; `_require_twin_port` in `record_project_patch`; `mark_project_patch(..., parity)` with the parity gate and a `parity` column (migrated); Logic states `live_twin` / `live_twin_static` with `cpp_port` and `twin_parity`.
- `tools/agent_bridge/server.py`: `livepatch_mark_project_patch` takes `parity`; tool docs.
- `tools/agent_bridge/carry_over.py`: `--parity-cmd`, `bundle_twins`, `parse_parity`; parity recorded with carried_over.
- `apps/client/MarkupDebugHost.h`: history shows C++ port and parity; task text states the port duty.
- Docs: docs/livepatch.md Stage 45, docs/markup.md, skills/core/aiverse-hot-reload/SKILL.md.

## Evidence (real runs)
- `python3 -m pytest -q tests/agent_bridge`: 46 passed, 16 subtests passed.
- E2E Linux/Vulkan: `lua:reinforce` twin accepted in MARKUP; wrong C++ port diverged at tick 1; right port parity ok for 600 ticks; `carry_over.py` with real `ninja aiverse_headless` build and parity → `carried_over`, state `in_build` with `twin_parity`. Frame: project files `markup-livepatch/15-lua-twin-proposal.png`.
- Not run: Mac, phones, web device run of the twin.

## Next
Item 4: new type, mesh and components from scratch on pause.
