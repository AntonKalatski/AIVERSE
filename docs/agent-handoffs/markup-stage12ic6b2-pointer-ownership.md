# MARKUP Stage 12I-C6B2 follow-up — pointer ownership

Base 084d81e6bb3bc0c30e55961f7c94ab1f193a99d8; branch feature/markup-completion; PR #342.

## Implementation

Shared HTML5 PanelInput previously canceled its current gesture for any pointercancel and any lostpointercapture while buttons were held, including events from an unrelated touch or a previously released pointer. Scope these two DOM events to the admitted pointer ID. Keep element/window blur and explicit cancellation global. Normal release clears the pointer ID before implicit capture loss; no physical action interpretation is introduced. Native InputFlow remains the semantic owner. This is a shared transport fix, not a change to native session, lease or transaction authority.

## Changed files

- apps/studio-web/src/ui/panelInput.ts
- apps/studio-web/tests/markupPanelInput.test.mjs
- docs/features/aiverse-markup.json
- This handoff.

## Verification

Source reviewed against exact base. Added Node event-transport regression covering foreign pointer cancel/lost capture, continued movement, normal release, old capture loss during a new gesture, actual owner cancel/lost capture and global blur. No integrated compilation or test execution in this session. Previous evidence remains historical. No skill was added or renamed. Catalog, actual browser/touch/native capture, 27-case Mac runner and strict readiness remain pending.

## Next

Run npm run test:scene, npm run typecheck and the focused Mac runner from a clean checkout. Review real Game/Scene focus, pointer rebindings and capture lifecycle; verify packaged Debug client before closing architecture. Do not merge main on source inspection alone.
