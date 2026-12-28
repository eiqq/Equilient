// 설치와 제거: 베끼기, 바로가기, '설치된 앱' 항목. 진짜 자리 대신 임시 폴더와 임시 키에 한다
//   verify_install 임시폴더
#include "../install.h"
#include "../app_name.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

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
    put(to.folder / ".minecraft/options.txt", "mine"), put(to.folder / ".minecraft/bin/x/data", "x"), put(to.folder / ".minecraft/assets/a", "x");
    put(download, "second");
    add(download, to);
    check(get(exe) == "second" && get(to.folder / ".minecraft/options.txt") == "mine", "다시 설치하면 프로그램만 바뀐다");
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
    check(get(to.folder / ".minecraft/options.txt") == "mine" && !fs::exists(to.folder / ".minecraft/bin") && !fs::exists(to.folder / ".minecraft/assets"), "설정은 남고 다시 받을 수 있는 것은 지운다");
    add(download, to), mc::install::remove(to, true);
    check(!fs::exists(to.folder) && get(download) == "third", "모두 지우기를 고르면 폴더째 없어진다");
    fs::remove_all(at);
    std::printf("%d/%d\n", count - bad, count);
    return bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("verify_install: %s\n", e.what());
    return 1;
}
