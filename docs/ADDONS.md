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
2. Put the `clock` folder into the `addons` folder there. Or press `Add add-on...` above the list and choose a `.eqa` file, or drag the folder or file onto the launcher window while `Edit` is open; it is copied for you.
3. `Edit` lists the add-on with a check box. A new add-on is on. Untick it to switch it off for that instance.
4. Start the instance. The key is in Options, Controls, under the add-on's name. The setting is in the Equilient options under a header with the add-on's name.

Seeing errors:

- An error is shown in chat in red, once per different message, for example `[Clock] main.lua:9: attempt to call a nil value`. Only you see it.
- The same error with a traceback, and everything `print` writes, goes to `logs/latest.log` in the instance's `.minecraft` folder. Lines from `print` start with `[clock]`.
- If `addon.json` is wrong, the launcher shows the reason in red in the `Edit` list (it starts with `addon.json:`) and the add-on cannot be switched on.

Editing while the game runs: change the files, then press `F3+T` in the game. Scripts, pictures and sounds are read again and the script starts from the beginning. Changes to `addon.json` (new keys, new settings, names) need a restart of the game.

To remove an add-on, delete its folder or `.eqa` file. To remove its saved data too, delete `addons-data/<id>.json` and the folder `addons-data/<id>/`.

## The package

```
clock/                (or clock.eqa, a zip of the folder's contents)
  addon.json          required
  main.lua            required, runs first
  other.lua           more scripts, also in subfolders; loaded with require
  textures/*.png      pictures for g:image
  sounds/*.ogg        sounds for client.sound
```

Use lower-case file names without spaces. Limits: 256 add-ons per instance, 64 MB and 4096 files per add-on (unpacked), 256 KB for `addon.json`, 1 MB per `.lua` file, 16 MB and 2048 x 2048 pixels per picture, 4 MB, 10 minutes and 192 kHz per sound. Nothing from a package is ever written to disk.

### addon.json

| Field | Required | Meaning |
| --- | --- | --- |
| `api` | yes | `1` or `2`. Use `2` for anything added in the second version, so that an older client says it is too old instead of failing in the middle: `client.open`, `client.text`, everything in `hud`, `chat` and `camera.zoom` or `camera.fov`, `player.vehicle`, `player.using`, `server.language`, `server.brand`, `key.name`, `g:face`, `file.open`, the events `"wheel"` and `"stop"`, and the second argument and the return value of `"chat"`. |
| `id` | yes | 1 to 32 characters of `a-z`, `0-9`, `_`, `-`. Must differ from every other add-on of the instance and from the built-in ones. It names the saved settings and the saved data, so do not change it later. |
| `name` | yes | Shown in the launcher, in Controls, in the options and in front of error messages. |
| `description` | no | One sentence for the launcher's list. |
| `version`, `author` | no | Short texts shown in grey in the launcher's list. |
| `minecraft` | no | List of game versions the add-on is made for, for example `["26.4", "26.4.1"]`. In an instance of another version the add-on is refused. Without this field it runs on every version. |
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
| `"world"` | `w` | The world is drawn. See "Drawing in the world". |
| `"chat"` | `text`, `info` | A chat or system message arrived. Every handler gets the original plain text. Lines written by add-ons are skipped. See "Chat" below for the return value. |
| `"wheel"` | `amount` | The wheel turned while playing with no screen open. The amount can be fractional. Return `true` to use it and keep the hotbar still. |
| `"stop"` | | Save any remaining data here. Called on leaving a world, switching off, reloading or quitting. The usual time, memory and file limits apply. Joining again starts another session with the same script variables. |
| `"key"` | `id`, `pressed` | One of the add-on's keys was pressed (`true`) or released (`false`). Works in play, over the HUD and in containers. Chat, other screens and text fields keep their keys private. |

### client

