-- Vase from a picture: the turned profile was read from examples/modeling/reference/vase.png with
-- modeling_reference {picturePath, height = 0.4, samples = 24} (its "lathe" answer), rounded to millimetres,
-- then checked with modeling_view {view = "front", picturePath} (IoU and per-band widths). Rests on y = 0.
local h = parameter("height", 0.4)
material{id = "clay", preset = "ceramic", color = {0.69, 0.36, 0.23}}
-- {radius, height} in metres for a 0.4 m vase, from the bottom up
local measured = {
  {0, 0}, {0.048, 0}, {0.048, 0.008}, {0.048, 0.025}, {0.058, 0.042}, {0.068, 0.058}, {0.079, 0.075},
  {0.086, 0.092}, {0.091, 0.108}, {0.093, 0.125}, {0.093, 0.142}, {0.09, 0.158}, {0.085, 0.175},
  {0.077, 0.192}, {0.066, 0.208}, {0.055, 0.225}, {0.048, 0.242}, {0.048, 0.258}, {0.046, 0.275},
  {0.042, 0.292}, {0.037, 0.308}, {0.036, 0.325}, {0.038, 0.342}, {0.041, 0.358}, {0.043, 0.375},
  {0.053, 0.392}, {0.053, 0.4}, {0, 0.4}}
local s = h / 0.4
local profile = {}
for i, p in ipairs(measured) do profile[i] = {p[1] * s, p[2] * s} end
node{id = "body", material = "clay", geometry = {kind = "lathe", segments = 48, profile = profile}}
