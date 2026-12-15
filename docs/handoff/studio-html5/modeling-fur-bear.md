# 2026-12-13 · FUR bear and pigment control

Branch `feature/aiv20261213_fur`, implementation `4d1c9329abeb66d02253aa97cc3ea26453523ddd`.
The existing node edit in `apps/studio-web/src/panels/ModelingFur.tsx` now exposes signed fade
between −1 and 1. No input mapping, bridge or save format changes. See `docs/modeling.md`
and `docs/agent-handoffs/modeling-fur-initial.md` for the model and capture procedure.

The external mirror passed npm run build with a chunk size warning. Earlier Studio suite failures
are recorded in `docs/handoff/studio-html5/modeling-fur.md` and were not rechecked. The four
focused native tests and Metal passed in `docs/evidence/modeling-fur-bear-mac.json`. Native
Studio walkthrough, browser and CI NOT RUN. Next verify loading the bear, fade on the muzzle,
undo, save and reopen in the Modeling panel. The recorded frames cover GLB rendering only.
