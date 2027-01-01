#include "script.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace mc::addons::lua {
namespace fs = std::filesystem;
namespace {

[[noreturn]] void failed() { throw std::runtime_error("file: unavailable or unsafe path"); }
bool missing() { return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND; }

std::wstring wide(const std::string& s) {  // UTF-8 이 아니면 비어 있다
    std::wstring out(s.size(), 0);
    out.resize(s.empty() ? 0 : std::size_t(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), out.data(), int(out.size()))));
    return out;
}
std::string narrow(std::wstring_view s) {  // 짝이 없는 글자가 들었으면 비어 있다
    std::string out(s.size() * 3, 0);
    out.resize(s.empty() ? 0 : std::size_t(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), int(s.size()), out.data(), int(out.size()), nullptr, nullptr)));
    return out;
}
// 윈도우가 이름을 견주는 방식 그대로. 대소문자만 바꿔서 막은 이름을 비켜 가지 못한다
bool starts(std::wstring_view name, std::wstring_view with) {
    return name.size() >= with.size() && CompareStringOrdinal(name.data(), int(with.size()), with.data(), int(with.size()), TRUE) == CSTR_EQUAL;
}
bool same(std::wstring_view a, std::wstring_view b) { return a.size() == b.size() && starts(a, b); }

// 플레이어가 붙인 이름은 그대로 받는다. 막는 것은 적힌 것과 다른 곳을 여는 이름뿐이다: 장치, 스트림(:), 짧은 이름(a~1), 끝의 점과 빈칸, 탐색기가 다른 것으로 여는 폴더(a.{...})
bool valid(const std::string& name) {
    const auto w = wide(name);
    if (w.empty() || w.size() > 255 || w.back() == L'.' || w.back() == L' ' || w.find(L".{") != w.npos) return false;
    for (std::size_t i = 0; i < w.size(); i++)
        if (w[i] < 32 || std::wcschr(L"<>:\"/\\|?*", w[i]) || (w[i] == L'~' && i + 1 < w.size() && w[i + 1] >= L'0' && w[i + 1] <= L'9')) return false;
    std::wstring_view stem = std::wstring_view(w).substr(0, w.find(L'.'));
    while (!stem.empty() && stem.back() == L' ') stem.remove_suffix(1);
    for (const auto* device : {L"con", L"prn", L"aux", L"nul", L"conin$", L"conout$"}) if (same(stem, device)) return false;
    return !(stem.size() == 4 && (starts(stem, L"com") || starts(stem, L"lpt")) && std::wcschr(L"0123456789\u00b9\u00b2\u00b3", stem[3]));
}

struct Place {
    std::vector<std::string> parts;
    bool shared = false;  // "/" 로 시작하면 인스턴스 폴더에서 센다. 아니면 이 애드온의 폴더
};
// 채팅에 서명하는 열쇠. 공식 런처의 .minecraft 를 인스턴스로 쓰면 로그인한 브라우저의 자료(webcache2)도 여기에 있다
bool secret(const std::string& folder) {
    const auto w = wide(folder);
    return same(w, L"profilekeys") || starts(w, L"webcache");
}
bool privateFile(const std::string& name) {
    const auto w = wide(name);
    const auto dot = w.find(L'.');
    return dot != w.npos && starts(std::wstring_view(w).substr(dot), L".secrets.json");
}
Place path(lua_State* l, bool folder, bool changes = false) {
    auto name = folder && lua_isnoneornil(l, 1) ? std::string() : str(l, 1, 1024);
    Place at;
    if (!name.empty() && name.front() == '/') at.shared = true, name.erase(0, 1);
    if (folder && name.empty()) return at;
    if (folder && name.size() > 1 && name.back() == '/') name.pop_back();
    auto& parts = at.parts;
    for (std::size_t start = 0;;) {
        const auto end = name.find('/', start);
        const auto part = name.substr(start, end - start);
        if (parts.size() >= 8 || !valid(part)) luaL_argerror(l, 1, "invalid storage path");
        parts.push_back(part);
        if (end == name.npos) break;
        start = end + 1;
    }
    if (!at.shared) return at;
    // 인스턴스 바로 밑의 파일은 클라이언트의 것이다. 명령 기록에는 서버의 비밀번호가 들어 있을 수 있다
    if (!folder && parts.size() < 2) luaL_argerror(l, 1, "files directly in the instance folder are private to the client");
    if (secret(parts[0])) luaL_argerror(l, 1, "this folder is private to the client");
    if (parts.size() >= 2 && same(wide(parts[0]), L"addons-data") && privateFile(parts[1])) luaL_argerror(l, 1, "private settings");
    if (changes && (same(wide(parts[0]), L"addons") || same(wide(parts[0]), L"addons-data"))) luaL_argerror(l, 1, "the folders of add-ons cannot be changed this way");
    return at;
}

