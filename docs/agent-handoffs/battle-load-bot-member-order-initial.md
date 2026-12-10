# Battle load: a bot's Simulation outlives its NetClient

Base: main at 27dae8195f. Code commit 596de370ac.

## Problem

`aiverse_battle_tests` aborted now and then on Linux gcc/clang with glibc's `corrupted size vs. prev_size`.

Under AddressSanitizer it fails on every run, in `hosted_battles_on_a_bad_mobile_link` (`tests/net_mobile/battle_tests.cpp`). The report is a heap-use-after-free:

- the read is in `RollbackSession::~RollbackSession` (`engine/net/Rollback.cpp:25`, `sim_.setCommandSink(nullptr)`), called from `NetClient::~NetClient`, called from `~Bot` (`apps/battle/BattleLoad.cpp`);
- the memory was freed by `~Bot` destroying `Bot::sim`, and allocated in `HeroDuelGame::create`.

`Bot` declared `net` before `sim`. Members are destroyed in reverse order, so the Simulation went first and the session inside the NetClient then wrote into freed memory. The `std::function` move-assign in `setCommandSink` also writes into the freed chunk, which is what glibc caught without ASan.

`runBattleLoad` is the same code path as `aiverse_battle` and the editor's `battle_net_simulate` op.

## Change

`apps/battle/BattleLoad.cpp`: `Bot::sim` is declared before `Bot::net`, with a comment. This is the rule already used in `apps/client/GameClient.h` (`net_` after `sim_`), `apps/netbot/main.cpp` and `tests/net_tests.cpp`.

Safe for the rest of `runBattleLoad`: `b.sim` is only reassigned when `matchReady()` is true, which needs `!session_`, so no live session holds the old Simulation then. `Bot` is only created with `std::make_unique<Bot>()`.

A search for other owners of both a `NetClient` and a `Simulation` found no other one with the reverse order.

## Tests

Fork CI, Linux x64, `-DCMAKE_CXX_FLAGS=-fsanitize=address -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address -DCMAKE_BUILD_TYPE=RelWithDebInfo`, target `aiverse_battle_tests` only, with #326 merged (main does not build with `-Werror` without it):

- main at 27dae8195f: gcc and clang fail, ASan heap-use-after-free as above (run 47679908781).
- this change at 596de370ac: gcc and clang pass (run 47681659586).

## Not run

Windows MSVC, macOS, arm64, Android, web. The full test suite without the sanitizer.

## Next step

Mac quick gate on the merged tree.
