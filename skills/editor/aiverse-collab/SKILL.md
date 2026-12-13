---
name: aiverse-collab
description: Work in a collaborative Studio session (several people and agents editing one map at once) through the collab_* MCP tools; host, join, presence, own undo.
---

# AIVERSE collaborative editing (COLLAB) — agent recipe

Design and rules: `docs/collab.md`. Core: `engine/collab` (`AIVERSE::collab`); Studio map binding:
`apps/editor/core/MapCollabSession.h`.

## What it does
One Studio hosts a session over the LAN (WebSocket, port 47390, frames sealed with the invite key); other
Studios join with the invite `aiverse-collab:1:ws://<host>:<port>#<key>`. Edits merge by object, by field
and by 32x32 terrain tile; the later write to the same field wins; Ctrl+Z (`studio.undo`) is per author.

## Tools (linked Studio only)
- `collab_status` — link state, participants (name, colour, kind, cursor, selection, status), recent changes
  with authors, `invite` when hosting. Read it before large edits to see who works where.
- `collab_host {address?, port?, loopbackOnly?, relay?}` — host the open map (`relay`: host:port of the
  developer's own `aiverse_collab_relay` for sessions over the internet); give the returned `invite` to the people
  who should join (it carries the session key: share it only with them).
- `collab_join {invite}` — join; the linked Studio's map is replaced by the session map.
- `collab_presence {name, status, cursor?, lease?}` — say what you are doing ("Placing 40 trees
  along the river"); put the ids you are about to change in `lease` so people avoid them. Your selection and
  Scene camera are published by Studio itself (select with the Studio selection tools); everyone sees them as
  coloured boxes and a camera marker in Scene and as dots in Hierarchy.
- `collab_undo` / `collab_redo` — undo only your own last edit; `skipped` counts paths someone else changed since.
- `collab_leave`.

## Rules for agents
1. In a session every map tool you call (entity, terrain, region ops) goes out as YOUR change, labelled with
   the tool and your name. Do not call `undo`-style map history tools; use `collab_undo`.
2. Set `collab_presence` before a long batch and clear the status after it.
3. Opening another map or project is refused while in a session (`collab_leave` first): the map is shared.
4. Prefer many small edits to one whole-map rewrite: small edits merge, a rewrite of the same fields wins over
   other people's work.
5. Never paste the invite into logs, commits or public channels.
6. JSON assets under `content/` (materials, graphs, data) are shared and merge per field: edit them with the
   normal tools. Binary assets (models, textures, audio) are not sent: put their paths in `lease` before
   changing them and tell the person to share them through version control.
7. A browser Studio (HTML5, no native host) can join but never host: it edits entities in Hierarchy / Inspector,
   not terrain tiles or files, and has no camera. To let a browser on an HTTPS page join, the relay must be behind
   TLS and the person types `relay+wss://<host>[/<path>]/<room>` in the panel's Address field (docs/collab.md, C10).
