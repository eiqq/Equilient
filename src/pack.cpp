#include "pack.h"

#include "image.h"
#include "json.h"

#include <algorithm>
#include <climits>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <stdexcept>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace fs = std::filesystem;

namespace mc {
namespace {

bool endsWith(std::string_view s, std::string_view suffix) { return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix; }

std::uint32_t little(const std::uint8_t* p, int n) {
    std::uint32_t v = 0;
    for (int i = n; i-- > 0;) v = v << 8 | p[i];
    return v;
}

// "min_format": 97 또는 [97, 1]. 소수 자리를 안 적으면 아래쪽은 0, 위쪽은 끝까지
std::pair<int, int> formatOf(const Json& j, int defaultMinor) {
    if (j.is(Json::Type::Number)) return {j.integer(), defaultMinor};
    const auto& v = j.items();
    if (v.empty()) throw JsonError("pack_format 이 비었음");
    return {v[0].integer(), v.size() > 1 ? v[1].integer() : defaultMinor};
}

bool applies(const Json& entry) {
    const std::pair<int, int> now{kPackFormatMajor, kPackFormatMinor};
    const Json *min = entry.find("min_format"), *max = entry.find("max_format");
    if (min && max) return formatOf(*min, 0) <= now && now <= formatOf(*max, INT_MAX);
    const Json* formats = entry.find("formats");
    if (!formats) return false;
    if (formats->is(Json::Type::Number)) return formats->integer() == now.first;
    if (formats->is(Json::Type::Array)) return formats->items().size() == 2 && formats->items()[0].integer() <= now.first && now.first <= formats->items()[1].integer();
    return formats->at("min_inclusive").integer() <= now.first && now.first <= formats->at("max_inclusive").integer();
}

}  // namespace

std::pair<std::string, std::string> splitId(std::string_view id) {
    const auto colon = id.find(':');
    if (colon == std::string_view::npos) return {"minecraft", std::string(id)};
    return {colon == 0 ? "minecraft" : std::string(id.substr(0, colon)), std::string(id.substr(colon + 1))};
}

std::string fullId(std::string_view id) {
    const auto [ns, path] = splitId(id);
    return ns + ":" + path;
}

bool validNamespace(std::string_view s) {
    return std::all_of(s.begin(), s.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'; });
}

bool validPath(std::string_view s) {
    return std::all_of(s.begin(), s.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == '/'; });
}

std::shared_ptr<Pack> Pack::open(const fs::path& at, bool whole) {
    if (fs::is_directory(at)) {
        auto pack = std::make_shared<Pack>();
        for (const auto& f : fs::recursive_directory_iterator(at))
            if (f.is_regular_file() && !(whole && f.is_symlink())) pack->files[f.path().lexically_relative(at).generic_u8string()] = {f.path()};  // 패키지(whole)는 자기 폴더 밖을 가리킬 수 있는 링크를 읽지 않는다
        pack->applyMetadata(whole);
        return pack;
    }
    const HANDLE file = CreateFileW(at.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    LARGE_INTEGER size{};
    if (file == INVALID_HANDLE_VALUE || !GetFileSizeEx(file, &size) || size.QuadPart == 0) {
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        throw std::runtime_error("팩을 열 수 없음: " + at.u8string());
    }
    const HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    const void* view = mapping ? MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0) : nullptr;
    if (mapping) CloseHandle(mapping);  // 보고 있는 동안은 남아 있다
    CloseHandle(file);
    if (!view) throw std::runtime_error("팩을 읽을 수 없음: " + at.u8string());
    auto pack = std::make_shared<Pack>();
    pack->zip = {static_cast<const std::uint8_t*>(view), std::size_t(size.QuadPart), std::shared_ptr<const void>(view, [](const void* p) { UnmapViewOfFile(p); })};
    pack->strict = whole;
    pack->indexZip();
    pack->applyMetadata(whole);
    return pack;
}

std::shared_ptr<Pack> Pack::fromZip(std::vector<std::uint8_t> bytes, bool whole) {
    auto pack = std::make_shared<Pack>();
    const auto kept = std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes));
    pack->zip = {kept->data(), kept->size(), kept};
    pack->strict = whole;
    pack->indexZip();
    pack->applyMetadata(whole);
    return pack;
}

std::uint64_t Pack::size(const std::string& path) const {
    const auto e = files.find(path);
    std::error_code none;
    return e == files.end() ? 0 : e->second.file.empty() ? e->second.size : std::uint64_t(fs::file_size(e->second.file, none));
}

