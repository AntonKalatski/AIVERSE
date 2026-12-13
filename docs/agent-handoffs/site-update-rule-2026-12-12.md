# Handoff: "merged to main — update the site" agent rule (2026-12-12)

- Stage commit: `3cc1d0de5f87208b02c1743441951f362cbdc2f1` on `claude/project-thread-xx1z5o`.
- Existing rules already required a devlog entry per finished stage and roadmap `done`, but left
  `build.py publish` to "the integrator", so merged work often reached main without a site publish.
  The new rule names the agent that squashes into main as that integrator and makes check + publish part of the work.
- Paths: `AGENTS.md` (universal bullet), `docs/agents/contracts/release-site.md` (bullet in "Ход разработки на сайте").
- Evidence: `python3 tools/agents/check_contracts.py` → 0 errors. Docs only; this change itself is internal, no site publish.
