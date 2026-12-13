# Renderbench MACRO local sun map: fallback cascade and footprint coverage (2026-12-11)

Branch `claude/project-thread-xccao3`. Path: `apps/renderbench/Bench.h`.

## Problem

With `macroShadowRadius`, renderbench shrinks the near sun map to a few metres
(or 0.12 × `macroShadowMinRadius` when all four view corners hit `reviewGround`).
The shader treats receivers outside the near map as fully lit unless a far
cascade exists (`shadowCascadeAt`). Close soil/grass views therefore showed
hard bright parallelograms (the map square projected along the sun), cut-off
blade shadows and light leaf shadows.

## Change

- If a look sets `macroShadowRadius` but no `sunShadowCascade`, enable a
  fallback far cascade of radius max(8 × macroShadowRadius, 24 m) at 4096.
  The report records `macroShadowFallbackCascade`. The existing near/far blend
  at the near-map edge is reused. An authored `sunShadowCascade` wins.
- In the ground-close detail mode, centre the local box on the ground footprint
  actually seen (eye + four corner hits) and enlarge the radius, in
  detail-radius steps up to `macroShadowMinRadius`, to contain it. Re-anchor
  when the footprint leaves the box.

## Evidence

- Linux clang++ C++20 `-fsyntax-only -Wall` on `apps/renderbench/main.cpp`: PASS.
- Native build, Metal run, before/after captures: NOT RUN (needs the owner's
  `v-r06*.json` scenes on Mac).

## Next

Run on Mac the owner's command for `v-r06.json` and `v-r06-soil-daylight.json`
(camera 3) before/after; then virtual sun shadow maps integration replaces this
fallback for MACRO receivers.
