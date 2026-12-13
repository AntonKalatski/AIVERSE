# speech-synthesis (VOCE) — Stage S5 handoff, 2026-12-13

Owner: audio + UI (screen reader). Branch `claude/project-thread-56mb4r`. Tested commit `f372502ce8677137f34676384a856458358812f9`. S1–S4 are in main (S4 = #526).

## Done (S5: screen reader for the UI)
- `engine/ui/UiScreenReader.{h,cpp}`: `describeNode` (name, role word, value, state; RU / EN role words), `ScreenReader::describeElement` from RmlUi (aria-label, aria-labelledby, alt, title, placeholder, own text; aria-hidden; role from tag or `role`; checkbox / radio / range / select / text values, password never read), `update(context)` (focus moves interrupt, value changes of the same control queue, typing not echoed, hover on controls, aria-live polite / assertive with priming on enable), `announce`, `readAgain`, `readScreen`. Control code: out of GPU-twin scope (no marker, not a computational algorithm).
- `engine/ui/UiLayer`: owns the reader (`screenReader()`), updates it after `Context::Update`.
- Client: `apps/client/ScreenReaderInput.h` (own InputFlow context `Accessibility.ScreenReader`, priority 1000, chords Ctrl+Alt+R toggle, Ctrl+Alt+Space read again, Ctrl+Alt+A read screen; fed every event before UI capture). `GameClient::setupScreenReader` / `setScreenReader`: narrator = `SpeechPlayer::speak` as one speaker (voice `narrator` or default, priority 10), settings from `game.json` `accessibility`, `accessibility.cfg` in user data, `AIVERSE_SCREEN_READER`; UI language follows `applyLanguage`. Banks without `"speech"` get an empty one so a voice always exists. UI Lua `game.announce(text[, interrupt])`, `game.screenReader([on])`.
- Docs: `docs/speech.md` (Screen reader section with markup table), `docs/game-format.md` (`accessibility` block, speech note), `docs/scripting.md`. Roadmap `audio/screen-reader` → in-progress.

## Tests (real)
- `python3 tools/agents/evidence.py --id speech-synthesis-s5-ui-tests -- $BUILD_ROOT/aiverse_ui_viewport_tests`: screen reader 0 failures, embedded UI 0 failures (`docs/evidence/speech-synthesis-s5-ui-tests.json`): pure descriptions, silent while off, turn-on announcement, button / aria-label / aria-labelledby slider / checkbox / placeholder field, value change queued, typing not echoed, read again, polite and assertive live regions, quiet when unchanged, hover, read screen (aria-hidden skipped), RU role words, announce, off again.
- `python3 tools/agents/evidence.py --id speech-synthesis-s5-input-tests -- $BUILD_ROOT/aiverse_screen_reader_input_tests`: 8 passed (`docs/evidence/speech-synthesis-s5-input-tests.json`): R / Ctrl+R alone do nothing, Ctrl+Alt+R toggles once (no repeat), Ctrl+Alt+Space, Ctrl+Alt+A, focus loss releases modifiers, right-hand modifiers.
- `ctest -R "^speech|screen_reader_input|aiverse_ui_viewport_tests|vivid_face$"` passed. Client objects GameClient / GameClientInput / ClientScript / ClientUi compile.
- Not run: the client with a real menu and audio device (no audio device in the container), Mac / Android / web.

## Next
- Platform text-to-speech as an alternative narrator (VoiceOver / AVSpeechSynthesizer, Android TextToSpeech, Web Speech, SAPI) and an accessibility settings screen in the engine menu; then S6 external / SYNAPSE voices, S7 Studio / MCP / skill, S8 web demo.
