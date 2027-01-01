#include "instance_zip.h"
#include "json.h"
#include "words.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#define NOMINMAX
#include <windows.h>

namespace mc::instance_zip {
namespace fs = std::filesystem;
namespace {

constexpr std::uint64_t kMost = 0xfff00000;  // ZIP64 를 쓰지 않는다
constexpr std::size_t kChunk = 1 << 20;
constexpr const char* kHome = ".minecraft/";

struct Crc {
    std::uint32_t value = ~0u;
    void add(const void* data, std::size_t n) {
        static const auto table = [] {
            std::array<std::uint32_t, 256> t{};
            for (std::uint32_t i = 0; i < 256; i++) {
                t[i] = i;
                for (int k = 0; k < 8; k++) t[i] = t[i] >> 1 ^ (t[i] & 1 ? 0xedb88320u : 0);
            }
            return t;
        }();
        for (const auto* p = static_cast<const std::uint8_t*>(data); n--; p++) value = table[(value ^ *p) & 255] ^ value >> 8;
    }
};

std::string lowered(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32;
    return s;
}
bool starts(const std::string& s, std::string_view head) { return s.compare(0, head.size(), head) == 0; }
bool ends(const std::string& s, std::string_view tail) { return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0; }
[[noreturn]] void fail(const char* english, const char* hangul) { throw std::runtime_error(phrase(english, hangul)); }
[[noreturn]] void unwritten() { fail("Could not write the file. Is the disk full?", "파일을 쓰지 못했습니다. 디스크 공간을 확인해 주세요."); }
[[noreturn]] void broken() { fail("That file is damaged.", "파일이 깨졌습니다."); }

struct File {
    fs::path at;
    std::string name;
    std::uint64_t size = 0;
};
std::vector<File> inside(const fs::path& home, unsigned parts, std::error_code& failed) {  // failed: 도중에 훑지 못했다. 그 뒤의 것은 빠져 있다
    std::vector<File> out;
    std::error_code none;
    bool lost = false;
    for (auto it = fs::recursive_directory_iterator(home, failed); !failed && it != fs::recursive_directory_iterator(); it.increment(failed)) {
        const bool folder = it->is_directory(none);
        const std::string name = it->path().lexically_relative(home).generic_u8string();
        const DWORD kind = GetFileAttributesW(it->path().c_str());
        const bool link = kind == INVALID_FILE_ATTRIBUTES || (kind & FILE_ATTRIBUTE_REPARSE_POINT);  // 다른 곳으로 이어진 폴더는 따라가지 않는다
        const unsigned part = partOf(folder ? name + "/" : name);
        lost = lost || (kind == INVALID_FILE_ATTRIBUTES && (part & parts));
        if (folder && (link || !(part & parts))) it.disable_recursion_pending();
        if (!folder && !link && (part & parts) && it->is_regular_file(none)) out.push_back({it->path(), name, it->file_size(none)});
    }
    if (lost && !failed) failed = std::make_error_code(std::errc::io_error);
    std::sort(out.begin(), out.end(), [](const File& a, const File& b) { return a.name < b.name; });
    return out;
}

class Writer {  // 압축하지 않는다. 거의 다 팩과 그림이라 줄지 않는다
public:
    Writer(const fs::path& to, Job& j, std::uint64_t all) : out(to, std::ios::binary), job(j), total(std::max<std::uint64_t>(1, all)) { if (!out) unwritten(); }
    void file(const std::string& name, const fs::path& from) {
        std::ifstream in(from, std::ios::binary);
        if (!in) throw std::runtime_error(phrase("Could not read ", "읽지 못했습니다: ") + from.u8string());
        begin(name);
        while (in) {
            in.read(part.data(), std::streamsize(part.size()));
            put(part.data(), std::size_t(in.gcount()));
        }
        if (in.bad()) throw std::runtime_error(phrase("Could not read ", "읽지 못했습니다: ") + from.u8string());
        end();
    }
    void text(const std::string& name, const std::string& body) { begin(name), put(body.data(), body.size()), end(); }
    void finish() {
        const std::uint64_t from = at;
        for (const Entry& e : entries) head(0x02014b50, e), raw(e.name.data(), e.name.size());
        const std::uint64_t size = at - from;
        number(0x06054b50, 4), number(0, 4), number(entries.size(), 2), number(entries.size(), 2), number(size, 4), number(from, 4), number(0, 2);
        if (!out.flush()) unwritten();
    }

private:
    struct Entry {
        std::string name;
        std::uint32_t crc = 0;
        std::uint64_t size = 0, at = 0;
    };
    std::ofstream out;
    Job& job;
    std::vector<Entry> entries;
    std::uint64_t at = 0, total, gone = 0;
    std::vector<char> part = std::vector<char>(kChunk);
    Crc crc;
    void raw(const void* p, std::size_t n) { out.write(static_cast<const char*>(p), std::streamsize(n)), at += n; }
    void number(std::uint64_t v, int n) {
        char b[8];
        for (int i = 0; i < n; i++) b[i] = char(v >> 8 * i);
        raw(b, std::size_t(n));
    }
    void head(std::uint32_t kind, const Entry& e) {
        const bool list = kind == 0x02014b50;
        number(kind, 4);
        if (list) number(20, 2);
        number(20, 2), number(0x800, 2), number(0, 2), number(0, 2), number(0x5c21, 2);  // 이름은 UTF-8, 그대로 담음, 2026-01-01
        number(e.crc, 4), number(e.size, 4), number(e.size, 4), number(e.name.size(), 2), number(0, 2);
        if (list) number(0, 2), number(0, 2), number(0, 2), number(0, 4), number(e.at, 4);
    }
    void begin(const std::string& name) {
        if (entries.size() >= 65000) fail("There are too many files for one zip.", "파일이 너무 많아 zip 하나에 담을 수 없습니다.");
        entries.push_back({name, 0, 0, at}), crc = {};
        head(0x04034b50, entries.back()), raw(name.data(), name.size());
    }
    void put(const char* data, std::size_t n) {
        if (job.stop) throw Stopped();
        if (at + n > kMost) fail("This is too big for one file (4 GB).", "파일 하나에 담기에는 너무 큽니다(4GB).");
        crc.add(data, n), raw(data, n), entries.back().size += n, gone += n;
        job.progress = std::min(1.f, float(double(gone) / double(total)));
        if (!out) unwritten();
    }
    void end() {  // 크기와 CRC 는 다 읽은 다음에 안다. 머리로 돌아가 고쳐 적는다
        Entry& e = entries.back();
        e.crc = ~crc.value;
        const std::uint64_t back = at;
        out.seekp(std::streamoff(e.at)), head(0x04034b50, e), out.seekp(0, std::ios::end), at = back;
        if (!out) unwritten();
    }
};

// 남이 준 파일이다. Pack 은 자바처럼 너그럽게 읽는 것이 일이라 여기서는 따로 읽는다: 적힌 것이 하나라도 거짓이면 그만둔다
class Reader {
public:
    struct Entry {
        std::string name;
        int method = 0;
        std::uint32_t crc = 0;
        std::uint64_t packed = 0, size = 0, at = 0;
    };
    std::vector<Entry> entries;
    explicit Reader(const fs::path& file) : in(file, std::ios::binary) {
        if (!in) fail("Could not read the file.", "파일을 읽지 못했습니다.");
        in.seekg(0, std::ios::end), length = std::uint64_t(in.tellg());
        const std::size_t n = std::size_t(std::min<std::uint64_t>(length, 65535 + 22));
        const std::string tail = read(length - n, n);
        const std::size_t end = tail.rfind("PK\5\6");
        if (end == tail.npos || end + 22 > tail.size()) fail("That file is not a zip.", "zip 파일이 아닙니다.");
        const std::uint64_t count = little(tail, end + 10, 2), size = little(tail, end + 12, 4), from = little(tail, end + 16, 4);
        if (count == 0xffff || from == 0xffffffff || size > 64u << 20) fail("That zip is too big (4 GB).", "너무 큰 zip 입니다(4GB).");
        const std::string list = read(from, std::size_t(size));
        std::size_t p = 0;
        for (std::uint64_t i = 0; i < count; i++) {
            if (p + 46 > list.size() || little(list, p, 4) != 0x02014b50) broken();
            Entry e;
            const std::uint64_t flags = little(list, p + 8, 2);
            e.method = int(little(list, p + 10, 2)), e.crc = std::uint32_t(little(list, p + 16, 4)), e.packed = little(list, p + 20, 4), e.size = little(list, p + 24, 4), e.at = little(list, p + 42, 4);
            const std::size_t name = std::size_t(little(list, p + 28, 2)), rest = std::size_t(little(list, p + 30, 2) + little(list, p + 32, 2));
            if (p + 46 + name > list.size()) broken();
            e.name = list.substr(p + 46, name);
            if (!(flags & 0x800)) e.name = wide(e.name);
            std::replace(e.name.begin(), e.name.end(), '\\', '/');
            if (flags & 1) fail("That zip has a password.", "암호가 걸린 zip 입니다.");
            entries.push_back(std::move(e)), p += 46 + name + rest;
        }
    }
    const Entry* find(const std::string& name) const {
        const auto it = std::find_if(entries.begin(), entries.end(), [&](const Entry& e) { return e.name == name; });
        return it == entries.end() ? nullptr : &*it;
    }
    std::string text(const Entry& e, std::size_t most) {
        if (e.size > most) broken();
        std::string out;
        each(e, [&](const char* d, std::size_t n) { out.append(d, n); });
        return out;
    }
    template <class F> void each(const Entry& e, F&& put) {
        const std::string head = read(e.at, 30);
        if (little(head, 0, 4) != 0x04034b50) broken();
        std::uint64_t from = e.at + 30 + little(head, 26, 2) + little(head, 28, 2), left = e.packed;
        Crc crc;
        if (e.method == 0) {
            if (e.packed != e.size) broken();
            while (left) {
                const std::string part = read(from, std::size_t(std::min<std::uint64_t>(left, kChunk)));
                crc.add(part.data(), part.size()), put(part.data(), part.size()), from += part.size(), left -= part.size();
            }
        } else if (e.method == 8) {
            if (e.size > 1u << 30 || e.size > e.packed * 1032 + 64) broken();  // deflate 가 줄일 수 있는 만큼
            const std::string packed = read(from, std::size_t(left));
            std::vector<std::uint8_t> out(std::size_t(e.size));
            if (e.size && !inflateRaw(reinterpret_cast<const std::uint8_t*>(packed.data()), packed.size(), out)) broken();
            crc.add(out.data(), out.size()), put(reinterpret_cast<const char*>(out.data()), out.size());
        } else fail("That zip is packed in a way this launcher cannot read.", "이 런처가 풀 수 없는 방식으로 묶은 zip 입니다.");
        if (~crc.value != e.crc) broken();
    }

private:
    std::ifstream in;
    std::uint64_t length = 0;
    static std::uint64_t little(const std::string& s, std::size_t at, int n) {
        std::uint64_t v = 0;
        for (int i = 0; i < n; i++) v |= std::uint64_t(std::uint8_t(s[at + std::size_t(i)])) << 8 * i;
        return v;
    }
    std::string read(std::uint64_t at, std::size_t n) {
        if (at > length || n > length - at) broken();
        std::string out(n, 0);
        in.clear(), in.seekg(std::streamoff(at)), in.read(out.data(), std::streamsize(n));
        if (std::size_t(in.gcount()) != n) broken();
        return out;
    }
    static std::string wide(const std::string& s) {  // 탐색기로 묶은 zip 은 이름이 이 PC 의 옛 부호로 적혀 있다
        if (s.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0)) return s;
        std::wstring w(s.size(), 0);
        w.resize(std::size_t(std::max(0, MultiByteToWideChar(CP_OEMCP, 0, s.data(), int(s.size()), w.data(), int(w.size())))));
        return fs::path(w).u8string();
    }
};

std::string plainVersion(const std::string& s) { return s.size() <= 24 && s.find_first_not_of("0123456789.abcdefghijklmnopqrstuvwxyz-_") == s.npos ? s : std::string(); }  // 런처에 보이는 글이다. 1.21.4, 25w14a, 1.21-rc1

}  // namespace

