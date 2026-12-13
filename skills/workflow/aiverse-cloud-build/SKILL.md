---
name: aiverse-cloud-build
description: Build an AIVERSE game for iOS, Android, Windows, macOS, Linux and web on GitHub Actions in the game's own repository through MCP - readiness check, workflow setup, signing secrets, start, progress, download; no Mac or SDKs needed, no AIVERSE servers.
---

# Cloud build

Reference: `docs/cloud-build.md`. Use it when the user wants builds for platforms this computer cannot make
(iOS without a Mac, Android without the SDK, Windows from a Mac) or wants all platforms at once. Local builds
stay `aiverse-release-build`.

1. `cloud_build_check` and follow `problems` in order:
   - no GitHub CLI → `cloud_build_install_gh`, poll `build_status`;
   - not signed in → `cloud_build_login` (browser flow: tell the user the one-time code from `build_status` and
     github.com/login/device) or `{token}` if the user gives one;
   - not a GitHub repository → tell the user to create one and push the game (never create repositories for them unasked);
   - no workflow on the default branch → `cloud_build_setup` (optional `runners` for their own Mac/Windows runner),
     show the user the file, then `cloud_build_push` only after they agree (it pushes to their repository);
   - unpushed commits → ask the user to push: the cloud builds the pushed state.
2. Tell the user who pays: their GitHub Actions minutes (free on public repositories; private: monthly quota,
   macOS ×10, Windows ×2; their own runner free). AIVERSE runs no servers.
3. Signing (`check.signing` / `cloud_build_secrets`): for each chosen platform say whether it will be signed and
   what it is without secrets. Offer `cloud_build_android_keystore {alias, password}` (tell them to back up
   `~/.aiverse/keystores`), and `cloud_build_secret_set {name, value|file}` for Apple (Team ID, App Store Connect
   key ID, issuer ID, .p8) and Windows/macOS certificates. Never echo secret values back.
4. Same project questions as a local release build: MARKUP is Debug-only; protection (`protect: true`) is Release-only
   and follows `game.json` protection; an online-key build returns `protected-keys/` that must go to the key
   server, never shipped.
5. `cloud_build_start {platforms, config}` → `runId`, `url`. Poll `cloud_build_status {runId}` every 30-60 s
   (builds take 20-40 min per platform); report per platform state, the current step and warnings.
6. When finished: `cloud_build_download {runId}` → files in `Builds/cloud/<runId>/<platform>/`.
7. Report honestly per platform: built in the cloud / signed or not / downloaded / launched where you could run it.
   A green cloud job proves it compiled and packaged, not that the game runs on a device.

Runtime library: none. Workflow over the cloud_build_* MCP operations (tools/cloudbuild/cloud_build.py).
