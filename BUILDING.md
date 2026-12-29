# Building

For a HUD, a key or a small tool you do not need to build anything. Write it as an [add-on](docs/ADDONS.md), and it runs in the official download with its normal sign-in.

Equilient builds on 64-bit Windows. You need:

- Minecraft: Java Edition 26.3, 26.4 and 26.4.1, each installed with the official launcher and started once
- Visual Studio 2019 or newer, or its Build Tools, with "Desktop development with C++"
- [JDK 25](https://adoptium.net/temurin/releases/?version=25)
- [Python 3.10](https://www.python.org/downloads/) or newer

Then, in the repository folder:

```
python dev/tools/setup.py
python dev/tools/dist.py
```

`setup.py` prepares the parts that are not in this repository, all of them from your own copy of the game. It takes the libraries and default assets out of the installation, then runs the game's own classes to write the tables in `data/` and `versions/*/data/`, such as block properties, menus and mob shapes.

`dist.py` compiles the client once for every supported version and packs the programs, the tables and the libraries into a single file, `build/dist/Equilient.exe`. The next time it compiles only what changed.

The versions share one source. Where they differ, the code asks for `MC`, which is `260300`, `260400` or `260401`. To compile a single version, set the environment variable `MCV` to `26.3`, `26.4` or `26.4.1` and run `python dev/tools/build.py client`.

## Signing in from your own build

Signing in needs an app ID that is registered with Microsoft and approved by Mojang. Forks cannot use the one in the official builds. Register your own, put it in `dev/client_id.txt` and run `dist.py` again.

Until it is approved, start your build from the official Minecraft Launcher. Under Installations, edit the installation you want to play, open More Options and choose your `Equilient.exe` as the Java executable. The official launcher then signs you in.

## Forking

Change the name and the page in `src/app_name.h`. Your build looks for updates on that page, so with the original address it would offer to replace itself with the official one.

## Finding your way around

| Folder | Contents |
| :-- | :-- |
| `src` | The client. Every `X.h` belongs to `X.cpp`, and `X_*.cpp` holds the rest of a large part |
| `src/addons` | The built-in add-ons, one folder each, and the loader for Lua add-ons |
| `src/app` | Programs. `client.cpp` is the game, and every `verify_*.cpp` checks one part against vanilla |
| `dev/tools` | Build scripts, and the Java programs that ask vanilla for the right answers |
| `docs`, `examples` | How to write a Lua add-on, and two complete ones |
| `third_party` | Headers of the libraries, and the source of Lua |

Most comments are in Korean.
