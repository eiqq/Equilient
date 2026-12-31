// 설치와 제거: 베끼기, 바로가기, '설치된 앱' 항목. 진짜 자리 대신 임시 폴더와 임시 키에 한다
//   verify_install 임시폴더
#include "../install.h"
#include "../app_name.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

namespace fs = std::filesystem;
using namespace mc::install;
static int bad = 0, count = 0;
static void check(bool ok, const char* what) { count++, bad += !ok, ok ? 0 : std::printf("틀림: %s\n", what); }
static void put(const fs::path& p, const char* s) { fs::create_directories(p.parent_path()), std::ofstream(p, std::ios::binary) << s; }
static std::string get(const fs::path& p) { std::ifstream in(p, std::ios::binary); return {std::istreambuf_iterator<char>(in), {}}; }

int main(int argc, char** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    const fs::path at = fs::absolute(argc > 1 ? argv[1] : "build/install_check");
    fs::remove_all(at);
    const Places to{at / "Programs" / APP_NAME, at / "Desktop/E.lnk", at / "Menu/E.lnk", L"Software\\EquilientCheck"};
    fs::create_directories(at / "Desktop"), fs::create_directories(at / "Menu");
    const auto value = [&](const wchar_t* name) {
        wchar_t text[1024] = L"";
        DWORD size = sizeof text;
        RegGetValueW(HKEY_CURRENT_USER, to.key.c_str(), name, RRF_RT_REG_SZ, nullptr, text, &size);
        return std::wstring(text);
    };
    const fs::path download = at / "Downloads/Equilient (1).exe";
    put(download, "first"), put(download.wstring() + L":Zone.Identifier", "[ZoneTransfer]\r\nZoneId=3");
    const fs::path exe = add(download, to);
    check(exe == to.folder / APP_NAME ".exe" && get(exe) == "first" && get(download) == "first", "베낀다. 받은 파일은 그대로 둔다");
    check(get(exe.wstring() + L":Zone.Identifier").empty(), "설치한 것은 켤 때마다 묻지 않는다");
    check(fs::file_size(to.desktop) > 100 && fs::file_size(to.menu) > 100, "바로가기 둘");
    check(value(L"DisplayName") == L"" APP_NAME && value(L"UninstallString") == L"\"" + exe.wstring() + L"\" --uninstall", "설치된 앱에 나온다");
    const fs::path mine = to.folder / "instances/26.3/.minecraft/options.txt";
    put(mine, "mine"), put(to.folder / "bin/x/data", "x"), put(to.folder / "assets/a", "x"), put(to.folder / ".minecraft/bin/x/data", "x");
    put(download, "second");
    add(download, to);
    check(get(exe) == "second" && get(mine) == "mine", "다시 설치하면 프로그램만 바뀐다");
    add(exe, to);
    check(get(exe) == "second", "설치한 것을 그 자리에 다시 설치해도 된다");
    {
        std::ofstream busy;  // 돌고 있는 exe 처럼 잡아 둔다
        const HANDLE h = CreateFileW(exe.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        bool refused = false;
        put(download, "third");
        try { add(download, to); } catch (const std::exception&) { refused = true; }
        CloseHandle(h);
        check(refused && get(exe) == "second" && !fs::exists(to.folder / APP_NAME ".exe.part"), "켜져 있으면 알리고 그대로 둔다");
    }
    mc::install::remove(to, false);
    check(!fs::exists(exe) && !fs::exists(to.desktop) && !fs::exists(to.menu) && value(L"DisplayName").empty(), "제거하면 프로그램, 바로가기, 항목이 없어진다");
    check(get(mine) == "mine" && !fs::exists(to.folder / "bin") && !fs::exists(to.folder / "assets") && !fs::exists(to.folder / ".minecraft/bin"), "설정은 남고 다시 받을 수 있는 것은 지운다");
    add(download, to), mc::install::remove(to, true);
    check(!fs::exists(to.folder) && get(download) == "third", "모두 지우기를 고르면 폴더째 없어진다");
    {  // 런처를 켜는 중에 하나 더 켰다: 먼저 것이 준비를 마치면, 꺼지지 않아도 뒤의 것이 이어서 한다
        const wchar_t* name = L"Local\\InstallCheckTurn";
        const HANDLE later = CreateMutexW(nullptr, FALSE, name);
        std::atomic<bool> ready = false, leave = false;
        std::thread first([&] { { const Turn mine(name); } for (ready = true; !leave;) Sleep(5); });
        while (!ready) Sleep(5);
        check(WaitForSingleObject(later, 2000) == WAIT_OBJECT_0, "준비를 마치면 차례를 돌려준다");
        ReleaseMutex(later), CloseHandle(later), leave = true, first.join();
    }
    {  // 옛 판의 폴더를 지금 모양으로
        const fs::path root = at / "old", old = root / ".minecraft", now = root / "instances/26.3/.minecraft", extra = root / "instances/Test/.minecraft";
        const char* own[]{"options.txt", "servers.dat", "resourcepacks/a.zip", "screenshots/1.png", "logs/latest.log"};
        const char* shared[]{"accounts.json", "launcher.json", "assets/objects/aa/x", "versions/26.3/26.3.jar", "bin/one/cppclient.ready", "bin/one/data/x.tsv"};
        const auto lay = [&] {
            fs::remove_all(root);
            for (const char* f : own) put(old / f, f), put(extra / f, "extra");
            for (const char* f : shared) put(old / f, f);
            put(old / "instance.json", "{\"name\": \"Main\", \"icon\": \"file\"}"), put(old / "icon.png", "png"), put(extra / "instance.json", "{\"name\": \"Test\"}");
        };
        const auto moved = [&](const fs::path& home) {
            bool ok = !fs::exists(old) && get(home.parent_path() / "instance.json").find("Main") != std::string::npos && get(home.parent_path() / "icon.png") == "png" && !fs::exists(home / "instance.json") && !fs::exists(home / "icon.png");
            for (const char* f : own) ok = ok && get(home / f) == f && get(extra / f) == "extra";
            for (const char* f : shared) ok = ok && get(root / f) == f && !fs::exists(home / f);
            return ok && fs::exists(extra.parent_path() / "instance.json") && !fs::exists(extra / "instance.json") && !fs::exists(home / "bin");
        };
        lay(), migrate(root);
        check(moved(now), "옛 폴더가 지금 모양이 된다. 잃는 것이 없다");
        migrate(root);
        check(moved(now), "두 번 해도 그대로");
        const auto shift = [](const fs::path& from, const fs::path& to) {  // 백신이 방금 만든 파일을 잠깐 붙잡는다
            std::error_code e;
            for (int n = 0; n < 100; n++, Sleep(20)) if (fs::rename(from, to, e); !e) return;
            fs::rename(from, to);
        };
        for (int stop = 0; stop < 7; stop++) {  // 어느 걸음에서 꺼졌든 다음에 이어서 한다. 걸음의 차례는 migrate 와 같다
            lay();
            if (stop > 0) fs::create_directories(now.parent_path());
            if (stop > 1) shift(old, now);
            if (stop > 2) shift(now / "icon.png", now.parent_path() / "icon.png");
            if (stop > 3) shift(now / "instance.json", now.parent_path() / "instance.json");
            if (stop > 4) shift(now / "accounts.json", root / "accounts.json");
            if (stop > 5) for (const char* f : {"launcher.json", "assets", "versions"}) shift(now / f, root / f);
            migrate(root);
            check(moved(now), "도중에 꺼졌던 것을 이어서 한다");
        }
        lay(), put(now / "options.txt", "taken"), migrate(root);
        check(moved(root / "instances/26.3 (2)/.minecraft") && get(now / "options.txt") == "taken", "같은 이름의 인스턴스가 있으면 덮지 않는다");
        lay();
        std::thread late([busy = CreateFileW((old / "logs/latest.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)] { Sleep(700), CloseHandle(busy); });
        migrate(root), late.join();
        check(moved(now), "옛 판이 꺼지기를 기다린다");
        fs::remove_all(root), put(old / "options.txt", "official"), put(old / "versions/26.3/26.3.jar", "jar"), put(root / "accounts.json", "theirs"), migrate(root);
        check(get(old / "options.txt") == "official" && get(old / "versions/26.3/26.3.jar") == "jar" && get(root / "accounts.json") == "theirs" && !fs::exists(root / "instances"), "우리 것이 아닌 .minecraft 는 건드리지 않는다");
        for (const char* sign : {".minecraft/launcher_profiles.json", "instance.cfg", "accounts.json"}) {  // 옛 판을 공식 런처나 MultiMC 의 폴더에서 켠 적이 있다
            lay(), put(root / sign, "theirs"), migrate(root);
            check(get(old / "options.txt") == "options.txt" && fs::exists(old / "bin/one/cppclient.ready") && get(root / sign) == "theirs" && !fs::exists(now) && !fs::exists(root / "bin"), (std::string("옛 판이 함께 쓰던 남의 폴더는 옮기지 않는다: ") + sign).c_str());
        }
        fs::remove_all(root), put(now / "options.txt", "multimc"), put(now / "icon.png", "theirs"), put(now.parent_path() / "instance.cfg", "x"), put(root / "accounts.json", "theirs"), migrate(root);
        check(get(now / "options.txt") == "multimc" && get(now / "icon.png") == "theirs" && get(root / "accounts.json") == "theirs", "MultiMC 의 폴더도 건드리지 않는다");
        // 애드온은 .minecraft 안에 폴더를 만들 수 있다. 우리 파일의 이름을 한 폴더에 속아 인스턴스 밖의 것을 바꾸면 안 된다
        lay(), migrate(root);
        for (const char* f : {"instance.json/a.txt", "icon.png/a.txt", "bin/x/cppclient.ready/a.txt"}) put(now / f, "x");
        fs::remove(root / "launcher.json"), put(now / "launcher.json/a.txt", "x"), migrate(root);
        check(fs::is_regular_file(now.parent_path() / "instance.json") && get(now.parent_path() / "instance.json").find("Main") != std::string::npos && get(now.parent_path() / "icon.png") == "png" && !fs::exists(root / "launcher.json"),
              "이름만 같은 폴더는 인스턴스 밖으로 옮기지 않는다");
    }
    fs::remove_all(at);
    std::printf("%d/%d\n", count - bad, count);
    return bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("verify_install: %s\n", e.what());
    return 1;
}
