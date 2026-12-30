local held, factor = false, 1

local function spyglass()
  local item = player.using()
  return item and item.id == "minecraft:spyglass"
end

local function set(value, instant)
  factor = math.max(1, math.min(100, value))
  camera.zoom(factor, {
    time = instant and 0 or setting("time") / 1000,
    ease = "smooth", sensitivity = setting("mouse")
  })
end

local function update(down)
  local scope = spyglass()
  local active = down and not screen.is_open() and not scope
  if active ~= held or (scope and camera.zoom() ~= 1) then
    held = active
    set(held and setting("start") or 1, scope)
  end
end

client.on("key", function(id, pressed)
  if id == "zoom" then update(pressed) end
end)

client.on("tick", function() update(key.down("zoom")) end)
client.on("wheel", function(amount)
  if not held or spyglass() then return false end
  local step = 1 + setting("speed") / 100
  set(factor * step ^ amount)
  return true
end)
client.on("stop", function() held, factor = false, 1 end)
