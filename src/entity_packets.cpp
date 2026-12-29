#include "entity_packets.h"

#include <algorithm>
#include <cmath>

namespace mc::packet {
namespace {

using wire::blockPos, wire::degrees, wire::double3, wire::i16, wire::i8, wire::varlong;

int choice(Reader& r, const char* table) { return wire::enumId(table, r.varint()); }  // 자바 enum 하나. 표는 data/*.tsv 의 @ 줄
std::vector<int> varints(Reader& r) {
    return wire::list(r, [&] { return r.varint(); });
}
Bytes bytes(Reader& r, std::size_t n) {
    const std::uint8_t* at = r.take(n);
    return {at, at + n};
}
Bytes byteArray(Reader& r) { return bytes(r, std::size_t(wire::count(r))); }
Nbt optionalText(Reader& r) { return r.boolean() ? readTag(r) : Nbt(); }

Double3 lpVec3(Reader& r) {  // LpVec3: 축마다 15비트 비율과 함께 쓰는 배율
    const std::uint64_t lowest = r.u8();
    if (lowest == 0) return {};
    const std::uint64_t middle = r.u8(), highest = std::uint32_t(r.i32()), all = highest << 16 | middle << 8 | lowest;
    std::uint64_t scale = lowest & 3;
    if (lowest & 4) scale |= std::uint64_t(std::uint32_t(r.varint())) << 2;
    auto axis = [&](int shift) { return (std::min(double(all >> shift & 32767), 32766.0) * 2.0 / 32766.0 - 1.0) * double(scale); };
    return {axis(3), axis(18), axis(33)};
}

VecDelta vecDelta(Reader& r, int steps) {
    if (steps <= 0) return {i16(r), i16(r), i16(r), {}};
    VecDelta d;
#if MC >= 260400
    d.immediate = r.boolean();
#endif
    for (int i = 0; i < steps; i++) {
        const int ticks = r.varint();
        d.steps.push_back({i16(r), i16(r), i16(r), ticks});
    }
    return d;
}

PositionPath positionPath(Reader& r) {
    if (r.varint() != 1) return {double3(r), {}};
    PositionPath p;
    p.steps = wire::list(r, [&] { return PositionStep{double3(r), r.varint()}; });
    if (p.steps.empty()) throw ProtocolError("지나온 자리가 비어 있음");
    p.end = p.steps.back().position;
#if MC >= 260400
    p.immediate = r.boolean();
#endif
    return p;
}

PositionMoveRotation moveRotation(Reader& r) { return {double3(r), double3(r), r.f32(), r.f32()}; }
int relativeBits(Reader& r) { return r.i32() & 511; }

SoundEvent soundEvent(Reader& r, const Registries& reg) {
    const int n = r.varint();
    if (n == 0) return {wire::id(r), wire::optional(r, [&] { return r.f32(); })};
    const std::string& name = reg.name("minecraft:sound_event", n - 1);
    if (name.empty()) throw ProtocolError("모르는 소리 " + std::to_string(n - 1));
    return {name, {}};
}

SpawnInfo spawnInfo(Reader& r, const Registries& reg) {
    SpawnInfo s;
    s.dimensionType = wire::index(r, reg, "minecraft:dimension_type");
    s.dimension = wire::id(r);
#if MC < 260400
    s.seed = r.i64();
#endif
    s.gameMode = choice(r, "GameType");
    if (const int previous = r.varint(); previous != 0) s.previousGameMode = wire::enumId("GameType", previous - 1);
#if MC < 260400
    s.debug = r.boolean();
#endif
    s.flat = r.boolean();
    s.lastDeath = wire::optional(r, [&] { return wire::globalPos(r); });
    s.portalCooldown = r.varint();
    s.seaLevel = r.varint();
    return s;
}

Nbt field(const char* key, Nbt value) {
    Nbt n;
    n.type = Nbt::Compound;
    n.fields.emplace_back(key, std::move(value));
    return n;
}
Nbt string(std::string s) {
    Nbt n;
    n.type = Nbt::String;
    n.text = std::move(s);
    return n;
}

Nbt readNumberFormat(Reader& r, const Registries& reg) {
    if (!r.boolean()) return {};
    const std::string type = wire::name(r, reg, "minecraft:number_format_type");
    Nbt n = field("type", string(type));
    if (type == "minecraft:fixed") n.fields.emplace_back("value", readTag(r));
    if (type == "minecraft:styled") {
        Nbt style = readTag(r);
        for (auto& f : style.fields) n.fields.push_back(std::move(f));
    }
    return n;
}

Nbt chatDecoration(Reader& r) {
    Nbt n = field("translation_key", string(r.utf())), parameters;
    parameters.type = Nbt::List;
    for (int i = wire::count(r); i > 0; i--) parameters.list.push_back(string(wire::enumName("ChatTypeDecoration.Parameter", r.varint())));
    n.fields.emplace_back("parameters", std::move(parameters));
    if (Nbt style = readTag(r); !style.fields.empty()) n.fields.emplace_back("style", std::move(style));
    return n;
}
ChatBound chatBound(Reader& r, const Registries& reg) {
    ChatBound c;
    if (const int n = r.varint(); n == 0) {
        c.type = field("chat", chatDecoration(r));
        c.type.fields.emplace_back("narration", chatDecoration(r));
    } else {
        c.type = string(reg.name("minecraft:chat_type", n - 1));
        if (c.type.text.empty()) throw ProtocolError("모르는 채팅 종류 " + std::to_string(n - 1));
    }
    c.name = readTag(r);
    c.target = optionalText(r);
    return c;
}

std::int64_t javaRound(double v) {  // Math.round: 가운데 값은 큰 쪽으로
    const double f = std::floor(v);
    return std::int64_t(v - f >= 0.5 ? f + 1 : f);
}

}  // namespace

PositionPath VecDelta::decode(const Double3& base) const {
    auto moved = [](const Double3& from, int dx, int dy, int dz) {  // VecDeltaCodec.decode: 움직이지 않은 축은 반올림하지 않은 원래 값을 지킨다
        auto axis = [](double v, int d) { return d == 0 ? v : double(javaRound(v * 4096.0) + d) / 4096.0; };
        return Double3{axis(from[0], dx), axis(from[1], dy), axis(from[2], dz)};
    };
    PositionPath p{base, {}};
#if MC >= 260400
    p.immediate = immediate;
#endif
    if (steps.empty()) p.end = moved(base, x, y, z);
    for (const Step& s : steps) p.steps.push_back({p.end = moved(p.end, s.x, s.y, s.z), s.ticks});
    return p;
}

// ---- 움직임 ----

AddEntity AddEntity::read(Reader& r, const Registries& reg) {
    return {r.varint(), r.uuid(), wire::index(r, reg, "minecraft:entity_type", "pig"), double3(r), lpVec3(r), degrees(r), degrees(r), degrees(r), r.varint()};
}
RemoveEntities RemoveEntities::read(Reader& r, const Registries&) { return {varints(r)}; }
SetEntityData SetEntityData::read(Reader& r, const Registries& reg) { return {r.varint(), readEntityData(r, reg)}; }
MoveEntity MoveEntity::readPos(Reader& r, const Registries&) {
    const int id = r.varint(), properties = r.varint();
    return {id, vecDelta(r, int(std::uint32_t(properties) >> 1)), 0, 0, (properties & 1) != 0, false, true};
}
MoveEntity MoveEntity::readPosRot(Reader& r, const Registries& reg) {
    MoveEntity m = readPos(r, reg);
    m.yRot = degrees(r);
    m.xRot = degrees(r);
    m.hasRot = true;
    return m;
}
MoveEntity MoveEntity::readRot(Reader& r, const Registries&) {
    const int id = r.varint();
    const bool onGround = r.boolean();
    const float yRot = degrees(r), xRot = degrees(r);
    return {id, {}, yRot, xRot, onGround, true, false};
}
#if MC >= 260400
EntityPositionSync EntityPositionSync::read(Reader& r, const Registries&) { return {r.varint(), positionPath(r), r.f32(), r.f32(), r.f32(), r.boolean()}; }
#else
EntityPositionSync EntityPositionSync::read(Reader& r, const Registries&) { return {r.varint(), positionPath(r), r.f32(), r.f32(), r.boolean()}; }
#endif
TeleportEntity TeleportEntity::read(Reader& r, const Registries&) { return {r.varint(), moveRotation(r), relativeBits(r), r.boolean()}; }
RotateHead RotateHead::read(Reader& r, const Registries&) { return {r.varint(), degrees(r)}; }
SetEntityMotion SetEntityMotion::read(Reader& r, const Registries&) { return {r.varint(), lpVec3(r)}; }
MoveMinecart MoveMinecart::read(Reader& r, const Registries&) {
    return {r.varint(), wire::list(r, [&] { return Step{double3(r), double3(r), degrees(r), degrees(r), r.f32()}; })};
}
ProjectilePower ProjectilePower::read(Reader& r, const Registries&) { return {r.varint(), r.f64()}; }
MoveVehicle MoveVehicle::read(Reader& r, const Registries&) { return {double3(r), r.f32(), r.f32()}; }

// ---- 엔티티 상태 ----

SetEquipment SetEquipment::read(Reader& r, const Registries& reg) {
    SetEquipment p{r.varint(), {}};
    for (int slot = 0x80; slot & 0x80;) {  // 맨 위 비트가 있으면 뒤에 더 있다
        slot = r.u8();
        p.slots.push_back({wire::enumName("EquipmentSlot.ordinal", slot & 127), readItemStack(r, reg)});
    }
    return p;
}
SetPassengers SetPassengers::read(Reader& r, const Registries&) { return {r.varint(), varints(r)}; }
SetEntityLink SetEntityLink::read(Reader& r, const Registries&) { return {r.i32(), r.i32()}; }
UpdateAttributes UpdateAttributes::read(Reader& r, const Registries& reg) {
    auto modifier = [&] { return Modifier{wire::id(r), r.f64(), choice(r, "AttributeModifier.Operation")}; };
    return {r.varint(), wire::list(r, [&] { return Attribute{wire::name(r, reg, "minecraft:attribute"), r.f64(), wire::list(r, modifier)}; })};
}
EntityEvent EntityEvent::read(Reader& r, const Registries&) { return {r.i32(), i8(r)}; }
Animate Animate::read(Reader& r, const Registries&) { return {r.varint(), r.u8()}; }
SwingAnimation SwingAnimation::read(Reader& r, const Registries&) {
    return {r.varint(), choice(r, "InteractionHand"), {wire::enumName("SwingAnimationType", r.varint()), r.varint()}};
}
HurtAnimation HurtAnimation::read(Reader& r, const Registries&) { return {r.varint(), r.f32()}; }
DamageEvent DamageEvent::read(Reader& r, const Registries& reg) {
    return {r.varint(), wire::name(r, reg, "minecraft:damage_type"), r.varint() - 1, r.varint() - 1, wire::optional(r, [&] { return double3(r); })};
}
TakeItemEntity TakeItemEntity::read(Reader& r, const Registries&) { return {r.varint(), r.varint(), r.varint()}; }
SetCamera SetCamera::read(Reader& r, const Registries&) { return {r.varint()}; }
UpdateMobEffect UpdateMobEffect::read(Reader& r, const Registries& reg) {
    UpdateMobEffect p{r.varint(), wire::name(r, reg, "minecraft:mob_effect"), r.varint(), r.varint()};
    const int flags = r.u8();
    p.ambient = flags & 1, p.visible = flags & 2, p.showIcon = flags & 4, p.blend = flags & 8;
    return p;
}
RemoveMobEffect RemoveMobEffect::read(Reader& r, const Registries& reg) { return {r.varint(), wire::name(r, reg, "minecraft:mob_effect")}; }

// ---- 접속자 목록과 플레이어 ----

PlayerInfoUpdate PlayerInfoUpdate::read(Reader& r, const Registries&) {
    PlayerInfoUpdate p;
    p.actions = r.u8();
    p.players = wire::list(r, [&] {
        PlayerInfo i;
        i.id = r.uuid();
        if (p.actions & AddPlayer) {
            Nbt id;
            id.type = Nbt::IntArray;
            Reader words(i.id.data(), i.id.size());
            for (int n = 0; n < 4; n++) id.numbers.push_back(words.i32());
            i.profile = field("id", std::move(id));
            i.profile.fields.emplace_back("name", string(r.utf()));
            Nbt properties;
            properties.type = Nbt::List;
            for (int n = wire::count(r); n > 0; n--) {
                Nbt property = field("name", string(r.utf()));
                property.fields.emplace_back("value", string(r.utf()));
                if (r.boolean()) property.fields.emplace_back("signature", string(r.utf()));
                properties.list.push_back(std::move(property));
            }
            if (!properties.list.empty()) i.profile.fields.emplace_back("properties", std::move(properties));
        }
        if (p.actions & InitializeChat) i.chatSession = wire::optional(r, [&] { return PlayerInfo::ChatSession{r.uuid(), r.i64(), byteArray(r), byteArray(r)}; });
        if (p.actions & UpdateGameMode) i.gameMode = choice(r, "GameType");
        if (p.actions & UpdateListed) i.listed = r.boolean();
        if (p.actions & UpdateLatency) i.latency = r.varint();
        if (p.actions & UpdateDisplayName) i.displayName = optionalText(r);
        if (p.actions & UpdateListOrder) i.listOrder = r.varint();
        if (p.actions & UpdateHat) i.showHat = r.boolean();
        return i;
    });
    return p;
}
PlayerInfoRemove PlayerInfoRemove::read(Reader& r, const Registries&) {
    return {wire::list(r, [&] { return r.uuid(); })};
}
Login Login::read(Reader& r, const Registries& reg) {
    Login p;
    p.id = r.i32();
    p.hardcore = r.boolean();
    for (int n = wire::count(r); n > 0; n--) p.dimensions.insert(wire::id(r));
    p.maxPlayers = r.varint();
    p.viewDistance = r.varint();
    p.simulationDistance = r.varint();
    p.reducedDebugInfo = r.boolean();
    p.showDeathScreen = r.boolean();
    p.limitedCrafting = r.boolean();
    p.spawn = spawnInfo(r, reg);
    p.onlineMode = r.boolean();
    p.enforcesSecureChat = r.boolean();
    return p;
}
Respawn Respawn::read(Reader& r, const Registries& reg) { return {spawnInfo(r, reg), i8(r)}; }
PlayerPosition PlayerPosition::read(Reader& r, const Registries&) { return {r.varint(), moveRotation(r), relativeBits(r)}; }
PlayerRotation PlayerRotation::read(Reader& r, const Registries&) { return {r.f32(), r.boolean(), r.f32(), r.boolean()}; }
PlayerLookAt PlayerLookAt::read(Reader& r, const Registries&) {
    PlayerLookAt p{choice(r, "EntityAnchorArgument.Anchor"), double3(r), {}};
    if (r.boolean()) {
        const int entity = r.varint();
        p.entity = {entity, choice(r, "EntityAnchorArgument.Anchor")};
    }
    return p;
}
PlayerAbilities PlayerAbilities::read(Reader& r, const Registries&) {
    const int flags = r.u8();
    return {(flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0, r.f32(), r.f32()};
}
SetHealth SetHealth::read(Reader& r, const Registries&) { return {r.f32(), r.varint(), r.f32()}; }
SetExperience SetExperience::read(Reader& r, const Registries&) { return {r.f32(), r.varint(), r.varint()}; }
Cooldown Cooldown::read(Reader& r, const Registries&) { return {wire::id(r), r.varint()}; }
PlayerCombatKill PlayerCombatKill::read(Reader& r, const Registries&) { return {r.varint(), readTag(r)}; }
SetDefaultSpawnPosition SetDefaultSpawnPosition::read(Reader& r, const Registries&) { return {wire::globalPos(r), r.f32(), r.f32()}; }

// ---- 가방과 창 ----

ContainerSetContent ContainerSetContent::read(Reader& r, const Registries& reg) {
    return {r.varint(), r.varint(), wire::list(r, [&] { return readItemStack(r, reg); }), readItemStack(r, reg)};
}
ContainerSetSlot ContainerSetSlot::read(Reader& r, const Registries& reg) { return {r.varint(), r.varint(), i16(r), readItemStack(r, reg)}; }
ContainerSetData ContainerSetData::read(Reader& r, const Registries&) { return {r.varint(), i16(r), i16(r)}; }
ContainerClose ContainerClose::read(Reader& r, const Registries&) { return {r.varint()}; }
OpenScreen OpenScreen::read(Reader& r, const Registries& reg) { return {r.varint(), wire::name(r, reg, "minecraft:menu"), readTag(r)}; }
MountScreenOpen MountScreenOpen::read(Reader& r, const Registries&) { return {r.varint(), r.varint(), r.i32()}; }
SetHeldSlot SetHeldSlot::read(Reader& r, const Registries&) { return {r.varint()}; }
SetCursorItem SetCursorItem::read(Reader& r, const Registries& reg) { return {readItemStack(r, reg)}; }
SetPlayerInventory SetPlayerInventory::read(Reader& r, const Registries& reg) { return {r.varint(), readItemStack(r, reg)}; }

// ---- 소리, 입자, 블록 연출 ----

Sound Sound::read(Reader& r, const Registries& reg) {
    auto axis = [&] { return double(float(r.i32()) / 8.0f); };
    return {soundEvent(r, reg), choice(r, "SoundSource"), {axis(), axis(), axis()}, r.f32(), r.f32(), r.i64()};
}
SoundEntity SoundEntity::read(Reader& r, const Registries& reg) { return {soundEvent(r, reg), choice(r, "SoundSource"), r.varint(), r.f32(), r.f32(), r.i64()}; }
StopSound StopSound::read(Reader& r, const Registries&) {
    StopSound p;
    const int flags = r.u8();
    if (flags & 1) p.source = choice(r, "SoundSource");
    if (flags & 2) p.name = wire::id(r);
    return p;
}
LevelParticles LevelParticles::read(Reader& r, const Registries& reg) {
    return {readParticle(r, reg), r.boolean(), r.boolean(), double3(r), {r.f32(), r.f32(), r.f32()}, {r.f32(), r.f32(), r.f32()}, r.varint(),
            choice(r, "ClientboundLevelParticlesPacket.RandomizationType")};
}
LevelEvent LevelEvent::read(Reader& r, const Registries&) { return {r.i32(), blockPos(r), r.i32(), r.boolean()}; }
Explode Explode::read(Reader& r, const Registries& reg) {
    auto particle = [&] { return BlockParticle{readParticle(r, reg), r.f32(), r.f32()}; };
#if MC >= 260400
    return {double3(r), r.f32(), r.i32(), wire::optional(r, [&] { return readParticle(r, reg); }), wire::optional(r, [&] { return soundEvent(r, reg); }),
            wire::list(r, [&] { return Weighted{particle(), r.varint()}; })};
#else
    return {double3(r), r.f32(), r.i32(), wire::optional(r, [&] { return double3(r); }), readParticle(r, reg), soundEvent(r, reg),
            wire::list(r, [&] { return Weighted{particle(), r.varint()}; }), r.boolean()};
#endif
}
BlockEvent BlockEvent::read(Reader& r, const Registries& reg) { return {blockPos(r), r.u8(), r.u8(), wire::name(r, reg, "minecraft:block", "air")}; }
BlockDestruction BlockDestruction::read(Reader& r, const Registries&) { return {r.varint(), blockPos(r), r.u8()}; }
AddTransientBlock AddTransientBlock::read(Reader& r, const Registries&) { return {blockPos(r), wire::blockState(r)}; }

// ---- 세계 ----

SetTime SetTime::read(Reader& r, const Registries& reg) {
    SetTime p;
    p.gameTime = r.i64();
    for (int n = wire::count(r); n > 0; n--) {
        const int clock = wire::index(r, reg, "minecraft:world_clock");
        p.clocks[clock] = {varlong(r), r.f32(), r.f32()};
    }
    return p;
}
TickingState TickingState::read(Reader& r, const Registries&) { return {r.f32(), r.boolean()}; }
TickingStep TickingStep::read(Reader& r, const Registries&) { return {r.varint()}; }
GameEvent GameEvent::read(Reader& r, const Registries&) { return {r.u8(), r.f32()}; }
PostEffects PostEffects::read(Reader& r, const Registries&) {
    return {wire::list(r, [&] { return wire::id(r); })};
}
InitializeBorder InitializeBorder::read(Reader& r, const Registries&) { return {r.f64(), r.f64(), r.f64(), r.f64(), varlong(r), r.varint(), r.varint(), r.varint()}; }
SetBorderCenter SetBorderCenter::read(Reader& r, const Registries&) { return {r.f64(), r.f64()}; }
SetBorderLerpSize SetBorderLerpSize::read(Reader& r, const Registries&) { return {r.f64(), r.f64(), varlong(r)}; }
SetBorderSize SetBorderSize::read(Reader& r, const Registries&) { return {r.f64()}; }
SetBorderWarningDelay SetBorderWarningDelay::read(Reader& r, const Registries&) { return {r.varint()}; }
SetBorderWarningDistance SetBorderWarningDistance::read(Reader& r, const Registries&) { return {r.varint()}; }
ResourcePackPush ResourcePackPush::read(Reader& r, const Registries&) { return {r.uuid(), r.utf(), r.utf(40), r.boolean(), optionalText(r)}; }
ResourcePackPop ResourcePackPop::read(Reader& r, const Registries&) {
    return {wire::optional(r, [&] { return r.uuid(); })};
}

// ---- 화면의 글 ----

SetText SetText::read(Reader& r, const Registries&) { return {readTag(r)}; }
SetTitlesAnimation SetTitlesAnimation::read(Reader& r, const Registries&) { return {r.i32(), r.i32(), r.i32()}; }
ClearTitles ClearTitles::read(Reader& r, const Registries&) { return {r.boolean()}; }
SystemChat SystemChat::read(Reader& r, const Registries&) { return {readTag(r), r.boolean()}; }
DisguisedChat DisguisedChat::read(Reader& r, const Registries& reg) { return {readTag(r), chatBound(r, reg)}; }
PlayerChat PlayerChat::read(Reader& r, const Registries& reg) {
    constexpr std::size_t kSignature = 256;
    PlayerChat p;
    p.globalIndex = r.varint();
    p.sender = r.uuid();
    p.index = r.varint();
    p.signature = wire::optional(r, [&] { return bytes(r, kSignature); });
    p.body = {r.utf(), r.i64(), r.i64(), wire::list(r, [&] {
        const int id = r.varint() - 1;
        return Signature{id, id == -1 ? std::optional<Bytes>(bytes(r, kSignature)) : std::nullopt};
    })};
    p.unsignedContent = optionalText(r);
    p.filter.type = choice(r, "FilterMask.Type");
    if (p.filter.type == 2) p.filter.mask = byteArray(r);
    while (!p.filter.mask.empty() && p.filter.mask.back() == 0) p.filter.mask.pop_back();  // BitSet 은 뒤쪽의 0 을 모른다
    p.chat = chatBound(r, reg);
    return p;
}
TabList TabList::read(Reader& r, const Registries&) { return {readTag(r), readTag(r)}; }
BossEvent BossEvent::read(Reader& r, const Registries&) {
    BossEvent p;
    p.id = r.uuid();
    p.operation = choice(r, "ClientboundBossEventPacket.OperationType");
    const bool all = p.operation == Add;
    if (all || p.operation == Name) p.name = readTag(r);
    if (all || p.operation == Progress) p.progress = r.f32();
    if (all || p.operation == Style) p.color = choice(r, "BossEvent.BossBarColor"), p.overlay = choice(r, "BossEvent.BossBarOverlay");
    if (all || p.operation == Properties) {
        const int flags = r.u8();
        p.darkenScreen = flags & 1, p.playMusic = flags & 2, p.worldFog = flags & 4;
    }
    return p;
}

// ---- 점수판 ----

SetObjective SetObjective::read(Reader& r, const Registries& reg) {
    SetObjective p{r.utf(), i8(r), {}, 0, {}};
    if (p.method == Add || p.method == Change) {
        p.displayName = readTag(r);
        p.renderType = choice(r, "ObjectiveCriteria.RenderType");
        p.numberFormat = readNumberFormat(r, reg);
    }
    return p;
}
SetDisplayObjective SetDisplayObjective::read(Reader& r, const Registries&) { return {choice(r, "DisplaySlot"), r.utf()}; }
SetScore SetScore::read(Reader& r, const Registries& reg) { return {r.utf(), r.utf(), r.varint(), optionalText(r), readNumberFormat(r, reg)}; }
ResetScore ResetScore::read(Reader& r, const Registries&) {
    return {r.utf(), wire::optional(r, [&] { return r.utf(); })};
}
SetPlayerTeam SetPlayerTeam::read(Reader& r, const Registries&) {
    SetPlayerTeam p{r.utf(), i8(r), {}, {}};
    if (p.method == Add || p.method == Change)
        p.parameters = Parameters{readTag(r), readTag(r), readTag(r), choice(r, "Team.Visibility"), choice(r, "Team.CollisionRule"),
                                  wire::optional(r, [&] { return choice(r, "TeamColor"); }), i8(r)};
    if (p.method == Add || p.method == Join || p.method == Leave) p.players = wire::list(r, [&] { return r.utf(); });
    return p;
}

}  // namespace mc::packet
