# Add-ons for Equilient

An add-on is a folder, or a zip of that folder named `something.eqa`, placed in the `addons` folder of an instance. It holds a description (`addon.json`), Lua scripts and optionally pictures and sounds. Nothing has to be built. This page is the whole interface: everything an add-on can do is listed here.

## A complete example

This add-on shows the time of day in the top left corner and has a key that hides it.

Make a folder `clock` with two files.

`clock/addon.json`

```json
{
  "api": 1,
  "id": "clock",
  "name": {"en": "Clock", "ko": "시계"},
  "description": {"en": "Shows the time in a corner.", "ko": "화면 구석에 시각을 보여 줍니다."},
  "version": "1.0",
  "author": "You",
  "keys": [{"id": "toggle", "name": {"en": "Show or hide the clock", "ko": "시계 보이기/숨기기"}, "default": "k"}],
  "settings": [
    {"type": "toggle", "id": "seconds", "name": {"en": "Seconds", "ko": "초"}, "default": false}
  ]
}
```

`clock/main.lua`

```lua
local shown = true

client.on("key", function(id, pressed)
  if id == "toggle" and pressed then shown = not shown end
end)

client.on("hud", function(g)
  if not shown then return end
  local text = client.date(setting("seconds") and "%H:%M:%S" or "%H:%M")
  g:fill(2, 2, g:width(text) + 4, 12, 0x80000000)
  g:text(text, 4, 4, 0xffffff)
end)
```

Where to put it:

1. In the launcher, select the instance and press `Edit`, then `Open folder`. This opens the instance's `.minecraft` folder.
2. Put the `clock` folder into the `addons` folder there. Or drag the folder (or a `.eqa` file) onto the launcher window while `Edit` is open; it is copied for you.
3. `Edit` lists the add-on with a check box. A new add-on is on. Untick it to switch it off for that instance.
4. Start the instance. The key is in Options, Controls, under the add-on's name. The setting is in the Equilient options under a header with the add-on's name.

Seeing errors:

- An error is shown in chat in red, once per different message, for example `[Clock] main.lua:9: attempt to call a nil value`. Only you see it.
- The same error with a traceback, and everything `print` writes, goes to `logs/latest.log` in the instance's `.minecraft` folder. Lines from `print` start with `[clock]`.
- If `addon.json` is wrong, the launcher shows the reason in red in the `Edit` list (it starts with `addon.json:`) and the add-on cannot be switched on.

Editing while the game runs: change the files, then press `F3+T` in the game. Scripts, pictures and sounds are read again and the script starts from the beginning. Changes to `addon.json` (new keys, new settings, names) need a restart of the game.

Removing an add-on: delete its folder or `.eqa` file. What it stored with `save.set` is in `addons-data/<id>.json`; delete that too if you want nothing left.

## The package

```
clock/                (or clock.eqa, a zip of the folder's contents)
  addon.json          required
  main.lua            required, runs first
  other.lua           more scripts, also in subfolders; loaded with require
  textures/*.png      pictures for g:image
  sounds/*.ogg        sounds for client.sound
```

Use lower-case file names without spaces. Limits: 256 add-ons per instance, 64 MB and 4096 files per add-on (unpacked), 256 KB for `addon.json`, 1 MB per `.lua` file, 16 MB and 2048 x 2048 pixels per picture, 4 MB and 10 minutes per sound. Nothing from a package is ever written to disk.

### addon.json

| Field | Required | Meaning |
| --- | --- | --- |
| `api` | yes | `1`. An add-on asking for a higher number than the client knows is refused. |
| `id` | yes | 1 to 32 characters of `a-z`, `0-9`, `_`, `-`. Must differ from every other add-on of the instance and from the built-in ones. It names the saved settings and the saved data, so do not change it later. |
| `name` | yes | Shown in the launcher, in Controls, in the options and in front of error messages. |
| `description` | no | One sentence for the launcher's list. |
| `version`, `author` | no | Short texts shown in grey in the launcher's list. |
| `minecraft` | no | List of game versions the add-on is made for, for example `["26.3"]`. If the running version is not in the list, the add-on is refused. Without this field it runs on every version. |
| `keys` | no | List of keys, at most 32. See below. |
| `settings` | no | List of settings, at most 64. See below. |

Every text (`name`, `description`, names of keys and settings, `help`, `unit`, `options`) is either a string or `{"en": "...", "ko": "..."}`. Korean instances and a Korean launcher show `ko`, everyone else `en`. If only one of the two is given, it is used for both.

A key:

```json
{"id": "toggle", "name": "Show or hide", "default": "h"}
```

