// 인스턴스 여러 개: 만들기, 베끼기, 이름 바꾸기, 켜 둔 표시. 임시 폴더에서 해 본다 (지우기는 휴지통에 들어가므로 여기서는 막히는 경우만)
//   verify_instances 임시폴더
#include "../addons/addons.h"
#include "../instances.h"

#include <cstdio>
#include <fstream>
#include <iterator>

using namespace mc;
namespace fs = std::filesystem;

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
