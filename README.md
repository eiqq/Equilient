<p align="center">
  <img src="assets/icon.png" width="112" alt="">
</p>

<h1 align="center">Equilient</h1>

<p align="center">
  The vanilla Minecraft: Java Edition client, rewritten in C++ for multiplayer.
</p>

<p align="center">
  <a href="#status">Status</a> ·
  <a href="#compatibility">Compatibility</a> ·
  <a href="#performance">Performance</a> ·
  <a href="#accuracy">Accuracy</a> ·
  <a href="#signing-in">Signing in</a> ·
  <a href="#faq">FAQ</a>
</p>

<p align="center">
  <img src="assets/valley.jpg" alt="A valley at sunset on a 26.3 server, rendered by Equilient">
</p>

Equilient is an unofficial rewrite of the vanilla Minecraft: Java Edition client in C++, with a Vulkan renderer. It joins ordinary 26.3 servers, loads the same resource packs and moves by the same rules. The part it leaves out is Java: the client itself is one 16 MB executable.

The goal is easy to state. If you can tell Equilient from vanilla by anything other than the frame rate, that is a bug.

## Status

In development. There is no public release yet, and the source code is not published here.

Third-party clients need Mojang's approval before players can sign in with them. There will be no release until Equilient has it.

## Compatibility

| Game version | 26.3 |
| :-- | :-- |
| Platform | 64-bit Windows with a Vulkan graphics card |
| Multiplayer servers | Yes |
| Resource packs | Yes, including core shaders, post effects, fonts and server packs |
| Singleplayer and Realms | No |
| Fabric, Forge and NeoForge mods | No |

## Performance

Average frames per second at 2560×1440. Higher is better.

<table>
  <tr>
    <th></th>
    <th width="28%">Ocean</th>
    <th width="28%">1,000 item displays</th>
    <th width="28%">60 players in armor</th>
  </tr>
  <tr>
    <td></td>
    <td><img src="assets/ocean.jpg" alt="Looking down over an ocean with seagrass on the floor"></td>
    <td><img src="assets/displays.jpg" alt="A wall of a thousand floating items and blocks"></td>
    <td><img src="assets/players.jpg" alt="Rows of players in diamond armor holding swords"></td>
  </tr>
  <tr>
    <td>Sodium 0.9.3-alpha.1</td>
    <td align="center">1,162</td>
    <td align="center">152</td>
    <td align="center">620</td>
  </tr>
  <tr>
    <td><b>Equilient</b></td>
    <td align="center"><b>1,632</b></td>
    <td align="center"><b>1,362</b></td>
    <td align="center"><b>1,349</b></td>
  </tr>
</table>

Each number is the average over 15 seconds, measured in December 2026 on a laptop with a Core i7-11800H and an RTX 3060 at a render distance of 8. Both clients were limited to four CPU threads to stand in for a slower processor.

There is no public build, so nobody else has been able to reproduce these yet.

## Accuracy

Equilient is tested against the vanilla client itself. Both are placed in the same frozen world and given the same input. Then the packets they send are compared byte by byte, and the frames they draw are compared pixel by pixel.

The suite currently has 171 input steps and 121 scenes.

## Signing in

- You sign in with your own Microsoft account, in your own browser. Equilient never sees your password.
- The account has to own Minecraft: Java Edition.
- Sign-in tokens are encrypted by Windows and stay on your PC. They are only ever sent to Microsoft, Xbox Live and Minecraft services.
- You can keep several accounts and switch between them.

Game files are downloaded from Mojang's servers, or reused from an official installation on the same PC. This project does not distribute them.

## FAQ

**Is this a mod or a launcher?**
Neither. It is a separate program that connects to the same servers.

**Can I use my mods?**
No. Mods are written against the Java client, and there is no Java here. Resource packs work.

**Will servers let me in?**
Equilient has no cheats, and it joins the way any other player does. Some servers have rules about third-party clients, so check those first.

**Will it cost anything?**
No. Equilient is a non-commercial project. You do need to own Minecraft.

## Legal

NOT AN OFFICIAL MINECRAFT PRODUCT. NOT APPROVED BY OR ASSOCIATED WITH MOJANG OR MICROSOFT.