`id` is what the script receives and passes to `key.down` (letters, digits, `_`). `default` is the name of a key as in the game's `key.keyboard.<name>`: `a` to `z`, `0` to `9`, `f1` to `f12`, `space`, `tab`, `left.shift`, `keypad.1`, `up`, and so on. Without `default` the key starts unbound. The player can change it in Controls.

Settings:

```json
{"type": "toggle", "id": "shadow", "name": "Shadow", "default": true, "help": "Draws the text with a shadow."}
{"type": "slider", "id": "size", "name": "Size", "min": 1, "max": 4, "step": 1, "default": 2, "unit": "x"}
{"type": "choice", "id": "corner", "name": "Corner", "options": ["Top left", "Top right"], "default": 1}
```

- `toggle`: `setting(id)` gives `true` or `false`.
- `slider`: whole numbers from `min` to `max` in steps of `step` (default 1), at most 1000 steps. `unit` is shown after the number. `setting(id)` gives the number.
- `choice`: 2 to 16 `options`. `setting(id)` and `default` are the number of the option, counted from 1.
- `help` (any type) is the tooltip.

Settings are saved in the instance's `options.txt` as `equilient.<addon id>.<setting id>`.

## The script

Scripts are Lua 5.4. `main.lua` runs once when the game has loaded (and again after `F3+T`). It registers functions with `client.on`; the client calls them later. Variables keep their values between calls until the next reload or until the game is closed.

Available from Lua itself: the basic functions (`pairs`, `ipairs`, `pcall`, `error`, `tostring`, `tonumber`, `type`, `select`, `setmetatable`, ...), `table`, `string`, `math`, `utf8`, `coroutine`. `print(...)` writes to the log. `require "sub.file"` runs `sub/file.lua` of the same add-on once and returns what it returned. `load(text)` compiles Lua source given as text.

Not available: `io`, `os`, `debug`, `package`, `dofile`, `loadfile`, `collectgarbage`, `string.dump`, and loading compiled (binary) Lua. `__gc` metamethods are never called (`__close` works).

Limits:

- One call from the client (one event) may run for 100 ms; loading `main.lua` may take 2 s. A script that runs longer is stopped, also in the middle of a long `string`, `table` or `coroutine` function.
- 64 MB of memory per add-on.
- An add-on that runs out of time or memory, or raises 10 errors, is switched off until the next reload (`F3+T`) or restart. A chat line says so. Errors you catch yourself with `pcall` do not count.

General rules of the functions below:

- A function returns `nil` where the answer is unknown: not in a world, empty slot, nothing targeted. Check before using the value.
- Texts may contain the game's `§` formatting codes (`§a` green, `§l` bold, `§r` reset, ...).
- Colours are numbers: `0xRRGGBB`, or `0xAARRGGBB` with transparency (`AA` from `01` almost invisible to `ff` solid). Values up to `0xffffff` are solid.
- World positions are block coordinates. HUD positions are GUI pixels from the top left corner; the size of the screen in these pixels is `g:size()`.
- Wrong arguments raise an error that names the argument.

### Events

`client.on(event, fn)` registers `fn` for an event. Several functions may be registered for the same event (at most 64).

| Event | Arguments | When |
| --- | --- | --- |
| `"join"` | | The player entered a world or server. Also once after a reload inside a world. |
| `"leave"` | | The player left it. |
| `"dimension"` | `name` | The dimension changed, for example to `"minecraft:the_nether"`. |
| `"tick"` | | 20 times per second while in a world. |
| `"hud"` | `g` | The HUD is drawn. See "Drawing". |
| `"chat"` | `text` | A chat or system message arrived (plain text without formatting). Lines written by add-ons are not reported. |
| `"key"` | `id`, `pressed` | One of the add-on's keys was pressed (`true`) or released (`false`). Only while no screen (chat, inventory, menu) is open. |

### client

| Function | Result | What it does |
| --- | --- | --- |
| `client.on(event, fn)` | | See above. |
| `client.message(text)` | | Adds a line to the chat that only this player sees. It is not sent to the server. |
| `client.actionbar(text)` | | Shows text above the hotbar for a moment. |
| `client.title(title, subtitle, fadeIn, stay, fadeOut)` | | Shows a title in the middle of the screen. `subtitle` is optional. Times are in ticks, default 10, 70, 20. |
| `client.sound(name, volume, pitch)` | | Plays a sound of the game (`"minecraft:block.note_block.pling"`) or of the add-on (`"sounds/ding.ogg"`). `volume` 0 to 1, `pitch` 0.5 to 2, both default 1. At most 16 sounds per second. |
| `client.screen()` | boolean | `true` while chat, an inventory or a menu is open. |
| `client.time()` | integer | Milliseconds from a steady clock. Only differences between two calls mean something. |
| `client.date(format)` | string | The local date and time. `format` uses `%Y %y %m %d %H %I %M %S %p %a %A %b %B %j %U %w %W %%`; default `"%Y-%m-%d %H:%M:%S"`. |
| `client.fps()` | integer | Frames drawn in the last second. |
| `client.language()` | string | The game's language, for example `"en_us"` or `"ko_kr"`. |
| `client.version()` | string, string | The version of Equilient and of Minecraft, for example `"0.1.0"`, `"26.3"`. |
| `client.copy(text)` | | Puts text on the clipboard. Works only inside a `key` handler; elsewhere it raises an error. The clipboard cannot be read. |
| `client.log(...)` | | Same as `print`. |