// file.show_folder 가 이 폴더를 보여 주므로, 탐색기가 보기만 해도 밖에 닿는 것(바로 가기, desktop.ini)과 누르면 실행되는 것은 쓰지 못한다
bool plainData(const std::string& name) {
    static constexpr std::string_view kKinds[] = {"txt", "log", "csv", "tsv", "json", "jsonl", "md", "yml", "yaml", "toml", "cfg", "conf", "properties", "dat", "bin", "nbt",
                                                  "litematic", "schem", "schematic"};
    const auto dot = name.rfind('.');
    if (dot == name.npos) return true;
    auto kind = name.substr(dot + 1);
    for (char& c : kind) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return std::find(std::begin(kKinds), std::end(kKinds), kind) != std::end(kKinds);
}

bool recorded(const std::vector<std::string>& at) {  // Recording::kFolder 에 바로 있는 녹화
    const auto w = wide(at.back());
    return at.size() == 2 && same(wide(at.front()), L"replays") && w.size() > 4 && same(std::wstring_view(w).substr(w.size() - 4), L".eqr");
}

// 조상 폴더는 일을 마칠 때까지 이름을 바꾸거나 연결점으로 바꾸지 못하게 잡는다.
struct Handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    std::uint64_t bytes = 0;
    Handle() = default;
    Handle(const Handle&) = delete;
    ~Handle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    bool open(const fs::path& name, DWORD access, bool folder, DWORD how = OPEN_EXISTING, DWORD share = 0) {
        h = CreateFileW(name.c_str(), access, folder ? FILE_SHARE_READ | share : share, nullptr, how,
                        FILE_FLAG_OPEN_REPARSE_POINT | (folder ? FILE_FLAG_BACKUP_SEMANTICS : 0), nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            if (missing() && how == OPEN_EXISTING) return false;
            failed();
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if (GetFileType(h) != FILE_TYPE_DISK || !GetFileInformationByHandle(h, &info) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != folder ||
            (!folder && info.nNumberOfLinks != 1)) failed();
        bytes = std::uint64_t(info.nFileSizeHigh) << 32 | info.nFileSizeLow;
        return true;
    }
    void read(char* out, std::size_t count, lua_State* l = nullptr) const {
        while (count) {
            if (l) script(l).check(l);
            DWORD took = 0;
            if (!ReadFile(h, out, DWORD(std::min(count, kBlock)), &took, nullptr) || !took) failed();
            out += took, count -= took;
        }
    }
    void write(const char* data, std::size_t size, bool append) const {
        DWORD done = 0;
        if (append && !SetFilePointerEx(h, {}, nullptr, FILE_END)) failed();
        if (!WriteFile(h, data, DWORD(size), &done, nullptr) || done != size || (!append && !SetEndOfFile(h))) failed();
    }
};

struct Folders {
    std::deque<Handle> pins;
    int entries = 0, most = kStoredFiles;
    std::uint64_t bytes = 0;
    bool enter(const fs::path& p, bool create, bool count = false) {
        auto& dir = pins.emplace_back();
        if (dir.open(p, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, true)) return true;
        if (!create) return false;
        if (count && ++entries > kStoredFiles) failed();
        if (!CreateDirectoryW(p.c_str(), nullptr) || !dir.open(p, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, true)) failed();
        return true;
    }
    void walk(lua_State* l, const fs::path& dir, int depth, std::vector<std::string>* names = nullptr) {
        if (depth > 8) failed();
        script(l).check(l);
        WIN32_FIND_DATAW data{};
        struct Find {
            HANDLE h;
            ~Find() { if (h != INVALID_HANDLE_VALUE) FindClose(h); }
        } find{FindFirstFileW((dir / L"*").c_str(), &data)};
        if (find.h == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_NOT_FOUND) return;
            failed();
        }
        do {
            const std::wstring_view leaf(data.cFileName);
            if (leaf == L"." || leaf == L"..") continue;
            if (++entries > most) failed();
            if (!(entries & 63)) script(l).check(l);
            if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            const bool folder = data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
            if (!folder && !names) {
                const auto size = std::uint64_t(data.nFileSizeHigh) << 32 | data.nFileSizeLow;
                if (size > kStored - bytes) failed();
                bytes += size;
                continue;
            }
            if (names) {
                if (const auto part = narrow(leaf); valid(part)) names->push_back(part + (folder ? "/" : ""));
            } else {
                const auto child = dir / leaf;
                if (!enter(child, false)) failed();
                walk(l, child, depth + 1), pins.pop_back();
            }
        } while (FindNextFileW(find.h, &data));
        if (GetLastError() != ERROR_NO_MORE_FILES) failed();
    }
};

