// 인스턴스 여러 개: 만들기, 베끼기, 이름 바꾸기, 켜 둔 표시. 임시 폴더에서 해 본다 (지우기는 휴지통에 들어가므로 여기서는 막히는 경우만)
//   verify_instances 임시폴더
#include "../instances.h"

#include <cstdio>
#include <fstream>

using namespace mc;
namespace fs = std::filesystem;

int main(int argc, char** argv) try {
    const fs::path root = fs::absolute(argc > 1 ? argv[1] : "build/instances_check"), base = root / ".minecraft";
    fs::remove_all(root);
    int bad = 0, count = 0;
    const auto check = [&](bool ok, const char* what) { count++, bad += !ok, ok ? 0 : std::printf("틀림: %s\n", what); };
    const auto put = [](const fs::path& p, const std::string& text) { fs::create_directories(p.parent_path()), std::ofstream(p, std::ios::binary) << text; };
    for (const char* f : {"options.txt", "servers.dat", "resourcepacks/pack.zip", "resourcepacks/folder/pack.mcmeta", "assets/objects/a", "versions/26.3/26.3.jar", "bin/data/x.tsv", "accounts.json", "logs/latest.log"}) put(base / f, f);

    Instances all(base, "26.3");
    check(all.list.size() == 1 && all.list[0].first && all.list[0].name == "26.3" && all.list[0].played == 0, "처음에는 exe 옆의 것 하나, 이름은 버전");
    check(all.suggestion() == "26.3 (2)", "새 이름의 기본값");
    std::size_t i = all.create("  ");
    check(all.list[i].name == "26.3 (2)" && all.list[i].home == root / "instances/26.3 (2)/.minecraft" && fs::is_directory(all.list[i].home), "이름을 비우면 기본값, 폴더 이름도 같게");
    check(all.suggestion() == "26.3 (3)", "그다음 기본값");
    check(all.list[all.create("Skyblock")].name == "Skyblock" && all.list[all.create(" skyblock ")].name == "skyblock (2)", "대소문자만 다른 이름도 겹친 것");
    i = all.create("a/b:\"c\\?");
    check(all.list[i].name == "a/b:\"c\\?" && all.list[i].home.parent_path().filename() == "a_b__c__", "폴더에 못 쓰는 글자");
    i = all.create("con.x");
    check(all.list[i].name == "con.x" && all.list[i].home.parent_path().filename() == "_con.x" && fs::exists(all.list[i].home), "윈도우가 못 쓰게 하는 이름");
    const std::string korean = u8"스카이블럭 서버";
    i = all.create(korean);
    check(all.list[i].name == korean && all.list[i].home.parent_path().filename() == fs::u8path(korean), "한글 이름");

    i = all.copy(0, "Copy");
    const fs::path copied = all.list[i].home;
    check(fs::exists(copied / "options.txt") && fs::exists(copied / "servers.dat") && fs::exists(copied / "resourcepacks/folder/pack.mcmeta") && fs::file_size(copied / "resourcepacks/pack.zip") == 22, "설정과 팩을 베낌");
    for (const char* f : {"assets", "versions", "bin", "accounts.json", "logs"}) check(!fs::exists(copied / f), "함께 쓰는 것과 기록은 베끼지 않음");
    put(copied / "assets/mine", "x");
    i = all.copy(all.indexOf(copied), "Copy");
    check(all.list[i].name == "Copy (2)" && fs::exists(all.list[i].home / "assets/mine"), "나머지 인스턴스는 들어 있는 것을 모두");

    all.rename(all.indexOf(copied), "Copy");
    check(all.list[all.indexOf(copied)].name == "Copy", "같은 이름으로 바꾸면 그대로");
    all.rename(all.indexOf(copied), "Renamed");
    check(all.list[all.indexOf(copied)].name == "Renamed" && fs::exists(copied), "이름만 바뀌고 폴더는 그대로");
    all.rename(0, "Main");
    check(all.list[0].name == "Main" && all.list[0].first, "첫 번째 것도 이름을 바꿀 수 있다");
    check(all.suggestion() == "26.3", "비게 된 기본 이름을 다시 쓴다");

    const Image dot{2, 2, std::vector<std::uint8_t>(16, 255)};
    all.dress(all.indexOf(copied), "violet"), all.dress(0, "file", &dot);
    all.rename(all.indexOf(copied), "Renamed");
    all.touch(copied);
    Instances again(base, "26.3");
    check(again.list[again.indexOf(copied)].icon == "violet" && again.list[0].icon == "file" && Image::load(base / "icon.png"), "아이콘이 남는다. 이름을 바꾸거나 켜도");
    put(copied / "instance.json", "{\"name\": \"Renamed\", \"played\": \"1800000000\", \"icon\": \"../../x\"}");
    again.load();
    check(again.list[again.indexOf(copied)].icon.empty(), "이상한 아이콘 이름은 기본으로");
    check(again.list.size() == all.list.size() && again.list[0].name == "Main" && again.list[again.indexOf(copied)].played > 1700000000 && again.list[again.indexOf(copied)].name == "Renamed", "다시 읽어도 그대로");
    bool sorted = true;
    for (std::size_t k = 2; k < again.list.size(); k++) sorted = sorted && _stricmp(again.list[k - 1].name.c_str(), again.list[k].name.c_str()) <= 0;
    check(sorted, "이름 순");

    const auto refused = [&](std::size_t at) {
        try { all.remove(at); } catch (const std::exception&) { return true; }
        return false;
    };
    check(refused(0) && fs::exists(base / "versions/26.3/26.3.jar"), "게임 파일이 든 첫 번째 것은 지우지 않는다");
    auto held = Instances::hold(copied);
    check(held && all.list[all.indexOf(copied)].running() && !Instances::hold(copied), "켜 둔 것은 켜 둔 것으로 보인다");
    check(refused(all.indexOf(copied)) && fs::exists(copied / "options.txt"), "켜 둔 것은 지우지 않는다");
    all.rename(all.indexOf(copied), "While running");
    check(all.list[all.indexOf(copied)].name == "While running", "켜 둔 채로 이름을 바꾼다");
    held.reset();
    check(!all.list[all.indexOf(copied)].running() && !fs::exists(copied / "instance.lock"), "끄면 표시가 사라진다");

    put(root / "instances/Broken/.minecraft/instance.json", "{\"name\": ");
    fs::create_directories(root / "instances/not an instance");
    all.load();
    check(all.indexOf(root / "instances/Broken/.minecraft") < all.list.size() && all.list[all.indexOf(root / "instances/Broken/.minecraft")].name == "Broken" && all.indexOf(root / "instances/not an instance") == all.list.size(), "망가진 이름표는 폴더 이름으로, 다른 폴더는 무시");
    fs::remove_all(root);
    std::printf("%s %d개 중 틀린 것 %d개\n", bad ? "실패" : "통과", count, bad);
    return bad != 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 1;
}
