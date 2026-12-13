# HTTP resume of chunk files over 2 GiB on Windows

Base: main at 466bbd7bf0. Branch `fix/http-resume-large-files-windows`, commits:
- 039b51cbbe (`engine/pack/http/HttpWin.cpp`, `tests/remote_tests.cpp`): fix and test.
- the docs commit after it: manifest, feature policy, roadmap entry and this handoff.

## Problem

`fetchHttp` in `engine/pack/http/HttpWin.cpp` resumes a partial chunk file with a Range request. It took the file size through `fseek`/`ftell`. `long` is 32-bit on Windows (MSVC and MinGW), so for a partial file of 2 GiB or more `ftell` returned -1, the size became 2^64-1 and the request went out with `Range: bytes=18446744073709551615-`. The server answers 416, and the fetcher treats 416 as "already complete", so a large download never resumed.

Other fetchers are not affected: `HttpCurl.cpp` uses `stat`; Apple and the shipped Android ABIs (arm64-v8a, x86_64) have a 64-bit `long`.

## Change

`HttpWin.cpp` uses `_fseeki64`/`_ftelli64`; a failed or negative result means no resume (download from the start).

## Tests

New `chunk_download_resumes_a_partial_file_over_2gib` in `tests/remote_tests.cpp`: a partial file is extended to 2 GiB + 4 KiB with `std::filesystem::resize_file` (no data written), `pack::fetchHttp` runs against the local `net::HttpServer` (which answers 416), and the server must see `Range: bytes=2147487744-`. The test skips if the file cannot be created, loopback sockets are missing, or the build has no HTTP fetcher; it removes its temp folder.

Windows MSVC (Visual Studio 17 2022, Release, target `aiverse_remote_tests`):
- Without the fix: `FAIL tests/remote_tests.cpp:270: pack::headerValue(seen.headers, "range") == "bytes=2147487744-"`, `94 checks, 1 failed`.
- With the fix: `[ OK ] chunk_download_resumes_a_partial_file_over_2gib`, `94 checks, 0 failed`.

## Not run

Linux (libcurl path), macOS, Android and web.

## Next step

Review, run the test on Linux through CI, then PR to upstream.
