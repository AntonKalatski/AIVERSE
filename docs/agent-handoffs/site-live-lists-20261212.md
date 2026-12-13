# Site: live lists from main + Site workflow (2026-12-12)

Branch `claude/project-thread-x1qtpc`, tested merge commit `f12ff5253` (main 694d6a939 merged in).

## What changed
- `tools/site/build.py feed` writes `docs/devlog/live/site.json` (systems with names and roadmaps,
  next/latest release, ids shipped in the latest tag, entry titles) and `entries.json` (full public
  entries, all language fields, no author/branch). One line per system/entry. `check` fails while they
  are stale or contain private paths/internal notes. `shipped` falls back to the committed value when
  the release tag is not available locally.
- `site/live.js`: reads both files from raw.githubusercontent.com/…/main (CORS, gzip, ETag, 5-min
  cache), compares SHA-256 with the hash baked into the page and re-renders `section.rel-next`
  (releases), `.live-roadmap` (roadmap.html), `#roadmap` (main page lines) and, through
  `AIV_LIVE_ENTRIES`, the devlog feed. Markup mirrors render.py; Python `round`/`%.2f` halves are
  reproduced. Media not in the published set load from raw main. Failure or `?live=0` keeps baked.
- ROADMAP_JS uses event delegation and exposes `aivRoadmapFilter` so filters work after re-render.
- `.github/workflows/site.yml` (copy of `tools/site/site-workflow.yml`): PR = check + build; push to
  main = `build.py publish` (fetch-depth 0 for release tags; a run overtaken by a newer push exits 0).
- Docs: docs/devlog/README.md, skills aiverse-site-publish / aiverse-devlog, release-site contract,
  AGENTS.md site rule (feed + workflow, manual publish only on failure).

## Evidence
`docs/evidence/site-live-lists-20261212b.json` (re-run on 7402ee922 after the roadmap item and a fresh main merge): `build.py check` 0 errors, build 9 languages /
765 pages, `node tests/site_live_parity.mjs` 38/38 ok in headless Chromium (Linux):
re-render == baked for index/roadmap/releases × 9 languages, devlog × 9 languages, unchanged feed not
re-rendered, a new entry in main appears in releases + devlog (media from raw main), 503 keeps baked.

## Limits / next
- Safari, Firefox, real raw.githubusercontent.com from the published site: NOT RUN before merge.
- System pages, gallery, system blogs still change only on publish (now done by the workflow).
- Videos of not-yet-published entries come from raw with a generic content type; may not play.
- Next: squash into main, confirm the first `Site` workflow run and pages-build-deployment, open the
  live site and check the lists.

## Landed (2026-12-12)
- Squashed into main as `4513f477e`. `build.py publish` from main `22cf3f39e` pushed gh-pages
  `207de0f33` (the first `Site` workflow run sat in the runner queue for 10+ minutes, so published by hand).
- Published `ru/releases.html` carries the SHA-256 of both feed files; they equal raw main. Headless
  Chromium with the published `live.js`/`devlog.js` against real raw main (hash zeroed to force a
  re-render): `site.json` and `entries.json` 200, next release re-rendered (12 items), devlog 182 entries.
- Roadmap item `build/site-live-lists` set to done in a follow-up commit; that change itself reaches the
  site through the live feed.
- Not checked: the Site workflow's own publish run, Safari/Firefox.