int folder(lua_State* l) {
    auto& s = script(l);
    auto& r = s.owner;
    if (!s.inKey && !s.inClick) return luaL_error(l, "file.show_folder requires a key or click");
    const auto place = path(l, true);
    const Script::Waiting disk(s);
    const auto now = Clock::now();
    if (now - r.opened < std::chrono::seconds(1)) return lua_pushboolean(l, 0), 1;
    r.opened = now;
    if (!r.view() || r.view()->at.home.empty()) failed();
    const auto& at = r.view()->at;
    Folders dirs;
    std::error_code error;
    auto dir = fs::absolute(place.shared ? at.home : at.home / "addons-data", error);
    if (error) failed();
    if (!place.shared) {
        if (!dirs.enter(dir, true)) failed();
        dir /= r.package.addon.id;
        if (!dirs.enter(dir, true)) failed();
    }
    for (const auto& part : place.parts) if (!dirs.enter(dir /= wide(part), false)) return lua_pushboolean(l, 0), 1;
    return lua_pushboolean(l, at.folder && at.folder(dir)), 1;
}

enum Mode { Read, Write, Append, List, Remove, Size, Send };
template <Mode mode> int access(lua_State* l) {
    constexpr bool writing = mode == Write || mode == Append;
    Script& s = script(l);
    Running& on = s.owner;
    const auto place = path(l, mode == List, writing || mode == Remove);
    const auto& parts = place.parts;
    const bool shared = place.shared;
    if constexpr (writing) if (!plainData(parts.back())) return luaL_argerror(l, 1, "only data files can be written, such as .txt, .json or .csv");
    std::size_t size = 0;
    const char* data = writing ? luaL_checklstring(l, 2, &size) : nullptr;
    if constexpr (writing || mode == Remove) {
        if (const auto now = Clock::now(); now - on.wroteAt >= std::chrono::seconds(1)) on.wroteAt = now, on.writes = 0, on.wrote = 0;
        if (on.writes >= kWrites || size > kWrite - on.wrote) return luaL_error(l, "file: write limit per second");
        on.writes++, on.wrote += size;
    }
    s.check(l);
    const Script::Waiting disk(s);
    auto dir = s.home();
    if (dir.empty()) failed();
    Folders dirs;
    const auto absent = [&] {
        if constexpr (mode == List) {
            if (parts.empty()) lua_newtable(l);
            else lua_pushnil(l);
        }
        else if constexpr (mode == Remove) lua_pushboolean(l, 0);
        else lua_pushnil(l);
        return 1;
    };
    if (shared) dirs.most = 65536;
    else {
        if (!dirs.enter(dir /= "addons-data", writing)) return absent();
        dir /= on.package.addon.id;
        if (!dirs.enter(dir, writing)) return absent();
        if constexpr (writing) dirs.walk(l, dir, 0);
    }
    for (std::size_t i = 0; i < parts.size() - (mode != List); i++) {
        dir /= wide(parts[i]);
        if (!dirs.enter(dir, writing, true)) return absent();
    }
    if constexpr (mode == List) {
        std::vector<std::string> names;
        dirs.walk(l, dir, 0, &names);
        if (shared && parts.empty()) names.erase(std::remove_if(names.begin(), names.end(), [](const auto& n) { return n.back() != '/' || secret(n.substr(0, n.size() - 1)); }), names.end());
        std::sort(names.begin(), names.end());
        if (shared && parts.size() == 1 && same(wide(parts[0]), L"addons-data"))
            names.erase(std::remove_if(names.begin(), names.end(), privateFile), names.end());
        lua_createtable(l, int(names.size()), 0);
        int n = 0;
        for (const auto& name : names) lua_pushlstring(l, name.data(), name.size()), lua_rawseti(l, -2, ++n);
        return 1;
    }
    const auto file = dir / wide(parts.back());
    Handle handle;
    if constexpr (mode == Size || mode == Send) {
        if (!handle.open(file, mode == Size ? FILE_READ_ATTRIBUTES : GENERIC_READ, false, OPEN_EXISTING, FILE_SHARE_READ | (shared || mode == Size ? FILE_SHARE_WRITE | FILE_SHARE_DELETE : 0))) return absent();
        if constexpr (mode == Send) {
            auto& out = *static_cast<WebFile*>(lua_touserdata(l, 2));
            out.size = handle.bytes, out.handle = std::shared_ptr<void>(std::exchange(handle.h, INVALID_HANDLE_VALUE), [](void* h) { CloseHandle(h); });
        }
        return lua_pushinteger(l, lua_Integer(handle.bytes)), 1;
    }
    if constexpr (mode == Read) {
        if (!handle.open(file, GENERIC_READ, false, OPEN_EXISTING, shared ? FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE : 0)) return absent();  // 클라이언트가 쓰고 있는 것(로그)도 읽는다
        if (handle.bytes > kRead) return luaL_error(l, "file: too large to read");
        luaL_Buffer buffer;
        auto* out = luaL_buffinitsize(l, &buffer, std::size_t(handle.bytes));
        handle.read(out, std::size_t(handle.bytes), l);
        luaL_pushresultsize(&buffer, std::size_t(handle.bytes));
        return 1;
    }
    if constexpr (mode == Remove) {
        const auto attributes = GetFileAttributesW(file.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            if (missing()) return absent();
            failed();
        }
        const bool isFolder = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (shared && !isFolder && !plainData(parts.back()) && !recorded(parts)) return luaL_argerror(l, 1, "only data files can be removed here, such as .txt, .json or .csv");
        if (!handle.open(file, DELETE | FILE_READ_ATTRIBUTES, isFolder)) return absent();
        FILE_DISPOSITION_INFO info{TRUE};
        if (!SetFileInformationByHandle(handle.h, FileDispositionInfo, &info, sizeof info)) failed();
    } else if constexpr (writing) {
        s.check(l);
        const auto permissions = GENERIC_WRITE | FILE_READ_ATTRIBUTES;
        const bool exists = handle.open(file, permissions, false);
        if (shared) dirs.bytes = handle.bytes;  // 플레이어의 폴더는 크기를 세지 않는다. 파일 하나의 한도만 남는다
        const auto rest = dirs.bytes - (mode == Write ? handle.bytes : 0);
        if (handle.bytes > dirs.bytes || rest > kStored || size > kStored - rest) return luaL_error(l, "file: 64 MB limit");
        if (!exists && (++dirs.entries > kStoredFiles || !handle.open(file, permissions, false, CREATE_NEW))) failed();
        handle.write(data, size, mode == Append);
    }
    return lua_pushboolean(l, 1), 1;
}

}  // namespace

