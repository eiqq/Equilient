local locks = save.get()
local menu

local function key(slot)
  if not slot then return end
  local x, _, playerSlot = screen.position(slot)
  if not x then return end
  if playerSlot then return "player." .. playerSlot end
  if menu and menu.name == "container" then return menu.type .. "." .. slot end
end

local function locked(slot)
  local id = key(slot)
  return id ~= nil and locks[id] == true
end
share.offer("locked", locked)

client.on("key", function(id, down)
  if id ~= "locks" or not down then return end
  local name = key(screen.hovered())
  if not name then return end
  locks[name] = not locks[name] or nil
  save.set(locks)
end)

client.on("slot", function(slot, button, action)
  if locked(slot) then return false end
  if action == "swap" and locks["player." .. (button == 0 and 41 or button)] then return false end
  -- 한꺼번에 옮길 때는 다른 칸도 바뀔 수 있다.
  if action == "collect" or action == "shift" then
    local slots = screen.slots()
    local item = action == "collect" and screen.cursor() or slots[slot]
    for i, stack in ipairs(slots) do
      if locked(i) and (not stack or not item or item.id == stack.id) then return false end
    end
  end
end)

client.on("control", function(id, down)
  if not down then return end
  local selected = locks["player." .. player.selected()]
  if id == "key.pickItem" or id == "key.loadToolbarActivator" then
    for i = 1, id == "key.pickItem" and 36 or 9 do
      if locks["player." .. i] then return false end
    end
  end
  if id == "key.drop" and selected then return false end
  if id == "key.swapOffhand" and (selected or locks["player.41"]) then return false end
end)

client.on("screen", function(info, s)
  menu = info
  if not info.w then return end
  local count = info.name == "creative" and 54 or #(screen.slots() or {})
  s:draw(function(g)
    for i = 1, count do
      local x, y = screen.position(i)
      if x and locked(i) then
        g:fill(x + 10, y + 2, 6, 5, 0xffc938)
        g:outline(x + 11, y, 4, 4, 0xffc938)
      end
    end
  end)
end)
client.on("screen_closed", function() menu = nil end)
