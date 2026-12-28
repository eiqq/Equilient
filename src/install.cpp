#include "install.h"
#include "app_name.h"
#include "http.h"
#include "json.h"
#include "pack.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <atomic>
#include <ctime>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>

#pragma comment(lib, "comctl32")
#pragma comment(lib, "ole32")
#pragma comment(lib, "shell32")
#pragma comment(lib, "user32")
#pragma comment(lib, "uuid")

namespace fs = std::filesystem;

namespace mc::install {
namespace {

struct Wanted { std::string url, sha1; std::int64_t size = 0; fs::path to, official; };  // official: 공식 설치본에 있다면 거기

std::string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void write(const fs::path& to, const void* data, std::size_t n) {  // 다 적은 다음에 이름을 바꾼다. 도중에 꺼져도 반쪽 파일이 남지 않는다
    fs::create_directories(to.parent_path());
    const fs::path part = to.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetCurrentThreadId()) + L".part";
    {
        std::ofstream out(part, std::ios::binary);
        out.write(static_cast<const char*>(data), std::streamsize(n));
        if (!out.flush()) throw std::runtime_error("Could not write the file: " + to.u8string());
    }
    if (!MoveFileExW(part.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        std::error_code ignored;
        fs::remove(part, ignored);
        if (!fs::exists(to)) throw std::runtime_error("Could not write the file: " + to.u8string());  // 다른 판이 먼저 놓고 쓰는 중이면 그것으로 된다
    }
}

bool right(const fs::path& p, const Wanted& w) {
    std::error_code e;
    if (std::int64_t(fs::file_size(p, e)) != w.size || e) return false;
    const std::string s = slurp(p);
    return sha1Hex({s.begin(), s.end()}) == w.sha1;
}

struct Progress {
    std::atomic<std::int64_t> done{0}, total{0};
    std::atomic<bool> stop{false}, finished{false};
    std::mutex lock;
    std::string error;
    void fail(const std::string& why) {
        std::lock_guard guard(lock);
        if (error.empty()) error = why;
        stop = true;
    }
};

void fetch(const Wanted& w, Progress& p) {
    if (!w.official.empty() && right(w.official, w)) {  // 내용이 바뀌지 않는 파일이다. 자리를 두 번 차지하지 않게 이어 둔다
        fs::create_directories(w.to.parent_path());
        if (CreateHardLinkW(w.to.c_str(), w.official.c_str(), nullptr) || CopyFileW(w.official.c_str(), w.to.c_str(), FALSE)) return void(p.done += w.size);
    }
    for (int left = 3;; left--) {
        std::int64_t counted = 0;
        try {
            const Bytes data = httpGet(w.url, {}, std::size_t(w.size) + 1, [&](std::int64_t got, std::int64_t) {
                if (p.stop) throw Cancelled();
                p.done += got - counted, counted = got;
            });
            if (sha1Hex(data) != w.sha1) throw std::runtime_error("The downloaded file is damaged: " + w.url);
            return write(w.to, data.data(), data.size());
        } catch (const std::exception& e) {
            p.done -= counted;
            if (left == 1) throw std::runtime_error(std::string("Could not download the game files. Check your Internet connection and start again.\n\n") + e.what());
            Sleep(1000);
        }
    }
}

void fetchAll(const std::vector<Wanted>& list, Progress& p) {
    std::int64_t total = 0;
    for (const Wanted& w : list) total += w.size;
    p.total = total;
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> pool;
    for (int i = 0; i < 8; i++)
        pool.emplace_back([&] {
            try {
                for (std::size_t k; !p.stop && (k = next++) < list.size();) fetch(list[k], p);
            } catch (const Cancelled&) {
            } catch (const std::exception& e) {
                p.fail(e.what());
            }
        });
    for (std::thread& t : pool) t.join();
}

std::vector<Wanted> missing(const Files& f, const fs::path& official) {  // 목록에는 있는데 폴더에 없는 에셋
    std::set<std::pair<std::string, std::int64_t>> have;
    std::error_code none;
    for (const auto& folder : fs::directory_iterator(f.assets / "objects", none))
        for (const auto& file : fs::directory_iterator(folder.path(), none)) have.emplace(file.path().filename().u8string(), std::int64_t(file.file_size(none)));
    std::vector<Wanted> out;
    const Json list = Json::parse(slurp(f.assets / "indexes" / (f.index + ".json")));
    for (const auto& [name, o] : list.at("objects").fields()) {
        const std::string& hash = o.at("hash").string();
        const std::int64_t size = std::int64_t(o.at("size").number());
        if (hash.size() != 40 || hash.find_first_not_of("0123456789abcdef") != hash.npos) throw std::runtime_error("The asset index is damaged");
        if (!have.emplace(hash, size).second) continue;
        const std::string at = hash.substr(0, 2) + "/" + hash;
        out.push_back({"https://resources.download.minecraft.net/" + at, hash, size, f.assets / "objects" / at, official.empty() ? fs::path() : official / "assets/objects" / at});
    }
    return out;
}

HRESULT CALLBACK dialog(HWND window, UINT what, WPARAM w, LPARAM, LONG_PTR data) {
    Progress& p = *reinterpret_cast<Progress*>(data);
    if (what == TDN_CREATED) SendMessageW(window, TDM_SET_PROGRESS_BAR_RANGE, 0, MAKELPARAM(0, 1000));
    else if (what == TDN_TIMER) {
        const std::int64_t done = p.done, total = p.total;
        if (total > 0) {
            SendMessageW(window, TDM_SET_PROGRESS_BAR_POS, WPARAM(done * 1000 / total), 0);
            const std::wstring text = std::to_wstring(done >> 20) + L" / " + std::to_wstring((total >> 20) + 1) + L" MB";
            SendMessageW(window, TDM_UPDATE_ELEMENT_TEXT, TDE_CONTENT, LPARAM(text.c_str()));
        }
        if (p.finished) SendMessageW(window, TDM_CLICK_BUTTON, IDCANCEL, 0);
    } else if (what == TDN_BUTTON_CLICKED && w == IDCANCEL && !p.finished) p.stop = true;
    return S_OK;
}

}  // namespace

std::optional<Files> prepare(const fs::path& exe, bool quiet) {
    std::shared_ptr<Pack> bundle;
    try {
        bundle = Pack::open(exe);
    } catch (const std::exception&) {
        return std::nullopt;
    }
    const auto id = bundle->read("bundle.txt"), about = bundle->read("version.tsv");
    if (!id || !about) return std::nullopt;

    Files f;
    f.home = exe.parent_path() / ".minecraft", f.tools = f.home / "bin" / fs::u8path(*id);
    f.jar = f.home / "versions/26.3/26.3.jar", f.assets = f.home / "assets";
    f.client = bundle->read("client_id.txt").value_or("");
    while (!f.client.empty() && f.client.back() <= ' ') f.client.pop_back();
    std::error_code e;
    f.first = !fs::exists(f.home);
    fs::create_directories(f.home, e);
    if (e) throw std::runtime_error("This folder cannot be written to. Move the exe to another folder: " + exe.parent_path().u8string());

    // 묶음 풀기. 다 풀면 표시를 남긴다
    if (const fs::path mark = f.tools / "cppclient.ready"; !fs::exists(mark)) {
        bundle->list("", [&](const std::string& name) {  // Pack 은 맨 위와 data 아래만 읽는다. DLL 은 맨 위에 묶었다
            const auto data = bundle->read(name);
            write(f.tools / (name.find(".dll") != name.npos ? "dev/natives" : "") / fs::u8path(name), data->data(), data->size());
        });
        write(mark, "", 0);
        for (const auto& old : fs::directory_iterator(f.home / "bin", e))  // 우리가 풀었던 지난 판만 치운다
            if (old.path() != f.tools && fs::exists(old.path() / "cppclient.ready")) fs::remove_all(old.path(), e);
    }

    // 모장의 게임 파일
    Wanted jar, index;
    std::istringstream lines(*about);
    for (std::string what; lines >> what;) {
        Wanted w;
        if (what == "index") lines >> f.index;
        lines >> w.sha1 >> w.size >> w.url;
        (what == "index" ? index : jar) = w;
    }
    fs::path official;
    if (wchar_t* roaming = nullptr; SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming))) {
        official = fs::path(roaming) / ".minecraft";
        CoTaskMemFree(roaming);
        if (official == f.home) official.clear();
    }
    jar.to = f.jar, index.to = f.assets / "indexes" / (f.index + ".json");
    if (!official.empty()) jar.official = official / "versions/26.3/26.3.jar", index.official = official / "assets/indexes" / (f.index + ".json");
    const auto need = [&] {
        std::vector<Wanted> list = missing(f, official);
        if (std::int64_t(fs::file_size(f.jar, e)) != jar.size || e) list.insert(list.begin(), jar);
        return list;
    };
    if (right(index.to, index) && need().empty()) return f;

    Progress p;
    std::thread work([&] {
        try {
            if (!right(index.to, index)) fetch(index, p);
            p.done = 0;
            fetchAll(need(), p);
        } catch (const Cancelled&) {
        } catch (const std::exception& x) {
            p.fail(x.what());
        }
        p.finished = true;
    });
    if (!quiet) {
        TASKDIALOGCONFIG c{sizeof c};
        c.dwFlags = TDF_SHOW_PROGRESS_BAR | TDF_CALLBACK_TIMER | TDF_CAN_BE_MINIMIZED;
        c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
        c.pszWindowTitle = L"" APP_NAME;
        c.pszMainInstruction = L"Preparing game files";
        c.pszContent = L"This happens only once.";
        c.pfCallback = dialog, c.lpCallbackData = reinterpret_cast<LONG_PTR>(&p);
        TaskDialogIndirect(&c, nullptr, nullptr, nullptr);
    }
    work.join();
    if (!p.error.empty()) throw std::runtime_error(p.error);
    if (p.stop) throw Cancelled();
    return f;
}

