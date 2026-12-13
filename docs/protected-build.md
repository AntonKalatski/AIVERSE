# Protected build

Opt-in protection that raises the cost of unpacking a shipped AIVERSE game and copying it. It is a build
option: the engine stays neutral, ordinary and Debug builds are unchanged, and nothing is enabled by default.

**Honest scope.** Anything that runs on a player's device can, with enough effort, be read. Protection makes the
cheap attacks fail — generic and AI-assisted unpackers, a bare copy of the game folder — and makes the expensive
ones expensive. Game logic and economy that must not be cheated belong on a server (the engine's authority
servers), not here.

## Settings — `game.json` "protection"

| Field | Default | Meaning |
|---|---|---|
| `encryptAssets` | `false` | Turns protection on for Release builds. |
| `keySource` | `"derived"` | `"derived"`: offline key hidden in the binary. `"server"`: online key from your key server. |
| `keyServer` | — | Key server URL for `"server"`: `https://…` (plain `http://` only for `localhost` / `127.0.0.1`). |
| `offlineAfterActivation` | `true` | `"server"`: keep the activation on the device so later launches work offline. `false`: every launch asks the server. |
| `stripSymbols` | `true` | While protected: hidden symbol visibility and stripped symbol tables. |
| `antiDebug` | `false` | While protected: the game refuses to open its content while a debugger is attached. |
| `obfuscateCode` | `true` | While protected: hidden protection strings / constants and `AIVERSE_OBF(...)` marks with a per-build seed; per-build code layout where the linker is lld. |

Edit them in Studio (Build panel → **Protection** card: mode, symbol strip, key server, with a description of
what each mode does and costs, code obfuscation, anti-debug), through MCP `set_manifest {path: "protection"}`, or by hand. A one-off
protected build without changing `game.json`: `aiversebuild --protect` / MCP `build_start {protect: true}`.

Release only: a Debug build of a protected project is built unprotected (MARKUP, LivePatch and the Agent
Bridge keep working); an explicit `--protect` with Debug is an error. "MARKUP in a Release build" (`game.json`
`markup.release`, docs/markup.md) and protection exclude each other: Studio, `aiversebuild`, MCP and CMake refuse both at once.

## Modes

