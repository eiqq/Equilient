-- A crosshair to your taste, measured in real pixels of the window. "My drawing" is 15 x 15 dots, drawn with the key.
local N = 15
local colors = {0xffffff, 0xff4040, 0xffe040, 0x40ff60, 0x40e0ff, 0x5070ff, 0xff70d0, 0x000000}
local monsters = {}
for id in ([[blaze bogged breeze cave_spider creeper drowned elder_guardian enderman endermite evoker ghast guardian hoglin husk
  magma_cube parched phantom piglin_brute pillager ravager shulker silverfish skeleton slime spider stray vex vindicator warden
  witch wither wither_skeleton zoglin zombie zombie_villager]]):gmatch("%S+") do monsters["minecraft:" .. id] = true end

local dots = save.get().dots or {}
for i = 1, N * N do dots[i] = dots[i] or false end

local hit = -1000 -- when something was hit last
client.on("attack", function(target) if target and target.type == "entity" then hit = client.time() end end)
-- The game plays this when an arrow of yours reaches a player.
client.on("sound", function(sound) if sound.id == "minecraft:entity.arrow.hit_player" then hit = client.time() end end)

local function spread()
  if not setting("spread") then return 0 end
  local item, ticks = player.using()
  local ready = item and item.id == "minecraft:bow" and ticks / 20 or player.attack_charge() or 1
  return math.floor(8 * (1 - math.min(ready, 1)) + 0.5)
end

local function warning()
  local target = setting("target") and player.target()
  if not target then return end
  return target.id == "minecraft:player" and 0x40ff60 or monsters[target.id] and 0xff4040
end

-- Nothing may overlap in these two: what is inverted twice is back to normal.
local function cross(g, size, width, gap, color)
  local a, b = -(width // 2), width - width // 2 -- the square in the middle
  g:fill(a - gap - size, a, size, width, color)
  g:fill(b + gap, a, size, width, color)
  g:fill(a, a - gap - size, width, size, color)
  g:fill(a, b + gap, width, size, color)
  if gap == 0 then g:fill(a, a, width, width, color) end
end

local function ring(g, outer, inner, color)
  for y = -outer, outer - 1 do
    local function half(r) return math.floor(math.sqrt(math.max(0, r * r - (y + 0.5) ^ 2)) + 0.5) end
    local from, to = half(inner), half(outer)
    g:fill(-to, y, to - from, 1, color)
    g:fill(from, y, to - from, 1, color)
  end
end

hud.replace("crosshair", function(g)
  local shape, size, width, warn = setting("shape"), setting("size"), setting("width"), warning()
  local gap, color = setting("gap") + spread(), warn or colors[setting("color")]
  local w, h = window.size()
  g:scale(1 / math.floor(w / g:size() + 0.5)) -- from here on one unit is one pixel
  g:move(w // 2, h // 2)
  g:invert(setting("invert") and not warn)
  if shape == 1 then
    cross(g, size, width, gap, color)
  elseif shape == 2 then
    ring(g, size, 0, color)
  elseif shape == 3 then
    ring(g, size + gap, math.max(0, size + gap - width), color)
  else
    local left = -(N * width // 2)
    for i, on in ipairs(dots) do
      if on then g:fill(left + (i - 1) % N * width, left + (i - 1) // N * width, width, width, color) end
    end
  end
  if setting("hit") and client.time() - hit < 250 then
    local middle = width % 2 / 2 -- of the square in cross
    g:move(middle, middle) g:rotate(45) g:move(-middle, -middle)
    cross(g, 8, width, size + gap + 2, color)
  end
end)

client.on("key", function(id, pressed)
  if id ~= "draw" or not pressed then return end
  local cell, left, top = 10, 0, 0
  local function paint(x, y, button) -- left draws, right erases
    local column, row = (x - left) // cell, (y - top) // cell
    if column >= 0 and column < N and row >= 0 and row < N then dots[math.floor(row * N + column) + 1] = button == 1 end
  end
  screen.open{
    title = client.language() == "ko_kr" and "조준점 그리기" or "Draw a crosshair",
    layout = function(s, w, h)
      left, top = (w - N * cell) // 2, (h - N * cell) // 2
      s:button{x = left, y = top + N * cell + 6, w = 73, text = client.translate("controls.reset"), on = function() for i = 1, N * N do dots[i] = false end end}
      s:button{x = left + 77, y = top + N * cell + 6, w = 73, text = client.translate("gui.done"), on = function() s:close() end}
    end,
    draw = function(g)
      g:fill(left - 1, top - 1, N * cell + 1, N * cell + 1, 0x101010)
      for i, on in ipairs(dots) do
        local column, row = (i - 1) % N, (i - 1) // N
        local middle = column == N // 2 or row == N // 2
        g:fill(left + column * cell, top + row * cell, cell - 1, cell - 1, on and 0xffffff or middle and 0x585858 or 0x303030)
      end
    end,
    click = paint, drag = paint,
    close = function() save.set{dots = dots} end
  }
end)
