# Motion Director — stage G7 handoff (2026-12-13): AI and external motion providers

Branch `claude/project-thread-jxw6nw`. Area file: `docs/agents/motionweave.md` (Motion Director, "AI and external providers").

## What landed
- `engine/animation/director/ExternalMotionProvider.h` — manifest parser (reserved `director.`/`neural.` ids, argv
  command, capabilities, clamped timeout), request builder (`aiverse.motion/1`: sequence document, skeleton nodes and
  clip names, roles, providerParams) and `ExternalMotionProvider` with an injected process runner.
- `ClipBake.h` `clipFromAuthoringJson` (strict: unknown nodes, non-increasing times, wrong value sizes, non-finite
  values are errors).
- `StubMotionProvider::audit` — measures any provider's clip against effector keys, key poses and root path.
- `apps/editor/core/MotionDirectorOps.cpp` — registers `neural.locomotion` (links `aiverse_neural_motion`), loads
  external manifests from the user's provider home only (safe mode: none), runner via `shellOpen` + watchdog,
  `providerParams.model` resolved inside the project, host audit of every non-stub clip (`audited` in the result),
  `motion_providers {reload}` with `external` and `externalErrors`.
- Example external provider `examples/animation/motion-provider/` (stdlib Python: walks the root path at the timing
  keys, sways the spine, ignores targets on purpose so the audit shows them as missed).
- Studio panel: Rescan, capability and external badges, neural model/speed fields, JSON parameter box, audit note;
  model helpers `parseProviderParams` / `setProviderParam` with Node tests.

## Tests actually run (Linux container, build flag ON)
- `animation_motion_director_external` (new): PASS — manifests, clip JSON round trip, adapter request contents,
  audit of a good and a lazy provider, provider error / invalid JSON / process failure.
- `animation_motion_director_ops` (extended): PASS — providers list incl. neural, external example run through a
  real process from a temp provider home, broken manifest reported, safe mode, project manifests ignored, audit
  reports the ignored target, root path met, escaping neural model path refused.
- core/stub tests PASS; Studio `npm run typecheck`, `npm run test:web`, `npm run build` PASS.
- Not run: Windows runner path (cmd.exe quoting), Mac gate.

## Next
G5 drag gizmos via InputFlow; flag ON for 4.1.0.
