<p align="center">
  <img src="assets/icon.png" width="112" alt="">
</p>

<h1 align="center">Equilient</h1>

<p align="center">
  A native multiplayer client for Minecraft: Java Edition, written in C++ and Vulkan.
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

Equilient joins ordinary Minecraft: Java Edition 26.3 servers. It loads the same resource packs, moves by the same rules and talks to servers the way the official client does. The part it leaves out is Java: the client itself is one 16 MB executable.

The goal is easy to state. If you can tell Equilient from the official client by anything other than the frame rate, that is a bug.

## Status

In development. There is no public release yet, and the source code is not published here.

Third-party clients need Mojang's approval before players can sign in with them. There will be no release until Equilient has it.

## Compatibility

| | |
| :-- | :-- |
| Game version | 26.3 |
| Platform | 64-bit Windows with a Vulkan graphics card |
| Multiplayer servers | Yes |
| Resource packs | Yes, including core shaders, post effects, fonts and server packs |
| Singleplayer and Realms | No |
| Fabric, Forge and NeoForge mods | No |

## Performance

Average frames per second. Higher is better.

| Scene | Minecraft 26.3 | Sodium 0.9.3-alpha.1 | Equilient |
| :-- | --: | --: | --: |
| Forest | 2,324 | 2,177 | **3,727** |
| 1,000 item displays | 127 | 162 | **2,019** |
| 60 players in armor | 485 | 641 | **1,614** |

Measured in December 2026 on a laptop with a Core i7-11800H and an RTX 3060, at 854×480 with a render distance of 12. Every client was limited to four CPU threads to stand in for a slower machine. The window is small on purpose, so that the numbers show the load on the CPU rather than the graphics card.

At 2560×1440 Equilient is 1.4 times as fast as Sodium in the forest, 9 times with the item displays and 2.2 times with the players.

There is no public build, so nobody else has been able to reproduce these yet.

## Accuracy

Equilient is tested against the official client itself. Both are placed in the same frozen world and given the same input. Then the packets they send are compared byte by byte, and the frames they draw are compared pixel by pixel.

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