void offerShortcut(const fs::path& exe) {
    if (MessageBoxW(nullptr, L"Create a desktop shortcut?", L"" APP_NAME, MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    wchar_t* desktop = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktop))) return;
    fs::path link = fs::path(desktop) / (exe.stem().wstring() + L".lnk");
    if (fs::exists(link)) link = fs::path(desktop) / (exe.stem().wstring() + L" (" + exe.parent_path().filename().wstring() + L").lnk");  // 다른 폴더에 둔 클라이언트의 것
    CoTaskMemFree(desktop);
    const HRESULT opened = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellLinkW* shell = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell)))) {
        shell->SetPath(exe.c_str()), shell->SetWorkingDirectory(exe.parent_path().c_str());
        IPersistFile* file = nullptr;
        if (SUCCEEDED(shell->QueryInterface(IID_PPV_ARGS(&file)))) file->Save(link.c_str(), TRUE), file->Release();
        shell->Release();
    }
    if (SUCCEEDED(opened)) CoUninitialize();
}

fs::path report(const fs::path& home, const std::string& text) {
    const std::time_t t = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &t);
    char name[64];
    std::strftime(name, sizeof name, "crash-%Y-%m-%d_%H.%M.%S-client.txt", &local);
    const fs::path to = home / "crash-reports" / name;
    try {
        write(to, text.data(), text.size());
    } catch (const std::exception&) {}
    return to;
}

}  // namespace mc::install
