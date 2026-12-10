# MARKUP Stage 12I-C5G — feature surface audit handoff

Owner Studio; branch feature/markup-completion, PR #342.
Review base dfff17e25ef612a3efd997dff094490fe0cefc38.
Audit implementation dbf03534904365af4002d8b09e9828cc7a0ac890.

Detailed source and test-evidence matrix: [stage12ic5g-surface-audit](../evidence/markup/stage12ic5g-surface-audit.md).
Existing formal source fdbea60ed0d41fcfe5baba4387ec51d09a2247a0 remains the tested runtime tree. No code change in this stage. Native API contracts, local persistence and headless reproduction now reviewed against the actual Mac report (24/24 focused CTest, 399/399 web tests). Tests, handoff and documentation retain PASS. Architecture is FAIL because of confirmed physical input bypass in native client and web gesture admission; eleven other dimensions remain NOT RUN.

Manifest now references the three native MARKUP methods, three existing skills and five exact Python Agent Bridge MCP feedback tool names. This is static registration, not runtime proof. The standalone aiversemcp audit does not validate the separate Agent Bridge server; resolve that distinction explicitly before declaring MCP ready. No new remote action or authority introduced. Existing raw log has a publishing/privacy blocker noted without reproducing the paths.

Files changed in audit: docs/features/aiverse-markup.json and docs/evidence/markup/stage12ic5g-surface-audit.md. This handoff is a separate record-only commit. Existing report remains byte-identical. No additional build, CTest, SDK/bridge execution, strict feature gate or interactive acceptance was run. Main remains unchanged.

Next: replace direct F9/F10/Escape and touch/DOM gesture action resolution with canonical InputFlow mappings and owner-scoped contexts, retaining the existing native pause and transaction authority. Review existing shared InputFlow adapters before changes, preserve user remapping and focus cancellation, add regression fixtures, update existing skill workflow and regenerate catalog. Then run fresh privacy-safe formal Mac evidence on the resulting code, live MCP/bridge audit, real interactive Studio/device tests, performance and publishing acceptance. Do not waive strict readiness or merged-tree gate.
