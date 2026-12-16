# Development log (website "Ход разработки")

The site (`site/`, published to GitHub Pages from the `gh-pages` branch) includes these data-driven sections:

- **devlog page** — `devlog.html`, one card per entry in `docs/devlog/entries/*.json`, filterable by system;
- **"Кадр движка" on the main page** — `frames[0]` in `docs/devlog/showcase.json`;
- **"Системы движка" on the main page** — flagships and core systems in `docs/devlog/systems.json`.
  Each core system sets `group` to world, simulation, graphics, interaction, network, studio or delivery.
  The home page counts systems with pages and builds topic links from those groups. Optional
  `relatedEntries` lists existing post IDs for a system page and its diary. This keeps the original
  post URL, topic, release and gallery entry intact. New posts use the system ID directly.
  Set an older roadmap item's `displaySystem` to its new system ID to show it there on the website
  without changing its feature policy owner. An item appears once in roadmap and release counts.

Entries about topics that are not flagship systems (Studio, builds, networking, meta, gameplay,
render, world, ECS, agent tools) appear in the same development log, `devlog.html`, filterable by system. Their
`media` may be empty; flagship entries need at least one frame.

Every system also has its own diary page, `devblog-<system>.html`: all its entries, newest first,
fully expanded with every screenshot. Each successfully finished stage gets an entry with real
frames; failed or partial attempts and build/test chatter stay in handoffs (AGENTS.md has the rules).

Agents add entries themselves, in their own branch, in the same change as the feature
(AGENTS.md "Ход разработки на сайте"; skill `skills/workflow/aiverse-devlog`). After integration, the MAIN integrator runs `python3 tools/site/build.py publish` from the verified main revision.

## Entry: `docs/devlog/entries/<id>.json`

```json
{
  "id": "2026-11-21-render-sss-backlit-thickness",
  "date": "2026-11-21",
  "system": "render",
  "title": "Подповерхностное рассеяние: просвет с учётом толщины",
  "summary": "One or two sentences (≤280 chars): what became possible.",
  "body": ["Paragraph: how it works and where it lives.", "…"],
  "status": "done | in-progress | experimental",
  "verified": "What was actually run: tests, platforms, captures.",
  "limits": "What is not verified or not supported (null if nothing).",
  "branch": "feature/…",
  "commit": "short SHA or null",
  "media": [{ "src": "docs/devlog/media/<id>/01.jpg", "caption": "What the frame shows" }],
  "links": [{ "title": "Light baking", "href": "docs/lightbake.md" }],
  "author": "agent or area id"
}
```

- `id` = `<date>-<system>-<slug>` (lowercase latin), file name = `<id>.json`.
- `system` is an id from `systems.json`. A new engine system gets a new line there (with its doc).
- Text is Russian with English twins (`…En`, see Languages). Code identifiers stay as they are.
- `media`: 1–4 shown per card; repository-relative paths. New screenshots go to
  `docs/devlog/media/<id>/`; existing ones (handoff assets, benchmarks) are referenced, not copied.
  PNG/JPG/WebP/GIF ≤ 3 MB, MP4/WebM ≤ 15 MB, a caption for every file.
- `links` point to repository files (rendered as GitHub links) or `https://` URLs.

## Showcase: `docs/devlog/showcase.json`

The main page shows `frames[0]` full-width as "Кадр движка". `approved` is `true` only after
the user approved the frame; agents never edit `frames` and never set `approved`. An agent
proposes a frame by adding it to `candidates` (`"approved": false`) and telling the user.
A frame: a real engine render, landscape, ≥ 1600 px wide, no editor UI or debug overlays,
PNG/JPG ≤ 6 MB, with `title`, `caption`, `system`, `date`, optional `entry` (devlog id).

## Flagship systems: `docs/devlog/systems.json`

