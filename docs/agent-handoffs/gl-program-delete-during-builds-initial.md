# GL does not delete a program while other programs are still building

PR #321.

## Problem
With deferred shader builds and KHR_parallel_shader_compile, `GfxGL.cpp` links programs in the background: `startBuild` puts a shader in state `Linking`, `buildPending` polls `GL_COMPLETION_STATUS_KHR`, `finishBuild` makes it `Ready`.

During a level load the client destroys two splash shaders (state `Ready`) while other shaders are still `Linking`. Right after that desktop Chrome logs 12 GL errors on every start: one `GL_INVALID_OPERATION: glGetProgramiv: Expected a program name, but found a shader name` and eleven `GL_INVALID_VALUE: glGetProgramiv: Program object expected`. The engine makes no such call with a bad name. The errors arrive in the context error queue later, so `drainPendingGlErrors()` before a guarded section does not always catch them.

The next guarded `glGetError()` check then fails an operation that succeeded. On a level with a reflection probe `createTexture` returns an invalid handle ("GL: uncompressed texture upload failed") and `TerrainRenderer` throws "private trace height upload failed". The page aborted in 7 of 9 starts on main 7c51de579.

Only desktop Chrome showed the errors. The abort was not seen on phones or in Firefox.

## Experiments
Program delete in `destroyShader`; criterion: number of those console messages per start (desktop Chrome, WebGL2 client).

| Variant | Messages per start |
|---|---|
| Delete at once (before this change) | 12, every start |
| Never delete | 0 |
| Hold the name until its own `GL_COMPLETION_STATUS_KHR` answers done, then delete | 12 |
| Delete 5 frames later | 12 |
| Delete 60 frames later (after loading) | 0 |
| Hold the name while any shader of the device is `Linking`, delete at the first `beginFrame` with none | 0 in 5 of 5 starts |

## Fix
- `GLDevice::deleteProgram` is the only place that deletes a program: `destroyShader`, the `fail` lambda in `startBuild` and the failure branch in `finishBuild` call it. When `programDeleteMustWait` is true it stores the name in `pendingProgramDeletes_` instead of calling `glDeleteProgram`.
- `programDeleteMustWait` (`engine/gfx/PendingProgramBind.h`): deferred build, parallel compile, context not lost and at least one shader `Linking`. Devices without background builds delete at once, as before.
- `beginFrame`: when names are held and `programDeleteMustWait` is false (no shader `Linking`, or the context is lost), the held names are deleted. Linking shaders are counted only while names are held.
- `~GLDevice` deletes the held names with the other GL objects.

## Tests
- `gl_pending_program_delete` (new CPU test, every input of `programDeleteMustWait`): `aiverse_tests` passes in fork CI on Linux x64 gcc. Not run on MSVC.
- Builds: Web (Emscripten, shipping flags) and the Windows MSVC packaged client build locally; `aiverse_client` and `aiverse_tests` build in fork CI on Linux x64 gcc. The Windows client runs 30 frames (`AIVERSE_EXIT_AFTER_FRAMES=30`) and exits with code 0, but the client turns deferred builds on only for the GLES3 backend, so this run does not take the new path. The `~GLDevice` flush with names still kept was not run on any platform. Not run: clang, MinGW, macOS, native Android.
- Desktop Chrome, level with a reflection probe, 25 s per start: main 7c51de579 gives 12 glGetProgramiv messages and an abort in 3 of 3 starts; this branch gives 0 messages and no abort in 6 of 6. Plain level: 0 messages and no abort in 3 of 3 on both. `apps/client`, `engine/gfx` and `engine/view` do not differ between 7c51de579 and the base of this branch. With a temporary print (not committed) 2 names were kept and deleted at frame 145-151 (probe level) and 378-379 (plain level); no shader stayed in state Linking.
- This branch, one 60 s run each, no abort: iPhone 8 Safari, iPad Safari, Galaxy S7 Chrome and Galaxy J5 Chrome on both levels; Firefox on the S7 and J5 on the probe level. Main did not abort there either. fps was not compared.
- Not covered: a shader that starts its build and is never bound or polled again stays in state Linking, and kept names then wait until the device is destroyed. Not seen in any run.

Code commit a1e0fa2d6.
