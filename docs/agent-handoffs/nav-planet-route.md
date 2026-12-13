# NAV planet polish (4.1.0) handoff: smooth planet routes and route following

Branch `nav-psmooth`. Code commit tested: `3f8e3102` (this handoff is a separate commit on top). Not pushed, not
merged; the integrator squashes into `main` and updates `docs/nav.md` ("Planets"), `docs/devlog/systems.json` and
`docs/features/*.json` (not touched here). A sibling branch works on planet levels of detail / incremental HPA*.

## Files

- `engine/nav/SphereRoute.h` (new, header-only): smooth turns, chain walks, distance sampling, route follower.
- `engine/nav/GpuSphereRoute.h` (new): `GpuSphereRoutes`, kernels `Sample`, `WalkCube`, `WalkGeodesic`.
- `engine/nav/SphereNavigation.h`: one change in the smoothing area. New public `uint32_t surfaceStep(int u, int v)`
  inserted just before `lineWalk` (8 lines, hunk `@@ -484,0 +485,8 @@`), and `lineWalk`'s inline surface-step loop
  (3 lines) replaced by a call to it (hunk `@@ -497,3 +505 @@`). Results unchanged (nav_sphere and the stage 3e GPU
  fixture pass as before). Nothing in HPA*, costs or dirty tracking was touched.
- `tests/libraries/nav_sphere_route.cpp` (new) + `CMakeLists.txt` target `aiverse_nav_sphere_route_tests` (with
  `engine/spatial/CubeSphere.cpp`), ctest `nav_sphere_route`, LABELS `NAV`, right after `nav_sphere`.
- `tests/render/nav_gpu_sphere_route_fixture.h` (new); `tests/render/nav_gpu_fixture.h`: one `#include`, one
  `runSphereRoutes(d);` after `runSphere(d);`.
- `engine/spatial/*`: unchanged (only `sphereTangentToward`, `cellFromDir` and the GPU cellFromDir functions are used).

## API (namespace `aiverse::nav`)

- `SphereSmoothParams {radius, tries = 4, maxPieceChord = 1/8}`; radius in unit-sphere units (radians for small
  values; divide metres by the planet radius). 0: sharp corners.
- `smoothRouteTurns(nav, SphereRoute, params)` -> `SphereSmoothRoute {pieces, corners, cells, startDir, endDir, length,
  cell, unverified, failedCorners, replans}`.
- Batch form (the GPU path): `planSmoothRoute(nav, route, params, demoted)` -> `SphereRoutePlan {pieces, candidates,
  chains, demoted}`; `walkSmoothCandidates(nav, plan)` (CPU) or `GpuSphereRoutes::encodeWalkCube / encodeWalkGeodesic`
  over `packGpuSphereRouteWalks(nav, plan, params)`; `assembleSmoothRoute(nav, route, plan, clear(c))`; demote
  `failedCorners` and repeat until empty (exactly what `smoothRouteTurns` does).
- `SphereRoutePiece {kind (leg / fillet / link), corner, p0, p1, p2, normal, w, t0, t1, start, length}`,
  `SphereCorner {vertex, requested, radius, tangent, candidates, tried, sharp, blocked}`.
- `sampleSmoothRoute(route, s)` -> `SpherePose {dir, heading, segment (piece), end}`; `sphereRoutePose(piece, t)`,
  `sphereRoutePoint`, `sphereRoutePieceAt`, `sphereRouteChord`, `sphereRouteWalk`.
  GPU: `GpuSphereRoutes::encodeSample` over `packGpuSphereRoute(pieces)` + `gpuSphereRouteSampleParams`.
- `followSphereRoute(route, agentDir, progress, SphereFollowParams)` -> `SphereFollow {progress, offset, speed, piece,
  nearest, target, heading, replan, arrived, linkReady, link}`. `SphereFollowParams {lookahead, corridor, searchBack,
  searchAhead, arriveRadius, steer (SteerParams: maxSpeed, slowRadius)}`, zero fields default to multiples of the
  route's cell step (2, 3/2, 1, 4, 1/4). `sphereStepAlong(dir, heading, dist)` moves an agent (normalised tangent step).

## Rules and guarantees

- **Fillet.** At corner V (both legs surface legs) with unit tangents u1 (toward the previous vertex), u2 (toward the
  next), cos 2a = u1 . u2: in the gnomonic plane at V the circle of radius r tangent to both legs touches them at
  d = r cos a / sin a. It is the rational quadratic Bezier (V + d u1, V, V + d u2) with weight w = sin a; sphere
  point = normalize(X(t)). Tangency at both ends is exact; geodesic curvature = 1 / r up to gnomonic distortion
  (order d^2 + r^2) and Q16 rounding.
