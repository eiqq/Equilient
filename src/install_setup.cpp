// 처음 켠 exe 가 스스로 설치한다 (디스코드나 커스포지처럼). 이 사용자만의 프로그램 폴더라 관리자 권한이 필요 없다
#include "install.h"
#include "app_name.h"
#include "pack.h"
#include "words.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <system_error>

#pragma comment(lib, "advapi32")

namespace fs = std::filesystem;

namespace mc::install {
namespace {

fs::path known(const KNOWNFOLDERID& id) {
    wchar_t* path = nullptr;
    const HRESULT r = SHGetKnownFolderPath(id, 0, nullptr, &path);
    const fs::path out = SUCCEEDED(r) ? fs::path(path) : fs::path();
    CoTaskMemFree(path);
    if (out.empty()) throw std::runtime_error("Windows did not say where programs go");
    return out;
}

void shortcut(const fs::path& to, const fs::path& exe) {
    const HRESULT opened = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellLinkW* shell = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell)))) {
        shell->SetPath(exe.c_str()), shell->SetWorkingDirectory(exe.parent_path().c_str());
        IPersistFile* file = nullptr;
        if (SUCCEEDED(shell->QueryInterface(IID_PPV_ARGS(&file)))) file->Save(to.c_str(), TRUE), file->Release();
        shell->Release();
    }
    if (SUCCEEDED(opened)) CoUninitialize();
}

bool bundled(const fs::path& exe) {  // 개발 판이 아니라 나눠 주는 판
    try {
        return Pack::open(exe)->read("bundle.txt").has_value();
    } catch (const std::exception&) {
        return false;
    }
}

bool same(const fs::path& a, const fs::path& b) {
    std::error_code e;
    return fs::equivalent(a, b, e) && !e;
}

int ask(const wchar_t* title, const wchar_t* text, const wchar_t* yes, const wchar_t* other, const wchar_t* extra, BOOL* checked) {  // 1 예, 2 다른 것, 0 그만두기
    const TASKDIALOG_BUTTON buttons[] = {{101, yes}, {102, other}};
    TASKDIALOGCONFIG c{sizeof c};
    c.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_USE_HICON_MAIN;
    c.hMainIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    c.pszWindowTitle = L"" APP_NAME, c.pszMainInstruction = title, c.pszContent = text;
    c.pButtons = buttons, c.cButtons = other ? 2 : 1, c.nDefaultButton = 101;
    if (extra && *checked) c.dwFlags |= TDF_VERIFICATION_FLAG_CHECKED;
    c.pszVerificationText = extra, c.cxWidth = 250;  // 체크할 글이 길어도 단추를 밀어내지 않게
    int pressed = 0;
    TaskDialogIndirect(&c, &pressed, nullptr, checked);
    return pressed == 101 ? 1 : pressed == 102 ? 2 : 0;
}

}  // namespace

Places Places::usual() {
    if (wchar_t test[MAX_PATH]; const DWORD n = GetEnvironmentVariableW(L"EQUILIENT_PLACES", test, MAX_PATH)) {  // 시험: 진짜 자리를 건드리지 않는다
        const fs::path at(std::wstring(test, n));
        return {at / "Programs" / APP_NAME, at / APP_NAME ".lnk", at / "Menu.lnk", L"Software\\EquilientTest"};
    }
    return {known(FOLDERID_UserProgramFiles) / APP_NAME, known(FOLDERID_Desktop) / APP_NAME ".lnk", known(FOLDERID_Programs) / APP_NAME ".lnk", L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_NAME};
}