| Studio mode | Fields | What it does | Result | Cost |
|---|---|---|---|---|
| Off | `encryptAssets: false` | Ordinary build. | Any `.rpak` tool unpacks the content. | — |
| Basic · offline key | `encryptAssets: true`, `keySource: "derived"` | Every packed file and the pack's file list (TOC) are AEAD-encrypted (XChaCha20-Poly1305), decrypted in memory on read. A fresh key per build, compiled in with a layout unique to the build; the game opens only its own pack and wipes plaintext after use. | Generic unpackers get nothing; tampered files are rejected. The key can be recovered from the binary by a determined reverse engineer. | +16 bytes per file; works offline; all platforms. |
| Strengthened · online key | `keySource: "server"`, `keyServer` | Content encrypted; the key is not in the game. First launch on a device activates with your key server. | A copied build does not start without your server; leaked builds can be revoked. Neither the binary nor the server data alone opens the content. | Internet on first launch per device; you run a key server (Web: it must allow the game's site, CORS). |

## How it works

**Pack encryption** (`engine/pack/PackCrypto`, Stage 1). Each blob's stored payload is sealed with
XChaCha20-Poly1305; the nonce is derived from the build's content hash and the blob's location, so builds stay
byte-reproducible and the pack holds no key or salt. The table of contents stays readable (paths, not bytes).

**Offline key** (`engine/pack/ProtectedKey`, Stage 2). `aiversebuild` draws a random key K per build, seals the
pack and passes a wrapped copy to the native build (`AIVERSE_PROTECTED_KEY`); `protectedBuildKey()` restores it.

**Symbols** (Stage 3). `AIVERSE_PROTECT_STRIP`: `-fvisibility=hidden` and a stripped symbol table (ELF `-s`,
Mach-O `-x`, Web `-g0`). JNI entry points are `JNIEXPORT`, so Android libraries still load.

**Online key — split key** (Stage 4). The build draws K, a build secret S and a 16-byte build id. Only S
(scrambled), the build id, an 8-byte key check `kcv = BLAKE2b("aiverse-protect-kcv-v1" | K)[0..8]` and the key
server URL go into the binary (`AIVERSE_PROTECT_SERVER_URL`, `_BUILD_ID`, `_KCV`, `_CACHE`). The build writes a
**grant** for the server to `<out>/protected-keys/<id>-<version>-<build>-<build id prefix>.json` — outside every
target folder, so it is never uploaded with the game:

    wrapped = K xor BLAKE2b-256(key = S, "aiverse-protect-grant-v1" | build id | nonce)

Before the first pack is mounted (`platform::protectedContentKey()`; `ContentReader` reads the result through `pack::activatedContentKey()`)
the game uses a grant cached on the device (`<userDataDir>/protected/<build id>.grant`, if allowed), otherwise
asks the server over the platform HTTP stack (no redirects, reply ≤ 4 KiB, 15 s timeout), unwraps K with S and
checks the kcv. On failure the pack mounts without a key, every read fails, and
`platform::protectionStatus().error` explains it (the client shows it instead of "game.json not found").

### Key server protocol

    POST <keyServer>
    Content-Type: application/json
    {"schema":1,"build":"<32 hex>","game":"<game id>"}

    200 {"schema":1,"build":"<32 hex>","nonce":"<48 hex>","wrapped":"<64 hex>"}
    4xx/5xx  activation refused (the game shows "key server refused activation (HTTP n)")

`tools/protected_build/key_server.py --grants <Builds>/protected-keys [--revoke <build id>]` is the reference
implementation (local testing, and the protocol a production server follows). A production server should add
HTTPS, licence or store-receipt checks, rate limits and logging; it never needs S, and its grants alone do not
open the content.

**Hardening around the cipher** (Stage 5). No custom cipher: the standard AEAD stays, and the work goes into
everything around it.

- *Per-build key layout.* The key (offline) or the build secret (online) is compiled in as
  `stored[perm[i]] = k[i] ^ share[i] ^ pad[i]` with a random 32-byte share and byte order drawn for every build
  (`AIVERSE_PROTECT_SHARE`, `_PERM`; `pad` is BLAKE2b over the share). Two builds of the same game carry
  different bytes, so a key-finding script written for one build does not work on the next. The key server
  URL is masked with the same layout (`maskWithLayout`), so `strings` on the binary does not show it.
- *Shorter plaintext window.* Every file is its own AEAD unit, decrypted only when it is read; there is no
  "unpack everything" step. The pack keeps its key masked between reads and zeroes its decrypt and
  decompress buffers; the key is unmasked only for one read and wiped after. Texture loaders (2D sprites and
  atlas pages, model images) zero the encoded file and the decoded pixels right after the GPU upload, so the
  pixels live in GPU memory, not in freed heap blocks.
- *Content binding.* The binary pins its content pack: BLAKE2b-256("aiverse-protect-toc-v1" | header | TOC)
  (`AIVERSE_PROTECT_CONTENT`, `Pack::tocDigest()`). `pack::acceptProtectedPack` refuses an unencrypted pack, a
  pack whose digest differs (edited, swapped, or another build's), and then checks every read against its
  hash. Protected builds never fall back to loose files next to the game. A refusal shows "Game content
  rejected: … Reinstall the game."
- *Anti-debug* (`antiDebug`, `AIVERSE_PROTECT_ANTIDEBUG`). Before the key is unwrapped the game checks for a
  debugger (Windows `IsDebuggerPresent` / `CheckRemoteDebuggerPresent`, Apple `P_TRACED`, Linux and Android
  `TracerPid`) and refuses: "A debugger is attached to this protected game.". A speed bump, not a wall.
- *Executable integrity.* Left to OS code signing on the platforms that matter most (Android APK/AAB signature,
  iOS and macOS code signature); the binary itself verifies the content, not its own code.

`aiversebuild` refuses `--no-pack` and `--precompile-metal` with protection: both ship loose content.

**Sealed table of contents** (Stage 6). New protected packs also seal the stored TOC (`kFlagTocEncrypted`,
nonce `tocNonce(contentHash)` in its own domain): without the key a `.rpak` shows neither file names nor sizes nor
the chunk table, and `Pack::open` fails ("the table of contents needs the build's key"). Older protected packs
(TOC in the clear) still open.

**Online key for Web** (Stage 6). Web builds with `keySource: "server"` link `platform/web/protect-activate.js`
(`--pre-js`; aiversebuild fills in the key server URL, build id, game id and `offlineAfterActivation`). Before
`main()` the page POSTs the same activation request as the native game (`fetch`, no redirects, 15 s, reply
≤ 4 KiB) and leaves the reply in `Module.aiverseGrant`; the module unwraps it with the build secret compiled into
the WebAssembly and checks the kcv, exactly as on native. With `offlineAfterActivation` the grant is kept in
`localStorage` (`aiverse-grant-<build id>`); a grant that does not unlock is forgotten so the next visit
activates again. The browser calls your server from the game's page, so the server must allow that origin:
`key_server.py --allow-origin https://your.site` (`*` for local tests) answers CORS and the preflight. The URL
and build id are visible in the page — they are in every request anyway; the grant alone opens nothing.

**Native code obfuscation** (Stage 6, `obfuscateCode`). `aiversebuild` draws a seed per build
(`AIVERSE_PROTECT_OBF_SEED`):

- `engine/core/Obfuscate.h`: `AIVERSE_OBF("text")`, `AIVERSE_OBF_U32(x)`, `AIVERSE_OBF_U64(x)`. With
  `AIVERSE_OBFUSCATE` the literal or constant is XOR-encrypted at compile time with a keystream from the seed,
  the line and a counter, and decrypted on use through a volatile key read (so the optimizer cannot fold it
  back). Without it the macros are the plain value. The engine's protection code (domain strings, scramble
  secret) uses it, and every project native module gets the define: mark the strings and constants your own
  licence or anti-cheat logic depends on.
- Where the linker is lld (Android NDK; Linux when `-fuse-ld=lld` links) Release objects use
  `-ffunction-sections` and the link shuffles `.text.*` with the seed (`--shuffle-sections`), so offsets and byte
  patterns differ from build to build.
- Not done on purpose: control-flow flattening. It needs an LLVM pass plugin, which Apple's clang (iOS/macOS)
  cannot load and Android/Web toolchains do not ship; the string/constant hiding and per-build layout work on
  every toolchain.

## Not yet

- Self-hash of the executable on desktop (mobile relies on OS code signing).
- Control-flow flattening (see above).
