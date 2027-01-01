#include "server_list.h"

#include "encode.h"
#include "gen/packet_ids.h"
#include "http.h"

#include <algorithm>
#include <fstream>
#include <iterator>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace mc {
namespace {

int stringHash(std::string_view s) {
    std::uint32_t h = 0;
    for (char16_t c : utf16(s)) h = h * 31 + c;
    return int(h);
}

void writeString(Writer& out, std::string_view s) {
    const std::size_t start = out.data.size();
    out.u16(0);
    // DataOutput.writeUTF는 널과 보조 문자를 표준 UTF-8과 다르게 적는다.
    for (char16_t c : utf16(s)) {
        if (c && c < 128) out.u8(c);
        else {
            if (c >= 2048) out.u8(224 | c >> 12).u8(128 | (c >> 6 & 63));
            else out.u8(192 | c >> 6);
            out.u8(128 | (c & 63));
        }
    }
    std::size_t n = out.data.size() - start - 2;
    if (n > 65535) out.data.resize(start + 2), n = 0;  // 큰 아이콘. 바닐라도 그 글만 비우고 나머지는 저장한다 (NbtIo.StringFallbackDataOutput)
    out.data[start] = std::uint8_t(n >> 8);
    out.data[start + 1] = std::uint8_t(n);
}

void writeServer(Writer& out, const ServerData& data, bool hidden) {
    auto key = [&](Nbt::Type t, std::string_view name) { writeString(out.u8(t), name); };
    // CompoundTag의 HashMap 버킷 순서. name과 icon은 같은 버킷이다.
    if (data.acceptedCodeOfConduct) {
        key(Nbt::Int, "acceptedCodeOfConduct");
        out.i32(data.acceptedCodeOfConduct);
    }
    key(Nbt::Byte, "hidden");
    out.boolean(hidden);
    key(Nbt::String, "ip");
    writeString(out, data.ip);
    key(Nbt::String, "name");
    writeString(out, data.name);
    if (!data.icon.empty()) {
        key(Nbt::String, "icon");
        writeString(out, base64(data.icon.data(), data.icon.size()));
    }
    if (data.pack != ServerData::Pack::Prompt) {
        key(Nbt::Byte, "acceptTextures");
        out.boolean(data.pack == ServerData::Pack::Enabled);
    }
    out.u8(Nbt::End);
}

bool replaceFile(const std::filesystem::path& file, const Bytes& data, bool keep = true) {  // keep: 앞의 것을 _old 로 남긴다
    const auto dir = file.has_parent_path() ? file.parent_path() : std::filesystem::path(L".");
    const auto backup = file.wstring() + L"_old";
    wchar_t temp[MAX_PATH]{};
    if (!GetTempFileNameW(dir.c_str(), L"srv", 0, temp)) return false;
    std::ofstream f(temp, std::ios::binary);
    f.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
    f.close();
    if (f && !keep && MoveFileExW(temp, file.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    if (f && keep) {
        // ReplaceFileW는 ACL 복사 권한까지 요구한다. 같은 폴더에서 이름만 바꾼다.
        const bool original = MoveFileExW(file.c_str(), backup.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
        if (original || GetLastError() == ERROR_FILE_NOT_FOUND) {
            if (MoveFileW(temp, file.c_str())) return true;
            if (original) MoveFileW(backup.c_str(), file.c_str());
        }
    }
    DeleteFileW(temp);
    return false;
}

}  // namespace

ServerData::ServerData(std::string name, std::string ip, bool lan)
    : name(std::move(name)), ip(std::move(ip)), lan(lan), version(Component::literal(std::string(packets::kVersionName))), protocol(packets::kProtocolVersion) {}

void ServerData::acceptCodeOfConduct(std::string_view text) { acceptedCodeOfConduct = stringHash(text); }
bool ServerData::hasAcceptedCodeOfConduct(std::string_view text) const { return acceptedCodeOfConduct == stringHash(text); }

void ServerData::update(Reader r) {
    motd = Component::fromNbt(Nbt::read(r));
    if (!r.boolean()) return;
    const auto n = std::size_t(r.varint());
    const auto* bytes = r.take(n);
    // ServerData.validateIcon은 PNG 헤더만 검사한다. 없는 아이콘과 잘못된 아이콘은 이전 것을 유지한다.
    if (n < 24 || std::memcmp(bytes, "\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16)) return;
    Reader header(bytes + 16, 8);
    const int w = header.i32(), h = header.i32();
    if (w > 0 && w <= 1024 && h > 0 && h <= 1024) icon.assign(bytes, bytes + n);
}

bool ServerData::saveSingle(const std::filesystem::path& file) const {
    if (lan) return false;
    auto list = source.lock();
    if (!list) {
        list = std::make_shared<ServerList>();
        if (!list->load(file)) return false;
    }
    for (auto* rows : {&list->visible, &list->hidden}) {
        for (auto& row : *rows) if (row.name == name && row.ip == ip) {
            row.motd = motd, row.icon = icon, row.pack = pack, row.acceptedCodeOfConduct = acceptedCodeOfConduct;
            return list->save();
        }
    }
    return false;
}

std::optional<Image> ServerData::decodeIcon() const {
    // 서버가 선언한 큰 크기 그대로 메모리를 잡지 않도록 먼저 IHDR을 본다.
    if (icon.size() < 24 || std::memcmp(icon.data(), "\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16)) return {};
    Reader header(icon.data() + 16, 8);
    if (header.i32() != 64 || header.i32() != 64) return {};
    auto image = Image::decode(icon.data(), icon.size());
    if (image && image->width == 64 && image->height == 64) return image;
    return {};
}

std::string ServerData::iconTexture() const {
    if (icon.empty()) return "minecraft:textures/misc/unknown_server.png";
    const auto s = utf16(ip);
    const auto p = reinterpret_cast<const std::uint8_t*>(s.data());
    return "minecraft:servers/" + sha1Hex(Bytes(p, p + s.size() * 2)) + "/icon";
}

bool ServerList::load(const std::filesystem::path& file) {
    path = file;
    visible.clear();
    hidden.clear();
    try {
        std::ifstream in(path, std::ios::binary);
        if (!in) return !std::filesystem::exists(path);
        Bytes bytes{std::istreambuf_iterator<char>(in), {}};
        Reader r(bytes);
        if (r.u8() != Nbt::Compound) return false;
        r.take(r.u16());
        const auto root = Nbt::read(r, Nbt::Compound);
        if (const auto* list = root.find("servers")) {
            for (const Nbt& tag : list->list) {
                if (tag.type != Nbt::Compound) continue;
                ServerData data(tag.string("name"), tag.string("ip"));
                data.source = weak_from_this();
                data.acceptedCodeOfConduct = tag.i32("acceptedCodeOfConduct");
                if (auto icon = unbase64(tag.string("icon"))) data.icon = std::move(*icon);
                if (const auto* value = tag.find("acceptTextures"); value && value->isNumber())
                    data.pack = value->i32() ? ServerData::Pack::Enabled : ServerData::Pack::Disabled;
                (tag.i32("hidden") ? hidden : visible).push_back(std::move(data));
            }
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool ServerList::save() const {
    try {
        Writer out;
        writeString(out.u8(Nbt::Compound).u16(0).u8(Nbt::List), "servers");
        const auto count = visible.size() + hidden.size();
        out.u8(count ? Nbt::Compound : Nbt::End).i32(int(count));
        for (const auto& data : visible) writeServer(out, data, false);
        for (const auto& data : hidden) writeServer(out, data, true);
        out.u8(Nbt::End);
        return replaceFile(path, out.data);
    } catch (const std::exception&) {
        return false;
    }
}

void RecentServers::load() {
    ips.clear();
    std::ifstream in(file, std::ios::binary);
    for (std::string line; ips.size() < kMost && std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line.size() <= 1024 && std::find(ips.begin(), ips.end(), line) == ips.end()) ips.push_back(std::move(line));
    }
}
void RecentServers::joined(const std::string& ip) {
    if (ip.empty() || ip.size() > 1024 || ip.find_first_of("\r\n") != ip.npos) return;
    load();  // 이 인스턴스를 둘 켜 두었으면 다른 쪽이 적은 것도 남긴다
    if (!ips.empty() && ips.front() == ip) return;
    ips.erase(std::remove(ips.begin(), ips.end(), ip), ips.end());
    ips.insert(ips.begin(), ip);
    if (ips.size() > kMost) ips.resize(kMost);
    save();
}
void RecentServers::forget(const std::string& ip) {
    load();
    const auto at = std::find(ips.begin(), ips.end(), ip);
    if (at != ips.end()) ips.erase(at), save();
}
void RecentServers::save() {
    Bytes out;
    for (const auto& one : ips) out.insert(out.end(), one.begin(), one.end()), out.push_back('\n');
    replaceFile(file, out, false);
}
int RecentServers::place(std::string_view ip) const {
    const auto at = std::find(ips.begin(), ips.end(), ip);
    return at == ips.end() ? int(kMost) : int(at - ips.begin());
}

ServerData* ServerList::find(std::string_view ip) {
    for (auto* list : {&visible, &hidden})
        for (auto& data : *list) if (data.ip == ip) return &data;
    return nullptr;
}

ServerData* ServerList::unhide(std::string_view ip) {
    const auto it = std::find_if(hidden.begin(), hidden.end(), [ip](const ServerData& data) { return data.ip == ip; });
    if (it == hidden.end()) return nullptr;
    visible.push_back(std::move(*it));
    hidden.erase(it);
    return &visible.back();
}

ServerData& ServerList::add(ServerData data, bool hiddenServer) {
    data.source = weak_from_this();
    if (!hiddenServer) return visible.emplace_back(std::move(data));
    hidden.insert(hidden.begin(), std::move(data));
    if (hidden.size() > 16) hidden.resize(16);
    return hidden.front();
}

bool ServerList::swap(int a, int b) {
    if (std::size_t(a) >= visible.size() || std::size_t(b) >= visible.size()) return false;
    std::swap(visible[a], visible[b]);
    return save();
}

}  // namespace mc