| Function | Result | What it does |
| --- | --- | --- |
| `client.on(event, fn)` | | See above. |
| `client.open{...}` | screen or nil | Opens a screen of this add-on. See "Screens". |
| `client.text(key, ...)` | string | Looks up game or resource pack text in the player's language. For example, `client.text("chat.type.text", "Steve", "Hi")` gives `"<Steve> Hi"` in English. Up to 32 strings, numbers or booleans. |
| `client.message(text)` | | Adds a line to the chat that only this player sees. It is not sent to the server. |
| `client.chat(text)` | boolean | Queues a message or, with a leading `/`, a command. The chat screen's character filter, 256 UTF-16 unit limit, permissions and signing apply. Leaves the draft and history alone. Up to 20 calls per second, 4096 input bytes each. `true` means queued. Chat settings can still prevent sending. |
| `client.picture(w, h)` | picture | Makes a transparent picture to draw on the HUD. See "Pictures". |
| `client.actionbar(text)` | | Shows text above the hotbar for a moment. |
| `client.title(title, subtitle, fadeIn, stay, fadeOut)` | | Shows a title in the middle of the screen. `subtitle` is optional. Times are in ticks, default 10, 70, 20. |
| `client.sound(name, volume, pitch)` | | Plays a sound of the game (`"minecraft:block.note_block.pling"`) or of the add-on (`"sounds/ding.ogg"`). `volume` 0 to 1, `pitch` 0.5 to 2, both default 1. At most 16 sounds per second. |
| `client.screen()` | boolean | `true` while chat, an inventory or a menu is open. |
| `client.time()` | integer | Milliseconds from a steady clock. Only differences between two calls mean something. |
| `client.date(format)` | string | The local date and time. `format` uses `%Y %y %m %d %H %I %M %S %p %a %A %b %B %j %U %w %W %%`; default `"%Y-%m-%d %H:%M:%S"`. |
| `client.fps()` | integer | Frames drawn in the last second. |
| `client.language()` | string | The game's language, for example `"en_us"` or `"ko_kr"`. |
| `client.version()` | string, string | The version of Equilient and of Minecraft, for example `"0.1.0"`, `"26.4.1"`. |
| `client.copy(text)` | | Puts text on the clipboard. Works only inside a `key` handler; elsewhere it raises an error. The clipboard cannot be read. |
| `client.log(...)` | | Same as `print`. |

### player

Outside a world, player queries return `nil`. The actions `player.select` and `player.look` return `false`.

| Function | Result | Meaning |
| --- | --- | --- |
| `player.name()` | string | The player's name. |
| `player.pos()` | x, y, z | Position of the feet. |
| `player.rotation()` | yaw, pitch | `yaw` from -180 to 180: 0 south, 90 west, 180 north, -90 east. `pitch` from -90 (up) to 90 (down). |
| `player.velocity()` | x, y, z | Movement in the last tick, in blocks per tick. |
| `player.health()` | health, max, absorption | 20 is ten hearts. |
| `player.vehicle()` | table or nil | What the player rides, with `number`, `id`, `name`, `health`, `maxHealth`, `jump` and `canJump`. The jump charge goes from 0 to 1. A vehicle without hearts has zero health. On foot this gives `nil`. |
| `player.using()` | item, ticks | The item in use, in the same form as `player.item`, and how many ticks it has been in use. Gives `nil` with nothing in use. |
| `player.food()` | food, saturation | `food` from 0 to 20. |
| `player.xp()` | level, progress | `progress` from 0 to 1 towards the next level. |
| `player.armor()` | integer | Armor points, 0 to 20. |
| `player.air()` | air, max | In ticks; equal when not under water. |
| `player.gamemode()` | string | `"survival"`, `"creative"`, `"adventure"` or `"spectator"`. |
| `player.sneaking()`, `player.sprinting()`, `player.grounded()` | boolean | |
| `player.selected()` | 1..9 | The selected hotbar slot. |
| `player.select(slot)` | boolean | Presses the hotbar key for slot 1 to 9. The game handles the key on its next pass through the controls. |
| `player.look(yaw, pitch)` | boolean | Turns to these angles in degrees, using the same controls as the mouse. Yaw wraps around and must be between -1000000 and 1000000. Pitch must be between -90 and 90. |
| `player.item(slot)` | table or nil | The item in a slot: `{id = "minecraft:diamond_sword", name = "Diamond Sword", count = 1, damage = 5, maxDamage = 1561}`. `damage` and `maxDamage` exist only for items that wear out; the uses left are `maxDamage - damage`. `slot` is `"mainhand"`, `"offhand"`, `"head"`, `"chest"`, `"legs"`, `"feet"` or a number from 1 to 36 (1 to 9 is the hotbar). `nil` for an empty slot. |
| `player.effects()` | list | `{{id = "minecraft:speed", duration = 600, beneficial = true}, ...}`. `duration` in ticks, -1 for no end. |
| `player.target()` | table or nil | What the crosshair is on, within reach: `{type = "block", id = "minecraft:stone", x = 1, y = 64, z = -3}` or `{type = "entity", id = "minecraft:cow", name = "Cow"}`. |

