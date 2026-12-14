---
name: aiverse-hot-reload
description: Reuse AIVERSE stage and atomically activate validated host settings when working on native game projects and reusable engine tooling.
---

# hot-reload

Read `docs/native-toolkit.md`, `libraries/include/aiverselib/runtime/HotReload.h` and the matching catalog entry.

1. Stage with parser returning optional settings and a validator. Commit only at a safe point using expected revision. Failed staging clears pending data and preserves live settings. Handle parser exceptions in the host. Never hot-reload deterministic gameplay state using a filesystem clock; replicate gameplay changes through Commands.
2. Use the existing engine/library implementation rather than copying algorithms into a game.
3. Follow `examples/libraries/toolkit/schema.json` and `tests/libraries/toolkit_tools.py` for generators/tools; `tests/libraries/runtime_tests.cpp` for runtime APIs.
4. Run `python3 tests/libraries/toolkit_tools.py`, `python3 tests/libraries/run.py` and `python3 tools/libraries/catalog.py check`. For native integration also run `tests/libraries/native_consumer.py`.
5. Preserve deterministic state, ordered iteration and normal Command routing. Re-run restoration tests when integrating gameplay state.

Headers link through `AIVERSE::lib_hot_reload`; engine adapters/generated modules use
`AIVERSE::lib_hot_reload`. Keep host clocks, UI and hot reload outside simulation.
Report exact tested coverage and platform limitations. Do not claim generated scaffolds
contain the project's gameplay behavior or that a generic reference selector is a complete schema.

Build selection: `AIVERSE::lib_hot_reload`; native OBJECT modules call
`aiverse_native_use_libraries(target hot-reload)`. Only this header library and its
declared dependencies are selected. See `skills/catalog.json` for dependency and responsibility routing.

## LivePatch — paused debug sessions

Read `docs/livepatch.md`, `engine/livepatch/LivePatchSession.h` and `engine/livepatch/LivePatchSettingsAdapter.h` before connecting an owner. Reuse its existing settings/resource publication and rollback. Require a verified build/project/session/epoch, tick, base revision, authenticated payload and explicit local preview/accept/rollback. Do not mount arbitrary remote packs, execute untrusted code or resume a preview with unresolved rollback. This stage supplies a portable coordinator and typed settings adapter only; no runtime listener, UI or actual GPU resource integration is verified.

### LivePatch CPU/GPU Auto

Reuse `engine/livepatch/TextureAuto.h`, the existing Texture Graph evaluator and `AppearanceAssetRegistry::publishCpuTextureGraphSnapshot`. Do not add a separate image cache. Choose the resident GPU path only for eligible healthy devices and sufficient work; otherwise use bounded CPU generation. Drain failed GPU preparation before CPU fallback, never fallback after publication or indeterminate mutation. Preserve exact owner/version, prior Material pins, pause and explicit acceptance/rollback. Baseline Web has no worker guarantee. Stage 5 source added; platform tests and catalog verification not run.

### LivePatch ready-made textures

Use `tools/agent_bridge/pack_texture.py` and `engine/livepatch/ImportedTexturePatch.h` for the LPIMG1 Texture proposal; see docs/livepatch.md Stage 6. Reuse bounded decodeTextureGraphRaster and the same CPU publication and rollback owner. No arbitrary paths, custom code, alpha-policy changes or new texture cache. Respect equal square 8..1024 maps and encoded/decoded aggregate budgets. Source integration only; hardware and catalog validation pending.

### LivePatch Shader Graph

Use `engine/livepatch/ShaderGraphPatch.h` and docs/livepatch.md Stage 7. Reuse the existing material graph compiler and Renderer3D pipeline validator; keep the prior appearance and pins until explicit accept/rollback. Only publish after Ready and exact material identity recheck. Do not send raw shader source, external texture dependencies or vertex outputs. Do not destroy cached pending pipelines from the transaction. Source integration only; real GPU and catalog validation pending.

### LivePatch SPECTRAFX

Use engine/livepatch/EffectPatch.h and existing ParticleSystem liveAppearanceTarget/publishLiveAppearance for eligible CPU billboards. Never redefine a running effect to preview a visual-only change: define() removes live particles. Preserve particle and emitter state, exact effect publication/version, original appearance and pause/rollback. No GPU pool, volume or effect graph replacement in this stage. See docs/livepatch.md Stage 8. Native tests and catalog verification not run.


