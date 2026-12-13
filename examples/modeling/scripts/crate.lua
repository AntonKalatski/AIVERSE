-- Wooden crate: box with rails and a diagonal brace on each side. Rests on y = 0.
local s = parameter("size", 0.6)
local plank, depth = s * 0.12, 0.012
local function qmul(a, b) -- quaternion product a * b, xyzw
  return {a[4] * b[1] + a[1] * b[4] + a[2] * b[3] - a[3] * b[2], a[4] * b[2] - a[1] * b[3] + a[2] * b[4] + a[3] * b[1],
          a[4] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[4], a[4] * b[4] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3]}
end
material{id = "pine", preset = "wood", color = {0.72, 0.56, 0.36}}
material{id = "trim", preset = "wood", color = {0.5, 0.36, 0.22}}
node{id = "body", material = "pine", translation = {0, s / 2, 0},
     geometry = {kind = "bevelBox", size = {s, s, s}, bevel = 0.004, steps = 2}}
-- Frame planks on the four vertical faces: top and bottom rails plus a diagonal brace.
local faces = {{0, 1}, {0, -1}, {1, 0}, {-1, 0}}
for i, f in ipairs(faces) do
  local off = s / 2 + depth / 2
  local rot = f[1] == 0 and {0, 0, 0, 1} or {0, 0.7071068, 0, 0.7071068}
  for j, y in ipairs({plank / 2, s - plank / 2}) do
    node{id = "rail" .. i .. "_" .. j, material = "trim", translation = {f[1] * off, y, f[2] * off}, rotation = rot,
         geometry = {kind = "box", size = {s, plank, depth}}}
  end
  local diag = math.sqrt(2) * (s - plank * 2)
  -- Brace: 45 degrees about the face normal (Z for front/back faces, then turned onto the side faces).
  local spin = {0, 0, math.sin(math.pi / 8), math.cos(math.pi / 8)}
  node{id = "brace" .. i, material = "trim", translation = {f[1] * off, s / 2, f[2] * off},
       rotation = f[1] == 0 and spin or qmul(rot, spin),
       geometry = {kind = "box", size = {diag * 0.97, plank * 0.8, depth}}}
end
