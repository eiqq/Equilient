#include "lobby_screens.h"
#include "addons/addon_api.h"

#include <chrono>
#include <iostream>

namespace {
using namespace mc;

void menuCheck(bool ok, const char* action) {
    if (!ok) throw std::runtime_error(std::string("server UI: ") + action);
}

struct LobbyFiles {
    const std::filesystem::path root = "build/lobby/menu-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    auto files() const { return root / "servers.dat"; }
    auto settings() const { return root / "options.txt"; }

    LobbyFiles() { menuCheck(std::filesystem::create_directory(root), "temporary directory"); }
    ~LobbyFiles() {
        std::error_code ec;
        std::filesystem::remove(files(), ec);
        std::filesystem::remove(root / "servers.dat_old", ec);
        std::filesystem::remove(settings(), ec);
        std::filesystem::remove(root, ec);
    }
};
}  // namespace

void verifyLobbyServerMenus(mc::ScreenHost& base) {
    using namespace mc;
    using Policy = ServerData::Pack;
    LobbyFiles files;
    Options options;
    ScreenHost host{base.game, base.play, options, base.resources, base.font, base.language};
    LobbyHooks hooks;
    hooks.network = false;
    hooks.serversFile = files.files();
    hooks.servers = std::make_shared<ServerList>();
    menuCheck(hooks.servers->load(hooks.serversFile), "initial list");
    std::unique_ptr<Screen> screen, next;
    std::vector<ServerData> joins;
    int clicks = 0, saves = 0, steps = 0;
    host.millis = [] { return 1234; };
    host.open = [&](std::unique_ptr<Screen> target) { next = std::move(target); };
    host.send = [](int, const Writer&) { throw std::runtime_error("server UI: unexpected play packet"); };
    host.sound = [&](const std::string& id, float volume, float pitch) {
        menuCheck(id == "minecraft:ui.button.click" && volume == .25f && pitch == 1.f, "button sound");
        ++clicks;
    };
    hooks.options.save = [&] {
        menuCheck(options.save(files.settings().u8string()), "save options");
        ++saves;
    };
    // 접속 시도 대신 목록으로 돌아와 실제 화면 종료와 저장까지 거친다.
    hooks.join = [&](ServerData server) {
        joins.push_back(std::move(server));
        host.open(multiplayerScreen(host, hooks));
    };
    auto advance = [&](const char* action) {
        menuCheck(bool(next), action);
        if (screen) screen->closed();
        screen = std::move(next);
        screen->layout(640,360);
        ++steps;
    };
    auto click = [&](int x, int y, bool twice = false) {
        MousePress event{double(x), double(y), 1, {}, twice};
        screen->pressed(event);
        screen->released(event);
    };
    auto type = [&](std::string_view text) {
        for (auto cp : utf32(text)) menuCheck(screen->typed(cp), "typing");
    };
    auto replace = [&](std::string_view text) {
        menuCheck(screen->key({4, 'a', {64}}), "select all");
        type(text);
    };
    ServerList disk;
    auto read = [&](int visible, int hidden) {
        menuCheck(disk.load(hooks.serversFile) && int(disk.visible.size()) == visible && int(disk.hidden.size()) == hidden,
                  "persisted visible and hidden counts");
    };

    constexpr auto first = "127.0.0.1:25000", second = "127.0.0.1:25001", edited = "127.0.0.1:25002";
    next = multiplayerScreen(host, hooks);
    advance("open");
    click(320,318);
    advance("direct");
    type("127.0.0.1:65536");
    click(320,208);
    menuCheck(!next && joins.empty() && !saves, "invalid port");
    replace(first);
    menuCheck(screen->key({40,13}), "direct Enter");
    advance("direct return");
    read(0,1);
    Options saved;
    menuCheck(joins.size() == 1 && joins[0].ip == first && disk.hidden[0].ip == first && saves == 1 &&
              saved.load(files.settings().u8string()) && saved.lastServer == first, "hidden direct and last server");
    auto add = [&](const char* name, const char* ip, bool enable) {
        click(420,318);
        advance("add");
        type(name);
        click(320,116);
        type(ip);
        if (enable) click(320,172);
        click(320,214);
        advance("add return");
    };
    add("First",first,false);
    read(1,0);
    menuCheck(disk.visible[0].name == "First" && disk.visible[0].ip == first && disk.visible[0].pack == Policy::Prompt, "unhide");
    add("Second",second,true);
    read(2,0);
    menuCheck(disk.visible[1].ip == second && disk.visible[1].pack == Policy::Enabled, "acceptTextures true");
    click(320,83);
    menuCheck(screen->key({82,1073741906,{1}}), "Shift Up");
    read(2,0);
    menuCheck(disk.visible[0].ip == second && disk.visible[1].ip == first, "keyboard order");
    click(175,61);
    read(2,0);
    menuCheck(disk.visible[0].ip == first && disk.visible[1].ip == second, "mouse order");
    click(205,342);
    advance("edit selected");
    replace("수정");
    click(320,116);
    replace(edited);
    click(320,172);
    click(320,214);
    advance("edit return");
    read(2,0);
    menuCheck(disk.visible[1].name == "수정" && disk.visible[1].ip == edited && disk.visible[1].pack == Policy::Disabled,
              "edit and acceptTextures false");
    click(320,83);
    click(220,318);
    advance("join");
    menuCheck(joins.size() == 2 && joins[1].ip == edited && joins[1].name == "수정" && joins[1].pack == Policy::Disabled, "selected join");
    click(320,47,true);
    advance("double click");
    menuCheck(joins.size() == 3 && joins[2].ip == first, "double click join");
    click(320,83);
    click(280,342);
    advance("delete");
    menuCheck(screen->key({41,27}), "cancel delete");
    advance("cancel return");
    read(2,0);
    click(280,342);
    advance("delete again");
    click(250,205);
    advance("delete return");
    read(1,0);
    menuCheck(disk.visible[0].ip == first && joins.size() == 3 && saves == 1, "delete correct row");
    screen->closed();
    menuCheck(clicks == 13, "button sound count");
    // 애드온이 한 줄에 여럿 놓게 했을 때 (screen.server_columns). 서버 일곱과 LAN 을 찾는 칸 = 세 줄
    hooks.servers = std::make_shared<ServerList>();
    for (int i = 0; i < 7; i++) hooks.servers->add(ServerData(std::to_string(i), std::to_string(i)));
    const auto chosen = [&](int width, std::initializer_list<std::pair<int, int>> clicked, std::initializer_list<int> keys) {  // 고른 서버. 없으면 비었다
        joins.clear();
        host.open(multiplayerScreen(host, hooks));
        screen = std::move(next);
        screen->layout(width, 360);
        for (const auto& [x, y] : clicked) click(x, y);
        for (const int key : keys) screen->key({key});
        menuCheck(joins.empty(), "server columns: joined too early");
        screen->key({40});
        screen->closed();
        return joins.empty() ? std::string() : joins[0].ip;
    };
    addons::Controls::serverColumns = 3;  // 너비 800: 250 씩 17, 275, 533 에서
    menuCheck(chosen(800, {{60, 45}}, {}) == "0" && chosen(800, {{400, 45}}, {}) == "1" && chosen(800, {{782, 45}}, {}) == "2" && chosen(800, {{400, 81}}, {}) == "4" && chosen(800, {{60, 117}}, {}) == "6", "server columns: click");
    menuCheck(chosen(800, {{400, 45}, {271, 81}}, {}) == "1" && chosen(800, {{400, 45}, {600, 117}}, {}) == "1" && chosen(800, {{400, 45}, {16, 45}}, {}) == "1", "server columns: gaps");
    menuCheck(chosen(800, {{400, 45}}, {81}) == "4" && chosen(800, {{400, 45}}, {81, 79}) == "5" && chosen(800, {{400, 45}}, {81, 82, 80}) == "0" && chosen(800, {{782, 45}}, {79}) == "3", "server columns: arrows");
    menuCheck(chosen(800, {{782, 81}}, {81}).empty() && chosen(800, {{782, 81}}, {81, 80}) == "6", "server columns: short last line");
    menuCheck(chosen(520, {{60, 45}}, {81}) == "2" && chosen(500, {{250, 45}}, {81}) == "1", "server columns: narrow window");
    addons::Controls::serverColumns = 1;
    menuCheck(chosen(800, {{400, 45}}, {81}) == "1" && chosen(800, {{400, 45}, {60, 81}}, {}) == "0", "one column without add-ons");
    std::cout << "server menus " << steps << " screens, " << joins.size() << " joins, " << clicks << " click sounds\n";
}
