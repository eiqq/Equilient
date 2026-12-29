#include "addons.h"

#include "chat_guest.h"
#include "../entity_motion.h"
#include "../game.h"
#include "../gen/packet_ids.h"
#include "../key_binds.h"
#include "../particles.h"
#include "../scene_look.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace mc::addons {
namespace {
std::set<std::string> chosen;
std::vector<const Addon*>& known() {  // 프로그램이 시작할 때 Listed 들이 채운다
    static std::vector<const Addon*> list;
    return list;
}
}  // namespace

Listed::Listed(const Addon& a) {  // 이름 순. 채우는 차례는 정해져 있지 않다
    auto& list = known();
    list.insert(std::find_if(list.begin(), list.end(), [&](const Addon* b) { return std::strcmp(b->id, a.id) > 0; }), &a);
}

const std::vector<const Addon*>& all() { return known(); }

std::unique_ptr<ChatGuest> chat(const ChatPlace& at) {
    for (const Addon* a : active()) if (a->chat) return a->chat(at);
    return {};
}

std::set<std::string> usual(const std::filesystem::path& home) {
    std::set<std::string> out;
    std::ifstream in(home / "options.txt");
    for (std::string line; std::getline(in, line);)
        for (const Addon* a : all())
            if (const std::size_t n = a->before ? std::strlen(a->before) : 0; n && line.compare(0, n, a->before) == 0 && line.compare(n, 1, "0") != 0) out.insert(a->id);
    return out;
}

void enable(const std::set<std::string>& ids) { chosen = ids; }
bool on(std::string_view id) { return chosen.count(std::string(id)) != 0; }
std::vector<const Addon*> active() {
    std::vector<const Addon*> out;
    for (const Addon* a : all()) if (on(a->id)) out.push_back(a);
    return out;
}

std::unique_ptr<SceneLook> look(RenderContext& gfx) {
    for (const Addon* a : all()) if (a->look && on(a->id)) return a->look(gfx);
    return {};
}

// ---- 본체가 해 주는 일. 애드온을 부른 동안의 접속(now)에 한다 ----
struct Desk {
    static inline Link* now = nullptr;
    struct Turn {
        Link* before;
        explicit Turn(Link* l) : before(std::exchange(now, l)) {}
        ~Turn() { now = before; }
    };
    static Double3 vec(const double v[3]) { return {v[0], v[1], v[2]}; }
    static int particle(const void* wire, size_t size, const double pos[3], const double velocity[3], int force) {
        static Bytes last;  // 도형 하나의 점들은 모두 같은 입자다
        static Particle made;
        ParticleEngine* engine = now->to.particles();
        if (!engine) return 1;
        const auto* bytes = static_cast<const std::uint8_t*>(wire);
        if (last.size() != size || !std::equal(last.begin(), last.end(), bytes) || !size) try {
            Reader r(bytes, size);
            made = readParticle(r, now->to.game.registries), last.assign(bytes, bytes + size);
        } catch (const std::exception&) { return 0; }
        engine->add(made, vec(pos), vec(velocity), force != 0, force != 0);
        return 1;
    }
    static int display(int entity, const void* metadata, size_t size) {
        Game& game = now->to.game;
        if (const Entity* e = game.entities.find(entity); !e || !e->display) return 0;
        Writer w;
        w.varint(entity).raw(metadata, size);
        return game.handle(State::Play, {packets::play_in::SET_ENTITY_DATA, std::move(w.data)}), 1;
    }
    static int where(const std::uint8_t uuid[16], double pos[3]) {
        int found = 0;
        now->to.game.entities.each([&](const Entity& e) { if (std::equal(e.uuid.begin(), e.uuid.end(), uuid)) std::copy(e.pos.begin(), e.pos.end(), pos), found = 1; });
        return found;
    }
    static int block(const char* name) {
        try { return now->to.game.blocks.defaultState(name); } catch (const std::exception&) { return 0; }
    }
    static int serializer(const char* name) {
        const auto& kinds = entitySerializers();
        const auto it = std::find(kinds.begin(), kinds.end(), name);
        return it == kinds.end() ? -1 : int(it - kinds.begin());
    }
    static constexpr Host table{
        [](const char* text) { std::printf("%s\n", text); },
        [](const char* channel, const void* data, size_t size) { now->to.send(Writer().utf(channel).raw(data, size).data); },
        [](const char* name) { return now->to.keys.find(name); }, [](int key) { return int(now->to.keys.isDown(key)); }, []() { return int(now->to.screen()); },
        []() { return now->to.camera(); }, [](int camera) { if (camera >= 0 && camera < 3) now->to.look(camera); },
        [](const char* registry, const char* name) { return now->to.game.registries.id(registry, name); }, block, serializer, display, where, particle,
        [](int steps, double ahead, int most) { now->mount.asked = true, now->lead(steps, ahead, most); }};
};