### Dedicated GPU/twin billboard LivePatch
Use gpu-effect:PUBLICATION from MARKUP, matching payload publication. Dedicated SpectraFxHybridEmitter owns render-only state; SpectraFxHybridPlayback resolves current owners, not cue keys. Use existing Effect adapter and paused owner transaction. Do not edit authored config, particles, shared GPU pools or renderer resources. Reject crystals, volumes, suspended/empty/retired owners and invalid composed radius. Stop/fallback invalidates publication; rollback requires next version. See docs/livepatch.md Stage 9. Native acceptance and catalog verification pending.


### Independent gas volume LivePatch
Use volume-effect:PUBLICATION from MARKUP and exact matching payload identity; size must equal 1. VolumeInstance owns optical override, SceneVolumeWorld resolves resident independent gas volumes, renderer composes material without changing gas grid or sources. Do not edit shared material or replace volumes for appearance-only correction. Coupled particle graphs excluded. Reset invalidates publication. See LivePatch Stage 10. Native acceptance and catalog verification pending.


### Shared GPU billboard LivePatch
Use gpu-effect:PUBLICATION from MARKUP for individual shared arena source. Never edit shared authored appearance or migrate/restart the arena. Compose per-slot tint/size via generation-safe handles, neutralize stale/detached slots, sample after compaction. Publish checked texture outside encoders on normal and paused frames. On appearance upload/draw failure refuse preview verification; do not trigger simulation recovery. Rollback uses next owner revision. Exclude analytic crystals and graph pools. See LivePatch Stage 11; native acceptance/catalog verification pending.


### Volumetric particle graph LivePatch
Use volume-particle-effect:PUBLICATION from MARKUP, matching payload, size=1. SceneVolumetricParticleWorld owns per-entry appearance; pass optical tint to ComputeParticles volume draw only. Keep particle state, emission, culling, sorting and geometry unchanged. GLSL/MSL uniform layouts must agree. Both inline and depth composition must verify edited draws; do not capture failed preview. Exclude coupled gas/particle graph and graph pools. Native acceptance/catalog verification pending.


### Graph GPU-owned procedural pool LivePatch
Use gpu-effect:PUBLICATION for marked sizeFixed sources, size=1. GpuPoolWorld owns logical source appearance; preserve full uint64 token in four numeric lanes of compact records, bounded 16-entry lookup in procedural draw uniform. No per-source simulation or draw, no GPU readback, no use of group count as source count. Prepared replay uses published view; reject expanded/custom-material/CPU-owned paths and size edits. See LivePatch Stage 13; native acceptance/catalog verification pending.


### CPU-owned procedural graph pool LivePatch
GpuPoolWorld opts into hostGraphSourceTokens. Append two uint32 per physical slot after existing capacity spawn index words, check offset upload, and dirty on changes/restore. Do not mix compact ordinals and physical slots. Preserve 40-byte record ABI, existing compute binding count, draw-only source tint lookup and budget charge. No extra storage for dedicated/custom/volume paths. See LivePatch Stage 14; native acceptance and catalog verification pending.


### Expanded/custom graph pool LivePatch
Use the optional 56-byte expanded record only for pool source metadata; do not overwrite graphData or change compact/volume/ordinary particle ABI. Match generated GLSL/MSL vertex attributes and draw uniforms. Apply generated material tint to final output, not arbitrary graph inputs. Charge expanded allocation and growth, preserve size=1 and independent publication. See LivePatch Stage 15; native acceptance/catalog verification pending.


### Coupled gas/particle LivePatch
Use one volume-effect publication for the complete eligible pair. VolumeInstance owns the optical value; SceneVolumeWorld passes it to the dedicated particle graph at draw only. Do not edit drag/deposit, fields, particles or clocks. Keep size=1, reject unsupported/depth-mismatched paths. Verify gas and particle contributions (including detached depth) after edit and neutral rollback, even when the HDR contributor is omitted. See LivePatch Stage 16; native acceptance/catalog verification pending.


