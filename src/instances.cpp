#include "instances.h"
#include "json.h"

#include <algorithm>
#include <ctime>
#include <fstream>
#include <iterator>
#include <stdexcept>
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

#pragma comment(lib, "user32")
#pragma comment(lib, "shell32")

namespace mc {
namespace fs = std::filesystem;
namespace {

constexpr const char *kFile = "instance.json", *kLock = "instance.lock";

std::string trimmed(const std::string& s) {
    const auto from = s.find_first_not_of(" \t\r\n");
    return from == s.npos ? "" : s.substr(from, s.find_last_not_of(" \t\r\n") - from + 1);
}

std::wstring lower(const std::string& name) {  // 윈도우의 폴더처럼 대소문자를 가리지 않고 견준다
    std::wstring w = fs::u8path(name).wstring();
    if (!w.empty()) CharLowerBuffW(w.data(), DWORD(w.size()));
    return w;
}

std::wstring folderName(const std::string& name) {  // 폴더에 쓸 수 없는 글자는 _ 로
    std::wstring w = fs::u8path(name).wstring().substr(0, 60);
    for (wchar_t& c : w) if (c < 32 || std::wcschr(L"<>:\"/\\|?*", c)) c = L'_';
    while (!w.empty() && (w.back() == L'.' || w.back() == L' ')) w.pop_back();
    const std::wstring stem = w.substr(0, w.find(L'.'));
    static const wchar_t* reserved[]{L"CON", L"PRN", L"AUX", L"NUL", L"COM1", L"COM2", L"COM3", L"COM4", L"COM5", L"COM6", L"COM7", L"COM8", L"COM9", L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9"};
    if (w.empty() || std::any_of(std::begin(reserved), std::end(reserved), [&](const wchar_t* r) { return !_wcsicmp(r, stem.c_str()); })) w = L"_" + w;
    return w;
}

void write(const Instance& i) {
    std::string text = "{\"name\": \"";
    for (const char c : i.name) {
        if (c == '"' || c == '\\') text += '\\';
        if (static_cast<unsigned char>(c) >= 32) text += c;
    }
    text += "\", \"played\": \"" + std::to_string(i.played) + "\"" + (i.icon.empty() ? "" : ", \"icon\": \"" + i.icon + "\"") + "}\n";
    const fs::path to = i.home / kFile, next = i.home / "instance.json.tmp";
    {
        std::ofstream out(next, std::ios::binary);
        if (!(out << text) || !out.flush()) throw std::runtime_error("Could not write " + to.u8string());
    }
    if (!MoveFileExW(next.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) throw std::runtime_error("Could not write " + to.u8string());
}

Instance read(const fs::path& home, const std::string& otherwise, bool first) {
    Instance out{home, otherwise, 0, {}, first};
    try {
        std::ifstream in(home / kFile, std::ios::binary);
        const Json j = Json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
        if (const std::string name = trimmed(j.string("name", "")); !name.empty()) out.name = name;
        out.played = std::atoll(j.string("played", "0").c_str());
        out.icon = j.string("icon", "");
        if (out.icon.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != out.icon.npos) out.icon.clear();
    } catch (const std::exception&) {}  // 아직 없거나 손으로 고치다 틀렸다
    return out;
}

}  // namespace

bool Instance::running() const {
    const HANDLE h = CreateFileW((home / kLock).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) return CloseHandle(h), false;
    return GetLastError() == ERROR_SHARING_VIOLATION;
}

std::shared_ptr<void> Instances::hold(const fs::path& home) {  // 프로그램이 죽어도 윈도우가 놓아 준다
    const HANDLE h = CreateFileW((home / kLock).c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return nullptr;
    return std::shared_ptr<void>(h, [](void* p) { CloseHandle(p); });
}

Instances::Instances(fs::path base, std::string v) : first(std::move(base)), folder(first.parent_path() / "instances"), version(std::move(v)) { load(); }

void Instances::load() {
    list.assign(1, read(first, version, true));
    std::error_code none;
    for (const auto& e : fs::directory_iterator(folder, none))
        if (const fs::path home = e.path() / ".minecraft"; fs::is_directory(home, none)) list.push_back(read(home, e.path().filename().u8string(), false));
    std::stable_sort(list.begin() + 1, list.end(), [](const Instance& a, const Instance& b) { return lower(a.name) < lower(b.name); });
}

std::string Instances::fresh(const std::string& wanted) const {
    const std::string name = trimmed(wanted).empty() ? version : trimmed(wanted);
    const auto taken = [&](const std::string& n) { return std::any_of(list.begin(), list.end(), [&](const Instance& i) { return lower(i.name) == lower(n); }); };
    std::string out = name;
    for (int n = 2; taken(out); n++) out = name + " (" + std::to_string(n) + ")";
    return out;
}

std::size_t Instances::indexOf(const fs::path& home) const {
    for (std::size_t i = 0; i < list.size(); i++) {
        std::error_code none;
        if (fs::equivalent(list[i].home, home, none)) return i;
    }
    return list.size();
}

std::size_t Instances::add(const std::string& name) {
    const std::wstring base = folderName(name);
    fs::path at = folder / base;
    for (int n = 2; fs::exists(at); n++) at = folder / (base + L" (" + std::to_wstring(n) + L")");
    fs::create_directories(at / ".minecraft");
    write({at / ".minecraft", name});
    load();
    return indexOf(at / ".minecraft");
}

std::size_t Instances::create(const std::string& name) { return add(fresh(name)); }

std::size_t Instances::copy(std::size_t from, const std::string& name) {
    const Instance source = list.at(from);
    const std::size_t made = add(fresh(name));
    const fs::path to = list[made].home;
    static const wchar_t* skipped[]{L"instance.json", L"instance.json.tmp", L"instance.lock", L"logs", L"crash-reports"};
    static const wchar_t* shared[]{L"assets", L"versions", L"bin", L"accounts.json", L"accounts.json.tmp"};
    try {
        for (const auto& e : fs::directory_iterator(source.home)) {
            const std::wstring file = e.path().filename().wstring();
            const auto same = [&](const wchar_t* s) { return !_wcsicmp(s, file.c_str()); };
            if (std::any_of(std::begin(skipped), std::end(skipped), same) || (source.first && std::any_of(std::begin(shared), std::end(shared), same))) continue;
            fs::copy(e.path(), to / e.path().filename(), fs::copy_options::recursive);
        }
    } catch (...) {  // 반만 베낀 것을 남기지 않는다. 방금 만든 폴더다
        std::error_code none;
        fs::remove_all(to.parent_path(), none);
        load();
        throw;
    }
    return made;
}

void Instances::rename(std::size_t index, const std::string& name) {
    const Instance old = list.at(index);
    list.erase(list.begin() + std::ptrdiff_t(index));  // 자기 이름은 이미 있는 것으로 치지 않는다
    const std::string chosen = fresh(name);
    write({old.home, chosen, old.played, old.icon});
    load();
}

void Instances::dress(std::size_t index, const std::string& icon, const Image* picture) {
    Instance& i = list.at(index);
    if (picture) picture->save(i.home / "icon.png");
    i.icon = icon;
    write(i);
}

void Instances::remove(std::size_t index) {
    const Instance gone = list.at(index);
    if (gone.first || gone.running()) throw std::runtime_error("This instance is in use.");
    std::wstring path = gone.home.parent_path().wstring();
    path.push_back(L'\0');  // 목록은 빈 글로 끝난다
    SHFILEOPSTRUCTW job{};
    job.wFunc = FO_DELETE, job.pFrom = path.c_str(), job.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT | FOF_WANTNUKEWARNING;
    const int failed = SHFileOperationW(&job);
    load();
    if (failed || job.fAnyOperationsAborted) throw std::runtime_error("Could not move the instance to the Recycle Bin.");
}

void Instances::touch(const fs::path& home) {
    const std::size_t i = indexOf(home);
    if (i == list.size()) return;
    list[i].played = std::int64_t(std::time(nullptr));
    write(list[i]);
}

}  // namespace mc
