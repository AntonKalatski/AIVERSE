# SPATIUM Stage 32A — paired physical Metal frame cost

Task #341. Code commit e396e25c74e10c42ccedea1a73572b4835ae8f16; previous 00e8280d.

StrataMetalFrameCost.h: isolated exact workload key; paired complete physical frame samples, separate normalized CPU/GPU clocks, EWMA, strict monotonic nearby pairs, five-pair minimum and expiration. No GPU preference without independent acceptance; no summed overlapping clocks. Tests registered in CMake. Manifest and ledger updated.

Actual evidence: standalone GCC and Clang -std=c++20 -O2 -Wall -Wextra -Werror -pedantic and Clang ASan/UBSan builds and runs PASS. Exact local Git hashes header df21f9cd4a23412d4c016325722125b8d4cd3676 and test 469c02eb1c6099a06e300baad2ca7090b6a03897 matched committed blobs. Linux; xcrun absent; git ls-remote exit128 DNS failure. Full CMake, CTest, native renderer/GPU timing and catalog not run. Next integrate explicit paired benchmark producer using existing Device GpuTimingRouter, no live automatic routing or main merge.
