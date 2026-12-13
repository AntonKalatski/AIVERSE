-- Airship showcase (4.1.0 modeling library). Envelope: Catmull-Rom lathe with fabric sag (displace), gore seams swept
-- along the hull curve, brass ribs; tail fins with swept trims and rudders; SDF gondola (smooth union keel, repeated
-- window cut-outs, decimated) with plank strakes, window frames and panes, door, rope ladder, lanterns, chimney,
-- deck rail and posts; rigging cables; observation dome; two engines (nacelle lathe, cooling rings, exhausts, Bezier
-- struts, lofted twisted blades); tail propeller; anchor on a cable.
local L = parameter("length", 12)
local R = parameter("radius", 2.1)
local H = 6.0
material{id = "envelope", preset = "fabric", color = {0.80, 0.76, 0.66}}
material{id = "seam", preset = "fabric", color = {0.55, 0.50, 0.42}}
material{id = "brass", preset = "gold", color = {0.80, 0.62, 0.34}, roughness = 0.35}
material{id = "wood", preset = "wood", color = {0.42, 0.27, 0.15}}
material{id = "plank", preset = "wood", color = {0.30, 0.19, 0.11}}
material{id = "iron", preset = "steel", color = {0.22, 0.22, 0.24}, roughness = 0.55}
material{id = "paint", preset = "paint", color = {0.50, 0.08, 0.07}, roughness = 0.5}
material{id = "glass", preset = "glass"}
material{id = "rope", preset = "fabric", color = {0.45, 0.36, 0.24}}
material{id = "flame", color = {1.0, 0.75, 0.35}, emissive = {1.0, 0.6, 0.2}}

local s2 = math.sqrt(0.5)
local toX = {0, 0, -s2, s2}                      -- local +Y -> world +X
local xyPlane = {s2, 0, 0, s2}                   -- XZ-plane curves -> XY plane
local function yaw(a) return {0, math.sin(a / 2), 0, math.cos(a / 2)} end
local function roll(a) return {math.sin(a / 2), 0, 0, math.cos(a / 2)} end
local function qmul(a, b)
  return {a[4]*b[1] + a[1]*b[4] + a[2]*b[3] - a[3]*b[2], a[4]*b[2] - a[1]*b[3] + a[2]*b[4] + a[3]*b[1],
          a[4]*b[3] + a[1]*b[2] - a[2]*b[1] + a[3]*b[4], a[4]*b[4] - a[1]*b[1] - a[2]*b[2] - a[3]*b[3]}
end

-- Envelope ------------------------------------------------------------------------------------------------------
local hull = {{0, -L/2}, {R*0.25, -L/2 + 0.25}, {R*0.62, -L*0.38}, {R*0.92, -L*0.2}, {R, 0}, {R*0.97, L*0.2},
              {R*0.8, L*0.36}, {R*0.45, L*0.46}, {0, L/2}}
node{id = "hull", material = "envelope", translation = {0, H, 0}, rotation = toX,
     geometry = {kind = "lathe", segments = 96, profile = {type = "catmullRom", samples = 14, points = hull},
                 modifiers = {{kind = "displace", amplitude = 0.004, frequency = 4, seed = 7, octaves = 2}}}}
