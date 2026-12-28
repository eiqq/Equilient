#include "skins.h"

#include "connection.h"
#include "http.h"
#include "json.h"

#include <algorithm>
#include <fstream>
#include <iterator>

namespace mc {
namespace {

std::string base64(std::string_view in) {
    std::string out;
    unsigned bits = 0;
    int have = 0;
    for (const char c : in) {
        const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1;
        if (v < 0) continue;
        bits = bits << 6 | unsigned(v);
        if ((have += 6) >= 8) out += char(bits >> (have -= 8) & 255);
    }
    return out;
}

bool allowed(const std::string& url) {  // authlib TextureUrlChecker
    const std::size_t scheme = url.find("://");
    if (scheme == std::string::npos || (url.compare(0, scheme, "http") != 0 && url.compare(0, scheme, "https") != 0)) return false;
    const std::string host = url.substr(scheme + 3, url.find_first_of(":/?", scheme + 3) - scheme - 3);
    for (const std::string_view tail : {".minecraft.net", ".mojang.com"})
        if (host.size() > tail.size() && host.compare(host.size() - tail.size(), tail.size(), tail) == 0) return true;
    return false;
}

// 이름이나 번호만 아는 사람의 textures 속성 (ProfileResolver). 뒤에서 부른다
std::string askMojang(std::string who, bool byName) {
    if (byName) {
        const HttpReply r = httpAsk("GET", "https://api.minecraftservices.com/minecraft/profile/lookup/name/" + who, {});
        if (r.status != 200) return {};
        who = Json::parse(r.body).at("id").string();
    }
    if (who.size() != 32 || who.find_first_not_of("0123456789abcdef") != who.npos) return {};
    const HttpReply r = httpAsk("GET", "https://sessionserver.mojang.com/session/minecraft/profile/" + who + "?unsigned=false", {});
    if (r.status != 200) return {};
    const Json root = Json::parse(r.body);
    if (const Json* properties = root.find("properties"))
        for (const Json& p : properties->items())
            if (p.string("name", {}) == "textures") return p.at("value").string();
    return {};
}

Image modernize(Image in) {  // SkinTextureDownloader.processLegacySkin
    if (in.width != 64 || (in.height != 32 && in.height != 64)) throw std::runtime_error("스킨의 크기가 이상함");
    const bool legacy = in.height == 32;
    in.rgba.resize(64 * 64 * 4);
    in.height = 64;
    auto pixel = [&](int x, int y) { return &in.rgba[std::size_t(y * 64 + x) * 4]; };
    if (legacy) {  // 왼팔과 왼다리를 오른쪽을 뒤집어 만든다
        const int parts[][6] = {{4, 16, 16, 32, 4, 4}, {8, 16, 16, 32, 4, 4}, {0, 20, 24, 32, 4, 12}, {4, 20, 16, 32, 4, 12}, {8, 20, 8, 32, 4, 12}, {12, 20, 16, 32, 4, 12},
                                {44, 16, -8, 32, 4, 4}, {48, 16, -8, 32, 4, 4}, {40, 20, 0, 32, 4, 12}, {44, 20, -8, 32, 4, 12}, {48, 20, -16, 32, 4, 12}, {52, 20, -8, 32, 4, 12}};
        for (const auto& [x, y, dx, dy, w, h] : parts)
            for (int j = 0; j < h; j++)
                for (int i = 0; i < w; i++) std::copy_n(pixel(x + i, y + j), 4, pixel(x + dx + w - 1 - i, y + dy + j));
    }
    auto opaque = [&](int x0, int y0, int x1, int y1) {
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) pixel(x, y)[3] = 255;
    };
    opaque(0, 0, 32, 16);
    if (legacy) {  // 모자 자리가 통째로 불투명하면 안 쓴 것으로 본다
        bool solid = true;
        for (int y = 0; y < 32; y++)
            for (int x = 32; x < 64; x++) solid = solid && pixel(x, y)[3] >= 128;
        for (int y = 0; solid && y < 32; y++)
            for (int x = 32; x < 64; x++) pixel(x, y)[3] = 0;
    }
    opaque(0, 16, 64, 32);
    opaque(16, 48, 48, 64);
    return in;
}

}  // namespace

Uuid uuidOf(const Nbt& profile, const Uuid& otherwise) {
    const Nbt* id = profile.find("id");
    if (!id || id->numbers.size() != 4) {  // createPartialProfile
        const std::string name = profile.string("name");
        return name.empty() ? otherwise : offlineUuid(name);
    }
    Uuid out;
    for (std::size_t i = 0; i < 16; i++) out[i] = std::uint8_t(std::uint32_t(id->numbers[i / 4]) >> (24 - i % 4 * 8));
    return out;
}

const Skins::Parsed& Skins::parse(const std::string& value) {
    const auto [it, fresh] = parsed.try_emplace(value);
    Parsed& p = it->second;
    if (!fresh) return p;
    try {
        const Json json = Json::parse(base64(value));
        const Json* all = json.find("textures");
        auto url = [&](const char* kind) {
            const Json* t = all ? all->find(kind) : nullptr;
            std::string s = t ? t->string("url", "") : "";
            if (!s.empty() && !allowed(s)) throw JsonError("허락되지 않은 주소");
            return s;
        };
        p.body = url("SKIN"), p.cape = url("CAPE"), p.elytra = url("ELYTRA");
        const Json* skin = all ? all->find("SKIN") : nullptr;
        const Json* meta = skin ? skin->find("metadata") : nullptr;
        p.slim = meta && meta->string("model", "") == "slim";
        p.any = true;
    } catch (const JsonError&) {
        p = {};
    }
    return p;
}

