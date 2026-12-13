# MACRO Sand & Grass demo — handoff (2026-12-01)

Branch: demo/macro-sand-grass-20261201. Base:
a89af24ae49e70076a52b4be47111d8564bb9b42 (MACRO Stage 19B8a).
No main or feature-branch merge.

## Delivered

- tools/renderbench/macro_sand_grass.py: seeded metric glTF/PNG generator,
  sand/soil partitions, actual short curved grass blades with inward lean
  and a designated close-up leaf, seven cameras, Auto/Off recipes, tour,
  asset manifest. All texture data generated locally. Sand uses granular
  layout4; grass uses normalHeight. No changes to the runtime MACRO shader
  or ECS contracts.
- apps/renderbench/Bench.h: explicit macroMode=auto|off recipe opt-in;
  require at least one valid imported profile. Auto requests projected
  detail selection, Off clears only imported MACRO profile; native tier
  counts and model error included per measured frame. Existing recipes
  without macroMode preserve their current behavior. --macro-review
  uses existing orbit camera with zoom/preset/orbit controls; presentation only.
- apps/renderbench/CameraTour.h: bounded opt-in minDistanceMetres
  in [0.001,0.01], default 0.01 unchanged.
- apps/renderbench/main.cpp: review controls in window title.
- tools/renderbench/verify_macro_sand_grass.py: asset/map bounds, binding,
  dimensions/hash, camera scale and A/B capture activity checks.
- demos/macro-sand-grass/run.command, README.md: external-volume runner,
  requirements, maps, scene controls, limitations.

## Acceptance

NOT RUN in connector environment: Python generator, Python verifier,
native build, GPU shader compilation, interactive review, Metal captures.
No release readiness or measured performance claims. On Mac:

    git fetch origin demo/macro-sand-grass-20261201
    git worktree add --detach $BUILD_VOLUME/AIVERSE-macro-sand-grass origin/demo/macro-sand-grass-20261201
    cd $BUILD_VOLUME/AIVERSE-macro-sand-grass
    bash demos/macro-sand-grass/run.command assets
    bash demos/macro-sand-grass/run.command review
    bash demos/macro-sand-grass/run.command stills

The runner places generated assets and build on BUILD_VOLUME. Review captures
are not generated until stills. Native gate requires actual close-up
analytical route and changed central crop, and rejects incomplete reports.
Compare visuals, camera motion, silhouettes and depth stability on device.
The counts are scene-global (not per-material proof); no GPU performance
or aesthetic threshold is implied.

## Limits / next

Sand normal-derived substrate plus granular microgeometry; the diagnostic
sand height cannot be bound to current granular mode. The blade surface
normalHeight uses explicit linear height and normal maps; narrow tapered
curved charts approximate their metric, native admission may fall back.
Thickness/direction are authoring maps and remain unbound. Grass roots
are real static geometry; no wind/vertex deformation or translucent leaf
shading certified. Existing positive-depth/silhouette limitations apply.
No claim of unrestricted microscopic detail; bound authored minimum
appearance scale and finite depth/coverage precision. No broad renderbench
regression, Vulkan, GL or mobile acceptance. First run asset gate then
native stills, inspect results and improve art/shading as needed.
