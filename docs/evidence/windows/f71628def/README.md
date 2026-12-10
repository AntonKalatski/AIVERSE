# Windows evidence: main f71628def, Release

- SHA: `f71628def75bab505f20e65669ee311dba13ae93`
- Windows 11 Pro 10.0.26200, VS 17.14.33 with MSVC toolset 14.38 (cl 19.38.33145), CMake 3.31.6, x64, `/m:4`.
- Paths in logs are replaced: `<WT>` = source worktree, `$BUILD_ROOT` = external build root,
  `<PYTHON>` = Python install, `<ProgramFiles>` = Visual Studio install.

| File | What |
|---|---|
| `summary.txt` | step exit codes, ctest totals, failed list, skirmish result |
| `build-Release-errors.log` | the four C1001 internal compiler errors + last build lines (full log is 6.5 MB, not committed) |
| `ctest-Release.log` | full ctest output, `-C Release -j 3` |
| `headless-skirmish.log` | `aiverse_headless --project skirmish --seed 3` |
| `client-vulkan.log`, `client-vulkan.png` | client, `AIVERSE_GFX=vulkan`, `AIVERSE_EXIT_AFTER_FRAMES=300`, `--map 0 --spectate` |
| `client-gl.log`, `client-gl.png` | same with `AIVERSE_GFX=gl` |
| `configure.log`, `templates.log` | configure and template fetch |

Studio (vulkan/gl) and Debug: NOT RUN. Analysis and fix: `docs/agent-handoffs/windows-2026-12-05-vivid-msvc-ice.md`
on branch `fix/windows-vivid-msvc-ice`.
