# 5.0 planning handoff

Branch feature/aiv20261216_tuning at cc7310a63c80fc474d32ace95884d21961c88674.
The gameplay and agents rows in docs/devlog/systems.json are in progress. Both
feature manifests in docs/features and their initial notes in docs/agent-handoffs
are registered in docs/agents/feature-policy.json. Regenerated docs/devlog/live/site.json
with Python 3.12 and tools/site/build.py feed (21 files). Existing standalone MCP
registry passed tools/mcp/audit_registry.py before adding operations.
No feature tests yet. Next implement Workspace-backed editing and verified ABBA comparisons.
