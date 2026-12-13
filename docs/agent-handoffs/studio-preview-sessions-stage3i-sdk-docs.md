# Studio independent preview — Stage 3i SDK documentation and skill routing

Base 7f29cb1a, feature/studio-preview-sessions.

- Extended existing aiverse-editor-extension workflow rather than adding a duplicate skill. Updated source registration/search vocabulary and derived catalog entry (skill count unchanged), studio-ui cross-reference, catalog routing test and Studio UI guide.
- Added documented contract, two-camera project-local Lua example and stdlib Python real aiversemcp capture example. The example requires a running native Studio, uses one authenticated MCP connection, captures genuine PNGs, checks extent/tickets, closes owned sessions and never fabricates images. It refuses to overwrite output captures.
- Registered preview tool through existing addLinked(...,requireStudioLink) convention rather than legacy gui placeholder so strict skill audit discovers it and common MCP registry reports studioLinkOnly; added mandatory tools/list and standalone-refusal check to audit_registry.py.
- Catalog entry was updated deterministically to match generator's existing workflow entry schema and vocabulary, with unchanged count. Full catalog generation/check, skill tests, MCP registry audit, examples and native/web/GPU acceptance NOT RUN on this turn. No claim of package sandbox, FPS or readiness. Dedicated external SDK view creation/loader integration remains open. Next stage: features gap closure / QA, with native Metal build on BUILD_VOLUME and real captures. No main merge or Hospital pin change.
