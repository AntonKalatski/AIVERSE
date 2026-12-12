-- Desk lamp: weighted base, stem, conical fabric shade and a bulb. Rests on y = 0.
local stem = parameter("stemHeight", 0.32)
material{id = "metal", preset = "chrome"}
material{id = "shade", preset = "fabric", color = {0.93, 0.88, 0.76}, doubleSided = true}
material{id = "bulb", color = {1, 0.96, 0.85}, emissive = {1, 0.9, 0.7}}
node{id = "base", material = "metal", translation = {0, 0.015, 0},
     geometry = {kind = "cylinder", radius = 0.08, topRadius = 0.07, height = 0.03, segments = 40}}
node{id = "stem", material = "metal", translation = {0, 0.03 + stem / 2, 0},
     geometry = {kind = "cylinder", radius = 0.008, height = stem, segments = 16}}
node{id = "bulb", material = "bulb", translation = {0, 0.03 + stem + 0.025, 0},
     geometry = {kind = "sphere", radius = 0.03, segments = 20, rings = 12}}
-- Open lathe profile (radius, height): a thin shell around the bulb.
node{id = "shade", material = "shade", translation = {0, 0.03 + stem - 0.05, 0},
     geometry = {kind = "lathe", segments = 48, profile = {{0.13, 0}, {0.075, 0.16}, {0.071, 0.16}, {0.126, 0}}}}
node{id = "harp", material = "metal", translation = {0, 0.03 + stem - 0.03, 0},
     geometry = {kind = "cylinder", radius = 0.072, height = 0.01, segments = 32}}
