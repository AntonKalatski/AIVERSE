-- Wall hook: a round rod swept along a Bezier curve, standing on a base plate (stage M9). Rests on y = 0.
local s = parameter("size", 0.12)
material{id = "iron", preset = "steel", color = {0.18, 0.18, 0.2}}
node{id = "plate", material = "iron", translation = {0, 0.004, 0},
     geometry = {kind = "bevelBox", size = {s * 0.4, 0.008, s * 0.4}, bevel = 0.002}}
node{id = "rod", material = "iron", geometry = {kind = "sweep",
  profile = {type = "circle", radius = s * 0.035, samples = 20},
  path = {type = "bezier", samples = 24, points = {
    {0, 0.004, 0}, {0, s * 0.6, 0}, {0, s, 0}, {s * 0.25, s, 0},
    {s * 0.45, s, 0}, {s * 0.5, s * 0.75, 0}, {s * 0.4, s * 0.65, 0}}}}}
