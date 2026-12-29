// 검사: 아이템·메타데이터·입자·엔티티 패킷을 C++ 로 풀면 바닐라가 적은 글과 글자까지 같은가, 남거나 모자란 바이트가 없는가,
//       모든 구성요소·메타데이터 코덱·입자·패킷이 한 번 이상 들었는가.
// 먼저 dev/tools/oracle.sh Entities build/capture.bin build/entities data/entities.tsv 로 정답지를 만든다.
// 사용: verify_entities <클라이언트 jar> build/capture.bin build/entities
#include "../capture.h"
#include "../entity_packets.h"
#include "../gen/packet_ids.h"

#include <chrono>
#include <cstdio>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using namespace mc;

namespace {

// ---- 값을 글로. Entities.java 의 show 와 같은 모양이다 ----

struct Any { template <class T> operator T() const; };  // 구조체의 칸 수를 세려고 아무 형이나 되는 척한다
template <std::size_t> using AnyAt = Any;
template <class T, class I, class = void> struct Takes : std::false_type {};
template <class T, std::size_t... I> struct Takes<T, std::index_sequence<I...>, std::void_t<decltype(T{AnyAt<I>()...})>> : std::true_type {};
template <class T, std::size_t N = 13> constexpr std::size_t fieldCount() {
    if constexpr (Takes<T, std::make_index_sequence<N>>::value) return N;
    else return fieldCount<T, N - 1>();
}

template <class T, class F> void eachField(const T& v, F f) {
    constexpr std::size_t n = fieldCount<T>();
    if constexpr (n == 1) { const auto& [a] = v; f(a); }
    if constexpr (n == 2) { const auto& [a, b] = v; f(a), f(b); }
    if constexpr (n == 3) { const auto& [a, b, c] = v; f(a), f(b), f(c); }
    if constexpr (n == 4) { const auto& [a, b, c, d] = v; f(a), f(b), f(c), f(d); }
    if constexpr (n == 5) { const auto& [a, b, c, d, e] = v; f(a), f(b), f(c), f(d), f(e); }
    if constexpr (n == 6) { const auto& [a, b, c, d, e, g] = v; f(a), f(b), f(c), f(d), f(e), f(g); }
    if constexpr (n == 7) { const auto& [a, b, c, d, e, g, h] = v; f(a), f(b), f(c), f(d), f(e), f(g), f(h); }
    if constexpr (n == 8) { const auto& [a, b, c, d, e, g, h, i] = v; f(a), f(b), f(c), f(d), f(e), f(g), f(h), f(i); }
    if constexpr (n == 9) { const auto& [a, b, c, d, e, g, h, i, j] = v; f(a), f(b), f(c), f(d), f(e), f(g), f(h), f(i), f(j); }
    if constexpr (n == 10) { const auto& [a, b, c, d, e, g, h, i, j, k] = v; f(a), f(b), f(c), f(d), f(e), f(g), f(h), f(i), f(j), f(k); }
    if constexpr (n == 11) { const auto& [a, b, c, d, e, g, h, i, j, k, l] = v; f(a), f(b), f(c), f(d), f(e), f(g), f(h), f(i), f(j), f(k), f(l); }
    if constexpr (n == 12) { const auto& [a, b, c, d, e, g, h, i, j, k, l, m] = v; f(a), f(b), f(c), f(d), f(e), f(g), f(h), f(i), f(j), f(k), f(l), f(m); }
    if constexpr (n == 13) { const auto& [a, b, c, d, e, g, h, i, j, k, l, m, o] = v; f(a), f(b), f(c), f(d), f(e), f(g), f(h), f(i), f(j), f(k), f(l), f(m), f(o); }
}

template <class T, template <class...> class C> constexpr bool kIs = false;
template <template <class...> class C, class... A> constexpr bool kIs<C<A...>, C> = true;
template <class T> constexpr bool kIsArray = false;
template <class T, std::size_t N> constexpr bool kIsArray<std::array<T, N>> = true;

struct Text {
    std::string out;

