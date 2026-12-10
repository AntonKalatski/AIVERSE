# MARKUP Stage 12I-C7A — asynchronous capture lifecycle

Base d74b5c100057c19cbb1e4db31b819016f31cbf29; branch feature/markup-completion; PR #342.

## Implementation

Game/Scene polling no longer starts while a foreground RPC is active. Every foreground RPC invalidates already-issued status/frame reads, even when the response arrives after the operation has finished. This prevents a pre-preview status from clearing Before/After transaction state and a stale frame from reintroducing prior annotations. Both polling and transaction Accept presentation compare full native epoch/serial identity. A synchronous frame reference tracks actual local replacement/clear, including failed readback recovery; obsolete comparison review is cleared on frame change. Drawing admission remains scoped to the current frame reference and native lease; failed refresh no longer permanently invalidates the unchanged drawing effect. Native authority, explicit approval, archive and agent actions unchanged.

Changed paths: apps/studio-web/src/panels/GameMarkup.tsx, apps/studio-web/package.json, docs/features/aiverse-markup.json, apps/studio-web/src/panels/markupFrameLifecycle.ts, apps/studio-web/tests/markupFrameLifecycle.test.mjs, docs/agent-handoffs/markup-stage12ic7a-poll-lifecycle.md.

## Verification

Source inspection only. Added isolated Node regressions for epoch/serial distinction and delayed response fencing; registered in test:scene. New test execution, full React/native builds, CTest, Metal, catalog and strict feature gate NOT RUN in this session. Previous transport evidence remains historical. This stage is lifecycle hardening, not a completed interactive end-to-end acceptance. No skill added or renamed. Main unchanged.

## Next

Run focused web/native acceptance and exercise actual Game/Scene capture, reviewed archive, Object preview/rollback/accept and fresh agent recheck with disposable data; verify the user-facing history workflow and MCP registry independently.