const gpu::Texture* Skins::image(const std::string& url, bool body) {
    if (url.empty()) return nullptr;
    const auto [it, fresh] = images.try_emplace(url);
    if (fresh) it->second.image = std::async(std::launch::async, [url, body] {
        const std::string hash = url.substr(url.rfind('/') + 1);
        const bool plain = !hash.empty() && hash.size() <= 128 && hash.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
        const std::filesystem::path cached = folder / (hash.size() > 2 ? hash.substr(0, 2) : "xx") / hash;  // SkinTextureDownloader 의 자리
        Bytes png;
        if (plain && std::filesystem::exists(cached)) {
            std::ifstream in(cached, std::ios::binary);
            png.assign(std::istreambuf_iterator<char>(in), {});
        } else {
            png = httpGet(url, {}, 1 << 20);
            if (plain) {
                std::filesystem::create_directories(cached.parent_path());
                std::ofstream(cached, std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
            }
        }
        auto decoded = Image::decode(png.data(), png.size());
        if (!decoded) throw std::runtime_error("스킨이 PNG 가 아님");
        return body ? modernize(std::move(*decoded)) : std::move(*decoded);
    });
    return it->second.texture;
}

void Skins::poll() {
    int asking = 0;
    for (auto& [who, l] : lookups) {
        if (l.answer.valid() && l.answer.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                l.value = l.answer.get(), revision++;
            } catch (const std::exception&) {}
        }
        asking += l.answer.valid();
    }
    for (auto& [who, l] : lookups)  // 서버가 수천 개를 보내도 한 번에 넷만 묻는다
        if (!l.started && asking < 4) l.started = true, asking++, l.answer = std::async(std::launch::async, askMojang, who.substr(1), who[0] == 'n');
    for (auto& [url, d] : images) {
        if (!d.image.valid() || d.image.wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue;
        try {
            revision++;
            d.texture = textures.add("skin:" + url, d.image.get(), {false, false, true, true, 1, 0}).texture.get();
        } catch (const std::exception&) {  // 못 받으면 기본 스킨으로 남는다 (바닐라도 경고만 남긴다)
        }
    }
}

PlayerSkin Skins::get(const Nbt& profile, const Uuid& fallbackId, bool signedOnly) {
    static const char* const kNames[] = {"alex", "ari", "efe", "kai", "makena", "noor", "steve", "sunny", "zuri"};
    const Uuid id = uuidOf(profile, fallbackId);
    std::uint32_t hash = 0;  // UUID.hashCode
    for (std::size_t i = 0; i < 16; i++) hash ^= std::uint32_t(id[i]) << (24 - i % 4 * 8);
    const int pick = ((std::int32_t(hash) % 18) + 18) % 18;
    PlayerSkin out;
    out.slim = pick < 9;
    out.bodyId = std::string("minecraft:textures/entity/player/") + (out.slim ? "slim/" : "wide/") + kNames[pick % 9] + ".png";
    out.body = textures.get(out.bodyId).texture.get();
    const PlayerSkin standard = out;

    std::string value;
    const Nbt* properties = profile.find("properties");
    if (properties && !properties->list.empty()) {
        for (const Nbt& p : properties->list) {
            if (p.string("name") != "textures") continue;
            // ponytail: 서명이 붙어 있기만 하면 믿는다. 바닐라는 모장의 공개 키로 확인한다
            if (!signedOnly || !p.string("signature").empty()) value = p.string("value");
            break;
        }
    } else if (const std::string name = profile.string("name"); !signedOnly && name.empty() == (profile.find("id") != nullptr)) {  // 둘 중 하나만 있다
        const bool sane = name.size() <= 16 && std::all_of(name.begin(), name.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; });
        std::string who = name.empty() ? "i" : "n" + name;
        if (name.empty()) for (const std::uint8_t b : id) who += "0123456789abcdef"[b >> 4], who += "0123456789abcdef"[b & 15];
        if (sane) value = lookups[who].value;
    }
    if (!value.empty())
        if (const Parsed& t = parse(value); t.any) {
            const gpu::Texture *body = image(t.body, true), *cape = image(t.cape, false), *elytra = image(t.elytra, false);
            if ((!t.body.empty() && !body) || (!t.cape.empty() && !cape) || (!t.elytra.empty() && !elytra)) return standard;  // 셋 다 받은 다음에 한꺼번에 바뀐다
            if (body) out.body = body, out.bodyId = "skin:" + t.body, out.slim = t.slim;
            out.cape = cape, out.elytra = elytra;
        }
    // 구성요소가 직접 고른 그림 (PlayerSkin.Patch)
    auto asset = [&](const char* key) -> const gpu::Texture* {
        const std::string name = profile.string(key);
        if (name.empty()) return nullptr;
        const auto [ns, path] = splitId(name);
        const std::string id = ns + ":textures/" + path + ".png";
        if (key == std::string_view("texture")) out.bodyId = id;
        return textures.get(id).texture.get();
    };
    if (const auto* t = asset("texture")) out.body = t;
    if (const auto* t = asset("cape")) out.cape = t;
    if (const auto* t = asset("elytra")) out.elytra = t;
    if (const std::string model = profile.string("model"); !model.empty()) out.slim = model == "slim";
    return out;
}

}  // namespace mc
