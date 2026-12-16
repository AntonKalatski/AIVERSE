# PULSE mobile checks · 5.0.0 development

Source bb8423d1ef8f17ff620b3254a544bcddf666d389 on codex/pulse-5-investigations.
Recorded by the Studio owner on codex/pulse-map-420. Temporary harness and binaries
remain outside Git. No device installations, shipped apps, settings changes,
physical devices, on-device FPS or GPU performance evidence.

## Results

- Linked tests/pulse/recorder.cpp and tests/pulse/recovery.cpp for arm64 iOS Simulator
  and iPhoneOS with SDK 26.2, deployment target 17.0, and Android arm64-v8a with API 28
  and NDK 27.0.12077973. Compiled PlatformIOS.mm and GfxMetal.mm for both Apple targets,
  PlatformAndroid.cpp for GLES and Vulkan, and GfxVulkan.cpp for Android. The platform and
  graphics checks produced objects only. No full app link or renderer run.
- Headless iOS 26.2 Simulator ran both tests successfully, including wrap, resource
  associations, history, file publication, recovery and tagged timing routing with the
  test double. A separate recorder --emit run produced four synthetic rows. The same
  revision of analyze.py reported a single trigger on frame 3, 45 ms, zero GPU samples.
  The simulator was shut down afterwards. No Android execution because this SDK had
  no emulator system images or configured AVD.
- Compiler warnings concerned the pre-existing iOS window property atomic attribute and
  the unused static runtime link flag on two Android compile-only commands. No errors.
  Follow up with actual representative projects on physical devices and full app builds.

## Reproduce the isolated checks

Use zsh from the checkout. Set BUILD_ROOT to a fresh external build directory on
BUILD_VOLUME, NDK to the installed NDK root and SIM_UDID to an available, stopped
iPhone simulator running iOS 26.2. The commands below use the original invocation
flags. Paths are represented by variables. Compiler logs in the actual run went
to individual files on the build volume.

```zsh
set -eu
rev=bb8423d1ef8f17ff620b3254a544bcddf666d389
export CROSS="$BUILD_ROOT/mobile-bb8423d1ef"
export TMPDIR="$BUILD_ROOT/tmp" CLANG_MODULE_CACHE_PATH="$BUILD_ROOT/modules"
mkdir -p "$CROSS/src" "$CROSS/bin" "$TMPDIR" "$CLANG_MODULE_CACHE_PATH"
git archive "$rev" -- engine apps/client/ClientPulse.h apps/client/ClientPulseRecovery.h apps/client/ClientPulseRoute.h tests/pulse/recorder.cpp tests/pulse/recovery.cpp tests/AlwaysCheck.h tests/TestCheck.h libraries/include | tar -xf - -C "$CROSS/src"
git show "$rev":tools/pulse/analyze.py >"$CROSS/analyze.py"
cd "$CROSS/src"
flags=(-std=c++20 -I. -Ilibraries/include -O1 -fno-omit-frame-pointer "-ffile-prefix-map=$CROSS=.")
for sdk in iphonesimulator iphoneos; do
  target=arm64-apple-ios17.0
  prefix=iosdevice
  platform=DevicePlatformIOS
  metal=DeviceGfxMetal
  if [[ "$sdk" == iphonesimulator ]]; then
    target=arm64-apple-ios17.0-simulator
    prefix=ios
    platform=PlatformIOS
    metal=GfxMetal
  fi
  applecxx=$(xcrun --sdk "$sdk" --find clang++)
  ios=(-target "$target" -isysroot "$(xcrun --sdk "$sdk" --show-sdk-path)")
  for part in recorder recovery; do
    "$applecxx" "${flags[@]}" "${ios[@]}" "tests/pulse/$part.cpp" -o "$CROSS/bin/$prefix-$part"
  done
  "$applecxx" "${flags[@]}" "${ios[@]}" -fobjc-arc -c engine/platform/ios/PlatformIOS.mm -o "$CROSS/bin/$platform.o"
  "$applecxx" "${flags[@]}" "${ios[@]}" -fobjc-arc -c engine/gfx/metal/GfxMetal.mm -o "$CROSS/bin/$metal.o"
done
androidcxx="$NDK/toolchains/llvm/prebuilt/darwin-x86_64/bin/aarch64-linux-android28-clang++"
android=(-I"$NDK/sources/android/native_app_glue" -static-libstdc++)
for part in recorder recovery; do
  "$androidcxx" "${flags[@]}" "${android[@]}" "tests/pulse/$part.cpp" -o "$CROSS/bin/android-$part"
done
"$androidcxx" "${flags[@]}" "${android[@]}" -c engine/platform/android/PlatformAndroid.cpp -o "$CROSS/bin/PlatformAndroid.o"
"$androidcxx" "${flags[@]}" -I"$NDK/sources/android/native_app_glue" -DAIVERSE_WITH_VULKAN -DVK_USE_PLATFORM_ANDROID_KHR -c engine/platform/android/PlatformAndroid.cpp -o "$CROSS/bin/PlatformAndroidVK.o"
"$androidcxx" "${flags[@]}" "${android[@]}" -DAIVERSE_WITH_VULKAN -DVK_USE_PLATFORM_ANDROID_KHR -c engine/gfx/vulkan/GfxVulkan.cpp -o "$CROSS/bin/GfxVulkan.o"
```

The simulator recovery test uses a small constructor to set the temporary working
directory before main. Both test source files come from the specified revision unchanged.

