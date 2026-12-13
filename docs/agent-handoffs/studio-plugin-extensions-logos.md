# studio-plugin-extensions — cached plugin logos

Branch: claude/project-thread-yjy40b
Tested SHA: 7d8700fc2a9094623f97f16f4c0b642775e46584

## What changed
Mac re-check of main af94daa2 passed all Plugin Manager items; the one cosmetic note was that the logos are empty
in the first frame after start. manager.py now saves catalog logos on refresh (https, .svg/.png, at most 64 KB,
content checked) in `<plugin home>/.downloads/logos/` and status returns saved ones as data URLs.

## Tests (Linux container)
Evidence studio-plugin-extensions-logos-linux: manager test (cached_logo/logo_file cases), loader test, tsc,
test:dock. A real refresh against the live catalog saved the logos and the next status returned data URLs.
NOT RUN: Mac first-frame check.

## Next
Mac: open Plugin Manager twice; on the second start the logos show in the first frame. Then P2.
