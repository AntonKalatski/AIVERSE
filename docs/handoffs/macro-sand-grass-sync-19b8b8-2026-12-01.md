# MACRO Sand & Grass — synchronize Stage 19B8b8

2026-12-01; destination demo/macro-sand-grass-20261201 (758f640d6c3c5619d945bb36405dcf315d80719c); incoming feature/macro-microgeometry-20261130 (3fee5f6b99c67c762454c40c05ec39388c85c893); common ancestor a89af24ae49e70076a52b4be47111d8564bb9b42.

## Integration
A two-parent merge retains the demo's latest dense-grain layout 5, optional two-sided fine relief, improved sun/sky and metric local shadows, generated landscape, flight controls and forward WindRig/thin-sheet/dynamic-GI path. Incoming nine commits include native temporal receiver MRT, CPU instancing/MDI, GPU-selected STRATA and optional fused Metal ICB, common automatic detail selection, and PRISMA MACRO Focus (opt-in).
- Shared renderer screen-policy helper retains bounded first-party WindRig margin for ordinary draws. Native receiver/ICB admission continues to exclude unsupported deformation and bindings.
- Preserve demo's native material-family tier counters and incoming conservative uncertain history for GPU-selected occluders.
- Height/composite shader composition retains both new fine-relief normals and upstream CPU ICB height texture argument guard.
- Retain both branches' CPU shader/focus and native fixture cases and documentation.
- No feature flags enabled implicitly in the demo; existing incompatible receiver, graph, GI and ICB combinations remain guarded.

## Verification
Source-level three-way merge of divergent files, explicit conflict resolution. No native build, shader compilation, physical Metal run, visual or performance acceptance in this connector environment. The feature branch and main are unchanged; native acceptance remains necessary before merging into main.

## Mac update and launch
```bash
cd "$HOME"
K="$BUILD_VOLUME"
[ -d "$K" ] || K="$BUILD_VOLUME"
cd "$K/AIVERSE-macro-sand-grass"
git fetch origin demo/macro-sand-grass-20261201
git checkout --detach FETCH_HEAD
bash demos/macro-sand-grass/run.command review
```
For the existing paired-capture gate, use stills instead of review. Prior handoff and README describe current scene and limitations.