### world and server

| Function | Result | Meaning |
| --- | --- | --- |
| `world.time()` | time, day | Time of day from 0 to 23999 (0 is sunrise, 6000 noon, 18000 midnight) and the number of the day. |
| `world.weather()` | string | `"clear"`, `"rain"` or `"thunder"`. |
| `world.dimension()` | string | For example `"minecraft:overworld"`. |
| `world.biome(x, y, z)` | string | The biome, for example `"minecraft:plains"`. Leave out all three numbers to use the player's position. |
| `world.block(x, y, z)` | string | The block id, for example `"minecraft:oak_log"`. Air in a loaded chunk is a block too. |
| `world.state(x, y, z)` | table | The block's properties as strings, for example `{axis = "y"}` or `{waterlogged = "false", ...}`. A stone has an empty table. |
| `world.top(x, z)` | y, id | The highest block other than air, using the surface heightmap. An empty column gives `nil`. |
| `world.color(x, y, z)` | integer | The colour from above as `0xRRGGBB`. Uses the top texture and terrain biome colours, including water. Air gives `nil`. |
| `world.light(x, y, z)` | block, sky | Block light and sky light, each 0 to 15. |
| `world.scan(x1, y1, z1, x2, y2, z2, ids, limit)` | list | Matching blocks such as `{x = 1, y = 64, z = -3, id = "minecraft:chest"}`. Both corners are included, in either order. Up to 128 blocks along each axis, 1 to 64 full ids and 1 to 4096 results (default 4096). Unloaded sections and unknown ids are skipped. |
| `world.entities()` | list | All entities the client knows except this player. Each entry has `number`, `id`, `name`, `x`, `y`, `z`, `yaw`, `pitch`, `invisible`, `sneaking` and, for living entities, `health`. |
| `world.entity(number)` | table or nil | One of those entities, with `maxHealth` when known and `mainhand`, `offhand`, `head`, `chest`, `legs`, `feet` and other equipment slots when occupied. Each item has the same fields as `player.item`. The number is only good while that entity is present. |
| `server.address()` | string | The address the player connected to, as typed. |
| `server.language(code)` | | Changes the language reported to the server, for example `"ko_kr"`. Use up to 16 ASCII letters, digits, underscores or hyphens. Start with a letter and end with a letter or digit. A change in a world is sent at once, with up to 16 calls per second. The screen language stays the same. Pass `nil` to give it back. |
| `server.brand(text)` | | Sets the brand sent on the next connection. Use 1 to 64 printable characters or `nil` to give it back. F3 shows what was sent on the current connection. |
| `server.ping()` | integer | The player's own latency in milliseconds, as the server reports it. |
| `server.players()` | list | The players in the tab list: `{{name = "Steve", ping = 42}, ...}`. |

