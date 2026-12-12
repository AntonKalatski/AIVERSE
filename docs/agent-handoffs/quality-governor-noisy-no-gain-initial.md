# Quality governor: no-gain restore on noisy, vsync-quantized phones

Base: main at d75600f254. Branch `fix/quality-governor-noisy-no-gain`. Code commits 1bfe62fbca (settle mean decides),
fb559b427d (sustained windows, settle-mean hold, slow-run baseline), f91b2eb005 (baseline leaves out the slow run's
first window); docs 8b1b4606d9, 16c2d73cea, 035d59534d.

## Problem

OnePlus Nord 2 (90 Hz, web skirmish): frames come at about 22 or 33 ms; the best frame is 13-17.5 ms, so the
relative slow bound sits at the short frame time and the slow share of a 2 s window hovers around 0.5. The governor
took three steps in the first 30 s with about 0% gain, and the #319 no-gain restore almost never fired; when it did,
the ladder soon stepped down again. One-window checks in `QualityGovernor::update` were the cause. Attribution in a
100-seed simulation of the old code (mixed 22.2 / 33.3 ms frames driving the real `QualityGovernor.cpp`):

| clause (windows) | best 12 ms | best 16.5 ms |
|---|---|---|
| `slowWindows_ < 2` reset / blocked the wait | 0 / 640 | 12876 / 29276 |
| one window 10% faster than the baseline | 2945 / 19094 | 1140 / 5305 |
| one window missing the minimum | 189 / 221 | 564 / 465 |
| hold cleared by one missed / one changed window | 110 / 141 | 0 / 0 |

At 12 ms most `clearGain` blocks came from second ladders whose baseline was the one odd window that had cleared the
hold (mean 33 ms against 28.3 ms).

## Change

- The no-gain wait counts every window at the floor (no per-window slow gate); the 70 s mean decides, and it must
  also meet the minimum.
- A missed minimum, a clear 10% gain or a 15% workload change counts only after `kSustainedWindows` (3) windows in a
  row, for the wait and for releasing the hold.
- Ladder baseline: the mean of the slow run's windows after its first (the first can straddle the load's onset).
- Hold reference after a restore: the 70 s settle mean.
- Minimum disabled: unchanged, no no-gain restore.

## Verification

- `aiverse_tests lighting_quality_governor`, Windows MSVC 2022 Release, branch at f91b2eb005: 5 tests, 120 checks,
  0 failed.
- Standalone build of the same five tests: 0 failed with the fix; 21 of 120 failed on the branch before the fix,
  22 on main; the onset checks fail (2) on fb559b427d.
- Simulation, 100 seeds per row, 400 s (restored by 200 s / still restored at 400 s, %):

| case | best 12 ms | best 16.5 ms (old code: 0 / 0) |
|---|---|---|
| noisy window share, spread 0 | 98 / 99 | 97 / 97 |
| spread 0.3 | 88 / 91 | 87 / 91 |
| spread 0.3, 5% heavy windows | 85 / 88 | 79 / 83 |

- Under the minimum after a restore: steps down again within 6.4 s (8.2 s right at the restore); bound 8 s, 12 s
  right after a tier change, while every window misses. A 20% gain at the floor (also arriving 30-66 s late) is kept
  in all seeds; a 10% gain at 12 ms is undone in 8% (old code 7%). An 18% lighter workload releases the hold and
  steps down in 6.6 s on average (max 18.3 s).

## Not verified

Devices (Nord 2 and others), Linux, macOS and the Mac quick gate are pending.

## Next step

Measure on the Nord 2 web build, run Linux CI and the Mac quick gate, then review and squash into main.
