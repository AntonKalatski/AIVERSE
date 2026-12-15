# Online reply integers never throw out of pump()

Base: main at 91db1ef14a. Branch `fix/online-reply-int-no-throw`, code commit
a4288d6109c9d0c91e5de6af28b2fb8d302dc283.

## Problem

`toReply` (`engine/net/online/Online.cpp`) guards only `Json::parse`. Every reply field was then read with
`Json::getInt`, that is `Json::integer`, which throws `JsonError` for a number with an exponent (`1e2`: the plain
decimal path refuses exponents) and for an integer literal outside int64. These reads run in the completion callbacks
that `OnlineClient::pump()` executes without a try block, and `GameClient::frame` calls `OnlineHost::update` (and so
`pump()`) unguarded. One odd number in a server reply, for example a matchmaking poll
`{"request":"r1","state":"waiting","slot":1e2}`, a party `"maxSize":1E1` or a save `"revision":99999999999999999999`,
threw out of the client frame. Even if caught higher up, the rest of the swapped `ready` batch was lost, and
`OnlineHost::polling_` stayed true (`applyMatch` threw before the host callback reset it), so matchmaking polling
stopped for good. `pushJson` in `OnlineLua.cpp` had the same problem for an out-of-range integer literal.

## Change

- `engine/net/online/Online.h`: inline `online::replyInt(const Json&, const char* key, int64_t def = 0)` returns
  `def` when `Json::integer()` throws `JsonError`.
- `engine/net/online/Online.cpp`: every reply integer read uses it (`saveFromJson`, `Session::fromJson`,
  `applyMatch`, `applyParty`, `partyVoiceTicket`, `metaTransport`, the last keeping its `meta::Code::Invalid`
  default).
- `engine/net/online/OnlineLua.cpp`: the save revision reads in `saves` and `store` use it; `pushJson` pushes an
  integer literal outside int64 as a Lua float. The local config read (`protocol` in `onlineConfigFromManifest`) is
  unchanged: it is game data, not a reply.
- No catch-all in `pump()`: the targeted reads cover every reply integer.
- Valid replies read exactly as before.

## Test

`tests/online/online_client_tests.cpp`: `oddReplyNumbers()`, run by `aiverse_online_tests --unit`, feeds a fake
`Transport` with replies holding `1e2`, `1E1` and `99999999999999999999`: matchmaking queue and poll, party refresh,
save load, then an `OnlineHost` whose matchmaking poll must go on (second poll issued), and the Lua `online.saves`
callback, which must receive the big revision as a float.

Windows, MSVC (Visual Studio 17 2022, x64, Release), fresh build tree, target `aiverse_online_tests` only.

Before the fix (test commit alone, source paths shown repository-relative):

```
threw: number '1e2' is not a plain decimal (exponents are not allowed in game data)
FAIL tests/online/online_client_tests.cpp:102: safely([&] { c.pump(); }) && polled
threw: number '1E1' is not a plain decimal (exponents are not allowed in game data)
FAIL tests/online/online_client_tests.cpp:105: safely([&] { c.pump(); }) && party && c.party().party == "p1" && c.party().maxSize == 0
threw: integer '99999999999999999999' is out of range
FAIL tests/online/online_client_tests.cpp:108: safely([&] { c.pump(); }) && loaded && save.slot == "a" && save.revision == 0 && save.format == 0
threw: number '1e2' is not a plain decimal (exponents are not allowed in game data)
FAIL tests/online/online_client_tests.cpp:123: safely([&] { host.update(2.1); })
FAIL tests/online/online_client_tests.cpp:124: polls == 2
threw: integer '99999999999999999999' is out of range
FAIL tests/online/online_client_tests.cpp:132: safely([&] { host.update(0.016); })
FAIL tests/online/online_client_tests.cpp:134: lua_toboolean(L, -1)
online client unit checks: FAILED
```

After the fix:

```
online client unit checks: ok
```

No compiler warning in the changed files.

Linux CI on the fork (gcc): ctest `online_backend` (the client against the reference server with the battle,
server, meta and voice relay binaries; valid replies read as before) passed.

## Not run

- macOS, iOS, Android, web; the Mac quick gate.

## Next step

Review; squash into main.
