# Studio (Windows): closing before WebView2 is ready exits with code 0

Base: main at 93d523a30f. Branch `fix/studio-early-close-exit-code`, code commit a33f03724b (`apps/studio-native/win/Main.cpp`), comment-only follow-up 58f98f4cde (built; the runs below are on a33f03724b).

## Problem

When the Studio window on Windows is closed before WebView2 is ready (measured: 100 ms after the window appears fails, 3000 ms is clean), the process exits with code 1 and `studio.log` gets `AIVERSE Studio: The WebView2 control could not be created`.

Cause: `DestroyWindow` of the main window aborts the pending `CreateCoreWebView2Controller`. WebView2 calls the completion handler with `E_ABORT` from inside `DestroyWindow`, after the `WM_DESTROY` handler has returned and posted `PostQuitMessage(0)`. `IsWindow(main_)` is still true at that point. The handler took the abort for a startup failure: `fatal(...)` (observed: the log line; it also calls `MessageBoxW` with the main window as owner, no box was seen) and `PostQuitMessage(1)`, which replaced the exit code.

## Change

- `bool destroying_`, set first thing in the main window's `WM_DESTROY` (which also covers the `WM_ENDSESSION` path).
- Environment completion handler: returns at once when `destroying_` is set, so no controller is created for a closed window.
- Controller completion handler: when `destroying_` is set, closes a controller that still arrived and returns, without `fatal`, `PostQuitMessage(1)` or `onController`.
- A real WebView2 failure while the window is open is unchanged: error box, log line, exit code 1.

## Tests

Local, Windows 11, MSVC 2022 Release, `aiverse_studio`. Scenario: start Studio with no project and a fresh WebView2 profile, wait until the main window exists, wait N ms, post `WM_CLOSE`, record the exit code and any new `WebView2` line in `studio.log`.

| Build | Delay | Runs | Exit code != 0 | WebView2 error logged |
|---|---|---|---|---|
| main 93d523a30f | 100 ms | 10 | 10 | 10 |
| main 93d523a30f | 3000 ms (control) | 3 | 0 | 0 |
| fix a33f03724b | 100 ms | 10 | 0 | 0 |
| fix a33f03724b | 0 ms | 10 | 0 | 0 |
| fix a33f03724b | 3000 ms (control) | 3 | 0 | 0 |

A temporary log line in the controller handler (not committed) showed the call order: handler after `WM_DESTROY` returned, `IsWindow(main_) == TRUE`, `hr = E_ABORT`. This is why the guard is a flag and not `IsWindow`.

No unit test: the decision lives in the Win32 window procedure and the WebView2 callbacks of the Studio host, which have no test harness; the scenario above is the regression evidence.

## Not run

Guarded but not exercised: the environment handler guard (the 0 ms runs were not traced, so which handler saw the close is unknown) and the late-success branch that closes a controller arriving after `WM_DESTROY`.

MinGW (plain Win32 and a `bool` member, no compiler-specific code), macOS and Linux (Windows-only file), a run with the WebView2 Runtime missing.

## Next step

Review, then PR to upstream.
