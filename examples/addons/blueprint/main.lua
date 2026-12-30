local first, spot, copying
local plan = save.get().plan or {}  -- {x, y, z, id, id with its states}
local missing, wrong = client.blocks(), client.blocks()
local checked = 0

local function pointed()
  local target = player.target()
  if target and target.type == "block" then return target end
  chat.show("Point at a block first")
end

local function described(id, x, y, z)
  local states = {}
  for key, value in pairs(world.state(x, y, z)) do states[#states + 1] = key .. "=" .. value end
  return #states > 0 and id .. "[" .. table.concat(states, ",") .. "]" or id
end

local function copy(a, b)
  local x1, y1, z1 = math.min(a.x, b.x), math.min(a.y, b.y), math.min(a.z, b.z)
  local x2, y2, z2 = math.max(a.x, b.x), math.max(a.y, b.y), math.max(a.z, b.z)
  if math.max(x2 - x1, y2 - y1, z2 - z1) >= 64 then return chat.show("At most 64 blocks along each side") end
  plan, spot = {}, nil
  for y = y1, y2 do
    for z = z1, z2 do for x = x1, x2 do
      local id = world.block(x, y, z)
      if id and id ~= "minecraft:air" then plan[#plan + 1] = {x - x1, y - y1, z - z1, id, described(id, x, y, z)} end
    end end
    coroutine.yield()  -- the next layer in the next tick
  end
  if #plan <= 5000 then save.set({plan = plan}) end
  chat.show(#plan .. " blocks copied. Point at the ground and use /blueprint place")
end

local actions = {
  a = function()
    first = pointed()
    if first then chat.show("Now point at the opposite corner and use /blueprint b") end
  end,
  b = function()
    if not first then return chat.show("Use /blueprint a first") end
    local from, to = first, pointed()
    if to then copying = coroutine.wrap(function() copy(from, to) copying = nil end) end
  end,
  place = function()
    spot = pointed()
    missing:clear()
    wrong:clear()
  end,
  clear = function() spot = nil end,
}

client.command("blueprint", {
  help = "Copy a building and show it as a plan",
  usage = "<a | b | place | clear>",
  complete = function(words, i) return i == 1 and {"a", "b", "place", "clear"} or {} end,
  run = function(words)
    local action = actions[words[1]]
    if action then action() else chat.show("/blueprint a, b, place or clear") end
  end
})

client.on("tick", function()
  if copying then copying() end
  if not spot then return end
  for _ = 1, math.min(#plan, 3000) do  -- compare the next part of the plan with the world
    checked = checked % #plan + 1
    local x, y, z, id, block = table.unpack(plan[checked])
    local now = world.block(spot.x + x, spot.y + 1 + y, spot.z + z)
    local empty = now == "minecraft:air"
    missing:set(x, y, z, empty and block or nil)
    wrong:set(x, y, z, now and not empty and now ~= id and block or nil)
  end
end)

client.on("draw_world", function(w)
  if not spot then return end
  w:blocks(missing, spot.x, spot.y + 1, spot.z, {alpha = 0.5})
  w:blocks(wrong, spot.x, spot.y + 1, spot.z, {alpha = 0.6, color = 0xff4040})
end)

local function forget() first, spot, copying = nil, nil, nil end
client.on("dimension", forget)
client.on("leave", forget)
