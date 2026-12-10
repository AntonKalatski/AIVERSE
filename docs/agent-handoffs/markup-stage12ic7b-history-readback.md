# MARKUP Stage 12I-C7B — History and Agent readback

Base 3c231a6296aefcc9a87b4b0132dfbd99b81b8970; branch feature/markup-completion; PR #342.

History refresh clears the selected record's journal if that record disappears. Agent submission and follow-up journal readback validate scope and response shape. A missing or ambiguous start result warns the operator to inspect the Agent panel and refresh the journal before another submission. No automatic retry or external action. Native authority unchanged.

Paths: apps/studio-web/src/panels/MarkupHistoryPanel.tsx, apps/studio-web/src/panels/markupHistoryFilter.ts, apps/studio-web/tests/markupHistoryFilter.test.mjs, feature manifest.

Verification: static source review; new regression authored in markupHistoryFilter.test.mjs for eligible independent archives (also C7C). Execution NOT RUN. Interactive agent start/refusal/exit, retention, archive, full web/native builds, catalog and gates pending. No new skill. Next: integrated run with disposable project and native approvals.
