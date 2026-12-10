# Issue #340 — native ARM64 reproduction matrix

Base 466bbd7bf0fe588d9d35eb63d0cc07d2167d19e2. Existing main diagnostic commit 42c7d2c4 splits compile, sample and density assertions; original report states that diagnostic instrumentation masks failure. Restore the exact original assertions behind a test-only macro; default diagnostics and production flags unchanged. Native ARM64 GCC CI runs original -O3, diagnostic -O3, original -O3 with contraction disabled, original -O2 and original -O3 with ASan/UBSan, using the real CMake target and ten repetitions. Record compiler version and architecture. This is diagnostic work, not a confirmed fix or proof of UB/compiler miscompilation. The sanitizer variant can change layout/reproduction. Do not close until root cause or a bounded verified workaround is established. No local ARM64 test execution in this session.

## Native ARM64 CI follow-up (2026-12-07)

- [Reproduction run 47791441908](https://github.com/chromealex/AIVERSE/actions/runs/47791441908), head 886944c03bffa1aafd0f1b7944af75e54db4e999: original and diagnostic O3 abort, original O2 and O3 with contraction disabled pass ten repetitions each.
- Sanitized O3 never ran: GCC 13 emits maybe-uninitialized in libstdc++ std_function.h under the sanitizer build; -Werror blocks compilation.
- ae71a8fb20b1ab24b0159b20ddef4d0417b21b6f adds -Wno-error=maybe-uninitialized to the diagnostic sanitizer matrix entry only. Warnings remain visible; normal Release and production flags remain unchanged. New CI result pending; this is not a fix for the runtime abort.
- Next: inspect ASan/UBSan result, isolate the failed invariant and examine FP contraction and initialization before proposing a narrowly scoped production fix; verify unmodified O3 on native ARM64 and full CI. Do not merge or close #340 yet.

## Stage 3 — optimized backtrace capture

Commit 45d3c076a35e0ec1f45b320c5505958422a75000 adds a separate native ARM64 debug-original-O3 matrix entry (-O3 -g -fno-crossjumping, original assertion). These flags match the reporter's failing debug experiment. On a failed repeat, rerun the exact CTest executable and arguments under GDB, respecting the CTest working directory, with a 30-frame backtrace and ASLR enabled. The failing CTest step remains failed. The baseline O3, O2, no-contract and sanitizer variants are retained; no production or test source changes. Debugger rerun may perturb reproduction and optimized source attribution may be ambiguous. New run not yet validated. Next: compare actual backtrace and sanitizer evidence; do not infer a production fix solely from disabling contraction.
