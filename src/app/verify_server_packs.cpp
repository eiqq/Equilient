// ServerPackManager의 요청 순서, 취소, 묶음 실패와 복구. 소켓과 렌더러 없이 돌린다.
#include "../item_codec.h"
#include "../json.h"
#include "../server_packs.h"
#include "../server_list.h"

#include <fstream>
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

// 풀지 못하게 막아 둔 서버 팩들 (이름 끝의 /, 거짓 크기, 앞에 붙은 것, ZIP64). 자바의 ZipFile 은 모두 읽으므로 바닐라에서는 보인다
void zips() {
    const auto put = [](std::string& s, std::uint64_t v, int n) { for (; n-- > 0; v >>= 8) s += char(v & 255); };
    const auto make = [&](bool wide, const std::string& front, const std::string& tail, std::int64_t claimed) {
        std::string out = front, list;
        for (const auto& [name, text] : {std::pair<std::string, std::string>{"pack.mcmeta", R"({"pack":{"description":"x","min_format":97,"max_format":97}})"}, {"assets/a/b.txt", "hello"}}) {
            std::string data = "\x01";  // 줄이지 않은 deflate 덩이 하나
            put(data, text.size(), 2), put(data, ~text.size(), 2), data += text;
            const std::string full = name == "pack.mcmeta" ? name : name + tail;
            const std::uint64_t at = out.size() - front.size(), size = claimed < 0 ? text.size() : std::uint64_t(claimed);
            put(out, 0x04034b50, 4), put(out, 20, 2), put(out, 0, 2), put(out, 8, 2), put(out, 0, 8), put(out, data.size(), 4), put(out, size, 4), put(out, full.size(), 2), put(out, 0, 2), out += full + data;
            put(list, 0x02014b50, 4), put(list, 20, 2), put(list, 20, 2), put(list, 0, 2), put(list, 8, 2), put(list, 0, 8), put(list, data.size(), 4), put(list, wide ? 0xffffffff : size, 4);
            put(list, full.size(), 2), put(list, wide ? 20 : 0, 2), put(list, 0, 6), put(list, 0, 4), put(list, wide ? 0xffffffff : at, 4), list += full;
            if (wide) put(list, 1, 2), put(list, 16, 2), put(list, size, 8), put(list, at, 8);
        }
        const std::uint64_t at = out.size() - front.size(), whole = out.size() + list.size() - front.size();
        out += list;
        if (wide) {
            put(out, 0x06064b50, 4), put(out, 44, 8), put(out, 45, 2), put(out, 45, 2), put(out, 0, 8), put(out, 2, 8), put(out, 2, 8), put(out, list.size(), 8), put(out, at, 8);
            put(out, 0x07064b50, 4), put(out, 0, 4), put(out, whole, 8), put(out, 1, 4);
        }
        put(out, 0x06054b50, 4), put(out, 0, 4), put(out, wide ? 0xffff : 2, 2), put(out, wide ? 0xffff : 2, 2), put(out, wide ? 0xffffffff : list.size(), 4), put(out, wide ? 0xffffffff : at, 4), put(out, 0, 2);
        return std::vector<std::uint8_t>(out.begin(), out.end());
    };
    const auto reads = [](const std::vector<std::uint8_t>& zip) {
        const auto pack = Pack::fromZip(zip);
        return pack->read("pack.mcmeta").value_or("").size() > 20 && pack->read("assets/a/b.txt").value_or("") == "hello";
    };
    check(reads(make(false, "", "", -1)), "보통 zip");
    check(reads(make(true, "", "", -1)) && reads(make(true, "stub", "", -1)), "ZIP64");
    check(reads(make(false, "something in front", "", -1)), "앞에 다른 것이 붙은 zip");
    check(reads(make(false, "", "/", -1)), "이름 끝에 / 를 붙인 파일");
    check(reads(make(false, "", "", 0)) && reads(make(false, "", "", 3)) && reads(make(false, "", "", 4000000000)), "거짓 크기");
    auto few = make(false, "", "", -1);
    few[few.size() - 12] = 1;  // 둘인데 하나라고 적혔다
    check(reads(few), "적힌 수보다 많이 든 zip");
    few[few.size() - 12] = 3;
    bool many = false;
    try { Pack::fromZip(few), many = true; } catch (const std::exception&) {}
    check(!many, "목록에 들어갈 수 없는 수가 적힌 zip 은 자바처럼 거절한다");
    const auto sign = [&](std::size_t extra, bool record) {  // 목록의 끝에 서명(APPNOTE 4.3.13)이나 모자란 토막을 붙인다
        auto z = make(false, "", "", -1);
        const std::size_t end = z.size() - 22;
        std::vector<std::uint8_t> tail(extra, 0);
        if (record) tail[0] = 0x50, tail[1] = 0x4b, tail[2] = 0x05, tail[3] = 0x05, tail[4] = std::uint8_t(extra - 6);
        const std::uint32_t length = std::uint32_t(z[end + 12] | z[end + 13] << 8) + std::uint32_t(extra);
        z[end + 12] = std::uint8_t(length), z[end + 13] = std::uint8_t(length >> 8);
        z.insert(z.begin() + std::ptrdiff_t(end), tail.begin(), tail.end());
        return z;
    };
    check(reads(sign(70, true)), "목록의 끝에 서명이 붙은 zip");
    auto cut = sign(24, false);
    cut[cut.size() - 12] = 3;  // 셋이라고 적혔는데 셋째가 잘렸다
    bool half = false;
    try { Pack::fromZip(cut), half = true; } catch (const std::exception&) {}
    check(!half, "목록이 도중에 끝난 zip 은 반만 읽지 않는다");
    bool refused = false;
    try { refused = !Pack::fromZip(make(false, "", "", 3), true)->read("assets/a/b.txt"); } catch (const std::exception&) { refused = true; }
    check(refused, "애드온의 꾸러미는 거짓 크기를 받지 않는다");
}