### Future-birth graph pool emission LivePatch
Use emission-effect:PUBLICATION from MARKUP, exact emission version and bounded absolute rate, lifetime, speed. Apply source-local override; do not redefine or restart graph, reset scheduler carries, mutate group desc, or overwrite existing/queued seeds. Host slot ages follow seed lifetime, GPU allocation estimate stays conservative and ordered. Size/appearance are separate. No simulation step during preview; future changes are visible after accept/resume. See LivePatch Stage 17; native acceptance/catalog verification pending.


### Scheduler-native emission LivePatch
Use spawn-effect:PUBLICATION for dedicated auto-spawn GPU/CPU twin and shared arena scheduler sources. Validate actual particle rate units, lifetime/speed/spread; mutate existing scheduler settings without configure/reset, preserving carries, RNG, previous pose, startup burst, caps and stats. Do not edit authored config or existing particles. Reject authored CPU fallback and manual-only dedicated emitters. Reset invalidates identity. See LivePatch Stage 18; native acceptance/catalog verification pending.


### Version-isolated particle program migration
Use program-effect:PUBLICATION and validated particleProgram v1 only. Preserve old immutable VM and source identity, allocate successor within group/memory budgets before switching future births. Reject new parameter lanes, GPU-owned allocation, collision, birth random and active appearance override in first version. No graph redefine, old particle state or scheduler reset. Rollback before new births and retire with existing GPU fences; drain private group on detach. See LivePatch Stage 19; native acceptance/catalog verification pending.


### Multi-generation VM migration
Keep original shared group plus at most four private generations. Route births to newest immutable program; preserve prior groups until exact host drain or checked GPU zero-alive/full-free proof for current birth epoch/capacity. Do not retire by estimated lifetime or frame count. Bound proof requests, retire via GPU fence, kill all retained generations on explicit stop. Paused rollback restores immediate prior route; normal frame closes rollback. No cross-generation optical edits or arbitrary graph replacement yet. See LivePatch Stage 20; native acceptance/catalog verification pending.


### Cross-generation appearance
Treat original plus retained private program groups as one source appearance owner. Preflight each published group and its bounded tint table before changing the source revision. Apply the same generation-safe token and RGBA to all groups, acknowledge every required draw (or explicitly published empty stream) in the same frame, never accumulate receipts across frames. Accepted tint follows future compatible program successors. Keep size=1, no particle/VM mutation. See LivePatch Stage 21; native acceptance/catalog verification pending.


### Entity effects layer (fx-entities)
Use Kind Effect target fx-entities with {version, spectraFx} to add, replace or remove data-declared effects of objects on a pause (layer read after rules and map). Version must equal the listed layer version; names must already resolve. Presentation only; quiet re-adopt (no spawned cues, old particles fade). See docs/livepatch.md Stage 49.


### Compatible full graph migration
Use graph-effect:PUBLICATION with bounded graph v1/v2 and explicit overrides. Compile with no resource reader, preserve existing data bindings and parameter names/slots (widen only), initialize new named lanes. Store compiled recipe per private generation and use current schema for future births and subsequent program edits. Preserve source values on rollback, original definitions and old particles. Never bypass GPU eligibility or silently approximate unsupported curves/modules. See LivePatch Stage 22; native acceptance/catalog verification pending.


### Runtime VM curves
Use {"curve":[[0,1],[0.5,2],[1,0]],"t":{"var":"ageNormalized"}} in particleProgram expressions. Default t is normalized age, two to eight finite ordered normalized keys. Compile to bounded internal CurveSegment opcode; preserve CPU/Metal/Vulkan stack semantics and ABI. Assign to size, velocity components, tint or attributes using existing action semantics; do not silently reinterpret legacy FxRange curves or replace existing particles' programs. Existing fade and GPU instruction limits still apply. See LivePatch Stage 23; native acceptance/catalog verification pending.


### Legacy GPU over-life curves
Preserve CPU deterministic sizeOverLife/color 32-sample nearest LUT and FxRange drag new-age reciprocal damping. Use optional immutable graphSources tail after material selectors, no extra binding. Evaluate size before culling and color before packing. Keep default GPU fade/constant drag path unchanged. Reject random curves, emitter-time birth ranges and collision/depth/volume combinations. Charge payload in initial/growth budget; reconstruct CPU fallback keys. See LivePatch Stage 24; native acceptance/catalog verification pending.


