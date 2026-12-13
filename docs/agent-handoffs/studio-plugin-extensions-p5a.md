# studio-plugin-extensions — P5a JS operations of UI plugins

Branch: claude/project-thread-yjy40b
Tested SHA: 9a1c96304443754fdb3fbc196f6c2d4e0525f8e5

## What changed
- apps/editor/core/StudioPlugin.cpp/.h: contributes.ops parsed and validated for UI plugins (prefix rule, at most
  32); runtime entries list `ops`; studioPluginUiOp(name) and studioPluginUiOpRegistered(name); registerStudioPlugins
  registers declared names as studioLinkOnly tools that refuse outside the Studio link.
- apps/editor/core/PackageOps.cpp: MCP op studio_plugin_runtime.
- apps/studio-native: StudioPluginOpCalls.h (tickets, single claim, 60 s expiry, 16 pending); StudioSession routes agent
  calls of plugin ops to the pages (plugin.op event), handles studio.pluginOpClaim/pluginOpReply; StudioHost wires the
  forwarder.
- apps/studio-web: pluginOps.ts (registry, 55 s run limit, claim/answer); studio.ops.register for trusted plugins and
  sandboxed activate (frame-run handlers via op.register/op.result RPC); studio.op of a plugin op runs locally.
- tools/studio-plugins/manager.py validates contributes.ops.
- Fixed dangling range-for loops over temporaries in tests/studio_plugins/loader_test.cpp (UB that started failing).
- Docs: plugin-extensions.md P5a section, skill note, devlog entry and roadmap item studio-plugin-ops.

## Tests (Linux container)
Evidence studio-plugin-extensions-p5a-linux: manager test, loader test (+JS operations), op calls test, g++
-fsyntax-only of StudioSession.cpp, StudioHost.cpp, PackageOps.cpp, StudioPlugin.cpp, tsc, test:dock 79/79.
NOT RUN: CMake build of Studio/aiversemcp, end-to-end agent call, Mac. Sandboxed plugins do not start in WKWebView
(Mac report on 2cc324eb) — fixed separately next.

## Next
Fix the sandbox frame on WKWebView; then Mac end-to-end check of an agent call to a plugin op; then P5b.
