-- A ring of light and a hum at the place of the last death, until the player is back there
local colors = {0x55ddff, 0xffcc44, 0xff5555}

-- Three rings above one another, as one flat list of x, y, z
local rings = {}
for height = 0, 2 do
  for i = 1, 16 do
    local angle = i / 16 * 2 * math.pi
    rings[#rings + 1] = math.cos(angle) * 0.7
    rings[#rings + 1] = height * 0.8 + 0.2
    rings[#rings + 1] = math.sin(angle) * 0.7
  end
end

local mark, hum -- where it is, and its sound
local dead = false
local ticks = 0

local function remove()
  if hum then hum:stop{fade = 1} end
  mark, hum = nil, nil
end

client.on("key", function(id, pressed)
  if id == "remove" and pressed then remove() end
end)
client.on("leave", remove)

client.on("tick", function()
  local x, y, z = player.pos()
  local health = player.health()
  if not x or not health then return end
  if health <= 0 then
    if not dead then
      remove()
      mark = {x = x, y = y, z = z, dimension = world.dimension()}
    end
    dead = true
    return
  end
  dead = false
  if not mark then return end
  if mark.dimension ~= world.dimension() then
    mark.left = true
    return
  end

  local far = math.sqrt((x - mark.x) ^ 2 + (y - mark.y) ^ 2 + (z - mark.z) ^ 2)
  mark.left = mark.left or far > 5
  if mark.left and far < 2 then return remove() end

  local volume = setting("volume") / 100
  if not (hum and hum:playing()) then
    hum = sound.play("minecraft:block.beacon.ambient",
      {x = mark.x, y = mark.y + 1, z = mark.z, distance = 48, loop = true, volume = volume, category = "ambient"})
  elseif hum:volume() ~= volume then
    hum:volume(volume)
  end

  ticks = ticks + 1
  if ticks % 5 == 0 and far < 128 then
    particles.spawn("end_rod", {x = mark.x, y = mark.y, z = mark.z, points = rings, color = colors[setting("color")], life = 8, force = true})
  end
end)
