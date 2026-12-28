#include "sight.h"
#include "entities.h"
#include "entity_packets.h"
#include "gen/packet_ids.h"
#include "rows.h"

#include <algorithm>
#include <intrin.h>

namespace mc {

Sight::Sight(const std::filesystem::path& data, std::int64_t ms) : timing(ms) {
    Rows file(data / "sight_effects.tsv");
    int id, key;
    Rule rule;
    std::string name;
    ids.fill(64);
    while (file >> id >> name >> key >> rule.fadeIn >> rule.fadeOut >> rule.advance) {
        if (std::size_t(id) != rules.size() || id >= 64) throw std::runtime_error("sight_effects.tsv 번호 오류");
        if (key >= 0) ids.at(std::size_t(key)) = rules.size();
        rules.push_back(rule);
    }
    if (!file.eof() || std::find(ids.begin(), ids.end(), 64) != ids.end()) throw std::runtime_error("sight_effects.tsv 읽기 실패");
    active.resize(rules.size());
    Rows fogTable(data / "sight_fog.tsv");
    for (auto& f : fixedFog)
        if (!(fogTable >> f.color[0] >> f.color[1] >> f.color[2] >> f.start >> f.end >> f.spectatorStart >> f.spectatorScale))
            throw std::runtime_error("sight_fog.tsv 읽기 실패");
}

void Sight::bossEvent(const packet::BossEvent& e) {
    using B = packet::BossEvent;
    if (e.operation != B::Add && e.operation != B::Remove && e.operation != B::Properties) return;
    auto it = std::find_if(bars.begin(), bars.end(), [&](const Bar& bar) { return bar.id == e.id; });
    if (e.operation == B::Remove) {
        if (it == bars.end()) return;
        *it = bars.back();
        bars.pop_back();
    } else {
        Bar bar{e.id, e.darkenScreen, e.worldFog};
        if (it != bars.end()) *it = bar;
        else if (e.operation == B::Add) bars.push_back(bar);
    }
    // 보스가 여럿이어도 프레임에서는 두 비트만 본다.
    darken = bossFog = false;
    for (const auto& bar : bars) darken |= bar.dark, bossFog |= bar.fog;
}

void Sight::selectCamera(int id) {
    watched = 0;
    while (watched < observed.size() && observed[watched].id != id) ++watched;
}

void Sight::handle(int packetId, Reader r, const Registries& reg, int playerId, int epoch, const Entities* entities, int cameraId) {
    namespace in = packets::play_in;
    switch (packetId) {
        case in::LOGIN:
        case in::RESPAWN: {
            const bool login = packetId == in::LOGIN;
            if (login) {
                bars.clear();
                darken = bossFog = false;
                player = {};
            } else player.respawn();
            player.portalCooldown = login ? packet::Login::read(r,reg).spawn.portalCooldown : packet::Respawn::read(r,reg).spawn.portalCooldown;
            std::fill(active.begin(), active.end(), Active{});
            invisibleToSelf = wasRemoved = false;
            mask = 0;
            if (login || epoch != levelEpoch) {
                observed.clear();
                levelEpoch = epoch;
                timing.resetLevel();
                skyFlashTime = 0;
                wasFlash = false;
                end = {};
                endSeed = offset = length = 0;
            }
            selectCamera(cameraId);
            break;
        }
        case in::SET_CAMERA: selectCamera(cameraId); break;
        case in::ADD_ENTITY:
        case in::REMOVE_ENTITIES: {
            if (observed.empty() || !entities) break;
            const int added = packetId == in::ADD_ENTITY ? r.varint() : -1;
            observed.erase(std::remove_if(observed.begin(), observed.end(), [&](const Observed& e) {
                return e.id == added || (packetId == in::REMOVE_ENTITIES && !entities->find(e.id));
            }), observed.end());
            selectCamera(cameraId);
            break;
        }
        case in::UPDATE_MOB_EFFECT:
        case in::REMOVE_MOB_EFFECT: {
            const int id = r.varint();
            // 내장 레지스트리 번호가 곧 배열 첨자이므로 이름 변환이 필요 없다.
            const std::size_t i = std::size_t(r.varint());
            if (i >= active.size()) throw ProtocolError("잘못된 상태 효과 번호");
            Active* target = &active[i];
            if (id != playerId) {
                const Entity* entity = entities ? entities->find(id) : nullptr;
                if (!entity) break;
                static const int health = entityField("LivingEntity.DATA_HEALTH_ID");
                const auto& fields = entityType(entity->type).fields;
                if (std::size_t(health) >= fields.size() || fields[health].name != "LivingEntity.DATA_HEALTH_ID") break;
                const auto key = std::find(ids.begin(), ids.end(), i);
                if (key == ids.end()) break;
                auto it = std::find_if(observed.begin(), observed.end(), [&](const Observed& x) { return x.id == id; });
                if (it == observed.end()) {
                    if (packetId == in::REMOVE_MOB_EFFECT) break;
                    observed.push_back({id, entity->age});
                    it = observed.end() - 1;
                    selectCamera(cameraId);
                }
                target = &it->effects[std::size_t(key - ids.begin())];
            }
            Active& e = *target;
            const auto bit = std::uint64_t(1) << i;
            if (packetId == in::REMOVE_MOB_EFFECT) {
                e = {};
                if (id == playerId) mask &= ~bit;
                break;
            }
            e.amplifier = std::clamp(r.varint(), 0, 255);
            e.duration = r.varint();
            const int flags = r.u8();
            e.ambient = (flags & 1) != 0;
            e.visible = (flags & 2) != 0;
            e.showIcon = (flags & 4) != 0;
            // forceAddEffect는 즉시 적용 패킷이라도 기존 두 값을 이어받는다.
            if (!e.present && !(flags & 8)) e.previous = e.factor = e.duration == -1 || e.duration > rules[i].advance ? 1.0f : 0.0f;
            e.present = true;
            if (id == playerId) mask |= bit;
            break;
        }
        case in::ANIMATE: {
            const auto a = packet::Animate::read(r, reg);
            if (a.id == playerId && a.action == 0) player.sleepTimer = 100;
            break;
        }
        case in::TICKING_STATE: timing.set(packet::TickingState::read(r, reg)); break;
        case in::TICKING_STEP: timing.set(packet::TickingStep::read(r, reg)); break;
        case in::BOSS_EVENT: bossEvent(packet::BossEvent::read(r, reg)); break;
    }
}

Float3 Sight::skyColor(Float3 previous, Float3 current, float partial) const {
    // 번개는 바이옴·날씨 뒤, 부분 틱 보간 전에 두 끝점에 따로 적용된다.
    for (int i = 0; i < 3; ++i) {
        const float target = i == 2 ? 1.0f : 0.8f;
        if (wasFlash) previous[i] = mth::lerp(0.22f, previous[i], target);
        if (!hideLightning && skyFlash()) current[i] = mth::lerp(0.22f, current[i], target);
        current[i] = mth::lerp(partial, previous[i], current[i]);
    }
    return current;
}

void Sight::tickEnd(std::int64_t time) {
    if (time / 600 != endSeed) {
        endSeed = time / 600;
        LegacyRandom random(endSeed);
        random.nextFloat();
        offset = random.nextInt(201);
        length = 100 + random.nextInt(281);
        end.x = random.nextFloat() * 70 - 60;
        end.y = random.nextFloat() * 360 - 180;
    }
    end.previous = end.current;
    const int t = int(time % 600) - offset;
    end.current = t >= 0 && t <= length && length > 0 ? mth::sin(float(t) * kPi / float(length)) : 0.0f;
}

void Sight::advance(Active& e, const Rule& rule) {
    // 클라이언트는 시간이 0이 되어도 제거 패킷이 올 때까지 효과를 둔다.
    if (e.duration > 0) --e.duration;
    e.previous = e.factor;
    const bool on = e.duration == -1 || e.duration > rule.advance;
    const float target = on ? 1.0f : 0.0f;
    if (e.factor == target) return;
    const int ticks = on ? rule.fadeIn : rule.fadeOut;
    if (ticks == 0) e.factor = target;
    else {
        const float step = 1.0f / float(ticks);
        e.factor += std::clamp(target - e.factor, -step, step);
    }
}

void Sight::tickObserved(const Entities& entities) {
    // 관전 전부터 받은 효과도 대상의 틱에 맞춰 감쇠한다.
    for (auto& x : observed) {
        const Entity* e = entities.find(x.id);
        if (!e || e->age == x.age) continue;
        x.age = e->age;
        for (std::size_t i = 0; i < ids.size(); ++i)
            if (x.effects[i].present) advance(x.effects[i], rules[ids[i]]);
    }
}

void Sight::tick(const PlayerInput& input, bool running) {
    if (running) {
        oldBoss = currentBoss;
        if (darken) currentBoss = std::min(1.0f, currentBoss + 0.05f);
        else if (currentBoss > 0) currentBoss -= 0.0125f;
    }
    // 사망으로 제거되는 마지막 틱에는 효과만 진행되고 aiStep은 생략된다.
    for (auto left = input.clientLoaded && !wasRemoved ? mask : 0; left; left &= left - 1) {
        unsigned long i;
        _BitScanForward64(&i, left);
        Active& e = active[i];
        advance(e, rules[i]);
        if (input.removed) e.previous = e.factor;
    }
    wasRemoved = input.removed;
    if (input.clientLoaded && !input.removed) player.tick(input, blend(Effect::Nausea, 1));
    else player.trigger = false, player.portalPitch = 0;
    invisibleToSelf = input.invisible && !input.spectator && !input.seeFriendlyInvisibles;
    wasFlash = skyFlash() && !hideLightning;
    skyFlashTime = input.lightning ? 1 : 0;  // 엔티티가 2로 설정한 직후 월드가 한 틱을 뺀다.
    hideLightning = input.hideLightningFlashes;
    if (input.endFlashes) tickEnd(input.clock);
}

float Sight::nightScale(const Active& night, float partial) {
    if (!night.present) return 0;
    if (night.duration == -1 || night.duration > 200) return 1;
    return 0.7f + mth::sin((float(night.duration) - partial) * kPi * 0.2f) * 0.3f;
}

}  // namespace mc
