# Local device and difficulty tools

feature/aiv20261216_tuning, implementation 671b760543047b96d8c6f3381261da6872c74ceb.
Scope in docs/features/{difficulty-curve,pulse-autotune}.json. Added tools/pulse/autotune.py
with tests/pulse/test_autotune.py and tools/balance/{curve,test_curve}.py with
examples/libraries/app/difficulty.json. Registered both in CMakeLists.txt. Updated
docs/{pulse,application-packages}.md, both verification recipes and .gitattributes.
Python offline tools only. No engine API, simulation, asset or save mutation.

On the clean revision, python3 -B tools/agents/evidence.py --id device-balance-tuning
-- python3 -B -S -m unittest tools.balance.test_curve tests.pulse.test_autotune
passed 12 tests. Earlier isolated python3 -I -B tests/pulse/test_experiment.py passed
8 tests. Skill catalog check passed (339 skills). Partial compliance flagged the shared
feature policy path, now included in the manifests. The example was renamed to
difficulty.json to preserve the existing integer curve fixture unchanged.

Local smoke checks during implementation used pre-existing arm64 binaries, without
a rebuild or provenance claim for their revision. On the Mac, the docs/pulse.md
autotune.py example with skirmish, seed 1, map 0, 960x540, 480 callbacks, 30 warmup,
60 fps and 1536 MiB yielded 419 measured frames and 7 footprint samples per run.
Shadows high/medium/medium/high p95 in ms was 9.096208/8.906625/9.103083/8.872167,
peak sampled footprint 1060982464 bytes. Keep high. An earlier 150-frame run had
one observation per run, leading to the minimum of three. No image equivalence
claim, mobile result or idle-device benchmark. Captures remain local.

Ran the documented curve.py --headless command on skirmish copies with two reversed
owner layouts, seeds 3 and 7, Blue as the measured side. Three variants (remove
Red's initial workers, unchanged, remove Blue's initial workers) all gave 2 losses
in 4, with Blue winning only on the first layout. A separate eight-match control
without one side's starting buildings gave 0/4 and 4/4 as expected. These samples
test routing only. The 12-match live command started before the separate-directory
guard was added. No production balance claim.

Next: surface identical rates and retain split-by-start counts so tied presets are
not mistaken for measured differences. CI, full Mac quick, Studio and other
platforms NOT RUN. No publication.

## Split by starting position

feature/aiv20261216_tuning, 0db0e6d08c690d57d4e0f93ac437e47a4ae4154f.
tools/balance/curve.py now withholds preset IDs on an all-way rate tie.
tools/balance/test_curve.py and docs/application-packages.md cover identicalLossRates,
oppositeStartOutcomes and per-start counts. No change to match commands or game state.
On the clean revision, python3 -B tools/agents/evidence.py --id curve-starts-mac
-- python3 -B -S -m unittest tools.balance.test_curve tests.pulse.test_autotune
passed 13 tests on Mac. Replayed the saved Playlab results through fit with
run_cases replaced by a reader checking each project, seed and case ID. The
12 ordinary results gave 0/2 vs 2/2 losses by start for each variant, both
warnings and three null selections. The eight control results gave two distinct
rates, no warnings and intro/hard/hard. No new native runs for this revision.
Next: validate on independent maps and held-out seeds. CI, full Mac quick and
other platforms NOT RUN. Studio drawing and runtime application remain separate.

## Integration checks

At 193f708ce6436cde672bb89e2d3786c510e6d8e3, git diff --check against 5e16bb0805
passed. python3.12 -B tools/site/build.py check reported 293 entries, 0 errors.
python3 -B tools/agents/audit_compliance.py --base 5e16bb0805 --allow-partial
reported 2 manifests and 0 errors. Strict audit and both check_feature.py
--ready requests failed on 210 roadmap errors. Compared feature_policy.roadmap_report
on base and current registries and policies. The ordered errors match exactly,
208 pending checks on done items and two duplicate mappings. No baseline edits.
Keep the work in its branch until the registry and merged-tree gates pass.

## Release targeting, 2026-12-16

feature/aiv20261216_tuning at 6792f4985762542a3765bcc53f52484894724ac7.
docs/devlog/systems.json and docs/release-5.0-plan.md schedule the Studio
curve editor, MARKUP causal chains and PULSE LOD/texture tuning for 5.0.0.
Initial feed validation required declaring 5.1.0 in docs/devlog/releases.json
under later. Kept next.version at 5.0.0. Regenerated docs/devlog/live/site.json
with python3.12 -B tools/site/build.py feed. The corresponding check command
reported 293 entries, 0 errors. Compared parsed JSON with the parent revision,
confirming only those three additions and eight planned targets moved to 5.1.0.
No code, API, save changes or publication. CI and Mac quick NOT RUN.
Next integrate the roadmap with the parallel feature branches after checks.
