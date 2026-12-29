#include "instances.h"
#include "addons/addons.h"
#include "app_name.h"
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

constexpr const char* kFile = "instance.json";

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
    text += "\", \"played\": \"" + std::to_string(i.played) + "\"" + (i.icon.empty() ? "" : ", \"icon\": \"" + i.icon + "\"") + ", \"version\": \"" + i.version + (i.size.first ? "\", \"size\": \"" + std::to_string(i.size.first) + "x" + std::to_string(i.size.second) : "") + "\", \"addons\": [";
    for (const std::string& a : i.addons) text += (a == *i.addons.begin() ? "\"" : ", \"") + a + "\"";
    text += i.off.empty() ? "" : "], \"off\": [";
    for (const std::string& a : i.off) text += (a == *i.off.begin() ? "\"" : ", \"") + a + "\"";
    text += "]}\n";
    const fs::path to = i.home.parent_path() / kFile, next = i.home.parent_path() / "instance.json.tmp";
    {
        std::ofstream out(next, std::ios::binary);
        if (!(out << text) || !out.flush()) throw std::runtime_error(phrase("Could not write ", "저장하지 못했습니다: ") + to.u8string());
    }
    if (!MoveFileExW(next.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) throw std::runtime_error(phrase("Could not write ", "저장하지 못했습니다: ") + to.u8string());
}

Instance read(const fs::path& home, const std::string& otherwise) {
    Instance out{home, otherwise, 0, addons::usual(home), {}, "26.3", {}};  // 버전이 적히지 않은 것은 26.3 만 되던 때의 것
    try {
        std::ifstream in(home.parent_path() / kFile, std::ios::binary);
        const Json j = Json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
        if (const std::string name = trimmed(j.string("name", "")); !name.empty()) out.name = name;
        out.played = std::atoll(j.string("played", "0").c_str());
        out.icon = j.string("icon", "");
        if (const std::string v = j.string("version", ""); !v.empty() && v.find_first_not_of("0123456789.") == v.npos) out.version = v;
        if (int w = 0, h = 0; sscanf_s(j.string("size", "").c_str(), "%5dx%5d", &w, &h) == 2 && w >= 320 && h >= 240) out.size = {w, h};
        if (const Json* on = j.find("addons")) {
            out.addons.clear();
            for (const Json& a : on->items()) for (const addons::Addon* known : addons::all()) if (a.string() == known->id) out.addons.insert(known->id);
        }
        if (const Json* off = j.find("off"))  // 패키지의 id 는 [a-z0-9_-] 뿐이다
            for (const Json& a : off->items()) if (const std::string& id = a.string(); !id.empty() && id.size() <= 32 && id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == id.npos) out.off.insert(id);
        if (out.icon.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != out.icon.npos) out.icon.clear();
    } catch (const std::exception&) {}  // 아직 없거나 손으로 고치다 틀렸다
    return out;
}

}  // namespace

std::wstring Instances::mark(const fs::path& at) {
    std::error_code none;
    wchar_t name[64];
    swprintf_s(name, L"Local\\" APP_NAME ".%016llx", static_cast<unsigned long long>(std::hash<std::wstring>()(lower(fs::weakly_canonical(at, none).u8string()))));
    return name;
}

bool Instance::running() const {
    const HANDLE h = OpenEventW(SYNCHRONIZE, FALSE, Instances::mark(home).c_str());
    return h && CloseHandle(h);
}

std::shared_ptr<void> Instances::hold(const fs::path& home) {  // 마지막으로 든 창이 꺼지면 사라진다. 프로그램이 죽어도 윈도우가 놓아 준다
    return {CreateEventW(nullptr, TRUE, FALSE, mark(home).c_str()), [](void* p) { if (p) CloseHandle(p); }};
}

Instances::Instances(fs::path at, std::string v) : folder(std::move(at)), version(std::move(v)) {
    load();
}

