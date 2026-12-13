# studio-plugin-extensions — P6 signed catalog and verified author by signature

Branch: claude/project-thread-yjy40b
Tested SHA: 55ca534a14df6fc5bbfec3879a3d8bdaba5afcc5

## What changed
- tools/pkg/aiverse_signing.py: pure-Python Ed25519 (RFC 8032) sign/verify, base64 helpers, build_message; copied
  into the Studio bundle next to aiverse_pkg.py (apps/studio-native/CMakeLists.txt). CTest aiverse_signing.
- tools/studio-plugins/manager.py: trust_config() reads verified-authors.json schema 2 (authors[].keys,
  catalogKeys; AIVERSE_STUDIO_TRUST_FILE override); read_catalog keeps the exact index bytes, fetches and caches
  index.json.sig and reports signed/invalid/unsigned/bundled; install refuses trusted/native packages from an
  unsigned or invalid catalog once catalog keys are listed; author_of verifies build signatures for authors with keys
  (hosting rule kept for authors without keys); status adds `signature` and `signing`.
- tools/studio-plugins/sign.py: publisher tool (keygen, public, builds, index; AIVERSE_SIGNING_KEY for CI).
- verified-authors.json schema 2 with empty key lists: no behaviour change until keys are published.
- Plugin Manager footer shows Signed catalog / Unsigned catalog / signature mismatch (ru/en).
- Docs: plugin-extensions.md P6 section, plugin-manager.md note; devlog entry and roadmap item studio-plugin-signed-catalog.

## Tests (Linux container)
Evidence studio-plugin-extensions-p6-linux: test_aiverse_signing (RFC 8032 vectors, tamper), test_aiverse_pkg,
manager test (unsigned/forged/changed/signed catalogs, full-access refusal with sandboxed still allowed, author key
verification incl. wrong key and changed digest, keygen file mode and no overwrite), loader test, tsc, test:dock.
Pure-Python verify measured about 3 ms per signature. Also checked against the `cryptography` package for 20 random keys.
NOT RUN: Mac (system Python 3.9 import of aiverse_signing, bundle copy), CMake/CTest build.

## Next
User: generate the catalog and author keys (sign.py keygen) on their own machine, add the public keys to
verified-authors.json, put the private key in an AIVERSE-PACKAGES secret, and sign builds and the index in its publish step.
Then P5 (Dev mode, types, example, MCP, JS-defined ops for sandboxed plugins for Simulation SDK).