Block coordinates round down. For example, -0.2 is in block -1. Single-block queries give `nil` in an unloaded chunk or outside the dimension's height. Numbers must be finite, with coordinates between -32000000 and 32000000. A scan visits only loaded sections and skips whole palettes with no matching block. The result order does not indicate distance.

The last add-on to set a language or brand wins. Giving it back restores the previous choice or the client's own value. An add-on can set these in `main.lua` before the first connection.

### Chat

The second argument of a `"chat"` handler is a table. Only the fields the client knows are present.

| Field | Meaning |
| --- | --- |
| `kind` | `"player"`, `"system"` or `"disguised"`. |
| `sender`, `uuid` | The sender's name and UUID when available. |
| `trust` | `"secure"`, `"modified"` or `"not_secure"` for player chat. |
| `overlay` | `true` for a message shown above the hotbar. |

Return `false` to hide a message or `{before = "[", after = "]"}` to add text around it. Both fields are optional, each up to 1024 bytes. Returning nothing leaves it alone. The original keeps its hover and click actions. Hiding wins over adding text. These changes affect only what is shown. Logging and messages to the server are unchanged.

| Function | Result | What it does |
| --- | --- | --- |
| `chat.limit(n)` | | Keeps 100 to 16384 chat lines. |
| `chat.sent_limit(n)` | | Remembers 100 to 1000 sent messages for the up and down keys. |

The largest request wins, including the player's setting. Pass `nil` to withdraw a request. Raising the limit cannot bring back discarded lines.

### Input and screens

| Function | Result | What it does |
| --- | --- | --- |
| `input.hold(key, on)` | boolean | Holds or releases `"forward"`, `"back"`, `"left"`, `"right"`, `"jump"`, `"sneak"`, `"sprint"`, `"attack"` or `"use"`. Holds end when a screen opens, on reload, on leaving the server and when the add-on stops. Releasing a key leaves the player's own press and other add-ons' holds alone. |
| `input.press(key)` | boolean | Presses one of those keys once. Also accepts `"drop"`, `"swap"`, `"pick"`, `"inventory"` and hotbar numbers `1` to `9`. A movement key lasts for one movement update. |
| `screen.title()` | string or nil | The displayed heading of a container or a titled game screen while in a world. Gives `nil` with no screen or no public heading. |
| `screen.slots()` | list or nil | The open container's slots in menu order, including the player slots it shows. Each is an item like `player.item` or `false` for empty. Gives `nil` outside a container. |
| `screen.click(slot, button, shift)` | boolean | Presses and releases the mouse at the centre of a slot. Slot numbers start at 1, as in `screen.slots()`. Use `"left"` (default) or `"right"`, also accepted as 1 or 3. Set `shift` to `true` for a shift-click. A missing or covered slot gives `false`. |

Movement, hotbar keys and turning work while playing with no screen open. Up to 16 key presses, new holds and slot clicks together per tick. A return value of `false` means the action could not be taken. Use `key.down` for the add-on's own controls.

### Screens

Use `client.open{...}` in a world. It gives you a screen, or `nil` if another screen is in the way. You can replace your own screen. The game keeps running behind it. Changes of screen and requests to lay out again take effect after the callback returns.

Here is a complete `main.lua` for an add-on with a key called `"notes"` in `addon.json`.

```lua
local note = ""
client.on("key", function(id, pressed)
  if id ~= "notes" or not pressed then return end
  client.open{
    title = "Notes",
    layout = function(s, w, h)
      s:field{x = w//2 - 100, y = 40, w = 200, text = note,
              hint = "Write here", on = function(text) note = text end}
      s:button{x = w//2 - 50, y = h - 30, text = client.text("gui.done"),
               on = function() s:close() end}
    end
  }
end)
```