### PRISMA view-local live tuning
Use Kind PresentationSettings, prisma:PUBLICATION, exact {publication,version,effect,values}. Only encoded resident primary-view effects and bounded catalog-approved numeric/RGB fields. Apply sparse overlay after camera volumes, not setSettings/reset histories. Verify edited pass in next same-view resolve, restore prior sparse overlay on rollback. No HDR allocation mode, auto-exposure mode, shader/compositor graph, pass topology or resource paths. See LivePatch Stage 25; native acceptance/catalog verification pending.


### PRISMA HDR output policy
Use prisma-output:PUBLICATION and strict partial toneMapping/manualExposure/manualEV fields. Keep native/profile inheritance untouched; apply in HDR composite, preserve valid auto history during live manual override, reuse valid meter on pending return to auto. Require actual HDR composite and exposure receipt if edited. Do not equate operator toggle with HDR allocation switch. See LivePatch Stage 26; native acceptance/catalog verification pending.


### PRISMA HDR format migration
Use prisma-hdr:PUBLICATION only for listed fixed-resolution compatible views. Preflight opposite color format, existing depth and base composite before publication; keep both scene colors until preview/rollback resolved and fence-retire unused reserve. Other post targets remain lazy; verify actual format and same dimensions/tier plus compatible encoded passes, never accept fallback. No temporal/upscale/compositor/sky/fog/underwater migration in this stage. See LivePatch Stage 27; native acceptance/catalog verification pending.


### PRISMA post graph replacement
Use prisma-graph:PUBLICATION with exactly {publication,version,shaderGraph} (postfx domain, <=64 nodes, <=4 already resident textures) or {publication,version,compositor} (existing compositor schema, only cameraInputs the live compositor already reads). Only listed targets: the view must have encoded the graph or every compositor pass. Replace, never add/remove effects or compositors. Read the listed current graph or the authored source first and send the complete replacement. Preparation builds candidate pipelines through Prisma's existing composite/program caches; receipt is the exact graph text or full compositor pass count on the next same-view resolve, rollback restores inheritance. Commit the authored postfx change separately; the live patch is runtime-only. See LivePatch Stage 29; native acceptance pending.


### Carry-over and gameplay-Lua policy
The running build is never the source of truth. After the device reports accepted, record the source change with livepatch_record_project_patch (repo-relative files + diff), apply it to the project branch, build and test, then livepatch_mark_project_patch applied → carried_over. Gameplay logic is C++ under native/ (docs/native-modules.md); Lua only for UI under ui/. Run tools/agent_bridge/lua_policy.py on the project. Mobile logic edits may use a preview-only data equivalent, or the module's Lua twin: send the edited native/<module>/<id>.twin.lua as Kind Logic target lua:<id> (payload = whole source, "static" = C++ again; docs/livepatch.md Stage 39), make the same edit in the C++ and carry both files over together. An accepted lua:<id> edit owes that C++ port (LivePatch Stage 45): the project patch must carry the twin with exactly the accepted bytes plus the module's C++ change, and carry_over.py needs --parity-cmd "aiverse_headless --project . --lua-twin-parity" so carried_over records a passing parity report. See LivePatch Stage 30.


### LivePatch object edits
Kind Object, target entity:INDEX:GENERATION or world; build payloads with tools/agent_bridge/pack_object.py (set Component.field, spawn TYPE:OWNER:X,Y,Z, remove). Only registered writable fields (objectPatchSchema / Simulation::liveEditFields) are accepted; local, non-hosted, paused sessions only. The edit is a recorded player-0 command, so replays stay valid; rollback restores the snapshot. After accept, record the map/config change with livepatch_record_project_patch. See docs/livepatch.md Stage 31.

### LivePatch model and sound uploads
Kinds Model (target model:TYPE_ID[:INDEX], single-file glb/obj/fbx/ply/stl/vox matching the authored source extension) and Sound (target sound:NAME, 1..8 WAV/OGG/MP3/FLAC clips). Build packets with tools/agent_bridge/pack_asset.py; never send paths. The device validates with the engine importers and publishes through GameView::reloadModelSources (in-memory source override) or AudioEngine::replaceSoundClips; rollback restores the previous override/clips. After accept, record the asset file and reference diff with livepatch_record_project_patch. See docs/livepatch.md Stage 32.

