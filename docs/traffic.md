# City traffic (computer-driven cars, traffic lights, pedestrians)

A top-down city game (docs/direct-control.md, docs/driving.md) gets living streets from data only: cars driven by the
computer keep their lanes, turn at junctions and stop at red lights; traffic light props show the signals;
pedestrians walk the sidewalks, wait at the kerb and cross at the junctions on "walk", and run away from gunfire.
Simulation: `engine/game/Traffic.{h,cpp}`; the reusable kernels (road network, lanes, signal phases, the bot
driver's pedals, sidewalk paths) are header-only in `engine/mechanics/Traffic.h` and can be used
by a game's native module without the RTS module. Tests: `aiverse_tests traffic_`.

## How it works

- **Road network from the map's tiles.** At setup the map's `tiles.rows` characters listed in `roads.tiles` are road
  cells. A road cell whose horizontal and vertical runs are both longer than `roads.maxWidth` is a junction cell, one
  with only a long horizontal (vertical) run belongs to a road along x (z); connected cells form junction boxes and
  road pieces. Each piece has `width / 2 / laneWidth - parkingLanes` lanes per direction next to its centre line
  (the outer `parkingLanes` per side are left to parked cars). Right-hand traffic unless `"side": "left"`. A map can
  switch traffic off with `"traffic": false`.
- **Signals.** A junction with three or more driven arms is signalised. Its phases: traffic along x green, yellow,
  all red, then the same for z (`signals.green / yellow / allRed`, seconds). Junction offsets are `"random"`
  (fixed per junction position), `"wave"` (a green wave along x + z) or `"none"`. With `signals.lights` the engine
  places one light prop per arm at the right kerb before the stop line, facing the traffic, and switches its type
  between the green / yellow / red types (give each a `view.light` glow of its colour; no `upgraded` event).
- **Cars.** Traffic cars are ordinary `driving` vehicles (types listed in `cars.types` must be in
  `driving.vehicles`) without a driver: this module is their driver. Every tick it keeps a route of lane points and
  turn curves (quadratic Bezier through the junction, never tighter than the car's own steering lock allows at turning
  speed: a long vehicle swings wide into the box; the exit is chosen by `straight` / `turn` weights, U-turn at
  dead ends), steers by pure pursuit (projection on the route plus a speed-dependent look-ahead; a wheeled car steers by
  its rear axle with a look-ahead of at least 1.6 wheelbases, so a long bus or truck follows the line instead of
  cutting the corner and swinging out of its lane after it) and sets the target
  speed from its cruise speed (`speed` range), turns (`turnSpeed`), the next stop line (red: stop; yellow: stop if it
  comfortably can at `decel`) and the nearest body ahead on the road along its path (cars, people, the hero, parked
  cars, wrecks; people get a wider berth). The pedals go into the same vehicle controller the hero drives with, so
  traffic cars crash, push and get pushed. Deadlocks: two cars that wait for each other let the lower entity index
  go; a car stuck behind a parked car / wreck on a straight drives round it over the centre line; a car pushed off its
  route finds the nearest lane again. Cars appear out of sight around the heroes (`spawnMin`..`spawnMax` cells; the
  first tick fills the area) up to `max` and disappear beyond `despawn` (or when stuck / lost out of sight).
- **Islands.** A junction box with blocked, non-road cells strictly inside it (a monument, the middle of a
  roundabout) is driven round: the route follows the lane between the island and the edge of the box, the island on
  the driver's side (anticlockwise on the map for right-hand traffic), and leaves at the chosen arm. The lane is
  tight, so nobody joins a long vehicle (over 2 cells) on it and a long vehicle waits until it is empty.
- **Stop lines.** Cars stop with their nose 0.2 cells before the junction, or before the pedestrian crossing strip
  when the arm has one; the light props stand there too.
- **Buses** (`buses`). Bus types drive the outermost driving lane at `speed` and call at the stops on their side of
  the road: map objects of the `stops` types (shelters, signs) within 3 cells of a driven road piece, and / or one
  stop per side in the middle of every `autoStops`-th road piece of 8 cells or more. At a stop the bus stands for
  `dwell` seconds; up to `passengers` people standing about within 2 cells get on (they leave the world) and up to
  `passengers` get off onto the sidewalk and walk away. The traffic behind waits.
- **Emergency vehicles** (`emergency`). Every `interval` seconds one is called out (up to `max` at a time): it
  drives at `speed` near the centre line, slows for red lights but does not stop, and pushes through vehicles that
  block it for 2 s (never through people). Within `yield` cells ahead of and beside it the others react: whoever
  drives the same way ahead of it keeps going on the kerb side of its lane and through red lights (a queue that
  stopped would trap it); everybody else keeps right and waits at the next junction instead of entering it.
  Sirens and beacons are presentation: give the types a `view.light` with `"pattern": "beacon"` and ask
  `game.traffic_kind(h)` from a view script for the sound.
- **Long vehicles** (over 1.6 cells) take bends at 2.5 m/s at most: slower than `driving.runOver.minSpeed`, so a
  swinging tail pushes people aside instead of running them over. A car creeping past a person it stopped for does
  the same. A vehicle wedged at full throttle with nothing ahead backs off for 1.5 s and tries again.
- **Hijacking.** When a hero gets into a traffic car (`kCmdDirectControlEnter`) it stops being traffic; with
  `pedestrians.driver` its driver is thrown out on the far side and runs.
- **Pedestrians.** People of `pedestrians.types` (placed by the map or spawned around the heroes up to `max`)
  walk breadth-first paths (`route` cells long) over the sidewalk cells (`pedestrians.walk` characters) and the
  crossing strips: the first row of a road piece next to a junction, when sidewalks touch it on both sides. They
  get one waypoint at a time (a blocked walker never re-paths across the road), keep a personal offset from the
  sidewalk centre line (`side`), pause between walks (`pause`), and at a signalised junction wait at the kerb until
  the traffic across their way is green and at least 1.5 s of its walk window (`signals.walk`) are left. A person
  who is hurt, sees a shot, a hit or a death within `panic.radius`, or has a fast car (driven by a hero) coming at
  him panics: he runs (`panic.speed` multiplier) toward the sidewalk cell farthest from the threat for
  `panic.seconds`, signals ignored. Whoever stands in the way of anything that rolls faster than 3 m/s (within 1.2 s
  of it) jumps to the side out of its path, wherever that is, and goes back to his walk. Orders from scripts or the computer player end the walk (the script owns it).
- **Big cities.** Only the surroundings of the heroes are simulated, and no per-tick cost grows with the map:
  cars, buses and people are spawned by sampling cells of the square around a hero and removed beyond `despawn`;
  light props exist only at junctions within `signals.radius` of a hero (signal phases are a pure function of the
  tick, so `game.traffic_light` still answers anywhere); pedestrian paths are searched in a window of
  `route max + 8` cells; parked vehicles at rest sleep (docs/driving.md), so hundreds of them cost nothing until
  something hits one. Setup is linear in the map cells (network, masks: about 20 bytes per cell). Measured on a
  384 x 384 city with 690 parked cars, 18 cars, 2 buses, 40 people: 0.3 ms per tick, 0.04 ms of it this module.
- **State / determinism.** `TrafficStore` world resource: hashed, saved after the vehicles, copied by rollback
  snapshots. Fixed maths, entity-index order, randomness from the simulation RNG only. Games without the block keep
  their checksums and save layout.

### Recurring population update budget

The existing population scheduler supports optional `traffic.population.updatePeriodTicks` (0 or absent: two seconds at simulation tick rate; 1..36000 explicit) and `maxUpdatesPerTick` (0 or absent: automatic; 1..200000 explicit). It uses `lib::runtime::planRecurringWork` and the existing saved citizen cursor. For an unchanged ordered set of N citizens, it visits ceil(N / periodTicks) per tick, limited by the configured cap; actual worst revisit is ceil(N / visitsPerTick). If the cap is too small the desired period is not met. The `simulation_budget_plan` MCP/Studio operation previews these values without changing rules.

Example: 200000 citizens, 60 Hz, target 120 ticks, cap 1000 gives 1000 visits/tick and a 200-tick maximum revisit interval. This bounds population decision visits only; it does not bound full tick time, parking bookkeeping, pathfinding, or vehicle physics. Defaults preserve the historical visit order except for safe cursor rollover at uint32 exhaustion; no new serialized fields. Change rules only at normal project/simulation setup boundaries.

## The living city: incidents and services

`engine/game/TrafficCity.cpp`. Things happen, and the service that answers that kind of thing sends a vehicle.
Tests: `aiverse_tests traffic_city`.

| incident | raised when | answered by (`answers`) | what the service does |
|---|---|---|---|
| `injured` | a person (pedestrian type, thrown-out driver, crew member) is killed: a `body` object is left | ambulance | the crew walks to the body, works, takes it along; the person is treated for `treat` seconds in the hospital the ambulance came from and then walks out of it and goes on. A killing blow of `lethal` x max hp or more in one hit (a rocket, a car at speed; default 2) is fatal: the body is taken to the hospital all the same, nobody comes back |
| `crime` | a hero shoots, kills a person or blows up a car **and somebody within `witness` cells saw it**; scripts report robberies with `game.traffic_report` | police | officers get out and attack-move to the scene; while the offender is within 15 cells they go for him (up to `maxWork` seconds) |
| `fire` | a vehicle is destroyed: a `fire` object burns at the wreck for `burn` seconds and hurts what stands within `fireRadius` (`fireDamage` per second; a burning car next to another one can set it off too) | fire service | stands at the fire for `work` seconds and puts it out |
| `wreck` | a destroyed vehicle leaves a `wreck` object; a car a hero left on a driving lane or in a junction for `abandon` seconds | tow truck | waits until no fire burns within 3 cells, then loads it; it is put next to the nearest `lots` object (rows of four) or simply taken away |

- **Dispatch.** Every half second each open incident gets a free vehicle of a service that answers it (`max` on
  call per service). It drives out of the nearest station object (`stations` types within `range` cells of the
  incident, on the station's side of the road); with no station near it arrives from out of sight. It is a traffic
  car with an address: at every junction it takes the exit on the shortest way (in road pieces) to it, with a siren
  (`"siren": true`: the emergency rules above) or as ordinary traffic (tow trucks). Vehicles on call are not removed
  with the distance to the heroes. A call that takes longer than `timeout` goes back to the queue.
- **At the scene.** The vehicle stands (no siren any more, traffic passes). With a `crew` type, `crewCount` people
  get out on the kerb side and walk to the spot; the work starts when one of them is there. Afterwards the crew
  walks back and the vehicle returns to its station and drives in (or leaves as ordinary traffic). A vehicle that is
  wrecked or stolen on call loses its crew and the call is given to the next one.
- **One thing leads to another.** A thrown-out driver's car theft, shots and killings bring the police only when
  there was a witness; officers and medics who die become `injured` incidents themselves; fires damage people (who
  panic) and cars (which may blow up in turn); wrecks block lanes until the tow truck comes, and traffic drives
  round them; a body nobody collects disappears after `bodyTime`, a wreck after `wreckTime`.
- Scripts: `game.traffic_report(kind, x, z [, offender])` (a robbery, a grenade fire: `"fire"` places the fire
  object) and `game.traffic_incidents()` (HUD markers, missions).

```json
"services": {
  "ambulance": {"answers": "injured", "types": ["ambulance"], "stations": ["hospital"], "crew": "medic", "crewCount": 2, "work": 4},
  "police":    {"answers": "crime", "types": ["police"], "stations": ["precinct"], "crew": "cop", "work": 8, "maxWork": 60, "owner": 2, "max": 2},
  "fire":      {"answers": "fire", "types": ["fire_engine"], "stations": ["fire_station"], "work": 6},
  "tow":       {"answers": "wreck", "types": ["tow_truck"], "work": 4, "speed": [7, 9], "siren": false}
},
"incidents": {"body": "ped_down", "bodyTime": 90, "treat": 60, "lethal": 2, "wreck": "car_wreck", "wreckTime": 300,
              "fire": "fire", "burn": 45, "fireDamage": 6, "fireRadius": 1.2, "abandon": 40, "witness": 7,
              "lots": ["tow_lot"], "crimeTime": 60, "timeout": 150}
```

`body`, `wreck`, `fire` and the station / lot objects are ordinary prop types (`move.speed` 0, `invulnerable`); give
the fire a `view.light` and particles. Crew types are ordinary units: officers need `weapons` and an `owner` whose
team is hostile to the heroes' to fight them. Service keys default to `range` 90, `crewCount` 2, `work` 5,
`maxWork` 60, `max` 1, `speed` [12, 15].

## Population: homes, jobs, shifts

`engine/game/TrafficPopulation.cpp` (who, where, when) and `TrafficCommute.cpp` (how they get there), rules
`traffic.population`. Tests: `aiverse_tests traffic_population`.

- **Places** are homes and workplaces: map objects of the types in `objects` and the entries of the map's
  `"places": [{"kind": "shop", "pos": [x, z]}]`. A place kind says how many people live there (`lives`) and how
  many work there per shift (`jobs`, `shifts` as `[from, to]` hours; `to` < `from` is a night shift). The door of a
  place is the nearest sidewalk cell (within 6 cells).
- **Citizens.** On the first tick `count` citizens are created: homes fill in place order, the jobs are dealt out at
  random, whoever is left has no job. Everybody has a type of `types` (default: the pedestrian types).
- **The day.** `dayLength` seconds are 24 hours, starting at `startHour`. A citizen leaves home early enough to
  walk to work (plus up to 20 minutes of his own), works his shift and goes home. A citizen nobody is near is a
  record that is looked at every two seconds: at home, at work, or on his way from A to B between two times.
- **Near a hero** a citizen on his way becomes a real pedestrian (at his door when he leaves in sight, else on the
  sidewalk at the edge of sight), walks to the door of his destination, crossing on "walk" like everybody, and goes
  in. `live` caps how many are on the street at a time. When the heroes leave he goes on unseen from where he is.
  So anybody can be followed from his home to his workplace; `game.traffic_citizen(h)` tells who he is.
- **On foot** he takes the shortest way over the sidewalks and crossings of the whole map (A*, `trafficWalkRoute`):
  round a river to its bridge, round a fenced block. Only when no sidewalk leads to the door at all does he finish
  the way unseen.
- **By car** (`car` percent of the citizens, types `carTypes`, default `cars.types`). His car stands in the parking
  lane next to the house / the workplace while a hero is around (`parked` real cars at a time; roads need
  `parkingLanes`). When he leaves it pulls out, drives the junction graph to his address like a service vehicle,
  pulls into the parking lane there (when the spot is free; else he is dropped off and the car drives on), he gets
  out on the kerb side and walks to the door. Unseen he moves at `drive` cells/s and drives into sight at the edge
  of it. A hero who takes the car while he drives puts him on the street (he goes on on foot); a parked car that is
  gone or has somebody in it when he comes for it is a crime report, and he walks from then on.
- **By bus** (`bus` percent; needs `traffic.buses`). He takes the line whose stops are nearest to both doors (within
  `stopRange` cells, no changes) when that saves walking: walks to his stop, waits for a bus of that line (two
  minutes, then he walks), rides in that very bus and gets off at his stop. Unseen he rides at `ride` cells/s; a
  bus of his line that calls at his stop when he is due lets him off, else he appears at the stop when the ride is
  over. When his bus leaves the street (out of sight, taken by a hero) he rides on unseen.
- **Children** (`parents` percent; a place kind with `"children": N` is a school or a kindergarten with that many
  places). A working parent with a day shift who walks or drives takes his child to the nearest school with room:
  in the morning home, school, work; after work the school again, then home. On foot he stops at its door for a
  moment, by car at its kerb. `game.traffic_citizen(h).school` is the place, `.via_school` true while it is ahead.
  The child itself is not a unit yet.
- **Bus lines** (`buses.lines`). A line is a loop through its `via` points by the shortest roads; its buses keep
  to it and call at the stops on its way (two stops within three cells on one side are one). `"lines": N` (default
  4, at most 7) lays lines out over the road network: a ring through its corners, the middle row and column, the
  diagonals, the top and bottom rows; `"lines": [{"id": "7", "via": [[x, z], ...]}]` gives them; `"lines": 0`
  lets the buses roam as before. New buses go to the line that is shortest of them.
- **Bus depots and drivers** (`buses.depots: [[x, z], ...]`, `buses.crew`: a place kind). With depots a bus comes
  out at the step of its line nearest a depot, seen or not, and is not taken away for being far from the heroes.
  With `crew` the number of buses on the lines is at most the number of that kind's citizens at work now: when a
  shift ends the first bus past its depot goes in (riders get off), when the next shift arrives buses come out.
  Lua vars `traffic_bus_drivers`, `traffic_buses`. A place kind with `liveWithin: N` (cells) hires first, and its
  workers live within N cells of their workplace (homes are swapped with other citizens) and walk to work.
- Spline roads keep the outer `parkingLanes` of a side with two or more lanes for parked cars, as roads of tiles do.
- **Junctions on spline roads.** A car without an address (no trip, no call, no bus line) never turns into a dead
  end: a piece toward an open end, or into a junction whose other arms all lead only into dead ends (peeled from the
  leaves), unless every way on is one. A car that has not reached the stop line waits there while the lane it would
  leave the junction by is held up just past it (don't block the box). Nobody parks within about a car's length of a
  junction (2 cells from the box, 1 before it): the crossing is there and turning cars cut the corner.
- **Shops.** `trafficPresent(sim, place)` / `work.open` in Lua: a workplace is open while one of its workers is in. A
  shop with one keeper opens when he arrives and shuts when he leaves.
- **Hurt citizens** stay themselves: knocked down, the citizen is in hospital (the ambulance's, see above), then
  walks home from its door and his days go on; a fatal blow removes him from the population for good.
- **Sidewalk islands.** Park paths and fenced yards are not connected to the city's sidewalks. Doors and bus stops
  open onto the city's connected sidewalks when one is within reach; a goal on another island is known without a
  search (the walker goes as near as his sidewalks get, then on unseen).
- **Cost.** Per tick `count / (2 x tick rate)` records are looked at; 5000 citizens on a 384 x 384 city add
  0.02 ms per tick. `game.traffic_clock()` is the hour of the day.

```json
"population": {"count": 5000, "dayLength": 1200, "startHour": 7, "walk": 0.4, "live": 80,
  "car": 45, "bus": 25, "drive": 2.5, "ride": 1.5, "parked": 16, "stopRange": 30, "carTypes": {"sedan": 3, "van": 1},
  "kinds": {"house": {"lives": 40}, "shop": {"jobs": 1, "shifts": [[9, 20]]}, "office": {"jobs": 25, "shifts": [[9, 18]]},
            "port": {"jobs": 200, "shifts": [[6, 14], [14, 22], [22, 6]]}},
  "objects": {"b_townhouse": "house", "b_market": "shop"}}
```

Not done yet: changing between bus lines, a driver walking from his door to a car parked further off (he
gets in at once), children as units and children of bus riders,
lunch, shopping, money, the hero as a citizen.

## rules.json

```json
"traffic": {
  "roads": {"tiles": "ahv", "laneWidth": 1, "parkingLanes": 1, "maxWidth": 6, "side": "right"},
  "cars": {"types": {"sedan": 5, "taxi": 3, "van": 1}, "max": 18, "owner": 0, "speed": [7, 11], "turnSpeed": 4.5,
           "decel": 5, "gap": 0.5, "straight": 3, "turn": 2, "spawnMin": 14, "spawnMax": 26, "despawn": 34},
  "buses": {"types": ["city_bus"], "max": 2, "speed": [6, 8], "stops": ["bus_shelter"], "autoStops": 0,
            "dwell": [3, 6], "passengers": 2},
  "emergency": {"types": {"ambulance": 1, "fire_engine": 1, "police": 2}, "max": 1, "interval": [20, 60],
                "speed": [13, 16], "yield": 7},
  "signals": {"green": 9, "yellow": 3, "allRed": 1, "walk": 6, "offset": "random", "radius": 38,
              "lights": {"green": "light_green", "yellow": "light_yellow", "red": "light_red"}, "place": true},
  "pedestrians": {"walk": "ps", "types": {"ped": 3, "ped_runner": 1}, "max": 40, "owner": 2,
                  "spawnMin": 12, "spawnMax": 22, "despawn": 30, "route": [8, 30], "pause": [1, 5], "side": 0.3,
                  "panic": {"radius": 6, "seconds": 8, "speed": 1.8}, "driver": "ped"}
}
```

Units: cells for distances, m/s for speeds (`driving.metersPerCell` converts), seconds for times. Type lists are
`["id", ...]`, `{"id": weight}` or `[{"type": "id", "weight": n}]`. Bus and emergency types must be `driving` vehicles like the cars; `signals.radius` defaults to `cars.despawn` + 4.
`"signals": false` turns the signals off;
`"enabled": false` the whole block. Loader errors name the key (`traffic.cars.types: 'ped' is not in
driving.vehicles`).

Light prop types are ordinary decoration types, e.g. the traffic light model with a glow:

```json
"light_red": {"health": {"max": 100000}, "invulnerable": true, "move": {"speed": 0, "radius": 0.067}, "sight": 0,
              "view": {"model": "models/props/07_traffic_light.glb", "scale": 0.25,
                       "light": {"color": [1, 0.12, 0.08], "radius": 1.4, "intensity": 2.2, "height": 0.85, "halo": 0.32}}}
```

## Lua

`game.traffic_light(x, z [, "x"|"z"])` → `"green"`, `"yellow"`, `"red"` or nil: the signal of the junction at or next
to the point (within 3 cells) for traffic along that axis (default: the axis of the road the point is on).

`game.traffic_kind(h)` → `"car"`, `"bus"`, `"emergency"` for a vehicle the traffic drives, nil for anything else
(parked cars, the hero's car). Works in view scripts (sirens, HUD markers).

## Gangs (crime that starts by itself)

`engine/game/TrafficGangs.cpp`, rules `traffic.gangs` (needs `traffic.population`). Tests: `aiverse_tests traffic_gang`.

```json
"gangs": {"every": [120, 300], "size": [2, 4], "targets": {"shop": 400, "bank": 8000}, "rob": 8, "jail": 240,
          "crew": "robber", "owner": 3, "caughtUnseen": 40}
```

- Every `every` seconds a citizen without work who is at home becomes a ringleader and gets `size` people like him
  together (fewer than the minimum: nothing happens). The target is a place of a kind listed in `targets` (its loot).
- **Near a hero** (the ringleader's home or the target within the cars' `spawnMax`) it is the real thing: they take
  the nearest parked car by the house (a citizen's car: its owner reports it when he comes for it; none there: one
  from round the corner), drive to the target, get out (`crew` units of player `owner`, default the citizens' own
  type and the pedestrians' player), walk to the door. Reaching it is a crime report with them as offenders: the
  police service answers. After `rob` seconds they walk back to the car and drive to the ringleader's home; the call
  follows the car, so patrols on their way chase it. A patrol that gets within 3.5 cells of the car arrests them
  (`jail` seconds in state `jail`, nothing taken home); robbers shot at the door end in the hospital; a car taken
  from them (by a hero) sends them home. If they get home, the loot is theirs (`gangLoot`).
- A robber somebody takes hold of at the scene (the unit is disabled or loaded as cargo: a game's own arrest and
  escort) is left to them: the gang does not wait for him, he is in jail whatever happens to the rest, and the
  call stays open for whoever holds him.
  With a police service that detains (`custody: true`) the patrol walks up to a robber, takes him to its car, drives
  him to the station and hands him over (test `traffic_gang_robber_is_detained_by_a_custody_patrol`).
- Robbers are of pedestrian types but the crowd leaves them alone (`TrafficStore::exempt`): they are not adopted as
  passers-by, sent for walks or removed out of sight.
- **Unseen**: a timer for the two drives and the robbery, then `caughtUnseen` percent decides.
- One gang at a time. Its members are citizens in state `gang` (they keep no schedule meanwhile).
- Lua: `game.traffic_gang()` → `{state, x, z, car, size, loot}` of the gang that is out (nil: none) and
  `{robberies, caught, loot}` so far; `game.traffic_citizen(h).state` can be `"gang"` / `"jail"`.
- Make the robbers hostile to the police crews' player (and armed) for a shootout; with the same player the patrol
  only stands at the scene and chases.

Not done: money of single citizens (the loot is a town-wide counter), a shop that closes after it was robbed,
several gangs at once, robbers as passengers the player can see in the car, a hideout other than the ringleader's home.

## C++ library (`engine/mechanics/Traffic.h`)

| function | contract |
|---|---|
| `buildTrafficNet(w, h, roadMask, cfg)` | pieces, junction boxes, lanes, arms, signalised junctions; row-major deterministic |
| `trafficLaneAcross / trafficLanePoint / trafficPieceStart / trafficPieceEnd` | lane geometry by direction (+1 / -1 along the piece) and lane index |
| `trafficLight(timing, offset, tick, axis)`, `trafficWalk(..., roadAxis, margin)`, `trafficUntilGreen` | signal phases |
| `trafficDriverInput(params, yaw, speed, pos, target, targetSpeed)` | `VehicleInput` of the bot driver (handbrake at a standstill with target 0) |
| `trafficPursuit(pos, polyline, ahead)`, `trafficCurve`, `trafficStopSpeed` | pure pursuit point, junction curves, braking envelope |
| `trafficWalkField / trafficWalkPath` | breadth-first sidewalk distances and paths |
| `trafficWalkRoute(w, h, walk, start, goal, search, out, maxNodes)` | shortest sidewalk route over the whole map (A*, reusable work arrays) |

## Spline roads

With `"roads": {"network": true}` (or no `tiles`) and a map `roadNetwork` (docs/roads.md) the network comes from the
spline roads instead of road tiles (`engine/game/TrafficRoads.cpp`):

- every drivable edge is a curved piece: its centre line between the junction cuts, lanes per direction from its road
  type (one-way roads have lanes one way only), the type's lane width and median; along runs over the curve, across
  is the offset from the centre line;
- every node two or more drivable roads meet at is a junction; its arms get the four sides (west / east / north /
  south) by their directions, rotated to fit the arms best (four arms at most; signal phases pair the opposite
  sides); signals where the road geometry has them (three or more driven arms);
- cars turn through a junction on a curve through the point where the way in and the way out meet; a U-turn and a
  dead end work as on tiles; bus stops, services, trips and gangs use the same pieces;
- the sidewalk mask is the network's sidewalks and shoulders, plus every cell the middle line of a sidewalk passes
  through (a sidewalk narrower than a cell still makes one connected path); bridge and tunnel spans are decks of the
  driving module;
- bridges and tunnels (map `decks`, docs/driving.md § Levels) join the roads that stop at their mouths: a deck whose
  two mouths each have a node of a drivable road within 6.5 cells (an open road end or a junction on the bank)
  becomes a piece from that node over the deck's centre line to the other one, with the lanes of a road at the first;
- crossing strips: at every junction of three or more arms the first cell of the piece (along 0..1 from the cut)
  is a strip when sidewalk cells touch it on both sides; people cross there on "walk" as on tiles;
- helpers for modules that work on any piece (`engine/mechanics/Traffic.h`): `trafficPieceLength`,
  `trafficLaneBetween` (lane points between two along values, so a route follows a curve), `trafficKerbPoint` /
  `trafficKerbAcross` (half a cell beyond the carriageway edge: bins, stops, waiting people),
  `trafficApproachAxis` (signal axis at a piece end).

Not yet on spline roads: lane choice by the lanes a
branch leaves from (a car may take a ramp from any lane), islands / roundabouts, five or more arms at one node.

## Not done yet

A persistent population (homes, jobs, shifts, schools, shops that open with their keeper), money, gangs and
robberies, wanted levels with arrest and jail, the hero as a casualty (hospital) — planned on top of the incidents.
A knocked-down person is a death for the engine (`unit_died` fires) and comes back as a new unit of the same type.
Lane changes and overtaking on multi-lane roads (cars keep their lane; only blocked cars swerve), bus lines with fixed
routes and people waiting at the stops, emergency call-outs that answer events (police after shots, an ambulance for
the wounded) and chases, protected left-turn phases, pedestrians entering buildings, crossings in the middle of a
block, traffic on non-tile maps (road graph from `roads` / splines). Long buses on a one-cell lane round a small
island get through but slowly; give such junctions a wider ring or keep `parkingLanes` 0 there.

## W1.30a — virtual journey deadline catch-up

Enable the existing root `simulationLod` policy in project rules (for
example `"simulationLod":{"enabled":true}`). No new rule key or store is
introduced. Traffic uses its existing persisted citizen record, ID/index,
`left`, `eta`, leg, stop and school fields. Already virtual pedestrian,
car and bus journeys without a materialized body or parked car advance
over expired legs using each saved arrival tick as the next departure.
The owner bounds this to five transitions, rejects invalid timelines or
overflow, and then uses the existing materialization path for a remaining
leg. Held citizens, active bodies, linked parked cars, and live bus
passengers stay with their existing owners. No extra RNG, physics or
spawn inside catch-up. The existing population polling budget is unchanged.

The default-disabled policy retains the one-leg-per-poll behavior and
ordinary valid trip timing. Both paths share checked deadline calculation;
an unrepresentable trip now fails instead of wrapping the 32-bit tick.
Rules edits change persistence content identity; use the existing
Simulation LOD authoring operation and restart with compatible state.
This is canonical virtual journey advancement, not general ECS component
parking, true absence of arbitrary vehicles, full citizen-schedule
catch-up, or a proven performance improvement. Native acceptance NOT RUN.
