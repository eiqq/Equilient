// 인스턴스 여러 개: 만들기, 베끼기, 이름 바꾸기, 켜 둔 표시. 임시 폴더에서 해 본다 (지우기는 휴지통에 들어가므로 여기서는 막히는 경우만)
//   verify_instances 임시폴더
#include "../addons/addons.h"
#include "../instance_zip.h"
#include "../version.h"

#include <chrono>
#include <cstdio>
#include <functional>
#include <thread>
#include <fstream>
#include <iterator>

using namespace mc;
namespace fs = std::filesystem;

// 남이 준 zip 을 흉내 낸다. 이름과 내용을 그대로 담고, 고치고 싶은 것은 change 가 고친다
struct Made { std::string name, data; int method = 0; std::uint32_t size = 0; bool lie = false; };
static std::string zipOf(const std::vector<Made>& files, int flags = 0x800) {
    std::string out, list;
    const auto u = [](std::string& to, std::uint64_t v, int n) { for (int i = 0; i < n; i++) to += char(v >> 8 * i); };
    const auto crc = [](const std::string& s) {
        std::uint32_t c = ~0u;
        for (const char b : s) { c ^= std::uint8_t(b); for (int k = 0; k < 8; k++) c = c >> 1 ^ (c & 1 ? 0xedb88320u : 0); }
        return ~c;
    };
    for (const Made& f : files) {
        std::string body = f.data;
        if (f.method == 8) { const auto packed = deflateRaw(reinterpret_cast<const std::uint8_t*>(f.data.data()), f.data.size()); body.assign(packed.begin(), packed.end()); }
        const std::uint32_t size = f.size ? f.size : std::uint32_t(f.data.size()), at = std::uint32_t(out.size()), sum = crc(f.data) + f.lie;
        u(out, 0x04034b50, 4), u(out, 20, 2), u(out, flags, 2), u(out, f.method, 2), u(out, 0, 4), u(out, sum, 4), u(out, body.size(), 4), u(out, size, 4), u(out, f.name.size(), 2), u(out, 0, 2), out += f.name + body;
        u(list, 0x02014b50, 4), u(list, 20, 2), u(list, 20, 2), u(list, flags, 2), u(list, f.method, 2), u(list, 0, 4), u(list, sum, 4), u(list, body.size(), 4), u(list, size, 4), u(list, f.name.size(), 2), u(list, 0, 2), u(list, 0, 2), u(list, 0, 2), u(list, 0, 2), u(list, 0, 4), u(list, at, 4), list += f.name;
    }
    const std::size_t from = out.size();
    out += list, u(out, 0x06054b50, 4), u(out, 0, 4), u(out, files.size(), 2), u(out, files.size(), 2), u(out, list.size(), 4), u(out, from, 4), u(out, 0, 2);
    return out;
}