### player

All of these return `nil` while not in a world.

| Function | Result | Meaning |
| --- | --- | --- |
| `player.name()` | string | The player's name. |
| `player.pos()` | x, y, z | Position of the feet. |
| `player.rotation()` | yaw, pitch | `yaw` from -180 to 180: 0 south, 90 west, 180 north, -90 east. `pitch` from -90 (up) to 90 (down). |
| `player.velocity()` | x, y, z | Movement in the last tick, in blocks per tick. |
| `player.health()` | health, max, absorption | 20 is ten hearts. |
| `player.food()` | food, saturation | `food` from 0 to 20. |
| `player.xp()` | level, progress | `progress` from 0 to 1 towards the next level. |
| `player.armor()` | integer | Armor points, 0 to 20. |
| `player.air()` | air, max | In ticks; equal when not under water. |
| `player.gamemode()` | string | `"survival"`, `"creative"`, `"adventure"` or `"spectator"`. |
| `player.sneaking()`, `player.sprinting()`, `player.grounded()` | boolean | |
| `player.selected()` | 1..9 | The selected hotbar slot. |
| `player.item(slot)` | table or nil | The item in a slot: `{id = "minecraft:diamond_sword", name = "Diamond Sword", count = 1, damage = 5, maxDamage = 1561}`. `damage` and `maxDamage` exist only for items that wear out; the uses left are `maxDamage - damage`. `slot` is `"mainhand"`, `"offhand"`, `"head"`, `"chest"`, `"legs"`, `"feet"` or a number from 1 to 36 (1 to 9 is the hotbar). `nil` for an empty slot. |
| `player.effects()` | list | `{{id = "minecraft:speed", duration = 600, beneficial = true}, ...}`. `duration` in ticks, -1 for no end. |
| `player.target()` | table or nil | What the crosshair is on, within reach: `{type = "block", id = "minecraft:stone", x = 1, y = 64, z = -3}` or `{type = "entity", id = "minecraft:cow", name = "Cow"}`. |

### world and server

| Function | Result | Meaning |
| --- | --- | --- |
| `world.time()` | time, day | Time of day from 0 to 23999 (0 is sunrise, 6000 noon, 18000 midnight) and the number of the day. |
| `world.weather()` | string | `"clear"`, `"rain"` or `"thunder"`. |
| `world.dimension()` | string | For example `"minecraft:overworld"`. |
| `world.biome()` | string | The biome at the player's position, for example `"minecraft:plains"`. |
| `server.address()` | string | The address the player connected to, as typed. |
| `server.ping()` | integer | The player's own latency in milliseconds, as the server reports it. |
| `server.players()` | list | The players in the tab list: `{{name = "Steve", ping = 42}, ...}`. |

### net

For servers that talk to their own client add-on through plugin channels.

| Function | Result | Meaning |
| --- | --- | --- |
| `net.send(channel, data)` | boolean | Sends `data` (a string of bytes, at most 32767) to the server on `channel`. `false` while not in a world, or when more than about 256 KB (or 125 small messages) were sent within one second. |
| `net.on(channel, fn)` | | Calls `fn(data)` when the server sends on `channel`. The client announces the channel to the server with `minecraft:register`. |

A channel is `namespace:name` in lower case, for example `"myaddon:hello"`. The `minecraft:` namespace cannot be used. This is the only way an add-on can send anything, and it goes only to the server the player is already on.

### Other functions

| Function | Result | Meaning |
| --- | --- | --- |
| `key.down(id)` | boolean | Whether a key of this add-on is held. |
| `camera.view()` | 1, 2 or 3 | 1 first person, 2 from behind, 3 from the front. |
| `camera.view(n)` | | Switches the view, like F5. |
| `particle(name, x, y, z, vx, vy, vz)` | | Shows one particle at a position with a velocity (default 0). Only simple particles work, for example `"minecraft:flame"`, `"minecraft:heart"`, `"minecraft:happy_villager"`; ones that need extra data (dust colours, block particles) do nothing. At most 256 per tick. |
| `setting(id)` | boolean or number | The value of one of the add-on's settings: boolean for a toggle, number for a slider, number of the option (from 1) for a choice. |
| `save.get()` | table | What was stored with `save.set`; an empty table at first. |
| `save.set(table)` | | Stores a table for the next sessions, in `addons-data/<id>.json` of the instance. At most 1 MB. The table must be something `json.encode` accepts. The file is written at most once per second; a later call within that second is remembered and written a moment later or when the script stops. |
| `json.encode(value)` | string | Turns a value into JSON text. A table whose keys are exactly 1..n becomes a list, any other table must have only string keys. Functions, tables that contain themselves, `nan` and `inf` raise an error. |
| `json.decode(text)` | value | The reverse. `null` becomes `nil`. Raises an error if the text is not JSON. |

