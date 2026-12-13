-- Bookshelf with shelves and rows of books of varying size (deterministic sequence, same model every run).
local w = parameter("width", 0.9)
local h = parameter("height", 1.8)
local shelves = parameter("shelves", 5)
local d, t = 0.3, 0.02
material{id = "board", preset = "wood", color = {0.4, 0.27, 0.17}}
local colors = {{0.55, 0.12, 0.1}, {0.12, 0.25, 0.45}, {0.15, 0.4, 0.2}, {0.8, 0.65, 0.3}, {0.3, 0.3, 0.32}}
for i, c in ipairs(colors) do material{id = "cover" .. i, preset = "paint", color = c} end
node{id = "left", material = "board", translation = {-w / 2 + t / 2, h / 2, 0}, geometry = {kind = "box", size = {t, h, d}}}
node{id = "right", material = "board", translation = {w / 2 - t / 2, h / 2, 0}, geometry = {kind = "box", size = {t, h, d}}}
node{id = "back", material = "board", translation = {0, h / 2, -d / 2 + 0.004}, geometry = {kind = "box", size = {w - 2 * t, h, 0.008}}}
local seed = 12345
local function rand() seed = (seed * 1103515245 + 12345) % 2147483648; return seed / 2147483648 end
local gap = (h - t) / shelves
for s = 0, shelves do
  local y = t / 2 + s * gap
  node{id = "shelf" .. s, material = "board", translation = {0, y, 0}, geometry = {kind = "box", size = {w - 2 * t, t, d}}}
  if s < shelves then
    local x = -w / 2 + t
    local k = 0
    while true do
      local bw = 0.02 + rand() * 0.025
      local bh = gap * (0.6 + rand() * 0.3)
      if x + bw > w / 2 - t - 0.01 then break end
      k = k + 1
      node{id = "book" .. s .. "_" .. k, material = "cover" .. (1 + (k + s) % #colors),
           translation = {x + bw / 2, y + t / 2 + bh / 2, 0.01},
           geometry = {kind = "box", size = {bw, bh, d * (0.7 + rand() * 0.2)}}}
      x = x + bw + 0.001
    end
  end
end
