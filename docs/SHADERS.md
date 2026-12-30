# Shader packs for Equilient

A shader pack is a folder, or a zip of that folder, placed in the `shaders` folder of an instance. It holds a description (`shader.json`) and shaders written in GLSL. Nothing has to be built. This page is the whole interface.

This is Equilient's own format. Packs made for other shader loaders do not work here, and packs made for Equilient do not work there.

Turn on the Shaders add-on in the launcher and open Options → Equilient → Shader pack. Basic comes with the client. The others are examples to try and to take apart. Download the zip and drop it on the screen.

<table>
  <tr>
    <td width="50%"><img src="../assets/shader_basic.jpg" alt="Basic"><br><a href="../examples/shaders/basic">Basic</a>, built in</td>
    <td width="50%"><img src="../assets/shader_meadow.jpg" alt="Meadow"><br><a href="../examples/shaders/meadow">Meadow</a> · <a href="https://github.com/eiqq/Equilient/raw/main/examples/shaders/meadow.zip">zip</a></td>
  </tr>
  <tr>
    <td width="50%"><img src="../assets/shader_print.jpg" alt="Fine Print"><br><a href="../examples/shaders/print">Fine Print</a> · <a href="https://github.com/eiqq/Equilient/raw/main/examples/shaders/print.zip">zip</a></td>
    <td width="50%"><img src="../assets/shader_amber.jpg" alt="Amber"><br><a href="../examples/shaders/amber">Amber</a> · <a href="https://github.com/eiqq/Equilient/raw/main/examples/shaders/amber.zip">zip</a></td>
  </tr>
</table>

## A complete example

This pack gives the shadows a blue tint. The sky keeps most of its color. Make a folder `ink` with two files.

`ink/shader.json`

```json
{
  "api": 1,
  "name": {"en": "Blue ink", "ko": "푸른 잉크"},
  "author": "You",
  "settings": [
    {"type": "slider", "id": "STRENGTH", "name": {"en": "Strength", "ko": "강도"}, "min": 0, "max": 100, "step": 5, "default": 50, "unit": "%"}
  ],
  "frame": [
    {"screen": "ink.glsl", "reads": ["color"]}
  ]
}
```

`ink/ink.glsl`

```glsl
void screen(vec2 uv) {
    out0 = texture(color, uv);
    vec3 c = out0.rgb;
    float y = dot(c, vec3(.2126, .7152, .0722));
    out0.rgb += vec3(-.06, .01, .12) * y * (1. - y) * float(STRENGTH) / 25.;
}
```

Choose Blue ink in the game and move the slider. While you work on a pack, bind Reload shader pack in Controls, save a file and press that key.

## Choosing a pack

The screen is a panel on the left. The world stays visible next to it, and whatever you choose or change shows there after a moment. There is nothing to confirm. **Options...** opens the settings of the chosen pack and **Reset** puts them back. The list follows the folder, and you can drop a folder or a zip on the screen. A pack that cannot be used says why.

In Controls you can bind keys that open this screen, switch the shaders on and off, and read the pack again. They start unbound.

The previous picture stays until the new shaders are compiled. Compiled shaders are kept in the instance's `shaders.cache`, up to 256 MiB, and your choices in `shaders.txt`.

## shader.json

UTF-8. File names inside the pack are case sensitive. Every text is a string or `{"en": "...", "ko": "..."}`, as in [add-ons](ADDONS.md). The ids of settings and the names of materials, values, targets, images and samplers are up to 64 letters, digits and underscores (A to Z only). They do not start with a digit or `gl_`, and a setting, a material and a picture cannot share one. Unknown fields are errors.

| Field | Meaning |
| --- | --- |
| `api` | Required. `1`. |
| `name` | Required text. |
| `description`, `version`, `author`, `icon` | Text, two strings and the path of a PNG up to 256 × 256. |
| `settings`, `presets` | What the player can change. |
| `materials` | Names for blocks, items and entities. |
| `values` | Formulas worked out once per frame. |
| `images`, `targets` | Pictures that come with the pack and pictures it draws into. |
| `noise` | Side of the picture `noise` in pixels, 1 to 2048. Without it 256. |
| `frame` | Required. The steps of one frame. |

### Settings and presets

Settings are written as in add-ons:

```json
"settings": [
  {"type": "toggle", "id": "GRAIN", "name": "Film grain", "default": true, "help": "A fine dither."},
  {"type": "slider", "id": "AMOUNT", "name": "Strength", "min": 0, "max": 100, "step": 5, "default": 65, "unit": "%"},
  {"type": "choice", "id": "STOCK", "name": "Film", "options": ["Amber", "Pearl", "Silver"], "default": 1, "group": "Color"}
],
"presets": [
  {"name": "Snow", "settings": {"AMOUNT": 45, "STOCK": 2, "GRAIN": false}}
]
```

Every shader sees each setting under its `id`: `0` or `1` for a toggle, the whole number of a slider, and the number of the option of a choice, counted from 1. Use them in `#if`, too. Without `default` a toggle is off, a choice has its first option and a slider its smallest number. `step` is 1 if left out and has to divide the range evenly. Settings with the same `group` stand under that heading. A preset changes only the settings it names.

### Materials

```json
"materials": {
  "PLANT": ["#leaves", "short_grass", "fern"],
  "LAMP": ["redstone_lamp[lit=true]", "glowstone"],
  "TORCH": ["torch", "wall_torch", "item torch"],
  "UNDEAD": "entity #undead"
}
```

Shaders compare: `if (s.material == LAMP)`. Anything without a name is 0. Write a block as in commands, with properties in brackets if they matter. Ids without a namespace are `minecraft:`. `#` stands for a tag, which comes from the server. `item` and `entity` in front mean an item and an entity. If something fits several names, the last one wins.

## The frame

`frame` is one picture from top to bottom. Each step draws something of the world or goes over the whole screen:

```json
"frame": [
  {"shadow": 1024, "maps": 2, "vertex": "sway.glsl"},
  {"draw": ["solid", "cutout"], "vertex": "sway.glsl", "surface": "lit.glsl", "reads": ["shadow", "farShadow"]},
  {"screen": "haze.glsl", "reads": ["color", "depth"]},
  {"draw": "water", "surface": "water.glsl", "reads": ["color"]},
  {"screen": "bright.glsl", "reads": ["color"], "writes": "bloom"},
  {"screen": "glow.glsl", "reads": ["color", "bloom"]},
  "hand"
]
```

- What you do not list is drawn by the game at its usual time.
- A screen step runs just before the next thing listed below it. With nothing below it runs at the very end, after the hand and before the HUD. Here `haze.glsl` runs when everything solid is there but no water yet, and the two steps for the glow run one after the other before the hand.
- A name by itself is drawn by the game. It is there to say where the steps around it belong. `"translucent"` is the place before glass and water, `"hand"` the one before the hand.
- The order is the game's: `shadow`, the solid world, what one can see through, `"hand"`. Within the solid world and within what one can see through the game decides, so a screen step cannot stand there. The client says so if a step is in the wrong place.

A step in braces can have `when` and `unless`: settings with a value, or `dimension` with an id. `when` keeps the step if all of its entries fit, `unless` leaves it out if all of its entries fit. A list means any of its values. For example `"when": {"GRAIN": true}` or `"unless": {"dimension": ["the_nether", "the_end"]}`. `overworld`, `the_nether` and `the_end` fit every world of that kind, whatever the server calls it.

### `draw`: the world

| Name | Draws |
| --- | --- |
| **The solid world** | |
| `solid`, `cutout` | Terrain without and with holes. Cutout rejects alpha below 0.5. |
| `entities`, `blockEntities`, `items`, `particles` | Models and particles. Their blended parts are drawn later. |
| `sky` | Sky dome, sunrise, stars, sun and moon, End sky. The dome is closed below the horizon in the fog color, so that the program runs in every direction. |
| `hand` | The hand and what it holds, when the pack draws it itself. |
| `glint` | A second draw for enchanted things, right after the model. Texture and UV are those of the moving glint. Give it the same `vertex` as the model. |
| **What one can see through** | |
| `translucent`, `water` | Stained glass, ice and so on, and water. Without `water` the first covers both. |
| `weather`, `clouds` | Rain and snow, clouds. |
| `entitiesTranslucent`, `blockEntitiesTranslucent`, `itemsTranslucent`, `particlesTranslucent`, `handTranslucent` | The blended part of these. Without them the ordinary name draws both parts. |

| Field | Meaning |
| --- | --- |
| `vertex`, `surface` | Files with the functions below. At least one. |
| `reads` | Pictures to read, see below. Not the ones the same step writes. |
| `writes` | Up to 7 targets besides the scene, of the size of the window. They get `s.extra[0]`, `s.extra[1]` and so on. |
| `fog` | Without it `true`: the game's fog is added after `surface`, except for sky, clouds and hand. With `false` do it yourself. |
| `blend` | Without it `true`, the usual blending. `false` replaces what is there, in every picture written. |
| `depthWrite` | Without it `false`, the usual depth behavior. `true` always writes depth. |

