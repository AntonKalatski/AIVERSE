# CI on main stable — stage 10 (2026-12-14)

- Stage commit: e8af28b70c11061bf667f61d3a769e8b6249e745 (branch claude/fps-survival-determinism-1797208485)
- Determinism job: fps_survival checksums differed on every platform and run to run on one machine.
  Found with a per-tick checksum log + sectioned hash (local, not committed): first divergence tick 5851,
  section actor loot; crate items 203/209 spawned with garbage ammo/reserve. Cause: ActorLastStanding crate
  spawn treated gear (200+) as a weapon and indexed config_.weapons out of bounds. Fixed: gear durability.
- Evidence (Linux x64 gcc Release, aiverse_headless): seeds 1, 3, 7 each run twice concurrently -> identical
  checksums (seed 1 before: 13386707250341269720 vs 17026392912713774096).
- Also: aiversebuild pod install retries over HTTP/1.1 (Typhoeus shim via RUBYOPT), verified with ruby+typhoeus.
- Not run: cross-platform comparison (CI determinism job), Mac pod install.
