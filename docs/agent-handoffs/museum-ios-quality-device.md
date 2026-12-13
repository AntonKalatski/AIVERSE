# Museum on iPhone 15 Pro

Tested code 0cfe6f7ac on Apple A17 Pro, Metal, in landscape. The signed release package and full traces are in $BUILD_VOLUME/AIVERSE-builds/museum-ios. The worktree is $BUILD_VOLUME/aiverse-worktrees/museum-iphone-quality.

## Daylight and controls

The reference photograph in docs/images/readme/museum-atrium.jpg was made with a near-vertical sun. With the more oblique 49 degree elevation, the projected centre of the 4.2 m roof opening fell about 13 m sideways across a 15 m drop. Day returns to the authored 79 degree sun in both the scene and the walk preset. Its beam falls about 2.8 m from the tree centre. Morning and Evening keep oblique light. The Metal device reported hardware ray tracing support, with scene ray tracing requested=false and enabled=false. The shared CPU probe GI and the GPU LUMA fixture pass supply indirect and local lighting.

XCTest on the physical phone tapped Morning, Evening, Night and Day. Check the lit surface and selected button in each attachment. Earlier device and simulator runs tapped Low, Medium and High and checked the selected tier on restart. Low uses a linear HDR scene so the static grid and LUMA reach the receiving wall. A trial mapping the static fixtures into the existing shadow bake was rejected by the 32-source grid guard and removed.

## Performance

Release executable, same spawn pose and direction, camera stationary, per-encoder profiling disabled. Exclude startup and the first two interactive seconds. Before and after traces are release-{0,1,2}.jsonl and linear-{0,1,2}.jsonl respectively. Median / 95th percentile frame times in milliseconds:

| Tier | Before | After | Interactive launch after |
| --- | --- | --- | --- |
| Low | 16.67 / 16.9 | 38.08 / 46.48 | 14.10 s |
| Medium | 66.56 / 66.78 | 41.71 / 50.03 | 14.95 s |
| High | 75.13 / 83.33 | 49.97 / 58.20 | 16.51 s |

The previous Low comparison skipped fixture lighting. Medium and High startup previously took 17.62 s and 22.56 s, respectively. These are individual launches with the light cache present. The interactive render is 639 x 294 on this phone. Mobile packaging selects the six authored procedural figures, reduces probe and terrain budgets and defers hidden exterior uploads. Thermal conditions and other halls may change frame time. Bundle content fell from approximately 878 to 513 MiB.

## Reproduction and limits

Build and install using demos/museum/README.md. Full physical XCTest results are stored on BUILD_VOLUME under quality-qa. The native Metal device build and touch controls use the iOS UIKit host. The web target does not run this host. Shared walk controls have a recorded native CTest receipt in docs/evidence/museum-ios-linear-walk-20261202.json.
