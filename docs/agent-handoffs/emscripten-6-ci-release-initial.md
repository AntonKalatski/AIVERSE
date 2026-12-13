# CI and release: the web target builds with Emscripten 6.0.13 instead of 3.1.74

Base: main at 466bbd7bf0. Branch `ci/emscripten-6`, PR #355.

## Problem

`ci.yml`, `physis.yml` and `release.yml` pin `mymindstorm/setup-emsdk` to 3.1.74, while `aiversebuild` installs the latest emsdk for new users (6.x). The released web builds are therefore made with an older toolchain than local builds, and the older toolchain produces slower code on weak Android browsers.

## Measurements

main 466bbd7bf0, skirmish package, `aiversebuild --target web` Release (`-Oz -flto`), the only difference is the emsdk version. `?map=0&spectate&env.SEED=3&bench=45`, runs in blocks (one build at a time, warm shader cache), median fps and CPU ms per frame.

| device (GPU), browser | 3.1.74 fps | 6.0.13 fps | change | CPU ms 3.1.74 | CPU ms 6.0.13 | runs |
|---|---|---|---|---|---|---|
| Galaxy S7 (Mali-T880 MP12), Chrome | 16.6 | 17.9 | +8% | 57.6 | 53.1 | 5 / 8 |
| OnePlus Nord 2 (Mali-G77 MC9), Chrome | 31.8 | 35.7 | +12% | 29.9 | 26.5 | 3 / 3 |
| Lenovo Tab M10 (PowerVR GE8320), Chrome | 18.2 | 19.2 | +5% | 52.7 | 49.7 | 5 / 7 |
| Galaxy J5 2017 (Mali-T830 MP1), Chrome | 14.2 | 14.3 | same | 68.6 | 68.2 | 5 / 6 |
| iPhone 8 (Apple A11 GPU), Safari | 36.3 | 36.6 | same | 22.5 | 22.1 | 5 / 8 |
| iPad (Apple A16 GPU), Safari | 58.3 | 58.5 | same (display cap) | 4.3 | 4.1 | 4 / 4 |

Size: `index.wasm` 13 795 557 -> 13 693 261 bytes raw, 4 043 973 -> 3 977 056 brotli; `index.js` 192 081 -> 165 562 raw.

## Change

`version: 3.1.74` -> `version: 6.0.13` in the three workflows.

## Verification

See the PR body.
