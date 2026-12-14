# Using AIVERSE from another project

For an agent (or a person) whose workspace is **not** the AIVERSE repository: an empty project that should use
AIVERSE as its engine. Read this page completely before the first edit. It is short on purpose; it routes you to the
few files that apply. Issue #483.

## 1. First action

There is no CLI, MCP server or engine checkout yet? Get the engine first, then check it:

```bash
# a full checkout at a pinned revision, inside your project (not a sparse checkout: skills, docs and tools are needed)
git clone https://github.com/chromealex/AIVERSE.git third_party/aiverse
git -C third_party/aiverse checkout <release tag or commit>          # pin it; record it in your project
python3 third_party/aiverse/tools/agents/consumer_check.py --engine third_party/aiverse --target web
```

`consumer_check.py` reports missing instruction files, a revision that differs from the one you pinned, the
toolchain for your target, and the exact command that fixes each problem. Use any engine location you like
(`$AIVERSE_ROOT`); never scan neighbouring repositories and never write absolute machine paths into your project.

Then copy [the project AGENTS.md template](templates/project-AGENTS.md) into your project (merge it into an
existing AGENTS.md / CLAUDE.md, do not overwrite the project's own rules) and fill in the engine location and
revision.

## 2. Which rules apply to you

| You are | Read | Not required |
|---|---|---|
| **Using the engine** (a game, demo or app on a released or pinned engine) | this page, the skills that intent search returns, the docs they link | engine feature manifests, stage handoffs, the Mac quick gate |
| **Changing engine source** (a fix or feature inside `third_party/aiverse`) | the engine's [AGENTS.md](../../AGENTS.md) completely, then its contract routing table | — |

Rules that hold in both cases, because the engine is built around them:

- **Reuse before writing.** Find the existing feature (section 3) before writing a shader, a pass or a system. A
  second AO, shadow or reflection pass on top of PRISMA darkens or lights the same pixels twice.
- **InputFlow for every control.** Camera movement, look, picking: bind actions through InputFlow
  ([docs/enhanced-input.md](../enhanced-input.md)); DOM or platform events only capture and forward input.
- **ECS only**: data in components, logic in systems, no game objects or object hierarchies; deterministic ticks; scene objects are entities.
- If you need an engine change, you are now in the second row: make it as an engine change with its own branch and
  the engine's rules, or ask for it ([capability request skill](../../skills/workflow/aiverse-capability-request/SKILL.md)).

## 3. Find the feature by intent

```bash
cd third_party/aiverse
python3 tools/skills/catalog.py intent "тени под предметами и затенение в углах"   # owner, API, WebGL2 limits, docs
python3 tools/skills/catalog.py search "golden hour HDR in browser"                 # skills, best first
```

`intent` answers from [the intent glossary](../../tools/skills/intents.json): the owning system, the supported
setting or API, what works on WebGL2, the fallback, and the docs to read. `search` ranks skills over every domain
(do not limit it to `--domain meta|gameplay` when you look for rendering or build skills). Read only the
`SKILL.md` files and docs it names; the [orchestrator](../../skills/workflow/aiverse-orchestrator/SKILL.md)
resolves library dependencies for gameplay and meta code.

### Example routing: a walkable factory at golden hour in the browser

Request: *"A walkable abandoned factory with golden-hour GI and HDR in the browser, using AIVERSE."*
(Russian: *«Заброшенный завод, по которому можно ходить, золотой час, GI и HDR в браузере, на AIVERSE».*)

| Part of the request | Query | Owner it returns |
|---|---|---|
| world and scene | `search "scene world map"` | [Terra-first workflow](../../skills/workflow/aiverse-terra-first/SKILL.md) for maps; scene entities for a hand-built scene |
| walking, camera | `intent "first-person camera"` / `«от первого лица»` | InputFlow + `docs/fps.md` |
| golden hour | `intent "golden hour"` / `«золотой час»` | Physical Sky + scene sun + `sunset` grade |
| GI | `intent "global illumination"` / `«глобальное освещение»` | light baker (lightmaps, probes) for the browser |
| HDR | `intent "HDR in browser"` | PRISMA `postfx.hdr` |
| contact shadows, corners | `intent "тени под предметами"`, `intent "darken corners"` | `contactShadow`, PRISMA `ambientOcclusion` |
| brick walls up close | `intent "brick wall close-up"` | MACRO relief on top of building-gen structure |
| browser build | `intent "web build"` | `aiversebuild --target web` |

Flag anything the glossary marks as unavailable on your target (for example dynamic GI on WebGL2) **before**
choosing a substitute, and say which substitute you chose.

## 4. Renderer and build

- The renderer is the engine's: `Renderer3D` on the RHI (GLES3/WebGL2, Metal, Vulkan) with PRISMA for
  post-processing. Do not render the scene with another engine and use AIVERSE only for logic.
- **A game project** (data: `game.json`, maps, rules) builds for the web with
  `aiversebuild --check-toolchain web`, then `aiversebuild --project "<game>.aiverse" --target web`. The output is a
  static folder that can be served under any URL subpath. Create the project from a template in Studio or with the
  game wizard ([docs/game-wizard.md](../game-wizard.md)).
- **A custom C++ host** follows the frame order in `engine/render/Renderer3D.h` and the PRISMA skill:
  `beginScene(camera)` → `drawMesh` / `drawModel` → `render(pass, &prisma)` → scene VFX → `resolvePrisma()` → HUD.
  Pass `Prisma::configure` the game's and the map's **postfx objects**, not the enclosing documents.
  Native C++ gameplay packages: [docs/application-packages.md](../application-packages.md).
- **A walk-through of your own scene** (no C++): copy [examples/web-walk-project](../../examples/web-walk-project/README.md).
  It drives the engine's walk host from a `scene.json` recipe, builds with the `web-walk` CMake preset and stages for
  static hosting (GitHub Pages) with `tools/web/stage_static.py`.

## 5. Verify

- Look at the frame you built: capture it, and check the active effects instead of assuming them (PRISMA reports
  inactive effects and their reasons; `view_postfx`, `postfx_estimate` over MCP).
- Walk-through scenes: `aiverse_scene_check scene.json` (every recipe problem at once) and fixed-pose stills with
  `?start=...&capture` ([docs/renderbench-walk-web.md](../renderbench-walk-web.md)).
- Web: `platform/web/smoke.mjs <build dir>` opens the build in headless Chromium and fails on console errors, a
  missing WebGL2 context or a blank frame.

## 6. What to keep between iterations

At the same engine revision, the skill catalog, the intent answers and the docs stay valid: re-read only what a
failed check points to. After changing the pinned revision, run `consumer_check.py` again and repeat the intent
queries for the features you use; APIs and limits can change between releases.