void Instances::load() {
    list.clear();
    std::error_code none;
    for (const auto& e : fs::directory_iterator(folder, none))
        if (const fs::path home = e.path() / ".minecraft"; fs::is_directory(home, none)) list.push_back(read(home, e.path().filename().u8string()));
    if (list.empty()) return void(add(version, version));
    std::stable_sort(list.begin(), list.end(), [](const Instance& a, const Instance& b) { return lower(a.name) < lower(b.name); });
}

const Instance& Instances::latest() {
    const Instance* best = nullptr;
    for (const Instance& i : list) if (i.version == version && (!best || i.played > best->played)) best = &i;
    return best ? *best : list[create({}, version)];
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

std::size_t Instances::add(const std::string& name, const std::string& of) {
    const std::wstring base = folderName(name);
    fs::path at = folder / base;
    for (int n = 2; fs::exists(at); n++) at = folder / (base + L" (" + std::to_wstring(n) + L")");
    fs::create_directories(at / ".minecraft");
    write({at / ".minecraft", name, 0, addons::usual(at / ".minecraft"), {}, of, {}});
    load();
    return indexOf(at / ".minecraft");
}

std::size_t Instances::create(const std::string& name, const std::string& of) { return add(fresh(trimmed(name).empty() ? of : name), of); }

std::size_t Instances::copy(std::size_t from, const std::string& name) {
    const Instance source = list.at(from);
    const std::size_t made = add(fresh(name), source.version);
    const fs::path to = list[made].home;
    try {
        list[made].addons = source.addons, list[made].off = source.off, list[made].size = source.size, write(list[made]);
        if (source.icon == "file") fs::copy_file(source.home.parent_path() / "icon.png", to.parent_path() / "icon.png");
        for (const auto& e : fs::directory_iterator(source.home))
            if (const fs::path file = e.path().filename(); file != "logs" && file != "crash-reports") fs::copy(e.path(), to / file, fs::copy_options::recursive);
    } catch (...) {  // 반만 베낀 것을 남기지 않는다. 방금 만든 폴더다
        std::error_code none;
        fs::remove_all(to.parent_path(), none);
        load();
        throw;
    }
    return made;
}

void Instances::rename(std::size_t index, const std::string& name) {
    Instance old = list.at(index);
    list.erase(list.begin() + std::ptrdiff_t(index));  // 자기 이름은 이미 있는 것으로 치지 않는다
    old.name = fresh(name);
    write(old);
    load();
}

void Instances::dress(std::size_t index, const std::string& icon, const Image* picture) {
    Instance& i = list.at(index);
    if (picture) picture->save(i.home.parent_path() / "icon.png");
    i.icon = icon;
    write(i);
}

void Instances::equip(std::size_t index, std::set<std::string> on, const std::string& of, std::set<std::string> off, std::pair<int, int> size) {
    Instance& i = list.at(index);
    i.addons = std::move(on), i.version = of, i.off = std::move(off), i.size = size;
    write(i);
}

Instance Instances::at(const fs::path& home) { return read(home, {}); }

bool Instances::recycle(const fs::path& what) {
    std::wstring path = what.wstring();
    path.push_back(L'\0');  // 목록은 빈 글로 끝난다
    SHFILEOPSTRUCTW job{};
    job.wFunc = FO_DELETE, job.pFrom = path.c_str(), job.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT | FOF_WANTNUKEWARNING;
    return !SHFileOperationW(&job) && !job.fAnyOperationsAborted;
}

void Instances::remove(std::size_t index) {
    const Instance gone = list.at(index);
    if (list.size() < 2 || gone.running()) throw std::runtime_error(phrase("This instance cannot be deleted now.", "지금은 이 인스턴스를 삭제할 수 없습니다."));
    const bool done = recycle(gone.home.parent_path());
    load();
    if (!done) throw std::runtime_error(phrase("Could not move the instance to the Recycle Bin.", "인스턴스를 휴지통으로 옮기지 못했습니다."));
}

void Instances::touch(const fs::path& home) {
    const std::size_t i = indexOf(home);
    if (i == list.size()) return;
    list[i].played = std::int64_t(std::time(nullptr));
    write(list[i]);
}

}  // namespace mc
