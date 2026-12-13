# Museum desktop and Web delivery

Full museum walk using the native renderer and existing scene data. Mac Apple Silicon, Windows x64, and WebGL2 are the delivery targets. Separate the full interactive Web build from the looping homepage video. Web browser walk, daylight presets and exhibit interaction need verification before publication.

Museum MACRO integration in progress for the live oak, meadow grass, planter and outdoor ground. Use the existing native material importer and automatic detail selection.

At stage 0ab0eb12a, native macOS Metal captures and frame counters showed oak
bark and grass at MACRO 2 and the planter at MACRO 3. Draw counts, camera
positions and the empty import warning lists are in
docs/evidence/museum-macro-metal.json. The oak leaf cutout retained its base
draw in the oak capture. The packaged full walk reached its first interactive
frame in 55.214 seconds before changing the spawn warm-up condition.
A first desktop Chrome run with the unmodified desktop graphics budgets
lost its WebGL context during warmup; the subsequent browser build retains
all exhibits with smaller GI and streaming budgets. Windows verification
runs on the branch. Neither test establishes publication readiness.

At 2ad612c07 the planter matches relief, pigment and roughness in a 3.125 cm tile.
The clean-tree binding and native report check is recorded in
docs/evidence/museum-macro-final-materials.json. The macOS walk before and
after allowing already-composed spawn frames to be presented took 55.214 s
and 24.699 s on this M3 Ultra. These are individual launches.
The complete museum reached the warm-up on WebGL2; Chrome's long first shader
compilation consumed the offline GI convergence deadline. The interactive
host can draw while GI converges, so it now requests asynchronous convergence.

Final Mac package with the complete soil material and revised interactive GI
reached the first walking frame at 25.74 s, then 13.25 s on the repeat launch
(M3 Ultra, native Metal). Both reports completed. The standalone landing
prototype uses two real eight-second Metal captures of the atrium. Chrome
verified the background loop crossing its endpoint, modal playback, resume,
and reduced-motion pause. The website player loads independently on demand.

### MACRO and downloadable museum, revision 9cfc1264e402bb3dc429fb15aa7a8b02de1a5e5b

The material verifier checked the packaged scene and Metal frames on Apple M3 Ultra.
The tree bark and all nine authored grass patches have the MACRO binding. Close-ups
exercised tier 2 on bark and grass and tier 3 on planter soil. See
`docs/evidence/museum-macro-platforms-9cfc1264e.json` and
`docs/evidence/museum-macro-captures.jpg`.

The WebGL2 player fetched zero exhibit chunks at the atrium and completed 38
chunks for seven exhibit files when approaching the range. Chrome on this Mac
reached the walking frame in 63.708 seconds cold and 53.713 seconds warm on
localhost. The standalone WebGL test passed two context-loss cycles. The export
entry point is `demos/museum/stage_website.py`, taking the built player directory,
site output directory, --mac archive and optional --windows archive.
Windows packaging and the merged-tree Mac quick gate require separate evidence.

Oak bark follow-up: compare a side view at trunk height before and after calibrating the bark texture density.

Oak bark correction, e292cd916 (following cd63d6abd). The earlier detail camera
was 3.5 cm from a basal root. The shared bark UV now repeats seven times around
the mature trunk and 1.6 times per source axial unit. The height binding inherits
that transform. An independently transformed height binding failed validation
on cd63d6abd, which is recorded in its negative test receipt. After correction,
Metal again records oak tier 2. See docs/evidence/museum-oak-density-metal-final.json
and docs/evidence/museum-oak-trunk-comparison.jpg (same lateral camera and light).
The local Apple Silicon archive passed unzip integrity after the material update.

Museum gallery visual review, 2026-12-03. Geometry stage 4f48c8d26 closes
the railing ends and smooths ceiling materials. Stage
6df98d998c4b098f4df74d585b859006563318d5 restores source iris fibre detail
for Ada and Taro, updates the roof, doorway residency, emitter radius, GI
probe placement, macro specimens and the homepage loop. Matched native Metal
captures and measurements are in docs/evidence/museum-review-20261203.
The material baker regression test command and its output are recorded in
materials-test.json in that directory. The native showcase decodes to 1800
frames at 1280x720. The updated Windows archive has no Windows runtime
verification in this stage. Integration still requires resolving PR #289
against main and running the combined-tree gates.