Link::Link(Bridge b) : to(std::move(b)) {
    const Desk::Turn turn(this);
    for (const Addon* a : active()) if (a->open) open.push_back(a->open(Desk::table));
}

template <class F> void Link::each(F f) {  // 애드온이 던진 것이 접속을 끊지 않게
    const Desk::Turn turn(this);
    for (const auto& s : open) try { f(*s); } catch (const std::exception& e) { std::printf("애드온: %s\n", e.what()); }
}
void Link::event(Event what) {
    if (what != Dimension) mount = {};
    each([&](Session& s) { s.event(what); });
}
void Link::payload(const Bytes& body) {
    if (open.empty()) return;
    Reader r(body);
    const std::string channel = fullId(r.utf());
    const std::size_t n = r.remaining();
    const std::uint8_t* data = r.take(n);
    each([&](Session& s) { s.payload(channel, data, n); });
}
void Link::tick() {
    if (open.empty()) return;
    mount.asked = false;
    each([](Session& s) { s.tick(); });
    if (!mount.asked) release();
}
void Link::frame(double seconds) { each([&](Session& s) { s.frame(seconds); }); }

void Link::lead(int steps, double ahead, int most) {  // GCB-mod 의 MountPrediction
    const auto plus = [](const Double3& a, const Double3& b, double k = 1) { return Double3{a[0] + b[0] * k, a[1] + b[1] * k, a[2] + b[2] * k}; };
    const auto square = [](const Double3& v) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; };
    Game& game = to.game;
    const Entity* me = game.entities.find(game.playerId);
    Entity* v = me && me->vehicle >= 0 ? game.entities.find(me->vehicle) : nullptr;
    if (!v || !motion::isMob(*v) || motion::controlled(*v, game.entities) || v->glide.kind == Glide::Direct) return release();
    Glide& g = v->glide;
    if (mount.id != v->id) release(), mount.asked = true, mount.id = v->id, mount.steps = g.steps;
    g.steps = steps;
    const auto target = [&] { return g.active() ? g.target.pos : v->pos; };
    const auto predict = [&](const Double3& way, double k) {
        const Double3 next = plus(target(), way, k);
        const bool free = motion::noCollision(*v, game.entities.context, next);
        if (g.active()) {  // InterpolationHandler.applyPredictedMovement
            if (free) {
                g.target.pos = next, g.last.pos = plus(g.last.pos, way, k);
                for (Glide::Step& s : g.path) s.pos = plus(s.pos, way, k);
            }
            g.previous.pos = plus(g.previous.pos, way, k);
        } else if (free) v->pos = next;
    };
    const Double3 at = target(), way = v->motion;
    const bool moving = square(way) > 1.0e-8;
    if (!mount.known || square(plus(at, mount.expected, -1)) > 1.0e-8) {
        mount.ahead = 0;
        if (moving && ahead > 0) predict(way, ahead);
    } else if (moving && mount.ahead < most) predict(way, 1), mount.ahead++;
    mount.expected = target(), mount.known = true;
}

void Link::release() {
    if (Entity* old = mount.id >= 0 ? to.game.entities.find(mount.id) : nullptr) old->glide.steps = mount.steps;
    mount = {};
}

}  // namespace mc::addons