std::shared_ptr<Pack> Pack::fromAssetIndex(const fs::path& folder, const std::string& index) {
    std::ifstream in(folder / "indexes" / (index + ".json"), std::ios::binary);
    if (!in) throw std::runtime_error("에셋 목록이 없음: " + (folder / "indexes" / (index + ".json")).u8string());
    const Json list = Json::parse(std::string{std::istreambuf_iterator<char>(in), {}});
    auto pack = std::make_shared<Pack>();
    for (const auto& [path, o] : list.at("objects").fields()) {
        const std::string hash = o.at("hash").string();
        pack->files["assets/" + path] = {folder / "objects" / hash.substr(0, 2) / hash};
    }
    pack->launcher = true;
    pack->applyMetadata();
    return pack;
}

void Pack::indexZip() {
    // 자바 ZipFile 처럼 끝에 있는 목록(central directory)만 믿는다
    std::size_t end = zip.size();
    for (std::size_t i = zip.size() >= 22 ? zip.size() - 22 : 0; zip.size() >= 22; i--) {
        if (little(&zip[i], 4) == 0x06054b50) {
            end = i;
            break;
        }
        if (i == 0 || zip.size() - i > 22 + 65535) break;
    }
    if (end == zip.size()) throw std::runtime_error("zip 이 아님");
    const auto big = [&](std::size_t p) { return std::uint64_t(little(&zip[p + 4], 4)) << 32 | little(&zip[p], 4); };
    std::uint64_t count = little(&zip[end + 10], 2), length = little(&zip[end + 12], 4), offset = little(&zip[end + 16], 4);
    if (end >= 76 && little(&zip[end - 20], 4) == 0x07064b50)  // ZIP64: 파일이 65535개를 넘거나, 늘 이렇게 적는 도구가 있다
        for (const std::uint64_t at : {big(end - 12), std::uint64_t(end - 76)})
            if (at <= end - 56 && little(&zip[std::size_t(at)], 4) == 0x06064b50) {
                count = big(std::size_t(at) + 32), length = big(std::size_t(at) + 40), offset = big(std::size_t(at) + 48), end = std::size_t(at);
                break;
            }
    if (strict && count > 8192) throw std::runtime_error("Too many archive entries");
    if (length > end || offset > end - length || count > length / 46) throw std::runtime_error("zip 목록이 깨졌음");
    std::size_t at = end - std::size_t(length);
    const std::size_t shift = at - std::size_t(offset);  // 앞에 다른 것이 붙은 zip 은 그만큼 밀려 있다
    std::uint64_t seen = 0;
    while (at + 46 <= end && little(&zip[at], 4) != 0x05054b50) {  // 끝에 서명이 붙은 zip 도 있다. 적힌 수가 아니라 목록의 길이만큼. ZIP64 를 모르는 도구가 65535개 넘게 담으면 수는 넘쳐서 작게 적힌다 (자바도 다시 센다)
        if (little(&zip[at], 4) != 0x02014b50) throw std::runtime_error("zip 목록이 깨졌음");
        const std::uint32_t name = little(&zip[at + 28], 2), extra = little(&zip[at + 30], 2), comment = little(&zip[at + 32], 2);
        if (at + 46 + name > zip.size()) throw std::runtime_error("zip 목록이 깨졌음");
        Entry e;
        e.method = int(little(&zip[at + 10], 2));
        std::uint64_t packed = little(&zip[at + 20], 4), size = little(&zip[at + 24], 4), where = little(&zip[at + 42], 4);
        for (std::size_t p = at + 46 + name, stop = std::min(p + extra, zip.size()); p + 4 <= stop; p += 4 + little(&zip[p + 2], 2))
            if (little(&zip[p], 2) == 1) {  // ZIP64 의 큰 수들. 넘친 것만 이 차례로 적혀 있다
                std::size_t q = p + 4;
                for (auto* v : {&size, &packed, &where}) if (*v == 0xffffffff && q + 8 <= stop) *v = big(q), q += 8;
                break;
            }
        e.packed = std::uint32_t(std::min<std::uint64_t>(packed, 0xffffffff)), e.size = std::uint32_t(std::min<std::uint64_t>(size, 0xffffffff));
        if (strict && (where > end - shift || name > 512 || name == 0 || seen >= 8192)) throw std::runtime_error("Invalid archive entry");
        seen++;
        e.offset = std::uint32_t(std::min<std::uint64_t>(where + shift, 0xffffffff));
        std::string path(reinterpret_cast<const char*>(&zip[at + 46]), name);
        if (!path.empty() && path.back() == '/' && e.packed && !strict) e.folder = true, path.pop_back();  // 풀지 못하게 이름 끝에 / 를 붙인 팩도 자바는 읽는다 (ZipFile.getEntry)
        if (!path.empty() && path.back() != '/' && !(e.folder && files.count(path))) files[std::move(path)] = e;
        at += 46 + name + extra + comment;
    }
    if (at > end || (seen < count && at < end)) throw std::runtime_error("zip 목록이 깨졌음");  // 도중에 잘렸다. 반만 읽힌 팩을 쓰지 않는다
}

