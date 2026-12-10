# MARKUP Stage 12I-C1 — reviewed archive text to existing agent runner

Branch feature/markup-completion, PR #342.
Base 29c09a13f07d86c91d12d46438017f8dbb15b538.
Implementation 72da7158717938a675320efa2d42e49bd220f840.

Implemented Prepare agent request and Send reviewed request in standalone MARKUP History with selectable Codex or Claude Code. The native host opens the immutable archive record, constructs a bounded prompt containing its full content ID and exact archived text (no images or local archive path), and issues a single-use native review bound to the trusted focused WebView, project, record ID and exact prompt. Review expires on replacement or owner-view retirement. Confirmation rechecks current project and archive content before consuming review. Cancel does not send. Submission delegates to existing studio.agentStart via StudioSession::dispatch, retaining AgentRun, MCP, CLI validation and existing project/history authority. Submission result is acknowledged only on successful dispatch; no fix, visual acceptance or assigned remote task inferred. The user can open the existing Agent panel to follow output. Archives and simulation state are unchanged by review. Actual agent execution is an explicit user action in Studio, not performed during this implementation session. Oversized requests refuse rather than truncate; images remain separately exported by the existing user-selected bundle route.

Changed: apps/studio-native/StudioMarkupAgentRequest.h, StudioHost.cpp/.h; apps/studio-web/src/types.ts, panels/MarkupHistoryPanel.tsx, panels/StudioPanelRenderer.tsx; CMakeLists.txt, tests/markup/markup_agent_review.cpp; docs/features/aiverse-markup.json, docs/devlog/systems.json, docs/markup.md.

Actual isolated verification: 24/24 default and -DNDEBUG -O2 GCC 14.2.0, -Wall -Wextra -Werror; both exact Git blob hashes verified. See docs/evidence/markup/stage12ic1-agent-review.log. Full checkout failed DNS; native/HTML/TS builds, complete CTest, real native confirmation/CLI run, GPU/Metal, catalog and strict feature gate NOT RUN.

Next 12I-C2: durable links from feedback ID to actual agent run/task IDs, issue and PR associations with explicit provenance and read-only status. Do not treat submission or agent transcript as acceptance; verified repeat capture is separate. Integrate and verify the prior native/Studio/GPU backlog before main.
