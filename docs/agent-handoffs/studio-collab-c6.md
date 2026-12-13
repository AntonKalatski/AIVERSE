# studio-collab — C6 handoff (agents as session authors, collab_* MCP tools, skill)

Branch: claude/project-thread-67xo7i. Code commit: 712c0c56.

What:
- `engine/collab/Session`: `Client::edit/undo/redo` take an author (0 = the person, 1 = the local agent); the agent has
  its own undo/redo stacks, its changes carry `by` = agent name (`setAgentName`), `recent()` keeps the last 64 changes
  `{seq, actor, by, label}`. Presence gains `agent{name,status}` (sanitized).
- `apps/editor/core/MapCollabSession`: `sync/undo/redo(..., author)`, `setAgentPresence(name, status)`,
  `status()` reports agent undo/redo and recent changes with authors.
- `StudioSession::pollAgentLink`: after an agent tool call the session syncs with author 1 and the label
  "Agent · <tool>"; map/project switching tools are refused while in a session. Real `collab_*` ops replace the
  Workspace placeholders.
- MCP: `collab_status`, `collab_host`, `collab_join`, `collab_leave`, `collab_presence`, `collab_undo`, `collab_redo`
  (Studio linked-only). Skill `skills/editor/aiverse-collab/SKILL.md`, registered in `tools/skills/catalog.py`.

Tests (real, Linux x86_64 GCC Release, exit 0, recorded on 712c0c56):
docs/evidence/studio-collab-c6-{core,link,studio,mcp}-linux.json (`mcp` = tools/mcp/audit_registry.py against the
built aiversemcp with the feature manifest: the 7 collab tools are registered).
`tools/skills/catalog.py check` validated 325 skills; `tools/agents/check_feature.py` 0 errors;
StudioSession.cpp passes a Linux -fsyntax-only compile with the editor-core flags.
Not run: Studio app on Mac/Windows, Mac quick gate, a live agent session over the Studio link.

Next: C5 presence UI (Collab panel, Scene cursors/selections, Hierarchy/Inspector badges, InputFlow follow/jump/invite),
C4 project files, C7 host journal, C8 relay + web participant, C9 docs/devlog/site.
