---
name: aiverse-genesis-world
description: Populate a world with GENESIS creatures through the genesis_world MCP tool. Turn a designer's brief for planet fauna and flora into a GENESIS world request (genesis_world), report what was and was not met, and bake the creatures to GLB.
---

# GENESIS world: creatures for one planet

The GENESIS SDK evolves a small community (trees, grazers, predators) for one
planet and returns a ready creature set. In AIVERSE Studio it is the trusted
Studio plugin `genesis` (ABI `aiverse-studio-plugin-1`, see
[GENESIS in Studio](https://github.com/chromealex/AIVERSE-SDK-GENESIS/blob/codex/genesis-sdk-integration/docs/studio.md)); once installed,
its operations appear among the `aiverse` MCP tools. This recipe has no engine
runtime library and no CMake target: the plugin and its sources live in the
[GENESIS SDK repository](https://github.com/chromealex/AIVERSE-SDK-GENESIS).

**C++ game integration**. Start from the GENESIS SDK
[game template](https://github.com/chromealex/AIVERSE-SDK-GENESIS/blob/main/templates/planet-game/README.md).
The template places the SDK under the game's plugin directory. Compile the
[SDK C++ sources](https://github.com/chromealex/AIVERSE-SDK-GENESIS/tree/main/src)
against the engine revision pinned in the
[SDK instructions](https://github.com/chromealex/AIVERSE-SDK-GENESIS/blob/main/AGENTS.md).
Call the plugin method `world` with `{"planet":"kepler-452b","schema":30}`, a preset
or custom keys. Use [Kit.h](https://github.com/chromealex/AIVERSE-SDK-GENESIS/blob/main/src/Kit.h)
to read plans with `kit::read`, bake skinned GLBs with `kit::bakeAnimal` and
`kit::bakePlant`, and load them with `render::loadModel`. The assets include gait,
swim, flight and emotion clips. Use `kit::species` and `kit::config` for
`living::World` and `kit::Animator` for playback.

| Operation | Use |
| --- | --- |
| `genesis_world_options` | No parameters. Presets, styles, roles, scary levels, planet parameter ranges, request limits. Call it once when unsure of a value. |
| `genesis_world` | Run the world. Parameters are the world request below; `summary: true` drops each creature's large `recipe`. |
| `genesis_describe` | `{text}` in Russian or English: a keyword draft of the request plus `understood[{phrase, sets}]`. Only a starting point: unknown words are ignored, so refine with `genesis_world`. |
| `genesis_catalog` | `list`: ten curated planets and the worlds saved in the project; `save` `{name, note, request}` writes `genesis/worlds/<name>.world.json`; `load`; `delete`. |
| `genesis_share` | `{request}` → short world code `G1-…` (checksummed); `{code}` → the request. Give the code when the user wants to share or bookmark a world. |
| `genesis_populate` | The world request plus `areaM`, `maxAgents`, `maxPlants`, `save`, `name`: who lives on a square map area, how many and where; writes `genesis/<name>.population.json`. |
| `genesis_form_mesh` | `{vector}` from `bodyPlans[i].vector`: draft 3D mesh of a body plan, built in the background (`pending`, then `ready`). Preview only. |

The designer has the **Planet** window (Window → Plugins → GENESIS): sliders,
the five animal and four plant plans, an evolution history strip with rewind
and interventions, the planet catalog with world codes, and **Describe the
world**. Its **Ask the agent** button starts you with a prompt that names a
world `name`: follow it and save the result with `genesis_catalog` under
exactly that name, because the window waits for that file to open the world.

If neither operation is listed, the plugin is not installed or failed to load:
tell the user to install GENESIS from Plugin Manager (or, for a local build,
Dev mode and `studio_plugin_dev` with action `install`) and restart Studio. Do not
imitate the result with other tools.

## When to use

- The user wants creatures, animals, monsters, fauna, flora or trees that fit a
  planet, an alien world or an evolved ecosystem.
- The user gives planet conditions (gravity, heat, ocean world, red star, thin
  air) and wants to know what lives there.

Do not use it for humanoids, characters, birds, fish, insects, snakes, robots
or anything with other than four legs: GENESIS cannot make them (see
Limitations). Say so instead of sending a request.

## From brief to request

Request (JSON object, at most 4096 bytes when serialised, planet keys alone at most 1024; send integers, never
strings for numbers):

```json
{"preset":"earth","generations":192,"seed":7,"style":"natural","budgetMs":20000,
 "creatures":[{"role":"predator","count":2,"legs":4,"scary":"low","minSizeMm":400,"maxSizeMm":1500}],
 "summary":true}
```

| Key | Values | Default |
| --- | --- | --- |
| `preset` | `earth`, `superEarth` (2 g), `ocean`, `redStar`, `locked` (tidally locked, dry), `alteredAir` (high CO2, low O2) | `earth` |
| planet keys | integers, override the preset: `gravityMilliG` 250..3000, `temperatureC` -10..40, `oxygenPermille` 120..300, `pressurePa` 65000..150000, `lightPermille` 400..1600, `oceanPermille` 0..1000, `rainMm` 0..6000, `redPermille`, `radiationPermille`, `magneticPermille`, `locked` 0/1, `dayHours` 4..240, `tiltTenths`, `orbitMilliAU`, gas `...Ppm` keys | preset values |
| `generations` | 0..512 | 192 |
| `seed` | 0..4294967295; varies unpinned planet parameters slightly, species proportions and bake seeds | fixed |
| `style` | `natural`, `cute`, `majestic`, `alien` | `natural` |
| `budgetMs` | 10..600000; estimated run time incl. baking: drops extra species first, then caps generations | no cap |
| `creatures` | up to 8 entries, at most 12 species in total | default community |
| `timeline` | 0..256: frames of the evolution history in `evolution.timeline` (who held each niche when) | none |
| `atEpoch` | 0..1024: body plans as of this epoch of the same history (rewind) | the end |
| `interventions` | up to 32 `{epoch, act, niche, to, change, cover}`: `pin` a niche's species (it can no longer lose), `mutate` it (`change` `legs+`, `legs-`, `wings`, `thermo`, `skeleton`, `cover` + `cover`), `move` half of it to niche `to` | none |
| `summary` | `true`: no `recipe` in the reply | `false` |

Each `creatures` entry: `role` (`producer` = tree, `grazer` = herbivore,
`predator` = carnivore), `count` 1..6 (distinct species), `legs` (only 4),
`scary` (`low`, `medium`, `high`), `minSizeMm`, `maxSizeMm`.

Mapping rules:

1. Planet words → preset first, then keys. "Heavy world" → `superEarth` or
   `gravityMilliG` 1500..3000; "water world" → `ocean`; "dim red sun" →
   `redStar`; "one side always day" → `locked`; "strange air" → `alteredAir`;
   "hot" → `temperatureC` 30..40; "cold" → `temperatureC` -10..5. Leave out
   what the brief does not say.
2. Kind of creature → `role`: plants/trees → `producer`; herbivores, prey,
   "deer", "cattle", "grazing" → `grazer`; hunters, carnivores, "wolf",
   "monster that hunts" → `predator`.
3. "Two species", "a pair of kinds" → `count`. One entry per role and look.
4. Sizes → millimetres: "up to 1.5 m" → `maxSizeMm: 1500`; "at least knee
   high" → `minSizeMm: 500`; "small" → `maxSizeMm` about 600; "large" →
   `minSizeMm` about 1500.
5. Mood → `scary`: "not scary", "friendly", "harmless" → `low`; "wary",
   "dangerous-looking" → `medium`; "terrifying", "nightmare" → `high`. Tone →
   `style`: "cartoon", "cute", "for kids" → `cute`; "epic", "noble" →
   `majestic`; "weird", "otherworldly" → `alien`; otherwise `natural`.
6. Legs: only 4. If the brief asks for 2, 6 or 8 legs, keep `legs: 4`, and tell
   the user up front that only four-legged bodies exist.
7. Use `seed` only when the user wants a variation ("another version", "reroll")
   or reproducibility; same request and seed always give the same reply.
8. Studio calls are synchronous: add `budgetMs` (for example 20000) when the user
   needs a quick answer or asks for many species.

From a free description, call `genesis_describe` first and start from its
`request`; check `understood` against the text and add what it missed with the
rules above. Report `evolution.events[].result` for interventions
(`applied`, `lethal`, `no-species`, `later`).

Example: «хищник, 4 ноги, не страшный, 2 вида, до 1,5 м» →

```json
{"preset":"earth","creatures":[{"role":"predator","count":2,"legs":4,"scary":"low","maxSizeMm":1500}],"summary":true}
```

Always send `summary: true` first. Request recipes (without `summary`) only for
baking, and do not paste them into the conversation.

## Read the reply and report

- `status`: `living` (animals alive), `plants-only` (animals died out; animals
  are returned as their last survivors), `barren` (no living producers). A
  creature with status `design-only` is a predator on a planet whose community
  has no predators: it can be baked but is not backed by the simulation. Say
  which one, in plain words.
- `design.requests[]`: per requested entry `count`, `made`, `satisfied` and
  `unmet[]` (reasons). If `satisfied` is false, say what was missed and why;
  never present an unmet request as done. Offer a concrete fix (relax size,
  lower `count`, change the planet, raise `budgetMs`).
- `design.warnings[]`: repeat every warning to the user.
- `design.budget.clipped`: true means fewer generations ran than asked; say so.
- `creatures[]`: report for each `name`, `role`, `bodyPlan`, `sizeMm` (in
  metres), `scaryPermille` (0 harmless .. 1000 terrifying), `status` and
  `adjusted[]` (what GENESIS changed from the request, for example a size
  clamped to what the body allows). Mention key `traits` only when asked.
- `planet` and `community` summarise the world; quote a few values only if
  they matter to the brief.

Keep the report short: one line per species, then unmet requests and warnings.

## Bake GLBs

Baking runs the existing Python generators and needs a shell, Python 3.10+
and NumPy. It is not a Studio operation. From the GENESIS repository with a
native build of `specimens0` (see [model](https://github.com/chromealex/AIVERSE-SDK-GENESIS/blob/codex/genesis-sdk-integration/docs/model.md)):

```sh
python3 examples/world.py "$BUILD_ROOT/native/specimens0" "$BUILD_ROOT/my-world" \
  --planet '<the same request without "summary">' --cache "$BUILD_ROOT/textures"
```

It applies each creature's `traits`, `look` and `bakeSeed`, stops baking when
`budgetMs` of wall-clock time is spent, and writes a new folder with one GLB per
species (`predator-0.glb`, ...) and `world.json` (request,
status, sizes, SHA-256 of each GLB, full reply). Add `--last-survivor` to also
bake animals that died out. Tree baking downloads six pinned textures on first
use unless `--cache` has them. Then import the GLBs into the project with the
usual asset tools. If you cannot run a shell, give the user this command with
their request filled in.

## Limitations

- Only two body plans: the tree and the four-legged deer-derived quadruped.
  They are starting assumptions, not results of evolution.
- Predators are an artistic derivation of the grazer body (proportions, head,
  coat); they do not have a separately evolved anatomy.
- Only four legs. No limbless, winged, aquatic or many-legged bodies.
- Look, colour and coat follow artistic rules of the generators; `style` and
  `scary` steer them, they do not come from the simulation.
- Planet parameters outside the listed ranges are rejected, not clamped.

## Validation

- The Studio plugin is checked in the GENESIS repository by the CTest cases
  studio_plugin and studio_package (op list, schema, replies, errors, package
  digests) and was loaded by `aiversemcp` from `tools/mcp/main.cpp` through
  `apps/editor/core/StudioPlugin.cpp` (Dev mode install, `tools/list`,
  `tools/call`).
- World replies and the designer brief are covered by the GENESIS plugin checks
  in both numeric modes; the request/reply reference is
  [world](https://github.com/chromealex/AIVERSE-SDK-GENESIS/blob/codex/genesis-sdk-integration/docs/world.md).
- Not verified here: the macOS dylib in a running Studio GUI and a model turn
  of the Studio agent calling the tool.