std::string Pack::load(const Entry& e) const {
    if (!e.file.empty()) {
        std::ifstream in(e.file, std::ios::binary | std::ios::ate);
        std::string all(in ? std::size_t(in.tellg()) : 0, '\0');
        in.seekg(0);
        in.read(all.data(), std::streamsize(all.size()));
        return all;
    }
    if (std::size_t(e.offset) + 30 > zip.size()) throw std::runtime_error("zip 이 깨졌음");
    const std::size_t data = std::size_t(e.offset) + 30 + little(&zip[e.offset + 26], 2) + little(&zip[e.offset + 28], 2);
    if (data + e.packed > zip.size() || (strict && e.method == 0 && e.size != e.packed)) throw std::runtime_error("zip 이 깨졌음");
    if (e.method == 0) return {reinterpret_cast<const char*>(zip.data() + data), e.packed};
    const bool likely = e.size <= std::uint64_t(e.packed) * 1032 + 64;  // deflate 가 줄일 수 있는 만큼
    std::vector<std::uint8_t> out(likely ? e.size : 0);
    if (e.method != 8 || (strict && !likely)) throw std::runtime_error("zip 안의 파일을 풀 수 없음");
    if (!likely || (e.packed && !inflateRaw(zip.data() + data, e.packed, out))) {
        if (!strict) out = inflateRaw(zip.data() + data, e.packed);  // 풀지 못하게 크기를 거짓으로 적은 팩. 자바는 적힌 크기를 보지 않고 끝까지 푼다
        if (strict || out.empty()) throw std::runtime_error("zip 안의 파일을 풀 수 없음");
    }
    return {out.begin(), out.end()};
}

std::shared_ptr<Pack> Pack::subtree(std::string_view prefix) const {
    auto out = std::make_shared<Pack>();
    out->zip = zip;
    out->strict = strict;
    list(prefix, [&](const std::string& name) {
        if (name.size() > prefix.size()) out->files.emplace(name.substr(prefix.size()), files.at(name));
    });
    out->applyMetadata();
    return out;
}

std::regex javaPattern(const std::string& text) {
    const bool any = text.compare(0, 4, "(?i)") == 0;
    return std::regex(any ? text.substr(4) : text, any ? std::regex::ECMAScript | std::regex::icase : std::regex::ECMAScript);
}

struct Pack::Blocked { std::vector<std::pair<std::regex, std::regex>> rules; };

void Pack::applyMetadata(bool whole) {
    if (whole) {
        for (const auto& [path, e] : files) names.push_back(path);
        return std::sort(names.begin(), names.end());
    }
    std::vector<std::string> overlays;
    if (const auto meta = files.find("pack.mcmeta"); meta != files.end()) {
        try {
            const Json j = Json::first(load(meta->second));
            if (const Json* o = j.find("overlays"))
                for (const Json& e : o->at("entries").items())
                    if (applies(e)) overlays.push_back(e.at("directory").string());
        } catch (const JsonError&) {
            overlays.clear();  // 바닐라도 못 읽으면 없는 것으로 친다
        }
        try {
            const Json j = Json::first(load(meta->second));
            if (const Json* f = j.find("filter")) {
                auto all = std::make_shared<Blocked>();
                for (const Json& b : f->at("block").items()) all->rules.emplace_back(javaPattern(b.string("namespace", ".*")), javaPattern(b.string("path", ".*")));
                blocked = std::move(all);
            }
        } catch (const std::exception&) {}  // 정규식이 틀려도 바닐라는 거르기만 없는 것으로 친다 (MultiPackResourceManager.getPackFilterSection)
    }
    std::unordered_map<std::string, Entry> merged;
    for (const auto& [path, e] : files)
        if (path.compare(0, 7, "assets/") == 0 || path.compare(0, 5, "data/") == 0 || path.find('/') == std::string::npos) merged[path] = e;
    for (const std::string& dir : overlays)  // 뒤에 적힌 오버레이가 이긴다
        for (const auto& [path, e] : files)
            if (path.compare(0, dir.size() + 8, dir + "/assets/") == 0) merged[path.substr(dir.size() + 1)] = e;
    files = std::move(merged);
    for (const auto& [path, e] : files) if (!e.folder) names.push_back(path);  // 목록에는 폴더로 보인다
    std::sort(names.begin(), names.end());
}

