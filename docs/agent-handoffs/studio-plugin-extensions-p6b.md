# studio-plugin-extensions — P6b per-plugin build signatures

Branch: claude/project-thread-yjy40b
Tested SHA: 5b53fe150567b193abdc46ba1598ba945a00e834

## Why
User's decision (2026-12-12): keep signatures in each plugin's folder of AIVERSE-PACKAGES instead of signing the whole
index.json, because catalog CI regenerates the index and would break a signature over its bytes.

## What changed
- tools/studio-plugins/manager.py: catalog keys, index.json.sig fetch/cache and the `signature` state removed.
  full_access_allowed(entry): with any author key listed, a trusted/native package needs this machine's build signed
  by its verified author (repository owner). Install refuses archive permissions the catalog entry does not list.
  Status: `signing` = keys listed; per plugin `signed`.
- tools/studio-plugins/sign.py: `builds INDEX AUTHOR --into DIR` writes DIR/<id>/signatures.json (one per version and
  target); `apply INDEX DIR` copies matching signatures (version, target, sha256, size) into the index; `index` gone.
- tools/studio-plugins/verified-authors.json schema 3 (authors only; no keys yet).
- Plugin Manager: footer no longer shows catalog signature; plugin page "Signed by the author"; consent warns when
  signing is on and the build is unsigned.
- Docs: plugin-extensions.md P6/P6b section, plugin-manager.md, devlog entry updated.

## Tests (Linux container)
Evidence studio-plugin-extensions-p6b-linux (exit 0): RFC 8032 vectors, manager test (no keys; unsigned and
foreign-key refusal; signatures survive index regeneration; stale not applied; hidden permissions refused; keygen),
loader, frame policy, op calls, tsc, test:dock 79/79. CLI smoke of keygen/builds --into/apply. NOT RUN: Mac.

## Next
When AIVERSE-PACKAGES is attached: PR adding `sign.py apply` (or an equivalent step) to its index generation, and the
user signs builds with `builds index.json chromealex --into <catalog dir> --key <author key>`. Only after signatures
are in the published index: add the author key 25o7Y+je0zndX/HVXYGWbVQVfYM9UdslDPuKSYn/QE8= (confirm with the user's
`sign.py public` output) to verified-authors.json.