Systems with `"flagship": true` are cards in "Системы движка" on the main page, in file order:
`tagline`, `essence` (what the system is), `where` (`main` or `branch`), `cover` and `coverBrief`.
`cover` is one real frame that shows the essence of the system (landscape, ≥ 1280 px,
PNG/JPG ≤ 6 MB, `caption`, `approved`). Without a cover the card shows the system name.
Each flagship system also has its own page (`system-<id>.html`) and feeds the shared roadmap
(`roadmap.html`): `article` (repository doc or `https://` link about its development), `started`
(date of its first commit), `includes` (`[{"name", "text"}]` — parts of the system), `enables`
(what a game can do with it) and `roadmap` items `{"status", "title", "text"?, "date"|"target"}`:
`done` needs `date` (YYYY-MM-DD, when it landed), `in-progress`/`planned` take `target` (YYYY-MM,
a release version such as `4.1.0`, see Releases below) or `null` — shown as "срок не назначен". Targets come from the user or the system's docs, never guessed.
Keep dated deliveries intact when verification is still outstanding. Give the
verification work a separate roadmap ID and set `acceptanceOf` to the delivery ID
in the same owning system. Use `partOf` for a distinct work item under a larger
initiative. In both cases retain the parent's `displaySystem` and give each
manifest a unique link to its own work item in `docs/agents/feature-policy.json`.
Keep the shipped version on the delivery and the release target on the initiative.
Describe the remaining work in both languages and update the description as checks
land. Require the manifest checks and evidence before closing a verification item.
The website shows two entries per column and expands longer lists in place.

Core systems (`"core": true`) may have the same optional `roadmap`; with one they get the roadmap
section on their page and a row on `roadmap.html`. Publishing: `python3 tools/site/build.py publish`
after pushing `main` (skills/workflow/aiverse-site-publish).
An `includes` item can grow into a mini-article: give it a slug `id`, write
`docs/devlog/features/<system>/<id>.md` (English twin `<id>.en.md`; long text, `##` sections,
tables, code, images by paths relative to the file) and/or a `media` list (`[{src, caption, captionEn}]`).
The card then links to `system-<system>-<id>.html` and shows the first media as its thumbnail;
with no article the page is a captioned gallery. `check` validates slugs, files, sizes and captions.
`coverBrief` says what the frame must show; the owning agent renders it and, if it has no cover
yet, may set `cover` with `"approved": false`. Replacing an existing cover needs the user.

## Gallery: `gallery.html`

"Галерея: скрины из хода разработки" collects every still frame of every devlog entry, newest first,
with a filter by system and links back to the entry. It is built from the entries: nothing to edit.

## Releases: `docs/devlog/releases.json`