| GLSL | Meaning |
| --- | --- |
| `void vertex(inout Vertex v)` | Changes position, color, texture coordinates or light before projection. |
| `void surface(inout Surface s)` | Writes `s.color`, and `s.extra[0]` to `s.extra[6]` for `writes`. May discard. |
| `vec3 position` | Position from the camera in blocks, along the axes of the world with Y up. For sky and hand before their own transform. |
| `vec2 uv`, `vec2 light` | Texture coordinates. Block and sky light, 0 to 1. |
| `vec3 normal` | Normal of the face or model. Where the game has none it is zero in `vertex` and that of the face in `surface`. |
| `int material`, `bool water` | The material and whether this is a face of water. |
| `Vertex.color`, `Surface.tint` | RGBA vertex color. |
| `Vertex.midUV`, `Vertex.tangent` | Terrain only: middle of the face in texture coordinates, and the direction of U with the handedness in w. |
| `Surface.texel`, `Surface.color` | vec4. The texture, and the color the game would show: texture, tint and light together. |
| `sampleAtlas(Sampler0, uv)` | Reads the texture at another place, filtered as the game does. |
| `gameFog(rgb, p)`, `fogAmount(p)` | The game's fog at a position from the camera: the color with fog, or how much. |

What a step draws replaces the shaders of the game and of resource packs for it. Translucent and water are drawn together: together they read up to 10 pictures, write the same targets, and `blend` and `depthWrite` of `translucent` count for both.

### `shadow`: seen from the sun

The number is the side of the map in pixels, 64 to 4096. The higher of sun and moon gives the direction.

| Field | Meaning |
| --- | --- |
| `maps`, `reach` | One or two maps, without it one. Half the width of the outer one in blocks, 8 to 512, without it 96. The inner map covers a third of that. |
| `tilt` | Degrees the path of the sun is tilted, −360 to 360. Without it 0. |
| `casts` | List of `terrain`, `entities` and `translucent`, the last only with `terrain`. Without it the first two. |
| `vertex` | The same file as in `draw`, so that shadows sway with the leaves. |
| `color` | `true` keeps the tint of the nearest caster in `shadowColor`. Add `translucent` to `casts` for glass. |
| `surface` | File with `void shadowSurface(inout vec4 transmission, vec4 c, vec3 pos, vec2 uv, int material)`. Changes the tint and may discard. Turns `color` on. |
| `extra` | `true` adds a second picture, written as `shadowExtra` in `shadowSurface`. Turns `color` on. |

To see whether the sun reaches a point:

```glsl
float sunAt(sampler2D map, mat4 clip, vec3 position) {
    vec3 p = (clip * vec4(position, 1.)).xyz;
    return texture(map, p.xy * .5 + .5).r > p.z + .0008 ? 0. : 1.;
}
```

Call it as `sunAt(shadow, frame.shadowClip, s.position)` near by and with `farShadow` and `frame.farShadowClip` further away. Without a shadow step nothing is in the way, so a shader need not know.

### `screen`: over the whole picture

The file has `void screen(vec2 uv)` with the origin at the bottom left, and writes the vec4 `out0`, `out1` and so on in the order of `writes`. A step before the solid world can only write targets, because the world is drawn over `color`.

| Field | Meaning |
| --- | --- |
| `reads` | Pictures to read. |
| `writes` | `color` or targets, one name or a list. Without it `color`, the scene. All of one size. Reading what is written gives the old contents. |
| `blend` | Without it `replace`. `alpha` or `add` mix with what is there. |
| `vertex` | File with `void fullscreen(inout vec2 uv, inout vec4 clip)`, run at the three corners (0,0), (2,0) and (0,2). Rarely needed. |

### `reads`

`"reads": ["color", "depth"]` gives the shader samplers of these names. `"reads": {"picture": "color"}` gives them other names.

| Name | Contents |
| --- | --- |
| `color`, `depth` | The scene as it was when the solid world, the translucent world or the whole frame was finished, and after screen steps that write it. Depth is 1 near and 0 far, and 0 where there is only sky. |
| `opaqueDepth`, `translucentDepth` | Depth without and with what one can see through. |
| `normals`, `light`, `material` | The solid terrain and models, not sky, particles and hand: normal as `rgb * 2. - 1.`, block and sky light in rg, material number in r. |
| `shadow`, `farShadow` | The inner and the outer shadow map. With one map both are the same. |
| `shadowColor`, `farShadowColor`, `shadowExtra`, `farShadowExtra` | What the shadow step wrote besides depth. |
| `lightmap` | The game's 16 × 16 light colors. |
| `noise` | Repeating random colors, the same in every frame. |
| A target or image | Its last contents. |