| Field of `client.open` | What it does |
| --- | --- |
| `title`, `background` | Optional heading and the game's menu background. Use `background = false` to leave the world visible without the menu background. |
| `layout = function(s, w, h)` | Make widgets here. Called when opening and when window size or GUI scale changes. `w` and `h` are in GUI pixels. Old widgets are gone. Keep the values you need in variables. |
| `draw = function(g, mouseX, mouseY)` | Draws each frame over the background and under the widgets. See "Drawing". |
| `over = function(g, mouseX, mouseY)` | Draws on top of the widgets. |
| `click`, `release` | Functions taking `x, y, button`. Left is 1, middle 2 and right 3. |
| `drag`, `scroll` | Functions taking `x, y, button, dx, dy` and `x, y, amount` respectively. |
| `key = function(name, pressed)` | Handles keys left over by the widgets. The name is a key such as `"a"`. Focused text fields keep their keys. |
| `close = function()` | Runs once when closed, including by Escape, another screen, leaving the world or a script error. Opening from inside `close` returns `nil`. |

Call `s:close()` to close or `s:layout()` to rebuild the widgets. The mouse callbacks above receive events left over by the widgets. Use Tab to move between widgets. Text fields accept the game's usual text input, including Korean, and pasting.

Each call below gives you a widget. Use `x`, `y`, `w`, `h` for its rectangle (default 0, 0, 100, 20), `text` for a label or field contents and `tooltip` for a hint on hover. `active` and `visible` default to `true`. The callbacks are optional.

| Widget | Other fields |
| --- | --- |
| `s:button{...}` | `on = function()` |
| `s:field{...}` | `hint`, `max` (1 to 4096, default 256), `on = function(text)` |
| `s:toggle{...}` | `value` (boolean), `on = function(value)` |
| `s:choice{...}` | `options = {"A", "B"}` (2 to 128 strings), `value` (index starting at 1), `on = function(index)` |
| `s:slider{...}` | `min`, `max`, `step`, `value`, `unit`, `on = function(value)`. The default range is 0 to 100 in steps of 1. |
| `s:list{...}` | `row` (height in pixels, 4 to 1024), `count` (up to 1000000), `draw = function(g, i, x, y, w, h, hovered)`, `on = function(i, button)`. Only visible rows are drawn. Row numbers start at 1. |

Change a widget with `widget:set{text = "Saved", active = false}`. You can change `text`, `value`, `active` and `visible` as applicable. For lists you can also set `count`, `scroll` in pixels and `selected` (0 clears the selection). Updating values this way does not call `on`. A widget is valid until the next layout or close.

Each layout allows 2048 widgets, 64 KB of labels and hints, 32 million square pixels of widget area and 4096 visible list rows in total. Drawing the screen and its visible rows shares one time and drawing allowance per frame. Use a list for a large collection, so that scrolling can skip rows outside the window.

### net

For servers that talk to their own client add-on through plugin channels.

| Function | Result | Meaning |
| --- | --- | --- |
| `net.send(channel, data)` | boolean | Sends `data` (a string of bytes, at most 32767) to the server on `channel`. `false` while not in a world, or when more than about 256 KB (or 125 small messages) were sent within one second. |
| `net.on(channel, fn)` | | Calls `fn(data)` when the server sends on `channel`. The client announces the channel to the server with `minecraft:register`. |

A channel is `namespace:name` in lower case, for example `"myaddon:hello"`. The `minecraft:` namespace cannot be used. Plugin messages go only to the server the player is already on.

### Other functions

