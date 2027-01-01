#include "registries.h"

#include "json.h"
#include "gen/packet_ids.h"
#include "rows.h"


namespace mc {
namespace {

Nbt fromJson(const Json& j) {
    Nbt n;
    switch (j.type) {
        case Json::Type::Null: break;
        case Json::Type::Bool: n.type = Nbt::Byte, n.integer = j.boolean(); break;
        case Json::Type::String: n.type = Nbt::String, n.text = j.string(); break;
        case Json::Type::Number:
            if (const double v = j.number(); v == double(std::int64_t(v))) n.type = Nbt::Long, n.integer = std::int64_t(v);
            else n.type = Nbt::Double, n.real = v;
            break;
        case Json::Type::Array:
            n.type = Nbt::List;
            for (const Json& e : j.items()) n.list.push_back(fromJson(e));
            break;
        case Json::Type::Object:
            n.type = Nbt::Compound;
            for (const auto& [k, v] : j.fields()) n.fields.emplace_back(k, fromJson(v));
            break;
    }
    return n;
}

const std::string kNone;
const std::string kDatapacks = "data/minecraft/datapacks/";

}  // namespace

Registries::Registries(const std::filesystem::path& builtinTsv, std::shared_ptr<Pack> vanillaData) : vanilla(std::move(vanillaData)) {
    Rows in(builtinTsv);
    if (!in) throw std::runtime_error("번호표를 열 수 없음: " + builtinTsv.u8string());
    for (std::string line; getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        const auto a = line.find('\t'), b = line.find('\t', a + 1);
        Registry& r = all[line.substr(0, a)];
        const int id = std::stoi(line.substr(a + 1, b - a - 1));
        if (int(r.names.size()) <= id) r.names.resize(std::size_t(id) + 1);
        r.names[std::size_t(id)] = line.substr(b + 1);
        r.ids[line.substr(b + 1)] = id;
    }
}

void Registries::readRegistryData(Reader r) {
    const std::string key = fullId(r.utf());
    append(r, key, all[key] = {});
}

void Registries::collectRegistry(Reader r) {
    const std::string key = fullId(r.utf());
    replacing.insert(key);
    append(r, key, pending[key]);
}

void Registries::collectTags(Reader r) { readTagsInto(r, pending); }

void Registries::selectKnownPacks(Reader r, bool any) {
    selected.clear();
    negotiated = true;
    for (int n = r.varint(); n > 0; --n) {
        const auto ns = r.utf(), id = r.utf(), version = r.utf();
        if (!vanilla || ns != "minecraft" || (version != packets::kVersionName && !any)) continue;
        if (id == "core" || (validNamespace(id) && vanilla->has(kDatapacks + id + "/pack.mcmeta"))) selected.push_back(id);
    }
}

Writer Registries::knownPacks() const {
    Writer w;
    w.varint(int(selected.size()));
    for (const auto& id : selected) w.utf("minecraft").utf(id).utf(packets::kVersionName);
    return w;
}

void Registries::finishConfiguration() {
    // 항목이 오면 원격 레지스트리 전체가 새 세대다. 태그만 온 경우에는 번호를 유지한다.
    if (!replacing.empty()) {
        for (const auto& key : remote) all.erase(key);
        remote.swap(replacing);
        replacing.clear();
        for (const auto& key : remote) all[key] = std::move(pending.extract(key).mapped());
    }
    for (auto& [key, reg] : pending) all[key].tags = std::move(reg.tags);
    pending.clear();
    selected.clear();
    negotiated = false;
    tagRevision++;
}

void Registries::append(Reader r, const std::string& key, Registry& reg) {
    const auto [ns, path] = splitId(key);
    for (int n = r.varint(); n-- > 0;) {
        std::string name = fullId(r.utf());
        Nbt value;
        if (r.boolean()) {
            value = Nbt::read(r);
        } else {
            const auto [entryNs, entryPath] = splitId(name);
            const auto file = "data/" + entryNs + "/" + (ns == "minecraft" ? "" : ns + "/") + path + "/" + entryPath + ".json";
            std::optional<std::string> json;
            if (!negotiated && vanilla) json = vanilla->read(file);
            for (auto it = selected.rbegin(); !json && it != selected.rend(); ++it)
                json = vanilla->read(*it == "core" ? file : kDatapacks + *it + "/" + file);
            if (!json) throw ProtocolError("서버가 생략한 항목이 바닐라 데이터에 없음: " + key + " " + name);
            value = fromJson(Json::parse(*json));
        }
        reg.ids[name] = int(reg.names.size());
        reg.names.push_back(std::move(name));
        reg.values.push_back(std::move(value));
    }
}

void Registries::readTags(Reader r) {
    tagRevision++;
    readTagsInto(r, all);
}

void Registries::readTagsInto(Reader r, Table& table) {
    for (int registries = r.varint(); registries-- > 0;) {
        Registry& reg = table[fullId(r.utf())];
        reg.tags.clear();
        for (int tags = r.varint(); tags-- > 0;) {
            std::set<int>& ids = reg.tags[fullId(r.utf())];
            for (int n = r.varint(); n-- > 0;) ids.insert(r.varint());
        }
    }
}

int Registries::size(const std::string& registry) const {
    const auto r = all.find(registry);
    return r == all.end() ? 0 : int(r->second.names.size());
}

int Registries::id(const std::string& registry, std::string_view name) const {
    const auto r = all.find(registry);
    if (r == all.end()) return -1;
    const auto i = r->second.ids.find(name.find(':') == std::string_view::npos ? fullId(name) : std::string(name));
    return i == r->second.ids.end() ? -1 : i->second;
}

const std::string& Registries::name(const std::string& registry, int id) const {
    const auto r = all.find(registry);
    return r == all.end() || id < 0 || id >= int(r->second.names.size()) ? kNone : r->second.names[std::size_t(id)];
}

const Nbt* Registries::value(const std::string& registry, int id) const {
    const auto r = all.find(registry);
    return r == all.end() || id < 0 || id >= int(r->second.values.size()) ? nullptr : &r->second.values[std::size_t(id)];
}

const std::set<int>* Registries::tag(const std::string& registry, std::string_view tag) const {
    const auto r = all.find(registry);
    if (r == all.end()) return nullptr;
    const auto t = r->second.tags.find(fullId(tag));
    return t == r->second.tags.end() ? nullptr : &t->second;
}

std::vector<std::string> Registries::tagsOf(const std::string& registry, int id) const {
    std::vector<std::string> out;
    if (const auto it = all.find(registry); it != all.end())
        for (const auto& [name, members] : it->second.tags) if (members.count(id)) out.push_back(name);
    return out;
}

bool Registries::tagged(const std::string& registry, std::string_view name, int id) const {
    const std::set<int>* ids = tag(registry, name);
    return ids && ids->count(id);
}

}  // namespace mc
