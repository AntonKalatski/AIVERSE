# Gaussian scans on the combined 5.0 candidate, 2026-12-16

Tested `a161f048004c58eaf3fca736879996d721f20a4e` on
`codex/verify-5-splats-proof-1216`. Evidence commit
`07967e02ead27f81d248d92cfea47634316ec243` adds only
`docs/evidence/combined-5-splats-proof-dec16.json` and
`docs/evidence/combined-5-splats-proof-dec16.log.txt`.
The original report for `0eabb63f67` remains intact. No changes to
implementation, public API, saves, assets, test tolerances or feature status.

The JSON records the exact command run from a clean checkout via
`python3 tools/agents/evidence.py --id combined-5-splats-proof-dec16`.
The Mac build and local checkout matched the tested SHA. The MCP check
waited for the current build to complete its server, then verified source
contents, object lists, linked splat library and executable freshness.
The shared build was read only. For a repeat, set `BUILD_ROOT` to an isolated
configured cache, `MCP_BUILD` to the verified Mac build, and `MCP_GATE_LOG`
to its current build log. Use a fresh evidence ID.

- `cmake --build "$BUILD_ROOT/mac"` reused the six selected targets with one
  worker. The four CTests for import, projection, proxy scene and scene passed.
  Box3D rays and contacts passed. The placed mesh agreed with NAV after
  rotation, facing, translation and scaling. NAV routing passed.
- `splatconv` retained 11,556 of 40,000 garden splats after editing, refused
  an existing destination and rejected a crop that removed the entire scan.
- `aiverse_splat_gpu_metal` passed projection and sort parity. The 200,000
  splat proxy had zero differing counts or heights. The synthetic garden
  rendered at 960×540 with 154,075 covered pixels. The recorded PNG digest
  matches `docs/evidence/gaussian-splat-scenes-g8-metal.png`.
  Ten warmups and 60 samples gave 8.4829 ms median and 9.34175 ms p95
  including submission and wait. This concurrent run measures a standalone
  renderer. Client FPS and sustained device performance remain unmeasured.
- `tools/mcp/audit_registry.py` found all seven scan tools.
  `python3 tests/render/splat_ops.py "$MCP_BUILD/aiversemcp"` passed runtime
  operations in an isolated copy of the demo. Layers, the 217-entry compute
  catalog, 339 skills and 294 site entries passed their checks.
- `validate_report` with Git verification passed after the evidence commit.

No local blocker. Full Mac acceptance, platform CI and Studio belong to
separate verification. No CI workflow was submitted from this local branch.
Next, the integrator should reference the new report in
`docs/features/gaussian-splat-scenes.json` and verify its freshness against
the landing revision. Retain the open platform and in-client checks.
