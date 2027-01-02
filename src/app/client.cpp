// 클라이언트: 로비(타이틀, 서버 목록, 설정)에서 서버에 들어가 논다.
// exe 하나로 굴러간다. 그냥 켜면 런처(launcher_screen.h)이고, 거기서 Play 를 누르면 같은 exe 가 하나 더 켜져 게임이 된다(--home 인스턴스의 .minecraft --account 계정의 번호). 창과 작업 표시줄의 자리가 따로다 (MultiMC 처럼, 제작자)
//   폴더는 install.h, 로그인은 accounts.h. 뒤에 묶음이 붙지 않은 개발 판은 프로젝트 폴더에서 이름만으로 켜고 런처가 없다
// 사용: client [주소[:포트]] [--name 이름] [--home 폴더] [--pack 폴더나 zip]... [--size 1280x720] [--distance 청크] [--do "대본"] [--free]
// 정품 런처가 자바에 주는 인자를 그대로 받아도 된다: --username, --uuid, --accessToken, --quickPlayMultiplayer, --gameDir 를 쓰고 나머지는 넘긴다.
//   gameDir 는 읽기만 한다: 처음 켤 때 거기의 options.txt 와 servers.dat 를 우리 폴더(home, 기본 run)로 베껴 오고, 리소스팩은 거기서도 찾는다
// 대본: 월드에 들어간 뒤(--lobby 면 타이틀이 뜬 뒤)의 초와 할 일을 ; 로 잇는다. 창을 띄우지 않는다. 예: "2 shot build/shots/a.png; 3 down w; 5 up w; 6 turn 90 0; 7 quit"
//   --do - 이면 표준 입력에서 한 줄씩 "할 일 ..." 을 바로 한다 (dev/tools/compare/twin.py)
//   down·up 키, tap 키, mouse x y(GUI 좌표), click x y, type 글자, turn 가로 세로, shot 파일, stats, sample 파일, heap 파일, quit
#include "../account.h"
#include "../log.h"
#include "../addons/addons.h"
#include "../display.h"
#include "../film.h"
#include "../launcher_screen.h"
#include "../version.h"
#include "../view_clock.h"
#include "../picture_file.h"
#include "../app_name.h"
#include "../install.h"
#include "../lobby_screens.h"
#include "../play.h"
#include "../recording.h"
#include "../replay.h"
#include "../server_packs.h"
#include "../tabs.h"
#include "../profile.h"
#include "../server_ping.h"
#include "../skin_screen.h"
#include "crash.h"
#include "sampler.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <psapi.h>
#include <shellapi.h>
extern "C" __declspec(dllimport) HRESULT WINAPI SetCurrentProcessExplicitAppUserModelID(PCWSTR);  // shobjidl.h 는 위에서 지운 far 를 쓴다
#pragma comment(lib, "user32")
#pragma comment(lib, "psapi")
#pragma comment(lib, "shell32")
#pragma comment(lib, "shlwapi")
extern "C" __declspec(dllimport) wchar_t* __stdcall PathGetArgsW(const wchar_t*);  // shlwapi.h 는 다른 머리글과 부딪친다

#include <chrono>
#include <ctime>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>

using namespace mc;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

bool watched = false;  // 콘솔이나 시험 도구가 보고 있다. 아니면 logs/latest.log 에 적고 잘못되면 창으로 알린다

std::string firstLine(const fs::path& p) {
    std::ifstream in(p);
    std::string line;
    if (!std::getline(in, line)) throw std::runtime_error("읽을 수 없음: " + p.u8string());
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    return line;
}

struct Step { double at = 0; std::string what, first, second; };  // 대본의 한 줄

struct Typed {  // 표준 입력으로 온 대본. 읽는 스레드가 쌓고 본 스레드가 꺼낸다
    std::mutex lock;
    std::vector<std::string> lines;
    static void listen() {
        for (std::string line; std::getline(std::cin, line);) {
            Typed& t = get();
            std::lock_guard guard(t.lock);
            t.lines.push_back(line);
        }
    }
    static Typed& get() {
        static Typed t;
        return t;
    }
    std::vector<std::string> take() {
        std::lock_guard guard(lock);
        return std::exchange(lines, {});
    }
};

std::vector<Step> readScript(const std::string& text) {
    std::vector<Step> out;
    std::istringstream all(text);
    for (std::string line; std::getline(all, line, ';');) {
        std::istringstream words(line);
        Step s;
        if (!(words >> s.at >> s.what)) continue;
        words >> s.first;
        std::getline(words >> std::ws, s.second);
        out.push_back(s);
    }
    return out;
}

int keyNamed(const std::string& name) {  // 자판의 자리. 마우스 단추는 음수
    static const std::map<std::string, int> kKeys{{"space", 44}, {"shift", 225}, {"ctrl", 224}, {"tab", 43}, {"esc", 41}, {"enter", 40}, {"backspace", 42}, {"up", 82}, {"down", 81}, {"slash", 56}, {"left", -1}, {"middle", -2}, {"right", -3},
        {"f1", 58}, {"f2", 59}, {"f3", 60}, {"f4", 61}, {"f5", 62}, {"f11", 68}};
    if (const auto it = kKeys.find(name); it != kKeys.end()) return it->second;
    if (name.size() == 1 && name[0] >= 'a' && name[0] <= 'z') return name[0] - 'a' + 4;
    if (name.size() == 1 && name[0] >= '1' && name[0] <= '9') return name[0] - '1' + 30;
    throw std::runtime_error("모르는 키: " + name);
}

WindowEvent keyEvent(int key, bool down) {
    WindowEvent e{key < 0 ? (down ? WindowEvent::ButtonDown : WindowEvent::ButtonUp) : (down ? WindowEvent::KeyDown : WindowEvent::KeyUp)};
    e.key = std::abs(key);
    static int mods = 0;  // SDL_Keymod: 왼쪽 시프트, 컨트롤, 알트
    const int bit = key == 225 ? 1 : key == 224 ? 0x40 : key == 226 ? 0x100 : 0;
    e.mods = mods = down ? mods | bit : mods & ~bit;
    static const std::map<int, int> kCodes{{40, 13}, {41, 27}, {42, 8}, {43, 9}, {44, 32}, {56, '/'}, {81, 1073741905}, {82, 1073741906}};
    if (key >= 4 && key < 30) e.code = 'a' + key - 4;
    else if (key >= 30 && key < 39) e.code = '1' + key - 30;
    else if (const auto it = kCodes.find(key); it != kCodes.end()) e.code = it->second;
    return e;
}

std::shared_ptr<Pack> userPack(const std::vector<fs::path>& folders, const std::string& id) {  // options.txt 의 resourcePacks 한 칸
    if (id.compare(0, 5, "file/") != 0) return nullptr;
    const std::string name = id.substr(5);  // options.txt 는 남이 준 인스턴스의 것일 수 있다. \\서버\공유 를 가리키면 찾아보기만 해도 윈도우가 그 서버에 접속한다
    if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:") != name.npos) return nullptr;
    for (const fs::path& folder : folders)
        if (const fs::path p = folder / "resourcepacks" / fs::u8path(name); fs::exists(p)) return Pack::open(p);
    return nullptr;
}

unsigned long run(const fs::path& program, const std::wstring& args, bool wait = false) {  // wait: 꺼질 때까지 기다려 그 답을 돌려준다
    std::wstring line = L"\"" + program.wstring() + L"\"" + args;
    STARTUPINFOW how{sizeof how};
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, wait, 0, nullptr, wait ? nullptr : program.parent_path().c_str(), &how, &child)) throw std::runtime_error(phrase("Could not start ", "켜지 못했습니다: ") + program.u8string());
    AllowSetForegroundWindow(child.dwProcessId);
    unsigned long code = 0;
    if (wait) WaitForSingleObject(child.hProcess, INFINITE), GetExitCodeProcess(child.hProcess, &code);
    return CloseHandle(child.hThread), CloseHandle(child.hProcess), code;
}

}  // namespace

