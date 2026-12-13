# Voxel host no longer crashes when it refuses a joining client

Base: main at 466bbd7bf0. Branch `fix/voxel-admit-null-conn`, code commit e24f7dba22 (`apps/voxel/server.cpp`, `apps/voxel/client.cpp`).

## Problem

The admit lambda of the dedicated server (`apps/voxel/server.cpp:31`) and of the listen host (`apps/voxel/client.cpp:73`) did `if(!slot||!server.attach(slot,std::move(c)))c->close();`. `Server::attach` takes the `unique_ptr<Conn>` by value, so `c` is null when attach refuses, and `c->close()` dereferences null.

Trigger: attach refuses a free slot above `players.size()`. The player count is clamp(map players, 1, maxPlayers) (`VoxelGame.cpp:105`), while the slot search runs up to `maxPlayers` (default 8). On a map with fewer players than `maxPlayers`, the first client after the map's slots are full crashes the host. The shipped `voxel_sandbox` template has 8 players and maxPlayers 8, so it does not hit this; a game with a smaller map does.

Found by clang-tidy `bugprone-use-after-move` in both files.

## Change

`if(slot)server.attach(slot,std::move(c));else c->close();`, the same form as `apps/fps/server.cpp:132`. A connection refused by `attach` is closed by its destructor (`UdpPeerConn`, `WsConn` and `LoopbackConn` all close in the destructor).

## Tests

- Fork CI, Linux gcc and Windows MinGW, build and voxel CTest (`voxel_game`, `voxel_server`); the MinGW job ran with the `GL_MAX_TEXTURE_IMAGE_UNITS` fix (branch `fix/gl-max-texture-image-units`) merged, which MinGW needs to build: https://github.com/VirtualMaestro/AIVERSE/actions/runs/47944097187 (success).
- No unit test reaches the crash: it is in the `main` lambdas of the executables. A test would have to start the server binary with a smaller map and connect real clients. The crash path itself was not run.

## Not run

The refused-client path on any platform, Windows MSVC, macOS, web.

## Next step

Review, then PR to upstream. Open question for review: move admit into `voxelgame::Server` so it can be unit-tested, or keep this two-line fix.
