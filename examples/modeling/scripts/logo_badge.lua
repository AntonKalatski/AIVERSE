-- Logo badge: a round plaque with a raised star logo from an inline SVG (svg geometry, chamfered).
-- The filled circle inside the star becomes a hole (even-odd nesting). The same spec takes
-- file = "logos/brand.svg" for a project file. Rests on y = 0, the logo faces +Z.
local r = parameter("radius", 0.15)
local t = parameter("thickness", 0.025)
material{id = "metal", preset = "steel", roughness = 0.35}
material{id = "enamel", preset = "plastic", color = {0.8, 0.15, 0.12}}
-- the plaque stands on its rim: a cylinder turned 90 degrees about X
node{id = "plaque", material = "metal", translation = {0, r, 0},
     rotation = {0.7071068, 0, 0, 0.7071068},
     geometry = {kind = "cylinder", radius = r, height = t, segments = 48}}
local star = [[<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">
  <path d="M50 5 L61 38 L95 38 L67 58 L78 92 L50 71 L22 92 L33 58 L5 38 L39 38 Z"/>
  <circle cx="50" cy="52" r="9"/>
</svg>]]
local depth = 0.012
node{id = "logo", material = "enamel", translation = {0, r, t / 2 + depth / 2 - 0.001},
     geometry = {kind = "svg", svg = star, height = r * 1.3, depth = depth, anchor = "center",
                 bevel = 0.002}}
