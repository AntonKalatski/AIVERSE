# Studio (Windows): report a failed CreateCoreWebView2Controller call

Base: main at 6f519a770c. Branch `fix/studio-win-webview-controller-hresult`, code commits 0827b88c40 (main window), 0906775dbd (floating pane) and a7b9c824c5 (main-window failure reported once; the floating pane keeps its HWND in a local), all in `apps/studio-native/win/Main.cpp`.

## Problem

`startWebView` in `apps/studio-native/win/Main.cpp` called `env->CreateCoreWebView2Controller(main_, controllerDone)` inside the environment completed handler and ignored the returned HRESULT. Only the completed handler reports a failure (`fatal(...)` and `PostQuitMessage(1)`). If the call fails and the handler is never run, Studio stays an empty window and the process keeps running. The environment creation call a few lines below already checks its HRESULT.

The WebView2 SDK used by the build (Microsoft.Web.WebView2 1.0.3485.44, `WebView2.idl`) does not say whether the completed handler runs when `CreateCoreWebView2Controller` itself returns a failure. It documents only failures delivered to the handler (for example `E_ABORT` when the parent window is destroyed, and "will return ERROR_INVALID_WINDOW_HANDLE in the controller callback"). The fix is therefore defensive.

## Change

- The HRESULT of `CreateCoreWebView2Controller` is kept. `controllerDone` is released as before.
- If the call failed and the window is not closing (`destroying_`), Studio shows the same error as the handler's failure path ("The WebView2 control could not be created") and posts exit code 1.
- Both failure paths call `controllerFailed()`, which shows the error and posts exit code 1 only once: the `controllerFailed_` flag guards it. The SDK gives no sign that the handler also runs after a failed call; if it does, there is still one error box.
- Floating pane (`env_->CreateCoreWebView2Controller(raw->hwnd, done)`): the same unchecked call. The pane's HWND is now kept in a local before the call, because `raw` may be gone if the call runs `done` synchronously. On a failed call the failure is logged, `WM_CLOSE` is posted (as the handler's failure path does) only if `IsWindow` says the pane still exists, and `opened: false` is returned instead of `true` with an empty window.

## Other calls checked in apps/studio-native/win

Not changed (not startup hangs of the same kind):

- `Main.cpp`, `onController`: `web_->Navigate(url)` ignores the HRESULT. An asynchronous navigation failure is only logged today, so this is a policy question, not the same kind of bug.
- `Main.cpp`, `onController`: `SetVirtualHostNameToFolderMapping` ignores the HRESULT (the floating pane path checks it).
- `Main.cpp`, `onController`: `controller_->get_CoreWebView2(...)` is unchecked before `web_` is used. A failure would crash, not hang.
- `StudioPreviewPackageWindow.inc`: its `CreateCoreWebView2Controller` call already checks the HRESULT.

## Verification

- Local Windows 11, Visual Studio 2022 MSBuild, preset `windows-msvc` with `-DAIVERSE_BUILD_STUDIO_HTML5=ON -DAIVERSE_BUILD_TESTS=OFF`, fresh build tree inside the worktree.
- `aiverse_studio.vcxproj /t:ClCompile /p:Configuration=Release /p:Platform=x64`: all `aiverse_studio` sources compiled (including `win/Main.cpp`), exit code 0, 0 errors. After each edit (including the floating-pane change) an incremental run recompiled only `win/Main.cpp`: exit code 0, 0 errors, no warnings in `win/Main.cpp` itself.
- After a7b9c824c5: the same `aiverse_studio` ClCompile (Release x64) exit code 0, no errors.
- Not linked: dependency libraries and `AiverseStudio.exe` were not built, Studio was not started.
- No new test: the WebView2 callbacks of the Studio host have no test harness, and a synchronous `CreateCoreWebView2Controller` failure cannot be forced without a fake WebView2 environment. A seam for this one call would be larger than the fix.

## Not run

- The failure path itself (no way to force it with the real WebView2 Runtime).
- Link and run of `AiverseStudio.exe`, MinGW, macOS and Linux (the file is Windows-only), the Mac quick gate.

## Next step

Review and squash into main (PR #567).
