# MARKUP Stage 12I-C9A — Debug and Release acceptance preparation

Base 499166414430b799909340630ff26579967ab67e; branch feature/markup-completion; PR #342.

Focused macOS runner now builds the regular standalone Debug client in addition to Studio and aiversemcp; includes markup_perf as required CTest (28 total). Optional --with-release configures a separate Release cache, builds regular client and verifies three portable fixtures (clip/perf/fresh_recheck) actually ran. Existing NDEBUG client entry/host guard and Debug-only Agent Bridge CMake definitions reviewed statically. This is not a packaged binary/runtime security audit; real Release absence of MARKUP UI/network and device acceptance still required. No test run or shell validation performed in this session. Catalog and strict gate remain pending. Main unchanged.

Run from clean checkout with BUILD_ROOT on designated external disk: bash tools/markup-stage12-mac.sh --automated-only --with-release. Keep logs local until privacy review. Next: execute actual acceptance, measure scene and release baseline, then remaining interactive/platform/strict gates.