Specimen and exhibit cut, fd038c9723ed9f886cb9b8f5a757fc38bd97f8e3. The oak midrib uses a separate opaque primitive sharing the surface boundary with the lamina. On Metal, 240 oak and 192 meadow-blade exposures follow the same point source across each subject. Adjacent downsampled grayscale mean absolute differences peak at 0.69 and 1.65 respectively (0–255). Nine low soil relief tiles and a higher camera angle fill the soil frame. Offline renderbench tours now initialize the display exhibits. The capture log reported three resident weapons and frame inspection confirmed all three on the counter. The v2 film and both homepage encodes decoded to 2136 frames (89 seconds at 24 fps). See docs/evidence/museum-review-20261203/gallery-edit.json and macro-display-cut.jpg. Two feature manifests pass structural validation. Public deployment and platform integration gates are separate.

Atrium location reshoot 57dd3233b92803553e47dc71ef4c478a658f47d6. All three shots run in the full museum scene, moving from the tree or planter rim into a close-up. The leaf attaches to an oak shoot and both foliage materials receive an animated forward point source through their subsurface shading. On native Metal the three takes recorded 318, 273 and 186 frames including their leads. The macro edit contains 686 frames. Both homepage encodes and the full film decoded to 2270 frames at 24 fps. See docs/evidence/museum-review-20261203/atrium-macro-tour.json, atrium-macro-tour.jpg and gallery-edit.json. The native capture sources are on BUILD_VOLUME in AIVERSE-builds/museum-desktop-web/museum-gallery-film/atrium-in-place/production. The earlier merged-tree quick run on 1e22d1990 failed geometry_clipmap_masked and skill_audit. This stage verifies the native capture and video deliverables, not main acceptance.

Opening camera retake 4e256df0031cbf01e4c83a87da9eef775bf22ae9. Native Metal recorded the closing and opening shots as one camera tour. The site loop joins adjacent source frames 131 and 132. Minimum continuous camera clearance against the oriented bounds of the welcome sign, frame and stand increased from zero to 1.650 m. The master and both homepage encodes decoded to 2270 frames. Tour positions are in docs/evidence/museum-review-20261203/gallery-edit.json. The v4 master and the five-second opening are on BUILD_VOLUME in museum-gallery-film.

Continuous museum camera stage 2c8f6df466f5de433915fa40613f7f7f6a03eb91. The native CameraTour test (tests/render/CameraTour.cpp linked against the build-volume Release engine) passed the existing endpoint and cut checks and the new nonzero shared-velocity regression. The all-tests cache did not define the standalone camera test target, so the same test source was compiled and executed directly. The museum tour generator selects continuous motion on all 21 default exhibit shots. The 16-shot site cut was rerendered on Metal. Each delivered adjacent camera sample within each shot moves, as does the loop join (0.01566 m between frames). Sampled clearance to the welcome sign exceeds 1.65 m. The master and both homepage encodes decoded to 2270 frames. FFmpeg freezedetect at −55 dB with a 0.16-second minimum reported no freezes. See docs/evidence/museum-review-20261203/gallery-camera-motion.json and gallery-edit.json. The v5 master and macro cut are on BUILD_VOLUME in museum-gallery-film.

Half-speed website film 389b708e327c65ef4685610449d7848d49ae0d46. The native Metal reshoot follows all 16 previous camera paths at half speed, with the macro lamp traversal slowed to match. The master and both homepage encodes decode to 4540 frames at 24 fps. Every second camera sample matches its previous-cut position within 0.00002 m. No adjacent master frames have equal decoded checksums. Perceptual freeze detection flagged low-motion intervals in the dark room. Loop displacement is 0.00781 m and sampled welcome-sign clearance is 1.65 m. Evidence is in docs/evidence/museum-review-20261203/gallery-camera-motion.json and gallery-edit.json. The v6 master and production scripts are on BUILD_VOLUME in museum-gallery-film. Public site deployment and main integration remain pending.

In progress: remove the extra blade from existing and fresh museum recipes. Verify native MACRO and thin transmission on all exported grass patches and one continuous close-up of the planter soil.

Review scope extends to distant leaf silhouettes, open plaque frames and continuous sampling of the PRISMA tilt-shift kernel.

Inspect trunk and branch bark scale and roughness under the atrium lighting. Verify metric soil aggregate against the live meadow.

## 2026-12-03 — Museum planter and film v9