bool safe(const std::string& path) {
    if (path.empty() || path.size() > 1000 || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(), int(path.size()), nullptr, 0)) return false;
    if (path.find(".{") != path.npos || std::count(path.begin(), path.end(), '/') > 64) return false;  // 탐색기는 이름.{번호} 를 제어판 같은 것으로 연다
    for (std::size_t from = 0; from <= path.size();) {
        const std::size_t to = std::min(path.find('/', from), path.size());
        const std::string part = path.substr(from, to - from);
        std::string stem = lowered(part.substr(0, part.find('.')));
        while (!stem.empty() && stem.back() == ' ') stem.pop_back();
        if (part.empty() || part.back() == '.' || part.back() == ' ') return false;  // "." 과 ".." 도
        for (const char c : part) if (std::uint8_t(c) < 32 || std::strchr("<>:\"\\|?*", c)) return false;
        for (const char* device : {"con", "prn", "aux", "nul", "conin$", "conout$"}) if (stem == device) return false;
        if (starts(stem, "com") || starts(stem, "lpt")) for (const char* n : {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "\xc2\xb9", "\xc2\xb2", "\xc2\xb3"}) if (stem.substr(3) == n) return false;  // com1 과 com¹
        from = to + 1;
    }
    const std::string name = lowered(path.substr(path.rfind('/') + 1)), kind = name.find('.') == name.npos ? "" : name.substr(name.rfind('.') + 1);
    if (name == "desktop.ini" || name == "autorun.inf") return false;
    for (const char* bad : {"exe", "dll", "com", "scr", "bat", "cmd", "ps1", "psm1", "vbs", "vbe", "js", "jse", "wsf", "wsh", "hta", "msi", "msc", "jar", "lnk", "url", "website", "library-ms", "search-ms", "searchconnector-ms", "settingcontent-ms", "scf", "reg", "cpl", "pif", "chm", "application", "appref-ms", "vb", "ws", "wsc", "sct", "msp", "mst", "msix", "appx", "appinstaller", "inf", "rdp", "theme", "themepack", "iso", "img", "vhd", "vhdx", "py", "pyw", "jnlp", "diagcab"}) if (kind == bad) return false;
    return true;
}

