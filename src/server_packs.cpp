#include "server_packs.h"
#include "log.h"

#include "component.h"
#include "gen/packet_ids.h"
#include "json.h"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <map>

namespace mc {
namespace {

std::string uuidText(const Uuid& id, bool dashed) {
    std::string s;
    for (std::size_t i = 0; i < id.size(); i++) {
        if (dashed && (i == 4 || i == 6 || i == 8 || i == 10)) s += '-';
        s += "0123456789abcdef"[id[i] >> 4];
        s += "0123456789abcdef"[id[i] & 15];
    }
    return s;
}

std::shared_ptr<Pack> openPack(const std::filesystem::path& file) {
    try {
        auto pack = Pack::open(file);
        auto raw = pack->read("pack.mcmeta");
        if (!raw) throw std::runtime_error("pack.mcmeta 가 없음");
        // PackMetadataSection.FALLBACK_TYPE은 버전을 못 읽어도 설명만 있으면 받는다.
        const Json meta = Json::first(*raw);
        Component::fromJson(meta.at("pack").at("description"));
        if (const auto* overlays = meta.find("overlays")) {
            for (const auto& row : overlays->at("entries").items()) {
                const auto& dir = row.at("directory").string();
                if (dir.empty() || dir.find_first_not_of("-_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.") != std::string::npos) return {};
                const bool min = row.find("min_format") != nullptr, max = row.find("max_format") != nullptr;
                if (min != max || (!min && !row.find("formats"))) return {};
            }
        }
        if (const auto* flags = meta.find("features")) {
            for (const auto& flag : flags->at("enabled").items()) {
                const auto [ns, path] = splitId(flag.string());
                if (!validNamespace(ns) || !validPath(path)) return {};
            }
        }
        return pack;
    } catch (const std::exception& why) {
        logWarn("The server resource pack could not be read: %s (%s)", why.what(), file.u8string().c_str());
        return {};  // 파일은 다 받았으므로 FAILED_RELOAD 대상
    }
}

}  // namespace

std::filesystem::path ServerPacks::place(const std::filesystem::path& home, const Uuid& id, const std::string& hash) { return home / "downloads" / uuidText(id, true) / hash; }

ServerPacks::Fetch ServerPacks::downloader(const Account& who, const std::filesystem::path& home, bool stored) {
    const std::string version(packets::kVersionName);
    const std::vector<std::pair<std::string, std::string>> headers{
        {"X-Minecraft-Username", who.name}, {"X-Minecraft-UUID", uuidText(who.id ? *who.id : offlineUuid(who.name), false)},
        {"X-Minecraft-Version", version}, {"X-Minecraft-Version-ID", version},
        {"X-Minecraft-Pack-Format", std::to_string(kPackFormatMajor) + "." + std::to_string(kPackFormatMinor)}};
    return [headers, root = home / "downloads", stored](Session::PackPush& p, const HttpProgress& report) {
        namespace fs = std::filesystem;
        constexpr std::size_t limit = 250u << 20;
        const auto dir = root / uuidText(p.id, true);
        auto cached = [&](const std::string& hash) {
            std::ifstream in(dir / hash, std::ios::binary | std::ios::ate);
            if (!in || std::size_t(in.tellg()) > limit) return false;
            Bytes bytes(std::size_t(in.tellg()));
            in.seekg(0);
            return in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size())) && sha1Hex(bytes) == hash;
        };
        if (stored) {
            if (p.hash.empty() || !cached(p.hash)) throw std::runtime_error("받아 둔 팩이 없음");
            if (auto pack = openPack(dir / p.hash)) return pack;
            throw std::runtime_error("잘못된 리소스팩");
        }
        const auto used = [&](const fs::path& file) {  // 다시 쓴 것은 새것으로 친다: 오래 안 쓴 것부터 지운다 (HttpUtil.updateModificationTime)
            std::error_code ignored;
            fs::last_write_time(file, fs::file_time_type::clock::now(), ignored);
            return openPack(file);
        };
        if (!p.hash.empty() && cached(p.hash)) return used(dir / p.hash);
        const Bytes data = httpGet(p.url, headers, limit, report);
        const auto hash = sha1Hex(data);
        if (!p.hash.empty() && p.hash != hash) throw std::runtime_error("리소스팩의 SHA-1 이 다름");
        if (!cached(hash)) store(dir / hash, data.data(), data.size());  // 받는 사이에 같은 인스턴스의 다른 창이 먼저 놓았을 수 있다
        p.hash = hash;
        return used(dir / hash);
    };
}

void ServerPacks::vacuum(const std::filesystem::path& downloads, std::size_t most) {  // DownloadCacheCleaner.vacuumCacheDir
    namespace fs = std::filesystem;
    struct File { fs::path path; fs::file_time_type time; int older = 0; };  // older: 같은 폴더(같은 팩)에 이보다 새것이 몇 개인가
    std::vector<File> all;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(downloads, ec), end; !ec && it != end; it.increment(ec))
        if (it.depth() > 0 && it->symlink_status().type() == fs::file_type::regular) all.push_back({it->path(), it->last_write_time()});
    if (all.size() <= most) return;
    std::stable_sort(all.begin(), all.end(), [](const File& a, const File& b) { return a.time > b.time; });
    std::map<fs::path, int> seen;
    for (File& f : all) f.older = seen[f.path.parent_path()]++;
    std::reverse(all.begin(), all.end());  // 같은 팩의 옛 판부터, 그다음 오래 안 쓴 것부터
    std::stable_sort(all.begin(), all.end(), [](const File& a, const File& b) { return a.older > b.older; });
    for (std::size_t i = 0; i < all.size() - most; i++) {
        if (!fs::remove(all[i].path, ec) && ec) logWarn("Failed to delete cache file %s", all[i].path.u8string().c_str());  // 다른 창이 쓰는 중이다
        else if (all[i].older == 0) fs::remove(all[i].path.parent_path(), ec);  // 비었을 때만 지워진다
    }
}

