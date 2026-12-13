# Server Docker image builds again

Base: main at 14717cb133. Branch `fix/server-dockerfile-templates`, code commit dbc45fb3b1 (`apps/server/Dockerfile`).

## Problem

`apps/server/Dockerfile` ended with `COPY templates /srv/aiverse/templates`. The `templates/` folder left the repository when the sample games moved to the package catalog (packages-catalog handoff, 2026-11-22), so the documented command stops:

```
docker build -f apps/server/Dockerfile -t aiverse-server .
ERROR: failed to solve: failed to compute cache key: ... "/templates": not found
```

While testing the fix a second problem showed up: the package installer unpacks through `tempfile.mkdtemp` (`tools/pkg/aiverse_pkg.py:289`), so the installed game folders are `drwx------ root`, and the server, which runs as `aiverse`, cannot read them.

## Change

- Build stage: `python3` and `ca-certificates`; `python3 tools/pkg/fetch_templates.py --out /opt/aiverse-templates --only skirmish,mushrooms`, then `chmod -R a+rX`.
- CMake gets `-DAIVERSE_TEMPLATES_DIR=/opt/aiverse-templates`, so configure finds the games and does not fetch again.
- Final stage: `COPY --from=build /opt/aiverse-templates /srv/aiverse/templates`.
- `server.json` unchanged: `templates/skirmish` and `templates/mushrooms` are relative to `WORKDIR /srv/aiverse`; the game ids `com.aiverse.ironandgold` and `com.aiverse.mushroomclash` match the installed `game.json` files.

## Tests

Local Docker Desktop, Linux containers (for the local run only, `CMAKE_BUILD_PARALLEL_LEVEL=8` was added to limit memory; it is not in the file):

- main: `docker build` fails at `COPY templates` (`"/templates": not found`).
- this branch: image builds (`[235/235] Linking CXX executable aiverse_server`, image 141 MB); `docker run` prints `AIVERSE server: udp 27015, websocket 27016, 5 queue(s), replays in data/replays`; a WebSocket upgrade request to port 27016 gets `101`; `/srv/aiverse/templates/{skirmish,mushrooms}` are `drwxr-xr-x`, `game.json` readable as user `aiverse`, packages `skirmish@1.0.0` and `mushrooms@1.0.0`.

## Not run

A full match through the container (re-simulation of a disputed match on the game data). No CI job builds the image.

## Next step

Review.
