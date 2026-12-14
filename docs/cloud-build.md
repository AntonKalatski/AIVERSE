# Cloud build

Build an AIVERSE game for iOS, Android, Windows, macOS, Linux and the web from one computer, without a Mac,
Xcode, the Android SDK or Windows. Studio's **Build in the cloud** button (Build panel → **Cloud build**) runs
the build on GitHub Actions in your game's own repository, shows progress per platform and downloads the
finished `.ipa`, `.apk`/`.aab`, `.exe`, `.app` and web build into `Builds/cloud/<run>/`.

**Who pays.** The build runs on your repository's GitHub Actions minutes: standard GitHub-hosted runners are
free for public repositories; private repositories use the account's monthly quota, where a macOS minute counts
×10 and a Windows minute ×2. Your own runner (for example a Mac you already have) costs nothing. AIVERSE runs no
servers and sees neither your code nor your secrets.

## How it works

1. The game folder lives in a GitHub repository (`origin` on github.com).
2. Studio writes `.github/workflows/aiverse-build.yml` into it (from `platform/cloud-build/aiverse-build.yml`).
   That small file calls the engine's reusable workflow
   `chromealex/AIVERSE/.github/workflows/game-build.yml@v<engine>`, so build logic stays in one place and
   a new engine version comes in by changing the tag.
3. **Build in the cloud** dispatches it for the pushed state of your branch. Each platform is a job: it checks
   out the game (Git LFS on) and the engine at the version your `.aiverse` file names (`engine`: tag
   `v<engine>`; `engine-ref` overrides it), builds `aiversebuild` and packages that platform.
   macOS and iOS share one Mac job.
4. Studio polls the jobs (current step, progress, warnings such as "signed with the debug key") and downloads
   the artifacts `aiverse-<platform>`. A tag `v1.2.3` pushed to the repository builds everything and attaches
   it to a GitHub Release.

Studio talks to GitHub only through the GitHub CLI (`gh`), which keeps your sign-in and encrypts secrets.
Studio installs it into `~/.aiverse/toolchains/gh` if it is missing (or `brew install gh`, `winget install
GitHub.cli`); sign in with the browser flow (a one-time code) or a personal access token with `repo` and
`workflow` scopes.

## Signing

Without secrets every platform still builds: APK/AAB with the debug key (installs for testing; Google Play
refuses it), ad-hoc signed `.app` (Gatekeeper asks on first launch), unsigned `.exe` (SmartScreen warns), and
for iOS a Simulator app plus the Xcode project. Add the repository secrets to sign (Studio → Cloud build →
**Set up signing** stores them with `gh secret set`; values are never readable again):

| Platform | Secrets | Result |
|---|---|---|
| Android | `ANDROID_KEYSTORE_BASE64`, `ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS`, `ANDROID_KEY_PASSWORD` | Release-signed APK and AAB for Google Play. Studio can create the keystore (kept in `~/.aiverse/keystores`; back it up — updates must use the same key). |
| iOS | `APPLE_TEAM_ID`, `ASC_KEY_ID`, `ASC_ISSUER_ID`, `ASC_KEY_P8_BASE64` | Signed `.ipa` (automatic signing with an App Store Connect API key); optional TestFlight upload. Needs an Apple Developer account, not a Mac. |
| macOS | `MACOS_CERT_P12_BASE64`, `MACOS_CERT_PASSWORD` (+ the App Store Connect key to notarize) | Developer ID signed and notarized `.app`. |
| Windows | `WINDOWS_CERT_PFX_BASE64`, `WINDOWS_CERT_PASSWORD` | Authenticode-signed `.exe`. |

A protected build with an online key (`docs/protected-build.md`) also uploads `aiverse-protected-keys` with a
3-day retention; Studio downloads it into `protected-keys/`. Upload those grant files to your key server and
never ship them; they are never attached to a Release.

## Your own runners

Pass `runners` to `cloud_build_setup` (Studio writes it into the workflow file): a JSON map from platform to
`runs-on`, for example `{"macos": ["self-hosted", "macOS"]}` sends macOS and iOS to your Mac. Register the
runner in the repository settings (Settings → Actions → Runners); the engine's `.github/scripts/setup-mac-runner.sh`
shows what a Mac needs.

## MCP and the tool

| MCP operation | What it does |
|---|---|
| `cloud_build_check` | GitHub CLI, sign-in, repository, workflow on the default branch, unpushed commits, signing per platform, problems |
| `cloud_build_setup` | Writes the workflow file and `Builds/` in `.gitignore` (no commit) |
| `cloud_build_push` | Commits only the workflow file and `.gitignore` and pushes (ask the user first) |
| `cloud_build_start` | `platforms`, `config`, `ref`, `engineRef`, `protect`, `testflight` → `runId`, `url` |
| `cloud_build_status` / `cloud_build_runs` | Per-platform state, step, progress, warnings, artifacts, runner minutes |
| `cloud_build_cancel` | Cancels a run |
| `cloud_build_download` | Artifacts into `Builds/cloud/<runId>/<platform>/` in the background (`build_status`) |
| `cloud_build_secrets` / `cloud_build_secret_set` / `cloud_build_android_keystore` | Signing secrets by name; set one; new Android keystore + its four secrets |
| `cloud_build_login` / `cloud_build_install_gh` | Sign in (browser flow or token); install the GitHub CLI |

All of them run `tools/cloudbuild/cloud_build.py --json <command>`; it works on its own too
(`python3 tools/cloudbuild/cloud_build.py status --project <game> --run <id>`). Skill: `aiverse-cloud-build`.

## Workflow inputs (`game-build.yml`)

`platforms` (`all` or a comma list), `config` (`Release`/`Debug`), `project-path` (game folder inside the
repository), `engine-ref`, `engine-repository` (a fork works), `template` (package an official catalog template
instead: engine self-test), `protect`, `shader-warmup`, `testflight`, `publish-release`, `runners`,
`retention-days`, `request-id`. The engine repository tests it with `.github/workflows/cloud-build-selftest.yml`.

## Limits

- The cloud builds what is pushed: local uncommitted changes are not in it (Studio warns; it never pushes your
  work without a click).
- Files over 100 MB need Git LFS (GitHub refuses them otherwise; the workflow warns).
- Each run builds the engine from source; the compiler cache makes later runs faster. First runs of the skirmish
  template on standard GitHub-hosted runners (2026-12-14, empty cache): Web 18 min, Windows 20 min, Android
  19 min, Linux 20 min, macOS .app 76 min, iOS about 115 min (the Mac job builds macOS and iOS one after the
  other, so asking for both takes about three hours). In a private repository Mac minutes count ten times
  against the GitHub plan; on a public repository they are free. A self-hosted Mac (see above) is the fast path
  for Apple builds.
- GitHub only. GitLab and Bitbucket are not supported in 4.2.0.