### Targets and images

```json
"targets": {"bloom": {"size": 0.5, "format": "rgba16f", "mipmaps": true}},
"images": {"paper": {"file": "paper.png", "repeat": true}}
```

| Field of a target | Meaning |
| --- | --- |
| `size` | Part of the window, 1/64 to 2, or `[width, height]` in pixels. Without it the window. |
| `format` | `rgba8`, `rgba16`, `rgba16f`, `rgba32f`, `r32f` or `r32ui`. Without it `rgba8`. For `r32ui` use `usampler2D` and `uvec4`. It has no mipmaps and only screen steps with `replace` write it. |
| `clear` | RGBA at the start of a frame, without it zero. `"keep"` keeps the last frame. `"fog"` is the fog color. |
| `mipmaps` | `true` makes the smaller levels after drawing. Read them with `textureLod`. |

| Field of an image | Meaning |
| --- | --- |
| `file` | PNG, or raw bytes for a volume. |
| `filter`, `repeat` | `linear` or `nearest`, and `true` to tile. Without them linear, not tiled. |
| `volume`, `format` | `[width, height, depth]`, and `r8`, the default, or `rgb16f` with half floats. Rows follow each other, then layers. Width, and height times depth, up to 4096, depth up to 256. Read it with `sampleVolume(name, uvw, depth)`. |

### `frame` in shaders

Every shader except those of `light` has a uniform block `frame`. Matrices multiply column vectors.

| Field | Type and contents |
| --- | --- |
| `projection`, `view`, `previousProjection`, `previousView` | mat4, this frame and the previous one. The same matrices as the game uses. The sway from walking, damage and nausea is part of `projection`, so go back to a position with the full `inverseProjection`. |
| `inverseProjection`, `inverseView`, `inversePreviousProjection`, `inversePreviousView` | mat4, the four inverses. |
| `shadowClip`, `farShadowClip` | mat4, camera-relative world to light clip. |
| `cameraBlock`, `cameraOffset`, `previousBlock`, `previousOffset` | vec4. Add xyz for the eye position, or subtract high and low parts separately. High parts are multiples of 1024. `cameraBlock.w` tells the kind of world: 0 Overworld, −1 Nether, 1 End, 2 other. |
| `sun`, `moon` | vec4, direction xyz and angle in radians. |
| `sky`, `fogColor`, `fogRange` | vec4, sky RGB and brightness, fog RGBA, fog start/end and render start/end. |
| `weather` | vec4, rain, thunder, moon phase, eye fluid (0 air, 1 water, 2 lava, 3 powder snow). Rain and thunder are the ones that show, also when an add-on uses `camera.weather`. |
| `time` | vec4, real seconds, time of day in ticks modulo 24000 (the one that shows, also when an add-on uses `camera.time`), frame number, seconds since previous frame. |
| `screen` | vec4, window width, height and their reciprocals. Use `textureSize` for other sizes. |
| `effects` | vec4, blindness flag, darkness, night vision and estimated held block light (0–15). |
| `eye` | vec4, block and sky light (0–15), biome temperature and downfall. |
| `player` | vec4, health fraction (0–1), maximum health, two reserved zeros. In a preview without a player these are 1 and 20. |
| `shadowView`, `shadowProjection` | mat4, near cascade view and projection separately. |
| `settings` | vec4, rotated grid filtering flag, noise size, biome registry number, precipitation estimate (0 dry, 1 rain, 2 snow). |
| `values[128]` | vec4, the results of `values`. Use the names below instead. |

### Values

```json
"values": {
  "day": "smoothstep(-.1, .2, sun.y)",
  "sunlight": "smooth(day * (1 - weather.x), .3, 1.2)",
  "tint": "mix(vec3(.6, .75, 1), vec3(1, .92, .8), sunlight)"
}
```

Formulas are worked out on the CPU once per frame. Shaders read them as `VALUE_sunlight.x` or `VALUE_tint.rgb`. They may use each other in any order.

