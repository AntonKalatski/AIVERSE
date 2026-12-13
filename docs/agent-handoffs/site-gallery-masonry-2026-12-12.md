# Site gallery: masonry of frames (2026-12-12)

Stage commit: `b079eb6c` on `claude/project-thread-06n9j9`.

User asked to replace the card grid in `gallery.html` with a flow of differently sized frames and chose
the column (masonry) variant over justified rows.

Changed:
- `tools/site/build.py`: devlog media get `w`/`h` from `image_size()` (PNG/JPEG header).
- `tools/site/render.py`: `gallery_page` emits `--r` aspect ratio, `width`/`height`, lazy/async images and
  its own viewer `#gal-lb`; `GALLERY_JS` lays frames into the shortest of 2–5 columns in order and drives the
  viewer (prev/next, arrows, swipe, Esc, focus trap); `FEATURE_JS` no longer binds gallery links.
- `site/style.css`: `.gal-*` masonry, hover/focus captions, viewer, phone and reduced-motion rules.
- `site/i18n/*.json` (all nine): `galPrev`, `galNext`, `galClose`, `galOpenEntry`, new `galLead`.

Evidence (real runs): `build.py check` 0 errors; `build.py build` 9 languages, 765 pages. Playwright on the
built `ru/gallery.html`: 4 columns at 1440 px with the four newest frames on top, 2 columns at 390 px,
viewer opens, ArrowRight gives "2 / 365", Esc closes, VIVID filter leaves 70 frames, no console errors;
with JavaScript off the frames flow in CSS columns.

Not done: no thumbnails (build.py is stdlib only), frames load at full size lazily. No devlog entry:
the gallery shows engine frames, a site screenshot there would be noise.

Next: none for this change.
