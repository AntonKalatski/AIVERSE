# speech-test-portable-sleep — initial handoff

Branch `fix/speech-test-portable-sleep`, base `main` at fc5d7d187c. Code commit: 91224f5b51.

## Problem

`tests/speech/speech_neural_test.cpp` (added in fe801fed0d) waits for the asynchronous synthesis result with POSIX
`nanosleep`. MinGW does not declare it, so `aiverse_speech_neural_tests` fails to build there:

```
tests/speech/speech_neural_test.cpp:300:103: error: 'nanosleep' was not declared in this scope
```

Seen in Linux CI, Windows MinGW (cross, Wine) job, on main.

## Change

- The wait loop sleeps with `std::this_thread::sleep_for(std::chrono::milliseconds(5))`, the same 5 ms interval;
  `<chrono>` and `<thread>` are included.

## Test

The build itself, then the `speech_neural` ctest.

Linux CI on the fork: MinGW (cross, Wine) builds `aiverse_speech_neural_tests`; gcc builds it and ctest `speech_neural`
passes (0.07 s). The changed wait loop is in `realModelTest`, which runs only when a voice model is given; CI has none, so
the loop itself was compiled, not executed.

## Not run

- The real-model path (needs a Piper / VITS model).
- Windows MSVC, macOS, iOS, Android, web; the Mac quick gate.

## Next step

Review; squash into main.