| Form | Meaning |
| --- | --- |
| `time.y`, `frame.eye.x`, `projection.1.1` | Any frame field above except the results. Matrix indices are column then row, 0–3. Select a component with one letter from xyzw or rgba, or a digit. |
| `true`, `false`, `pi`, `PI`, `biomeId_desert` | One, zero, π, and a registry lookup for a Minecraft biome by name. Missing biome IDs give −1. |
| `vec2`, `vec3`, `vec4` | One argument per component. Other components start at zero. Scalar results repeat across all four. Arithmetic and comparisons work component by component. |
| `+ - * / %`, `< <= == != >= >`, `!`, `&&`, `\|\|`, `?:` | Usual precedence. Zero is false. Division by zero and nonfinite math results give zero. |
| `abs floor ceil round fract sqrt exp log sin cos tan asin acos atan sign length` | One input. Angles are radians. Length uses all four lanes. |
| `min max mod pow atan step dot`, `mix clamp smoothstep` | Two or three inputs respectively. Dot uses four lanes. `random()` varies by frame. |
| `smooth(value,rise[,fall])` | Exponential smoothing with time constants in seconds. Zero is immediate. Starts at the current value on a new scene or resize. |

### `light`: Basic's own way

[Basic](../examples/shaders/basic) leaves the drawing to the game and puts sun and moon shadows on top. Its only step is `{"light": "resolve.glsl", "palette": "palette.glsl", "surface": "surface.glsl"}`. Copy the example to change the three files. Each has a `void main()`, and the interface in each file must stay. The client supplies two shadow maps of 2048 pixels that reach 64 and 168 blocks.

| File | Interface |
| --- | --- |
| `palette` | `Original` game lightmap and `Ambient.shade` produce surface and response maps. |
| `surface` | Inputs `p`, `levels` and the `CUTOUT` flag produce packed light and octahedral normals at equal depth. |
| `light` | Inverse clip matrix `world`, `Scene`, `Depth`, `Surface`, `Response`, `Shadow`, `Distant`, `Sunlight` and `Fog` produce one scene color. See the declarations in resolve.glsl for each vector. |

## GLSL

The client adds `#version 450`. `#include "other.glsl"` is relative to the file, `#include "/lib/common.glsl"` to the pack. The client declares everything a shader reads and writes, so the words `uniform`, `layout`, `buffer` and `shared` are not available, except in the files of `light`. `##`, line continuations, `#version`, `#extension` and `#line` are never available.

## Limits

| Thing | Limit |
| --- | --- |
| Pack | 8192 entries including folders, 4096 files, 16 MiB per file, 64 MiB total and 64 MiB zip. Paths up to 240 bytes. |
| `shader.json` | 512 KiB. Name and author up to 256 bytes. |
| Source | 2 MiB per file, 4 MiB expanded, 32 levels and 1024 files per expansion. Generated general programs total at most 128 MiB. |
| Images | 16 images, each up to 4096 × 4096 including stacked slices. Decoded total 64 MiB. |
| Targets | 16 named targets, fixed sides 1–8192, subject to the device limit. Estimated allocation up to 768 MiB including working copies, maps and images. |
| Frame | 96 steps, 32 of them on the screen. A screen step reads 16 and writes 8 pictures. A draw step reads 10 and writes 7 besides the scene. Hardware limits can be lower. |
| Expressions | 128 names, 8192 bytes per expression, 8192 operations total, 48 nested references, 96 parsing levels, 64 arguments. |
| Loops | Up to 4096 successful loop tests shared per shader invocation. Write explicit conditions. Empty conditions, literal `true` loops and unsupported loop macros fail at load. |
| Settings | 128 settings, 64 presets. A slider has up to 1,024 positions, a choice 2 to 64 options. |
| Materials | 4096 rules. Terrain state indices below 65536. |
| List | Up to 256 external packs at a time. |

## What is not possible

- Compute, geometry and tessellation shaders and storage buffers.
- Text, name tags, glowing and block outlines, maps in the hand and displays that a server uses as a HUD keep the game's shaders. If a pack draws part of the world, has a screen step at the end and none of its steps reads `color`, the client draws these on top of the finished picture and leaves out the round shadows under entities.
- A pack cannot change the HUD, read files outside its folder or send anything.
- The client cannot promise how long a shader runs. Keep loops short and use packs from people you trust.

## Errors

A pack that cannot be read stays in the list with the first reason. The log of the instance has all of it, with file and line for GLSL. Fix the file and press Reload shader pack.

If the game closes within a minute after a pack was loaded, the next start uses Basic and says so in the chat. If that happened with Basic, the next start leaves the shaders off.

## Sharing a pack

Zip the folder, or what is in it. Include only files you may share.
