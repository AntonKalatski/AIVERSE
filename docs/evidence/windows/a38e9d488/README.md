# Windows evidence: fix/windows-vivid-msvc-ice at a38e9d488, Release (run 2)

- SHA: `a38e9d488a36edd2032e7f7d4e41cd65d2f05985` (branch `fix/windows-vivid-msvc-ice`, base `main` `aec9f3862`).
- Windows 11 Pro 10.0.26200, VS 17.14.33 with MSVC toolset 14.38 (cl 19.38.33145), CMake 3.31.6, x64, `/m:4`,
  build tree of run 1 reused. Paths replaced: `<WT>`, `$BUILD_ROOT`, `<PYTHON>`, `<ProgramFiles>`, `<AIVERSE-cache>`.
- Result: C1001 gone (`vivid_human_figure`, `vivid_human_creator` passed); build still exit 1 on C2026 in
  `engine/view/game/GameTerrainShaders.h` (from `main`); ctest 679/687 passed, 8 failed (see `summary.txt`).
- Studio web bundle failed (`studio-web-install.log`), so Studio vulkan / gl: NOT RUN.

Analysis: `docs/agent-handoffs/windows-2026-12-05-vivid-msvc-ice.md` on `fix/windows-vivid-msvc-ice`.