Branch codex/museum-desktop-web, implementation 6faa7c3d2454e4910161818c3a298bc966ab6323.
The affected paths are apps/renderbench/{Bench,WalkTree}.h, engine/render/Prisma{.cpp,Data.cpp,Shaders.h}, demos/museum/{run.command,README.md,macro/specimens/soil*}, tools/renderbench/{museum_*,terra_apple_geometry,terra_bark_material,terra_tree_materials,verify_museum_macro}.py, the sign builders in tools/renderbench/museum_rooms, docs/features/museum-macro.json, docs/devlog/systems.json and docs/evidence/museum-review-20261203/planter-tours.json.
Optional timeOfDayKeys drive actual lighting. Existing tours and saves need no migration. Changed the shared tilt-shift sampling kernel. The authored age uses 13,125 leaves in 301 spatial LOD groups. Animation and other ages retain native sprigs. Macro shots use HDR forward rendering without dynamic GI or probes. The revised soil is a local 40 mm insert with a fine mesh and layout 10 grains. The gallery and roof shots reuse earlier takes.

On BUILD_VOLUME, cmake --build mac-macro --target aiverse_renderbench -j 5 passed. The Mac Metal capture scripts hdr18.py, hdr15.py and day15.py rendered the new shots. The isolated check19.py harness ran museum_terra.py twice, compared scene bytes, tested clear sign apertures on both axes and ran verify_museum_macro.verify against native preview reports. All nine grass patches matched, oak and grass reached tier 2 and earth tier 3. No preview asset warnings. With grain density zero the granular draw counts changed from [0,0,0,3] to [0,1,0,2]. Fine-band luminance residual standard deviation after a one-pixel Gaussian at 626x417 in rows 190–256 was 18.86 on the encoded four-second frame versus 25.39 on the reference. The extra grain pass changes shading more than sharpness. Overall peak frame-mean change during grass approach fell, but the moving root crop did not show a measured reduction. Inspect shadows and distant signs in interactive walk before acceptance.
bash -n demos/museum/run.command, git diff --cached --check and python3 tools/agents/check_feature.py docs/features/museum-macro.json passed. FFprobe counted 288 soil, 1344 macro and 5232 full frames on both 24 fps encodes. Outputs are in museum-gallery-film and film7 under the BUILD_VOLUME branch build folder. The homepage media was not published. CI, Windows, web and merged-tree Mac quick gate NOT RUN in this stage. Free up BUILD_VOLUME capacity, profile the larger near meshes, and run merged-tree gates before squash.

Review the dry planter substrate and scale of mature bark relief in matched museum captures.

Review the shadow coverage and subpixel row markers of the long LOD hall.

## 2026-12-03 — Museum film v10

Stage 7ce59de2b635fd8223f3fab8505ac2281013d245 on codex/museum-desktop-web.
Changed tools/renderbench/museum_soil.py, demos/museum/macro/specimens/soil*, tools/renderbench/museum_oak.py, tools/renderbench/terra_bark_material.py, tools/renderbench/museum_macro.py, tools/renderbench/museum_rooms/lod_gallery.py and tools/renderbench/verify_museum_macro.py.
See docs/evidence/museum-review-20261203/planter-retake.json for Metal settings and wall and stripe measurements. User accepted darker clustered soil. Local check26.py verified repeat binding and native capture tiers 2/2/3. Checked bark boundaries and stripe coverage. Feature manifest validation, bash -n demos/museum/run.command and git diff --cached --check passed.
Mac M3 Ultra captures via hdr25.py soil26, day21.py cycle21 and room20.py hall20. Other shots reused. FFprobe decoded 288 soil, 1344 macro and 5232 full and small frames at 24 fps via assemble26.py. Next run merged-tree Mac quick, Windows and web checks before integration. Local only.

Follow-up: match the bed to its macro insert and push the camera in after grass.

## 2026-12-03 — Full bed and v11

Stage e03cc445ccf6ee90acd00bd022678aba36dd9cb3. apps/renderbench/{ModelInstances,SceneAssets,BenchStreaming}.h opt in to a local grid. tools/renderbench/{museum_macro,museum_soil,terra_bark_material,verify_museum_macro}.py and demos/museum/macro/specimens/soil-relief.{bin,gltf} align the material, match tile boundaries and accent bark plates.
BUILD_VOLUME mac-macro built aiverse_renderbench. The configured build had no aiverse_macro_review_ground_tests target. Compiled tests/render/macro_review_ground.cpp directly with clang++ -std=c++20 and libaiverse_macro.a and ran it successfully. Checked 64523 disc positions, walk height and distant rejection. Local check28.py verified repeat preparation, UVs and shared maps. Metal review28.py used 30 samples after the initial 5-sample request was rejected. All 180 frames had tier 3 granular draws. See docs/evidence/museum-review-20261203/planter-grid.json. The 54.9 ms median GPU measurement included concurrent rendering. Repeating grain patterns remain possible. Next profile an isolated sweep and check the 12 cm cutoff.
Mac film v11 reuses other shots and replaces the tree cycle and soil push after grass. FFprobe decoded 288 soil, 1344 macro and 5232 full and small frames. Feature manifest, bash -n demos/museum/run.command and cached diff check passed. No merged-tree Mac quick, Windows or browser gate and no publication.

