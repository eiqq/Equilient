local protect = {villager = true, wandering_trader = true, item_frame = true,
                 glow_item_frame = true, painting = true, armor_stand = true}
local pets = {cat = true, wolf = true, parrot = true, horse = true,
              mule = true, donkey = true, llama = true, camel = true}
local warned
client.on("join", function() warned = false end)
client.on("attack", function(target)
  if not target or target.type ~= "entity" or player.sneaking() then return end
  local name = target.id:match("^minecraft:(.+)$")
  if protect[name] or (target.named and pets[name]) then
    if not warned then
      client.actionbar("Sneak to hit protected entities")
      warned = true
    end
    return false
  end
end)