| Function | Result | Meaning |
| --- | --- | --- |
| `key.down(id)` | boolean | Whether a key of this add-on is held. Follows the same screen rules as the `key` event. |
| `key.name(id)` | string | The button name from Controls for a key of this add-on or a game key such as `"key.jump"`. |
| `camera.view()` | 1, 2 or 3 | 1 first person, 2 from behind, 3 from the front. |
| `camera.view(n)` | | Switches the view, like F5. |
| `camera.zoom(factor, options)` | | Zooms from the present value to `factor` (1 to 100). Defaults to `{time = 0.25, ease = "smooth", sensitivity = true}`. Use `1` to return. |
| `camera.zoom()` | number | This add-on's present zoom, including any transition in progress. |
| `camera.fov(factor, options)` | | Multiplies the field of view by 0.1 to 2 in projection space. Values above 1 widen the view. Takes `time` and `ease`, defaults to immediate and leaves the mouse alone. |
| `camera.fov()` | number | This add-on's present field of view factor. |
| `particle(name, x, y, z, vx, vy, vz)` | | Shows one particle at a position with a velocity (default 0). Only simple particles work, for example `"minecraft:flame"`, `"minecraft:heart"`, `"minecraft:happy_villager"`; ones that need extra data (dust colours, block particles) do nothing. At most 256 per tick. |
| `setting(id)` | boolean or number | The value of one of the add-on's settings: boolean for a toggle, number for a slider, number of the option (from 1) for a choice. |
| `save.get()` | table | What was stored with `save.set`; an empty table at first. |
| `save.set(table)` | | Stores a table for the next sessions, in `addons-data/<id>.json` of the instance. At most 1 MB. The table must be something `json.encode` accepts. The file is written at most once per second; a later call within that second is remembered and written a moment later or when the script stops. |
| `json.encode(value)` | string | Turns a value into JSON text. A table whose keys are exactly 1..n becomes a list, any other table must have only string keys. Functions, tables that contain themselves, `nan` and `inf` raise an error. |
| `json.decode(text)` | value | The reverse. `null` becomes `nil`. Raises an error if the text is not JSON. |

Camera changes combine with other add-ons, the built-in zoom and a spyglass. They end on leaving the world or stopping the add-on. The client handles each frame. Set `time` in seconds from 0 to 60 and `ease` to `"smooth"` or `"linear"`. With `sensitivity = true`, zooming in divides mouse movement by the zoom. Use `false` for no change or a number from 0.001 to 10 as a multiplier.

### Files

Each add-on has its own folder `addons-data/<id>/` inside the instance. Paths are relative to that folder. Use lower-case letters, digits, underscores, hyphens and dots, with `/` between names. No empty names, `.`, `..`, consecutive dots, final dots, device names such as `nul.txt`, or links. Use up to eight names of 64 characters each and 200 characters for the whole path.

| Function | Result | What it does |
| --- | --- | --- |
| `file.read(path)` | string or nil | Reads up to 16 MB in one call. Missing files give `nil`. Strings can contain zero bytes. |
| `file.write(path, text)` | true | Replaces a file. Creates missing folders. |
| `file.append(path, text)` | true | Adds to the end, creating the file if needed. |
| `file.list(path)` | list or nil | Lists the names immediately inside a folder in sorted order. Folder names end in `/`. Use `file.list("")` for the top folder. A missing subfolder gives `nil`. |
| `file.remove(path)` | boolean | Removes one file or empty folder. Returns `false` if it was missing. |
| `file.open()` | boolean | Opens this add-on's storage folder in Explorer. Only from a `"key"` handler or a mouse click in this add-on's own screen. A second request within a second returns `false`. Takes no path. |

Names given to `file.write` and `file.append` end in `.txt`, `.log`, `.csv`, `.tsv`, `.json`, `.jsonl`, `.md`, `.yml`, `.yaml`, `.toml`, `.cfg`, `.conf`, `.properties`, `.dat`, `.bin` or `.nbt`, or have no ending. Programs, shortcuts and the like cannot be written. Files the player puts into the folder can be read whatever they are called.

The folder holds up to 64 MB and 1024 entries, including subfolders. Together, writes and appends can add or replace up to 1 MB per second. At most 16 changes per second including removals. Invalid paths, access errors and exceeding a limit raise errors. Use `pcall` to handle them. The `save` table is separate.

### Parts of the HUD

