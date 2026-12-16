# Studio plugin API versioning · 2026-12-16

Owner build, api-version-policy. Continue the 5.0 P0 version owner in
engine/core/ApiVersion.h and the Studio extension work from 7c9351dbf2.
Use the existing plugin.json, native loader, runtime RPC and Studio plugin
API. Validate a declared minApiVersion before starting any code. Leave
unversioned plugins on numeric apiVersion 1 and expose the shared engine
API on both trusted and sandboxed contexts. Verify reload, malformed and
incompatible declarations and old packages. See docs/features/api-version-policy.json
for paths. E4 owns game native and Lua. No changes to shipped plugins.

## Stage verified

Plan 3fac080682038741f422e61d0e3de96462240bd6.
Implementation 8c28656ed31d8a97a5421f05bb3a43cd1da53202.
Paths in docs/features/api-version-policy.json. StudioPlugin.cpp now checks
the optional minimum before loading native modules or returning UI scripts.
The manager and sdk.py validate manifest syntax. Runtime revisions include
the API declaration, and both the initial activation and delayed sandbox
window or slot check that the source still matches the listing.
pluginRuntime.ts selects the API fields used by pluginHost.ts and
pluginSandbox.ts. Unversioned packages still receive numeric 1.

Mac focused checks at the implementation SHA in
docs/evidence/api-version-policy-plugins.json: standalone plugin loader,
frame policy, op calls, bundled tools and Python manager passed. The Studio
web dock suite passed 108/108, bridge 22/22, tsc passed. Skill catalog
validated 339 skills and 26 intents. Repeated the project migration checks
with the same isolated native test programs from the migration stage and
the updated web sources. The web production build passed with a chunk size
warning. The baseline MCP registry audit found studio_plugin_runtime.
No live linked-agent call, full Studio WebView, merged-tree Mac gate or
Windows/Linux tests were run in this stage. Next verify actual plugin
activation on those hosts, including package update and disable.
Keep api-version-policy in progress until native game and Lua APIs land
with E4. No catalog package, main branch or site was published.
