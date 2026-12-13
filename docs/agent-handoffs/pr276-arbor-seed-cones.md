# Four conifer seed cones

Integrated source ca471738ee8d9d99cea4ddf88d9e6d291fc7244d follows the shared demo head 947285cb6. Original working stages are 7765127ee, 4da4db3f5, ed80970a7, b13dcd500, and 41187deac. The shared demo previously received the updated conifer boughs in a8ae4b9a1.

| Preset | Intact cones per demo tree | Near triangles | Overview triangles |
| --- | ---: | ---: | ---: |
| Norway spruce | 24 | 45,824 | 2,304 |
| Scots pine | 24 | 28,400 | 2,304 |
| Silver fir | 16 | 37,872 | 1,536 |
| European larch | 24 | 18,448 | 2,304 |

The native Terra layout owns each deterministic cone, its woody shoot/station, orientation and dimensions. Spruce hangs long cones below laterals, pine carries shorter asymmetric cones with central scale bosses, fir carries upright cylindrical cones in its upper crown, and European larch carries small upright cones on its short shoots. Seedlings and broadleaf species yield empty output. These intact woody structures do not simulate seed release. Reference scale, habit and close photographs are linked in the seed-cone section of docs/terrain/TERRAWEAVE.md.

The exact demo scene includes each cone on the tree in normal free flight. The extra review recipe chooses one cone and two lines of sight through its actual crown. The middle column of [the Metal comparison](../evidence/terra-seed-cones/comparison.jpg) changes only the cone geometry relative to the left column. Right shows the same cone on its branch. Colours, sun, exposure and geometry of the branch are shared by each pair. The summer material shows a woody mature colour; seasonal cone maturation is outside this stage.

A native C++20 Mac test covered repeatability, direction, dimensions and attachment. The bake reproduced byte for byte for all four species. The real glTF verifier read each rendered peduncle collar and the three rings of the owning native shoot and checked agreement to six micrometres. It caught an asymmetric Scots pine body offset leaking into the stalk; the final build passes all four species. Total stored full-scene geometry is 1,691,021 / 1,638,430 / 1,590,998 / 1,625,086 triangles. [Recorded test provenance](../evidence/terraweave-arbor-cones-pr276.json).

The ordinary 1920×1080 Metal capture and matched 30-frame whole-crown A/B used the updated renderbench containing the shared mobile rigid-LOD policy. That policy is opt-in. The lower-cost mesh increments submitted camera geometry by the exact overview column and adds one draw. The close camera resolves the exact near column; its additional shadow pass brings the draw count delta to two. The [full measurements](../evidence/terra-seed-cones/measurements.json) contain raw CPU/GPU p50 and p95 on/off, image differences and geometry deltas. Window pacing and background activity limit single-run timing comparisons. iOS cone visuals and web publication remain unverified.

Reproduction: generate with `tools/renderbench/macro_sand_grass.py OUT --tree SPECIES`, then open `OUT/scene-cone-review.json`. Full-resolution frames and all four generated scenes are stored under `$BUILD_VOLUME/AIVERSE-builds/pr276-arbor-adapter/seed-cones-lod/{spruce,pine,fir,larch}`. Main quick gate, remaining platform checks and site publication stay with the release integrator.