    template <class T> Text& operator<<(const T& v) {
        if constexpr (std::is_same_v<T, bool>) out += v ? "true" : "false";
        else if constexpr (std::is_integral_v<T>) out += std::to_string(v);
        else if constexpr (std::is_same_v<T, float>) (out += javaText(v)) += 'f';
        else if constexpr (std::is_same_v<T, double>) (out += javaText(v)) += 'd';
        else if constexpr (std::is_same_v<T, std::string>) *this << string(v);
        else if constexpr (std::is_same_v<T, std::monostate>) out += '-';
        else if constexpr (std::is_same_v<T, Nbt>) out += v ? snbt(v) : "-";
        else if constexpr (std::is_same_v<T, ItemStack>) *this << nbt(v);
        else if constexpr (std::is_same_v<T, Uuid>) hex(v);
        else if constexpr (std::is_same_v<T, Bytes>) out += 'x', hex(v);
        else if constexpr (kIs<T, std::variant>) std::visit([&](const auto& x) { *this << x; }, v);
        else if constexpr (kIs<T, std::optional>) v ? *this << *v : *this << std::monostate();
        else if constexpr (kIs<T, std::vector> || kIs<T, std::set>) many('[', ']', [&](auto f) { for (const auto& e : v) f(e); });
        else if constexpr (kIsArray<T>) many('(', ')', [&](auto f) { for (const auto& e : v) f(e); });
        else if constexpr (kIs<T, std::pair>) many('(', ')', [&](auto f) { f(v.first), f(v.second); });
        else if constexpr (kIs<T, std::map>) {
            out += '{';
            for (const auto& [key, value] : v) ((out += out.back() == '{' ? "" : ",", *this) << key).out += '=', *this << value;
            out += '}';
        } else many('(', ')', [&](auto f) { eachField(v, f); });
        return *this;
    }

private:
    static Nbt string(const std::string& s) {
        Nbt n;
        n.type = Nbt::String;
        n.text = s;
        return n;
    }
    static Nbt nbt(const ItemStack& s) {
        Nbt n, count, components;
        if (s.empty()) return n;
        n.type = components.type = Nbt::Compound;
        count.type = Nbt::Int;
        count.integer = s.count;
        components.fields.assign(s.components.begin(), s.components.end());
        n.fields = {{"id", string(s.item)}, {"count", count}, {"components", components}};
        return n;
    }
    template <class T> void hex(const T& bytes) {
        for (const std::uint8_t b : bytes) (out += "0123456789abcdef"[b >> 4]) += "0123456789abcdef"[b & 15];
    }
    template <class F> void many(char open, char close, F elements) {
        out += open;
        bool first = true;
        elements([&](const auto& e) {
            if (!first) out += ',';
            first = false;
            *this << e;
        });
        out += close;
    }
};

template <class T> std::string text(const T& v) { return (Text() << v).out; }

// ---- 다루는 패킷 ----

using Show = std::string (*)(Reader&, const Registries&);
template <class P, P (*Read)(Reader&, const Registries&) = P::read> std::string show(Reader& r, const Registries& reg) { return text(Read(r, reg)); }

namespace p = packet;
const std::map<std::string_view, Show> kPackets = {
    {"add_entity", show<p::AddEntity>}, {"remove_entities", show<p::RemoveEntities>}, {"set_entity_data", show<p::SetEntityData>},
    {"move_entity_pos", show<p::MoveEntity, p::MoveEntity::readPos>}, {"move_entity_pos_rot", show<p::MoveEntity, p::MoveEntity::readPosRot>},
    {"move_entity_rot", show<p::MoveEntity, p::MoveEntity::readRot>}, {"entity_position_sync", show<p::EntityPositionSync>}, {"teleport_entity", show<p::TeleportEntity>},
#if MC >= 260400
    {"add_entity_motion", show<p::SetEntityMotion>},
#endif
    {"rotate_head", show<p::RotateHead>}, {"set_entity_motion", show<p::SetEntityMotion>}, {"move_minecart_along_track", show<p::MoveMinecart>}, {"projectile_power", show<p::ProjectilePower>},
    {"move_vehicle", show<p::MoveVehicle>}, {"set_equipment", show<p::SetEquipment>}, {"set_passengers", show<p::SetPassengers>}, {"set_entity_link", show<p::SetEntityLink>},
    {"update_attributes", show<p::UpdateAttributes>}, {"entity_event", show<p::EntityEvent>}, {"animate", show<p::Animate>}, {"swing_animation", show<p::SwingAnimation>},
    {"hurt_animation", show<p::HurtAnimation>}, {"damage_event", show<p::DamageEvent>}, {"take_item_entity", show<p::TakeItemEntity>}, {"set_camera", show<p::SetCamera>},
    {"update_mob_effect", show<p::UpdateMobEffect>}, {"remove_mob_effect", show<p::RemoveMobEffect>}, {"player_info_update", show<p::PlayerInfoUpdate>},
    {"player_info_remove", show<p::PlayerInfoRemove>}, {"login", show<p::Login>}, {"respawn", show<p::Respawn>}, {"player_position", show<p::PlayerPosition>},
    {"player_rotation", show<p::PlayerRotation>}, {"player_look_at", show<p::PlayerLookAt>}, {"player_abilities", show<p::PlayerAbilities>}, {"set_health", show<p::SetHealth>},
    {"set_experience", show<p::SetExperience>}, {"cooldown", show<p::Cooldown>}, {"player_combat_kill", show<p::PlayerCombatKill>},
    {"set_default_spawn_position", show<p::SetDefaultSpawnPosition>}, {"container_set_content", show<p::ContainerSetContent>}, {"container_set_slot", show<p::ContainerSetSlot>},
    {"container_set_data", show<p::ContainerSetData>}, {"container_close", show<p::ContainerClose>}, {"open_screen", show<p::OpenScreen>}, {"mount_screen_open", show<p::MountScreenOpen>},
    {"set_held_slot", show<p::SetHeldSlot>}, {"set_cursor_item", show<p::SetCursorItem>}, {"set_player_inventory", show<p::SetPlayerInventory>}, {"sound", show<p::Sound>},
    {"sound_entity", show<p::SoundEntity>}, {"stop_sound", show<p::StopSound>}, {"level_particles", show<p::LevelParticles>}, {"level_event", show<p::LevelEvent>},
    {"explode", show<p::Explode>}, {"block_event", show<p::BlockEvent>}, {"block_destruction", show<p::BlockDestruction>}, {"add_transient_block", show<p::AddTransientBlock>},
    {"set_time", show<p::SetTime>}, {"ticking_state", show<p::TickingState>}, {"ticking_step", show<p::TickingStep>}, {"game_event", show<p::GameEvent>},
    {"post_effects", show<p::PostEffects>}, {"initialize_border", show<p::InitializeBorder>}, {"set_border_center", show<p::SetBorderCenter>},
    {"set_border_lerp_size", show<p::SetBorderLerpSize>}, {"set_border_size", show<p::SetBorderSize>}, {"set_border_warning_delay", show<p::SetBorderWarningDelay>},
    {"set_border_warning_distance", show<p::SetBorderWarningDistance>}, {"resource_pack_push", show<p::ResourcePackPush>}, {"resource_pack_pop", show<p::ResourcePackPop>},
    {"set_title_text", show<p::SetText>}, {"set_subtitle_text", show<p::SetText>}, {"set_action_bar_text", show<p::SetText>}, {"set_titles_animation", show<p::SetTitlesAnimation>},
    {"clear_titles", show<p::ClearTitles>}, {"system_chat", show<p::SystemChat>}, {"disguised_chat", show<p::DisguisedChat>}, {"player_chat", show<p::PlayerChat>},
    {"tab_list", show<p::TabList>}, {"boss_event", show<p::BossEvent>}, {"set_objective", show<p::SetObjective>}, {"set_display_objective", show<p::SetDisplayObjective>},
    {"set_score", show<p::SetScore>}, {"reset_score", show<p::ResetScore>}, {"set_player_team", show<p::SetPlayerTeam>},
};

// ---- 비교 ----

struct Score { int same = 0, wrong = 0; };
std::map<std::string, Score> scores;

void compare(const std::string& kind, const std::string& name, const std::string& got, const std::string& expected) {
    Score& s = scores[kind];
    if (got == expected) {
        s.same++;
        return;
    }
    if (++s.wrong > 5) return;
    std::size_t at = 0;
    while (at < got.size() && at < expected.size() && got[at] == expected[at]) at++;
    for (at -= std::min<std::size_t>(at, 60); at > 0 && (got[at] & 0xC0) == 0x80;) at--;  // 글자 가운데서 자르지 않게
    std::printf("다름 [%s] %s\n  바닐라 %s\n  C++    %s\n", kind.c_str(), name.c_str(), expected.substr(at, 240).c_str(), got.substr(at, 240).c_str());
}

// 끝까지 읽었는지도 본다
template <class F> std::string decoded(const Bytes& raw, F decode) {
    try {
        Reader r(raw);
        std::string out = decode(r);
        return r.remaining() ? out + " (남은 바이트 " + std::to_string(r.remaining()) + ")" : out;
    } catch (const std::exception& e) {
        return std::string("오류: ") + e.what();
    }
}

std::string sample(char tag, const std::string& name, const Bytes& raw, const Registries& reg) {
    return decoded(raw, [&](Reader& r) -> std::string {
        switch (tag) {
            case 'C': return snbt(readComponentValue(r, reg, name));
            case 'P': return text(readParticle(r, reg));
            case 'K': return kPackets.at(name)(r, reg);
            case 'S': {
                const auto& all = entitySerializers();
                return text(readEntityValue(r, reg, int(std::find(all.begin(), all.end(), name) - all.begin())));
            }
            case 'V': {
                const Double3 base = wire::double3(r);
                return text(p::MoveEntity::readPos(r, reg).delta.decode(base));
            }
            default: return text(name == "item_stack" ? readItemStack(r, reg) : readItemTemplate(r, reg));
        }
    });
}

// 구성요소 안에 NBT 로 든 아이템(itemFromNbt)이 통신으로 바로 온 것과 같은가. 저장되지 않는 구성요소는 NBT 에 없다
void compareStored(const Bytes& raw, const Registries& reg) {
    Reader a(raw), b(raw);
    ItemStack direct = readItemTemplate(a, reg);
    for (const char* t : {"minecraft:creative_slot_lock", "minecraft:additional_trade_cost", "minecraft:map_post_processing"}) direct.components.erase(t);
    compare("저장된 아이템", direct.item, text(itemFromNbt(readComponentValue(b, reg, "minecraft:use_remainder"))), text(direct));
}

}  // namespace