struct ServerPacks::Entry {
    Session::PackPush request;
    std::shared_ptr<Pack> pack;
    std::atomic<bool> removed{false}, done{false};
    std::atomic<std::int64_t> bytes{-1}, total{-1};
    std::int64_t shown = -2;
    bool failed = false, active = false;
};

ServerPacks::~ServerPacks() {
    for (const auto& e : batch) e->removed = true;
}

void ServerPacks::push(Session::PackPush p) {
    pop(p.id);
    send(p.id, Session::Accepted);
    if (p.hash.size() != 40 || p.hash.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) p.hash.clear();
    for (char& c : p.hash) if (c >= 'A' && c <= 'F') c = char(c + ('a' - 'A'));
    auto e = std::make_shared<Entry>();
    e->request = std::move(p);
    wanted.push_back(std::move(e));
    dirty = true, ready = false;
}

void ServerPacks::pop(const std::optional<Uuid>& id) {
    // 같은 UUID를 다시 받아도 이전 작업은 자기 항목에만 쓴다.
    wanted.erase(std::remove_if(wanted.begin(), wanted.end(), [&](const auto& e) {
        if (id && *id != e->request.id) return false;
        e->removed = true, dirty = true, ready = false;
        return true;
    }), wanted.end());
    // 취소된 전송이 끝나기 전에도 이미 적용된 팩은 내릴 수 있다.
    if (downloading.valid() && wanted != active && std::all_of(wanted.begin(), wanted.end(), [](const auto& e) { return e->active; })) ready = true;
}

void ServerPacks::poll() {
    if (!dirty) return;
    if (downloading.valid()) {
        if (downloading.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            if (progress) for (std::size_t i = 0; i < batch.size(); i++) {
                const auto& e = batch[i];
                if (!e->removed && !e->done) {
                    const auto bytes = e->bytes.load();
                    if (bytes != e->shown) progress(int(i + 1), int(batch.size()), e->shown = bytes, e->total);
                    break;
                }
            }
            return;
        }
        downloading.get();
        int failed = 0;
        for (const auto& e : batch) if (!e->removed && e->failed) failed++;
        if (finished) finished(failed, int(batch.size()));
        if (failed) {
            wanted.erase(std::remove_if(wanted.begin(), wanted.end(), [&](const auto& e) {
                if (e->active || (apart && !e->failed)) return false;
                send(e->request.id, e->failed ? Session::FailedDownload : Session::Discarded);
                return true;
            }), wanted.end());
        } else {
            for (const auto& e : batch) if (!e->removed) send(e->request.id, Session::Downloaded);
        }
        batch.clear();
    }
    for (const auto& e : wanted) if (!e->done) batch.push_back(e);
    if (batch.empty()) {
        dirty = false, ready = wanted != active;
        return;
    }
    // DownloadQueue처럼 한 번에 한 묶음만 받는다. 접속을 닫을 때 WinHTTP를 기다리지 않는다.
    downloading = background([all = batch, get = fetch] {
        for (const auto& e : all) if (!e->removed) {
            try {
                e->pack = get(e->request, [&](std::int64_t bytes, std::int64_t total) {
                    if (e->removed) throw std::runtime_error("취소된 팩");
                    e->total = total, e->bytes = bytes;
                });
            } catch (const std::exception& why) {
                e->failed = true;
                if (!e->removed) logWarn("The server resource pack could not be downloaded: %s (%s)", why.what(), e->request.url.c_str());
            }
            e->done = true;
        }
    });
}

void ServerPacks::apply(const std::function<void(const List&)>& load) {
    if (!ready) return;
    ready = false;
    List next;
    for (const auto& e : wanted) next.push_back(e->pack);
    try {
        if (std::find(next.begin(), next.end(), nullptr) != next.end()) throw std::runtime_error("잘못된 리소스팩");
        load(next);
    } catch (const std::exception& why) {
        logWarn("The server resource pack could not be used: %s", why.what());
        // 새 팩만 실패시킨 뒤, 서버가 빼지 않은 이전 팩으로 장면을 복구한다.
        std::vector<Uuid> failed;
        wanted.erase(std::remove_if(wanted.begin(), wanted.end(), [&](const auto& e) {
            if (e->active) return false;
            failed.push_back(e->request.id);
            return true;
        }), wanted.end());
        next.clear();
        for (const auto& e : wanted) next.push_back(e->pack);
        try {
            load(next);
        } catch (const std::exception&) {
            wanted.clear();
            load({});
        }
        for (const auto& id : failed) send(id, Session::FailedReload);
    }
    active = wanted;
    for (const auto& e : active) {
        e->active = true;
        send(e->request.id, Session::Loaded);
    }
}

ServerPacks::List ServerPacks::list() const {
    List packs;
    for (const auto& e : active) packs.push_back(e->pack);
    return packs;
}

std::string ServerPacks::key(const Uuid& id) const {
    for (const auto& e : wanted) if (e->request.id == id) return e->request.hash;
    return {};
}

}  // namespace mc
