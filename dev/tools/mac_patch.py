# 맥의 빌드가 베낀 소스에서만 바꾸는 자리 (mac_build.py). 윈도우의 소스는 그대로 둔다
#   EVERY: 모든 파일에서 (정규식, 새 글) · PATCH: 파일마다 (옛 글, 새 글). 꼭 한 번 나와야 한다 · CUT: 파일마다 (여기부터, 여기까지, 새 글). 둘 다 지운다
EVERY = [(r'\.native\(\)', '.wstring()')]  # 맥의 fs::path 는 안에 char 를 든다
PATCH = {
    'app/verify_instances.cpp': [('copied.wstring() + L"\\\\"', 'copied.wstring() + L"/"')],  # 폴더를 조금 다르게 적는 법
    'log.cpp': [('    if (_wstat64(old.c_str(), &file) != 0) return;\n', '    if (_wstat64(old.c_str(), &file) != 0 || !mac::idle(old)) return;  // 다른 창이 쓰는 중이면 그대로 둔다\n'), ('#include "log.h"\n', '#include "log.h"\n#include "mac/mac.h"\n')],
    # 키체인이 거절하면 잠긴 글을 그대로 다시 적는다. 그러지 않으면 거절 한 번에 저장한 로그인이 모두 지워진다
    'login.h': [('    std::int64_t expires = 0;      // token 이 끝나는 때 (1970 부터의 초)\n', '    std::int64_t expires = 0;      // token 이 끝나는 때 (1970 부터의 초)\n    std::string sealed;            // 풀지 못한 잠긴 글\n')],
    'accounts.cpp': [('p.refresh = plain.substr(b + 1);\n', 'p.refresh = plain.substr(b + 1);\n            else p.sealed = saved.string("secret", {});\n'),
                     ('        text += std::string(&p == list.data()', '        const std::string secret = p.refresh.empty() ? p.sealed : locked(std::to_string(p.expires) + " " + p.token + " " + p.refresh);\n        if (secret.empty() && !p.refresh.empty()) return;  // 잠그지 못했다. 전에 적은 것을 그대로 둔다\n        text += std::string(&p == list.data()'),
                     ('(p.refresh.empty() ? "" : locked(std::to_string(p.expires) + " " + p.token + " " + p.refresh))', 'secret')],
    'transient_blocks_spawner.cpp': [('#include "transient_blocks.h"\n', '#include "transient_blocks.h"\n#include <cstdlib>\n#include <fstream>\n#include <string>\n#include <vector>\n')],
    'gpu.h': [('class RenderPass {\npublic:\n    struct Color { const Texture* texture = nullptr; std::optional<std::array<float, 4>> clear; };\n    struct Depth { const Texture* texture = nullptr; std::optional<float> clear; };\n',
               'struct PassColor { const Texture* texture = nullptr; std::optional<std::array<float, 4>> clear; };\nstruct PassDepth { const Texture* texture = nullptr; std::optional<float> clear; };\nclass RenderPass {\npublic:\n    using Color = PassColor;\n    using Depth = PassDepth;\n')],
    'app/client.cpp': [('settings->load(exe.parent_path() / "launcher.json")', 'settings->load(mc::mac::root() / "launcher.json")'),
                       ('"/releases/latest", APP_NAME ".exe")', '"/releases/latest", APP_NAME "-mac.zip")'), ('#include "crash.h"\n', '#include "../mac/app_crash.h"\n#include "../mac/mac.h"\n'), ('#include "sampler.h"\n', '#include "../mac/app_sampler.h"\n'),
                       ('L"\\" " + PathGetArgsW(GetCommandLineW())', 'L"\\" " + mc::mac::args(argc, argv)'),
                       ('    if (!plain) SetCurrentProcessExplicitAppUserModelID(L"" APP_NAME ".Game");', '')],
    'gpu.cpp': [('    check(volkInitialize(), "opening vulkan-1.dll");\n', '    if (const auto entry = mc::mac::vulkan()) volkInitializeCustom(entry);\n    else throw std::runtime_error("MoltenVK could not be opened");\n'),
                ('    if (d->counted) deviceExtensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);\n', '    if (d->counted) deviceExtensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);\n    if (offers("VK_KHR_portability_subset")) deviceExtensions.push_back("VK_KHR_portability_subset");  // MoltenVK 는 이것을 켜라고 한다\n'),
                ('#include "gpu.h"\n', '#include "gpu.h"\n#include "mac/mac.h"\n')],
    # 바닐라의 InputQuirks: 맥에서는 글을 다루는 단축키가 Ctrl 이 아니라 Command 다(3072). Ctrl 도 그대로 듣는다 · Shift 를 누르고 굴리면 맥이 가로로 바꿔 준다 · 키의 이름
    'screen.h': [('bool control() const { return bits & 192; }', 'bool control() const { return bits & (192 | 3072); }')],
    'window.cpp': [('SDL_PROP_WINDOW_WIN32_HWND_POINTER', 'SDL_PROP_WINDOW_COCOA_WINDOW_POINTER'),
                   ('                w.x = e.wheel.x, w.y = e.wheel.y;\n', '                w.x = e.wheel.x, w.y = e.wheel.y;\n                if (w.y == 0 && w.x != 0 && (SDL_GetModState() & SDL_KMOD_SHIFT)) w.y = -w.x, w.x = 0;\n')],
    'key_binds.cpp': [('        if (id == "key.keyboard.left.win" || id == "key.keyboard.right.win") id += "dows";\n',
                       '        for (const auto& [from, to] : std::initializer_list<std::pair<std::string, const char*>>{{"win", "command"}, {"alt", "option"}}) if (id == "key.keyboard.left." + from || id == "key.keyboard.right." + from) { id.replace(id.size() - 3, 3, to); break; }\n')],
    'addons/shaders/cache.cpp': [('previous=std::min(stored,fs::file_size(path))', 'previous=std::min<std::uint64_t>(stored,fs::file_size(path))'), ('stored-=std::min(n,stored)', 'stored-=std::min<std::uint64_t>(n,stored)')],
    'addons/addons.cpp': [(' || type == fs::file_type::junction', '')],
    'server_list.cpp': [('std::ofstream f(temp, std::ios::binary);', 'std::ofstream f(std::filesystem::path(temp), std::ios::binary);')],
    'chat_signing_keys.cpp': [('std::ofstream file(temp, std::ios::binary);', 'std::ofstream file(std::filesystem::path(temp), std::ios::binary);')],
    'world_view_debug.cpp': [('"C++17 (MSVC " + std::to_string(_MSC_VER) + ")"', '"C++17 (Clang " + std::to_string(__clang_major__) + ")"')],
    'update.cpp': [('bool newer(const Release& r, const fs::path& exe) { return r.published > builtAt(exe) && sha256Hex(contents(exe)) != r.sha256; }', 'bool newer(const Release& r, const fs::path& exe) try {  // 앱은 자기가 담겨 온 zip 의 해시를 모른다. 묶은 때로 견준다 (mac_app.py 가 적는다. 묶고 한 시간 안에 올린다고 본다)\n    const auto built = Pack::open(mac::bundle(exe))->read("built.txt");\n    return built && r.published > std::stoll(*built) + 3600;\n} catch (const std::exception&) { return false; }'),
                   ('#include "update.h"\n', '#include "update.h"\n#include "mac/mac.h"\n#include "pack.h"\n#include <shellapi.h>\n')],
    'install.cpp': [('    // 모장의 게임 파일\n    Wanted jar', '    mac::hold(all / "cppclient.ready");  // 이 폴더를 쓰는 중이다. 다른 판이 치우지 않게\n    Wanted jar'),
                    ('old.path() != all && fs::exists(old.path() / "cppclient.ready"))', 'old.path() != all && fs::exists(old.path() / "cppclient.ready") && mac::idle(old.path() / "cppclient.ready"))'),
                    ('#include <commctrl.h>\n#include <shlobj.h>\n#include <shobjidl.h>\n', '#include "mac/mac.h"\n'), ('        bundle = Pack::open(exe);\n', '        bundle = Pack::open(mac::bundle(exe));\n'),
                    ('exe.parent_path() / "bin"', 'mac::root() / "bin"'), ('f.root = exe.parent_path()', 'f.root = mac::root()')],
}
CUT = {
    'transient_blocks_spawner.cpp': [('struct Code { std::string_view name; int id; };\n', '#undef G\n#undef L\n};\nconstexpr Code parts[] = {\n#define G(key, value)\n#define L(key, value) {key, value},\n#include "../data/detail_spawn_ids.tsv"\n#undef G\n#undef L\n};\n', '''struct Code { std::string name; int id; };
std::vector<Code> table(char kind) {  // 윈도우에서는 컴파일할 때 들어간다. 맥의 본체는 표가 없는 GitHub 에서 빌드하므로 켠 뒤에 읽는다
    std::vector<Code> out;
    std::ifstream in("data/detail_spawn_ids.tsv");
    for (std::string line; std::getline(in, line);) {
        const std::size_t a = line.find('"'), b = line.find('"', a + 1), c = line.find(',', b);
        if (line[0] == kind && c != line.npos) out.push_back({line.substr(a + 1, b - a - 1), std::atoi(line.c_str() + c + 1)});
    }
    return out;
}
const std::vector<Code>& genesTable() { static const std::vector<Code> t = table('G'); return t; }
const std::vector<Code>& partsTable() { static const std::vector<Code> t = table('L'); return t; }
#define genes genesTable()
#define parts partsTable()
''')],
    'app/client.cpp': [('extern "C" __declspec(dllimport) HRESULT WINAPI SetCurrent', 'far 를 쓴다\n', ''), ('extern "C" __declspec(dllimport) wchar_t* __stdcall PathGetArgsW', '부딪친다\n', ''),
                       ('unsigned long run(const fs::path& program', 'return CloseHandle(child.hThread), CloseHandle(child.hProcess), code;\n}\n', 'unsigned long run(const fs::path& program, const std::wstring& args, bool wait = false) { return mc::mac::run(program, args, wait); }\n'),
                       ('    watched = GetFileType(', '        watched = true;\n    }\n', '    watched = mc::mac::watched();\n'), ('    if (away) SetWindowPos(', 'SWP_SHOWWINDOW);\n', '')],
    'window.cpp': [('    const HWND h = static_cast<HWND>(handle());\n', 'ICON_SMALL, 0));\n', '')],
    'addons/shaders/cache.cpp': [('int cores() {\n', '    return n?n:1;\n}\n', 'int cores() { return std::max(1, int(std::thread::hardware_concurrency())); }\n')],
    'update.cpp': [('std::int64_t builtAt(const fs::path& exe) {\n', ': 0;\n}\n', 'std::int64_t builtAt(const fs::path&) { return 0; }\n'),
                   ('    shared->percent = 0, shared->state = Downloading;\n', '    }).detach();\n}\n', '    ShellExecuteW(nullptr, L"open", L"" APP_PAGE "/releases/latest", nullptr, nullptr, 1);  // 맥의 앱은 스스로 바꾸지 않는다. 받는 곳을 연다\n}\n')],
    'install.cpp': [('HRESULT CALLBACK dialog(HWND window', '    return S_OK;\n}\n', ''), ('        TASKDIALOGCONFIG c{sizeof c};\n', 'TaskDialogIndirect(&c, nullptr, nullptr, nullptr);\n', '        mac::progress(phrase("Preparing game files", "게임 파일을 준비하는 중"), phrase("This happens only once.", "처음 한 번만 합니다."), p.done, p.total, p.finished, p.stop);\n'),
                    ('    if (wchar_t* roaming = nullptr;', '        CoTaskMemFree(roaming);\n    }\n', '    if (const char* user = std::getenv("HOME")) official = fs::path(user) / "Library/Application Support/minecraft";\n'),
                    ('    if (version == MC_NAME) return exe;\n', '    return at;\n', '    return version == MC_NAME ? exe : mac::body(exe, version);\n')],
}