int wmain(int argc, wchar_t** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc != 4) return std::puts("사용: verify_entities 클라이언트.jar capture.bin build/entities"), 2;
    const auto began = std::chrono::steady_clock::now();
    const std::filesystem::path dir = argv[3];
    Registries reg("data/registries.tsv", Pack::open(argv[1]));
    loadItems("data/item_components.tsv");
    loadEntityTypes("data/entities.tsv", reg);

    // 1. 캡처. 정답지의 줄과 차례대로 맞춘다
    std::ifstream lines(dir / "capture.txt", std::ios::binary);
    if (!lines) throw std::runtime_error("정답지가 없음: capture.txt");
    int index = 0;
    std::set<std::string> covered;
    for (const Captured& c : readCapture(argv[2])) {
        const int at = index++;
        if (c.state == State::Login) continue;
        const bool config = c.state == State::Configuration;
        if (config && c.packet.id == packets::configuration_in::REGISTRY_DATA) reg.readRegistryData(Reader(c.packet.body));
        if (config && c.packet.id == packets::configuration_in::UPDATE_TAGS) reg.readTags(Reader(c.packet.body));
        const std::string name(config ? packets::configuration_in::kNames[c.packet.id] : packets::play_in::kNames[c.packet.id]);
        const auto show = kPackets.find(name);
        if (show == kPackets.end()) continue;
        std::string line;
        std::getline(lines, line);
        const std::string head = std::to_string(at) + "\t" + name + "\t";
        if (line.compare(0, head.size(), head) != 0) throw std::runtime_error("정답지의 차례가 다름: " + head + " / " + line.substr(0, 80));
        compare("캡처", name, decoded(c.packet.body, [&](Reader& r) { return show->second(r, reg); }), line.substr(head.size()));
    }
    if (std::string left; std::getline(lines, left)) throw std::runtime_error("정답지가 더 김: " + left.substr(0, 80));

    // 2. 만든 표본
    std::ifstream in(dir / "samples.bin", std::ios::binary);
    const Bytes all{std::istreambuf_iterator<char>(in), {}};
    int refused = 0, alsoRefused = 0;
    const std::map<char, std::string> kinds = {{'C', "구성요소"}, {'I', "아이템"}, {'P', "입자"}, {'S', "메타데이터 코덱"}, {'K', "패킷"}, {'V', "움직임 풀기"}};
    for (Reader r(all); r.remaining();) {
        const char tag = char(r.u8());
        const bool no = r.boolean();
        Bytes part[3];
        for (Bytes& b : part) {
            const std::size_t n = std::size_t(r.i32());
            const std::uint8_t* from = r.take(n);
            b.assign(from, from + n);
        }
        const std::string name(part[0].begin(), part[0].end()), got = sample(tag, name, part[1], reg);
        if (no) {  // 바닐라라면 접속이 끊기는 바이트. 결과는 비교하지 않고 멈추거나 죽지 않는지만 본다
            refused++;
            alsoRefused += got.rfind("오류: ", 0) == 0 || got.find("(남은 바이트 ") != std::string::npos;
            continue;
        }
        compare(kinds.at(tag), name, got, {part[2].begin(), part[2].end()});
        if (tag == 'I' && name == "item_template") compareStored(part[1], reg);
        covered.insert(tag + name);
    }

    // 3. 엔티티 표의 처음 값
    std::ifstream table("data/entities.tsv", std::ios::binary);
    int type = -1;
    for (std::string line; std::getline(table, line);) {
        if (line[0] == 'T') {  // 읽은 표를 같은 모양으로 다시 적어 본다
            const EntityType& t = entityType(++type);
            auto join = [](auto... v) { std::string s; ((s += (s.empty() ? "" : ",") + javaText(v)), ...); return s; };
            std::string points, poses, order = line.substr(line.rfind('\t') + 1) + ";";
            for (const Double3& v : t.passengerPoints) points += (points.empty() ? "" : ";") + join(v[0], v[1], v[2]);
            for (std::size_t at = 0, equals; (equals = order.find('=', at)) != std::string::npos; at = order.find(';', at) + 1) {
                const EntitySize s = t.size(order.substr(at, equals - at));
                poses += (poses.empty() ? "" : ";") + order.substr(at, equals - at) + "=" + join(s.width, s.height, s.eyeHeight);
            }
            compare("엔티티 크기와 자리", t.name, "T\t" + std::to_string(type) + "\t" + t.name + "\t" + javaText(t.width) + "\t" + javaText(t.height) + "\t" + javaText(t.eyeHeight) + "\t" +
                    std::to_string(t.trackingRange) + "\t" + std::to_string(t.updateInterval) + "\t" + points + "\t" + join(t.vehiclePoint[0], t.vehiclePoint[1], t.vehiclePoint[2]) + "\t" + poses, line);
        }
        if (line[0] != 'F') continue;
        const std::size_t a = line.find('\t', 2);
        compare("엔티티 처음 값", entityType(type).name + " " + line.substr(2, 60), text(newEntityData(type, reg)[std::size_t(std::stoi(line.substr(2, a - 2)))]), line.substr(line.rfind('\t') + 1));
    }

    // 4. 끝없이 겹친 아이템은 예외로 끝나야 한다. 스택이 넘치면 프로그램이 통째로 죽는다
    Writer nested;
    const int bundle = reg.id("minecraft:item", "bundle"), contents = reg.id("minecraft:data_component_type", "bundle_contents");
    for (int i = 0; i < 100000; i++) nested.varint(bundle).varint(1).varint(1).varint(0).varint(contents).varint(1);  // 아이템, 개수, 바뀐 것 1, 지운 것 0, 묶음 속, 1개
    compare("겹친 아이템", "bundle", decoded(nested.data, [&](Reader& r) { return text(readItemTemplate(r, reg)); }), "오류: 너무 깊이 겹침");

    // 5. 빠진 종류
    std::string missing;
    auto need = [&](char tag, const std::string& name) { if (!covered.count(tag + name)) missing += " " + name; };
    for (int i = 0; i < reg.size("minecraft:data_component_type"); i++) need('C', reg.name("minecraft:data_component_type", i));
    for (int i = 0; i < reg.size("minecraft:particle_type"); i++) need('P', reg.name("minecraft:particle_type", i));
    for (const std::string& s : entitySerializers()) need('S', s);
    for (const auto& [name, f] : kPackets) need('K', std::string(name));

    bool ok = missing.empty();
    for (const auto& [kind, s] : scores) {
        ok = ok && s.wrong == 0;
        std::printf("%s: 같음 %d, 다름 %d\n", kind.c_str(), s.same, s.wrong);
    }
    std::printf("종류: 구성요소 %d, 메타데이터 코덱 %zu, 입자 %d, 패킷 %zu, 엔티티 %d / 표본에 없는 것:%s\n", reg.size("minecraft:data_component_type"), entitySerializers().size(),
                reg.size("minecraft:particle_type"), kPackets.size(), type + 1, missing.empty() ? " 없음" : missing.c_str());
    std::printf("바닐라가 거절한 바이트 %d개 가운데 %d개는 C++ 도 거절 (참고)\n", refused, alsoRefused);
    std::printf("%s (%.1f초)\n", ok ? "통과" : "실패", std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
    return ok ? 0 : 1;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 2;
}
