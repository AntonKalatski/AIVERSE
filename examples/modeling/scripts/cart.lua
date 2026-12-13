-- Hand cart from built-in parts: a panel bed, two wheels on an axle, a pipe handle. Rests on y = 0.
local wheelR = parameter("wheelRadius", 0.18)
material{id = "metal", preset = "steel"}
material{id = "rubber", preset = "rubber"}
material{id = "bed", preset = "wood"}
local bedY = wheelR * 1.6
instance("bed", "panel", {width = 0.9, height = 0.6, thickness = 0.03},
         {material = "bed", translation = {0, bedY, 0}, rotation = {0.7071068, 0, 0, 0.7071068}})
node{id = "axle", material = "metal", translation = {0, wheelR, 0}, rotation = {0, 0, 0.7071068, 0.7071068},
     geometry = {kind = "cylinder", radius = 0.015, height = 0.9 + 0.12, segments = 12}}
for i, x in ipairs({-1, 1}) do
  instance("wheel" .. i, "wheel", {radius = wheelR, width = 0.07, hubRadius = 0.05},
           {translation = {x * (0.45 + 0.04), wheelR, 0}, instance = {materials = {tyre = "rubber"}, material = "metal"}})
  node{id = "strut" .. i, material = "metal", translation = {x * 0.4, (wheelR + bedY) / 2, 0},
       geometry = {kind = "box", size = {0.03, bedY - wheelR, 0.03}}}
end
instance("handle", "pipe", {length = 0.6, radius = 0.015, innerRadius = 0.011},
         {material = "metal", translation = {0, bedY + 0.25, -0.33}, rotation = {0.25881905, 0, 0, 0.96592583}})
