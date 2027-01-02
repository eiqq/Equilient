<p align="center">
  <img src="assets/icon.png" width="112" alt="">
</p>

<h1 align="center">Equilient</h1>

<h2 align="center">100% compatible with vanilla multiplayer</h2>

<p align="center">
  The vanilla Minecraft: Java Edition client, rewritten in C++ for multiplayer.
</p>

<p align="center">
  <a href="https://github.com/eiqq/Equilient/releases/latest/download/Equilient.exe"><img src="assets/download.png" width="380" alt="Download for Windows"></a><br>
  <a href="https://github.com/eiqq/Equilient/releases/latest/download/Equilient-mac.zip"><img src="assets/download_mac.png" width="380" alt="Download for Mac (beta)"></a>
</p>

<p align="center">
  <a href="#features">Features</a> ·
  <a href="#download">Download</a> ·
  <a href="#compatibility">Compatibility</a> ·
  <a href="#performance">Performance</a> ·
  <a href="#building">Building</a> ·
  <a href="#faq">FAQ</a>
</p>

<p align="center">
  <img src="assets/valley.jpg" alt="A valley at sunset on a 26.3 server, rendered by Equilient">
</p>

Equilient is an unofficial rewrite of the vanilla Minecraft: Java Edition client in C++, with a Vulkan renderer. It joins ordinary 26.3 and 26.4 servers, loads the same resource packs and moves by the same rules. The part it leaves out is Java: the client itself is one 30 MB executable.

The goal is easy to state. If you can tell Equilient from vanilla by anything other than the frame rate, that is a bug.

## Features

