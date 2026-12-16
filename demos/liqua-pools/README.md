# LIQUA pools

Map 1: three liquid volumes from the map's `liqua` section, drawn by the standard game view in glass containers
(`render.walls`): a water fountain with an overflow drain, a mud dam that slumps and stops at its yield speed, and
lava poured from a nozzle that spreads, cools and crusts over before it reaches the drain. Map 2: water and mud
running down a heightfield slope (`"terrain": true`: the ground is the liquid's floor). No game code: the map data
is the whole demo.

Run the client on the project folder, for example
`AiverseGame --project demos/liqua-pools --map 0 --gfx vulkan`.

The volumes use a 35 cm kernel (17.5 cm particle spacing) and 2 solver steps per tick, about 1 500 particles in
all, so the CPU solver keeps up in the deterministic numeric mode in the browser too (about 5 ms per tick natively).

For the native GPU mesh preview, run map 0 with
`AIVERSE_LIQUA_MESH=1 AiverseGame --project demos/liqua-pools --map 0 --spectate`.
Check for `LIQUA resident mesh` in the log. The fountain supplies indexed
depth to the refractive composite. Mud and lava keep their original surfaces.
Omit the variable to compare against the default particle surface.
See `demos/liqua-optics` for the WebGL2 comparison on a tiled background.
