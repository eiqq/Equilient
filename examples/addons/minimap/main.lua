local n, blank = 128, 0x222936
local map, dirty, shown = client.picture(n, n), {}, true
local oldX, oldZ

local function reset()
  map:fill(0, 0, n, n, blank)
  oldX, oldZ, dirty = nil, nil, {}
end
client.on("join", reset)
client.on("dimension", reset)
client.on("key", function(id, down)
  if id == "toggle" and down then shown = not shown end
end)

-- 좌표를 그림 크기로 나눈 나머지에 적으면 걸을 때 그림을 옮겨 그릴 필요가 없다.
local function sample(x, z)
  local y = world.top(x, z)
  map:set(x % n, z % n, y and world.color(x, y, z) or blank)
end

local function queue(x, z)
  dirty[x .. "," .. z] = {x = x, z = z}
end

client.on("chunks", function(loaded, unloaded, changed)
  if not oldX then return end
  for _, list in ipairs({loaded, unloaded, changed}) do
    for _, c in ipairs(list) do
      if c.x * 16 < oldX + n and c.z * 16 < oldZ + n and
         c.x * 16 + 16 > oldX and c.z * 16 + 16 > oldZ then queue(c.x, c.z) end
    end
  end
end)

client.on("tick", function()
  local px, _, pz = player.pos()
  if not shown or not px or not world.dimension() then return end
  local x, z = math.floor(px) - n // 2, math.floor(pz) - n // 2
  if oldX and (math.abs(x - oldX) > 4 or math.abs(z - oldZ) > 4) then reset() end
  if not oldX then
    for cx = x // 16, (x + n - 1) // 16 do
      for cz = z // 16, (z + n - 1) // 16 do queue(cx, cz) end
    end
  end
  if oldX then
    for i = 1, math.abs(x - oldX) do
      for j = 0, n - 1 do sample(x + (x > oldX and n - i or i - 1), z + j) end
    end
    for i = 1, math.abs(z - oldZ) do
      for j = 0, n - 1 do sample(x + j, z + (z > oldZ and n - i or i - 1)) end
    end
  end
  oldX, oldZ = x, z
  -- 바뀐 청크는 한 틱에 네 개씩 그린다.
  for i = 1, 4 do
    local key, c = next(dirty)
    if not key then break end
    dirty[key] = nil
    for wx = math.max(x, c.x * 16), math.min(x + n - 1, c.x * 16 + 15) do
      for wz = math.max(z, c.z * 16), math.min(z + n - 1, c.z * 16 + 15) do sample(wx, wz) end
    end
  end
end)

client.on("draw_hud", function(g)
  local x, _, z = player.pos()
  if not shown or not x or not oldX then return end
  local w, h = g:size()
  local size = math.min(setting("size"), w - 12, h - 12)
  if size < 8 then return end
  local left, top = w - size - 6, 6
  local cx, cy = left + size / 2, top + size / 2
  local span = size * setting("zoom")
  local scale = span / n
  g:outline(left - 1, top - 1, size + 2, size + 2, 0x10131a)
  g:clip(left, top, size, size)
  local dx, dz = (x * scale - size / 2) % span, (z * scale - size / 2) % span
  for i = 0, 1 do for j = 0, 1 do
    g:image(map, left - dx + i * span, top - dz + j * span, span, span)
  end end
  local dots = 0
  for _, e in ipairs(world.entities()) do
    local u, v = (e.x - x) * scale, (e.z - z) * scale
    if math.abs(u) < size / 2 and math.abs(v) < size / 2 then
      g:fill(cx + u - 1, cy + v - 1, 2, 2, e.id == "minecraft:player" and 0xff6868 or 0xffdd65)
      dots = dots + 1
      if dots == 512 then break end
    end
  end
  g:fill(cx - 2, cy - 2, 5, 5, 0x10131a)
  g:fill(cx - 1, cy - 1, 3, 3, 0xffffff)
  g:unclip()
end)
