# Stage 5u — repair hosted CI workflow and guard against corruption

2026-12-05; branch `feature/studio-preview-sessions`; parent `ebbff5ca33915c148e2d4c948fd7f74907390019`.

## Changes
- `.github/workflows/studio-html5-web.yml`: repair malformed macOS CTest selector and duplicated Windows job introduced in Stage 5t. Reconstructed from Stage 5s original with literal replacement. Windows job byte-for-byte unchanged from Stage 5s.
- `tools/studio/test_preview_workflow.py`: three dependency-light source guards for unique jobs, branch trigger, exact non-GPU inventory and JUnit gate invocation. Existing Python discovery runs them.
- Feature manifest and architecture documentation updated.

## Actual verification
- GitHub branch head at Stage 5t, only generic CI run 47488877182 queued when checked. No completed native CI result.
- Direct git ls-remote in Linux container failed exit 128 (DNS). GitHub API source access works.
- Reconstructed candidate workflow (Git blob 4c22753720cb370368c222ae42dc00edc3dbb892) parsed successfully using PyYAML BaseLoader with duplicate-key rejection; four jobs verified and all 13 non-Windows shell blocks passed actual bash -n.
- Actual Python unittest workflow guards 3/3 PASS on candidate workflow and test file (test blob 08c4123fb6412aab456eb101bbc0c91aac740377); reproduced Windows-tail corruption rejected.
- Exact Stage 5t gate blob a624c5b74e4c100bab77b6a5a1276c922ea3433b reconstructed and checked with git hash-object. CMake/CTest 3.31.6 synthetic 16-case reports: all-pass -> strict and CI-only exit 0; dummy GPU skip -> strict exit 1, CI-only exit 0. First synthetic attempt used a relative JUnit output path and was rejected for missing report; rerun with absolute path passed. Synthetic commands are not engine or GPU tests.
- Full hosted workflow, real native Studio/React build, skills catalog runtime, devices, Hospital, GPU and merged-tree quick gate NOT RUN in this environment.

## Remaining
Review actual CI runs on the repaired commit. Run workstation `bash tools/studio/verify_mac.sh` on BUILD_VOLUME and manual Stage 5s acceptance. No runtime, SDK or GPU waiver changes; no main merge.