Follow-up: verify base reflectance and a single fixed-FOV approach from grass to soil. Check blade intersections on the exported ribbons.

### 2026-12-03 — Grass descent v12

Stage e1c26d0132f82bc8947eba87d8c30c79050a30e1 on BUILD_VOLUME. tools/renderbench/{museum_grass,museum_macro,museum_soil,verify_museum_macro}.py and demos/museum/macro/specimens/{grass_*.png,soil-relief.bin,soil-relief.gltf,soil_transition_normal.png} supply folded normals, shared blade lean, metric cell detail, transmission and the intermediate bed mesh. apps/renderbench/ModelInstances.h grows grouped relief over 20–8 cm. See demos/museum/README.md and docs/evidence/museum-review-20261203/grass-descent.json for the tour, fixture and measured limits.

Built aiverse_renderbench in mac-macro (existing geometryJson warning), compiled tests/render/macro_review_ground.cpp against libaiverse_macro.a and ran it successfully. Temporary check42.py staged twice and ran verify_museum_macro.verify on all nine patches. count42.py checked positions separately from the following normal block after the first harness read both together. Near crossings above 2 mm fell from 306793 to 90292. Metal required 30 samples, so the first 5-sample comparison was discarded. Confirmed SSS off/on and 360 preview samples on M3 Ultra. FFprobe decoded 816 descent, 1392 macro and 5280 full and small frames. Reused the other v11 shots. Lower-strip mean luminance steps fell during descent but local pixel changes increased. Next check fine shimmer and grid shifts on lateral walks. Feature manifest structural check, shell syntax and cached diff passed. No merged-tree Mac quick gate, Windows, web or publication.

Follow-up — review corridor shadow coverage and matte blade highlights against v12.

### 2026-12-03 — Matte sheaths and corridor retake v13

Stage d4c4d6c2d21cd2afafe6be10bd7d652b7e1c58f6. tools/renderbench/{museum_grass,museum_macro,verify_museum_macro,museum_rooms/corridor}.py, demos/museum/README.md and demos/museum/macro/specimens/grass_{albedo,orm}.png. See docs/evidence/museum-review-20261203/planter-corridor-v13.json for recording settings and limitations.

On BUILD_VOLUME check44.py staged twice, migrate47.py checked all nine v12 patches against fresh output and count47.py measured 48431 near ribbon crossings above 2 mm, up to 367632 triangles. Existing Metal renderbench completed 864 and 360 frames including preroll. Supersampled and temporally resolved the descent. Retained day and full-building shadows for the corridor with smaller central halos. Rejected a 40-step fog trial (32 max) and stopped the superseded soil46 recording. FFprobe decoded 816 descent, 1392 macro and 5280 frames in each full edit. Structural feature check, shell syntax and staged whitespace checks passed. Next profile the extra triangles on an isolated walk. No merged-tree Mac quick, Windows, browser or publication.

Follow-up — smooth the macro blade chart across tapered quads and compare the same descent against v13.

### 2026-12-03 — Macro grass midrib v14

Stage c02f08779480585dda30a6d98d7dc20806eaf0bd. tools/renderbench/{museum_macro,verify_museum_macro}.py, demos/museum/README.md, docs/evidence/museum-review-20261203/grass-fibres-v14.json. Quadratic taper with mirrored triangles and a shared centreline. check49.py passed two scene preparations and material/topology checks. migrate49.py confirmed v13 updates match fresh staging. proof49.py verified all 65,474 ribbons, unchanged lower tiers and matching filmed near buffers. Metal captured 12 final poses with 30 samples each. Video predates restoring the 2400 px intermediate tier. FFprobe decoded 816 descent, 1392 macro and 5280 full and small frames. Structural manifest and staged whitespace checks passed. Next measure the 3,857,692 triangle top tier in isolation and reduce its cost. No merged-tree Mac quick, Windows, web or publication.

Follow-up — isolate depth precision, recentering and relief aliasing around second 17 in the grass descent.