| Function | Result | What it does |
| --- | --- | --- |
| `hud.move(name, dx, dy)` | | Sets this add-on's offset from the usual position, in whole GUI pixels from -100000 to 100000. Right and down are positive. |
| `hud.scale(name, factor)` | | Scales from the top left of the part. Use 0.05 to 16, or 1 to restore the size. |
| `hud.show(name, on)` | | `false` hides a part. `true` lets it appear and can keep food or experience visible while riding. The game still needs something to draw. |
| `hud.box(name)` | x, y, w, h or nil | The last drawn rectangle after moving and scaling. Gives `nil` while hidden or before the client has measured it. Ask once to start tracking. |
| `hud.replace(name, fn)` | | Uses `fn(g, x, y, w, h)` at that place in the drawing order. The rectangle includes moves and scaling. Draw in screen coordinates. Pass `nil` to give the part back. |

| Area | Names |
| --- | --- |
| Items and aiming | `hotbar`, `offhand`, `held_item`, `crosshair`, `attack` |
| Health and bars | `health`, `armor`, `food`, `air`, `mount`, `experience`, `level`, `jump`, `locator` |
| Information | `effects`, `bosses`, `scoreboard`, `chat`, `title`, `actionbar`, `tab_list`, `subtitles` |
| Camera and spectator | `vignette`, `scope`, `equipment`, `frozen`, `portal`, `nausea`, `sleep`, `spectator`, `spectator_label` |

Each change lasts until you change it again or the script ends or reloads. Offsets from different add-ons add up and scales multiply. A hide by any add-on wins. The latest replacement wins until withdrawn. Chat clicks follow the moved and scaled chat. Hiding or replacing it also turns off its original click areas. Replacements use the same tick and `g:smooth()` rules as `"hud"`.

### Drawing

A `hud` handler receives `g` and draws with it. It runs together with the chat layer, so what it draws is on top of the hotbar and below open screens. It does not run while the HUD is hidden with F1. HUD replacements, screens and list rows also get `g`. Use it only during the drawing callback.

The handler runs once per tick (20 times per second), not once per frame; between ticks the client repeats what was drawn. Call `g:smooth()` inside the handler if the drawing must change every frame (an animation); the next frames then call the handler each time, which costs more.

| Function | Result | What it draws |
| --- | --- | --- |
| `g:size()` | w, h | The size of the screen in GUI pixels. |
| `g:text(text, x, y, color, shadow)` | width | Text with its top left corner at `x`, `y`. `color` defaults to white, `shadow` to `true`. A line is 9 pixels high. |
| `g:width(text)` | integer | The width the text would have. |
| `g:face(who, x, y, size)` | | Draws a square face with the hat layer. Use a player name or UUID. Shows a default skin while the skin is unavailable. |
| `g:fill(x, y, w, h, color)` | | A filled rectangle. |
| `g:gradient(x, y, w, h, top, bottom)` | | A rectangle fading from the colour `top` to `bottom`. |
| `g:outline(x, y, w, h, color)` | | A one pixel frame. |
| `g:image(file, x, y, w, h, u0, v0, u1, v1)` | | A picture stretched into the rectangle. Use a picture from `client.picture`, a PNG of the add-on (`"textures/a.png"`) or a texture of the game or resource pack (`"minecraft:textures/gui/title/minecraft.png"`). `u0, v0, u1, v1` select a part of the picture as fractions from 0 to 1. The default is the whole picture. |
| `g:sprite(name, x, y, w, h)` | | A GUI sprite of the game, for example `"hud/heart/full"`. |
| `g:item(item, x, y, decorations)` | | An item, 16 x 16 pixels. `item` is a table from `player.item` or an id such as `"minecraft:diamond"`. With `decorations` `true` the count and the durability bar are drawn too. |
| `g:push()`, `g:pop()` | | Remember and restore the transformation set by the next three. |
| `g:move(x, y)` | | Shifts everything drawn afterwards. |
| `g:scale(x, y)` | | Scales everything drawn afterwards; `y` defaults to `x`. |
| `g:rotate(degrees)` | | Rotates everything drawn afterwards around the current origin. |
| `g:clip(x, y, w, h)`, `g:unclip()` | | Draw only inside a rectangle, and end that. |
| `g:smooth()` | | Redraw every frame instead of every tick. |

