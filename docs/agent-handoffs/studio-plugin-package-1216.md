# Packaged Studio plugin tools and desktop compatibility, 2026-12-16

The local branch `codex/verify-5-migrate-e42` incorporates combined 5.0
`d5ed6a5b8075d69fa92b3293488c02b662e2d01d` and main
`cec3f65ba501b99f70aa7642b6494677e40be8cb` in
`0aa01cdb92a447226ca729ba168732309d71d17f`.
Work stays within the in-progress `build/api-version-policy` and
`build/project-migrate-5` roadmap entries. The feature owners have
already recorded the Windows and Linux CTest results. The native module
ABI and E4.x gameplay changes remain with their current owners.

The Windows Studio target stages the web frontend and server but omits
the Python Plugin Manager modules and signed catalog configuration used
by standalone installations. The current isolated test copies the module
lists from source, which can hide a packaging omission.

Plan before implementation

1. Reuse the two CMake module lists in Windows staging. Keep those
   files in the release workflow's standalone copy.
2. Run the existing offline manager checks against actual staged files
   as well as an isolated source fixture. Validate failure on a missing
   staged dependency.
3. Exercise the existing project compatibility driver on Windows and
   Linux after the HTML5 host build. Check the real plugin activation,
   migration controls, conflict and explicit confirmation in temporary
   profiles. Require both successful process exit and linked-mode output.
4. Record local verification and leave platform execution open until
   the integrator has the workflow logs. No additional Studio build,
   external publication or removal of the ImGui editor in this stage.

Additional scope before the lookup fix

Linux already stages the same module lists but the plugin manager only
checks for a tool beside the executable on Windows and macOS. A standalone
Linux installation may lack both a source checkout and the engine assets
needed for source-root discovery. Use the existing host executable path
resolver there. Test the packaged MCP with an empty engine directory so
a developer checkout cannot satisfy this check.

## Implementation and handoff

The implementation commit is `4881b1188d76b163609d3ecc52913133b8e90c27`.
The verified commands and output are in
[studio-plugin-package-1216.json](../evidence/studio-plugin-package-1216.json)
and [its test log](../evidence/studio-plugin-package-1216.log.txt).

- `apps/studio-native/win/StudioWindows.cmake` stages all six files from
  the two existing tool lists. The standalone Windows Release archive
  in `.github/workflows/studio-html5-web.yml` now carries that tools
  directory and checks the actual staged files before launching Studio.
- `apps/editor/core/StudioPlugin.cpp` uses the shared executable resolver
  to find the manager relative to the host on Linux, Windows and macOS.
  Development builds can still use their engine directory if the manager
  is absent from the package.
- `tests/studio_plugins/bundle_tools.py --resources` reads each staged
  dependency, checks its bytes and runs the isolated offline manager.
  It never repairs the files it is testing. The original source fixture
  remains available to CTest.
- `tests/studio_plugins/project_compatibility.py --packaged` gives MCP
  an empty engine directory. Both standalone and linked runs now check
  the actual offline plugin catalog and signing policy. The linked run
  isolates WebView2 and XDG profiles. Both drivers reject Python's
  optimized mode to keep all assertions active.
- `.github/workflows/studio-validation.yml` runs the package, standalone
  MCP and linked Studio checks after the existing Debug host build on
  Windows and Linux. Linux runs the linked WebView under Xvfb. The
  Windows executable and MCP come from the Debug subdirectory. A failure
  stops the step. The workflow retains its existing triggers and jobs.

## Local verification and limitations

The focused macOS run on the clean implementation commit passed the
Plugin Manager suite, staged and packaged offline imports, negotiated
plugin APIs, the legacy loader and incompatible API refusal. It also
passed migration preview, cancellation and reopening, conflict with no
writes, explicit confirmation, CMake and InputFlow changes, and a second
dry run with no changes.

Only the changed C++ translation unit was compiled. The new object was
linked into temporary copies of the loader test and MCP using the existing
Mac build's objects and archives. The MCP ran with no engine source
fallback. The linked WebView test also passed with the previous Mac
acceptance host and companion MCP. It checks the workflow on a known host.
It does not certify a newly built UI or the new Windows or Linux hosts.

The three Windows staging commands ran under macOS CMake in a temporary
directory with spaces in its name. Both a missing `asset_packs.py` and a
stale `verified-authors.json` caused the package test to fail without
repairing the input. YAML parsing and shell argument checks covered the
two Debug routes and the Release archive step. A first argument check
exposed an empty array under Bash nounset. The final script conditionally
prepends Xvfb on Linux and passed both routing checks.

## Next verification

The integrator should run Studio validation on the combined tree and
retain the Debug linked WebView and standalone MCP output for Windows
and Linux. The Windows HTML5 Studio Release job must also retain the
packaged manager result. Each Debug job has one new step with a five-minute
limit. Release adds one offline Python check within the existing launch
timeout. No new job, build matrix, extra full build or broader trigger was
added. No remote CI was run at this stage. The platform entries remain
open. Physical Vulkan acceptance and the combined Mac gate are separate.
