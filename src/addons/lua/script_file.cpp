#include "script.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace mc::addons::lua {
namespace fs = std::filesystem;
namespace {

[[noreturn]] void failed() { throw std::runtime_error("file: unavailable or unsafe path"); }
bool missing() { return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND; }

bool valid(const std::string& name) {
    if (name.empty() || name.size() > 64 || name.back() == '.' || name.find("..") != name.npos || name.find('/') != name.npos || !validPath(name)) return false;
    const auto stem = name.substr(0, name.find('.'));
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul") return false;
    return !(stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0) && stem[3] >= '0' && stem[3] <= '9');
}
std::vector<std::string> path(lua_State* l, bool list) {
    auto name = list && lua_isnoneornil(l, 1) ? std::string() : str(l, 1, 200);
    if (list && name.empty()) return {};
    if (list && name.size() > 1 && name.back() == '/') name.pop_back();
    std::vector<std::string> parts;
    for (std::size_t start = 0;;) {
        const auto end = name.find('/', start);
        const auto part = name.substr(start, end - start);
        if (parts.size() >= 8 || !valid(part)) luaL_argerror(l, 1, "invalid storage path");
        parts.push_back(part);
        if (end == name.npos) return parts;
        start = end + 1;
    }
}

// file.show_folder 가 이 폴더를 보여 주므로, 탐색기가 보기만 해도 밖에 닿는 것(바로 가기, desktop.ini)과 누르면 실행되는 것은 쓰지 못한다
bool plainData(const std::string& name) {
    static constexpr std::string_view kKinds[] = {"txt", "log", "csv", "tsv", "json", "jsonl", "md", "yml", "yaml", "toml", "cfg", "conf", "properties", "dat", "bin", "nbt"};
    const auto dot = name.rfind('.');
    return dot == name.npos || std::find(std::begin(kKinds), std::end(kKinds), std::string_view(name).substr(dot + 1)) != std::end(kKinds);
}

