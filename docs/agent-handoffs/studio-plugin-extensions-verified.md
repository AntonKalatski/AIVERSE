# studio-plugin-extensions — verified author and Mac review fixes

Branch: claude/project-thread-yjy40b
Tested SHA: a9a1fb69f606361bbeb83b378791d7cf1b86aacb

## What changed
- Verified author: tools/studio-plugins/verified-authors.json (chromealex by default, copied next to manager.py by
  apps/studio-native/CMakeLists.txt); manager.py derives the author from the repository URL owner and marks it
  verified when listed and the build downloads from that account or AIVERSE-PACKAGES. Status: author, authorName,
  verified. Plugin Manager shows a check in the list and on the page, the author line, search by author, and the
  full-access confirmation names the verified author.
- Mac review (main 52883d6b): Remove/Disable blocked in advance when another plugin needs this one; errors and
  confirmations cleared on navigation; state.json pruned on remove/install; progress has a `connect` phase, 64 KB
  read1 pieces, 0.1 s reports, 200 ms polling.
- Tests: manager test (author_of cases, slow-link progress with a fake response, state clean after removals),
  loader test (connect phase), pluginCatalog.test.mjs (blockers, author search).

## Tests (Linux container)
`python3 tests/studio_plugin_manager.py && tests/studio_plugins/run_standalone.sh && cd apps/studio-web && npx tsc --noEmit && npm run test:dock`
(evidence studio-plugin-extensions-verified-linux). Also vite build; visual check in Chromium (verified marks,
blocked Remove/Disable on Medical while Hospital is installed).
NOT RUN: Mac. The progress stuck at 0% on Mac was not reproduced on Linux (a 7.6 MB Medical download takes ~0.6 s
here); the Mac thread should re-check on a throttled link and watch `<plugin home>/.downloads/progress.json`.
The leftover `permissions.medical-sdk` was not reproduced either; pruning now heals it.

## Next
Mac re-check of progress, removal state and the verified marks. Then P2.
