#include "entity_data.h"
#include "rows.h"

#include <algorithm>
#include <charconv>

namespace mc {
namespace {

using Read = EntityValue (*)(Reader&, const Registries&);

template <const char* Registry> EntityValue ref(Reader& r, const Registries& reg) { return wire::name(r, reg, Registry); }
template <const char* Table> EntityValue named(Reader& r, const Registries&) { return wire::enumName(Table, r.varint()); }
template <Read Value> EntityValue optional(Reader& r, const Registries& reg) { return r.boolean() ? Value(r, reg) : EntityValue(); }

EntityValue byte(Reader& r, const Registries&) { return wire::i8(r); }
EntityValue integer(Reader& r, const Registries&) { return r.varint(); }
EntityValue text(Reader& r, const Registries&) { return readTag(r); }
EntityValue float3(Reader& r, const Registries&) { return Float3{r.f32(), r.f32(), r.f32()}; }
EntityValue rotations(Reader& r, const Registries&) {  // Rotations 의 생성자가 360 으로 나눈 나머지로 바꾼다
    auto axis = [&] { const float v = r.f32(); return std::isfinite(v) ? std::fmod(v, 360.0f) : 0.0f; };
    return Float3{axis(), axis(), axis()};
}
EntityValue blockPos(Reader& r, const Registries&) { return wire::blockPos(r); }
EntityValue globalPos(Reader& r, const Registries&) { return wire::globalPos(r); }
EntityValue uuid(Reader& r, const Registries&) { return r.uuid(); }
EntityValue villager(Reader& r, const Registries& reg) {
    VillagerData v;
    v.type = wire::name(r, reg, "minecraft:villager_type");
    v.profession = wire::name(r, reg, "minecraft:villager_profession");
    v.level = std::max(1, r.varint());
    return v;
}
EntityValue painting(Reader& r, const Registries& reg) {
    Nbt n = readComponentValue(r, reg, "minecraft:painting/variant");
    if (n.type == Nbt::String) return std::move(n.text);
    return n;
}

constexpr char kCat[] = "minecraft:cat_variant", kCatSound[] = "minecraft:cat_sound_variant", kCow[] = "minecraft:cow_variant", kCowSound[] = "minecraft:cow_sound_variant",
               kWolf[] = "minecraft:wolf_variant", kWolfSound[] = "minecraft:wolf_sound_variant", kFrog[] = "minecraft:frog_variant", kPig[] = "minecraft:pig_variant",
               kPigSound[] = "minecraft:pig_sound_variant", kChicken[] = "minecraft:chicken_variant", kChickenSound[] = "minecraft:chicken_sound_variant",
               kNautilus[] = "minecraft:zombie_nautilus_variant";
constexpr char kPose[] = "Pose", kArm[] = "HumanoidArm", kDye[] = "DyeColor", kSniffer[] = "Sniffer.State", kArmadillo[] = "Armadillo.ArmadilloState", kGolem[] = "CopperGolemState",
               kWeather[] = "WeatheringCopper.WeatherState";

// EntityDataSerializers 의 이름 -> 코덱. 번호는 표에서 온다
const std::map<std::string_view, Read> kReaders = {
    {"BYTE", byte}, {"INT", integer}, {"BLOCK_STATE", [](Reader& r, const Registries&) -> EntityValue { return wire::blockState(r); }},
    {"LONG", [](Reader& r, const Registries&) -> EntityValue { return wire::varlong(r); }},
    {"FLOAT", [](Reader& r, const Registries&) -> EntityValue { return r.f32(); }}, {"STRING", [](Reader& r, const Registries&) -> EntityValue { return r.utf(); }},
    {"BOOLEAN", [](Reader& r, const Registries&) -> EntityValue { return r.boolean(); }}, {"COMPONENT", text}, {"OPTIONAL_COMPONENT", optional<text>},
    {"ITEM_STACK", [](Reader& r, const Registries& reg) -> EntityValue { return readItemStack(r, reg); }},
    {"OPTIONAL_BLOCK_STATE", [](Reader& r, const Registries&) -> EntityValue { Reader ahead = r; return ahead.varint() ? EntityValue(wire::blockState(r, 0)) : (r = ahead, EntityValue()); }},
    {"OPTIONAL_UNSIGNED_INT", [](Reader& r, const Registries&) -> EntityValue { const int n = r.varint(); return n ? EntityValue(int(std::uint32_t(n) - 1)) : EntityValue(); }},
    {"PARTICLE", [](Reader& r, const Registries& reg) -> EntityValue { return readParticle(r, reg); }},
    {"PARTICLES", [](Reader& r, const Registries& reg) -> EntityValue { return wire::list(r, [&] { return readParticle(r, reg); }); }},
    {"ROTATIONS", rotations}, {"VECTOR3", float3}, {"QUATERNION", [](Reader& r, const Registries&) -> EntityValue { return Quat{r.f32(), r.f32(), r.f32(), r.f32()}; }},
    {"BLOCK_POS", blockPos}, {"OPTIONAL_BLOCK_POS", optional<blockPos>}, {"OPTIONAL_GLOBAL_POS", optional<globalPos>}, {"OPTIONAL_LIVING_ENTITY_REFERENCE", optional<uuid>},
    {"DIRECTION", [](Reader& r, const Registries&) -> EntityValue { return wire::enumId("Direction", r.varint()); }}, {"VILLAGER_DATA", villager},
    {"RESOLVABLE_PROFILE", [](Reader& r, const Registries& reg) -> EntityValue { return readComponentValue(r, reg, "minecraft:profile"); }}, {"PAINTING_VARIANT", painting},
    {"POSE", named<kPose>}, {"HUMANOID_ARM", named<kArm>}, {"DYE_COLOR", named<kDye>}, {"SNIFFER_STATE", named<kSniffer>}, {"ARMADILLO_STATE", named<kArmadillo>},
    {"COPPER_GOLEM_STATE", named<kGolem>}, {"WEATHERING_COPPER_STATE", named<kWeather>}, {"CAT_VARIANT", ref<kCat>}, {"CAT_SOUND_VARIANT", ref<kCatSound>}, {"COW_VARIANT", ref<kCow>},
    {"COW_SOUND_VARIANT", ref<kCowSound>}, {"WOLF_VARIANT", ref<kWolf>}, {"WOLF_SOUND_VARIANT", ref<kWolfSound>}, {"FROG_VARIANT", ref<kFrog>}, {"PIG_VARIANT", ref<kPig>},
    {"PIG_SOUND_VARIANT", ref<kPigSound>}, {"CHICKEN_VARIANT", ref<kChicken>}, {"CHICKEN_SOUND_VARIANT", ref<kChickenSound>}, {"ZOMBIE_NAUTILUS_VARIANT", ref<kNautilus>},
};

std::vector<std::string> serializers;
std::vector<Read> serializerReaders;
std::vector<EntityType> types;
std::map<std::string, int> fieldIndex;

std::vector<std::string> split(const std::string& line, char by) {
    std::vector<std::string> out;
    for (std::size_t at = 0; at <= line.size();) {
        const auto end = std::min(line.find(by, at), line.size());
        out.push_back(line.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

Double3 point(const std::string& s) {
    const auto v = split(s, ',');
    return {std::stod(v.at(0)), std::stod(v.at(1)), std::stod(v.at(2))};
}

}  // namespace

GlobalPos wire::globalPos(Reader& r) { return {wire::id(r), wire::blockPos(r)}; }

EntityValue readEntityValue(Reader& r, const Registries& reg, int serializer) {
    if (serializer < 0 || serializer >= int(serializerReaders.size())) throw ProtocolError("모르는 메타데이터 코덱 " + std::to_string(serializer));
    return serializerReaders[std::size_t(serializer)](r, reg);
}

std::vector<EntityDatum> readEntityData(Reader& r, const Registries& reg) {
    std::vector<EntityDatum> out;
    out.reserve(8);
    for (int index; (index = r.u8()) != 255;) {
        const int serializer = r.varint();
        out.push_back({index, serializer, readEntityValue(r, reg, serializer)});
    }
    return out;
}

const std::vector<std::string>& entitySerializers() { return serializers; }

void loadEntityTypes(const std::filesystem::path& tsv, const Registries& builtin) {
    Rows in(tsv);
    if (!in) throw std::runtime_error("엔티티 표를 열 수 없음: " + tsv.u8string());
    serializers.clear(), serializerReaders.clear(), types.clear(), fieldIndex.clear();
    for (std::string line; getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line[0] == '@') wire::addEnum(line);
        const std::vector<std::string> c = split(line, '\t');
        if (c[0] == "S") {
            const auto reader = kReaders.find(c.at(2));
            if (reader == kReaders.end()) throw std::runtime_error("모르는 메타데이터 코덱: " + c[2]);
            serializers.push_back(c[2]);
            serializerReaders.push_back(reader->second);
        } else if (c[0] == "T") {
            EntityType t{c.at(2), std::stof(c.at(3)), std::stof(c.at(4)), std::stof(c.at(5)), std::stoi(c.at(6)), std::stoi(c.at(7))};
            for (const std::string& p : split(c.at(8), ';')) t.passengerPoints.push_back(point(p));
            t.vehiclePoint = point(c.at(9));
            if (!c.at(10).empty())
                for (const std::string& p : split(c[10], ';')) {
                    const auto equals = p.find('=');
                    const auto v = split(p.substr(equals + 1), ',');
                    t.poses[p.substr(0, equals)] = {std::stof(v.at(0)), std::stof(v.at(1)), std::stof(v.at(2))};
                }
            types.push_back(std::move(t));
        } else if (c[0] == "F") {
            EntityField f{c.at(2), std::stoi(c.at(3)), {}, {}};
            const std::string& value = c.at(4);
            if (const auto equals = value.find('='); equals != std::string::npos) {  // 레지스트리=이름. 서버마다 번호가 달라서 이름으로 적혀 있다
                f.registry = value.substr(0, equals);
                f.value = value.substr(equals + 1);
            } else {  // 통신 코덱의 바이트를 16진수로
                Bytes bytes(value.size() / 2);
                for (std::size_t i = 0; i < bytes.size(); i++) std::from_chars(&value[i * 2], &value[i * 2] + 2, bytes[i], 16);
                Reader r(bytes);
                f.value = readEntityValue(r, builtin, f.serializer);
                if (r.remaining()) throw std::runtime_error("엔티티 표의 처음 값이 틀림: " + f.name);
            }
            const int index = std::stoi(c.at(1));
            if (index != int(types.back().fields.size()) || fieldIndex.emplace(f.name, index).first->second != index) throw std::runtime_error("엔티티 표의 번호가 틀림: " + f.name);
            types.back().fields.push_back(std::move(f));
        }
    }
}

const EntityType& entityType(int id) {
    if (id < 0 || id >= int(types.size())) throw ProtocolError("모르는 엔티티 종류 " + std::to_string(id));
    return types[std::size_t(id)];
}

int entityField(const std::string& name) {
    const auto i = fieldIndex.find(name);
    if (i == fieldIndex.end()) throw std::runtime_error("모르는 메타데이터 칸: " + name);
    return i->second;
}

std::vector<EntityValue> newEntityData(int type, const Registries& reg) {
    std::vector<EntityValue> out;
    out.reserve(entityType(type).fields.size());
    for (const EntityField& f : entityType(type).fields) {
        const bool missing = !f.registry.empty() && reg.id(f.registry, std::get<std::string>(f.value)) < 0;
        out.push_back(missing ? EntityValue(reg.name(f.registry, 0)) : f.value);  // VariantUtils.getDefaultOrAny
    }
    return out;
}

void applyEntityData(std::vector<EntityValue>& data, int type, std::vector<EntityDatum> changes) {
    const std::vector<EntityField>& fields = entityType(type).fields;
    for (EntityDatum& d : changes) {
        if (d.index >= int(fields.size()) || fields[std::size_t(d.index)].serializer != d.serializer)
            throw ProtocolError("메타데이터가 엔티티와 맞지 않음: " + entityType(type).name + " " + std::to_string(d.index));
        data[std::size_t(d.index)] = std::move(d.value);
    }
}

}  // namespace mc
