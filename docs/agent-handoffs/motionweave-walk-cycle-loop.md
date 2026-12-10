# motionweave-walk-cycle-loop: handoff (branch `feature/walk-cycle-dec05`)

Owner: MotionWeave (area rules `docs/agents/motionweave.md`). Roadmap: system `motionweave`, item
`motionweave-walk-cycle-loop` ("Generate a walk cycle from a skeleton"). Manifest
`docs/features/motionweave-walk-cycle-loop.json`. The MAIN integrator squashes; this branch never pushes to main.

## Task

The roadmap item's remaining defects were the loop seam and foot contact (stance slip) of the real CMU BVH walks
retargeted to a VIVID character. The CMU clips (16_15, 35_01, 35_03, 35_05; SHA-256 pinned in
`tools/renderbench/museum_mocap.py`, CMU licence, never committed) were staged on the Mac and passed to jobs with
`museum_mocap.py --incoming <staged dir> --offline`. The character is the VIVID reference figure
(`generateHumanFigure`, DNA preset "warm", 1.74 m), driven by `vivid::humanMocapWalk`.

## Stages (commits)

| SHA | What |
|---|---|
| `29fc3ec99` | `render::measureWalkLoop` (`engine/render/WalkLoopQuality.h`) and `aiverse_vivid_mocap_walk_measure` (not a CTest: the clip folder is an argument). Manifest, roadmap id, policy row. |
| `a45045eb7` | Candidates: toe pivot stance lock (`lockToes`), optional seam cross-fade (`loopBlendSeconds`), toe data in the results. |
| `9ae847a89` | Seam blend lead-in (the search starts after it), regression tests in `tests/animation/bvh_walk_cycle.cpp`. |
| `1e648d827` | Full hold while planted (`lockFullAt` 0.5), ankle plant has priority over the toe pivot, toe ground level from the walk, seam blend on by default (0.25 s). |
| `c017dac4d` | `--dump` per-key CSV in the measurement tool. |
| `318e78f5c` | Metric: ground level = contact's median height while the foot is flat; floor penetration and swing clearance. |
| `287198a28`, `9b166895f` | Docs (`docs/motionweave.md`, area note) and MotionWeave skill section. No code change. |

## Measurements on the Mac (real runs, Release, Apple clang)

Logs: `macjobs/done/75..78` (operator-side). Job 75 built everything; the job script itself failed (exit 4, wrong
binary path). Job 76 (`9ae847a89`) was the baseline plus candidates. Job 77 (`1e648d827`) gave the fix. Job 78
(`c017dac4d`) gave the per-key dump. CTest `motionweave_bvh_walk_cycle` and `vivid_human_figure` passed in jobs 76, 77
and 78.

Seam (job 77): the velocity jump at the loop point, divided by the 99th percentile of the same node's step-to-step
change inside the loop. Below 1 means it is invisible within the capture's own variation. Pose gap at the seam:
0.00 mm in every configuration.

| clip | previous (linear closure) | shipped (0.25 s cross-fade) |
|---|---|---|
| 16_15 | 1.21 | 0.51 |
| 35_01 | 0.45 | 0.71 |
| 35_03 | 0.61 | 0.28 |
| 35_05 | 0.49 | 0.65 |

Finding: the seam was not a visible defect. The jump was already within the captures' own variation (at most 1.34
before the fix). The cross-fade lowers the worst case to 0.71 and makes the end arrive along the captured
trajectory. That 0.71 is 35_01, where the cross-fade raised the ratio from 0.45 (both are inside the variation).

Planted ankles (job 77; the leg is planted when its stance weight is at least 0.5). Values are mean horizontal
speed in cm/s, then the largest drift within one plant in cm, given as left / right:

| clip | no lock | previous (ankle lock = soft weight) | shipped |
|---|---|---|---|
| 16_15 | 13.1, 4.0 / 9.5, 2.5 | 4.5, 1.9 / 2.8, 1.1 | 0.3, 0.0 / 0.2, 0.0 |
| 35_01 | 14.8, 3.6 / 13.6, 5.1 | 4.1, 1.5 / 5.2, 2.3 | 0.3, 0.0 / 0.2, 0.0 |
| 35_03 | 15.7, 3.2 / 11.4, 4.1 | 3.5, 1.3 / 4.4, 1.6 | 0.1, 0.0 / 0.1, 0.0 |
| 35_05 | 18.5, 4.2 / 13.6, 5.8 | 4.9, 1.9 / 6.2, 2.6 | 0.1, 0.0 / 0.4, 0.0 |

Root cause of the stance slip: the baked IK lock strength was the soft stance weight itself (the speed ramp is
0.175..0.35 leg/s), so for 0.35-0.6 s per step the ankle was only partly held. Peaks while planted were 0.35-0.6
m/s. Now a planted key is held fully and only the ramps below 0.5 blend.

