# speech-synthesis (VOCE) — Stage S7 handoff (Studio, MCP, skill), 2026-12-14

Owner: audio + editor. Branch `claude/project-thread-56mb4r` (main frozen until the v4.1.0 tag: land after the freeze). Tested commit `9b538b84e5b6513454ed1afb7079b0d3674ab0de`.

## Done
- `apps/editor/core/SpeechOps.{h,cpp}` (registered in Workspace, CMake): `speech_voices`, `speech_preview`, `speech_voice_set`, `speech_lines`, `speech_bake`. Preview and voice_set load the bank into a silent AudioEngine + SpeechPlayer with a project reader (same loader as the client). Lines / bake call `tools/speech/bake_lines.py --json` (new flag; one implementation of line collection and keys).
- Studio panel `speech` (`apps/studio-web/src/panels/SpeechPanel.{tsx,css}`): voice picker, preset base, sliders in `speech::validate` ranges, language, whisper / robot / vary, baked folder, Speak with waveform + word spans + viseme strip + phonemes, Save / Delete, baked lines with Bake missing. Registered in nestedDock (on demand, dock-right), windowGroups (gameplay), workspaces (logic), renderer, StudioTools.h op allowlist.
- Skill `skills/ui/aiverse-speech/SKILL.md` + catalog entry (`tools/skills/catalog.py`, regenerated `skills/catalog.json`). Manifest integrations filled; `check_feature.py` 0 errors.

## Tests (real)
- `ctest -R speech_mcp` passed (evidence `docs/evidence/speech-synthesis-s7-mcp.json`): voices, validation refusals, synth / inline / baked previews, bake with a fake provider (one refused line), statuses, delete.
- Studio web: `tsc --noEmit` clean, `vite build` ok, `npm run test:dock` 96/96, `tools/studio` unittest 77 OK.
- Panel screenshot with real op results (panel mounted in a scratch page, studio.op forwarded to aiversemcp on a game with Piper-baked lines): project files speech-synthesis/s7/studio-speech-panel.png.
- NOT RUN: native Studio (macOS WKWebView / Linux host) with the panel; Windows quoting of the bake command.

## Next
- S8 web demo, devlog, roadmap, site; land after the v4.1.0 freeze. On-device neural voice after SYNAPSE N8.