fs::path add(const fs::path& exe, const Places& to) {
    const fs::path target = to.folder / APP_NAME ".exe", part = to.folder / APP_NAME ".exe.part";
    fs::create_directories(to.folder);
    if (!same(exe, target)) {
        fs::copy_file(exe, part, fs::copy_options::overwrite_existing);
        DeleteFileW((part.wstring() + L":Zone.Identifier").c_str());  // 설치 파일을 켜도 되는지는 이미 물었다. 설치한 것까지 켤 때마다 묻지 않게
        if (!MoveFileExW(part.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            fs::remove(part);
            throw std::runtime_error(APP_NAME " is running. Close it and try again.");
        }
    }
    for (const fs::path& link : {to.desktop, to.menu}) shortcut(link, target);
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, to.key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        const auto text = [&](const wchar_t* name, const std::wstring& value) { RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), DWORD((value.size() + 1) * sizeof(wchar_t))); };
        const auto number = [&](const wchar_t* name, DWORD value) { RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof value); };
        text(L"DisplayName", L"" APP_NAME), text(L"DisplayVersion", L"" APP_VERSION), text(L"Publisher", L"eiqq"), text(L"DisplayIcon", target.wstring()), text(L"InstallLocation", to.folder.wstring());
        text(L"URLInfoAbout", L"" APP_PAGE), text(L"UninstallString", L"\"" + target.wstring() + L"\" --uninstall");
        number(L"NoModify", 1), number(L"NoRepair", 1);
        RegCloseKey(key);
    }
    return target;
}

void remove(const Places& from, bool everything) {
    std::error_code e;
    fs::remove(from.desktop, e), fs::remove(from.menu, e);
    RegDeleteKeyW(HKEY_CURRENT_USER, from.key.c_str());
    const fs::path exe = from.folder / APP_NAME ".exe";
    if (!fs::remove(exe, e)) MoveFileExW(exe.c_str(), (fs::temp_directory_path() / (APP_NAME "-removed-" + std::to_string(GetCurrentProcessId()) + ".exe")).c_str(), 0);  // 돌고 있는 exe 는 지울 수 없지만 옮길 수는 있다
    for (const fs::path& at : {from.folder, from.folder / ".minecraft"})  // 뒤의 것은 12/29 까지의 판
        for (const char* again : {"bin", "versions", "assets"}) fs::remove_all(at / again, e);  // 다시 받으면 되는 것
    if (everything) fs::remove_all(from.folder, e);
    else for (const fs::path& empty : {from.folder / ".minecraft", from.folder}) fs::remove(empty, e);  // 비었을 때만 지워진다
}

bool setup(const fs::path& exe, std::optional<bool>& basics) {  // 언어를 고르기 전이라 영어로 묻는다
    const Places to = Places::usual();
    if (used(exe.parent_path()) || used(exe.parent_path() / ".minecraft") || same(exe.parent_path(), to.folder) || !bundled(exe)) return false;
    BOOL more = TRUE;
    const int answer = ask(L"Install " APP_NAME, L"For your Windows account only. No administrator rights needed.", L"Install\nAdds shortcuts to the desktop and the Start menu.",
        L"Run without installing\nKeeps everything in the folder this file is in.", L"Add the default add-ons: GCB, link previews, zoom, longer chat history and ChronoBreak (replays)", &more);
    basics = more != FALSE;
    if (answer == 2) return false;
    if (answer == 1) {
        const fs::path installed = add(exe, to);
        ShellExecuteW(nullptr, L"open", installed.c_str(), *basics ? L"--basics on" : L"--basics off", to.folder.c_str(), SW_SHOWNORMAL);
    }
    return true;
}

bool uninstall(const fs::path& exe) {
    if (!bundled(exe)) return false;
    const Places from = Places::usual();
    BOOL everything = FALSE;
    if (ask(phrase(L"Remove " APP_NAME "?", L"" APP_NAME "를 제거하시겠습니까?"), L"", phrase(L"Remove", L"제거"), nullptr, phrase(L"Also delete accounts, settings, resource packs and screenshots", L"계정, 설정, 리소스 팩, 스크린샷도 모두 삭제"), &everything) != 1) return true;
    remove(from, everything != FALSE);
    TaskDialog(nullptr, nullptr, L"" APP_NAME, phrase(L"" APP_NAME " has been removed", L"" APP_NAME "를 제거했습니다"), everything ? nullptr : (phrase(L"Your settings are still in\n", L"설정은 이 폴더에 남아 있습니다.\n") + from.folder.wstring()).c_str(), TDCBF_OK_BUTTON, nullptr, nullptr);
    return true;
}

}  // namespace mc::install
