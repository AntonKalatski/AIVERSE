#!/usr/bin/env bash
# PULSE native test executables on a disposable Android emulator. No APK, no
# connection to a phone, no driver timing claims from the synthetic devices.
set -euo pipefail

bin="${RUNNER_TEMP:?}/pulse-android"
case "${1:-}" in
  build)
    compiler="${ANDROID_NDK_HOME:?}/toolchains/llvm/prebuilt/linux-x86_64/bin/x86_64-linux-android28-clang++"
    mkdir -p "$bin"
    for part in recorder route client recovery; do
      sources=("tests/pulse/$part.cpp")
      if [[ "$part" == route ]]; then sources+=(engine/platform/PluginJson.cpp); fi
      "$compiler" -std=c++20 -O1 -I. -Ilibraries/include -static-libstdc++ \
        "-ffile-prefix-map=$PWD=." "${sources[@]}" -o "$bin/$part"
    done
    ;;
  run)
    # Accept only a single emulator serial, even if a phone is also present.
    serial=$(adb devices | awk '$1 ~ /^emulator-[0-9]+$/ && $2=="device" {print $1}')
    [[ "$serial" =~ ^emulator-[0-9]+$ ]]
    export ANDROID_SERIAL="$serial"
    [[ "$(adb shell getprop ro.kernel.qemu | tr -d '\r')" == 1 ]]
    remote=$(adb shell mktemp -d -t pulse.XXXXXXXX | tr -d '\r')
    [[ "$remote" =~ ^/[[:alnum:]_/-]+/pulse\.[[:alnum:]]+$ ]]
    for part in recorder route client recovery; do
      adb push "$bin/$part" "$remote/$part" >/dev/null
      adb shell "cd '$remote' && chmod 700 $part && ./$part"
      echo "PULSE Android $part passed"
    done
    export PULSE_EMULATOR_DIR="$remote"
    cat > "$bin/emit" <<'SH'
#!/usr/bin/env bash
set -euo pipefail
[[ "$#" == 1 && "$1" == --emit ]]
adb shell -T "cd '$PULSE_EMULATOR_DIR' && ./recorder --emit"
SH
    chmod 700 "$bin/emit"
    python3 -B tests/pulse/pipeline.py "$bin/emit"
    ;;
  *) exit 2 ;;
esac