- **Clamping.** d <= 15/32 of a leg's chord if the leg's other end is a corner too, else 31/32 (fillets never
  overlap and never pass a leg's end); achieved radius r' = d sin a / cos a. Sharp when cos a < 1/128 (straight
  enough), sin a < 1/128 (U-turn) or d < minStepChord / 4.
- **Clearance.** Chains: one per corner, from the boundary on its incoming leg (midpoint when that leg's other end is
  a corner, else that vertex) to the boundary on its outgoing leg; plain legs between non-corners are their own
  chains; link hops are one unwalked piece. Candidates per corner: r, r/2, ..., r/2^(tries-1) (duplicates after
  clamping skipped), then sharp; the first clear walk wins. Walk: every piece at n = floor(chord * 4 / minStepChord)
  + 1 evenly spaced parameters (lineWalk's density), unnormalised point -> topology cellFromDir, every new cell by a
  legal surface step; clear when it ends on the chain's end cell. A corner whose sharp walk fails too (its sampling
  disagrees with lineWalk's) is demoted: kept sharp, the chains split at its vertex, planned again. A plain leg
  whose walk fails takes lineWalk's cells (or the path step) and counts in `unverified`. Result: `cells` is a legal
  cell walk start -> goal; never smoothed across a link (vertices next to a link are never corners).
- **Pieces / length.** Legs split to chord <= maxPieceChord, fillets into 8 parameter pieces; piece length = exact
  chord between its normalised ends (integer isqrt of raw differences). Length >= the straight chord start -> goal
  (triangle inequality); a fillet's chord sum is <= the corner it replaces (planar r (pi - 2a) <= 2 d) up to Q16
  rounding and gnomonic distortion: the documented overhead bound tested per route is 4 raw per piece (both routes)
  + sum of d^3.
- **Sampling.** Last piece with start <= s (binary search, starts strictly increasing), f = (s - start) / length,
  t = t0 + (t1 - t0) f. Heading: legs normalize(normal x dir), normal = the original leg's great-circle normal
  (exact raw cross product rounded once); fillets the projected curve derivative, computed scaled by 256 before
  rounding (the unscaled derivative lost up to 0.01 rad on small fillets).
- **Follower.** Nearest point among pieces overlapping [progress - back, progress + ahead], never past the next link
  hop: integer projection of the agent onto each piece's chord, then the pose there; least squared distance, first
  on ties. replan = offset > corridor; target at progress + lookahead clamped to the end and the next link takeoff;
  heading = unit tangent toward the target; speed = maxSpeed, scaled by distance / slowRadius near the end
  (steerDesired's rule), 0 when arrived; linkReady when the takeoff is within arriveRadius (the caller moves the
  agent to the link landing, piece p2, and sets progress to the piece end).
- **Determinism.** Fixed / integer only, fixed orders and tie breaks; no trigonometry (no GPU tables needed).
- **GPU twins.** Sampling (one thread per distance) and the clearance walks (one thread per candidate chain) are
  bit-identical on Vulkan and GLES (lavapipe / llvmpipe, below). Metal compiles from the same body (not run here).
- **GPU-TWIN exemption (for the area doc):** `followSphereRoute` is per-agent control logic (a few pieces per call,
  no bulk work) and carries `GPU-TWIN: exempt — per-agent control logic` in `SphereRoute.h`. Fillet construction
  (`planSmoothRoute`, a handful of Fixed operations per corner) runs on the CPU; its bulk part, the walks, is twinned.

## Tests (real commands and outputs, tree of `3f8e3102`)

CPU, new test:

```
g++ -std=c++20 -O2 -Wall -Wextra -I. tests/libraries/nav_sphere_route.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp engine/spatial/CubeSphere.cpp -o nav_sphere_route && ./nav_sphere_route
cube(12): cell step 0.0983, max kappa * achieved radius 1.0261
geodesic(11): cell step 0.0854, max kappa * achieved radius 1.0294
cube(40): cell step 0.0282, max kappa * achieved radius 1.1126
geodesic(36): cell step 0.0252, max kappa * achieved radius 1.0639
routes: 224 (26 link hops), 5534 candidate chains walked (120162 samples), demotion rounds 8, plain-leg fallbacks 4; dense samples 131296 (28 in blocked cells; sharp-corner routes: 28)
corners: 1796, filleted 1468 (clamped by legs 721, smaller radius after a blocked walk 9), sharp 328
curvature: max kappa * achieved radius 1.1126; joins: 15793 continuous (max 0.00152 rad), 336 sharp corners
length: min margin over the chord 0.000000, max overhead vs sharp 0.0000000, total saved vs sharp 7.79727
follow: 672 runs arrived (240110 ticks), max offset 0.859 cells, 215 off-corridor re-plan signals
time: smooth routes 0.13 ms per route (sharp 0.07 ms), total 1294 ms
nav_sphere_route: PASS
```

Checked per route (cube 12 / 40, geodesic 11 / 36; open, 12 %, 25 % blocked, 15 % blocked + 6 links): no failed
corner chain after demotion; legal cell walk start -> goal, link steps only at link legs, link pieces kept, no corner
on a link vertex; radius <= requested, no blocked fillet on open maps; discrete geodesic curvature (from headings)
<= 1.12 / r'; heading continuous at every non-sharp join (< 0.005 rad); length >= chord, <= sharp + overhead; batch
walks + assemble == lazy, repeat runs identical; 3 followers per route from starts perturbed by up to half a cell
arrive (link hops travelled) without a re-plan signal; an agent pushed 3 cells off the corridor (where no other part
of the route passes within 2 cells) gets it.

CPU, stage 3e test after the `surfaceStep` refactor: same command with `tests/libraries/nav_sphere.cpp` ->
`nav_sphere: PASS`.

GPU (NAV GPU runner built from this tree against the prebuilt engine, whole NAV fixture suite, exit code 0 on both):

```
<navgpu helper> <worktree> vulkan   (lavapipe)
NAV GPU sphere PASS: A* 80 (9 partial), flow fields 12 (8472 descents), HPA* 32 (costs, routes, refined paths), line walks 1933 (769 clear), smoothing 24 identical
NAV GPU sphere routes PASS: 48 smooth routes (251 fillets, 2 demotion rounds), 955 clearance walks (936 clear), 7692 pose samples identical
<navgpu helper> <worktree> gles     (llvmpipe, EGL surfaceless)
NAV GPU sphere PASS: A* 80 (9 partial), flow fields 12 (8472 descents), HPA* 32 (costs, routes, refined paths), line walks 1933 (769 clear), smoothing 24 identical
NAV GPU sphere routes PASS: 48 smooth routes (251 fillets, 2 demotion rounds), 955 clearance walks (936 clear), 7692 pose samples identical
```

(23 PASS lines per backend, no FAIL / SKIP.) Gates: `python3 tools/numeric/check_numeric_mode.py` -> `numeric mode
debt: ok`; `python3 tools/genre/check_engine_genre_free.py` -> no FAIL (existing debt only).

## Measured

- Smoothing cost: 0.13 ms per route with fillets vs 0.07 ms sharp (CPU, -O2, small planets, includes all walks).
- Curvature: max kappa * r' = 1.03 on coarse planets, 1.06 to 1.11 on finer ones: the excess grows as fillets get
  smaller in Q16 (d ~ 0.3 cell at a 0.028 rad cell), i.e. it is rounding, not gnomonic distortion.
- Heading joins: <= 0.0015 rad. Length: smoothing saved 7.8 unit-sphere units over 224 routes; never longer.
- Dense samples (1/16 cell) in blocked cells: 28 of 131296, the same 28 on the sharp-corner routes: legs grazing a
  blocked cell's corner between lineWalk's samples (stage 3e density), not introduced by the fillets.

## Limits / not done

- Clearance is sampled (4 samples per smallest step, like lineWalk), not exact; grazes inherited from lineWalk stay.
- Fillets are circles in the gnomonic plane: curvature exact up to distortion of order d^2 + r^2 (radians); radii are
  clamped by leg chords, so short legs give smaller radii (721 of 1468 fillets clamped in the test maps).
- Legs near half a great circle (antipodal vertices) are not handled specially (midpoint / interpolation degenerate).
- Precision: Q16 unit vectors; on very fine planets (cells under ~200 raw units) fillets fall under minStepChord / 4
  and stay sharp.
- Follower: CPU only (exempt, above); no velocity integration / acceleration limit on the sphere (callers use
  `SteerParams` and `sphereStepAlong`); no ORCA on the sphere.
- Metal kernels compile from the same source but were not run (no Mac here). The merged-tree Mac quick gate remains
  mandatory before main. `docs/nav.md`, devlog, feature JSON, skill and MCP/Studio exposure are left to the integrator.

## Next step

Integrator: review, add the "Smooth routes" paragraph and the GPU-TWIN exemption to `docs/nav.md` "Planets", run the
Mac quick gate on the merged tree, squash with the sibling planet branch.
