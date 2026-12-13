# LivePatch Stage 50 — LivePatch edits in a network match (handoff)

Branch: `claude/project-thread-c97vtr` (from main f4b9c000). Owner rule: docs/markup.md "4.1.0 scope" (an edit in a
multiplayer match reaches every client at one tick and applies identically, within lockstep and checksums).

## What changed
- `engine/sim`: `sameLiveCommand`; `Simulation::setNetworkLiveEdits` / `setLiveEditHold` / `liveEditsAllowed` /
  `agreedLiveEdits`; `applyAgreedLiveCommands` (relayed live commands run at the boundary and recorded);
  `boundaryLiveCommands`; the step skips live commands already run at the boundary.
- `engine/livepatch`: Object and Logic adapters check `liveEditsAllowed()`; `code:` refused with a command sink.
- `engine/net`: `Msg::LivePatchCommit` / `Msg::LivePatchApply` (`LivePatchMsg`); server `onLivePatchCommit`
  (pauser only, stop tick, nothing of it confirmed, idempotent by index, acknowledgement to the sender, relay,
  first input of the stop tick in `confirmNextTick`, resend on reconnect); client `commitLivePatch`, ack + resend,
  resume held until acknowledged (15 s fallback with `net.markup.patch_unsent`), stop held until relayed edits ran.
- `apps/client`: `netLiveEditHold`, `commitNetLivePatch` after Accept (`MarkupDebugHost::setPatchAccepted`) and
  before resume, notice on the other clients, `types` patch refused in a network match.

## Evidence (real runs, Linux x86_64)
- `aiverse_net_tests`: 427 checks, 1 failed (`transport_udp_survives_packet_loss` IPv6 leg: the container has no
  IPv6; unrelated). New `net_markup_live_edit_reaches_everyone_at_the_stop_tick` passed (both links drop while
  the pauser commits; resend, ack-held resume, apply at the stop tick, no desync, server replay re-simulates).
- All 14 `aiverse_livepatch_*_tests` passed.
- Live: `aiverse_server` + two `AiverseGame` (Vulkan/lavapipe) + Agent Bridge + scripted MCP agent: Kind Object
  spawn of five mushrooms on the pauser at tick 740; server "live patch at tick 740: 5 command(s)"; the other
  client showed the new count while paused; after Resume no desync. The first live run found the lost-commit bug
  (pauser link dropped during an 8.6 s software-render frame at Accept, the server never got the edit, desync);
  fixed by the acknowledgement/resend above, second run clean.

## Not run
Mac quick gate, Metal, phones, web; Logic live data (`rules`, `native:`, `lua:`) in a network match.

## Next
Mac/Android/web verification of the MARKUP 4.1 items through the coordinator.