### LivePatch live data reload (rules tuning, module config)
Kind Logic, target `rules` or `native:<id>` (logicPatchTargets / Simulation::liveDataOwners). Build payloads with tools/agent_bridge/pack_logic.py (`rules --set TYPE:FIELD=VALUE`, fields health.max/armor/regen, move.speed, sight, cost.time, cost.<res>, weapons.<n>.range/minRange/damage/cooldown; `native:<id> --config FILE`). The device re-parses the rules with loadRules and refuses structure changes; values update in place; current object state is not migrated. Recorded as player-0 chunk commands, so replays and save states reproduce it; rollback restores the snapshot. After accept, record the rules.json/config diff with livepatch_record_project_patch. See docs/livepatch.md Stage 33.

### Logic edits become C++ (carry-over)
For a gameplay logic change requested in MARKUP: generate the module with tools/agent_bridge/native_module.py new --project DIR --id ID --param NAME:KIND=DEFAULT[:MIN] --bundle bundle.json, write the logic between the LOGIC markers (never gameplay Lua), and tune its parameters live with Kind Logic target native:<id>. After the device accepts, livepatch_record_project_patch with the bundle's files/diff, then tools/agent_bridge/carry_over.py --project DIR --patch-id ID --bundle bundle.json --build-cmd "..." (branch livepatch/<id>, verified, committed, built and tested) and report applied/carried_over with livepatch_mark_project_patch. See docs/livepatch.md Stage 34.

### Desktop C++ hot reload (Debug)
Configure the desktop Debug build with -DAIVERSE_NATIVE_HOT_RELOAD=ON; rebuild the module target aiverse_native_<id>_hot (writes <build>/livepatch-modules/<id>.<ext>); propose Kind Logic, target code:<id>, payload {"code":"<sha256 of the library>"} (or {"code":"static"} to go back). The client offers libraries from AIVERSE_LIVEPATCH_MODULES (default livepatch-modules). The swap keeps NativeState; refused when hooks/live-edit fields/config support change or adoptState refuses. Never on iOS/Android or Release. The persisted form is still the carried-over C++ (Stage 34). See docs/livepatch.md Stage 35.

### Web Debug: code:<id> through WebAssembly side modules
Only the opt-in dynamic flavour loads code in a browser: configure the web Debug build (emcmake) with -DAIVERSE_NATIVE_HOT_RELOAD=ON (every object -fPIC, the client linked -sMAIN_MODULE=1; Debug only). Rebuild the module with the SAME build tree (same emsdk): target aiverse_native_<id>_hot writes <build>/livepatch-modules/<id>.wasm (side module, no debug info, at most 8 MiB). A browser has no build folder, so upload it: MCP livepatch_upload_module(module_id, wasm_base64) returns sha256 and the payload; then livepatch_propose Kind Logic, target code:<id>, payload {"code":"<sha256>"} (e2e_agent.py --module FILE does both). The device fetches exactly that hash from /v1/module, checks it, stages it in its in-memory livepatch-modules folder and shows the proposal; preview/accept/rollback as on desktop. Network matches still refuse code:. The page origin must be allowed on the bridge: run_bridge.py start --web-origin https://HOST:PORT. See docs/livepatch.md "Web: code:<id> through side modules".

### Android / iOS: check now or rebuild from the same tick
A mobile build never loads code. For a logic edit on such a device, propose Kind Logic with the data equivalent as the payload (pack_logic.py: `rules --set ...` or `native:<id> --config FILE`) and `options=["preview","relaunch"]` in livepatch_propose. The owner chooses in MARKUP: "Check now (preview)" applies it through the normal preview/accept transaction (receipt option preview; never the persisted form), or "Rebuild and check from this tick" uploads a relaunch bundle (receipt status relaunch). Then: write the C++ module (native_module.py), livepatch_record_project_patch, carry_over.py, build and install the commit, livepatch_mark_relaunch built, `tools/agent_bridge/relaunch.py fetch` + `android-deploy --package PKG` (iOS: copy the bundle to the app's Documents/livepatch/relaunch.lprl), start the app. The rebuilt build restores the snapshot paused at the same tick and writes livepatch/relaunch-parity.json (log line LIVEPATCH RELAUNCH PARITY); record it with `relaunch.py report` / livepatch_mark_relaunch restored. A snapshot with a desktop code:<id> swap is refused. See docs/livepatch.md Stage 36.