### Drawing

A `hud` handler receives `g` and draws with it. It runs together with the chat layer, so what it draws is on top of the hotbar and below open screens. It does not run while the HUD is hidden with F1. `g` works only inside the handler; keeping it and calling it later raises an error.

The handler runs once per tick (20 times per second), not once per frame; between ticks the client repeats what was drawn. Call `g:smooth()` inside the handler if the drawing must change every frame (an animation); the next frames then call the handler each time, which costs more.

| Function | Result | What it draws |
| --- | --- | --- |
| `g:size()` | w, h | The size of the screen in GUI pixels. |
| `g:text(text, x, y, color, shadow)` | width | Text with its top left corner at `x`, `y`. `color` defaults to white, `shadow` to `true`. A line is 9 pixels high. |
| `g:width(text)` | integer | The width the text would have. |
| `g:fill(x, y, w, h, color)` | | A filled rectangle. |
| `g:gradient(x, y, w, h, top, bottom)` | | A rectangle fading from the colour `top` to `bottom`. |
| `g:outline(x, y, w, h, color)` | | A one pixel frame. |
| `g:image(file, x, y, w, h, u0, v0, u1, v1)` | | A picture stretched into the rectangle. `file` is a PNG of the add-on (`"textures/a.png"`) or a texture of the game or resource pack (`"minecraft:textures/gui/title/minecraft.png"`). `u0, v0, u1, v1` select a part of the picture as fractions from 0 to 1; default is the whole picture. |
| `g:sprite(name, x, y, w, h)` | | A GUI sprite of the game, for example `"hud/heart/full"`. |
| `g:item(item, x, y, decorations)` | | An item, 16 x 16 pixels. `item` is a table from `player.item` or an id such as `"minecraft:diamond"`. With `decorations` `true` the count and the durability bar are drawn too. |
| `g:push()`, `g:pop()` | | Remember and restore the transformation set by the next three. |
| `g:move(x, y)` | | Shifts everything drawn afterwards. |
| `g:scale(x, y)` | | Scales everything drawn afterwards; `y` defaults to `x`. |
| `g:rotate(degrees)` | | Rotates everything drawn afterwards around the current origin. |
| `g:clip(x, y, w, h)`, `g:unclip()` | | Draw only inside a rectangle, and end that. |
| `g:smooth()` | | Redraw every frame instead of every tick. |

`g:push` and `g:clip` that are still open when the handler returns are closed for you, and moving or scaling never affects other add-ons or the game. At most 4096 drawing calls per frame, 65536 characters of text per frame, `g:push` 8 deep, and 32 million pixels of `g:sprite` area per frame.

## What is not possible

An add-on is code from someone else running on the player's computer with the player's account signed in. So the files, the account and the network are closed to it:

- No files, no programs, no network. A script cannot read or write files (other than its own package and its `save` table), start programs, read the environment, open connections, or read the clipboard. It cannot reach the sign-in token, the account, or other add-ons. `net.send` reaches only the server the player is on.
- No memory addresses: `tostring` of a table or function does not show where it is.

Not there yet: reading the blocks and entities around the player, drawing in the world, screens of your own, and acting for the player (moving, clicking, chatting). Until then such an add-on has to be built into the client (`src/addons`).

Servers have their own rules about what a client may show or do. Keeping to them is up to the author of an add-on and the player who installs it.

What an add-on can do with what it is allowed to see: it reads the chat, the address of the server, the tab list and your position, it can keep them with `save.set`, and it can send them with `net.send` to the server you are on, if that server listens. It can also draw anything on the HUD and write any line into your chat. So treat an add-on like any program from a stranger: install the ones you trust, and remember that the game itself never asks for a password or a sign-in inside the HUD or the chat.

## Sharing

Zip the contents of the add-on's folder, so that `addon.json` is at the top of the zip and not inside another folder, and rename the file to `name.eqa`. Others put that file into their instance's `addons` folder or drag it onto the launcher's `Edit` screen. A `.eqa` file and a folder work the same way; a folder is easier to edit.

Two complete add-ons are in `examples/addons`: `coords` (position, facing and biome in a corner, with settings and a key) and `armor` (worn and held items with their remaining durability).