### 2026-12-03 — Grass contact and descent v18

Stage ec372e81678192a8e84ce3d63f8d36b9718ece3d. apps/renderbench/ModelInstances.h and tests/render/macro_review_ground.cpp retain altitude gating for fixed shots. tools/renderbench/{museum_grass,museum_macro,verify_museum_macro}.py, demos/museum/README.md and demos/museum/macro/specimens/grass_{albedo,normal,height,thickness}.png cover the rolled basal sheath and thin margins. Evidence in docs/evidence/museum-review-20261203/ground-stability-v18.json. BUILD_VOLUME mac-macro aiverse_renderbench built and all-tests/aiverse_macro_review_ground_tests passed. check56.py compared all four levels after migration on 65,474 ribbons and ran double staging and binding checks. Metal captured five matched before/after contact poses and 864 tour frames. FFprobe decoded 816 descent, 1392 macro and 5280 frames each full and small. Motion-adjusted block error p95 at 15.75–18.25s fell from 4.8325 to 3.4718 with changed lighting. Structural feature check, run.command syntax and staged whitespace passed. Next check moving grid in interactive walk and profile close LOD cost. No merged-tree Mac quick, Windows, web, main integration or publication in this stage.

Follow-up — measure v18 GPU costs and isolate moving shadow bounds over the meadow during the opening push.

### 2026-12-03 — Museum macro v20 and walk budgets

Stage 5d829541d825107bc4eb92055d3a242024ba9a10. apps/renderbench/Bench.h fixes the descent shadow footprint to the shot subject. tools/renderbench/{museum_macro,museum_prepare,verify_museum_macro}.py and demos/museum/{run.command,README.md} cover curved blade fibres, warm-up and walk recipes. Mac walk defaults to 193/65 soil and full blades, Performance caps blade cost, offline film retains 961. Nested glTF LOD rejected in the first balanced run. Moved the distant cut to the middle grid and repeated both runs successfully. docs/evidence/museum-review-20261203/grass-performance-v20.json records Metal M3 Ultra 1920x1080, full profile, 25 warm-up and 60 measured frames per pose. Full/balanced/performance GPU median ms on soil 71.24/27.12/25.72, blade 232.84/247.67/24.17. These are fixed camera tests with yaw, not sustained walk FPS.
BUILD_VOLUME mac-macro aiverse_renderbench built, one prior geometryJson warning. check49.py repeated staging and material and LOD checks passed. verify58.py checked 65,474 migrated blades. FFprobe decoded 816/1392/5280/5280 frames for full-quality descent, macro, complete and small films. demos/museum/homepage/{index.html,detail.jpg} explorer tested at 390 and 1440 CSS px in Chrome with eight states, keyboard and no horizontal overflow. Feature structure, bash syntax and staged whitespace passed. Next check sustained walk over moving tile boundaries. No merged-tree quick gate, Windows validation, main integration or publication in this stage.

Follow-up — match mature oak pigment and plate separation to warm, deeply fissured bark references and check the moss contact in Metal.

### 2026-12-03 — Mature oak material with moss

Stage 0e9cf451d4027ee3d7546db704e2b91aa473fb8d. tools/renderbench/terra_bark_material.py and tools/renderbench/verify_museum_macro.py use registered scan-driven longitudinal grooves, cross splits and warm worn edges for the museum plate chart. Tested on the oak from 3dce015c5. BUILD_VOLUME AIVERSE-builds/museum-desktop-web/plates61/gallery.json and stills-gallery contain eight museum views, 320 measured frames, no asset warnings. M3 Ultra Metal HDR 1280×720, 15 warm-up and 40 samples per pose, median GPU ms for bark 11.27, cushion 26.61, creeping 22.66, turf 24.29. Full scenes, not incremental material costs. verify_arbor_moss.py --oak and verify61.py double staging passed, as did feature structure and staged whitespace. Next check the trunk in changing daylight and moving close-ups. No merged-tree Mac quick gate, publication or main integration.

Follow-up — isolate grass height traversal and redundant grass buffers, compare interactive budgets with mature oak and moss present.

### 2026-12-03 — Interactive grass budgets