-- Gore seams lie exactly on the envelope: sample the same profile the lathe uses (curve() = sweep/loft/lathe sampling).
local profile = curve({type = "catmullRom", samples = 14, points = hull, axisEnds = true}, 2)
local gores = 24
for g = 0, gores - 1 do
  local a = g / gores * 2 * math.pi
  local pts = {}
  for i = 4, #profile - 3, 2 do
    local r = profile[i][1] + 0.01
    pts[#pts + 1] = {r * math.cos(a), profile[i][2], -r * math.sin(a)}
  end
  node{id = "gore" .. g, parent = "hull", material = "seam",
       geometry = {kind = "sweep", profile = {type = "circle", radius = 0.014, samples = 6}, path = pts}}
end
for i = 3, 7 do
  node{id = "rib" .. i, parent = "hull", material = "brass", translation = {0, hull[i][2], 0},
       geometry = {kind = "sweep", profile = {type = "rect", size = {0.05, 0.09}, radius = 0.015},
                   path = {type = "circle", radius = hull[i][1] + 0.022, samples = 96}}}
end
-- Fins with brass trims and hinged rudders.
local fin = {{R*0.3, -L/2 - 0.45}, {R*1.25, -L/2 - 0.25}, {R*1.08, -L*0.34}, {R*0.62, -L*0.3}}
for k = 0, 3 do
  local q = yaw(k * math.pi / 2 + math.pi / 4)
  node{id = "fin" .. k, parent = "hull", material = "paint", rotation = q,
       geometry = {kind = "extrude", height = 0.08, profile = {round = 0.22, samples = 6, points = fin}}}
  local trim = {}
  for _, p in ipairs(fin) do trim[#trim + 1] = {p[1], p[2], 0} end
  node{id = "finTrim" .. k, parent = "hull", material = "brass", rotation = q,
       geometry = {kind = "sweep", profile = {type = "circle", radius = 0.03, samples = 8},
                   path = {closed = true, round = 0.22, samples = 6, points = trim}}}
  node{id = "rudder" .. k, parent = "hull", material = "paint", rotation = q,
       geometry = {kind = "extrude", height = 0.05, profile = {round = 0.12, samples = 4, points = {
         {R*0.75, -L/2 - 0.5}, {R*1.25, -L/2 - 0.33}, {R*1.25, -L/2 - 0.05}, {R*0.75, -L/2 - 0.05}}}}}
end
-- Tail propeller.
node{id = "tailHub", parent = "hull", material = "iron", translation = {0, -L/2 - 0.35, 0},
     geometry = {kind = "lathe", segments = 40, profile = {type = "catmullRom", samples = 8,
                 points = {{0, -0.45}, {0.16, -0.3}, {0.22, 0.05}, {0.18, 0.35}, {0, 0.4}}}}}
local function blades(prefix, parent, at, length, chord, count)
  for b = 0, count - 1 do
    node{id = prefix .. b, parent = parent, material = "wood", translation = at, rotation = yaw(b / count * 2 * math.pi),
         geometry = {kind = "loft", steps = 6, samples = 40, sections = {
           {profile = {type = "rect", size = {chord * 0.55, 0.06}, radius = 0.025}, at = {0.08, 0, 0}, rotate = {0, 90, 38}},
           {profile = {type = "rect", size = {chord, 0.05}, radius = 0.024}, at = {length * 0.4, 0, 0}, rotate = {0, 90, 24}},
           {profile = {type = "rect", size = {chord * 0.8, 0.035}, radius = 0.017}, at = {length * 0.8, 0, 0}, rotate = {0, 90, 14}},
           {profile = {type = "rect", size = {chord * 0.35, 0.02}, radius = 0.009}, at = {length, 0, 0}, rotate = {0, 90, 10}}}}}
    node{id = prefix .. b .. "tip", parent = parent, material = "brass", translation = at, rotation = yaw(b / count * 2 * math.pi),
         geometry = {kind = "sweep", profile = {type = "circle", radius = 0.012, samples = 6},
                     path = {{length * 0.86, 0, 0}, {length * 0.995, 0, 0}}}}
  end
end
blades("tailBlade", "tailHub", {0, -0.1, 0}, 1.3, 0.34, 4)
-- Observation dome on the spine.
node{id = "dome", material = "glass", translation = {2.0, H + R*0.985 - 0.05, 0},
     geometry = {kind = "lathe", segments = 48, profile = {type = "catmullRom", samples = 8,
                 points = {{0.45, 0}, {0.42, 0.18}, {0.28, 0.33}, {0, 0.38}}}}}
node{id = "domeRing", material = "brass", translation = {2.0, H + R*0.985 - 0.04, 0},
     geometry = {kind = "sweep", profile = {type = "circle", radius = 0.035, samples = 8}, path = {type = "circle", radius = 0.46, samples = 48}}}
for k = 0, 5 do
  local a = k / 6 * math.pi
  node{id = "domeBar" .. k, parent = "dome", material = "brass",
       geometry = {kind = "sweep", profile = {type = "circle", radius = 0.012, samples = 6},
                   path = {type = "catmullRom", samples = 10, points = {
                     {0.455*math.cos(a), 0.0, 0.455*math.sin(a)}, {0.425*math.cos(a), 0.18, 0.425*math.sin(a)},
                     {0.285*math.cos(a), 0.335, 0.285*math.sin(a)}, {0, 0.385, 0},
                     {-0.285*math.cos(a), 0.335, -0.285*math.sin(a)}, {-0.425*math.cos(a), 0.18, -0.425*math.sin(a)},
                     {-0.455*math.cos(a), 0.0, -0.455*math.sin(a)}}}}}
end

-- Gondola ---------------------------------------------------------------------------------------------------------
local GY = H - R - 1.25
node{id = "gondola", material = "wood", translation = {0, GY, 0}, geometry = {kind = "volumeCsg", resolution = 96,
  min = {-2.9, -0.95, -1.0}, max = {2.9, 0.75, 1.0}, fields = {
    {id = "cabin", op = "roundedBox", size = {4.8, 1.1, 1.5}, radius = 0.35},
    {id = "keel", op = "capsule", center = {0, -0.45, 0}, radius = 0.45, size = {0.1, 3.6, 0.1}, rotation = {0, 0, 1.5707963}},
    {id = "body", op = "smoothUnion", a = "cabin", b = "keel", k = 0.35},
    {id = "windows", op = "roundedBox", center = {0, 0.12, 0}, size = {0.34, 0.38, 2.4}, radius = 0.06,
     ["repeat"] = {spacing = {0.6, 0, 0}, count = {7, 1, 1}}},
    {id = "hull", op = "smoothSubtract", a = "body", b = "windows", k = 0.03}}, root = "hull",
  modifiers = {{kind = "decimate", ratio = 0.3}}}}
for _, y in ipairs({-0.16, 0.37, 0.5}) do
  node{id = "strake" .. y, parent = "gondola", material = "plank", translation = {0, y, 0},
       geometry = {kind = "sweep", profile = {type = "rect", size = {0.035, 0.05}, radius = 0.01},
                   path = {type = "rect", size = {4.8 + 0.02, 1.5 + 0.02}, radius = 0.35, samples = 8}}}
end
for i = 0, 6 do
  for side = -1, 1, 2 do
    local x = -1.8 + i * 0.6
    local tag = i .. (side > 0 and "a" or "b")
    node{id = "frame" .. tag, parent = "gondola", material = "brass", translation = {x, 0.12, side * 0.755}, rotation = xyPlane,
         geometry = {kind = "sweep", profile = {type = "circle", radius = 0.022, samples = 8},
                     path = {type = "rect", size = {0.36, 0.40}, radius = 0.07, samples = 4}}}
    node{id = "pane" .. tag, parent = "gondola", material = "glass", translation = {x, 0.12, side * 0.69},
         geometry = {kind = "bevelBox", size = {0.36, 0.40, 0.02}, bevel = 0.008}}
  end
end
node{id = "door", parent = "gondola", material = "plank", translation = {-2.405, 0.0, 0},
     geometry = {kind = "bevelBox", size = {0.05, 0.78, 0.52}, bevel = 0.015}}
node{id = "doorFrame", parent = "gondola", material = "brass", translation = {-2.43, 0.0, 0}, rotation = qmul(yaw(math.pi / 2), xyPlane),
     geometry = {kind = "sweep", profile = {type = "circle", radius = 0.02, samples = 6}, path = {type = "rect", size = {0.56, 0.82}, radius = 0.05, samples = 4}}}
node{id = "doorKnob", parent = "gondola", material = "brass", translation = {-2.45, 0.0, 0.17},
     geometry = {kind = "sphere", radius = 0.03, segments = 12, rings = 8}}
node{id = "deck", parent = "gondola", material = "plank", translation = {0, 0.58, 0},
     geometry = {kind = "bevelBox", size = {4.4, 0.06, 1.3}, bevel = 0.02}}
for b = 0, 9 do
  node{id = "board" .. b, parent = "gondola", material = "wood", translation = {0, 0.615, -0.585 + b * 0.13},
       geometry = {kind = "bevelBox", size = {4.3, 0.012, 0.115}, bevel = 0.004}}
end
node{id = "rail", parent = "gondola", material = "brass", translation = {0, 0.97, 0},
     geometry = {kind = "sweep", profile = {type = "circle", radius = 0.028, samples = 10},
                 path = {type = "rect", size = {4.3, 1.2}, radius = 0.25, samples = 6}}}
node{id = "midRail", parent = "gondola", material = "brass", translation = {0, 0.79, 0},
     geometry = {kind = "sweep", profile = {type = "circle", radius = 0.015, samples = 8},
                 path = {type = "rect", size = {4.3, 1.2}, radius = 0.25, samples = 6}}}
for i = 0, 8 do
  for side = -1, 1, 2 do
    node{id = "post" .. i .. (side > 0 and "a" or "b"), parent = "gondola", material = "brass",
         translation = {-2.0 + i * 0.5, 0.78, side * 0.6},
         geometry = {kind = "lathe", segments = 10, profile = {{0, -0.17}, {0.03, -0.17}, {0.018, -0.12}, {0.018, 0.17}, {0.026, 0.19}, {0, 0.2}}}}
  end
end
node{id = "chimney", parent = "gondola", material = "iron", translation = {-1.55, 0.62, -0.35},
     geometry = {kind = "lathe", segments = 20, profile = {{0, 0}, {0.1, 0}, {0.08, 0.05}, {0.08, 0.55}, {0.13, 0.6}, {0.12, 0.68}, {0.07, 0.68}, {0, 0.6}}}}
-- Lanterns at the four corners.
for _, c in ipairs({{2.38, 0.42}, {2.38, -0.42}, {-2.38, 0.42}, {-2.38, -0.42}}) do
  local id = "lantern" .. (c[1] > 0 and "F" or "A") .. (c[2] > 0 and "R" or "L")
  local t = {c[1] + (c[1] > 0 and 0.05 or -0.05), 0.35, c[2]}
  node{id = id, parent = "gondola", material = "glass", translation = t,
       geometry = {kind = "lathe", segments = 16, profile = {type = "catmullRom", samples = 5,
                   points = {{0, -0.1}, {0.06, -0.09}, {0.075, 0.0}, {0.06, 0.09}, {0, 0.1}}}}}
  node{id = id .. "Cap", parent = "gondola", material = "brass", translation = {t[1], t[2] + 0.1, t[3]},
       geometry = {kind = "cone", radius = 0.07, height = 0.07, segments = 16}}
  node{id = id .. "Base", parent = "gondola", material = "brass", translation = {t[1], t[2] - 0.11, t[3]},
       geometry = {kind = "cylinder", radius = 0.06, height = 0.03, segments = 16}}
  node{id = id .. "Flame", parent = "gondola", material = "flame", translation = t,
       geometry = {kind = "sphere", radius = 0.025, segments = 10, rings = 6}}
end
-- Rope ladder from the starboard door rail.
for _, x in ipairs({1.82, 2.12}) do
  node{id = "ladderRope" .. x, material = "rope",
       geometry = {kind = "cable", radius = 0.012, sag = 0.01, segments = 20, sides = 6,
                   anchors = {{x, GY + 0.6, 0.78}, {x + 0.05, GY - 1.9, 0.95}}}}
end
for k = 0, 8 do
  local f = (k + 0.5) / 9.2
  local y = GY + 0.45 - f * 2.35
  local z = 0.78 + f * 0.17
  node{id = "rung" .. k, material = "wood", translation = {1.97 + f * 0.05, y, z}, rotation = toX,
       geometry = {kind = "cylinder", radius = 0.018, height = 0.32, segments = 8}}
end

-- Rigging cables.
local function hullRadiusAt(x)
  for i = 1, #hull - 1 do
    local a, b = hull[i], hull[i + 1]
    if x >= a[2] and x <= b[2] then return a[1] + (b[1] - a[1]) * (x - a[2]) / (b[2] - a[2]) end
  end
  return 0
end
for i = 0, 4 do
  for side = -1, 1, 2 do
    local x = -2.0 + i
    local r = hullRadiusAt(x) * 0.97
    node{id = "cable" .. i .. (side > 0 and "a" or "b"), material = "iron",
         geometry = {kind = "cable", radius = 0.012, sag = 0.06, segments = 20, sides = 6,
                     anchors = {{x, GY + 0.97, side * 0.6}, {x * 1.05, H - r * 0.82, side * r * 0.57}}}}
    node{id = "eye" .. i .. (side > 0 and "a" or "b"), material = "brass", translation = {x * 1.05, H - r * 0.83, side * r * 0.575},
         geometry = {kind = "sphere", radius = 0.04, segments = 10, rings = 6}}
  end
end

-- Engines.
for side = -1, 1, 2 do
  local id = side > 0 and "R" or "L"
  local nz = side * 2.35
  local nx, ny = -0.6, GY + 0.1
  local nac = "nacelle" .. id
  node{id = nac, material = "paint", translation = {nx, ny, nz}, rotation = toX,
       geometry = {kind = "lathe", segments = 48, profile = {type = "catmullRom", samples = 10,
                   points = {{0, -0.95}, {0.26, -0.75}, {0.34, -0.1}, {0.3, 0.6}, {0.12, 0.95}, {0, 1.0}}}}}
  node{id = "intake" .. id, parent = nac, material = "brass", translation = {0, 0.55, 0},
       geometry = {kind = "sweep", profile = {type = "circle", radius = 0.035, samples = 10}, path = {type = "circle", radius = 0.31, samples = 48}}}
  for k = 0, 5 do
    local y = -0.55 + k * 0.12
    node{id = "cool" .. id .. k, parent = nac, material = "iron", translation = {0, y, 0},
         geometry = {kind = "sweep", profile = {type = "rect", size = {0.05, 0.025}, radius = 0.008},
                     path = {type = "circle", radius = 0.335 + 0.01, samples = 48}}}
  end
  for e = -1, 1, 2 do
    node{id = "exhaust" .. id .. e, parent = nac, material = "iron",
         geometry = {kind = "sweep", profile = {type = "circle", radius = 0.035, samples = 10},
                     path = {type = "catmullRom", samples = 8, points = {
                       {0.28 * e, 0.2, 0.12}, {0.39 * e, 0.0, 0.18}, {0.4 * e, -0.5, 0.2}, {0.37 * e, -0.85, 0.22}}}}}
  end
  node{id = "strut" .. id, material = "iron",
       geometry = {kind = "sweep", profile = {type = "rect", size = {0.22, 0.07}, radius = 0.03}, up = {1, 0, 0}, scale = {1, 0.7},
                   path = {type = "bezier", samples = 24, points = {
                     {nx, GY - 0.1, side * 0.7}, {nx, GY - 0.35, side * 1.4}, {nx, ny - 0.2, nz - side * 0.6}, {nx, ny, nz - side * 0.25}}}}}
  node{id = "brace" .. id, material = "iron",
       geometry = {kind = "sweep", profile = {type = "circle", radius = 0.022, samples = 8},
                   path = {{nx + 0.4, GY + 0.45, side * 0.74}, {nx + 0.3, ny + 0.2, nz - side * 0.2}}}}
  node{id = "hub" .. id, parent = nac, material = "iron", translation = {0, -1.1, 0},
       geometry = {kind = "lathe", segments = 24, profile = {type = "catmullRom", samples = 6, points = {{0, -0.18}, {0.1, -0.1}, {0.15, 0.08}, {0, 0.15}}}}}
  blades("blade" .. id, "hub" .. id, {0, 0, 0}, 0.9, 0.26, 4)
end

-- Anchor on a cable below the keel.
local ax, ay = 0.8, GY - 2.4
node{id = "anchorLine", material = "iron",
     geometry = {kind = "cable", radius = 0.015, sag = 0.0, segments = 12, sides = 6, anchors = {{ax, GY - 0.85, 0}, {ax, ay + 0.07, 0}}}}
node{id = "anchorRing", material = "iron", translation = {ax, ay, 0}, rotation = xyPlane,
     geometry = {kind = "sweep", profile = {type = "circle", radius = 0.018, samples = 8}, path = {type = "circle", radius = 0.06, samples = 24}}}
node{id = "anchorShank", material = "iron", translation = {ax, ay - 0.36, 0},
     geometry = {kind = "cylinder", radius = 0.03, height = 0.62, segments = 12}}
node{id = "anchorStock", material = "iron", translation = {ax, ay - 0.12, 0}, rotation = roll(math.pi / 2),
     geometry = {kind = "cylinder", radius = 0.018, height = 0.4, segments = 10}}
node{id = "anchorArms", material = "iron", translation = {ax, ay - 0.42, 0}, rotation = xyPlane,
     geometry = {kind = "sweep", profile = {type = "circle", radius = 0.028, samples = 8},
                 path = {type = "circle", radius = 0.25, angle = 180, samples = 24}}}
for _, s in ipairs({1, -1}) do
  node{id = "fluke" .. s, material = "iron", translation = {ax + 0.25 * s, ay - 0.42, 0},
       geometry = {kind = "extrude", height = 0.03, profile = {{-0.06, -0.02}, {0.06, -0.02}, {0.0, 0.12}}}}
end