// JSON 뒤에 붙은 글. 기대하는 답은 진짜 바닐라의 GsonHelper.parse, CuboidModel, ResourceMetadata 와 StrictJsonParser 에 같은 글을 넣어 얻었다 (12/31)
void tails() {
    const auto takes = [](Json (*read)(std::string_view), const std::string& text) { try { return read(text).at("a").integer() == 1; } catch (const JsonError&) { return false; } };
    const auto strict = [](std::string_view text) { return Json::parse(text); };
    for (const char* tail : {"Taking Inventory: Painting", "}", "\n}\n", ",", "{\"a\":2}", " // x"})
        check(takes(Json::first, std::string("{\"a\":1}") + tail) && !takes(strict, std::string("{\"a\":1}") + tail), tail);
    check(takes(Json::first, "{\"a\":1}\n") && takes(strict, "{\"a\":1}\n"), "빈 줄");
    for (const char* wrong : {"", "x {\"a\":1}", "{\"a\":1"}) check(!takes(Json::first, wrong), wrong);
}

// 진짜 바닐라의 TagParser.parseFully 에 같은 글을 넣어 받은 답이다 (26.3 과 26.4 가 같다). nullptr 은 거절
void snbts() {
    static const std::pair<const char*, const char*> kAnswers[] = {
        {R"~({skin:blue})~", R"~({skin:"blue"})~"},
        {R"~({skin: 'blue'})~", R"~({skin:"blue"})~"},
        {R"~({ skin : "blue" , n : 1b , })~", R"~({n:1b,skin:"blue"})~"},
        {R"~({a:true,b:FALSE,c:True})~", R"~({a:1b,b:0b,c:1b})~"},
        {R"~({a:1,b:-2s,c:3L,d:4B,e:5S,f:6l,g:7i})~", R"~({a:1,b:-2s,c:3L,d:4b,e:5s,f:6L,g:7})~"},
        {R"~({a:1.5,b:.5f,c:2.,d:3F,e:4d,f:1e3,g:1E-2f})~", R"~({a:1.5d,b:0.5f,c:2.0d,d:3.0f,e:4.0d,f:1000.0d,g:0.01f})~"},
        {R"~({a:1_000,b:0x1F,c:0b101,d:0b,e:255ub,f:0xFFsb})~", nullptr},
        {R"~({a:300b})~", nullptr},
        {R"~({a:200b})~", nullptr},
        {R"~({a:-128b})~", R"~({a:-128b})~"},
        {R"~({a:01})~", nullptr},
        {R"~({a:5abc})~", nullptr},
        {R"~({a:+7})~", R"~({a:7})~"},
        {R"~({a:[1,2,3]})~", R"~({a:[1,2,3]})~"},
        {R"~({a:[ 1 , 2 , ]})~", R"~({a:[1,2]})~"},
        {R"~({a:[B;1b,2b]})~", R"~({a:[B;1B,2B]})~"},
        {R"~({a:[I; 1, 2]})~", R"~({a:[I;1,2]})~"},
        {R"~({a:[L;1L,2]})~", R"~({a:[L;1L,2L]})~"},
        {R"~({a:[I;1L]})~", nullptr},
        {R"~({a:[B,C]})~", R"~({a:["B","C"]})~"},
        {R"~({a:[Bob]})~", R"~({a:["Bob"]})~"},
        {R"~({a:[]})~", R"~({a:[]})~"},
        {R"~({a:{}})~", R"~({a:{}})~"},
        {R"~({minecraft:x})~", R"~({minecraft:"x"})~"},
        {R"~({'minecraft:x':1})~", R"~({"minecraft:x":1})~"},
        {R"~({a b:1})~", nullptr},
        {R"~({a:b c})~", nullptr},
        {R"~({a:})~", nullptr},
        {R"~({:1})~", nullptr},
        {R"~({a:1}})~", nullptr},
        {R"~({a:1} )~", R"~({a:1})~"},
        {R"~( {a:1})~", R"~({a:1})~"},
        {R"~({a:'it\'s \n \x41 \u00e9 \s|'})~", R"~({a:"it's \n A é  |"})~"},
        {R"~({a:"\q"})~", nullptr},
        {R"~({a-b.c+d_e:x-y.z})~", R"~({a-b.c+d_e:"x-y.z"})~"},
        {R"~({a:minecraft:x})~", nullptr},
        {R"~({a:"x",a:"y"})~", R"~({a:"y"})~"},
        {R"~({a:1)~", nullptr},
        {R"~()~", nullptr},
        {R"~(blue)~", R"~("blue")~"},
        {R"~(3)~", R"~(3)~"},
        {R"~({a:-0x5})~", nullptr},
        {R"~({a:2147483648})~", nullptr},
        {R"~({a:9223372036854775807L})~", R"~({a:9223372036854775807L})~"},
        {R"~({a:NaN})~", R"~({a:"NaN"})~"},
        {R"~({a:1e400})~", nullptr},
        {R"~({a:-})~", nullptr},
        {R"~({a:--1})~", nullptr},
        {R"~({a:1.2.3})~", nullptr},
        {R"~({a:1,,b:2})~", nullptr},
        {"{\ta:\n1}", R"~({a:1})~"},
        {R"~({a:0})~", R"~({a:0})~"},
        {R"~({a:-0})~", R"~({a:0})~"},
        {R"~({a:00})~", nullptr},
        {R"~({a:0.50})~", R"~({a:0.5d})~"},
        {R"~({a:1f})~", R"~({a:1.0f})~"},
        {R"~({a:_1})~", R"~({a:"_1"})~"},
        {R"~({a:1_})~", nullptr},
        {R"~({a:'한글'})~", R"~({a:"한글"})~"},
        {R"~({한글:1})~", nullptr},
    };
    for (const char* ours : {R"~({"":1,"a b":{"":[]}})~", R"~({a:NaNd,b:Infinityf,c:-Infinityd,d:-9223372036854775808L,e:1.0E-4d,f:1.0E10f})~", R"~({a:"\x01\t\n'",b:'"',c:[B;-128B,127B],d:[L;-1L],e:["a",1,{}]})~"})
        if (snbt(parseSnbt(ours)) != ours) throw std::runtime_error(std::string("쓴 것을 되읽음 ") + ours + " -> " + snbt(parseSnbt(ours)));
    for (const auto& [text, want] : kAnswers) {
        std::string got = "!";
        try { got = snbt(parseSnbt(text)); } catch (const std::exception&) {}
        if (got != (want ? want : "!")) throw std::runtime_error(std::string("SNBT ") + text + " -> " + got);
    }
}

void packs() {
    using S = Session;
    check(validHttpUrl("https://example.invalid/a?x=2") && validHttpUrl("http://127.0.0.1:1234/a"), "HTTP(S)");
    check(!validHttpUrl("file:///a.zip") && !validHttpUrl("") && !validHttpUrl("x"), "INVALID_URL");
    const auto a = std::make_shared<Pack>(), b = std::make_shared<Pack>();
    std::vector<Result> replies;
    ServerPacks manager([&](const Uuid& id, S::PackReply r) { replies.emplace_back(id.front(), r); },
        [a, b](S::PackPush& p, const HttpProgress&) -> std::shared_ptr<Pack> {
            if (p.url == "failed") throw std::runtime_error("download");
            if (p.url == "invalid") return {};
            if (p.url == "a" && p.hash == std::string(40, 'f')) return a;
            if (p.url == "b" && p.hash.empty()) return p.hash = std::string(40, 'b'), b;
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
    check(manager.key(Uuid{1}) == std::string(40, 'f') && manager.key(Uuid{2}) == std::string(40, 'b') && manager.key(Uuid{9}).empty(), "the name of the stored file, also when the server gave no hash");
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
    manager.apart = true;  // 다시 보기
    push(5, "failed");
    push(6, "b");
    expect({{5, S::Accepted}, {6, S::Accepted}, {5, S::FailedDownload}});
    manager.apply(load);
    check(loaded == List{b}, "one bad pack does not take the others with it in a recording");
}

void vacuum() {  // DownloadCacheCleaner: 같은 팩의 옛 판부터, 그다음 오래 안 쓴 것부터 지워 스무 개만 남긴다
    namespace fs = std::filesystem;
    const auto root = fs::path("build/server_packs") / ("downloads-" + std::to_string(steady_clock::now().time_since_epoch().count()));
    const auto put = [&](const std::string& name, int age) {  // age: 며칠 전에 썼나
        fs::create_directories((root / name).parent_path()), std::ofstream(root / name) << name;
        fs::last_write_time(root / name, fs::file_time_type::clock::now() - std::chrono::hours(24 * age));
    };
    ServerPacks::vacuum(root);  // 폴더가 없어도 된다
    put("log.json", 99);
    for (int i = 0; i < 4; i++) put("same/" + std::to_string(i), i);  // 팩 하나의 네 판. 0 이 가장 새것
    for (int i = 0; i < 21; i++) put("pack" + std::to_string(i) + "/file", 10 + i);
    ServerPacks::vacuum(root, 25);
    check(fs::exists(root / "same/3"), "nothing to remove at the limit");
    ServerPacks::vacuum(root);
    int left = 0;
    for (const auto& f : fs::recursive_directory_iterator(root)) left += f.is_regular_file();
    check(left == 21 && fs::exists(root / "log.json") && fs::exists(root / "same/0") && !fs::exists(root / "same/1") && !fs::exists(root / "same/3") && fs::exists(root / "pack18/file") &&
          !fs::exists(root / "pack19") && !fs::exists(root / "pack20"), "old packs are removed as in vanilla");
    fs::remove_all(root);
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
    server.icon = Bytes(60000, 7), server.pack = ServerData::Pack::Enabled;  // Base64 로 적으면 글 하나에 들어가지 않는 아이콘
    ServerList large;
    check(server.saveSingle(path) && large.load(path) && large.visible.size() == 1 && large.hidden.front().pack == ServerData::Pack::Enabled && large.hidden.front().icon.empty(), "a large icon does not stop the list from being saved");
    fs::remove(path);
}
}  // namespace

int main() try {
    zips(), tails(), snbts(), packs();
    vacuum();
    servers();
    return std::puts("server packs OK"), 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "verify_server_packs: %s\n", e.what());
    return 1;
}
