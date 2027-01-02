#include "update.h"
#include "log.h"
#include "app_name.h"
#include "http.h"
#include "json.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <thread>
#define NOMINMAX
#include <windows.h>

namespace mc::update {
namespace fs = std::filesystem;
namespace {

Bytes contents(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(in), {});
}

fs::path beside(const fs::path& exe, const wchar_t* ending) { return exe.wstring() + ending; }

}  // namespace

std::optional<Release> parse(const std::string& answer, const std::string& asset) {
    const Json root = Json::parse(answer);
    for (const Json& a : root.at("assets").items()) {
        if (a.string("name", {}) != asset) continue;
        Release r{root.string("tag_name", {}), a.at("browser_download_url").string(), a.string("digest", {}), std::int64_t(a.at("size").number())};
        if (r.sha256.compare(0, 7, "sha256:") != 0 || r.sha256.size() != 71) return std::nullopt;  // 견줄 것이 없으면 바꾸지 않는다
        r.sha256.erase(0, 7);
        std::tm t{};
        if (sscanf_s(a.string("updated_at", {}).c_str(), "%d-%d-%dT%d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6) return std::nullopt;
        t.tm_year -= 1900, t.tm_mon--;
        r.published = _mkgmtime(&t);
        return r;
    }
    return std::nullopt;
}

std::int64_t builtAt(const fs::path& exe) {
    std::ifstream in(exe, std::ios::binary);
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    in.read(reinterpret_cast<char*>(&dos), sizeof dos), in.seekg(dos.e_lfanew), in.read(reinterpret_cast<char*>(&nt), sizeof nt);
    return in && dos.e_magic == IMAGE_DOS_SIGNATURE && nt.Signature == IMAGE_NT_SIGNATURE ? std::int64_t(nt.FileHeader.TimeDateStamp) : 0;
}

bool newer(const Release& r, const fs::path& exe) { return r.published > builtAt(exe) && sha256Hex(contents(exe)) != r.sha256; }

void replace(const fs::path& exe, const Release& r, const Bytes& fresh) {
    if (std::int64_t(fresh.size()) != r.size || sha256Hex(fresh) != r.sha256) throw std::runtime_error("The download is damaged.");
    swap(exe, fresh);
}

void swap(const fs::path& exe, const Bytes& fresh) {
    const fs::path part = beside(exe, L".new");
    fs::create_directories(exe.parent_path());
    {
        std::ofstream out(part, std::ios::binary);
        out.write(reinterpret_cast<const char*>(fresh.data()), std::streamsize(fresh.size()));
        if (!out.flush()) throw std::runtime_error("Could not write the update.");
    }
    // 켜 둔 exe 는 지울 수 없지만 이름은 바꿀 수 있다. 다른 창이 옛것을 아직 쓰고 있으면 다음 번호로
    fs::path old;
    bool moved = !fs::exists(exe);
    for (int n = 0; n < 9 && !moved; n++) old = beside(exe, (L".old" + (n ? std::to_wstring(n) : L"")).c_str()), moved = MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (moved && MoveFileExW(part.c_str(), exe.c_str(), 0)) return;
    if (moved && !old.empty()) MoveFileExW(old.c_str(), exe.c_str(), 0);
    DeleteFileW(part.c_str());
    throw std::runtime_error("Could not replace the program.");
}

void sweep(const fs::path& exe) {
    std::error_code none;
    for (const auto& e : fs::directory_iterator(exe.parent_path(), none)) {
        const std::wstring name = e.path().filename().wstring(), mine = exe.filename().wstring();
        if ((name.compare(0, mine.size() + 4, mine + L".old") == 0 && name.size() <= mine.size() + 5) || name == mine + L".new") fs::remove(e.path(), none);  // 아직 쓰는 것은 다음에
    }
}

void refresh(const std::string& question, const std::string& asset, const fs::path& file) {
    if (!fs::exists(file)) return;
    const HttpReply r = httpAsk("GET", question, {{"User-Agent", APP_NAME}});
    const auto found = r.status == 200 ? parse(r.body, asset) : std::nullopt;
    if (!found) throw std::runtime_error("no release");
    if (sha256Hex(contents(file)) == found->sha256) return;
    const Bytes fresh = httpGet(found->url, {{"User-Agent", APP_NAME}}, 16u << 20);
    if (std::int64_t(fresh.size()) != found->size || sha256Hex(fresh) != found->sha256) throw std::runtime_error("The download is damaged.");
    const fs::path part = file.parent_path() / (L"." + file.filename().wstring());  // 점으로 시작하는 것은 목록이 건너뛴다
    std::ofstream out(part, std::ios::binary);
    out.write(reinterpret_cast<const char*>(fresh.data()), std::streamsize(fresh.size())), out.close();
    if (out && fs::exists(file) && MoveFileExW(part.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) return;  // 받는 사이에 지웠을 수 있다
    DeleteFileW(part.c_str());
}

Updater::Updater(fs::path exe, std::string question, std::string asset) { shared->exe = std::move(exe), shared->question = std::move(question), shared->asset = std::move(asset); }

void Updater::check() {
    const State now = shared->state;
    if (now == Checking || now == Available || now == Downloading || now == Done) return;
    shared->state = Checking;
    std::thread([s = shared] {
        try {
            const HttpReply r = httpAsk("GET", s->question, {{"User-Agent", APP_NAME}});
            const auto found = r.status == 200 ? parse(r.body, s->asset) : std::nullopt;
            if (!found) throw std::runtime_error("no release");
            s->release = *found;
            s->state = newer(*found, s->exe) ? Available : Current;
        } catch (const std::exception&) {
            s->state = Offline;
        }
    }).detach();
}

void Updater::install() {
    const State now = shared->state;
    if (now != Available && now != Failed) return;
    shared->percent = 0, shared->state = Downloading;
    std::thread([s = shared] {
        try {
            const Bytes fresh = httpGet(s->release.url, {{"User-Agent", APP_NAME}}, 250u << 20, [&](std::int64_t got, std::int64_t) { s->percent = int(std::min<std::int64_t>(100, got * 100 / std::max<std::int64_t>(1, s->release.size))); });
            replace(s->exe, s->release, fresh);
            s->state = Done;
        } catch (const std::exception& e) {
            logWarn("The update failed: %s", e.what());
            s->state = Failed;
        }
    }).detach();
}

}  // namespace mc::update
