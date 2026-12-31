#include "install.h"
#include "app_name.h"
#include "http.h"
#include "instances.h"
#include "json.h"
#include "pack.h"
#include "update.h"
#include "version.h"
#include "words.h"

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
            return store(w.to, data.data(), data.size());
        } catch (const std::exception& e) {
            p.done -= counted;
            if (left == 1) throw std::runtime_error(std::string(phrase("Could not download the game files. Check your Internet connection and start again.\n\n", "게임 파일을 받지 못했습니다. 인터넷 연결을 확인하고 다시 켜 주세요.\n\n")) + e.what());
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

bool used(const fs::path& root) {
    std::error_code e;
    for (const auto& b : fs::directory_iterator(root / "bin", e)) if (fs::is_regular_file(b.path() / "cppclient.ready", e)) return true;  // 애드온도 폴더는 만들 수 있다
    return false;
}

Turn::Turn(const std::wstring& name) : held(CreateMutexW(nullptr, FALSE, name.c_str())) { WaitForSingleObject(held, INFINITE); }
Turn::~Turn() { ReleaseMutex(held), CloseHandle(held); }

// 새 판으로 갈아 끼우고 다시 켰으면 옛것이 꺼지는 데 조금 걸린다. 백신이 안의 파일을 잠깐 붙잡기도 한다
static void shift(const fs::path& from, const fs::path& to) {
    std::error_code e;
    for (int n = 0; n < 300; n++, Sleep(100)) if (fs::rename(from, to, e); !e) return;
    throw std::runtime_error(phrase("The folders of the previous version are still in use. Close every " APP_NAME " window and start it again.", "이전 버전의 폴더가 아직 쓰이고 있습니다. " APP_NAME " 창을 모두 닫고 다시 켜 주세요."));
}

// 12/29 까지의 판은 모두 exe 옆의 .minecraft 하나에 넣었다. 그것을 인스턴스로 옮기고 함께 쓰는 것은 밖으로 꺼낸다
// 베끼지 않고 이름만 바꾼다. 어디에서 끊겨도 다음에 켤 때 이어서 한다: 우리 것이라는 표시(bin)를 맨 나중에 옮긴다
void migrate(const fs::path& root) {
    const fs::path old = root / ".minecraft", all = root / "instances";
    std::error_code e;
    // 옛 판은 공식 런처나 MultiMC 의 .minecraft 옆에 두어도 켜져서 그것을 함께 썼다. 남의 것은 옮기지 않는다
    const bool theirs = fs::exists(old / "launcher_profiles.json") || fs::exists(root / "instance.cfg") || (!used(root) && fs::exists(root / "accounts.json"));
    if (used(old) && !theirs) {
        fs::path to = all / "26.3";
        for (int n = 2; fs::exists(to / ".minecraft"); n++) to = all / ("26.3 (" + std::to_string(n) + ")");
        fs::create_directories(to);
        shift(old, to / ".minecraft");
    }
    for (const auto& i : fs::directory_iterator(all, e)) {
        const fs::path home = i.path() / ".minecraft";
        if (fs::is_regular_file(home / "instance.json")) for (const char* tag : {"icon.png", "instance.json"}) if (fs::is_regular_file(home / tag)) shift(home / tag, i.path() / tag);
        if (used(home)) for (const char* shared : {"accounts.json", "launcher.json", "assets", "versions", "bin"}) if (fs::exists(home / shared) && !fs::exists(root / shared)) shift(home / shared, root / shared);
    }
}

std::optional<Files> prepare(const fs::path& exe, bool quiet) {
    std::shared_ptr<Pack> bundle;
    try {
        bundle = Pack::open(exe);
    } catch (const std::exception&) {
        return std::nullopt;
    }
    const auto id = bundle->read("bundle.txt"), about = bundle->read("data/" MC_NAME "/version.tsv");
    if (!id || !about) return std::nullopt;

    Files f;
    const fs::path all = exe.parent_path() / "bin" / fs::u8path(*id);  // 버전마다 한 폴더
    f.root = exe.parent_path(), f.tools = all / MC_NAME;
    f.jar = f.root / "versions/" MC_NAME "/" MC_NAME ".jar", f.assets = f.root / "assets";
    f.client = bundle->read("client_id.txt").value_or("");
    while (!f.client.empty() && f.client.back() <= ' ') f.client.pop_back();
    // 런처와 게임이 함께 켜져도 한 번에 하나씩 준비한다. 도중에 죽어도 윈도우가 차례를 넘긴다
    const Turn turn(Instances::mark(all));
    migrate(f.root);
    if (!used(f.root) && (fs::exists(f.root / "accounts.json") || fs::exists(f.root / "instances")))  // 모양이 같은 다른 런처의 폴더. 그 계정 파일을 덮어쓰지 않게
        throw std::runtime_error(phrase("This folder belongs to another launcher. Move " APP_NAME ".exe to a folder of its own.", "다른 런처가 쓰는 폴더입니다. " APP_NAME ".exe를 따로 만든 폴더로 옮겨 주세요."));
    std::error_code e;
    fs::create_directories(f.tools, e);
    if (e) throw std::runtime_error(phrase("This folder cannot be written to. Move the exe to another folder: ", "이 폴더에는 저장할 수 없습니다. exe를 다른 폴더로 옮겨 주세요: ") + f.root.u8string());

    // 묶음 풀기. 다 풀면 표시를 남긴다
    if (const fs::path mark = all / "cppclient.ready"; !fs::exists(mark)) {
        bundle->list("", [&](const std::string& name) {  // Pack 은 맨 위와 data 아래만 읽는다: 모든 버전이 함께 쓰는 DLL 과, data/<버전>/ 의 표
            if (name.find(".exe") != name.npos) return;  // 다른 버전의 본체는 켤 때 꺼낸다
            const auto data = bundle->read(name);
            const std::size_t file = name.rfind('/') + 1;
            if (file) return store(all / fs::u8path(name.substr(5, file - 6)) / "data" / fs::u8path(name.substr(file)), data->data(), data->size());
            const auto at = [&](const char* v) { return all / v / "dev/natives" / fs::u8path(name); };
            if (name.find(".dll") != name.npos) for (const char* v : kVersions) {  // 하나만 적고 나머지는 이어 둔다
                fs::create_directories(at(v).parent_path());
                if (v == kVersions[0] || !CreateHardLinkW(at(v).c_str(), at(kVersions[0]).c_str(), nullptr)) store(at(v), data->data(), data->size());
            }
        });
        store(mark, "", 0);
        for (const auto& old : fs::directory_iterator(f.root / "bin", e))  // 우리가 풀었던 지난 판만 치운다
            if (const fs::path gone = old.path().wstring() + L".old"; old.path() != all && fs::exists(old.path() / "cppclient.ready"))  // 켜 둔 게임이 아직 쓰는 폴더는 이름이 바뀌지 않는다. 다음에 치운다
                if (fs::rename(old.path(), gone, e); !e) fs::remove_all(gone, e);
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
    }
    jar.to = f.jar, index.to = f.assets / "indexes" / (f.index + ".json");
    if (!official.empty()) jar.official = official / "versions/" MC_NAME "/" MC_NAME ".jar", index.official = official / "assets/indexes" / (f.index + ".json");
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
        c.pszMainInstruction = phrase(L"Preparing game files", L"게임 파일을 준비하는 중");
        c.pszContent = phrase(L"This happens only once.", L"처음 한 번만 합니다.");
        c.pfCallback = dialog, c.lpCallbackData = reinterpret_cast<LONG_PTR>(&p);
        TaskDialogIndirect(&c, nullptr, nullptr, nullptr);
    }
    work.join();
    if (!p.error.empty()) throw std::runtime_error(p.error);
    if (p.stop) throw Cancelled();
    return f;
}

fs::path body(const fs::path& exe, const std::string& version) {
    if (version == MC_NAME) return exe;
    const auto fresh = Pack::open(exe)->read("data/" + version + "/" APP_NAME ".exe");
    if (!fresh) throw std::runtime_error(phrase("This " APP_NAME " cannot run Minecraft ", "이 " APP_NAME "에서는 켤 수 없는 버전입니다: ") + version);
    const fs::path at = exe.parent_path() / "versions" / fs::u8path(version) / APP_NAME ".exe";
    if (slurp(at) != *fresh) update::swap(at, {fresh->begin(), fresh->end()});
    update::sweep(at);
    return at;
}

fs::path report(const fs::path& home, const std::string& text) {
    const std::time_t t = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &t);
    char name[64];
    std::strftime(name, sizeof name, "crash-%Y-%m-%d_%H.%M.%S-client.txt", &local);
    const fs::path to = home / "crash-reports" / name;
    try {
        store(to, text.data(), text.size());
    } catch (const std::exception&) {}
    return to;
}

}  // namespace mc::install
