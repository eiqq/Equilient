// ServerPackManager의 요청 순서, 취소, 묶음 실패와 복구. 소켓과 렌더러 없이 돌린다.
#include "../server_packs.h"
#include "../server_list.h"

#include <cstdio>
#include <thread>

namespace {
using namespace mc;
using Result = std::pair<int, Session::PackReply>;
using List = ServerPacks::List;
using namespace std::chrono;

void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void packs() {
    using S = Session;
    check(validHttpUrl("https://example.invalid/a?x=2") && validHttpUrl("http://127.0.0.1:1234/a"), "HTTP(S)");
    check(!validHttpUrl("file:///a.zip") && !validHttpUrl("https://") && !validHttpUrl("x"), "INVALID_URL");
    const auto a = std::make_shared<Pack>(), b = std::make_shared<Pack>();
    std::vector<Result> replies;
    ServerPacks manager([&](const Uuid& id, S::PackReply r) { replies.emplace_back(id.front(), r); },
        [a, b](const S::PackPush& p, const HttpProgress&) -> std::shared_ptr<Pack> {
            if (p.url == "failed") throw std::runtime_error("download");
            if (p.url == "invalid") return {};
            if (p.url == "a" && p.hash == std::string(40, 'f')) return a;
            if (p.url == "b" && p.hash.empty()) return b;
            throw std::runtime_error("hash");
        });
    auto push = [&](std::uint8_t id, const std::string& url) {
        manager.push({Uuid{id}, url, url == "a" ? std::string(40, 'F') : "broken", false});
    };
    auto expect = [&](std::vector<Result> expected) {
        const auto until = steady_clock::now() + seconds(3);
        while (replies.size() < expected.size() && steady_clock::now() < until) {
            manager.poll();
            std::this_thread::sleep_for(milliseconds(1));
        }
        check(replies == expected, "pack replies");
        replies.clear();
    };
    List loaded;
    auto load = [&](const List& l) { loaded = l; };
    push(1, "a");
    push(2, "b");
    expect({{1, S::Accepted}, {2, S::Accepted}, {1, S::Downloaded}, {2, S::Downloaded}});
    check(manager.changed() && manager.list().empty(), "before apply");
    manager.apply(load);
    check(loaded == List{a, b} && manager.list() == loaded, "request order");
    expect({{1, S::Loaded}, {2, S::Loaded}});

    push(3, "failed");
    push(4, "b");
    expect({{3, S::Accepted}, {4, S::Accepted}, {3, S::FailedDownload}, {4, S::Discarded}});
    check(!manager.changed() && manager.list() == loaded, "discard batch");
    push(3, "invalid");
    expect({{3, S::Accepted}, {3, S::Downloaded}});
    manager.apply(load);
    expect({{3, S::FailedReload}, {1, S::Loaded}, {2, S::Loaded}});
    check(loaded == List{a, b}, "invalid metadata");
    push(3, "a");
    expect({{3, S::Accepted}, {3, S::Downloaded}});
    int attempts = 0;
    manager.apply([&](const List& l) {
        if (++attempts == 1) throw std::runtime_error("reload");
        load(l);
    });
    check(attempts == 2 && loaded == List{a, b}, "reload recovery");
    expect({{3, S::FailedReload}, {1, S::Loaded}, {2, S::Loaded}});

    push(3, "failed");
    manager.poll();
    manager.pop(Uuid{3});
    push(1, "failed");
    push(1, "a");
    expect({{3, S::Accepted}, {1, S::Accepted}, {1, S::Accepted}, {1, S::Downloaded}});
    manager.apply(load);
    check(loaded == List{b, a}, "replace in order");
    expect({{2, S::Loaded}, {1, S::Loaded}});
    push(4, "a");
    expect({{4, S::Accepted}, {4, S::Downloaded}});
    manager.pop(std::nullopt);
    manager.poll();
    manager.apply(load);
    check(loaded.empty() && replies.empty(), "pop before reload");
}

void servers() {
    namespace fs = std::filesystem;
    fs::create_directories("build/server_packs");
    const auto path = fs::path("build/server_packs") / ("servers-" + std::to_string(steady_clock::now().time_since_epoch().count()) + ".dat");
    auto list = std::make_shared<ServerList>();
    check(!fs::exists(path) && list->load(path), "empty list");
    list->add(ServerData("first", "same"));
    auto server = list->add(ServerData("second", "same"), true);
    server.pack = ServerData::Pack::Disabled;
    server.acceptCodeOfConduct("rules");
    server.icon = {1};
    Writer data;
    data.u8(Nbt::String).u16(2).raw("ok", 2).boolean(true).varint(2).u16(0);
    server.update(Reader(data.data));
    check(server.saveSingle(path) && list->hidden.front().motd.text == "ok" && server.icon == Bytes{1}, "server data");
    ServerList saved;
    check(saved.load(path) && saved.visible.front().pack == ServerData::Pack::Prompt &&
          saved.hidden.front().pack == ServerData::Pack::Disabled && saved.hidden.front().hasAcceptedCodeOfConduct("rules"), "policy saved");
    fs::remove(path);
}
}  // namespace

int main() try {
    packs();
    servers();
    return std::puts("server packs OK"), 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "verify_server_packs: %s\n", e.what());
    return 1;
}