static bool readData(const fs::path& path, std::string& out) try {
    Folders dirs;
    Handle file;
    if (!dirs.enter(path.parent_path(), false) || !file.open(path, GENERIC_READ, false) || file.bytes > kSaved) return false;
    out.resize(std::size_t(file.bytes));
    file.read(out.data(), out.size());
    return true;
} catch (const std::exception&) { return false; }

static bool writeData(const fs::path& path, const std::string& data) try {
    Handle parent;
    const auto next = fs::path(path).concat(L".new");
    {
        Folders dirs;
        if (!dirs.enter(path.parent_path(), true)) return false;
        Handle old, file;
        old.open(path, FILE_READ_ATTRIBUTES, false);
        file.open(next, GENERIC_WRITE | FILE_READ_ATTRIBUTES, false, OPEN_ALWAYS);
        file.write(data.data(), data.size(), false);
        // 파일 이름을 바꿀 때는 폴더에 쓰기를 허용하되 폴더 자체는 옮기지 못하게 한다.
        if (!parent.open(path.parent_path(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, true, OPEN_EXISTING, FILE_SHARE_WRITE)) return false;
    }
    return MoveFileExW(next.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
} catch (const std::exception&) { return false; }

bool readSaved(Script& s, std::string& out) { const Script::Waiting disk(s); return readData(s.store, out); }
bool writeSaved(Script& s) { const Script::Waiting disk(s); return writeData(s.store, *s.kept); }
bool privateSettings(const fs::path& file, std::string& data, bool write) {
    return write ? writeData(file, data) : readData(file, data);
}
bool dataName(const std::string& name) { return valid(name); }
int sendFile(lua_State* l) { return safe<access<Send>>(l); }

bool focused(const void* window) { return !window || GetForegroundWindow() == window; }

void openFiles(lua_State* l) {
    library(l, "file", {{"read", safe<access<Read>>}, {"write", safe<access<Write>>}, {"append", safe<access<Append>>},
                        {"list", safe<access<List>>}, {"remove", safe<access<Remove>>}, {"size", safe<access<Size>>}, {"show_folder", safe<folder>}});
}

}  // namespace mc::addons::lua
