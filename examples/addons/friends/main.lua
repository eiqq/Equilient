local friends = save.get()  -- the name in lower case = the name
local alone = false

local function mark(name, on)
  entity.look(name, on and {hidden = false, outline = 0x55ff55, name_always = true} or nil)
end

client.on("join", function()
  alone = false
  for _, name in pairs(friends) do mark(name, true) end
end)

client.on("key", function(id, pressed)
  if id ~= "others" or not pressed then return end
  alone = not alone
  entity.look("minecraft:player", alone and {hidden = true} or nil)
  hud.actionbar(alone and "Only friends are shown" or "Everyone is shown")
end)

client.command("friend", {
  help = "Mark a player or take the mark away",
  usage = "<name>",
  complete = function(words, i)
    local names = {}
    if i == 1 then for _, one in ipairs(server.players()) do names[#names + 1] = one.name end end
    return names
  end,
  run = function(words)
    local name = words[1]
    if not name then return chat.show("/friend <name>") end
    local on = not friends[name:lower()]
    friends[name:lower()] = on and name or nil
    save.set(friends)
    mark(name, on)
    chat.show(name .. (on and " is marked." or " is no longer marked."))
  end
})