int main(int argc, char** argv) try {
    const fs::path root = fs::absolute(argc > 1 ? argv[1] : "build/instances_check"), at = root / "instances", base = at / "26.3/.minecraft";
    fs::remove_all(root);
    int bad = 0, count = 0;
    const auto check = [&](bool ok, const char* what) { count++, bad += !ok, ok ? 0 : std::printf("틀림: %s\n", what); };
    const auto put = [](const fs::path& p, const std::string& text) { fs::create_directories(p.parent_path()), std::ofstream(p, std::ios::binary) << text; };

    Instances all(at, "26.3");
    check(all.list.size() == 1 && all.list[0].home == base && all.list[0].name == "26.3" && all.list[0].played == 0 && fs::is_directory(base), "하나도 없으면 하나를 만든다. 이름은 버전");
    for (const char* f : {"options.txt", "servers.dat", "resourcepacks/pack.zip", "resourcepacks/folder/pack.mcmeta", "logs/latest.log"}) put(base / f, f);
    check(all.fresh("26.3") == "26.3 (2)", "새 이름의 기본값");
    std::size_t i = all.create("  ", "26.3");
    check(all.list[i].name == "26.3 (2)" && all.list[i].home == at / "26.3 (2)/.minecraft" && fs::is_directory(all.list[i].home), "이름을 비우면 기본값, 폴더 이름도 같게");
    check(!fs::exists(all.list[i].home / "instance.json") && fs::exists(at / "26.3 (2)/instance.json"), "이름표는 .minecraft 밖에");
    check(all.fresh("26.3") == "26.3 (3)", "그다음 기본값");
    check(all.list[all.create("Skyblock", "26.3")].name == "Skyblock" && all.list[all.create(" skyblock ", "26.3")].name == "skyblock (2)", "대소문자만 다른 이름도 겹친 것");
    i = all.create("a/b:\"c\\?", "26.3");
    check(all.list[i].name == "a/b:\"c\\?" && all.list[i].home.parent_path().filename() == "a_b__c__", "폴더에 못 쓰는 글자");
    i = all.create("~Equilient-Incoming", "26.3");
    check(i < all.list.size() && all.list[i].home.parent_path().filename() == "_~Equilient-Incoming" && all.list[i].home.parent_path() != all.incoming(), "받은 것을 푸는 자리의 이름은 쓰지 않는다");
    i = all.create("con.x", "26.3");
    check(all.list[i].name == "con.x" && all.list[i].home.parent_path().filename() == "_con.x" && fs::exists(all.list[i].home), "윈도우가 못 쓰게 하는 이름");
    const std::string hangul = u8"스카이블럭 서버";
    i = all.create(hangul, "26.3");
    check(all.list[i].name == hangul && all.list[i].home.parent_path().filename() == fs::u8path(hangul), "한글 이름");

    all.dress(all.indexOf(base), "file", std::make_unique<Image>(Image{2, 2, std::vector<std::uint8_t>(16, 255)}).get());
    i = all.copy(all.indexOf(base), "Copy");
    const fs::path copied = all.list[i].home;
    check(fs::exists(copied / "options.txt") && fs::exists(copied / "servers.dat") && fs::exists(copied / "resourcepacks/folder/pack.mcmeta") && fs::file_size(copied / "resourcepacks/pack.zip") == 22 && fs::exists(copied.parent_path() / "icon.png"), "설정과 팩과 아이콘을 베낌");
    check(!fs::exists(copied / "logs"), "기록은 베끼지 않음");
    put(copied / "assets/mine", "x");
    i = all.copy(all.indexOf(copied), "Copy");
    check(all.list[i].name == "Copy (2)" && fs::exists(all.list[i].home / "assets/mine"), "들어 있는 것을 모두");

    all.rename(all.indexOf(copied), "Copy");
    check(all.list[all.indexOf(copied)].name == "Copy", "같은 이름으로 바꾸면 그대로");
    all.rename(all.indexOf(copied), "Renamed");
    check(all.list[all.indexOf(copied)].name == "Renamed" && fs::exists(copied), "이름만 바뀌고 폴더는 그대로");
    all.rename(all.indexOf(base), "Main");
    check(all.list[all.indexOf(base)].name == "Main", "처음 것도 이름을 바꿀 수 있다");
    check(all.fresh("26.3") == "26.3", "비게 된 기본 이름을 다시 쓴다");

    const Image dot{2, 2, std::vector<std::uint8_t>(16, 255)};
    all.dress(all.indexOf(copied), "violet"), all.dress(all.indexOf(base), "file", &dot);
    all.rename(all.indexOf(copied), "Renamed");
    all.touch(copied);
    Instances again(at, "26.3");
    check(again.latest().home == copied, "마지막으로 켠 것");
    check(again.list[again.indexOf(copied)].icon == "violet" && again.list[again.indexOf(base)].icon == "file" && Image::load(base.parent_path() / "icon.png"), "아이콘이 남는다. 이름을 바꾸거나 켜도");
    put(copied.parent_path() / "instance.json", "{\"name\": \"Renamed\", \"played\": \"1800000000\", \"icon\": \"../../x\"}");
    again.load();
    check(again.list[again.indexOf(copied)].icon.empty(), "이상한 아이콘 이름은 기본으로");
    check(again.list.size() == all.list.size() && again.list[again.indexOf(base)].name == "Main" && again.list[again.indexOf(copied)].played > 1700000000 && again.list[again.indexOf(copied)].name == "Renamed", "다시 읽어도 그대로");
    bool sorted = true;
    for (std::size_t k = 1; k < again.list.size(); k++) sorted = sorted && _stricmp(again.list[k - 1].name.c_str(), again.list[k].name.c_str()) <= 0;
    check(sorted, "이름 순");

    check(all.list[all.indexOf(copied)].addons.empty(), "애드온은 처음에 모두 꺼져 있다");
    std::set<std::string> every;
    for (const addons::Addon* a : addons::all()) every.insert(a->id);
    all.equip(all.indexOf(copied), every, "26.4");
    check(every.size() >= 1 && Instances::at(copied).addons == every && Instances::at(copied).version == "26.4", "인스턴스마다 켠다. 버전도 바꾼다");
    check(again.list[again.indexOf(copied)].version == "26.3" && Instances::at(base).version == "26.3", "버전이 적히지 않은 것은 26.3");
    i = all.copy(all.indexOf(copied), "Same");
    check(all.list[i].version == "26.4", "복사본은 버전도 같다");
    all.equip(i, {}, "26.4", {}, {2560, 1440});
    check(Instances::at(all.list[i].home).size == std::pair{2560, 1440} && Instances::at(copied).size == std::pair{0, 0} && all.list[all.copy(i, "Wide")].size == std::pair{2560, 1440}, "창의 크기를 적는다. 복사본도 같다");
    put(all.list[i].home.parent_path() / "instance.json", "{\"name\": \"Same\", \"version\": \"26.4\", \"size\": \"9x9\"}");
    check(Instances::at(all.list[i].home).size == std::pair{0, 0}, "이상한 크기는 자동으로");
    check(all.latest().version == "26.3" && Instances(at, "26.4").latest().home == copied, "버전마다 마지막으로 켠 것");
    {
        Instances next(at, "26.4.1");
        const Instance made = next.latest();
        check(made.name == "26.4.1" && made.version == "26.4.1" && fs::is_directory(made.home) && next.list[next.create("", "26.4")].name == "26.4", "그 버전의 것이 없으면 만든다. 이름이 비었으면 버전");
    }
    all.load(), all.equip(all.indexOf(copied), {}, "26.3"), all.load();
    check(all.list[all.indexOf(copied)].addons.empty() && Instances::at(copied).name == "Renamed", "다시 끈다");
    {  // 줌과 긴 채팅이 옵션이던 때부터 쓰던 인스턴스
        put(copied.parent_path() / "instance.json", "{\"name\": \"Renamed\", \"version\": \"26.3\", \"addons\": [\"gcb\"]}"), put(copied / "options.txt", "equilient.moreChatHistory:true\nkey_key.equilient.zoom:key.keyboard.c\n");
        check(Instances::at(copied).addons == std::set<std::string>{"chat-history", "gcb", "zoom-key"}, "쓰던 줌과 긴 채팅은 켜진 채로 온다");
        all.load(), all.equip(all.indexOf(copied), {"gcb", "chronobreak"}, "26.3");
        check(Instances::at(copied).addons == std::set<std::string>{"chronobreak", "gcb"}, "한 번 정한 다음에는 끈 그대로다");
        put(copied.parent_path() / "instance.json", "{\"name\": \"Renamed\", \"version\": \"26.3\", \"addons\": []}"), put(copied / "options.txt", "lang:en_us\n");
        check(Instances::at(copied).addons.empty(), "쓰지 않던 사람의 것은 꺼져 있다"), all.load();
    }
    const auto refused = [&](std::size_t at) {
        try { all.remove(at); } catch (const std::exception&) { return true; }
        return false;
    };
    auto held = Instances::hold(copied);
    auto second = Instances::hold(copied.wstring() + L"\\");  // 창 둘. 폴더를 조금 다르게 적어도 같은 것이다
    check(held && second && all.list[all.indexOf(copied)].running() && !all.list[all.indexOf(base)].running(), "켜 둔 것은 켜 둔 것으로 보인다");
    check(refused(all.indexOf(copied)) && fs::exists(copied / "options.txt"), "켜 둔 것은 지우지 않는다");
    all.rename(all.indexOf(copied), "While running");
    check(all.list[all.indexOf(copied)].name == "While running", "켜 둔 채로 이름을 바꾼다");
    held.reset();
    check(all.list[all.indexOf(copied)].running(), "창 하나를 꺼도 다른 하나가 켜져 있다");
    second.reset();
    check(!all.list[all.indexOf(copied)].running(), "다 끄면 표시가 사라진다");

    put(at / "Broken/instance.json", "{\"name\": "), fs::create_directories(at / "Broken/.minecraft"), put(at / "26.3 MultiMC/.minecraft/options.txt", "x"), put(at / "26.3 MultiMC/instance.cfg", "x");
    fs::create_directories(root / "instances/not an instance");
    all.load();
    check(all.indexOf(root / "instances/Broken/.minecraft") < all.list.size() && all.list[all.indexOf(root / "instances/Broken/.minecraft")].name == "Broken" && all.indexOf(root / "instances/not an instance") == all.list.size(), "망가진 이름표는 폴더 이름으로, 다른 폴더는 무시");
    check(all.indexOf(at / "26.3 MultiMC/.minecraft") < all.list.size(), "MultiMC 의 인스턴스 폴더를 넣으면 그대로 보인다");
    {  // 플레이 시간
        const fs::path home = all.list[all.create("Timed", "26.3")].home, file = home.parent_path() / "playtime.txt";
        const auto read = [&] { return Instances::spent(home); };
        {
            PlayTime t(home);
            for (int s = 0; s <= 100; s++) t.tick(false, s);
            check(read() == 0 && !fs::exists(file), "타이틀에 있는 시간은 세지 않는다");
            for (int s = 100; s <= 190; s++) t.tick(true, s);
            check(read() == 0, "노는 동안에는 가끔만 적는다");
            t.tick(false, 191);
            check(read() == 90, "나오면 적는다");
            t.tick(true, 5000), t.tick(false, 5001);
            check(read() == 95, "PC 가 잠들었던 동안은 세지 않는다 (한 번에 5초까지)");
            for (int s = 5001; s <= 5310; s++) t.tick(true, s);
            check(read() > 300, "노는 동안 5분마다 적는다");
            const auto elsewhere = [&] {  // 같은 인스턴스를 켠 다른 창에서 400초
                std::thread([&] {
                    PlayTime other(home);
                    for (int s = 0; s <= 400; s++) other.tick(true, s);
                }).join();
            };
            const auto before = read();
            elsewhere(), check(read() == before, "두 창에서 함께 놀면 하나만 센다");
            t.tick(false, 5311);
            const auto rested = read();
            elsewhere(), check(read() == rested + 400, "먼저 켠 창이 타이틀에서 쉬면 다른 창이 센다");
            t.tick(true, 5312), t.tick(true, 5314);
        }
        check(read() == 95 + 309 + 400 + 3, "끌 때 남은 것을 적는다");
        all.load();
        check(all.list[all.indexOf(home)].spent == 807 && all.list[all.copy(all.indexOf(home), "Timed copy")].spent == 0, "목록에 보인다. 복사본은 0부터");
        put(file, "junk"), check(read() == 0, "깨진 숫자는 0"), put(file, "-5"), check(read() == 0, "음수는 0");
        korean = false;
        check(Instances::hours(59).empty() && Instances::hours(60) == "1m" && Instances::hours(3600 * 125 + 17 * 60 + 5) == "125h 17m", "시간을 적는 모양");
        PlayTime none(root / "nowhere/.minecraft");
        none.tick(true, 0), none.tick(true, 4), none.tick(false, 5);
        check(!fs::exists(root / "nowhere"), "인스턴스가 아니면 적지 않는다");
    }
    {  // zip 으로 내보내고 가져오기
        using namespace instance_zip;
        check(safe("resourcepacks/a b.zip") && safe(u8"resourcepacks/한글.zip") && safe("resourcepacks/common/come.png"), "보통 이름");
        for (const char* bad_ : {"", "../x", "a/../b", "a//b", "/a", "a/", "C:/x", "a:b", "a\\b", "con", "x/NUL.txt", "a/com1.png", "a/lpt9", "a.", "a ", "a/b./c", "x.exe", "x.LNK", "a/desktop.ini", "x.url", "a\nb", "a/con .txt", "\xff\xfe", "x.{20D04FE0-3AEA-1069-A2D8-08002B30309D}/a.txt", "a.py", "a.iso"}) check(!safe(bad_), (std::string("풀면 안 되는 이름: ") + bad_).c_str());
        std::string deep = "x";
        for (int k = 0; k < 70; k++) deep = "1/" + deep;
        check(!safe(deep) && safe(deep.substr(20)), "끝없이 깊은 폴더");
        for (const char* never : {"command_history.txt", "recent-servers.txt", "profilekeys/x.json", "webcache2/a", "logs/latest.log", "crash-reports/a.txt", "downloads/a", "replays/a.eqr", "debug/a", "mods/a.jar", "saves/w/level.dat", "config/other.json", "addons-data/kit.secrets.json", "ADDONS-DATA/Kit.Secrets.JSON", "addons-data/kit.secrets.json.new", "addons/kit/.git/config", "screenshots/a.txt", "usercache.json", "equilient_window.txt"})
            check(partOf(never) == 0, (std::string("담지 않는 것: ") + never).c_str());

        const fs::path home = all.list[all.create("Packed", "26.3")].home, zip = root / "packed.zip", into = all.incoming();
        for (const char* f : {"servers.dat", "shaders.txt", "hotbar.nbt", "config/imgur-preview.json", "resourcepacks/a.zip", u8"resourcepacks/폴더/pack.mcmeta", "shaders/s/shader.json", "addons/thing.eqa", "addons/kit/addon.json", "schematics/house.litematic", "addons-data/kit.json", "addons-data/kit/log.txt", "screenshots/1.png",
                              "command_history.txt", "profilekeys/me.json", "logs/latest.log", "addons-data/kit.secrets.json", "webcache2/cookie", "replays/r.eqr", "recent-servers.txt"}) put(home / fs::u8path(f), std::string("<") + f + ">");
        put(home / "options.txt", "fov:0.5\r\nlastServer:secret.example.com\r\nlang:ko_kr\r\n"), put(home / "addons/kit/addon.json", "{\"api\": 1, \"id\": \"kit\", \"name\": \"Kit\"}"), put(home / "addons/kit/main.lua", "");
        put(home / "resourcepacks/empty.txt", ""), put(home / "resourcepacks/big.bin", std::string(3'000'000, 'x'));
        all.dress(all.indexOf(home), "file", &dot), all.equip(all.indexOf(home), {}, "26.3", {}, {1280, 720});
        const unsigned usual = Settings | Servers | Packs | Addons;
        Job job;
        pack(all.list[all.indexOf(home)], usual, zip, job);
        const auto halves = [&] { int n = 0; for (const auto& e : fs::directory_iterator(root)) n += e.path().extension() == ".part"; return n; };
        check(job.progress == 1.f && !halves() && weigh(home).at(Packs) > 3'000'000, "다 적으면 파일이 생긴다");
        const auto text = [](const fs::path& p) { std::ifstream in(p, std::ios::binary); return std::string(std::istreambuf_iterator<char>(in), {}); };
        const std::string raw = text(zip);
        for (const char* secret : {"<command_history.txt>", "<profilekeys/me.json>", "<logs/latest.log>", "secrets.json", "<webcache2/cookie>", "<replays/r.eqr>", "<recent-servers.txt>", "<addons-data/kit.json>", "<screenshots/1.png>"}) check(raw.find(secret) == raw.npos, (std::string("담기지 않는다: ") + secret).c_str());

        Taken got = unpack(zip, into, job);
        check(got.name.empty() && got.mods == 0 && !got.icon.empty() && fs::exists(into / ".minecraft/options.txt"), "다시 푼다");
        check(Instances(at, "26.3").indexOf(into / ".minecraft") == Instances(at, "26.3").list.size(), "푸는 중인 것은 목록에 보이지 않는다");
        const auto icon = Image::decode(got.icon.data(), got.icon.size());
        int left = -1;
        const std::size_t n = all.adopt(into, got.name, got.version, icon ? &*icon : nullptr, &left);
        const Instance back = all.list[n];
        check(back.name == "Packed (2)" && back.version == "26.3" && back.icon == "file" && back.size == std::pair{0, 0} && back.played == 0 && back.spent == 0 && !fs::exists(into), "이름표까지 돌아온다. 이름이 겹치면 (2)");
        check(back.off == std::set<std::string>{"kit"} && left == 1 && !fs::exists(back.home / "addons/thing.eqa") && fs::exists(home / "addons/thing.eqa"), "받은 애드온은 꺼져 있다. 깨져서 누구인지 모르는 것은 두지 않는다");
        bool same = true;
        for (const char* f : {"options.txt", "servers.dat", "shaders.txt", "hotbar.nbt", "config/imgur-preview.json", "resourcepacks/a.zip", u8"resourcepacks/폴더/pack.mcmeta", "resourcepacks/empty.txt", "resourcepacks/big.bin", "shaders/s/shader.json", "addons/kit/main.lua", "schematics/house.litematic"}) same = same && fs::exists(back.home / fs::u8path(f)) && text(back.home / fs::u8path(f)) == text(home / fs::u8path(f));
        check(same, "담은 것은 그대로다");
        pack(all.list[all.indexOf(home)], Settings | Saved | Pictures, zip, job), unpack(zip, into, job);
        check(text(into / ".minecraft/options.txt") == "fov:0.5\r\nlang:ko_kr\r\n" && fs::exists(into / ".minecraft/addons-data/kit.json") && fs::exists(into / ".minecraft/screenshots/1.png") && !fs::exists(into / ".minecraft/servers.dat") && !fs::exists(into / ".minecraft/addons-data/kit.secrets.json"), "서버 목록을 빼면 마지막 주소도 빠진다. 비밀 설정은 늘 빠진다");
        fs::remove_all(into);
        const fs::path bare = at / "Bare/.minecraft";  // 이름표가 없는 폴더
        fs::create_directories(bare), all.load();
        pack(all.list[all.indexOf(bare)], usual, zip, job), got = unpack(zip, into, job);
        check(all.list[all.adopt(into, got.name, got.version, nullptr)].name == "Bare (2)", "이름표도 파일도 없는 것도 그대로 돌아온다");

        const auto refuses = [&](const std::string& data) {
            put(zip, data);
            try { unpack(zip, into, job); } catch (const std::exception&) { return !fs::exists(into); }
            return fs::remove_all(into), false;
        };
        put(zip, zipOf({{"instance.json", "{\"name\": \"Later\", \"version\": \"99.1\"}"}, {"LongName/a/b/minecraft/x", "x"}}));
        got = unpack(zip, into, job);
        put(root / "odd.zip", zipOf({{"instance.json", "{\"version\": \"click here to win\"}"}}));
        check(unpack(root / "odd.zip", root / "odd", job).version.empty(), "버전 자리에 적은 딴 글은 보이지 않는다");
        check(got.version == "99.1" && all.list[all.adopt(into, got.name, got.version, nullptr)].version == kVersions[0], "모르는 버전이라고 알려 줄 수 있게");
        put(zip, zipOf({{"x/.minecraft/config/instance.json", "{}"}, {"x/.minecraft/options.txt", "x"}}));
        got = unpack(zip, into, job);
        check(got.name.empty() && fs::exists(into / ".minecraft/options.txt"), "이름표 없이 폴더째 묶은 것"), fs::remove_all(into);
        put(zip, zipOf({{"Trip/old/instance.json", "{\"name\": \"Old\"}"}, {"Trip/.minecraft/options.txt", "x"}})), unpack(zip, into, job);
        check(fs::exists(into / ".minecraft/options.txt") && !fs::exists(into / "instance.json"), "게임 폴더 옆에 없는 이름표는 보지 않는다"), fs::remove_all(into);
        put(zip, zipOf({{"Trip/.minecraft/options.txt", "outer"}, {"Trip/.minecraft/config/instance.json", "{}"}, {"Trip/.minecraft/config/minecraft/options.txt", "inner"}})), unpack(zip, into, job);
        check(text(into / ".minecraft/options.txt") == "outer", "게임 폴더 안의 이름표에 속지 않는다"), fs::remove_all(into);
        put(zip, zipOf({{"minecraft/instance.cfg", "name=Inner\n"}, {"minecraft/minecraft/options.txt", "x"}})), got = unpack(zip, into, job);
        check(got.name == "Inner" && fs::exists(into / ".minecraft/options.txt"), "바깥 폴더의 이름도 minecraft"), fs::remove_all(into);
        put(zip, zipOf({{"Trip/minecraft/options.txt", "x"}, {"Trip/minecraft/config/instance.cfg", "name=Inner\n"}}));
        bool refused = false;
        try { unpack(zip, into, job); } catch (const std::exception&) { refused = true; }
        check(refused && !fs::exists(into), "게임 폴더 안의 설정 파일을 이름표로 알고 빈 인스턴스를 만들지 않는다"), fs::remove_all(into);
        put(zip, zipOf({{"myminecraft/instance.cfg", "name=Mine\n"}, {"myminecraft/minecraft/options.txt", "x"}})), got = unpack(zip, into, job);
        check(got.name == "Mine" && fs::exists(into / ".minecraft/options.txt"), "이름에 minecraft 가 든 폴더"), fs::remove_all(into);
        const std::string label = "{\"name\": \"Gift\", \"version\": \"26.4\", \"icon\": \"mint\"}";
        check(refuses("not a zip") && refuses("") && refuses(zipOf({{"assets/minecraft/textures/a.png", "x"}, {"pack.mcmeta", "{}"}})) && refuses(zipOf({{"modrinth.index.json", "{}"}, {".minecraft/options.txt", "x"}})) && refuses(zipOf({{"manifest.json", "{}"}})), "인스턴스가 아닌 것과 모드팩");
        check(refuses(zipOf({{"instance.json", label}, {".minecraft/options.txt", "x", 0, 0, true}})), "CRC 가 다르면 그만둔다");
        check(refuses(zipOf({{"instance.json", label}, {".minecraft/resourcepacks/a", "x", 0, 99}})) && refuses(zipOf({{"instance.json", label}, {".minecraft/resourcepacks/a", "xxxxxxxx", 8, 900'000'000}})) && refuses(zipOf({{"instance.json", label}, {".minecraft/resourcepacks/a", "x", 9}})), "거짓 크기와 모르는 압축");
        check(refuses(zipOf({{"instance.json", label}, {".minecraft/options.txt", "x"}}, 0x801)), "암호");
        check(refuses(zipOf({{"instance.json", label}, {".minecraft/options.txt", "x"}}).substr(0, 90)), "잘린 파일");
        check(refuses(zipOf({{"instance.json", label}, {".minecraft/addons/a", "x"}, {".minecraft/addons/a/b", "x"}})), "파일과 폴더의 이름이 겹친다");

        put(zip, zipOf({{"instance.json", label}, {".minecraft/options.txt", std::string(5000, 'y'), 8}, {".minecraft/../../evil.txt", "x"}, {".minecraft/resourcepacks/../../../evil.txt", "x"}, {".minecraft/resourcepacks\\..\\evil.txt", "x"}, {"../evil.txt", "x"}, {".minecraft/resourcepacks/C:evil.txt", "x"},
                        {".minecraft/resourcepacks/run.exe", "x"}, {".minecraft/resourcepacks/go.lnk", "x"}, {".minecraft/profilekeys/a.json", "x"}, {".minecraft/resourcepacks/ok\\inner.txt", "x"}, {"playtime.txt", "999999"}}));
        got = unpack(zip, into, job);
        int files = 0;
        for (const auto& e : fs::recursive_directory_iterator(into)) files += e.is_regular_file();
        check(files == 3 && text(into / ".minecraft/options.txt") == std::string(5000, 'y') && fs::exists(into / ".minecraft/resourcepacks/ok/inner.txt") && !fs::exists(root / "evil.txt") && !fs::exists(at / "evil.txt") && !fs::exists(root.parent_path() / "evil.txt"), "밖을 가리키는 것과 실행 파일은 풀지 않는다");
        put(into / ".minecraft/addons/kit-1.2/addon.json", "{\"api\": 99, \"id\": \"later\", \"name\": \"Later\"}");  // 이 판이 아직 모르는 애드온
        for (int k = 0; k < 300; k++) put(into / ".minecraft/addons" / ("many" + std::to_string(k)) / "addon.json", "{\"api\": 1, \"id\": \"many" + std::to_string(k) + "\", \"name\": \"x\"}"), put(into / ".minecraft/addons" / ("many" + std::to_string(k)) / "main.lua", "");
        const Instance gift = all.list[all.adopt(into, got.name, got.version, nullptr)];
        check(gift.name == "Gift" && gift.version == "26.4" && gift.icon == "mint" && gift.spent == 0, "받은 이름표");
        bool dark = gift.off.count("later") != 0;
        int there = 0;
        for (const auto& e : fs::directory_iterator(gift.home / "addons")) there++, (void)e;
        for (const auto& p : addons::packages(gift.home / "addons", "26.4")) dark = dark && gift.off.count(p->addon.id);
        check(dark && there == int(gift.off.size()) && there < 300, "새 판을 기다리는 것도, 너무 많아 읽지 않은 것도 나중에 저절로 켜지지 않는다");

        put(zip, zipOf({{"Pack/instance.cfg", "[General]\r\nConfigVersion=1.2\r\niconKey=cool\r\nname=\"Sky Block\"\r\n"}, {"Pack/mmc-pack.json", "{\"components\": [{\"uid\": \"org.lwjgl3\", \"version\": \"3\"}, {\"uid\": \"net.minecraft\", \"version\": \"26.4\"}]}"}, {"Pack/cool.png", "nope"},
                        {"Pack/minecraft/options.txt", "x"}, {"Pack/minecraft/mods/a.jar", "x"}, {"Pack/minecraft/mods/b.JAR", "x"}, {"Pack/minecraft/config/mod.json", "x"}, {"Pack/minecraft/shaderpacks/i.zip", "x"}, {"Pack/minecraft/saves/w/level.dat", "x"}, {"Pack/minecraft/resourcepacks/p/assets/minecraft/x", "x"}}));
        got = unpack(zip, into, job);
        check(got.name == "Sky Block" && got.version == "26.4" && got.mods == 2 && got.icon.size() == 4, "프리즘과 MultiMC 의 이름표");
        check(fs::exists(into / ".minecraft/resourcepacks/p/assets/minecraft/x") && !fs::exists(into / ".minecraft/mods") && !fs::exists(into / ".minecraft/config") && !fs::exists(into / ".minecraft/shaderpacks") && !fs::exists(into / ".minecraft/saves"), "모드와 월드는 두고 온다");
        const Instance sky = all.list[all.adopt(into, got.name, "1.21.4", &dot)];
        check(sky.name == "Sky Block" && sky.version == kVersions[0] && sky.icon == "file", "모르는 버전은 맨 새것으로");

        put(zip, zipOf({{"instance.json", label}, {".minecraft/options.txt", "x"}}));
        job.stop = true;
        bool stopped = false;
        try { unpack(zip, into, job); } catch (const Stopped&) { stopped = !fs::exists(into); }
        try { pack(all.list[all.indexOf(home)], usual, root / "stopped.zip", job), stopped = false; } catch (const Stopped&) { stopped = stopped && !fs::exists(root / "stopped.zip") && !halves(); }
        check(stopped, "그만두면 아무것도 남기지 않는다");
    }
    const fs::path one = root / "alone";
    Instances alone(one, "26.3");
    bool kept = false;
    try { alone.remove(0); } catch (const std::exception&) { kept = true; }
    check(kept && fs::exists(alone.list[0].home), "마지막 하나는 지우지 않는다");
    fs::remove_all(root);
    std::printf("%s %d개 중 틀린 것 %d개\n", bad ? "실패" : "통과", count, bad);
    return bad != 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 1;
}