- **Very high frame rates.** Up to 7 times as many frames per second as vanilla or Sodium, and ahead in [every scene](#performance) we measured.
- **Looks exactly like vanilla.** Blocks, entities, menus and text are compared with the vanilla client pixel by pixel.
- **Every resource pack works.** Core shaders, post effects, custom fonts and item models behave as they do in vanilla, so even the most complex packs need no changes.
- **Resource packs load fast.** With a 150 MB pack turned on, it still starts in 5.2 s. Vanilla takes 18.9 s.
- **Starts in about a second.** The title screen is up after 1.0 s, where vanilla needs 10.3 s.
- **Several accounts.** Sign in once with each of them and pick one when you play. Click the one you picked to change its skin and cape.
- **Several instances.** Each one has its own Minecraft version, icon, settings, server list and resource packs. The game opens in its own window, so you can play with two accounts at once. The launcher shows how long you have played each instance. You can export one as a zip and import it on another PC, also from Prism Launcher and MultiMC.
- **Shader packs.** Equilient has its own shader loader and [its own pack format](docs/SHADERS.md). Turn on the Shaders add-on and drop a pack on its screen in the options. What you choose or change there shows in the world at once. The guide explains how to write a pack, and there are [examples](examples/shaders). Basic shaders with sun and moon shadows are built in.
- **Add-ons, all off at first.** You turn them on for each instance. Besides shader packs there are a few default add-ons: previews of Imgur, YouTube and X links in chat (a full port of [Imgur Preview](https://modrinth.com/mod/imgur-preview) by toya), zoom, a longer chat history, replays with [ChronoBreak](https://github.com/eiqq/ChronoBreak), and support for servers made for [GCB-mod](https://github.com/eiqq/GCB-mod). If you do not want them, untick them when you install or switch them off in the launcher's settings, and their files are gone.
- **Your own add-ons.** Choose an `.eqa` file in the launcher, or [write one in Lua](docs/ADDONS.md). It needs no building. An add-on can read the world, draw in it, open its own screens, add buttons to your inventory and to chests, add lines and pictures to item tooltips, add commands, react to clicks, hits, keys, sounds and chat, bring its own resource pack, rearrange the HUD, zoom the camera and use the controls, but it cannot touch your files or your account.

## Download

**[Equilient.exe](https://github.com/eiqq/Equilient/releases/latest/download/Equilient.exe)** for 64-bit Windows. Run it and choose **Install**. It installs for your Windows account only, adds shortcuts to the desktop and the Start menu, and can be removed under Installed apps. **Run without installing** keeps everything in the folder the file is in instead. When it starts, and every three hours while the launcher is open, it asks GitHub whether a newer version is out. It can install that version itself.

Windows may warn you the first time, because the file is not signed. Equilient is still in development, so please report what looks or behaves differently from vanilla.

**[Equilient-mac.zip](https://github.com/eiqq/Equilient/releases/latest/download/Equilient-mac.zip)** is a beta for Macs with an M1 or newer and macOS 13.3 or newer. It opens a window on a test machine, but nobody has played with it on a real Mac yet, so expect problems. Making videos, videos inside the game and automatic updates are missing. Please [report](https://github.com/eiqq/Equilient/issues) what happens, also when it works.

## Compatibility

| Minecraft version | Supported |
| :-- | :-- |
| **26.4.1** | **Yes** |
| **26.4** | **Yes** |
| **26.3** | **Yes** |
| 26.2 and older | No |

New Minecraft releases are added as they come out.

| Platform | **Windows:** supported, 64-bit with a Vulkan graphics card<br>**macOS:** beta, not tested yet. M1 or newer, macOS 13.3 or newer |
| :-- | :-- |
| Multiplayer servers | Yes |
| Resource packs | 100% compatible with vanilla, including core shaders, post effects, fonts and server packs |
| Shader packs | Yes, in [our own format](docs/SHADERS.md). Packs made for other shader loaders do not work. |
| Singleplayer | No. To play on your own, run a server such as [Paper](https://papermc.io) or [Spigot](https://www.spigotmc.org) on your PC and join `localhost`. |
| Realms | No |
| Fabric, Forge and NeoForge mods | No. Equilient has its own [add-on loader](docs/ADDONS.md) instead of a mod loader. Some default add-ons come with it, and updates may add more. You can leave them out. You turn them on for each instance. For now, it will only support client-side mods. There are currently no plans to support server-side mods, such as ones that add blocks or items. |

## Performance

Average frames per second at a render distance of 20 chunks. Higher is better.

<!-- bench -->
<table>
  <tr>
    <th rowspan="2"></th>
    <th colspan="3">2560×1440</th>
    <th colspan="3">1920×1080</th>
  </tr>
  <tr>
    <th>Vanilla</th>
    <th>Sodium</th>
    <th>Equilient</th>
    <th>Vanilla</th>
    <th>Sodium</th>
    <th>Equilient</th>
  </tr>
  <tr>
    <td width="28%"><img src="assets/void.jpg" alt="Empty sky"><br>Void</td>
    <td align="center">2,334</td>
    <td align="center">2,361</td>
    <td align="center"><b>3,152</b></td>
    <td align="center">~2,847</td>
    <td align="center">2,880</td>
    <td align="center"><b>4,514</b></td>
  </tr>
  <tr>
    <td width="28%"><img src="assets/ocean.jpg" alt="Looking down over an ocean"><br>Ocean</td>
    <td align="center">549</td>
    <td align="center">511</td>
    <td align="center"><b>694</b></td>
    <td align="center">627</td>
    <td align="center">629</td>
    <td align="center"><b>812</b></td>
  </tr>
  <tr>
    <td width="28%"><img src="assets/forest.jpg" alt="A forest seen from above the trees"><br>Forest</td>
    <td align="center">616</td>
    <td align="center">539</td>
    <td align="center"><b>749</b></td>
    <td align="center">642</td>
    <td align="center">684</td>
    <td align="center"><b>964</b></td>
  </tr>
  <tr>
    <td width="28%"><img src="assets/jungle.jpg" alt="A jungle seen from above the trees"><br>Jungle</td>
    <td align="center">454</td>
    <td align="center">468</td>
    <td align="center"><b>657</b></td>
    <td align="center">511</td>
    <td align="center">609</td>
    <td align="center"><b>825</b></td>
  </tr>
  <tr>
    <td width="28%"><img src="assets/displays.jpg" alt="A wall of a thousand floating items and blocks"><br>1,000 item displays</td>
    <td align="center">106</td>
    <td align="center">113</td>
    <td align="center"><b>797</b></td>
    <td align="center">~106</td>
    <td align="center">~113</td>
    <td align="center"><b>927</b></td>
  </tr>
  <tr>
    <td width="28%"><img src="assets/players.jpg" alt="Rows of players in armor holding swords"><br>60 players in armor</td>
    <td align="center">439</td>
    <td align="center">434</td>
    <td align="center"><b>910</b></td>
    <td align="center">~439</td>
    <td align="center">~434</td>
    <td align="center"><b>1,059</b></td>
  </tr>
</table>

~ marks an estimate based on the 2560×1440 run.

| | Vanilla | Sodium | Equilient |
| :-- | :-: | :-: | :-: |
| Memory in use, forest at 2560×1440 | 4.1 GB | 3.8 GB | **1.2 GB** |
| Launch to title screen | 10.3 s | | **1.0 s** |
| The same with a 150 MB resource pack | 18.9 s | | **5.2 s** |
<!-- /bench -->

Measured on a laptop with a Core i7-11800H and an RTX 3060, against Sodium 0.9.3-alpha.1.

## Signing in

- You sign in with your own Microsoft account, in your own browser. Equilient never sees your password.
- The account has to own Minecraft: Java Edition.
- Sign-in tokens are encrypted by Windows and stay on your PC. They are only ever sent to Microsoft, Xbox Live and Minecraft services.
- You can keep several accounts and switch between them.

Textures, sounds, fonts and language files are not part of Equilient. On first start it copies them from the official installation on your PC, or downloads them from Mojang's servers.

## Building

You need your own copy of Minecraft: Java Edition, Visual C++, JDK 25 and Python. The steps are in [BUILDING.md](BUILDING.md).

## FAQ

**Is this a mod or a launcher?**
It is a launcher and the game in one file. It signs you in, keeps your accounts and fetches the game files, then runs its own client instead of starting Java. It is not a mod.

**Can I use my mods?**
No. Mods are written against the Java client, and there is no Java here. But **resource packs work 100%**, including the ones servers send you. If you miss a feature, [suggest it](https://github.com/eiqq/Equilient/issues) or [write it as an add-on](docs/ADDONS.md) that works in the normal download. What a script cannot do can go into a fork: each built-in add-on is one folder in [`src/addons`](src/addons), easy to change, add or remove.

**Will servers let me in?**
Equilient itself has no cheats, and it joins the way any other player does. Some servers have rules about third-party clients and about what an add-on may do, so check those first.

**Will it cost anything?**
No. Equilient is a non-commercial project. You do need to own Minecraft.

## Support

Equilient is free. If you like it and want to help it along, you can leave a tip.

<a href="https://ko-fi.com/eiqui"><img src="assets/kofi.png" height="36" alt="Support me on Ko-fi"></a>

## License

Equilient's own code is under the [PolyForm Noncommercial License 1.0.0](LICENSE.md). Use it, change it and share it for any noncommercial purpose, as long as you keep this notice:

> Required Notice: Copyright 2026 eiqq (https://github.com/eiqq/Equilient)

Libraries keep their own licenses, listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Minecraft's code and assets belong to Mojang and Microsoft, and this license does not cover them.

## Legal

NOT AN OFFICIAL MINECRAFT PRODUCT. NOT APPROVED BY OR ASSOCIATED WITH MOJANG OR MICROSOFT.
