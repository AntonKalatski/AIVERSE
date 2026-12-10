# Studio HTML5 MARKUP Game refresh — Stage 12H-B1

Source: 470b4737deca05e2b48c82be754f1ef9343cb48c.

The existing shared GameMarkup panel now exposes a Debug-only Refresh frame (clears marks) action using the typed native studio.gameMarkup route. It preserves the native pause lease, resets all frame-specific annotations and draft/inspection/preview state on replacement, restores the native Game surface for reacquisition, and tracks capture generation/serial to ignore late polling results. No Scene changes or new editor window. No actual Object mutation controls added.

Portable pause lifecycle 31/31 in both configurations, exact three Git blobs verified; this is not browser or native integration evidence. TypeScript/Vite, screenshots, real native viewport, GPU and Mac checks remain NOT RUN. See docs/agent-handoffs/aiverse-markup-stage12hb1-2026-12-07.md.
