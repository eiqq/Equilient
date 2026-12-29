local settings = save.get()
settings.volume = settings.volume or {}
settings.hidden = settings.hidden or {}
local recent, heard = {}, {}
local effects = {"*", "smoke", "large_smoke", "campfire_cosy_smoke", "flame",
                 "explosion", "explosion_emitter", "firework", "crit", "cloud",
                 "splash", "rain", "portal", "heart", "happy_villager"}

local function hide(id, on)
  particles.hide(id == "*" and id or "minecraft:" .. id, on or nil)
end
local function restore()
  for id in pairs(settings.hidden) do hide(id, true) end
end
client.on("join", restore)
client.on("leave", function() recent, heard = {}, {} end)

client.on("sound", function(info)
  local id = info.id
  local entry = heard[id]
  if entry then
    for i, name in ipairs(recent) do
      if id == name then table.remove(recent, i) break end
    end
  else
    entry = {count = 0}
    heard[id] = entry
  end
  table.insert(recent, 1, id)
  if #recent > 128 then heard[table.remove(recent)] = nil end
  entry.count = entry.count + 1
  entry.where = info.relative and "here" or string.format("%.1f, %.1f, %.1f", info.x, info.y, info.z)
  local volume = settings.volume[id]
  if volume == 0 then return false end
  if volume then return {volume = math.min(1024, info.volume * volume / 100)} end
end)

local function open()
  local page, particlesPage = 1, false
  local sounds = {}
  for i, id in ipairs(recent) do
    local item = heard[id]
    sounds[i] = {id = id, label = id .. "  x" .. item.count .. "  (" .. item.where .. ")"}
  end
  client.open{
    title = "Quiet",
    layout = function(s, w, h)
      local rows = math.max(1, (h - 94) // 32)
      local pages = math.max(1, math.ceil((particlesPage and #effects or #sounds) / rows))
      page = math.min(pages, page)
      local width = math.min(360, w - 20)
      local x = (w - width) // 2
      s:button{x = x, y = 28, w = width, text = particlesPage and "Show sounds" or "Hide particles",
               on = function() particlesPage = not particlesPage page = 1 s:layout() end}
      for row = 1, rows do
        local i, y = (page - 1) * rows + row, 54 + (row - 1) * 32
        if particlesPage then
          local id = effects[i]
          if not id then break end
          s:toggle{x = x, y = y, w = width, text = "Hide " .. (id == "*" and "all" or id),
                   value = settings.hidden[id] or false,
                   on = function(on)
                     hide(id, on)
                     settings.hidden[id] = on or nil
                     save.set(settings)
                   end}
        elseif sounds[i] then
          local item = sounds[i]
          s:slider{x = x, y = y, w = width, text = item.id:gsub("^minecraft:", ""),
                   tooltip = item.label, unit = "%", value = settings.volume[item.id] or 100,
                   on = function(value)
                     settings.volume[item.id] = value ~= 100 and value or nil
                     save.set(settings)
                   end}
        elseif i == 1 then
          s:button{x = x, y = y, w = width, text = "No sounds yet", active = false}
        end
      end
      s:button{x = x, y = h - 30, w = 50, text = "<", active = page > 1,
               on = function() page = page - 1 s:layout() end}
      s:button{x = x + 54, y = h - 30, w = width - 108, text = "Done  " .. page .. "/" .. pages,
               on = function() s:close() end}
      s:button{x = x + width - 50, y = h - 30, w = 50, text = ">", active = page < pages,
               on = function() page = page + 1 s:layout() end}
    end
  }
end
client.command("quiet", {help = "Adjust recent sounds and hide particles", run = open})