```zsh
cd "$CROSS"
cat > check_dir.cpp <<'EOF'
#include <cstdlib>
#include <unistd.h>
__attribute__((constructor)) static void set_output() {
   const char* dir=std::getenv("PULSE_CWD");
   if (!dir || chdir(dir)!=0) _exit(70);
}
EOF
ios_sdk=$(xcrun --sdk iphonesimulator --show-sdk-path)
xcrun --sdk iphonesimulator clang++ -target arm64-apple-ios17.0-simulator -isysroot "$ios_sdk" -std=c++20 -O1 -Isrc -Isrc/libraries/include src/tests/pulse/recovery.cpp check_dir.cpp -o bin/ios-recovery-local
(
  xcrun simctl boot "$SIM_UDID"
  trap 'xcrun simctl shutdown "$SIM_UDID"' EXIT
  xcrun simctl bootstatus "$SIM_UDID"
  export SIMCTL_CHILD_PULSE_CWD="$CROSS"
  xcrun simctl spawn "$SIM_UDID" "$CROSS/bin/ios-recorder"
  xcrun simctl spawn "$SIM_UDID" "$CROSS/bin/ios-recovery-local"
  xcrun simctl spawn "$SIM_UDID" "$CROSS/bin/ios-recorder" --emit > simulator.jsonl
)
python3 -I -B analyze.py simulator.jsonl >sim-report.json
```

## Metal frame tags on iOS · 5.0.0 development

Harness 184998281c34644cc0b573a5e53e636ef9491340 on codex/pulse-map-420.
Engine, client and analyzer c3c6c1da20937849a1b13501798e02cd0bfe2ecb
from codex/pulse-5-investigations. No engine edits in this stage. Sources
for the isolated builds came from git archive on the external build volume.
The iPhone binary used the same tests/pulse/ios_metal.mm source as the
simulator rerun, differing only by a final blank line and platform selection.
The iPhone compiler used the individual object builds before the Python runner
was added. The runner's device build was subsequently checked separately.

tests/pulse/ios_metal.mm uses the unmodified engine/gfx/metal/GfxMetal.mm,
engine/gfx/GpuTimingRouter.h and apps/client/ClientPulse.h. Both runs clear a
512 by 512 RGBA8 target to alternating red and green and blit one pixel per
command buffer. Both check every delivered pixel, positive Metal timestamps
and empty outstanding queues at shutdown. A second subscriber requests a tag
for each of the same command buffers. Its timestamps come from the same
backend clock and independently check routing. The 25th callback closes the
24th start-to-start interval. No synthetic final interval is added.

| Environment | Valid pixel checks per run | Observer timestamps per run | PULSE GPU tags on | PULSE GPU tags off | Tagged GPU p95 |
| --- | --- | --- | --- | --- | --- |
| iOS 26.2 Simulator, arm64 | 25/25 | 25/25 | 24/24 | 0/24 | 0.201125 ms |
| Physical iPhone, arm64 | 25/25 | 25/25 | 24/24 | 0/24 | 0.816500 ms |

Both reports used tools/pulse/analyze.py. tests/pulse/ios_metal.py matched
every recorded GPU value with the observer by frame serial. Maximum absolute
error on each final run was zero at the written precision, with a threshold
below 1e-8 ms. These tiny offscreen runs establish command execution and
GPU tag delivery only. They do not measure scene FPS, display pacing,
pass-specific GPU scopes, sustained load, thermal effects or profiling cost.

The initial standalone link lacked Fixed and plugin dependencies. The first
control run missed its observer poll because the PULSE subscriber was off.
The harness now polls at shutdown in both modes. The full rerun passed.
The runner also rejected copies containing an altered timestamp, an extra
tag with PULSE GPU recording off, and a failed application status. The
15 tests in tests/test_unified_runner.py passed. The unqualified harness
command printed SKIP as intended. No full repository gate was executed by
this worktree for this stage. The integrator owns the merged-tree gate.

On the authorized physical run a read-only details request established device
availability after the initial inventory showed a disconnected tunnel. A new
random bundle identifier was checked for absence twice before installation.
A compatible existing local wildcard development profile was used. No account
registration or setting changes. The single temporary app returned status zero.
Only its status and four diagnostic outputs were retrieved. A targeted uninstall
succeeded and a fresh exact bundle query including all apps confirmed absence.
The temporary signed app, profile copy and device inventories were discarded.
No physical-device installation or signing operations are in the test runner.

### Repeat the focused smoke

Apple Silicon Mac, Xcode with iOS SDK 26.2 in this run, a mounted writable
BUILD_VOLUME, deployment target iOS 17 and a stopped compatible iPhone simulator.
Run on the integration tree with the harness and engine stages present.

```sh
AIVERSE_PULSE_IOS_METAL=1 python3 -I -B tests/pulse/ios_metal.py
python3 -I -B tests/pulse/ios_metal.py --build-device
python3 -I -B tests/pulse/ios_metal.py --verify "$EXPORTED_RESULTS"
python3 -B tests/test_unified_runner.py
```

The first command builds sequentially and runs headlessly on a stopped simulator
which is shut down after the check. The second only compiles an iPhoneOS executable.
The third checks existing exported results, including status.txt when supplied.
The device host uses a single UIKit scene, no interactive controls and an initially
empty application Documents directory. Physical deployment is outside this runner.
Keep device-specific credentials, identifiers, temporary packages and raw data
out of the repository. Next check a representative scene separately for performance
claims. No publication or release in this stage.
