-- One room shell with a spiral staircase and a picket fence by the door; generate() shows a generated document
-- before deciding what to place.
local probe = generate("room", {width = 6, depth = 5}, 3)
print("room nodes: " .. #probe.nodes)
generator{id = "room", kind = "room", seed = 3, parameters = {width = 6, depth = 5, height = 3, windows = 3, ceiling = 0}}
generator{id = "stairs", kind = "stairs", seed = 3, translation = {1.6, 0.12, -1.2},
          parameters = {style = 3, height = 2.9, width = 0.9, railing = 1}}
generator{id = "fence", kind = "fence", seed = 3, translation = {0, 0, 4.5}, parameters = {style = 0, length = 8}}
