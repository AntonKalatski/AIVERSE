# Web walk-through starter (external project)

A first-person walk-through of your own scene in the browser (WebGL2), built on the AIVERSE engine
without patching it. It uses the engine's walk host (`aiverse_renderbench --walk`) driven by a
`scene.json` recipe, and publishes to any static host, GitHub Pages included. Answer to #482, #485 and
#486. Copy this folder into a new repository; the engine lives in `third_party/aiverse`.

## 1. Engine

Follow [docs/agents/using-aiverse.md](../../docs/agents/using-aiverse.md): full clone (or submodule) of the
engine at a pinned revision into `third_party/aiverse`, then

```sh
python3 third_party/aiverse/tools/agents/consumer_check.py --engine third_party/aiverse --target web
```

Use the Emscripten version in `third_party/aiverse/platform/web/emscripten-version.txt` (configure stops on
another major version). Copy `docs/agents/templates/project-AGENTS.md` to your `AGENTS.md`.

## 2. Scene

`scene/scene.json` is the recipe; `scene/make_room.py` writes a starter room (`room.gltf`). Replace the model
with your own glTF and edit the recipe. Every key and range:
[renderbench-scene-reference.md](../../docs/renderbench-scene-reference.md). Check it offline, all problems at
once (native tools build of the engine, `-DAIVERSE_BUILD_TOOLS=ON`):

```sh
aiverse_scene_check scene/scene.json
```

## 3. Build and run

```sh
export AIVERSE_WALK_CONTENT="$PWD/scene"
cmake -S third_party/aiverse --preset web-walk -B build/web
cmake --build build/web --target aiverse_renderbench
python3 third_party/aiverse/tools/web/serve.py build/web     # http://127.0.0.1:8000/
```

After the first build, editing `scene.json`, a texture or a model and running the build again only relinks
(the content folder is a link dependency).

## 4. Iterate on one view

URL parameters (full list in [renderbench-walk-web.md](../../docs/renderbench-walk-web.md)):
`?start=x,y,z,yaw,pitch` spawns at a pose, `?tier=2` picks the graphics tier, `?profile=full` the profile,
`?still` turns off the body-cam, and `?start=...&capture&capture-frames=120` saves one frame after GI has
settled and hands it to the page as `window.aiverseCapture` (PPM bytes; console line `[capture] ready`).
Two captures from the same pose are pixel-identical on the same GPU, so a script can diff before and after.

The console reports recipe problems (`[recipe] error|warning ...`), dynamic GI progress
(`[gi] CPU probes 98/192 traced (50%)`) and settings the profile ignores.

## 5. Publish (static hosting)

```sh
python3 third_party/aiverse/tools/web/stage_static.py build/web site
python3 third_party/aiverse/tools/web/serve.py site --no-isolation   # test like GitHub Pages
```

`site/` holds the player with `index.data` split into 8 MiB content-addressed parts (`startup.json`, SHA-256
checked, cached per part), `isolation.js` (a service worker that adds the COOP/COEP headers threads need on
hosts that cannot send them; one reload on the first visit), `_headers` for Netlify / Cloudflare Pages and
`.nojekyll`. For GitHub Pages copy `github/pages.yml` to `.github/workflows/pages.yml` and set Pages to
"GitHub Actions".

## Check an edit

`scene/scene.json` names four poses (`walk.poses`: entry, corner, back-wall, left-wall). Capture them before
and after a change and compare images and frame pacing:

```sh
python3 third_party/aiverse/tools/web/serve.py "$BUILD_ROOT/web-walk" --port 8000 &
node third_party/aiverse/tools/web/walk_regress.mjs --url http://127.0.0.1:8000/ \
     --poses entry,corner,back-wall,left-wall --out regress/before
# edit scene.json or the geometry, rebuild
node third_party/aiverse/tools/web/walk_regress.mjs --url http://127.0.0.1:8000/ \
     --poses entry,corner,back-wall,left-wall --out regress/after --compare regress/before
```

See "Regression captures" in renderbench-walk-web.md and the symptom table in
[web-lighting-troubleshooting.md](../../docs/web-lighting-troubleshooting.md).

## Lighting

Starting values for a bright sun next to dark rooms (lens flare threshold, auto exposure, bounce balance,
geometry seams): [bright-sun-and-interiors.md](../../skills/visuals/aiverse-prisma/references/bright-sun-and-interiors.md).
Dynamic GI on WebGL2 runs on the CPU: see "Dynamic GI on WebGL2" in renderbench-walk-web.md.
