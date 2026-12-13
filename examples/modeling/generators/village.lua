-- A street of houses: every house is one generator node, so changing "seed" or "houses" re-plans the street.
-- Unspecified building parameters (size, floors, roof style, colours) vary with each house's seed.
local houses = parameter("houses", 5)
local seed = parameter("seed", 11)
material{id = "road", color = {0.25, 0.25, 0.27, 1}, roughness = 0.95}
node{id = "street", material = "road", translation = {0, 0.02, 0}, geometry = {kind = "box", size = {houses * 14 + 6, 0.04, 6}}}
for i = 0, houses - 1 do
  local x = (i - (houses - 1) / 2) * 14
  local side = (i % 2 == 0) and 1 or -1
  generator{id = "house" .. i, kind = "building", seed = seed * 100 + i,
            translation = {x, 0, side * 10}, rotation = {0, side > 0 and 1 or 0, 0, side > 0 and 0 or 1}}
  generator{id = "tree" .. i, kind = "tree", seed = seed * 100 + i, translation = {x + 6, 0, side * 4.5},
            parameters = {height = 6 + (i % 3)}}
end