std::optional<std::string> Pack::read(const std::string& path) const {
    const auto e = files.find(path);
    if (e == files.end()) return std::nullopt;
    return load(e->second);
}

void Pack::list(std::string_view prefix, const std::function<void(const std::string&)>& each) const {
    for (auto it = std::lower_bound(names.begin(), names.end(), prefix); it != names.end() && it->compare(0, prefix.size(), prefix) == 0; ++it) each(*it);
}

bool Pack::filters(std::string_view ns, std::string_view path) const {
    if (!blocked) return false;
    const std::string space(ns), file(path);
    return std::any_of(blocked->rules.begin(), blocked->rules.end(), [&](const auto& r) { return std::regex_search(space, r.first) && std::regex_search(file, r.second); });
}

std::optional<std::string> Resources::read(std::string_view id) const {
    const auto [ns, path] = splitId(id);
    for (auto p = packs.rbegin(); p != packs.rend(); ++p) {
        if (auto data = (*p)->read("assets/" + ns + "/" + path)) return data;
        if ((*p)->filters(ns, path)) break;
    }
    return std::nullopt;
}

std::optional<std::string> Resources::read(std::string_view id, std::uint64_t most) const {
    const auto [ns, path] = splitId(id);
    const auto file = "assets/" + ns + "/" + path;
    for (auto p = packs.rbegin(); p != packs.rend(); ++p) {
        if ((*p)->has(file)) return (*p)->size(file) <= most ? (*p)->read(file) : std::nullopt;
        if ((*p)->filters(ns, path)) break;
    }
    return std::nullopt;
}

std::optional<std::string> Resources::readMeta(std::string_view id) const {
    const auto [ns, path] = splitId(id);
    for (auto p = packs.rbegin(); p != packs.rend(); ++p) {
        if (auto data = (*p)->read("assets/" + ns + "/" + path + ".mcmeta")) return data;
        if ((*p)->has("assets/" + ns + "/" + path) || (*p)->filters(ns, path + ".mcmeta")) break;
    }
    return std::nullopt;
}

std::vector<std::string> Resources::readStack(std::string_view id, std::size_t* builtIn) const {
    const auto [ns, path] = splitId(id);
    std::vector<std::string> out;
    for (auto p = packs.rbegin(); p != packs.rend(); ++p) {
        if (auto data = (*p)->read("assets/" + ns + "/" + path)) {
            out.push_back(std::move(*data));
            if (builtIn && (*p == packs.front() || (*p)->launcher)) ++*builtIn;
        }
        if ((*p)->filters(ns, path)) break;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

std::size_t Resources::namespaces() const {
    std::set<std::string> found;
    for (const auto& pack : packs)
        pack->list("assets/", [&](const std::string& full) {
            const auto slash = full.find('/', 7);
            if (slash != full.npos && validNamespace(std::string_view(full).substr(7, slash - 7))) found.insert(full.substr(7, slash - 7));
        });
    return found.size();
}

std::vector<std::string> Resources::list(std::string_view directory, std::string_view suffix) const {
    std::set<std::string> found;
    for (const auto& pack : packs) {
        for (auto it = found.begin(); it != found.end();) {
            const auto [ns, path] = splitId(*it);
            it = pack->filters(ns, path) ? found.erase(it) : std::next(it);
        }
        pack->list("assets/", [&](const std::string& full) {
            const auto slash = full.find('/', 7);
            if (slash == std::string::npos) return;
            const std::string_view path = std::string_view(full).substr(slash + 1);
            if (!directory.empty() && (path.size() <= directory.size() || path.substr(0, directory.size()) != directory || path[directory.size()] != '/')) return;
            if (!endsWith(path, suffix) || (suffix.empty() && endsWith(path, ".mcmeta"))) return;
            const std::string_view ns = std::string_view(full).substr(7, slash - 7);
            if (validNamespace(ns) && validPath(path)) found.insert(std::string(ns) + ":" + std::string(path));
        });
    }
    return {found.begin(), found.end()};
}

std::vector<NamedResources> loadPackList(const fs::path& list) {
    std::ifstream in(list, std::ios::binary);
    if (!in) throw std::runtime_error("팩 목록을 열 수 없음: " + list.u8string());
    std::vector<NamedResources> out;
    std::shared_ptr<Pack> vanilla;
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        const auto tab = line.find('\t');
        if (tab == std::string::npos) continue;
        auto pack = Pack::open(fs::u8path(line.substr(tab + 1)));
        if (!vanilla) out.push_back({line.substr(0, tab), Resources({vanilla = pack})});
        else out.push_back({line.substr(0, tab), Resources({vanilla, pack})});
    }
    return out;
}

}  // namespace mc