int wmain(int argc, wchar_t** argv) try {
    // 창만 뜨는 프로그램이다. 콘솔에서 켰으면 그 콘솔에 적는다
    watched = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_UNKNOWN;
    if (!watched && AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* f = nullptr;
        freopen_s(&f, "CONOUT$", "w", stdout), freopen_s(&f, "CONOUT$", "w", stderr);
        watched = true;
    }
    SetConsoleOutputCP(CP_UTF8);
    // 공식 런처는 Java Executable 로 고른 프로그램에 먼저 -jar JavaCheck.jar 를 돌려 버전을 묻는다. 26.3 이 바라는 버전을 답한다
    if (argc > 1 && (!std::wcscmp(argv[1], L"-jar") || !std::wcscmp(argv[1], L"-version"))) return std::puts("25.0.1"), 0;
    reportCrashes();
    Account account{"Player", {}, {}};
    std::string address;
    fs::path home, official;
    fs::path exe;       // 런처인 exe. 다른 버전의 본체로 켜졌으면 --launcher 가 알려 준다
    std::string asked;  // 공식 런처에서 고른 버전
    Uuid chosen{};  // 런처가 고른 계정. 토큰은 명령줄에 싣지 않고 게임이 accounts.json 에서 읽는다
    int width = 1280, height = 720, distance = 0;
    std::vector<fs::path> extra;
    std::set<std::string> wanted;
    std::vector<Step> script;
    bool scripted = false, capped = true, atLobby = false, named = false, sized = false, hidden = false, away = false, removing = false, extras = false;
    std::optional<bool> basics;  // 설치할 때 기본 애드온을 고르거나 뺐다
    for (int i = 1; i < argc; i++) {
        const std::string a = fs::path(argv[i]).u8string();
        const auto next = [&] { return ++i < argc ? fs::path(argv[i]).u8string() : throw std::runtime_error(a + " 뒤에 값이 없음"); };
        if (a == "--name" || a == "--username") account.name = next(), named = true;
        else if (a == "--accessToken") account.token = next(), named = true;
        else if (a == "--uuid" || a == "--account") {
            std::string s = next();
            s.erase(std::remove(s.begin(), s.end(), '-'), s.end());
            Uuid id{};
            for (std::size_t k = 0; k < 16 && s.size() == 32; k++) id[k] = std::uint8_t(std::stoi(s.substr(k * 2, 2), nullptr, 16));
            if (a == "--uuid") account.id = id;
            else chosen = id;
        } else if (a == "--quickPlayMultiplayer") address = next();
        else if (a == "--gameDir") official = fs::u8path(next());
        else if (a == "--launcher") exe = fs::u8path(next());
        else if (a == "--version") asked = next();
        else if (a == "--home") home = fs::absolute(fs::u8path(next()));
        else if (a == "--addons") {  // 개발 판: 켤 것들을 쉼표로 (gcb,previews). 이것을 주면 <home>/addons 의 패키지도 읽는다 (비워서 "" 로 주어도)
            std::istringstream all(next());
            extras = true;
            for (std::string one; std::getline(all, one, ',');) wanted.insert(one);
        }
        else if (a == "--pack") extra.push_back(fs::absolute(fs::u8path(next())));
        else if (a == "--do") {
            const std::string text = next();
            scripted = true;
            if (text == "-") std::thread(Typed::listen).detach();
            else script = readScript(text);
        }
        else if (a == "--free") capped = false;    // 겨루기용: 창을 띄우고 상한 없이 그린다
        else if (a == "--hide") hidden = true;     // --free 와 함께: 창을 띄우지 않고 잰다
        else if (a == "--away") away = true;       // 창을 화면 밖에 띄운다. 영상처럼 진짜 창이 있어야 하는 시험
        else if (a == "--lobby") atLobby = true;
        else if (a == "--basics") basics = next() != "off";  // 설치한 창이 넘겨준다
        else if (a == "--uninstall") removing = true;  // 윈도우의 '설치된 앱'에서
        else if (a == "--distance") distance = std::stoi(next());
        else if (a == "--size") {
            const std::string s = next();
            sized = true, width = std::stoi(s), height = std::stoi(s.substr(s.find('x') + 1));
        } else if (a == "--width") width = std::stoi(next()), sized = true;
        else if (a == "--height") height = std::stoi(next()), sized = true;
        else if (a == "-cp" || (a.compare(0, 2, "--") == 0 && a.find('=') == std::string::npos)) i++;  // 모르는 것은 값째로 넘긴다 (--이름=값 은 그것만)
        else if (a[0] != '-' && a.compare(0, 14, "net.minecraft.") != 0) address = a;
    }
    if (exe.empty()) {
        wchar_t self[1024];
        GetModuleFileNameW(nullptr, self, 1024), exe = self;
        // 공식 런처가 다른 버전을 켰으면 그 버전의 본체에 그대로 넘기고 꺼질 때까지 기다린다
        if (asked != MC_NAME && std::find(std::begin(kVersions), std::end(kVersions), asked) != std::end(kVersions)) return int(run(install::body(exe, asked), L" --launcher \"" + exe.wstring() + L"\" " + PathGetArgsW(GetCommandLineW()), true));
    }
    const auto settings = std::make_shared<LauncherSettings>();
    settings->load(exe.parent_path() / "launcher.json"), korean = settings->korean;  // 게임이면 설정을 읽은 다음부터 그 인스턴스의 언어를 따른다
    if (removing && install::uninstall(exe)) return 0;
    if (!scripted && !named && home.empty() && address.empty() && install::setup(exe, basics)) return 0;
    const auto installed = install::prepare(exe, scripted);
    if (installed) settings->load(installed->root / "launcher.json");  // 옛 판의 것이면 방금 이 자리로 옮겨졌다
    if (installed) fs::current_path(installed->tools);
    else if (!fs::exists("data")) fs::current_path(exe.parent_path().parent_path().parent_path());  // 개발 판을 런처가 켰다. 프로젝트 폴더는 build/main/client.exe 의 두 칸 위
    // 나눠 주는 판은 게임을 산 계정으로만 된다. 오프라인 모드 서버여도 그렇다 (모장의 승인 조건). 런처가 넘겨준 계정도 모장에 물어보고 쓴다. 이름만으로 되는 것은 개발 판뿐이다
    std::future<login::Player> given;
    if (installed && !account.token.empty()) given = std::async(std::launch::async, [token = account.token] { return login::owner(login::send, token); });
    // 런처인가 게임인가. 공식 런처가 켰거나 폴더나 주소를 정해 주었으면 게임이다. 런처는 어느 인스턴스의 것도 읽지 않는다
    const bool plain = installed && !named && home.empty() && address.empty();
    // 런처는 한 폴더에 하나만 뜬다. 이미 떠 있으면 그 종을 울려 앞으로 부르고 끝낸다. 게임도 로그인을 다시 해야 하면 이것으로 부른다
    const std::wstring bellName = installed ? Instances::mark(installed->root / "launcher") : std::wstring();
    std::shared_ptr<void> bell;
    if (plain) {
        const HANDLE h = CreateEventW(nullptr, FALSE, FALSE, bellName.c_str());
        const bool already = GetLastError() == ERROR_ALREADY_EXISTS;
        bell = {h, CloseHandle};
        if (already) return AllowSetForegroundWindow(ASFW_ANY), SetEvent(h), 0;
    }
    // 기본 애드온 (addons.h 의 shelf). 설치할 때 정한 대로, 정한 적이 없으면 켠다
    if (installed) addons::shelf = installed->root / "addons";
    const auto freshen = [] {
        std::thread([file = addons::shelf / (std::string(addons::kChrono) + ".eqa")] {
            try { update::refresh("https://api.github.com/repos/eiqq/ChronoBreak/releases/latest", "chronobreak.eqa", file); } catch (const std::exception& e) { logWarn("ChronoBreak could not be updated: %s", e.what()); }
        }).detach();
    };
    const auto choose = [&](bool on) { settings->basics = on, settings->save(installed->root / "launcher.json"), addons::stock(on); };
    if (installed && (basics || !settings->basics)) choose(basics.value_or(true));
    else if (installed && !*settings->basics) addons::stock(false);  // 끌 때 누가 쥐고 있어 남은 것이 있으면
    std::error_code none;
    const auto got = fs::file_size(addons::shelf / (std::string(addons::kChrono) + ".eqa"), none);  // 아직 이름뿐이면 업데이트를 묻지 않게 해 두었어도 한 번은 받는다
    if (plain && !scripted && !none && (settings->checkUpdates || got < 1024)) freshen();
    if (home.empty()) home = !installed ? fs::absolute("run") : plain ? installed->root : Instances(installed->root / "instances", MC_NAME).latest().home;
    for (const char* folder : {"logs", "crash-reports", "resourcepacks", "addons"}) if (!plain || *folder == 'l' || *folder == 'c') fs::create_directories(home / folder);
    if (!watched) {
        openLog(home / "logs", plain ? "launcher" : "latest", !plain);
        logInfo(APP_NAME " " APP_VERSION " for Minecraft " MC_NAME);
        wcscpy_s(crashFile, (home / "crash-reports/crash-native.txt").c_str());
    }
    if (installed) Skins::folder = installed->assets / "skins", Session::brand = APP_BRAND;
    if (!official.empty())
        for (const char* name : {"options.txt", "servers.dat"})
            if (!fs::exists(home / name) && fs::exists(official / name)) fs::copy_file(official / name, home / name);

    const auto start = Clock::now();
    auto seconds = [&] { return std::chrono::duration<double>(Clock::now() - start).count(); };
    const fs::path sizeFile = home / "equilient_window.txt";  // 마지막 창 크기 (제작자). 크기를 정해 두지 않았으면 그대로 연다
    bool fit = false, maximized = false;
    if (int w = 0, h = 0, m = 0; !plain && !scripted && !sized && std::ifstream(sizeFile) >> w >> h >> m && w >= 320 && h >= 240) width = w, height = h, maximized = m != 0, fit = true;
    if (const Instance chosenOnes = installed && !plain ? Instances::at(home) : Instance(); installed) {
        addons::enable(chosenOnes.addons);
        if (chosenOnes.size.first && !sized) std::tie(width, height) = chosenOnes.size, fit = maximized = false;
        if (!plain) addons::load(home / "addons", chosenOnes.off);  // 런처는 어느 인스턴스의 것도 돌리지 않는다
    } else if (extras) addons::enable(wanted), addons::load(home / "addons", {});
    for (const auto* a : addons::active()) if (a->init) a->init(home);
    Options options;
    if (plain) options.soundVolumes[int(SoundSource::MASTER)] = 0.5, options.soundVolumes[int(SoundSource::MUSIC)] = 0;  // 런처에서는 음악을 틀지 않는다
    else {
        options.load((home / "options.txt").u8string()), korean = options.lang == "ko_kr";
        if (distance) options.renderDistance = distance;
    }
    if (const int w = std::atoi(options.get("overrideWidth").c_str()), h = std::atoi(options.get("overrideHeight").c_str()); w > 0 && h > 0 && !sized) width = w, height = h, fit = maximized = false;
    const bool testing = scripted;
    profiling = scripted;
    auto saveOptions = [&] { if (!testing && !plain) options.save((home / "options.txt").u8string()); };

    const auto jar = Pack::open(installed ? installed->jar : fs::u8path(firstLine("dev/client.txt")));
    const std::string assets = installed ? installed->assets.u8string() + "\t" + installed->index : firstLine("dev/assets.txt");
    const std::vector<std::shared_ptr<Pack>> vanilla{jar, Pack::fromAssetIndex(fs::u8path(assets.substr(0, assets.find('\t'))), assets.substr(assets.find('\t') + 1))};

    if (!plain) SetCurrentProcessExplicitAppUserModelID(L"" APP_NAME ".Game");  // 작업 표시줄에서 런처와 묶이지 않게
    // 런처는 보통 앱처럼 알맞은 크기의 창이고, 키우는 것은 최대화까지다. 전체 화면은 게임에만 있다 (제작자)
    const bool app = plain && !sized && !scripted;
    Window window(fs::absolute("dev/natives"), plain ? APP_NAME : APP_NAME " " MC_NAME, app ? 1120 : width, app ? 640 : height, scripted && (capped || hidden), app, fit);
    if (!plain) {  // 게임 창은 바닐라의 아이콘 (IconSet.RELEASE). 우리 exe 에 넣지 않고 받아 둔 게임 파일에서 읽는다
        std::vector<Image> icons;
        for (const char* size : {"256x256", "128x128", "48x48", "32x32", "16x16"})
            if (const auto png = vanilla.back()->read("assets/icons/icon_" + std::string(size) + ".png"))
                if (auto image = Image::decode(png->data(), png->size())) icons.push_back(std::move(*image));
        window.setIcon(icons);
    }
    window.show(maximized);
    if (away) SetWindowPos(static_cast<HWND>(window.handle()), HWND_BOTTOM, -4000, -4000, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    const ShaderCompiler compiler("dev/natives/shaderc.dll");  // 장치보다 먼저 둔다: 장치는 없어질 때 뒤에서 만들던 셰이더를 기다리는데, 그것이 이것을 쓴다
    gpu::Device device(GetEnvironmentVariableA("MC_VALIDATE", nullptr, 0) != 0, Window::vulkanExtensions(), addons::on("shaders"));
    device.threaded = true;
    if (const auto gpu = device.info(); logOpened()) logFile("Using graphics backend Vulkan, using drivers: %s", gpu.driver.c_str()), logFile("Using graphics device: %s (%s)", gpu.name.c_str(), gpu.vendor.c_str());
    gpu::Swapchain screen(device, window.createSurface(device.instance()));
    Display display(window, options, saveOptions);
    window.quitShortcuts(options.get("quitShortcuts") != "false");

    // Options.loadSelectedResourcePacks: 없어진 팩과, 이제 맞지 않는데 쓰겠다고 하지 않은 팩은 목록에서 뺀다
    const auto prunePacks = [&] { for (auto it = options.resourcePacks.begin(); it != options.resourcePacks.end();) {
        auto& old = options.incompatibleResourcePacks;
        bool keep = *it == "vanilla" || *it == "programmer_art" || *it == "high_contrast", fits = keep;
        try {
            auto pack = userPack({home, official}, *it);
            if (!pack && it->compare(0, 5, "file/") != 0 && !keep) pack = userPack({home, official}, "file/" + *it);
            if (pack) {
                fits = packCompatibility(Json::first(pack->read("pack.mcmeta").value_or("{}")).at("pack")).empty();
                keep = fits || std::find(old.begin(), old.end(), *it) != old.end();
            }
        } catch (const std::exception&) {}
        if (fits) old.erase(std::remove(old.begin(), old.end(), *it), old.end());
        if (!keep) logWarn("Removed resource pack %s from options because it doesn't seem to exist anymore or is no longer compatible", it->c_str());
        it = keep ? it + 1 : options.resourcePacks.erase(it);
    } };
    prunePacks();

    bool addonPacks = true, haveAddonPacks = false;
    std::function<void()> choosePacks;
    bool reload = false;
    if (!plain) ServerPacks::vacuum(home / "downloads");  // 바닐라도 켤 때 한 번 치운다 (DownloadQueue 의 생성자)
    const auto viewSeconds = [base = ViewClock::now()] { return ViewClock::now() - base; };
    std::unique_ptr<Film> film;                     // 다시 보기를 영상으로 찍는 중이다
    std::vector<std::unique_ptr<Film>> developing;  // 다 찍고 적는 일만 남은 것들
    Shell shell{window, device, compiler, options, jar, {}, home, account, [&] { return std::int64_t(viewSeconds() * 1000); }, scripted && !GetEnvironmentVariableA("MC_SOUND", nullptr, 0), saveOptions, [&] { addonPacks = true, prunePacks(), choosePacks(), reload = true; }};
    choosePacks = [&] {
        shell.packs = vanilla;
        if (addonPacks) addons::appendResources(shell.packs, false);
        haveAddonPacks = shell.packs.size() != vanilla.size();
        for (const std::string& id : options.resourcePacks) {
            if (id == "programmer_art" || id == "high_contrast") {  // 바닐라에 든 팩
                if (const auto zip = vanilla.back()->read("assets/minecraft/resourcepacks/" + id + ".zip")) shell.packs.push_back(Pack::fromZip({zip->begin(), zip->end()}));
            } else if (auto p = userPack({home, official}, id.compare(0, 5, "file/") == 0 ? id : "file/" + id)) {
                shell.packs.push_back(std::move(p));
            }
        }
        for (const fs::path& p : extra) shell.packs.push_back(Pack::open(p));
        const auto chosen = shell.packs.size();
        if (addonPacks) addons::appendResources(shell.packs, true);
        haveAddonPacks |= shell.packs.size() != chosen;
    };
    choosePacks();
    shell.dropPacks = [&] {
        if (shell.packs.size() <= vanilla.size()) return false;
        if (haveAddonPacks) return addonPacks = false, choosePacks(), true;
        if (options.resourcePacks.empty() && options.incompatibleResourcePacks.empty()) return false;
        options.resourcePacks.clear();
        options.incompatibleResourcePacks.clear();
        saveOptions();
        return choosePacks(), true;
    };

    std::unique_ptr<WorldView> lobby;   // 로비. 서버에 들어가면 치운다
    std::unique_ptr<Play> play, next;   // 지금 하는 것과 들어가는 중인 것
    std::unique_ptr<Tabs> tabs;         // 한 창에서 서버 여럿 (애드온이 열 때만). 위의 셋을 통째로 바꿔 끼운다
    std::optional<login::Why> refused;   // 런처가 준 계정을 쓸 수 없는 까닭
    if (installed) try {
        named = given.valid();
        if (named) { const login::Player p = given.get(); shell.account = {p.name, p.id, p.token}; }
    } catch (const std::exception& e) {
        const auto* why = dynamic_cast<const login::Error*>(&e);
        refused = why ? why->why : login::Why::Service, named = false;
    }
    // 우리가 로그인하는 계정들. 공식 런처가 계정을 주었거나 개발 판이면 없다
    const auto accounts = installed && !named ? std::make_shared<Accounts>(installed->root / "accounts.json", chosen) : nullptr;
    const auto instances = plain ? std::make_shared<Instances>(installed->root / "instances", kVersions[0]) : nullptr;
    const auto owned = installed && !plain ? Instances::hold(home) : nullptr;  // 런처의 목록에 켜 둔 것으로 보인다
    const auto playTime = plain ? nullptr : std::make_unique<PlayTime>(home);
    std::unique_ptr<login::SignIn> renewing;                 // 하루가 지난 토큰을 뒤에서 다시 받는 중
    std::optional<ServerData> postponed;                         // 그동안 들어가기를 미룬 서버
    const auto blocked = std::make_shared<std::optional<Component>>();   // 이 계정이 멀티플레이를 할 수 없는 까닭
    std::future<std::optional<Component>> restriction;
    struct Saving { fs::path file; std::future<std::string> done; };     // F2 로 찍어 뒤에서 적는 중인 사진. 답은 안 된 까닭, 되었으면 빈 것
    std::vector<Saving> savings;
    const auto updater = std::make_shared<update::Updater>(exe, "https://api.github.com/repos" + std::string(APP_PAGE).substr(sizeof "https://github.com" - 1) + "/releases/latest", APP_NAME ".exe");
    const auto update = std::make_shared<std::string>();         // 새 판이 있으면 그 번호. 타이틀에 알린다
    if (installed && !scripted && (plain || named)) {  // 새 판은 런처가 챙긴다. 공식 런처로 켠 게임은 타이틀에 알린다
        std::thread([exe] { Sleep(3000), update::sweep(exe); }).detach();  // 갈아 끼우고 다시 켰으면 옛 exe 가 꺼지기를 기다렸다 지운다
        if (settings->checkUpdates) updater->check();
    }
    auto servers = std::make_shared<ServerList>();
    if (!plain) servers->load(home / "servers.dat");
    const auto recent = std::make_shared<RecentServers>();
    if (!plain) recent->file = home / "recent-servers.txt";
    bool quit = false, shot = false;
    const auto spawn = [&](std::wstring line, const std::string& version = kVersions[0]) {  // 하나 더 켠다: 런처가 게임을, 게임이 런처를
        if (wchar_t next[4096]; scripted) line += L" --lobby --do \"" + std::wstring(GetEnvironmentVariableW(L"EQUILIENT_NEXT", next, 4096) ? next : L"3 quit") + L"\"";  // 시험이면 새것도 창 없이 떴다가 꺼진다
        run(version == kVersions[0] ? exe : install::body(exe, version), L" --launcher \"" + exe.wstring() + L"\"" + line);
    };
    const fs::path note = installed ? installed->root / "launcher.note" : fs::path();  // 게임이 런처에 전하는, 로그인이 안 된 까닭
    const auto toLauncher = [&](std::optional<login::Why> why) {  // 로그인을 다시 해야 한다. 런처를 부르고 이 창은 닫는다
        if (why) std::ofstream(note) << int(*why);
        if (const HANDLE h = OpenEventW(EVENT_MODIFY_STATE, FALSE, bellName.c_str())) AllowSetForegroundWindow(ASFW_ANY), SetEvent(h), CloseHandle(h);
        else spawn({});
        quit = true;
    };
    const auto readNote = [&] {
        std::optional<login::Why> why;
        if (int n = 0; std::ifstream(note) >> n && n >= 0 && n <= int(login::Why::NoName)) why = login::Why(n);
        std::error_code none;
        fs::remove(note, none);
        return why;
    };
    std::string shotName;
    auto now = [&]() -> WorldView& { return play ? play->view : *lobby; };

    // 로비에서 음량을 만지면 그 분류의 소리를 들려준다 (SoundPreviewHandler)
    SoundHandle sampling = 0;
    std::string sampled;
    const auto sample = [&](const std::string& category) {
        using S = SoundSource;
        static const std::map<std::string, std::pair<const char*, S>> kSounds{{"record", {"block.note_block.guitar", S::RECORDS}}, {"weather", {"entity.lightning_bolt.thunder", S::WEATHER}},
            {"block", {"block.grass.place", S::BLOCKS}}, {"hostile", {"entity.zombie.ambient", S::HOSTILE}}, {"neutral", {"entity.cow.ambient", S::NEUTRAL}}, {"player", {"entity.generic.eat", S::PLAYERS}},
            {"ambient", {"ambient.cave", S::AMBIENT}}, {"ui", {"ui.button.click", S::UI}}};
        if (play || !lobby || !lobby->scene) return;
        SoundEngine& sound = lobby->scene->sound;
        if (sampled != category) sampled = category, sound.stop(sampling);
        const auto it = kSounds.find(category);
        if (it == kSounds.end() || sound.active(sampling)) return;
        SoundRequest r;
        r.id = std::string("minecraft:") + it->second.first, r.source = MC >= 260400 ? it->second.second : S::UI /* SimpleSoundInstance.forPreview */, r.volume = float(std::atof(options.get("soundCategory_" + category).c_str())), r.relative = true, r.attenuation = Attenuation::NONE;
        r.seed = Clock::now().time_since_epoch().count();
        sampling = sound.play(std::move(r));
    };
    display.follow = [&](const std::string& key) {  // 바뀐 설정을 화면과 소리에 옮긴다
        if (key == "quitShortcuts") window.quitShortcuts(options.get(key) != "false");
        else if (key.compare(0, 14, "soundCategory_") == 0) now().volumes();
        else if (key == "guiScale") now().ui.refresh();
        else if (key == "forceUnicodeFont" || key == "japaneseGlyphVariants") now().load(play ? play->serverPacks() : std::vector<std::shared_ptr<Pack>>()), now().ui.refresh();
        else {  // LevelExtractor.allChanged
            static const std::set<std::string> kTerrain{"ao", "biomeBlendRadius", "cutoutLeaves", "renderDistance"};
            if (kTerrain.count(key) && now().scene) now().scene->renderer.reloadTerrain();
        }
    };
    // ---- 설정 화면이 시키는 일 ----
    auto optionHooks = [&](std::function<void()> back, bool inGame) {
        OptionHooks h;
        h.back = std::move(back), h.inGame = inGame, h.vulkanOnly = h.extras = true;
        h.save = saveOptions;
        h.reload = [&] { addonPacks = true, prunePacks(), choosePacks(), reload = true; };
        h.directory = home / "resourcepacks";
        h.copyFailed = [&](std::string where) { now().toasts.packCopyFailure(std::move(where)); };
        h.openFolder = [folder = h.directory] {
            fs::create_directories(folder);
            ShellExecuteW(nullptr, L"open", fs::absolute(folder).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        };
        h.basePack = jar;
        h.enabledPacks = shell.packs;
        if (inGame) h.serverPacks = [&] { return play ? play->serverPacks() : std::vector<std::shared_ptr<Pack>>(); };
        for (const Window::Mode& m : window.modes()) {
            char rate[16];
            std::snprintf(rate, sizeof rate, m.rate == std::rint(m.rate) ? "%.0f" : "%.2f", double(m.rate));
            h.videoModes.push_back({m.width, m.height, m.red + m.green + m.blue, rate, m.id()});
        }
        h.packIcon = [&](const std::string& id, const Image& image) {
            const std::string name = "minecraft:pack_icon/" + id;
            now().scene->renderer.parts().textures.add(name, image);
            return name;
        };
        if (now().scene) h.audioDevices = now().scene->sound.devices();
        h.changed = [&](const std::string& key) {
            display.changed(key);
            if (key.compare(0, 14, "soundCategory_") == 0) sample(key.substr(14));
        };
        return h;
    };
    // ---- 로비가 시키는 일 ----
    auto enter = [&](Play::Target to) {
        if (tabs) tabs->entering(to);
        next = std::make_unique<Play>(shell, std::move(to));
        next->stage = &lobby->ui;
        if (next->target.replay.empty()) next->board = &lobby->toasts;
    };
    auto join = [&](ServerData server) {
        if (accounts && !(accounts->active() && accounts->active()->fresh())) return;  // 모장이 확인해 준 계정이 아니면 어디에도 들어가지 않는다
        if (const auto at = parseServerAddress(server.ip)) enter({server, at->host, at->port, false, false, false, {}, at->properties});
    };
    std::function<LobbyHooks()> lobbyHooks;
    addons::PackHost packHost;
    packHost.reload = [&] { shell.reload(); };
    packHost.language = [&](const std::string& code) { if (code != options.lang) options.lang = code, saveOptions(), shell.reload(); };
    packHost.languages = [&] { return languageList(jar, shell.packs); };
    if (!plain) addons::PackHost::now = &packHost;
    const auto packHostEnd = std::shared_ptr<void>(nullptr, [](void*) { addons::PackHost::now = nullptr; });
    const auto connecting = [&] {  // next 가 들어가는 동안의 화면
        lobby->ui.open(connectingScreen(lobby->ui.host, [&] { return next ? next->status() : Component(); }, [&] {
            if (next) next->leave();
            lobby->ui.open(multiplayerScreen(lobby->ui.host, lobbyHooks()));
        }, lobbyHooks()));
    };
    std::optional<Play::Target> returning;  // 취소한 next 가 끝나면 이리로 (애드온의 "transfer" 의 back)
    double hopped = -60;                    // 끊기고 기다리지 않은 채 다른 서버로 돌아간 때
    const auto hop = [&](Play::Target there, bool back, const Play::Target& from) {  // 서버가 넘긴 곳으로. from: 놀던 서버
        enter(std::move(there));
        std::optional<Play::Target> home;
        if (back) home = Play::Target{from.server, from.host, from.port, false, false, false, {}, from.properties};
        lobby->ui.open(connectingScreen(lobby->ui.host, [&] { return next ? next->status() : Component(); }, [&, home = std::move(home)] {
            if (next) returning = home, next->leave();
            lobby->ui.open(nullptr);
        }, lobbyHooks(), back));
    };
    const auto judge = [&] {  // 이 계정이 멀티플레이를 해도 되나 (TitleScreen.getMultiplayerDisabledReason)
        restriction = std::async(std::launch::async, [token = shell.account.token]() -> std::optional<Component> {
            try {
                const account::Attributes a = account::attributes(token, account::send);
                if (a.multiplayerBan) return Component::translatable(a.multiplayerBan->expires.empty() ? "title.multiplayer.disabled.banned.permanent" : "title.multiplayer.disabled.banned.temporary");
                if (!a.serversAllowed) return Component::translatable("title.multiplayer.disabled");
            } catch (const std::exception&) {}  // 물을 수 없으면 막지 않는다
            return std::nullopt;
        });
    };
    const auto useAccount = [&] {  // 고른 계정으로 논다. 토큰이 하루를 다 썼으면 뒤에서 다시 받는다
        const login::Player* p = accounts->active();
        if (!p) return;
        if (!plain && (shell.account.id != p->id || shell.account.name != p->name)) logFile("Setting user: %s", p->name.c_str());
        shell.account = {p->name, p->id, p->token};
        renewing.reset();
        if (!p->fresh() && !p->refresh.empty()) renewing = std::make_unique<login::SignIn>(installed->client, p->refresh);
        blocked->reset();
        if (p->fresh() && !plain) judge();
    };
    const auto pickFile = [&](Ask what, const std::string& name) -> std::optional<fs::path> {  // 시험 중에는 창을 띄우지 않고 MC_CHOOSE 의 파일을 고른 것으로 한다
        wchar_t path[1024];
        if (scripted) return GetEnvironmentVariableW(L"MC_CHOOSE", path, 1024) ? std::optional<fs::path>(path) : std::nullopt;
        return chooseFile(window.handle(), what, name);
    };
    const auto openFolder = [](const fs::path& at) { ShellExecuteW(nullptr, L"open", at.c_str(), nullptr, nullptr, SW_SHOWNORMAL); };
    const std::function<void(GuiGraphics&)> backdrop = [&, turned = std::make_shared<std::pair<float, double>>(0.f, seconds())](GuiGraphics& g) {  // 런처의 화면들 뒤에서 도는 파노라마
        const double t = seconds();
        if (window.focused()) turned->first = mth::wrapDegrees(turned->first + float((t - turned->second) * 20 * options.panoramaScrollSpeed) * .1f);
        turned->second = t;
        if (lobby->scene) lobby->scene->pictures.panorama(g, -turned->first);
        g.blit("minecraft:textures/gui/title/background/panorama_overlay.png", 0, 0, g.width(), g.height(), 0, 1, 0, 1);
    };
    const auto occupied = std::make_shared<bool>(false);  // 런처의 화면이 끝까지 해야 하는 일을 하고 있다
    std::optional<login::Why> knocked;                    // 그래서 미룬 openLauncher
    std::function<void(std::optional<login::Why>, const fs::path&)> openLauncher;
    openLauncher = [&](std::optional<login::Why> failed, const fs::path& picked) {
        LauncherHooks h{accounts, instances, settings, updater, installed->client, window.displayScale(), window.desktop()};
        h.play = [&](const Instance& i) {
            std::wstring who;
            for (const std::uint8_t b : accounts->active()->id) who += L"0123456789abcdef"[b >> 4], who += L"0123456789abcdef"[b & 15];
            spawn(L" --home \"" + i.home.wstring() + L"\" --account " + who, i.version), instances->touch(i.home);
        };
        h.texture = [&](const std::string& id, const Image& image) { if (lobby && lobby->scene) lobby->scene->renderer.parts().textures.add(id, image, {true, true, false, false}); };
        h.chooseFile = pickFile;
        h.picked = picked, h.busy = occupied;
        h.skin = [&](const fs::path& from) {
            SkinHooks s;
            s.accounts = accounts, s.client = installed->client, s.folder = installed->root / "skins";
            s.dressed = [&](const Uuid& id, const std::string& textures) {
                Nbt one, all, profile;
                one.type = profile.type = Nbt::Compound, all.type = Nbt::List;
                for (const auto& [key, value] : {std::pair<std::string, std::string>{"name", "textures"}, {"value", textures}}) {
                    Nbt text;
                    text.type = Nbt::String, text.text = value;
                    one.fields.emplace_back(key, std::move(text));
                }
                all.list.push_back(std::move(one)), profile.fields.emplace_back("properties", std::move(all));
                return lobby->scene->renderer.parts().drawer.skins.get(profile, id, false);
            };
            for (const char* name : wardrobe::kStandard) for (const bool slim : {false, true})
                if (const auto png = lobby->scene->resources.read(std::string("minecraft:textures/entity/player/") + (slim ? "slim/" : "wide/") + name + ".png"))
                    if (auto image = Image::decode(png->data(), png->size()); image && image->width == 64 && image->height == 64) s.standard.push_back({name, slim, Bytes(png->begin(), png->end()), std::move(*image)});
            s.texture = [&](const std::string& id, const Image& image) { lobby->scene->renderer.parts().textures.add(id, image, {false, false, true, true, 1, 0}); };
            s.cloth = [&, dressed = s.dressed](const std::string& url) { return dressed(Uuid{}, wardrobe::textures({}, false, url)).cape ? "skin:" + url : std::string(); };
            s.body = [&](GuiGraphics& g, GuiRect box, const PlayerSkin& who, float x, float y) { lobby->scene->pictures.skin(g, box, who, x, y); };
            s.worn = [&](const Uuid& id, const std::string& textures) { lobby->scene->renderer.parts().drawer.skins.worn(id, textures); };
            s.chooseFile = [&] { return pickFile(Ask::Skin, {}); };
            s.openFolder = [&, folder = s.folder] { std::error_code none; fs::create_directories(folder, none), openFolder(folder); };
            s.scale = [&, display = window.displayScale()](int w, int h) { return launcherScale(*settings, display, w, h); };
            s.background = backdrop, s.busy = occupied;
            s.back = [&, from](std::optional<login::Why> why) { openLauncher(why, from); };
            if (wchar_t at[1024]; scripted && GetEnvironmentVariableW(L"MC_MOJANG", at, 1024)) {  // 시험: 모장 대신 이 폴더가 답한다. 인터넷으로는 아무것도 나가지 않는다
                const auto read = [](const fs::path& file) { std::ifstream in(file, std::ios::binary); return std::string(std::istreambuf_iterator<char>(in), {}); };
                s.send = [read, at = fs::path(at)](const login::Request& r) { return std::ofstream(at / "asked.txt", std::ios::app) << r.method << ' ' << r.url << '\n', HttpReply{200, read(at / (r.method == "GET" ? "before.json" : "after.json"))}; };
                s.fetch = [read, at = fs::path(at)](const std::string&) { const std::string b = read(at / "worn.png"); return Bytes(b.begin(), b.end()); };
            }
            lobby->ui.open(skinScreen(lobby->ui.host, std::move(s)));
        };
        h.folder = openFolder;
        h.saveSettings = [&] { settings->save(installed->root / "launcher.json"); };
        h.basics = [&](bool on) { choose(on); if (on) freshen(); };
        h.restart = [&] { bell.reset(), spawn({}), quit = true; };  // 갈아 끼운 exe 로. 종을 먼저 놓아야 새 런처가 뜬다
        h.quit = [&] { quit = true; }, h.raise = [&] { window.raise(); };
        h.background = backdrop;
        h.failed = failed;
        lobby->ui.open(launcherScreen(lobby->ui.host, std::move(h)));
    };
    lobbyHooks = [&] {
        LobbyHooks h;
        h.showUser = accounts != nullptr;
        h.options = optionHooks([&] { lobby->ui.open(titleScreen(lobby->ui.host, lobbyHooks())); }, false);
        h.join = [&](ServerData s) {
            if (accounts && !renewing && accounts->active() && !accounts->active()->fresh()) useAccount();
            if (renewing) {  // 새 토큰이 오면 그때 들어간다
                postponed = std::move(s);
                return lobby->ui.open(connectingScreen(lobby->ui.host, [] { return Component::translatable("connect.authorizing"); }, [&] {
                    postponed.reset(), tabs->bare();
                    lobby->ui.open(multiplayerScreen(lobby->ui.host, lobbyHooks()));
                }, lobbyHooks()));
            }
            join(std::move(s));
            if (next) connecting();
        };
        h.quit = [&] { quit = true; };
        h.icon = [&](const std::string& id, const Image* image) {
            if (image && lobby && lobby->scene) lobby->scene->renderer.parts().textures.add(id, *image);
        };
        h.serversFile = home / "servers.dat", h.servers = servers, h.recent = recent;
        h.username = shell.account.name, h.user = shell.account.id.value_or(Uuid{}), h.blocked = blocked, h.version = APP_NAME " " APP_VERSION " (Minecraft " MC_NAME ")", h.update = update;
        return h;
    };
    auto reconnect = [&](Play& session) {
        auto plan = session.finish();
        if (!plan.delay()) return plan;
        const auto& old = session.target;
        Play::Target to{old.server, old.host, old.port, false, false, false, {}, old.properties, {}, old.from};
        const int attempt = session.attempt + 1;
        const auto first = parseServerAddress(old.server.ip);
        const auto elsewhere = [&](const auto& at) { return at && (at->host != old.host || at->port != old.port || at->properties != old.properties); };
        plan.moved = elsewhere(first), plan.passed = elsewhere(old.from);
        if (!options.hideServerAddress) plan.first = old.server.ip, plan.last = old.from ? old.from->name() : std::string();
        else if (old.server.name != old.server.ip) plan.first = old.server.name;
        // 놀던 서버가 아닌 곳으로는 바로 가도 된다. 서로 보내고 끊는 서버들 사이를 쉬지 않고 돌지는 않게 30초에 한 번만
        plan.now = plan.delay() == 0 && !session.attempt && (plan.home() || plan.back()) && seconds() - hopped > 30;
        plan.connect = [&, attempt, to = std::move(to), first, where = plan, id = shell.account.id, name = shell.account.name]() mutable {
            if (!lobby || play || next || *blocked || renewing || shell.account.id != id || shell.account.name != name) return;
            if (accounts && (!accounts->active() || accounts->active()->id != id || !accounts->active()->fresh())) return;
            const auto go = [&](const auto& at) { to.host = at.host, to.port = at.port, to.properties = at.properties, to.from.reset(); };
            if (where.home()) go(*first);
            else if (where.back()) go(ServerTarget(*to.from));
            tabs->resume(), enter(to);
            next->attempt = attempt;
            connecting();
        };
        return plan;
    };
    // 월드 밖의 배경. 화면과 로비가 바뀌어도 각도가 이어진다 (GameRenderer.panorama)
    std::function<void(GuiGraphics&)> panorama = [&, turned = 0.f](GuiGraphics& g) mutable {
        turned = mth::wrapDegrees(turned + float(shell.frameSeconds * 20 * options.panoramaScrollSpeed) * .1f);
        if (lobby && lobby->scene) lobby->scene->pictures.panorama(g, -turned);
    };
    auto openLobby = [&](std::shared_ptr<Baked> words = nullptr) {  // words: 뒤에 있는 세션의 로비다. 그림 없이 이 팩의 글꼴과 말로만 만든다
        play.reset();
        lobby = std::make_unique<WorldView>(shell);
        lobby->ui.host.saveControls = shell.save;
        lobby->ui.fallback = [&] { return titleScreen(lobby->ui.host, lobbyHooks()); };
        lobby->ui.host.panorama = std::ref(panorama);
        if (words) lobby->rest(std::move(words));
        else lobby->load();
        if (!plain) lobby->ui.global = [&](int key, bool) {
            static const int kFull = options.keys.find("key.fullscreen"), kShot = options.keys.find("key.screenshot");
            if (key == options.keys[kFull].key) return display.toggle(), true;
            if (key == options.keys[kShot].key) return shot = true;
            return false;
        };
    };
    const auto arrived = [&] {  // 들어가는 중이던 것이 월드에 들어갔다
        auto global = lobby ? lobby->ui.global : play->view.ui.global;
        if (next->board) next->view.toasts.inherit(*std::exchange(next->board, nullptr));
        lobby.reset();
        play = std::move(next);
        using C = addons::Controls;
        const auto chosen = [&to = play->target] { const auto a = parseServerAddress(to.server.ip); return a && a->host == to.host && a->port == to.port && a->properties == to.properties; };  // 넘겨진 서버로 다시 이은 것은 고른 것이 아니다
        if ((C::serverRecent || C::serverSort == C::Recent) && play->target.replay.empty() && !play->target.transferred && !play->target.server.lan && chosen()) recent->joined(play->target.server.ip);
        play->stage = &play->view.ui;
        play->view.ui.global = std::move(global);
        play->openOptions = [&] { play->view.ui.open(optionScreen(play->view.ui.host, OptionPage::Main, optionHooks([&] { play->pause(); }, true))); };
    };
    const auto known = [&](const std::string& to) {
        const ServerData* s = servers->find(to);
        return s ? *s : ServerData(to, to);
    };
    tabs = std::make_unique<Tabs>(shell, Tabs::Front{lobby, play, next}, Tabs::Hooks{
        [&] { openLobby(); }, [&] { lobby->ui.open(multiplayerScreen(lobby->ui.host, lobbyHooks())); }, [&](const std::string& to) { lobbyHooks().join(known(to)); }, arrived,
        [&](Play::Target to, std::shared_ptr<Baked> words) {
            if (accounts && shell.account.id) for (const auto& p : accounts->list) if (p.id == *shell.account.id) shell.account = {p.name, p.id, p.token};  // 그사이에 토큰을 새로 받았을 수 있다
            next.reset(), openLobby(std::move(words));
            enter(std::move(to)), connecting();
        },
        [&](int& current) {
            std::vector<std::string> names;
            if (!accounts || accounts->list.size() < 2) return names;
            for (std::size_t i = 0; i < accounts->list.size(); i++) names.push_back(accounts->list[i].name), current = accounts->active() == &accounts->list[i] ? int(i) : current;
            return names;
        },
        [&](const std::string& name) {
            Play::Target to;
            to.server.name = name, to.replay = home / Recording::kFolder / fs::u8path(name + Recording::kEnding);
            enter(std::move(to)), connecting();
        },
        [&](int i) { if (i < int(accounts->list.size())) accounts->choose(std::size_t(i)), useAccount(); },
        [&] {  // 앞으로 온 탭의 계정이 이제 쓰는 계정이다. 다시 이을 때 이것을 본다
            if (accounts && shell.account.id) for (std::size_t i = 0; i < accounts->list.size(); i++) if (accounts->list[i].id == *shell.account.id) accounts->choose(i);
        },
        [&] { addonPacks = true, prunePacks(), choosePacks(); }});
    openLobby();
    if (plain) lobby->ui.debugKey = nullptr;  // 런처에는 F3 이 없다. F3+T 로 그림을 다시 읽으면 화면이 쥔 것(고른 스킨, 아이콘)이 사라진다
    if (accounts) useAccount();
    else if (installed) judge();
    if (!accounts) logFile("Setting user: %s", shell.account.name.c_str());
    if (plain) {
        if (scripted && !atLobby) return std::puts("대본에는 주소나 --lobby 가 필요함"), 2;
        openLauncher(readNote(), {});
    } else if (accounts && (refused || !accounts->active() || accounts->active()->refresh.empty())) {
        toLauncher(refused);
    } else if (address.empty()) {
        if (!scripted || atLobby) lobby->ui.open(titleScreen(lobby->ui.host, lobbyHooks()));
        else return std::puts("대본에는 주소나 --lobby 가 필요함"), 2;
    } else {
        ServerData s(address, address);
        if (scripted) s.pack = ServerData::Pack::Enabled;
        if (const ServerData* old = servers->find(address)) s = *old;
        lobbyHooks().join(std::move(s));
    }

    std::vector<float> times;  // 지난 stats 뒤로 프레임마다 이 스레드가 쓴 CPU 시간(ms)
    auto report = [&] {
        if (times.empty()) return;
        std::sort(times.begin(), times.end());
        double sum = 0;
        for (const float t : times) sum += double(t);
        PROCESS_MEMORY_COUNTERS_EX m{};
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof m);
        const Terrain::Stats s = now().scene ? now().scene->renderer.terrainStats() : Terrain::Stats{};
        static double last = 0;
        const double fps = double(times.size()) / (seconds() - last);
        last = seconds();
        std::printf("초당 %.1f · 프레임 %zu개, 한 프레임의 CPU 평균 %.2f ms, 가운데 %.2f, 느린 1%% %.2f, 가장 느린 %.2f · 메모리 %zu MB · 구역 %d 면 %dk 엔티티 %zu · 지형 %s\n", fps, times.size(), sum / double(times.size()), double(times[times.size() / 2]),
                    double(times[times.size() * 99 / 100]), double(times.back()), m.PrivateUsage >> 20, s.visible, s.quads / 1000, now().game.entities.size(), now().scene && now().scene->renderer.busy() ? "만드는 중" : "완성");
        if (const auto& all = now().game.entities; all.size() <= 8) all.each([](const Entity& e) { std::printf("   엔티티 %d %s %.2f %.2f %.2f\n", e.id, entityType(e.type).name.c_str(), e.pos[0], e.pos[1], e.pos[2]); });
        profileReport(int(times.size()));
        device.gpuReport(), device.timing = true;
        std::fflush(stdout);
        times.clear();
    };

    if (!plain && std::thread::hardware_concurrency() > 4) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);  // Minecraft.run: 지형을 만드는 스레드가 이 스레드를 밀어내지 않게
    gpu::TexturePtr color, depth;
    double reported = 0, begun = -1, due = 0, touched = 0, last = 0;
    std::string titled;
    std::size_t step = 0;
    std::unique_ptr<Sampler> sampler;  // 대본의 sample: 다음 stats 까지 어디서 시간을 쓰는지 적는다
    std::string samplePath;
    std::vector<std::pair<int, int>> held;  // 대본의 hold: 단추와 남은 틱
    double spin = 0, spinRate = 0, spun = 0;   // 대본의 spin: 마우스를 계속 돌린다 (초당 각도, 초당 알림 수). 진짜 마우스는 초당 수백에서 수천 번 알린다
    struct FrameLog { std::string file; std::vector<std::vector<float>> rows; std::vector<double> before; double last = 0; };
    std::unique_ptr<FrameLog> frameLog;        // 대본의 frames: 프레임마다 걸린 시간과 어디서 썼는지를 적는다
    bool rung = false;  // 런처의 종이 울렸다
    int behind = 0;     // 런처가 뒤에서 그린 횟수
    while (!quit) {
        // ---- 대본 ----
        if (begun < 0 && ((atLobby && lobby) || (play && play->session && play->session->playerLoaded && !play->view.scene->renderer.busy()))) begun = seconds(), std::puts(atLobby ? "로비 준비됨" : "월드 준비됨"), std::fflush(stdout);
        if (scripted) for (const std::string& line : Typed::get().take()) for (Step& s : readScript("0 " + line)) script.push_back(std::move(s));
        for (; begun >= 0 && step < script.size() && seconds() - begun >= script[step].at; step++) {
            const Step& s = script[step];
            auto press = [&](int key, bool down) { window.pretend(keyEvent(key, down)); };
            auto point = [&](const std::string& x, const std::string& y) {  // GUI 좌표 -> 창 좌표
                const auto [w, h] = window.points();
                WindowEvent e{WindowEvent::Move};
                const auto [ox, oy] = window.mouse();
                e.x = std::stof(x) * float(w) / float(std::max(1, now().ui.width)), e.y = std::stof(y) * float(h) / float(std::max(1, now().ui.height));
                e.dx = e.x - ox, e.dy = e.y - oy;
                window.pretend(std::move(e));
            };
            if (s.what == "down" || s.what == "up") press(keyNamed(s.first), s.what == "down");
            else if (s.what == "tap") press(keyNamed(s.first), true), press(keyNamed(s.first), false);
            else if (s.what == "hold") press(keyNamed(s.first), true), held.push_back({keyNamed(s.first), std::stoi(s.second)});  // 그만큼의 틱 동안
            else if (s.what == "look") {  // 절대 방향
                if (Entity* me = now().game.entities.find(now().game.playerId)) me->yRot = me->oldYRot = me->headYRot = me->oldHeadYRot = std::stof(s.first), me->xRot = me->oldXRot = std::stof(s.second);
            } else if (s.what == "close") {  // 떠 있는 화면이 있으면 닫는다
                if (now().ui.now()) press(keyNamed("esc"), true), press(keyNamed("esc"), false);
            } else if (s.what == "drop") {  // 창에 파일을 끌어다 놓는다
                WindowEvent e{WindowEvent::Drop};
                e.text = s.second.empty() ? s.first : s.first + " " + s.second;
                window.pretend(std::move(e));
            } else if (s.what == "wheel") {
                WindowEvent e{WindowEvent::Wheel};
                e.y = std::stof(s.first);
                window.pretend(std::move(e));
            }
            else if (s.what == "mouse") point(s.first, s.second);
            else if (s.what == "click") point(s.first, s.second), press(-1, true), press(-1, false);
            else if (s.what == "type") {
                WindowEvent e{WindowEvent::Text};
                e.text = s.second.empty() ? s.first : s.first + " " + s.second;
                window.pretend(std::move(e));
            } else if (s.what == "turn") {
                window.grabMouse(true);
                WindowEvent e{WindowEvent::Move};
                e.dx = float(std::stod(s.first) / 0.15 / PlayerControl::mouseScale(options.mouseSensitivity)), e.dy = float(std::stod(s.second) / 0.15 / PlayerControl::mouseScale(options.mouseSensitivity));
                window.pretend(std::move(e));
            } else if (s.what == "shot") shot = true, shotName = s.first;
            else if (s.what == "debug") {  // F3 의 항목 하나(all 이면 모두)를 늘 켜거나 끈다: debug chunk_borders on
                for (int i = 0; i < int(DebugScreen::Id::Count); i++)
                    if (const auto id = DebugScreen::Id(i); s.first == "all" || DebugScreen::name(id) == "minecraft:" + s.first || DebugScreen::name(id) == s.first)
                        now().debug.setStatus(id, s.second == "on" ? DebugScreen::Status::AlwaysOn : DebugScreen::Status::Never);
            }
            else if (s.what == "stats") sampler.reset(), report();
            else if (s.what == "heap") heapCensus(s.first.c_str());
            else if (s.what == "spin") spin = std::stod(s.first), spinRate = std::stod(s.second), spun = seconds();
            else if (s.what == "frames") {
                if (frameLog) {
                    std::ofstream out(fs::u8path(frameLog->file), std::ios::binary);
                    out << "t\tms";
                    for (const auto* stage : profileStages()) out << '\t' << stage->name;
                    for (const auto& row : frameLog->rows) for (std::size_t i = 0; i < row.size(); i++) out << (i ? '\t' : '\n') << row[i];
                    frameLog.reset(), std::puts("프레임 기록 끝"), std::fflush(stdout);
                }
                if (s.first != "-") frameLog = std::make_unique<FrameLog>(), frameLog->file = s.first, frameLog->last = seconds();
            }
            else if (s.what == "slice") Replay::slice = std::stod(s.first);  // 다시 보기가 한 프레임에 쓰는 시간. 0 이면 하나씩이라 옮기는 도중을 오래 볼 수 있다
            else if (s.what == "sample") samplePath = s.first, sampler = std::make_unique<Sampler>(samplePath.c_str());
            else if (s.what == "quit") quit = true;
            else if (s.what == "pane") {  // pane 번호 파일|click|close: 세션을 보기만 하는 창
                if (const auto seen = tabs->poke(std::stoi(s.first), s.second); seen && s.second.find('.') != s.second.npos) {
                    Image picture{seen->width, seen->height, device.read(*seen)};
                    picture.flipVertically();
                    for (std::size_t i = 3; i < picture.rgba.size(); i += 4) picture.rgba[i] = 255;
                    picture.save(fs::u8path(s.second)), std::printf("창 %d %d\n", seen->width, seen->height);
                } else std::puts(seen ? "창" : "창 없음");
            }
            else if (s.what == "tab") {  // tab open 주소, tab show 번호, tab close 번호, tab list
                if (s.first == "open") tabs->trust(s.second), tabs->open(s.second);
                else if (s.first != "list") s.first == "show" ? tabs->show(std::stoi(s.second)) : tabs->close(std::stoi(s.second));
                for (const addons::Tab& t : tabs->list()) std::printf("탭\t%d\t%s\t%s\t%s\t%d\t%d\t%s\n", t.id, t.name.c_str(), t.address.c_str(), t.state, t.front, t.unread, t.reason.c_str());
                std::puts("탭 끝");
            }
            else throw std::runtime_error("모르는 일: " + s.what);
        }

        // ---- 입력 ----
        if (spinRate > 0) for (; spun < seconds(); spun += 1 / spinRate) {
            WindowEvent e{WindowEvent::Move};
            e.dx = float(spin / spinRate / 0.15 / PlayerControl::mouseScale(options.mouseSensitivity)), e.dy = float(std::sin(spun * 2) * double(e.dx) * 0.3);
            window.pretend(std::move(e));
        }
        display.frame();
        std::vector<WindowEvent> events = window.poll();
        const double cpu = scripted ? cpuMillis() : 0;
        for (const WindowEvent& e : events) quit = quit || e.kind == WindowEvent::Quit;
        if (!events.empty()) touched = seconds();
        if (tabs->any()) tabs->input(events);
        now().ui.input(events);
        if (tabs->busy()) display.frame();  // 방금 시킨 설정은 지금 세션의 것이다. 세션이 바뀌거나 끊기기 전에 옮긴다
        if (!plain) korean = options.lang == "ko_kr";

        // ---- 영상: 다시 보기를 한 장씩 (film.h) ----
        if (film || (play && play->reel.film)) {
            const auto order = play && !play->ending ? play->reel.film : nullptr;
            if (film && (film->order != order || order->cancel || film->shot())) {
                film->stop(), developing.push_back(std::move(film));
                if (order && (order->cancel || order->state != order->kExporting)) play->reel.film.reset();
            } else if (!film && order && !order->cancel && play->arrived() && play->view.scene) film = Film::begin(device, order, play->reel);
        }
        if (play) play->view.tape(film && play->reel.film == film->order && film->order->sound);  // 찍는 동안 이 세션의 소리는 스피커가 아니라 영상으로 간다. 첫 장을 정하기 앞에
        if (film) {
            if (film->order->sound && !film->ears) film->ears = [&](int frames) { return play->view.scene->sound.render(frames); };
            film->hold(!play->view.reloading()), film->next(play->reel);
        }
        if (!developing.empty()) developing.erase(std::remove_if(developing.begin(), developing.end(), [](const auto& f) { return f->developed(); }), developing.end());

        // ---- 시간 (DeltaTracker): 이번 프레임에 돌릴 틱. 서버가 틱을 늦추면(/tick rate) 따라 늦어진다 ----
        const Sight::Timing* clock = &now().timing();
        int ticks = now().timing().advance(shell.millis());
        if (next) next->view.timing().advance(shell.millis());

        // ---- 서버 ----
        { PROFILE("패킷"); if (play) play->receive(0.01); if (next) next->receive(0.01); }
        if (restriction.valid() && restriction.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            *blocked = restriction.get();
            if (*blocked && lobby) lobby->ui.refresh();
        }
        if (updater->state() == update::Updater::Available && update->empty()) {
            *update = "new";
            if (lobby && !plain) lobby->ui.refresh();
        }
        if (plain && (std::exchange(rung, false) || WaitForSingleObject(bell.get(), 0) == WAIT_OBJECT_0)) {  // 런처를 또 켰거나, 게임이 돌려보냈다
            window.raise();
            if (const auto why = readNote()) knocked = why;
        }
        if (renewing && renewing->done()) {
            const auto done = std::move(renewing);
            const auto failed = done->player() ? std::nullopt : std::optional(done->why());
            if (done->player()) {
                if (accounts->active() && accounts->active()->id == done->player()->id) accounts->remember(*done->player()), useAccount();  // 그사이 다른 계정을 골랐으면 버린다. 게임이 켤 때 다시 받는다
            } else if (plain) {
                if (failed == login::Why::Expired) knocked = failed;
            } else if (failed == login::Why::Network || failed == login::Why::Service) {  // 잠깐 안 되는 것. 들어가려던 참이면 알리고 목록으로 돌아간다
                if (postponed && lobby) {
                    Play::Ending end;
                    end.title = Component::translatable("connect.failed"), end.reason = Component::translatable("disconnect.loginFailedInfo.serversUnavailable");
                    postponed.reset(), tabs->bare(), lobby->ui.open(end.screen(lobby->ui.host, [&] { lobby->ui.open(multiplayerScreen(lobby->ui.host, lobbyHooks())); }));
                }
            } else {  // 비밀번호를 바꿨거나 오래 켜지 않았다
                postponed.reset(), toLauncher(failed);
            }
            if (postponed && lobby) {
                const ServerData server = *std::exchange(postponed, std::nullopt);
                join(server);
                if (next) lobby->ui.open(connectingScreen(lobby->ui.host, [&] { return next ? next->status() : Component(); }, [&] { if (next) next->leave(); lobby->ui.open(multiplayerScreen(lobby->ui.host, lobbyHooks())); }, lobbyHooks()));
            }
        }
        if (knocked && !*occupied) openLauncher(std::exchange(knocked, std::nullopt), {});
        if (next && next->ending) {  // 들어가지 못했다
            auto plan = reconnect(*next);
            const Play::Ending end = *next->ending;
            const Play::Target target = next->target;
            const int attempt = next->attempt;
            next.reset();
            const auto home = std::exchange(returning, std::nullopt);
            if (end.transfer) enter(target.moved(*end.transfer, false)), next->attempt = attempt;  // 다시 잇던 것은 넘겨져도 다시 잇는 중이다
            else if (home && end.asked) enter(*home), connecting();  // 여기서 또 취소하면 서버 목록이다
            else if (tabs->any() && tabs->ended(end, now().ui.host.language)) {}
            else if (!end.asked) lobby->ui.open(end.screen(lobby->ui.host, [&] { lobby->ui.open(multiplayerScreen(lobby->ui.host, lobbyHooks())); }, std::move(plan)));
            if (!end.asked && !end.transfer && scripted && !atLobby && !tabs->any()) throw std::runtime_error("들어가지 못함");
        }
        if (next && next->arrived()) {
            if (!next->target.transferred) display.entered();  // 다른 서버가 넘긴 것은 놀던 도중이다
            arrived(), touched = seconds();
        }
        if (play && play->ending) {
            auto plan = reconnect(*play);
            const Play::Ending end = *play->ending;
            const auto hold = play->hold;
            if (hold && play->session) play->target.cookies = play->session->cookies, play->target.warned |= play->view.toasts.warned();
            const Play::Target target = play->target;
            const bool back = play->returns;
            const bool elsewhere = tabs->any() && !end.transfer && tabs->ended(end, play->view.ui.host.language);  // 다른 탭이 앞으로 왔다
            if (!elsewhere) openLobby();
            if (elsewhere) {
            } else if (hold && !end.asked && !end.transfer && !end.denied) {  // 넘어갈지 묻는 동안 끊겼다. 물음은 남는다
                lobby->ui.open(menus::transfer(lobby->ui.host, hold->name(), [&, back, target, there = target.moved(*hold)](int what) mutable {
                    if (what >= 2) return void(lobby->ui.open(multiplayerScreen(lobby->ui.host, lobbyHooks())));
                    if (what == 1) there.quiet = true, there.cookies.clear();
                    tabs->resume();
                    if (back) return hop(std::move(there), true, target);
                    enter(std::move(there)), connecting();
                }));
            } else if (end.transfer) {
                Play::Target there = target.moved(*end.transfer);
                if (end.quiet) there.quiet = true, there.cookies.clear();
                hop(std::move(there), back, target);
            } else if (end.asked) {
                lobby->ui.open(multiplayerScreen(lobby->ui.host, lobbyHooks()));
            } else {
                if (plan.now && (plan.home() || plan.back())) plan.connect();  // 그사이 "stop" 에서 꺼진 애드온의 부탁은 듣지 않는다
                if (next) hopped = seconds();
                else {  // 바로 가려다 못 들어갔으면(로그인을 이어 가는 중) 여기서 3초를 센다
                    lobby->ui.open(end.screen(lobby->ui.host, [&] { lobby->ui.open(multiplayerScreen(lobby->ui.host, lobbyHooks())); }, std::move(plan)));
                    if (scripted && !atLobby && !tabs->any()) throw std::runtime_error("서버에서 끊김");
                }
            }
        }
        if (reload) {
            const bool cover = addons::Controls::packScreen;  // 애드온도 다시 시작하면서 부탁한 것을 잊는다
            reload = false, addons::reload(), addons::Controls::packScreen = cover;
            tabs->repack();
            now().reload(play ? play->serverPacks() : std::vector<std::shared_ptr<Pack>>());
        }
        if (tabs->busy()) tabs->run();
        if (play) play->frame();
        if (next) next->frame();

        // ---- 틱 ----
        if (clock != &now().timing()) ticks = 0;  // 방금 다른 세계로 넘어왔다
        for (; ticks > 0; ticks--) {
            for (auto& [key, left] : held) if (left-- == 0) now().ui.input({keyEvent(key, false)});
            held.erase(std::remove_if(held.begin(), held.end(), [](const auto& h) { return h.second < 0; }), held.end());
            if (play) play->tick();
            else lobby->tick();
            if (scripted) std::fflush(stdout);  // 대본이 낸 글
        }
        now().ui.settle();
        if (playTime) playTime->tick((play && play->joined() && play->target.replay.empty()) || tabs->playing(), seconds());

        // ---- 그리기 ----
        const auto [w, h] = window.size();
        const bool away = w <= 0 || h <= 0 || (window.resting() && !scripted);
        const gpu::TexturePtr* picture = nullptr;  // 찍는 중이면 창에 보일 것
        if (film && play && play->reel.film == film->order && play->view.scene && !play->view.reloading()) {  // 창을 내려 두어도 계속한다
            const auto there = [&] { return play->arrived() && !play->reel.goal && film->order->there; };  // 세계가 그 시각이고 서버의 팩까지 걸렸다
            if (!film->room()) {
            } else if (!there()) Sleep(1);
            else {
                Renderer& renderer = play->view.scene->renderer;
                const bool before = renderer.busy();
                try {
                    play->view.film(film->color, film->depth, play->view.frameTime(), viewSeconds(), film->order->hud);
                    film->drawn(there(), play->view.game.tweaks.hidden[ViewTweaks::Level] || (!before && !renderer.busy()));
                } catch (const std::exception& e) {
                    logWarn("The video was given up: %s", e.what());
                    film->order->fail("not enough graphics memory");
                }
            }
            if (picture = away ? nullptr : film->peek(); !picture) { device.submit(); continue; }
        }
        if (away) {  // 보이지 않는다. 틱과 통신만 이어 간다 (초당 10번)
            now().unseen();
            Sleep(100);
            continue;
        }
        if (!color || color->width != w || color->height != h) {
            color = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, w, h, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
            depth = device.createTexture(VK_FORMAT_D32_SFLOAT, w, h, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
            now().stale = true;
        }
        const double shown = viewSeconds();
        shell.frameSeconds = shown - std::exchange(last, shown);
        if (picture) now().monitor(color, depth, *picture);
        else now().render(color, depth, now().frameTime(), shown);
        if (shell.shown != color) shell.shown = color;
        if (shot) {
            shot = false;
            const bool mine = shotName.empty();  // F2 로 찍었다 (Screenshot.grab)
            if (mine) {
                const std::time_t t = std::time(nullptr);
                std::tm local{};
                localtime_s(&local, &t);
                char stem[32];
                std::strftime(stem, sizeof stem, "%Y-%m-%d_%H.%M.%S", &local);
                fs::path to = home / "screenshots" / (std::string(stem) + ".png");
                const auto taken = [&] { return fs::exists(to) || std::any_of(savings.begin(), savings.end(), [&](const Saving& s) { return s.file == to; }); };
                for (int n = 1; taken(); n++) to = home / "screenshots" / (std::string(stem) + "_" + std::to_string(n) + ".png");
                shotName = to.u8string();
            }
            Image picture;
            picture.width = w, picture.height = h, picture.rgba = device.read(*color);
            const bool save = !mine || !addons::Controls::screenshot || addons::Controls::screenshot(picture);
            auto write = [picture = std::move(picture), file = fs::absolute(fs::u8path(shotName))]() mutable {
                fs::create_directories(file.parent_path());
                picture.flipVertically();
                for (std::size_t i = 3; i < picture.rgba.size(); i += 4) picture.rgba[i] = 255;
                picture.save(file);
            };
            if (mine && save) savings.push_back({fs::u8path(shotName), std::async(std::launch::async, [write = std::move(write)]() mutable {
                try { write(); } catch (const std::exception& e) { return std::string(e.what()); }
                return std::string();
            })});
            else if (!mine) write(), std::printf("사진 %s\n", shotName.c_str());
            shotName.clear();
        }
        while (!savings.empty() && savings.front().done.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            const fs::path file = fs::absolute(savings.front().file);
            const std::string why = savings.front().done.get();
            savings.erase(savings.begin());
            if (why.empty()) {
                now().ui.host.files.insert(file.u8string());
                Nbt click;
                click.type = Nbt::Compound;
                for (const auto& [key, value] : {std::pair<std::string, std::string>{"action", "open_file"}, {"path", file.u8string()}}) {
                    Nbt text;
                    text.type = Nbt::String, text.text = value;
                    click.fields.emplace_back(key, std::move(text));
                }
                Component name = Component::literal(file.filename().u8string());
                name.style.underlined = true, name.style.clickEvent = std::make_shared<const Nbt>(std::move(click));
                now().hud.hud.addChat(Component::translatable("screenshot.success", {std::move(name)}));
                if (addons::Controls::screenshotSaved) addons::Controls::screenshotSaved("/screenshots/" + file.filename().u8string());
            } else {
                now().hud.hud.addChat(Component::translatable("screenshot.failure", {Component::literal(why)}));
            }
        }
        if (scripted) times.push_back(float(cpuMillis() - cpu));
        const bool free = !capped;
        device.mark("화면 글자");
        { PROFILE("내보내기"); screen.present(*color, w, h, !free && !scripted && !film && options.enableVsync); }
        shell.presentMode = screen.mode();

        // ---- 프레임 상한 (FramerateLimitTracker). 창이 없는 시험은 초당 60장까지 ----
        // 월드가 없으면 60이다. 접속이 있어도 서버가 설정 단계로 돌려보냈으면(다른 서버로 옮기며 팩을 받는 동안) 월드가 없다: 빈 화면을 초당 수천 장 그리지 않는다
        const double idle = seconds() - touched;
        const bool afk = options.get("inactivityFpsLimit") == "\"afk\"";
        shell.frameLimit = window.resting() || (afk && idle > 600) ? 10 : afk && idle > 60 ? std::min(options.maxFps, 30) : play && play->joined() ? options.maxFps : 60;
        if (addons::Controls::backgroundFps && !window.focused()) shell.frameLimit = std::min(shell.frameLimit, std::min(addons::Controls::backgroundFps, 259));  // 260 은 상한이 없다는 뜻이다
        const int limit = free || film ? 0 : scripted ? 60 : shell.frameLimit >= 260 ? 0 : shell.frameLimit;
        if (limit) {
            due = std::max(due + 1.0 / limit, seconds());
            const double wait = due - seconds();
            if (wait > 0.002) Sleep(DWORD((wait - 0.001) * 1000));
            while (seconds() < due) YieldProcessor();
        }

        if (window.focused()) behind = 0;
        if (plain && !scripted && !window.focused()) {  // 런처가 뒤에 있다. 게임의 그래픽카드를 뺏지 않게 초당 네 번만 그린다. 마우스가 오거나 종이 울리면 바로 깬다
            if (++behind == 12) EmptyWorkingSet(GetCurrentProcess());  // 메모리도 돌려준다. 그리는 데 쓰는 것만 다시 들어온다
            const HANDLE wake = bell.get();
            Sleep(15), rung = MsgWaitForMultipleObjects(1, &wake, FALSE, 235, QS_ALLINPUT) == WAIT_OBJECT_0;
        }

        if (frameLog) {
            const double t = seconds();
            const auto& stages = profileStages();
            frameLog->before.resize(stages.size(), 0);
            std::vector<float> row{float(t), float((t - frameLog->last) * 1000)};
            for (std::size_t i = 0; i < stages.size(); i++) row.push_back(float(stages[i]->wall - frameLog->before[i])), frameLog->before[i] = stages[i]->wall;
            frameLog->last = t, frameLog->rows.push_back(std::move(row));
        }
        if (shown - reported >= 1) {
            std::string title = plain ? APP_NAME : APP_NAME " " MC_NAME;  // Minecraft.createTitle 에서 이름만 우리 것으로
            if (const Language* words = now().ui.host.language; words && play) {
                const auto it = words->entries.find("title.multiplayer.other");
                title += " - " + (it == words->entries.end() ? std::string("Multiplayer (3rd-party Server)") : it->second);
            }
            if (title = display.title(title); title != titled) window.setTitle(titled = title);
            reported = shown;
        }
    }
    if (const auto& p = window.placement; !plain && !scripted) std::ofstream(sizeFile) << p.width << ' ' << p.height << ' ' << p.maximized << '\n';
    device.waitIdle();
    logFile("Stopping!");
    device.hurry = true;
    return 0;
} catch (const install::Cancelled&) {
    return 0;
} catch (const std::exception& e) {
    logError("Stopped: %s", e.what());
    if (!watched) {
        if (crashFile[0]) install::report(fs::path(crashFile).parent_path().parent_path(), e.what());
        MessageBoxW(nullptr, fs::u8path(std::string(phrase(APP_NAME " has crashed.\n\n", APP_NAME "가 비정상적으로 종료되었습니다.\n\n")) + e.what()).c_str(), L"" APP_NAME, MB_ICONERROR);
    }
    return 1;
}
