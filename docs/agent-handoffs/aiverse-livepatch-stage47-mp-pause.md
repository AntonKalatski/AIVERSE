# LivePatch Stage 47 — MARKUP pause in a network match (handoff)

Branch `claude/project-thread-c97vtr`. Item 5 of the MARKUP 4.1.0 order (docs/markup.md "4.1.0 scope").

## What changed
- `engine/net/Protocol.{h,cpp}`: `Msg::MarkupPause` (client, `MarkupPauseMsg`) and `Msg::MatchPause` (server, `MatchPauseMsg`: paused, tick, by client/slot/name, orphaned). Appended: older peers ignore them.
- `engine/net/server/`: `Match` pause state; `onMarkupPause` (players only, first pause owns it, stop tick = horizon, orphaned pause can be taken over, resume only by the pauser or after take-over, clock re-based on resume); `matchUpdate` confirms up to the stop tick and freezes the clock there; `deadlineMs` while frozen; joiners and resumed clients get the pause state; `memberDropped` marks the pause orphaned.
- `engine/net/Rollback.h`: `setStopTick`, `stopTick`, `atStop`; `canStep` respects the stop tick.
- `engine/net/NetClient.{h,cpp}`: `MatchPaused` event, `requestMarkupPause`, `matchPause`, `pausedByMe`, `canResumePause`, `pauseReached`.
- `engine/net/NetText.h`, `engine/assets/lang/{en,ru}.json`: `net.markup.paused`, `net.markup.paused_orphaned`, `net.markup.resumed`.
- `apps/client/GameClient.h`, `apps/client/Lobby.cpp`: `markupCanControl`, `markupPaused`, `setMarkupPaused`, `markupPauseAsync`, `markupNetKeepAlive`, the on-screen notice kept until resume.
- `apps/client/MarkupDebugHost.h`: asynchronous pause (`setPauseAsync`, waits up to 10 s, cancel on close); `apps/client/main.cpp` binds the markup authority and keeps the network alive while MARKUP holds the frame.
- `tests/net_tests.cpp`: `net_markup_pause_stops_everyone_at_one_tick`, translation check of the new key.
- Docs: docs/markup.md "Multiplayer", docs/lockstep.md "MARKUP pause", docs/livepatch.md Stage 47.

## Evidence (real runs, Linux Debug, deterministic numeric mode)
- `aiverse_net_tests`: 394 checks, 1 failed — `transport_udp_survives_packet_loss` on its IPv6 `[::1]` leg; this container has no IPv6 (`/proc/net/if_inet6` empty), unrelated to this change. The new test passes (26 checks): equal stop tick and checksum on both clients, refused resume by the other player, resume by the pauser, orphaned take-over and resume, match ends without desync, server replay re-simulates.
- Live: `aiverse_server` + two `AiverseGame` clients (Vulkan/lavapipe, 640x400) in the 1v1 queue. Anna's MARKUP paused both at tick 513 with the Russian notice on both screens; 15 s held without disconnect; Boris opened/closed MARKUP, match stayed paused; Anna closed MARKUP, both continued. Frame: project files `markup-livepatch/17-mp-pause.png`. Single-player MARKUP pause/resume rechecked on demos/client-command-controls.
- `-DNDEBUG` syntax check of `apps/client/Lobby.cpp` and `apps/client/main.cpp`: no errors.
- Not run: Mac, phones, web.

## Next
Item 6: "new game from an empty project" end-to-end check on pause. LivePatch edits in a network match remain refused (command sink); a lockstep-wide patch is future work.
