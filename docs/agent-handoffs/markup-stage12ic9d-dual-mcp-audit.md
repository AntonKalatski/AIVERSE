# MARKUP Stage 12I-C9D — dual MCP server acceptance

Base c6606d1c8064012af408890d7297689c8af0ed3c; branch feature/markup-completion; PR #342.

MARKUP manifest MCP tool names belong to the separate Python Agent Bridge, not the Workspace aiversemcp registry. Do not copy native-confirmed mutation paths to the Workspace registry merely to satisfy registration. Existing Workspace studio_mcp_registry and studio_standalone_bundle CTest checks are selected separately by --with-mcp. New tools/agent_bridge/audit_markup.py starts the actual pinned SDK stdio service with temporary synthetic DB and ephemeral scoped credentials; checks five registered MARKUP tools, list/wait/read/image/history, cross-session denial and role refusal. No real project, device, endpoint, or existing credential. No SDK installation is performed by runner. No remote HTTP/TLS, actual device or GUI linked session acceptance claimed.

Changed runner, manifest, audit script, this handoff. Source review only; Python SDK/stdio audit, shell syntax and native tests NOT RUN here. Prior user-reported Debug 28/28 remains unchanged; Release and catalog not yet confirmed. Use a pre-installed environment with tools/agent_bridge/requirements.txt; set AIVERSE_BRIDGE_PYTHON to its python executable; run runner --automated-only --with-release --with-mcp. Main unchanged.