// 조상 폴더는 일을 마칠 때까지 이름을 바꾸거나 연결점으로 바꾸지 못하게 잡는다.
struct Handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    std::uint64_t bytes = 0;
    Handle() = default;
    Handle(const Handle&) = delete;
    ~Handle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    bool open(const fs::path& name, DWORD access, bool folder, DWORD how = OPEN_EXISTING, DWORD share = 0) {
        h = CreateFileW(name.c_str(), access, folder ? FILE_SHARE_READ | share : 0, nullptr, how,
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
    int entries = 0;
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
            if (++entries > kStoredFiles) failed();
            if (!(entries & 63)) script(l).check(l);
            if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            const bool folder = data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
            if (!folder && !names) {
                const auto size = std::uint64_t(data.nFileSizeHigh) << 32 | data.nFileSizeLow;
                if (size > kStored - bytes) failed();
                bytes += size;
                continue;
            }
            const auto part = fs::path(leaf).u8string();
            if (!valid(part)) {
                if (names) continue;
                failed();
            }
            if (names) names->push_back(part + (folder ? "/" : ""));
            else {
                const auto child = dir / part;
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
    if (lua_gettop(l)) return luaL_error(l, "file.show_folder takes no arguments");
    if (!s.inKey && !s.inClick) return luaL_error(l, "file.show_folder requires a key or click");
    const auto now = Clock::now();
    if (now - r.opened < std::chrono::seconds(1)) return lua_pushboolean(l, 0), 1;
    r.opened = now;
    if (!r.view() || r.view()->at.home.empty()) failed();
    const auto& at = r.view()->at;
    Folders dirs;
    std::error_code error;
    const auto root = fs::absolute(at.home / "addons-data", error);
    if (error || !dirs.enter(root, true)) failed();
    const auto dir = root / r.package.addon.id;
    if (!dirs.enter(dir, true)) failed();
    return lua_pushboolean(l, at.folder && at.folder(dir)), 1;
}

enum Mode { Read, Write, Append, List, Remove };
template <Mode mode> int access(lua_State* l) {
    constexpr bool writing = mode == Write || mode == Append;
    Script& s = script(l);
    Running& on = s.owner;
    const auto parts = path(l, mode == List);
    if constexpr (writing) if (!plainData(parts.back())) return luaL_argerror(l, 1, "only data files can be written, such as .txt, .json or .csv");
    std::size_t size = 0;
    const char* data = writing ? luaL_checklstring(l, 2, &size) : nullptr;
    if constexpr (writing || mode == Remove) {
        if (const auto now = Clock::now(); now - on.wroteAt >= std::chrono::seconds(1)) on.wroteAt = now, on.writes = 0, on.wrote = 0;
        if (on.writes >= kWrites || size > kWrite - on.wrote) return luaL_error(l, "file: write limit per second");
        on.writes++, on.wrote += size;
    }
    s.check(l);
    if (!on.view() || on.view()->at.home.empty()) failed();
    Folders dirs;
    auto dir = on.view()->at.home / "addons-data";
    const auto absent = [&] {
        if constexpr (mode == List) {
            if (parts.empty()) lua_newtable(l);
            else lua_pushnil(l);
        }
        else if constexpr (mode == Remove) lua_pushboolean(l, 0);
        else lua_pushnil(l);
        return 1;
    };
    if (!dirs.enter(dir, writing)) return absent();
    dir /= on.package.addon.id;
    if (!dirs.enter(dir, writing)) return absent();
    if constexpr (writing) dirs.walk(l, dir, 0);
    for (std::size_t i = 0; i < parts.size() - (mode != List); i++) {
        dir /= parts[i];
        if (!dirs.enter(dir, writing, true)) return absent();
    }
    if constexpr (mode == List) {
        std::vector<std::string> names;
        dirs.walk(l, dir, 0, &names);
        std::sort(names.begin(), names.end());
        lua_createtable(l, int(names.size()), 0);
        int n = 0;
        for (const auto& name : names) lua_pushlstring(l, name.data(), name.size()), lua_rawseti(l, -2, ++n);
        return 1;
    }
    const auto file = dir / parts.back();
    Handle handle;
    if constexpr (mode == Read) {
        if (!handle.open(file, GENERIC_READ, false)) return absent();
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
        if (!handle.open(file, DELETE | FILE_READ_ATTRIBUTES, (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)) return absent();
        FILE_DISPOSITION_INFO info{TRUE};
        if (!SetFileInformationByHandle(handle.h, FileDispositionInfo, &info, sizeof info)) failed();
    } else if constexpr (writing) {
        s.check(l);
        const auto permissions = GENERIC_WRITE | FILE_READ_ATTRIBUTES;
        const bool exists = handle.open(file, permissions, false);
        if (handle.bytes > dirs.bytes || size > kStored - dirs.bytes + (mode == Write ? handle.bytes : 0)) return luaL_error(l, "file: 64 MB limit");
        if (!exists && (++dirs.entries > kStoredFiles || !handle.open(file, permissions, false, CREATE_NEW))) failed();
        handle.write(data, size, mode == Append);
    }
    return lua_pushboolean(l, 1), 1;
}

}  // namespace

bool readSaved(Script& s, std::string& out) try {
    Folders dirs;
    Handle file;
    if (!dirs.enter(s.store.parent_path(), false) || !file.open(s.store, GENERIC_READ, false) || file.bytes > kSaved) return false;
    out.resize(std::size_t(file.bytes));
    file.read(out.data(), out.size());
    return true;
} catch (const std::exception&) { return false; }

bool writeSaved(Script& s) try {
    Handle parent;
    const auto next = fs::path(s.store).concat(L".new");
    {
        Folders dirs;
        if (!dirs.enter(s.store.parent_path(), true)) return false;
        Handle old, file;
        old.open(s.store, FILE_READ_ATTRIBUTES, false);
        file.open(next, GENERIC_WRITE | FILE_READ_ATTRIBUTES, false, OPEN_ALWAYS);
        file.write(s.kept->data(), s.kept->size(), false);
        // 파일 이름을 바꿀 때는 폴더에 쓰기를 허용하되 폴더 자체는 옮기지 못하게 한다.
        if (!parent.open(s.store.parent_path(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, true, OPEN_EXISTING, FILE_SHARE_WRITE)) return false;
    }
    return MoveFileExW(next.c_str(), s.store.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
} catch (const std::exception&) { return false; }

bool focused(const void* window) { return !window || GetForegroundWindow() == window; }

void openFiles(lua_State* l) {
    library(l, "file", {{"read", safe<access<Read>>}, {"write", safe<access<Write>>}, {"append", safe<access<Append>>},
                        {"list", safe<access<List>>}, {"remove", safe<access<Remove>>}, {"show_folder", safe<folder>}});
}

}  // namespace mc::addons::lua