Stage b3b93caaa70f6e0b55c797307d5649a8aef785b1. tools/renderbench/{museum_macro,verify_museum_macro}.py, demos/museum/README.md, docs/features/museum-macro.json, docs/devlog/systems.json and docs/evidence/museum-review-20261203/walk-macro-budgets.json. Mac walk Balanced keeps normal cascade cadence and uses independent grass shadow LOD, 0.4 m hero radius and the 12M eligible rigid model budget. Both interactive presets retain mapped normals, thin transmission and MACRO 1 grass pigment, skipping blade ray traversal. Offline full unaffected. Unique referenced grass buffers dropped from 1,009,242,432 to 531,090,816 bytes. verify61.py ran staging twice with the current moss and bark, validating all grass streams and maps. Feature structural check and staged whitespace passed. Metal M3 Ultra full 1080p, 30 frames per pose after 12 warmups, 8 poses each old/new and two two-pose diagnostics. Blade median GPU 236.61 to 27.15 ms, root 52.73 to 53.71 ms. No asset warnings. Next profile the root and continuous tile movement. No merged-tree quick gate, Windows, Web or main integration in this stage.

Follow-up — target 16.67 ms on moving macro views, verify real render size and retained 1080p presentation. Replace 4K soil maps and the dense film grid with camera-local analytic grains.

### 2026-12-03 — Planter relief and ribbon focus

Stage e8c89eeb5154b7e27c248f50d90d8bfa644fd20c. Paths: apps/renderbench/{Bench,SceneAssets,FocusRibbons}.h, demos/museum/{README.md,run.command,macro/specimens/soil*}, tools/renderbench/{museum_macro,museum_soil,verify_museum_macro}.py, docs/{devlog/systems.json,features/museum-macro.json,agent-handoffs/museum-desktop-web.md,evidence/museum-review-20261203/planter-focus.{jpg,json}}.

Mac renderbench built on BUILD_VOLUME. Two-stage rebuild and verify61.py passed, as did bash syntax, feature structural validation and staged whitespace. Metal A/B switched the disc from level 1 to 2 at identical eye and target. The initial 512-wide height experiment had little visible effect at the reference distance. Use 64-wide filtered base height and normals, 512-wide near maps and procedural ray intersections. Performance selects at most three visual ribbons, still uploads both tiers. M3 Ultra 2161 moving samples: GPU median 5.768 ms, p95 15.028, p99 18.09, 57 above 16.67. Internal 960x540, output 1920x1080. The first streaming encoder expected a 17-byte header for 720p. Recovered the 816 saved PPM frames with sequence encoding and checked 816 decoded frames in the final 34-second comparison. Next profile tail latency and check display pacing. No merged-tree quick gate, Windows or browser run, or main integration in this stage.

Follow-up — restore compact-map detail on resolved soil by reusing chart samples at smaller physical scales. Preserve the existing base and height-only draws.

### 2026-12-03 — Resolved dark sediment

Stage a4cfd6205c6e8f27b4d08b0fa9318ed5ebecb453. engine/render/MacroCompositeShaders.h, tests/render/macro_appearance_shaders.cpp, tools/renderbench/museum_soil.py, demos/museum/{README.md,macro/specimens/soil-relief.gltf}, docs/features/{museum-macro,macro-microgeometry}.json, docs/devlog/systems.json and docs/evidence/museum-review-20261203/soil-facets.{jpg,json}. Composite dark sediment layout 10 only. No additional geometry or texture assets. Mac renderbench build and standalone shader ABI tests passed. Initial standalone glslang wrapper used a Metal prefix, fixed the wrapper and passed GL330 and ES300. Two-pass scene verification passed. Both manifests validated after correcting a trailing comma. HDR Metal film decoded 264 frames at 1080p. Performance GPU median 5.48 ms, p95 13.07 ms, 16/2161 above 16.67 ms. Next check other dense dark sediment assets and native display pacing. Windows, Web runtime and merged-tree quick gate outstanding.

Follow-up — break up smooth loam ridges using compact chart-driven aggregates within the existing vertex budget. Check the descent and record the source comparison.

### 2026-12-03 — Loam aggregates

Stage 5aabc129c42c2367fcc91feed8b4db6c5b3c12f5. tools/renderbench/{museum_soil,verify_museum_macro}.py, demos/museum/{README.md,macro/specimens/soil*}, docs/{devlog/systems.json,features/museum-macro.json,evidence/museum-review-20261203/soil-crumbs.{json,jpg}}. BUILD_VOLUME Mac two-pass verify61.py, byte-identical rebake, buried rims and raised crowns, structural gate and Metal HDR 864 frames without asset warnings. Decoded 816 comparison and 264 close frames. First taller chips looked pointed, reduced their lift. Check close LOD in other lighting. No main gate or Windows/Web run.

