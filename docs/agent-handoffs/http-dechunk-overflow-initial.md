# PlainHttp: chunk sizes that wrap pos + n + 2

Base: main at 2a0214a9fc. Branch `fix/http-dechunk-overflow`, code commit 5156123ca0.

## Problem

`engine/net/PlainHttp.cpp` `dechunk` read the chunk size with `strtoul` and checked `pos + n + 2 > body.size()`. Where `unsigned long` is 64 bits (Linux, macOS, Android) a size line such as `ffffffffffffffec`, `fffffffffffffffe` or `-1` gives `n` near 2^64, the sum wraps, the check passes, and `pos += n + 2` moves `pos` backwards or not at all: the decoder loops forever and appends the rest of the body each time (hang, then out of memory). Any server the plain HTTP client reads can send such a reply. Found by fuzzing `parseHttpResponse`. On Windows `unsigned long` is 32 bits, so the size saturates at 0xffffffff and the old check already failed.

`strtoul` also accepted size lines that are not hex: `""` was read as 0 (end of body, reply accepted as complete), `-1` as 2^64-1, leading blanks were skipped.

## Change

- `dechunk` compares the size with the bytes left: `n > body.size() - pos || body.size() - pos - n < 2` fails the parse. `pos <= body.size()` holds there, so neither subtraction wraps.
- A size line must start with a hex digit; an empty line or a sign fails the parse.

Valid chunked replies decode as before (the existing check in `plain_http_server_and_client` and the new test).

## Tests

New test `plain_http_chunk_size_overflow_is_rejected` in `aiverse_remote_tests`: chunk sizes `ffffffffffffffec`, `fffffffffffffffe`, `ffffffffffffffff`, `-1`, `-a`, a 20-digit size and an empty size line must each fail with a short body; a chunk without its CRLF fails; a valid one-chunk reply still decodes.

- Windows MSVC (Ninja, Release), `aiverse_remote_tests`: 109 checks, 0 failed. With the old `PlainHttp.cpp` and the new test: 1 failed, the empty size line (accepted as a complete empty body). The wrap cases cannot fail on Windows (32-bit `unsigned long`).
- Fork CI, Linux, test commit alone on main 2a0214a9fc (no fix; throwaway branch, deleted after the run), run 48413388464, Linux x64 gcc: `aiverse_remote_tests` aborts after 93 s with `std::bad_alloc` (unbounded growth).
- Fork CI on this branch, run 48413354307: `aiverse_remote_tests` passes on Linux x64 gcc and Linux x64 clang.
- Fork CI on this branch with ASan+UBSan, run 48413370146: Linux x64 clang passes `aiverse_remote_tests`. Linux x64 gcc does not build: `-Werror=maybe-uninitialized` in `engine/net/server/BattleControl.cpp:219`, a file this branch does not touch (gcc with sanitizer flags on main).

## Not run

macOS (owner's Mac gate), Android. The 64-bit `unsigned long` path is the same on macOS and Android as on Linux.

## Next step

Mac quick gate on the merged tree.