`releases.html` lists engine releases newest first. Each entry: `version`, `tag` (the git tag of the
GitHub release), `date` (YYYY-MM-DD), `commit` (hex SHA of the tag), `title`, `summary`,
`highlights` (`[{"title", "text", "media"?}]`, may be empty), optional `verified` — each text field with its
`En` twin. A highlight about something visible carries `media: [{"src", "caption", "captionEn"}]`: a real
frame already in the repository (usually from that system's devlog entry), shown on top of the card. The integrator adds the entry when a release is tagged (AGENTS.md §8).

Download buttons are not stored here: the page reads `builds.index` (the `index.json` of the
`builds` branch written by `tools/release/publish_builds.py`) in the browser and attaches each
package to the release with the same `version`. Packages without a release appear under
"Intermediate builds"; a release without packages shows a link to the `builds` branch.
"In the next release" lists devlog entries dated after the latest release, so it needs no edits.

Future releases. Above the released versions the page shows one card per upcoming release: the next tag
(`next.version`) and every version in the optional `later` list, e.g.
`"later": [{"version": "4.2.0", "summary": "…", "summaryEn": "…"}]` (versions after `next`, in order;
`summary` with its language twins is optional). A card lists "What goes in": every roadmap item in
`systems.json` whose `target` is that version (`"target": "4.1.0"`), done ones first, then in progress and
planned. The next-release card also keeps the devlog entries already in `main`. A `later` version shows up
once it has a summary or at least one roadmap item; `build.py check` rejects a release `target` that is not
released, `next.version` or in `later`. So when it is known what goes into a release, give those roadmap
items its version as `target`, and add the version to `later` if it is after the next one.

`next.version` is the planned number of the next tag. Each flagship system in `systems.json` has
`release`: the version it shipped in (a version in `releases`) or `next.version` for systems already
in `main` but not tagged. Cards and system pages show "since 2.0.0" / "coming in 3.1.0"; a system on
a branch (`where: branch`, no `release`) shows "in development". When the release is tagged, move
it from `next` into `releases` and set the next planned number (the first `later` version, removed from
`later`); new systems merged into `main` get
`release` = `next.version`. `build.py check` rejects a `release` that is neither.

## Languages

The site is English at the root and Russian under `ru/` (old `en/` links redirect to the root) (switch in the header). Every text field
has an English twin with the `En` suffix; fill both, or the English page falls back to Russian:

- entries: `titleEn`, `summaryEn`, `bodyEn`, `verifiedEn`, `limitsEn`, `media[].captionEn`;
- `systems.json`: `nameEn`, `taglineEn`, `essenceEn`, `enablesEn`, `coverBriefEn`,
  `cover.captionEn`, `includes[].nameEn/textEn`, `roadmap[].titleEn/textEn`;
- `showcase.json`: `titleEn`, `captionEn`.

Interface strings (navigation, labels, statuses) live in `site/i18n/ru.json` and `site/i18n/en.json`;
page chrome comes from `site/_layout.html`. The hand-written main and devlog pages exist twice:
`site/index.html`, `site/devlog.html` and `site/ru/index.html`, `site/ru/devlog.html` — change both.

## Documentation pages

"Документация" (`docs.html`, `docs-<id>.html`) renders repository Markdown files listed in
`site/docs.json`: `sections[] → {title, titleEn, pages[] → {id, source, title, titleEn, lead, leadEn}}`. Relative
links to other listed docs become site links, other repository links go to GitHub, images to
raw.githubusercontent. Docs are written in one language; the other page says so. A flagship
system whose `article` is listed links to its docs page. `build.py check` fails on a missing `source`.

## Website appearance

The control beside the language menu selects the system preference (default), light or dark.
The browser stores explicit choices under `aiverse.site.theme`. Switching back to system
removes the key. Without storage the choice applies to the current page.
The builder inlines `site/theme.js` before stylesheets on static and generated pages.
Use `--text` for foregrounds on themed surfaces and `--ink` for fixed dark backgrounds
and text on peach. Keep original media and brand samples unchanged.

## Live lists: `docs/devlog/live/`

Pages are baked at publish time (first paint, search engines, offline fallback). In the browser,
`site/live.js` then reads `docs/devlog/live/site.json` (roadmaps, next-release data, the index of every entry
with the SHA-256 of each day file) from `main` on raw.githubusercontent.com (CORS, gzip, ETag, 5-minute
cache). When its SHA-256 differs from what the page was baked from, it re-renders "Next release",
the roadmap page, the roadmap lines on the main page and the devlog. Texts use the same language
fallback as the build (own suffix, then `En`, then Russian); frames of entries newer than the last
publish load from `main`. Any failure keeps the baked page; `?live=0` turns it off.

The devlog page loads by pages: `devlog.json` is only the index (id, date, system, status, title),
full entries are in one file per day (`devlog/<YYYY-MM-DD>.json` per language on the site,
`docs/devlog/live/entries/<YYYY-MM-DD>.json` in main). The page shows 20 entries, then 20 more with
"Show more" or when scrolled near the end; search loads every day, an `#<entry-id>` link loads as far
as that entry. From `main` it reads only the days whose hash differs from the publish.

The files are generated by `build.py feed`, one line per entry and per system; `check` fails while
they are stale, hold broken JSON or a file the feed does not produce (`feed` removes those). On a
merge conflict, run `feed` again. `node tests/site_live_parity.mjs build/site`
checks that the browser renders exactly what the build bakes, in all languages.

The `Site` workflow (`.github/workflows/site.yml`) checks PRs and publishes the whole site on every
push to `main` that touches site sources.

## Commands

```sh
python3 tools/site/build.py add --system render --title "…" --media path/to/shot.png
python3 tools/site/build.py feed             # regenerate docs/devlog/live/ after editing site data
python3 tools/site/build.py check            # required before commit
python3 tools/site/build.py build            # → build/site (EN at the root, RU in build/site/ru)
python3 -m http.server -d build/site 8000
```

Never edit `gh-pages` by hand and never commit `build/site`.

Open task for system frames: [cover-scenes.md](cover-scenes.md).