Follow-up — replace uniform fine stripes with staggered cell relief and match the signed height convention.

### 2026-12-03 — Blade cells

Stage a2b7fc00e231f012a499758544f64fd1b9a8e3ba. tools/renderbench/{museum_grass,verify_museum_macro}.py, demos/museum/{README.md,macro/specimens/grass*}, docs/{devlog/systems.json,features/museum-macro.json,evidence/museum-review-20261203/blade-cells.{json,jpg}}. First trial had rectangular cell ends. Softened ends and varied cell length along the blade. Two-pass scene verification including both slope axes, structural gate and diff checks passed. Mac Metal 864 HDR frames without asset warnings, 816 and 360 decoded frames. Next review oak veins. No main gate or Windows/Web run.

Follow-up — connect oak laterals to tapered branches and couple their relief and optical thickness.

### 2026-12-03 — Oak veins

Stage f72de2fbb630a98adf47cbd1d458e6939b730d65. tools/renderbench/terra_tree_materials.py, tests/vegetation/terra_tree_materials_test.py, demos/museum/README.md, docs/{devlog/systems.json,features/museum-macro.json,evidence/museum-review-20261203/oak-veins.jpg}. BUILD_VOLUME Mac tests passed for all ten tree profiles. All 15 oak leaf maps matched the captured scene byte for byte. Metal HDR oak15 gallery camera with regenerated materials, 624 frames, no asset warnings. Removed two seconds of lead-in, decoded 576 frames at 1920x1080 24 fps. Structural feature validation and diff checks passed. Next verify on Windows and Web before integration. No merged-tree gate or main integration.

Follow-up — separate reflected oak vein contrast from optical thickness. Compare with the previous moving lamp take.

Follow-up — split oak leaf LOD materials and isolate canopy capture shadows from the planter camera.

### 2026-12-03 — Limit oak macro to close groups and retain atrium shadows

Stage 3318a8329718d2ca93584fda8a535954770d9b82. tools/renderbench/{museum_oak,museum_macro,terra_tree_materials,verify_museum_macro}.py, tests/vegetation/terra_tree_materials_test.py, demos/museum/README.md, docs/{features/museum-macro.json,devlog/systems.json,evidence/museum-review-20261203/oak-distance.{json,jpg}}. Mac tree suite 10 species, two-pass verification, 624 Metal HDR frames passed. Isolated group first tried 10 samples then lacked scene lighting vectors. Valid 30-sample run per distance shows no macro at 60 cm or farther. Neither near-plane nor screen bounce changed wall variation. Full shadow bounds stabilized both patches. Next resolve intersecting foliage. No main gate, Windows or Web run.

Follow-up — resolve intersections before both oak leaf LODs are created. Verify native anchors and clearance.

### 2026-12-03 — Separate oak blades before building both canopy levels

Stage 5d514b803809dac8cfa35125743b078678acde48. tools/renderbench/museum_oak.py and terra_apple_geometry.py share poses. Native seed 2718 preserved 13125 anchors and removed 5139 potential lamina contacts in check86.py. verify86.py passed twice-staged materials and Metal oak86 completed on BUILD_VOLUME. Retest tests/vegetation/terra_tree_materials_test.py with other species.

Extend the mature canopy exporter to the ten registered profiles. Check cached and uncached assets and both levels.

### 2026-12-03 — Stage all ten TerraWeave species with near canopy relief and bark

Stage 56124475f144953c6ac7d4a5f86d86b78c06ba6e. tools/renderbench/museum_terra.py, museum_macro.py, museum_oak.py and terra_apple_geometry.py. Existing native catalog and demos/museum/README.md. BUILD_VOLUME tests/vegetation/terra_tree_materials_test.py passed for 40 charts. Exported all ten glTF files and checked cached re-entry, near-only relief and common normal maps with recheck87.py after excluding non-leaf moss from the leaf assertion. species87.py staged each preset. Initial default selected spruce, restored oak priority and verify87.py passed twice. Only oak verified visually. Main integration still needs shared API evidence.

### 2026-12-03 — Register missing museum dependencies and specimen ownership

Stage ca33a586d0324bcdbea10ed97c31fb1308f17c21. docs/agents/feature-policy.json, docs/features/museum-macro.json and docs/devlog/systems.json now describe the five previously uncovered files and three museum dependencies. Python 3.12 site check passed for 111 entries. Strict API and evidence review remains open.

