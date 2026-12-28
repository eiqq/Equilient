#include "sound_feed.h"

#include "gen/packet_ids.h"

namespace mc {

bool SoundFeed::handle(int id, Reader r) {
    namespace in = packets::play_in;
    auto event = [&](SoundRequest& s) {  // Holder<SoundEvent>: 번호이거나 이름과 거리째로 온다
        const int n = r.varint();
        if (n > 0) {
            s.id = game.registries.name("minecraft:sound_event", n - 1);
        } else {
            s.id = fullId(r.utf());
            if (r.boolean()) s.fixedRange = r.f32();
        }
        const int source = r.varint();
        if (source < 0 || source > int(SoundSource::UI)) throw ProtocolError("모르는 소리 분류");
        s.source = SoundSource(source);
    };
    SoundRequest s;
    switch (id) {
        case in::SOUND: {
            event(s);
            for (double& v : s.position) v = double(float(r.i32()) / 8.0f);
            s.volume = r.f32(), s.pitch = r.f32(), s.seed = r.i64();
            break;
        }
        case in::SOUND_ENTITY: {
            event(s);
            const int entity = r.varint();
            s.volume = r.f32(), s.pitch = r.f32(), s.seed = r.i64();
            const Entity* e = game.entities.find(entity);
            if (!e) return true;
            s.position = e->pos;
            s.entity = [this, entity, uuid = e->uuid]() -> std::optional<SoundPosition> {
                static const int kSilent = entityField("Entity.DATA_SILENT");
                const Entity* now = game.entities.find(entity);
                if (!now || now->uuid != uuid) return std::nullopt;
                const bool* silent = now->get<bool>(kSilent);
                return silent && *silent ? std::nullopt : std::optional<SoundPosition>(now->pos);
            };
            break;
        }
        case in::STOP_SOUND: {
            const int flags = r.u8();
            std::optional<SoundSource> source;
            if (flags & 1) source = SoundSource(r.varint());
            if (flags & 2) engine.stop(fullId(r.utf()), source);
            else engine.stop({}, source);
            return true;
        }
        default: return false;  // ponytail: 블록·발소리처럼 클라이언트가 스스로 내는 소리는 상호작용과 함께
    }
    engine.play(std::move(s));
    return true;
}

void SoundFeed::listen(const Camera& c) {
    const Float3 f = c.rotation.rotate({0, 0, -1}), u = c.rotation.rotate({0, 1, 0});
    engine.setListener({c.position, {f[0], f[1], f[2]}, {u[0], u[1], u[2]}});
}

}  // namespace mc