`g:push` and `g:clip` that are still open when the handler returns are closed for you, and moving or scaling never affects other add-ons or the game. At most 4096 drawing calls per frame, 65536 characters of text per frame, `g:push` 8 deep, and 32 million pixels of `g:sprite` area per frame.

### Pictures

Make the picture once with `local p = client.picture(128, 128)`. Change pixels in a `tick` handler and draw it with `g:image(p, 4, 4, 128, 128)` in a `hud` handler. The client uploads the picture on first use in a scene and then only when it has changed, at most once per tick.

| Function | Result | What it does |
| --- | --- | --- |
| `client.picture(w, h)` | picture | Each side is 1 to 512 pixels. Up to eight pictures per add-on until reload. Each pixel uses four bytes of the script's memory. |
| `p:set(x, y, color)` | | Changes one pixel. The top left is (0, 0). |
| `p:fill(x, y, w, h, color)` | | Fills a rectangle. The whole rectangle must fit inside the picture. |
| `p:get(x, y)` | integer | Reads a pixel as `0xAARRGGBB`. A fresh pixel is 0. Setting a pixel to `0x000000` makes it solid black. |

### Drawing in the world

Register `client.on("world", function(w) ... end)` to draw at world positions. The client keeps the drawing until the next tick and moves the camera each frame. Use `w:smooth()` for a moving target. Inside the handler, `player.pos()`, `player.rotation()` and entity positions and rotations use the frame's interpolation.

| Function | What it draws |
| --- | --- |
| `w:line(x1, y1, z1, x2, y2, z2, color, width)` | A line between two points. Default width 3. |
| `w:box(x1, y1, z1, x2, y2, z2, color, fill)` | An outline between opposite corners. Give a second colour to fill the box. To mark one block, use its position and add 1 to each coordinate for the other corner. |
| `w:text(text, x, y, z, color, scale)` | A label centred at that position and facing the camera. Default scale 1. |
| `w:through(on)` | With `true`, the following drawings show through walls. Each handler starts with `false`. |
| `w:smooth()` | Calls the handler again on the next frame. |

Use `w` only during the handler. Up to 1024 shapes and labels together and 8192 bytes of text per drawing, with at most 1024 bytes per label. Width and scale range from 0.01 to 32. Colours default to white.

## What is not possible

- A script can read its package and use its own `save` table and storage folder. The only folder it can show in Explorer is its own, through `file.open()`. It cannot open arbitrary files, run a program of its choice, read the environment, load native code, open connections or read the clipboard.
- It has no access to the sign-in token, account list, signing keys, server passwords or typed sign-in text. Screen headings do not include the contents of input fields.
- `tostring` of a table or function does not show its memory address. A script cannot take over another screen or see what is typed there. It gets the clipboard only when the player pastes it into one of the add-on's own fields.

Servers have their own rules about what a client may show or do. Keeping to them is up to the author of an add-on and the player who installs it.

Install only add-ons you trust. An add-on can read incoming chat, the address of the server, the tab list and your surroundings. It can store that information and send it to the server you are on. It can also move, click, drop items, and send chat or commands as you. Remember that scripts can draw on the HUD and write lines into your chat. Never type a sign-in password in response to an add-on.

## Sharing

Zip the contents of the add-on's folder, so that `addon.json` is at the top of the zip and not inside another folder, and rename the file to `name.eqa`. Others choose it with `Add add-on...` on the launcher's `Edit` screen, drag it onto that screen, or put it into their instance's `addons` folder. A `.eqa` file and a folder work the same way; a folder is easier to edit.

Six complete add-ons are in `examples/addons`. `coords` shows position, facing and biome. `armor` shows worn and held items with their remaining durability. `minimap` updates a few columns per tick and shows entities as dots (M). `mount_hud` moves the mount's health and keeps food and experience visible. `zoom` uses C and the wheel. `chat_log` saves daily files and opens a searchable list with H.
