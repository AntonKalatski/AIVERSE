#!/usr/bin/env bash
# Installs (or removes) the own macOS GitHub Actions runner for AIVERSE CI on an Apple Silicon Mac.
#
#   RUNNER_TOKEN=<token> .github/scripts/setup-mac-runner.sh            install and start
#   RUNNER_TOKEN=<token> .github/scripts/setup-mac-runner.sh --remove   stop, unregister, uninstall
#
# The token comes from GitHub: repository Settings > Actions > Runners > New self-hosted runner
# (macOS, ARM64); copy only the value after --token. It expires after one hour. Pass it in the
# environment so it does not land in shell history as an argument.
#
# The runner lives on the external build volume (tools/env/build_volume.sh), never on internal
# storage, under AIVERSE-builds/actions-runner; its _work directory keeps the Xcode build tree between
# runs. It is named aiverse-mac, carries the label aiverse-mac and runs as a launchd agent of the
# current user (starts at login, one job at a time). ci.yml sends only push/workflow_dispatch macOS
# jobs to it, never pull requests, and only after the repository variable AIVERSE_MAC_RUNNER is 1.
set -euo pipefail

REPO_URL="https://github.com/chromealex/AIVERSE"
NAME="aiverse-mac"
LABELS="aiverse-mac"

die() { echo "setup-mac-runner: $*" >&2; exit 1; }

[[ "$(uname -s)" == "Darwin" ]] || die "run this on the Mac"
[[ "$(uname -m)" == "arm64" ]] || die "Apple Silicon (arm64) only"
[[ -n "${RUNNER_TOKEN:-}" ]] || die "set RUNNER_TOKEN (Settings > Actions > Runners > New self-hosted runner)"

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=../../tools/env/build_volume.sh
source "$here/../../tools/env/build_volume.sh"
volume="$(aiverse_build_volume)" || die "build volume not found: set BUILD_VOLUME or ~/.config/aiverse/build-volume"
[[ -d "$volume" && -w "$volume" ]] || die "build volume is not a writable directory"
dir="$volume/AIVERSE-builds/actions-runner"

if [[ "${1:-}" == "--remove" ]]; then
    [[ -x "$dir/config.sh" ]] || die "no runner installed on the build volume"
    cd "$dir"
    ./svc.sh stop || true
    ./svc.sh uninstall || true
    ./config.sh remove --token "$RUNNER_TOKEN"
    echo "Runner removed. Set the repository variable AIVERSE_MAC_RUNNER to 0 so macOS jobs go back to hosted runners."
    exit 0
fi

# Tools the macOS jobs need (ci.yml: macos, plugins-ios).
missing=()
for t in cmake python3 git pod xcodebuild; do command -v "$t" >/dev/null 2>&1 || missing+=("$t"); done
[[ ${#missing[@]} -eq 0 ]] || die "missing tools: ${missing[*]} (brew install cmake cocoapods; Xcode from the App Store)"
xcode_major="$(xcodebuild -version | awk 'NR==1 {split($2, v, "."); print v[1]}')"
if [[ "${xcode_major:-0}" -lt 26 ]]; then
    echo "warning: default Xcode is older than 26; the iOS plugin job needs Xcode 26 (sudo xcode-select -s ...)" >&2
fi

if [[ -x "$dir/config.sh" && -f "$dir/.runner" ]]; then
    die "a runner is already configured on the build volume; run with --remove first to re-register"
fi

mkdir -p "$dir"
cd "$dir"

echo "Fetching the latest actions/runner release..."
release_json="$(curl -fsSL https://api.github.com/repos/actions/runner/releases/latest)"
version="$(printf '%s' "$release_json" | python3 -c 'import json,sys; print(json.load(sys.stdin)["tag_name"].lstrip("v"))')"
expected_sha="$(printf '%s' "$release_json" | python3 -c '
import json, re, sys
body = json.load(sys.stdin).get("body") or ""
m = re.search(r"BEGIN SHA osx-arm64 -->\s*([0-9a-f]{64})", body)
print(m.group(1) if m else "")')"
archive="actions-runner-osx-arm64-${version}.tar.gz"
curl -fsSL -o "$archive" "https://github.com/actions/runner/releases/download/v${version}/${archive}"
if [[ -n "$expected_sha" ]]; then
    actual_sha="$(shasum -a 256 "$archive" | awk '{print $1}')"
    [[ "$actual_sha" == "$expected_sha" ]] || die "checksum mismatch for $archive"
else
    die "release notes carry no osx-arm64 checksum; refusing an unverified runner"
fi
tar xzf "$archive"
rm -f "$archive"

./config.sh --unattended --replace \
    --url "$REPO_URL" --token "$RUNNER_TOKEN" \
    --name "$NAME" --labels "$LABELS" --work _work
./svc.sh install
./svc.sh start

cat <<EOF
Runner $NAME $version is installed on the build volume and running as a launchd agent.
Next: repository Settings > Secrets and variables > Actions > Variables > New repository variable
      AIVERSE_MAC_RUNNER = 1
Keep the Mac awake with the build volume mounted (the agent starts at login). Remove with --remove.
EOF