WebKit Retina regression in progress. Published WebGL 2 walk lost context in frame warmup at 4036x2472 on a 2018x1236 CSS viewport. Check cold and repeat launches, focus and loss handling.

Stage 6766377337f58e8881fa14a1cdceb9e1956e5388. apps/renderbench/main.cpp, engine/platform/web/PlatformWeb.cpp, engine/render/Renderer3DModels.cpp, tests/render/museum_retina_browser.cjs. The 15s WebKit timeout persisted at 960x540 and cleared on the colour-only MACRO route, with authored geometry and PBR retained. Opt-in web buffer budget 1440000 pixels for museum. Focus check and promise handling for pointer lock. BUILD_VOLUME web-build aiverse_renderbench passed. Playwright regression on site preview 2018x1236 DPR2 reached a healthy interactive frame on cold and repeat (WebKit 52543/47048ms, Chrome 65802/64928ms). No device Safari test. Public verification next.

Roof coast in progress. Compare two fixed Metal roof views and entry cost with bounded TerraWeave woodland, rocky islands and a NEREID ocean.

9833748f9a64f543ac789001e7089591a1331a4d — apps/renderbench/{Bench,BenchTerra}.h, tools/renderbench/{museum_arch,museum_showcase}.py, tests/render/museum_coast.py, docs/features/museum-macro.json, docs/devlog/systems.json. Metal renderbench built on BUILD_VOLUME. Coast export test passed. Film7 roof105old vs roof111, 1280×720 full, 40 warmup + 60 samples/view, GPU median 30.67 → 8.60 ms and 31.80 → 16.79 ms. Roof111entry, 240 stair frames, GPU p95 14.55 ms, CPU maximum 11.54 ms, zero Luma misses. Roof111clip 210 frames decoded. Wider 300-frame route starting at y=12.91 showed 108 Luma misses near the landing. Next move the room fade to the top of the door openings. Strict museum-macro readiness still blocked by 13 evidence issues. No release claim.

d69814b194d986582a67632bb0e904aab09ae1e5 — tools/renderbench/museum_showcase.py. tests/render/museum_coast.py passed. Film7 roof112fullentry, full Metal 1280×720, 50 warmup + 300 measured frames, eye y=12.91..17.06. Both passes zero Luma misses and zero cluster overflows. First benchmark run hit a 2000.63 ms CPU outlier in receiver and model passes with synchronous pipeline creation. Repeat CPU max 13.14 ms and GPU median/p95/max 10.78/15.32/19.62 ms. Next verify first traversal in the interactive asynchronous walk and close the shared evidence gate before shipping the coast.

57b79385301f93f5835149581e16e7f389ced7f4 — follow-up Metal walk validation for d69814b19. Corrected the stale tree asset reference in the film fixture only (oak12/oak.gltf). Film7 roof112/walk.json, interactive --walk autopilot at 1280×720 full from the 11.25 m landing. 12/12 waypoints, grounded at 15.395 m, zero missed Luma frames. 224 presented frames p50/p95/p99/max 8.282/11.978/21.881/27.285 ms. One over 25 ms, zero over 50 ms. Separate synchronous benchmark roof112fullentry: 300 frames, zero missed Luma compositions, cold max CPU 2000.63 ms, repeat max CPU 13.14 ms. Further work: cold synchronous prewarm and shared release evidence.

Coast follow-up in progress. Reuse TerraWeave meadow export and instanced fields, compare crown coverage, water continuity and Metal cost on the same two roof cameras.

6e250ed91bc15ea865785236e0dd51b15d6840ab — tools/renderbench/{museum_meadow,museum_showcase,museum_terra}.py, engine/world/TerraWeaveArborMesh.h, engine/render/Shaders.h, tests/render/museum_coast.py, docs/devlog/systems.json, docs/features/museum-macro.json. First Arbor test caught an attachment change outside compact conifers, corrected and reran tests/terraweave_arbor_test.cpp (c++ -std=c++20 -O1 -I.) PASS. First streamed field rejected a nested LOD chain, fixed and covered by tests/render/museum_coast.py PASS. Native exporter 12 patches, 1662 instances, 3 shared prototypes. Metal 1280x720 full film7 roof124, 40+60 per view, Coast GPU median/p95 10.06/15.16 ms, East 14.23/20.69 ms, roof124fullentry 50+300 GPU 10.75/14.91 CPU 5.18/8.53 ms. roof124clip 210 frames 30fps. Fixture on staged museum, not a clean full export. Thin horizon still visible. Next verify other backends, recheck PM cost, resolve open PR audit before main.
