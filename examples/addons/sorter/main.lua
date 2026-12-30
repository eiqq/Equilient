local menu, job, request
local order = "name"
local function same(a, b)
  if not a or not b then return not a and not b end
  return a.id == b.id and a.count == b.count and a.name == b.name and a.damage == b.damage
end

local function before(a, b)
  if not a then return false end
  if not b then return true end
  if order == "count" and a.count ~= b.count then return a.count > b.count end
  if order == "type" and a.id ~= b.id then return a.id < b.id end
  if a.name ~= b.name then return a.name < b.name end
  if a.id ~= b.id then return a.id < b.id end
  return a.count > b.count
end

local function locked(i) return share.call("locks", "locked", i) end
local function start()
  local slots = screen.slots()
  if not slots or screen.cursor() then return end
  local storage, bag = {}, {}
  local kind = menu and menu.type or ""
  local chest = kind:match("^minecraft:generic_") or kind == "minecraft:hopper"
    or kind == "minecraft:shulker_box"
  for i, stack in ipairs(slots) do
    local x, _, own = screen.position(i)
    if x and not locked(i) and (not stack or not stack.id:match("bundle$")) then
      if own and own >= 10 and own <= 36 then table.insert(bag, i)
      elseif chest and not own then table.insert(storage, i) end
    end
  end
  job = {slots = slots, cells = chest and storage or bag, at = 1}
end

local function sort(by)
  if by and by ~= "name" and by ~= "count" and by ~= "type" then
    return chat.show("/sort name|count|type")
  end
  order = by or order
  if screen.slots() then start() else request = 10 end
end
client.command("sort", {
  help = "Sort items in storage or your backpack", usage = "<name|count|type>",
  complete = function(_, i) return i == 1 and {"name", "count", "type"} or {} end,
  run = function(words) sort(words[1]) end
})
client.on("key", function(id, down) if id == "sorter" and down then sort() end end)

client.on("screen", function(info, s)
  menu = info
  if info.name ~= "container" and info.name ~= "inventory" then return end
  s:button{x = info.x + info.w + 2, y = info.y, w = 34, h = 16, text = "Sort",
           on = function() sort() end}
end)
client.on("screen_closed", function(info)
  if info.name ~= "chat" then job, request = nil, nil end
  menu = nil
end)
client.on("stop", function() job, request, menu = nil, nil, nil end)

-- 커서가 빈 채로 한 쌍의 교환을 끝낸다.
local function exchange(a, b)
  local slots = job.slots
  if not slots[a] then a, b = b, a end
  if not slots[a] or locked(a) or locked(b) or screen.cursor() then return false end
  local function putBack()
    local items = screen.slots()
    if items and screen.cursor() and not items[a] then screen.click(a) end
    return false
  end
  if not screen.click(a) or not same(slots[a], screen.cursor()) then return putBack() end
  if not screen.click(b) then return putBack() end
  if screen.cursor() and not screen.click(a) then return putBack() end
  slots[a], slots[b] = slots[b], slots[a]
  local now = screen.slots()
  return not screen.cursor() and same(now[a], slots[a]) and same(now[b], slots[b])
end

-- 빈칸도 다른 종류도 없으면 한 번에 열 개씩 옮겨 수량을 맞춘다.
local function split(a, b, left)
  local slots = job.slots
  if locked(a) or locked(b) or screen.cursor() or not screen.click(b) then return false end
  local moved = 0
  while moved < math.min(left, 10) do
    local item = screen.cursor()
    if not item or item.id ~= slots[b].id or item.count ~= slots[b].count - moved then break end
    if not screen.click(a, "right") then break end
    moved = moved + 1
  end
  if screen.cursor() then screen.click(b) end
  local now = screen.slots()
  if not now or screen.cursor() or moved == 0 then return false end
  if same(now[a], slots[b]) and same(now[b], slots[a]) then
    slots[a], slots[b] = slots[b], slots[a]
    return true
  end
  slots[a].count, slots[b].count = slots[a].count + moved, slots[b].count - moved
  if moved < left then job.pair = {a, b, left - moved} end
  return same(now[a], slots[a]) and same(now[b], slots[b])
end

client.on("tick", function()
  if request then
    if screen.slots() then request = nil start() return end
    if request == 10 and not screen.is_open() then
      menu = nil
      input.press("inventory")
    end
    request = request > 1 and request - 1 or nil
    return
  end
  if not job then return end
  local now, cells = screen.slots(), job.cells
  if not now or #now ~= #job.slots or screen.cursor() then job = nil return end
  for i, item in ipairs(now) do
    if not same(item, job.slots[i]) then job = nil return end
  end
  if job.pair then
    local pair = job.pair
    job.pair = nil
    if not split(table.unpack(pair)) then job = nil end
    return
  end
  while job.at <= #cells do
    local a = cells[job.at]
    local b = a
    for i = job.at + 1, #cells do
      if before(now[cells[i]], now[b]) then b = cells[i] end
    end
    job.at = job.at + 1
    if a ~= b then
      -- 같은 종류끼리 합쳐지지 않게 다른 칸을 잠깐 쓴다.
      if now[a] and now[a].id == now[b].id and now[a].name == now[b].name
          and now[a].damage == now[b].damage then
        for _, c in ipairs(cells) do
          if not now[c] or now[c].id ~= now[a].id then
            if not exchange(a,c) or not exchange(a,b) or not exchange(b,c) then job = nil end
            return
          end
        end
        if not split(a, b, now[b].count - now[a].count) then job = nil end
      elseif not exchange(a,b) then
        job = nil
      end
      return
    end
  end
  job = nil
end)
