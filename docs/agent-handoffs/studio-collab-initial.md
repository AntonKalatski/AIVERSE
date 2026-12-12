# studio-collab — C0 handoff (plan, roadmap, manifest)

Owner: studio
Branch: claude/project-thread-67xo7i (base origin/main 6256865a)
Architecture/API: docs/collab.md (central host order + per-field merge, replica with rebase,
per-author undo, presence; core in engine/collab, target AIVERSE::collab).
Changed paths: docs/collab.md, docs/features/studio-collab.json, docs/agents/feature-policy.json,
docs/devlog/systems.json (studio/studio-collab, in-progress, target 4.2.0), docs/devlog/live/site.json.
Tests: `python3 tools/site/build.py feed` and `python3 tools/site/build.py check` (210 entries, 0 errors). No code yet.
Risks: positional entity ids (entity:<n>) must get stable ids in collab mode; brush traffic; writes outside MapDoc.
Next: C1 — engine/collab core with randomized convergence test.