Toe / heel contact (job 78 per-key dump, 35_05 left foot): with the ankle-only ground pass the toe sank about 2 cm
below its foot-flat level at heel-off (floor penetration). The toe ground level now comes from the walk: the
captured toe's lowest height relative to the ankle's, scaled. The rest/T-pose frame stands differently per foot:
the toe-to-ankle drop is 0.53 vs 0.75 source units. The first metric (contact ground = loop minimum, 1 % leg
tolerance) misread this: it hid the sinking toe in the previous behaviour, then counted the walk's real ~1 cm left
swing clearance as skating (job 77 "toe skate" 19-50 cm for subject 35's left foot). The metric now uses the
foot-flat level and reports penetration and swing clearance separately (`318e78f5c`). The final numbers come from
job 89 (next section).

## Final Mac runs (jobs 89, 92, 93)

Main already holds the code up to `9b166895f` (squash `c4d5d46fa5`). After that squash, this branch merged main and
added:

| SHA | What |
|---|---|
| `dc071b82b` | Metric: the virtual heel sits on the sole. At ankle height it dipped under its foot-flat level at every heel strike, and job 89 read that as about 2 cm of penetration and heavy heel skating in every configuration. Penetration is now split into heel and toe. |
| `d844a98cd` | `BvhWalkCycleOptions::groundHeels` (on by default): a heel point on the sole (model bounds minimum, 5 % of the leg behind the ankle) joins the ground pass. Measurement config `no-heel-ground`; `previous` = all four new options off. |

- Job 89 (`9b166895f`): evidence report `docs/evidence/walk-cycle-mac-9b166895f.json` (exit 0). Its capture step
  failed because the tree had no `AIVERSE_BUILD_RENDERBENCH`.
- Job 92 (`dc071b82b`): tests and measurement green. Its capture used the generated walk, because renderbench
  resolves a relative `path.mocap` against the content root ("mocap walk unavailable"). Not used as evidence.
- Job 93 (`d844a98cd`): evidence report `docs/evidence/walk-cycle-mac-d844a98cd.json` (exit 0). CTest
  `motionweave_bvh_walk_cycle` and `vivid_human_figure` passed; the CMU measurement ran on all four clips. The
  capture used the mocap walk: the log line reads "mocap walk 35_05.bvh: frames 35..313 (2 gait cycles), loop
  2.317 s, stride 2.886 m (natural 1.25 m/s, path 1.20 m/s) ... planted-ankle drift 0.0 mm".

Job 93 results. Units: cm/s for the planted-ankle speed, cm for the rest. Left foot / right foot.

| clip | config | seam ratio | planted ankle speed | drift | toe penetration | heel penetration |
|---|---|---|---|---|---|---|
| 16_15 | shipped | 0.50 | 0.3 / 0.2 | 0 / 0 | 0.1 / 0.1 | 1.2 / 1.4 |
| 16_15 | previous | 1.21 | 4.5 / 2.8 | 1.9 / 1.1 | 0.6 / 1.0 | 1.3 / 1.3 |
| 35_01 | shipped | 0.71 | 0.3 / 0.2 | 0 / 0 | 0.3 / 0.5 | 1.1 / 1.5 |
| 35_01 | previous | 0.45 | 4.1 / 5.2 | 1.5 / 2.3 | 1.5 / 0.5 | 1.4 / 1.3 |
| 35_03 | shipped | 0.28 | 0.1 / 0.1 | 0 / 0 | 0.3 / 0.5 | 1.4 / 0.7 |
| 35_03 | previous | 0.61 | 3.5 / 4.4 | 1.3 / 1.6 | 1.3 / 0.5 | 1.4 / 1.3 |
| 35_05 | shipped | 0.67 | 0.1 / 0.4 | 0 / 0 | 0.2 / 0.1 | 0.5 / 1.2 |
| 35_05 | previous | 0.49 | 4.9 / 6.2 | 1.9 / 2.6 | 1.9 / 0.5 | 1.3 / 1.3 |

Before the heel point joined the ground pass, heel penetration was 1.5–2.4 cm (`no-heel-ground`); with it,
0.5–1.5 cm. The ground pass is smoothed over ±2 keys, which leaves part of it.

The measurement tool still reports `withinLimits: false` on every clip. Two limits fail:
- Heel/toe skating, 6 cm per loop: the shipped heel point skates 12–83 cm per loop. That is the same in every
  configuration, including no lock at all, so it comes from the captured swing. Subject 35's left foot also shows
  toe skating of 15–33 cm per loop. The heel point is a construct (5 % of the leg behind the ankle, on the sole)
  and touches within 0.5 % of the leg at swing speed.
- Penetration, 1 cm: the heel still dips 1.1–1.5 cm at heel strike on several clips.

Those limits were set before measuring and are not tuned to pass.

Captures (Metal, renderbench, VIVID figure, CMU 35_05, straight path at 1.2 m/s, side view following the walker):
- `docs/evidence/walk-cycle-dec05/walk-cycle-strip.jpg`: 8 stills at t = 1.85..2.90 s, every 0.15 s, one gait
  cycle across the loop seam (seam at t ≈ 2.33 s).
- `docs/evidence/walk-cycle-dec05/walk-cycle-seam.jpg`: t = 2.30 s.

The strip shows the heel-toe roll, the push-off and the planted foot flat on the floor. Visible: the head tilts up.
Gaze levelling reports +11.6° on this clip. That is not part of this change.

## Not done / limits

- The run-time `BvhWalkStanceLock` (hosts turning the path) still holds ankles only. A run-time toe pivot is not
  implemented.
- Heel strike: the heel slides and still sinks 0.5–1.5 cm (see the table above). A heel pivot, mirroring the toe
  pivot, is the next step; it needs a heel contact detection, because the CMU BVH has no heel joint.
- The head tilts up on 35_05 (gaze levelling); not investigated.
- Renderbench resolves `path.mocap` relative to the content root, not to the scene file's folder. Jobs must pass
  an absolute path.
- Not run: load-time performance of the retarget (no per-frame cost added); Linux, Windows and web builds; MetaHuman
  packages (Bruce) on the Mac with the new lock.
