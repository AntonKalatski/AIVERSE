-- Barrel: bulging lathe body with three iron hoops. Rests on y = 0.
local h = parameter("height", 0.9)
local r = parameter("radius", 0.3)
material{id = "staves", preset = "wood", color = {0.55, 0.36, 0.2}}
material{id = "iron", preset = "steel", roughness = 0.6}
local profile = {{0, 0}}
local steps = 12
for k = 0, steps do
  local t = k / steps
  local bulge = r * (0.86 + 0.14 * math.sin(math.pi * t))
  profile[#profile + 1] = {bulge, t * h}
end
profile[#profile + 1] = {0, h}
node{id = "body", material = "staves", geometry = {kind = "lathe", segments = 40, profile = profile}}
for i, t in ipairs({0.1, 0.5, 0.9}) do
  local rr = r * (0.86 + 0.14 * math.sin(math.pi * t)) + 0.006
  node{id = "hoop" .. i, material = "iron", translation = {0, t * h, 0},
       geometry = {kind = "cylinder", radius = rr, height = 0.035, segments = 40}}
end
