# Add-ons

Each folder here is one add-on. The rest of the client does not know them by name, so:

- **Remove one:** delete its folder (and its test in `src/app`, if there is one). The client builds without it.
- **Add one:** create a folder. Every `.cpp` in it is compiled, and the add-on shows up in the launcher under **Edit**.
- **Change one:** everything about it is in its folder.

| Folder | Add-on | Test |
| --- | --- | --- |
| `gcb` | Support for servers made for GCB-mod | `verify_addons` |
| `previews` | Pictures and videos for links in chat | `verify_previews`, `verify_video` |
| `shaders` | Sun and moon shadows, softer light | none, compare screenshots |
| `lua` | The loader for add-ons that need no building | `verify_loader` |

Add-ons that need no building are folders or `.eqa` files with Lua scripts that a player puts into an instance's `addons` folder; the `lua` folder here loads them. How to write one is in [`docs/ADDONS.md`](../../docs/ADDONS.md).

## A minimal add-on

`src/addons/hello/hello.cpp`:

```cpp
#include "../addon_api.h"

namespace mc::addons {
namespace {

struct Hello : Session {
    const Host& host;
    explicit Hello(const Host& h) : host(h) {}
    void event(Event what) override { if (what == Join) host.log("Hello!"); }
    void payload(const std::string&, const std::uint8_t*, std::size_t) override {}
};

const Addon addon{"hello", {"Hello", "인사"}, {"Writes a line to the log when you join a server.", "서버에 들어가면 로그에 한 줄을 적습니다."},
    {}, {}, [](const Host& host) -> std::unique_ptr<Session> { return std::make_unique<Hello>(host); }};
const Listed listed(addon);

}  // namespace
}  // namespace mc::addons
```

Build it as described in the main README, then turn it on in the launcher.

## What an add-on can use

- `addon_api.h`: messages to and from the server, keys, texts in English and Korean, settings (the client makes the screen and saves them), particles, camera.
- `chat_guest.h`: things attached to chat messages and drawn on the game screen.

If something is missing, add one general function there instead of editing the client from the add-on's side. That keeps the vanilla code clean and later updates easy to merge.
