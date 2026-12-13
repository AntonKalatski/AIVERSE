# studio-collab — fix: same-size project file saves inside one mtime tick (Mac gate race)

Branch: claude/project-thread-67xo7i. Code commit: a9fb3984.

Why: the Mac quick gate saw `collab_studio_tests` fail once when run in parallel with other tests
(`tests/collab/collab_studio_map_tests.cpp`, material merge check: host file name "Granite", roughness 0.3);
it passed 3 of 3 alone. The host's edit (roughness 0.8 -> 0.3) keeps the file size. Polling compared only
size + mtime, so a rewrite that kept the mtime (coarse timestamps, or a write within the same tick as the
previous stamp) was never seen and the host's field was not sent.

What:
- `apps/editor/core/MapCollabFiles.h/.cpp`: `Stamp` keeps an FNV-1a content hash (filled by `scan` and by
  `apply`'s own writes) and a `racy` flag (mtime less than 3 s old when stamped). `changedOnDisk` re-reads and
  re-hashes only racy stamps when size and mtime match, and clears the flag once the mtime is old enough.
- Test: unit check for a same-size rewrite with the mtime restored; the two-Studio files test saves like Studio
  (temp file + rename), waits up to 20 s per step (returns as soon as the condition holds) and prints both
  files when the merge check fails; all spins in the file raised to 20 s.
- `docs/collab.md`: polling sentence updated.

Tests (real, Linux x86_64): docs/evidence/studio-collab-racy-studio-linux.json (exit 0, on a9fb3984).
By hand, not recorded as evidence: 36 runs (3 rounds of 12 in parallel) next to 8 busy-loop CPU hogs, 0 failures.
Not run: Mac quick gate on the merged tree (requested through the coordinator).

Next: Mac gate rerun of collab_studio_tests in the parallel gate; C9 devlog/site.
