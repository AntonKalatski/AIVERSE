# TerraWeave Geometry Clipmap — stage 1 handoff

Branch: `feature/terraweave-geometry-clipmap-20261130`
Base main: `aa9a389d2ba9c6621df6f8abe200630080fcb143`
Topology implementation: `ef0efd64c44a7aeeac108b3aa211dd082fd600c4`
C++ test source: `76d78a4be300105cbea89e17e941ed169f51e27a`
CTest registration: `968882285a0562bcd66f57f52eb85c66adce1940`
API documentation: `c9dd489b6e01e4d0666b07711fbf74f7ca1d9531`
Skill update / stage source HEAD before this handoff: `57999f998bacbf5bf587363f7d9230dfe013f0df`

## Implemented

- `engine/render/GeometryClipmap.h`: generic immutable lattice plus five
  index variants; four shifted ring holes; exact 2:1 border segment topology;
  signed centimetre floor snapping; fixed-capacity per-camera planning.
- `tests/geometry_clipmap_test.cpp`: exhaustive supported template sizes
  and variants; non-degenerate triangles, winding, area, manifold edges,
  world-space seams and negative/multiple camera positions.
- `CMakeLists.txt`: `aiverse_geometry_clipmap_test`, CTest
  `geometry_clipmap`, CPU labels.
- `docs/terrain/geometry-clipmap.md`: native API, usage, seam/ownership
  contract and planned stages.
- `skills/world/aiverse-terraweave/SKILL.md`: existing skill extended;
  no changes to skill ID, packages or catalog registration.
- `docs/devlog/systems.json`: in-progress TerraWeave roadmap (first commit).
- `docs/agents/feature-policy.json` and `docs/features/terraweave-geometry-clipmap.json`:
  explicit feature ownership, public API and partial feature status.

The implementation is independently authored, not a copy of Terrain3D.
No runtime integration, new dependencies, simulation/serialization format,
or changes to existing terrain/collision render paths.

## Verification

- Executed independent JavaScript translation of the integer topology:
  all 25 quarter-size/topology combinations passed checks of triangle winding,
  exact total area, manifold edge multiplicity/orientation and boundary intervals.
  This was a mathematical/algorithm check, **not** a native build or CTest.
- C++ compilation, CTest, catalog generation/check, feature manifest checker,
  merged-tree Mac quick gate and real GPU/visual acceptance: **NOT RUN**.
  No native checkout in the execution environment (GitHub DNS unavailable);
  source was committed through the GitHub connector. No fabricated test report.
- CMake registration is source-only until actual configuration succeeds.

Focused verification on a Mac checkout, when QA starts:

```bash
git fetch origin
git switch feature/terraweave-geometry-clipmap-20261130
git pull --ff-only
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap
cmake --build $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap --target aiverse_geometry_clipmap_test -j 8
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/terraweave-geometry-clipmap -R '^geometry_clipmap$' --output-on-failure
python3 tools/skills/catalog.py check
```

Use the compatible existing configuration and dependencies if required;
the above commands were not executed here. Before merge record actual
clean-checkout test evidence and run the complete mandatory Mac quick gate.

## Next stage

Stage 2: design a bounded, revisioned height page cache that samples
Earthworks at canonical world locations; page identity must not depend on
the observer. Implement shared ownership, negative page coordinates,
partial invalidation, bounded updates and deterministic missing-page policy.
Do not add a competing terrain authority. Keep GPU draw disabled until
seam height equality, RHI integration, and safe hybrid replacement have been
validated, including cave cuts and one-quad flat tiles. Preserve independent
camera plans and account for shadow/GI/capture consumers.

Risk: stage 1 only proves X/Z seam topology at the algorithm level, not
height continuity or temporal morphing. One mesh per level has coarse
culling; tile subdivision/indirect batching may be needed after profiling.
Do not advertise a performance gain or mark this feature ready for main.

Release 3.2.0 candidate only after all implementation and acceptance gates;
no format migration or release publication in this stage.