unsigned partOf(const std::string& path) {
    const std::string p = lowered(path), top = p.substr(0, p.find('/'));
    if (top.size() == p.size()) {  // 바로 밑의 파일
        if (p == "options.txt" || p == "shaders.txt" || p == "hotbar.nbt") return Settings;
        return p == "servers.dat" ? Servers : 0;
    }
    if (p.find("/.") != p.npos) return 0;  // .git 처럼 도구가 쓰는 것
    if (top == "config") return p == "config/" || p == "config/imgur-preview.json" ? Settings : 0;  // 다른 런처에서 온 것에는 모드들의 설정이 있다
    if (top == "addons-data") return p.find(".secrets.json") != p.npos ? 0 : Saved;  // 적는 도중의 .secrets.json.new 도
    if (top == "screenshots") return p.back() == '/' || ends(p, ".png") ? Pictures : 0;
    return top == "resourcepacks" || top == "shaders" ? Packs : top == "addons" || top == "schematics" ? Addons : 0;
}

Weights weigh(const fs::path& home) {
    Weights out;
    std::error_code none;
    for (const File& f : inside(home, ~0u, none)) if (safe(f.name)) out[partOf(f.name)] += f.size;
    return out;
}

int pack(const Instance& from, unsigned parts, const fs::path& to, Job& job) {
    const fs::path part = to.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L".part", top = from.home.parent_path();
    try {
        std::error_code failed;
        std::vector<File> files = inside(from.home, parts, failed);
        if (failed) fail("The files of the instance could not be read.", "인스턴스의 파일을 읽지 못했습니다.");
        const auto odd = std::remove_if(files.begin(), files.end(), [](const File& f) { return !safe(f.name); });
        const int left = int(files.end() - odd);
        files.erase(odd, files.end());
        std::uint64_t all = 0;
        for (const File& f : files) all += f.size;
        {
            Writer zip(part, job, all);
            std::error_code none;
            Instance tag = from;
            tag.played = 0, zip.text("instance.json", Instances::label(tag));
            if (fs::is_regular_file(top / "icon.png", none)) zip.file("icon.png", top / "icon.png");
            for (const File& f : files) {
                if (f.name != "options.txt" || parts & Servers) { zip.file(kHome + f.name, f.at); continue; }
                std::ifstream in(f.at, std::ios::binary);  // 서버 목록을 빼 달라고 했으면 마지막에 친 주소도 뺀다
                if (!in) throw std::runtime_error(phrase("Could not read ", "읽지 못했습니다: ") + f.at.u8string());
                std::string rest;
                for (std::string line; std::getline(in, line);) if (!starts(line, "lastServer:")) rest += line + "\n";
                if (in.bad()) throw std::runtime_error(phrase("Could not read ", "읽지 못했습니다: ") + f.at.u8string());
                zip.text(kHome + f.name, rest);
            }
            zip.finish();
        }
        if (job.stop) throw Stopped();
        if (!MoveFileExW(part.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) unwritten();
        return left;
    } catch (...) {
        std::error_code none;
        fs::remove(part, none);
        throw;
    }
}

Taken unpack(const fs::path& file, const fs::path& into, Job& job) {
    Reader zip(file);
    // 인스턴스 = 이름표(instance.json, instance.cfg) 옆에 게임 폴더가 있는 맨 얕은 자리. 없으면 맨 얕은 .minecraft 의 위, 그것도 없으면 이름표만 있는 자리(아무것도 고르지 않고 내보낸 것). 프리즘은 minecraft 로도 적는다
    std::optional<std::string> top;
    std::set<std::string> games;
    for (const auto& e : zip.entries) for (const char* name : {"/.minecraft/", "/minecraft/"}) for (std::size_t at = ("/" + e.name).find(name); at != std::string::npos; at = ("/" + e.name).find(name, at + 1)) games.insert(e.name.substr(0, at));  // 바깥 폴더의 이름도 minecraft 일 수 있다
    const auto shallower = [&](const std::string& s) { return !top || std::count(s.begin(), s.end(), '/') < std::count(top->begin(), top->end(), '/'); };
    for (const auto& e : zip.entries) {
        if (e.name == "modrinth.index.json" || e.name == "manifest.json") fail("That is a modpack. Mods do not run in this client.", "모드팩입니다. 이 클라이언트에서는 모드가 돌지 않습니다.");
    }
    const auto labelled = [&](bool beside) {
        for (const auto& e : zip.entries) {
            const std::size_t name = e.name.rfind('/') + 1;
            if (("/" + e.name).find("/.minecraft/") != std::string::npos) continue;  // 게임 폴더 안의 것은 이름표가 아니다. 점이 없는 minecraft 는 묶은 사람이 붙인 폴더 이름일 수도 있다
            if (const std::string base = e.name.substr(name), dir = e.name.substr(0, name); (base == "instance.json" || base == "instance.cfg") && (beside ? games.count(dir) != 0 : std::none_of(games.begin(), games.end(), [&](const std::string& g) { return starts(dir, g + "minecraft/"); })) && shallower(dir)) top = dir;  // 게임 폴더 안의 설정 파일은 이름표가 아니다
        }
    };
    labelled(true);
    if (!top) for (const auto& e : zip.entries) if (const std::size_t at = ("/" + e.name).find("/.minecraft/"); at != std::string::npos && shallower(e.name.substr(0, at))) top = e.name.substr(0, at);
    if (!top) labelled(false);
    if (!top) fail("That file is not an exported instance.", "인스턴스를 내보낸 파일이 아닙니다.");
    const auto *ours = zip.find(*top + "instance.json"), *cfg = zip.find(*top + "instance.cfg");
    std::string home = *top + ".minecraft/";
    if (std::none_of(zip.entries.begin(), zip.entries.end(), [&](const auto& e) { return starts(e.name, home); })) home = *top + "minecraft/";

    Taken out;
    std::vector<std::pair<const Reader::Entry*, fs::path>> todo;
    std::uint64_t all = 0, gone = 0;
    for (const auto& e : zip.entries) {
        if (e.name.size() <= home.size() || !starts(e.name, home) || e.name.back() == '/') continue;
        const std::string name = e.name.substr(home.size());
        if (starts(lowered(name), "mods/") && ends(lowered(name), ".jar")) out.mods++;
        if (!partOf(name)) continue;
        if (!safe(name)) { out.files++; continue; }
        todo.emplace_back(&e, into / ".minecraft" / fs::u8path(name)), all += e.size;
    }
    std::string picture = "icon.png";
    if (ours) {  // 읽는 것은 Instances::read 다. 이상한 값은 거기서 걸러진다
        if (ours->size > 1 << 20) broken();
        todo.emplace_back(ours, into / "instance.json"), all += ours->size;
        try { out.version = plainVersion(Json::parse(zip.text(*ours, 1 << 20)).string("version", "")); } catch (const JsonError&) {}
    } else if (cfg) {  // MultiMC, 프리즘
        const std::string text = zip.text(*cfg, 1 << 20);
        for (std::size_t a = 0, b; a < text.size(); a = b + 1) {
            b = std::min(text.find('\n', a), text.size());
            std::string line = text.substr(a, b - a);
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (starts(line, "name=") && out.name.empty()) out.name = line.substr(5);
            if (starts(line, "iconKey=")) picture = line.substr(8) + ".png";
        }
        if (out.name.size() > 1 && out.name.front() == '"' && out.name.back() == '"') out.name = out.name.substr(1, out.name.size() - 2);
        if (const auto* parts = zip.find(*top + "mmc-pack.json")) try {
            const Json all_ = Json::parse(zip.text(*parts, 1 << 20));
            for (const Json& c : all_.at("components").items()) if (c.string("uid", "") == "net.minecraft") out.version = plainVersion(c.string("version", ""));
        } catch (const JsonError&) {}
    }
    if (const auto* icon = zip.find(*top + picture); icon && icon->size <= 4u << 20) {
        const std::string bytes = zip.text(*icon, 4u << 20);
        out.icon.assign(bytes.begin(), bytes.end());
    }

    std::error_code none;
    if (fs::exists(into, none)) fail("The files of an earlier import are in the way. Restart the computer and try again.", "지난번에 가져오던 파일이 남아 있습니다. PC를 다시 켠 뒤 해 주세요.");
    if (const auto room = fs::space(into.parent_path(), none); !none && room.available < all + (256ull << 20)) fail("There is not enough disk space.", "디스크 공간이 모자랍니다.");
    try {
        fs::create_directories(into / ".minecraft");
        for (const auto& [e, to] : todo) {
            if (job.stop) throw Stopped();  // 빈 파일뿐이어도 그만둘 수 있게
            fs::create_directories(to.parent_path());
            std::ofstream file_(to, std::ios::binary);
            zip.each(*e, [&, &made = file_](const char* data, std::size_t n) {
                if (job.stop) throw Stopped();
                if (!made.write(data, std::streamsize(n))) unwritten();
                gone += n, job.progress = float(double(gone) / double(std::max<std::uint64_t>(1, all)));
            });
            if (!file_.flush()) unwritten();
        }
        if (job.stop) throw Stopped();
    } catch (const fs::filesystem_error&) {  // 이름이 너무 길거나, 파일과 폴더의 이름이 겹친다
        fs::remove_all(into, none);
        unwritten();
    } catch (...) {
        fs::remove_all(into, none);
        throw;
    }
    return out;
}

}  // namespace mc::instance_zip
