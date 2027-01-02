#include "addons.h"
#include "../log.h"

#include "chat_guest.h"
#include "../screen.h"
#include "../entity_motion.h"
#include "../game.h"
#include "../gen/packet_ids.h"
#include "../instances.h"
#include "../key_binds.h"
#include "../particles.h"
#include "../scene_look.h"
#include "../version.h"
#include "../widgets.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace mc::addons {
namespace {
std::set<std::string> chosen;
std::vector<std::shared_ptr<const Package>> loaded;  // 켠 패키지. 키와 설정이 그 글을 가리키니 프로그램이 끝날 때까지 둔다
std::vector<const Loader*>& loaders() {
    static std::vector<const Loader*> list;
    return list;
}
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

bool basic(const Addon& a) { return std::strcmp(a.id, "shaders") != 0; }
static std::filesystem::path seat(const std::string& id) { return shelf / (id + ".eqa"); }
bool shelved(const Addon& a) {
    std::error_code none;
    return !basic(a) || shelf.empty() || std::filesystem::exists(seat(a.id), none);
}
void stock(bool on) {
    std::error_code none;
    if (on) std::filesystem::create_directories(shelf, none);
    const auto place = [&](const char* id, const char* note) {
        if (!on) std::filesystem::remove(seat(id), none);
        else if (!std::filesystem::exists(seat(id), none)) std::ofstream(seat(id)) << note << "\nDelete this file to remove the add-on from every instance.\n";
    };
    for (const Addon* a : all()) if (basic(*a)) place(a->id, "This add-on is part of Equilient.");
    place(kChrono, "The launcher replaces this file with ChronoBreak from github.com/eiqq/ChronoBreak.");
    if (!on) std::filesystem::remove(shelf, none);  // 비었을 때만 지워진다
}
std::vector<std::shared_ptr<const Package>> shared(const std::string& version) {
    auto out = packages(shelf, version);
    out.erase(std::remove_if(out.begin(), out.end(), [](const auto& p) { return p->file != std::string(kChrono) + ".eqa"; }), out.end());  // 이 폴더는 우리 것만 본다
    return out;
}

Loader::Loader(Read r, Again a) : read(r), again(a) { loaders().push_back(this); }

// 의존 순서로 만든 다음, 사건은 id 순서로 보낸다.
template<class T, class F> static std::vector<std::unique_ptr<T>> ordered(F attach) {
    std::vector<std::pair<std::string_view,std::unique_ptr<T>>> ready;
    for (const auto* a : active()) if (auto part = attach(a)) ready.emplace_back(a->id,std::move(part));
    std::stable_sort(ready.begin(),ready.end(),[](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::unique_ptr<T>> out;
    for (auto& entry : ready) out.push_back(std::move(entry.second));
    return out;
}
std::vector<std::unique_ptr<ChatGuest>> chat(const ChatPlace& at) {
    at.ui.clientCommands.clear();
    return ordered<ChatGuest>([&](const Addon* a) {
        for (const auto& s : a->settings) if (s.open && s.command)
            at.ui.clientCommands[s.command] = [ui = &at.ui, home = at.home, action = s.open] { action(*ui, home, {}, nullptr); };
        return a->chat ? a->chat(at) : nullptr;
    });
}

std::set<std::string> usual(const std::filesystem::path& home) {
    std::set<std::string> out;
    std::ifstream in(home / "options.txt");
    for (std::string line; std::getline(in, line);)
        for (const Addon* a : all())
            if (const std::size_t n = a->before ? std::strlen(a->before) : 0; n && line.compare(0, n, a->before) == 0 && line.compare(n, 1, "0") != 0) out.insert(a->id);
    return out;
}

void enable(const std::set<std::string>& ids) {
    chosen = ids;
    for (const Addon* a : all()) if (a->without.count(MC_NAME) || !shelved(*a)) chosen.erase(a->id);
}
bool on(std::string_view id) { return chosen.count(std::string(id)) != 0; }
std::vector<const Addon*> active() {
    std::vector<const Addon*> out;
    for (const Addon* a : all()) if (on(a->id)) out.push_back(a);
    for (const auto& p : loaded) out.push_back(&p->addon);
    return out;
}

std::unique_ptr<SceneSource> look(RenderContext& gfx) {
    for (const Addon* a : all()) if (a->look && on(a->id)) return a->look(gfx);
    return {};
}

std::vector<std::shared_ptr<const Package>> packages(const std::filesystem::path& folder, const std::string& version, const std::set<std::string>& off) {
    std::vector<std::shared_ptr<const Package>> out;
    std::map<std::string, Package*> byId;
    std::error_code none;
    if (loaders().empty() || !std::filesystem::is_directory(folder, none)) return out;
    std::set<std::string> taken;
    for (const Addon* a : all()) taken.insert(a->id);
    for (const Loader* l : loaders())
        for (auto& p : l->read(folder, version)) {
            if (p->problem.empty() && !taken.insert(p->addon.id).second) p->problem = phrase("addon.json: another add-on already uses the id ", "addon.json: 다른 애드온이 이미 쓰는 id입니다: ") + std::string(p->addon.id);
            if (p->problem.empty()) byId.emplace(p->addon.id, p.get());
            out.push_back(std::move(p));
        }
    std::set<Package*> done;
    std::vector<Package*> path;
    std::function<bool(Package&)> check = [&](Package& p) {
        if (!p.problem.empty() || done.count(&p)) return p.problem.empty();
        const auto cycle = std::find(path.begin(), path.end(), &p);
        if (cycle != path.end()) {
            for (auto i = cycle; i != path.end(); ++i)
                (*i)->problem = phrase("addon.json: circular needs: ", "addon.json: 서로 필요로 합니다: ") + std::string(p.addon.id);
            return false;
        }
        path.push_back(&p);
        for (const auto& id : p.needs) {
            const auto it = byId.find(id);
            if (it != byId.end() && !off.count(id) && check(*it->second)) continue;
            if (p.problem.empty()) p.problem = phrase("addon.json: needs ", "addon.json: 필요한 애드온 ") + id +
                (off.count(id) ? phrase(" (switched off)", " (꺼짐)") : it == byId.end() ? phrase(" (missing)", " (없음)") : phrase(" (cannot be used)", " (쓸 수 없음)"));
            break;
        }
        path.pop_back(), done.insert(&p);
        return p.problem.empty();
    };
    for (const auto& pair : byId) check(*pair.second);
    return out;
}

void load(const std::filesystem::path& folder, const std::set<std::string>& off) {
    std::map<std::string, std::shared_ptr<const Package>> ready;
    std::set<std::string> own;
    for (auto& p : packages(folder, MC_NAME, off)) {
        own.insert(p->addon.id);
        if (!p->problem.empty()) logWarn("Add-on %s could not be read: %s", p->file.c_str(), p->problem.c_str());
        else if (!off.count(p->addon.id)) ready.emplace(p->addon.id, p);
    }
    for (auto& p : shared(MC_NAME)) if (p->problem.empty() && on(p->addon.id) && !own.count(p->addon.id)) ready.emplace(p->addon.id, p);  // 인스턴스에 손수 넣은 같은 것이 있으면 그것만 본다
    std::set<std::string> done;
    std::function<void(const Package&)> start = [&](const Package& p) {
        if (!done.insert(p.addon.id).second) return;
        for (const auto& id : p.needs) start(*ready.at(id));
        if (p.enable) p.enable();
        logInfo("Add-on %s %s (%s)", p.addon.id, p.version.c_str(), p.file.c_str());
        loaded.push_back(ready.at(p.addon.id));
    };
    for (const auto& pair : ready) start(*pair.second);
}

void appendResources(std::vector<std::shared_ptr<Pack>>& packs, bool top) {
    std::map<std::string, const Package*> order;
    for (const auto& p : loaded) if (p->resources && p->top == top) order.emplace(p->addon.id, p.get());
    for (const auto& [id, p] : order) try {
        packs.push_back(p->resources());
    } catch (const std::exception& e) {
        logWarn("Resources of add-on %s: %s", id.c_str(), e.what());
    }
}

bool adopt(const std::filesystem::path& from, const std::filesystem::path& folder) {
    namespace fs = std::filesystem;
    constexpr std::uintmax_t kMost = 64u << 20;
    std::error_code none;
    const bool whole = fs::is_directory(from, none);
    if (whole ? !fs::exists(from / "addon.json", none) : _wcsicmp(from.extension().c_str(), L".eqa") != 0) return false;
    if (const fs::path name = from.filename(); name.empty() || name == "." || name == "..") return false;  // 아래의 next 가 폴더의 부모가 되어 통째로 지워진다
    const fs::path to = folder / from.filename(), next = folder / (L"." + from.filename().wstring());  // 점으로 시작하는 것은 읽는 쪽이 건너뛴다
    if (fs::equivalent(from, to, none)) return true;  // 그 폴더에 있던 것을 끌어다 놓았다
    std::uintmax_t size = whole ? 0 : fs::file_size(from, none);
    bool linked = false;  // 정션과 심볼릭 링크. 베끼는 쪽은 따라가서 꾸러미 밖의 폴더를 통째로 가져온다
    if (whole) for (const auto& f : fs::recursive_directory_iterator(from, none)) {
        const fs::file_type type = f.symlink_status(none).type();
        linked = type == fs::file_type::symlink || type == fs::file_type::junction;
        if (linked || (f.is_regular_file(none) && (size += f.file_size(none)) > kMost)) break;
    }
    if (linked) throw std::runtime_error(phrase("That add-on contains a link to another folder.", "애드온 안에 다른 폴더로 가는 링크가 있습니다."));
    if (size > kMost) throw std::runtime_error(phrase("That add-on is larger than 64 MB.", "애드온이 64 MB보다 큽니다."));
    try {
        fs::create_directories(folder);
        fs::remove_all(next);
        fs::copy(from, next, fs::copy_options::recursive);  // 다 베낀 다음에 바꿔 놓는다. 같은 이름의 것만 바뀐다
        if (fs::is_directory(to) && !Instances::recycle(to)) throw std::runtime_error("recycle");  // 사람이 고치던 폴더일 수 있다
        if (whole) fs::remove(to);  // 파일은 옮기면서 덮는다. 먼저 지우면 못 옮겼을 때 둘 다 없다
        fs::rename(next, to);
    } catch (const std::exception&) {
        fs::remove_all(next, none);
        throw std::runtime_error(phrase("Could not copy the add-on: ", "애드온을 복사하지 못했습니다: ") + from.filename().u8string());
    }
    return true;
}

void reload() {
    for (const Loader* l : loaders()) l->again();
}

// ---- 본체가 해 주는 일. 애드온을 부른 동안의 접속(now)에 한다 ----
std::optional<double> Reconnect::delay() const {
    std::optional<double> seconds;
    if (barred && !home() && !back()) return seconds;
    for (const auto& wait : waits) if (auto live = wait.lock()) seconds = std::max(seconds.value_or(0), *live);
    return seconds;
}

// 다시 이어도 소용없는 까닭. 서버가 제 말로 적은 것은 애드온이 info.reason 으로 가린다
constexpr std::string_view kBarred[] = {"multiplayer.disconnect.banned", "multiplayer.disconnect.ip_banned", "multiplayer.disconnect.not_whitelisted"};  // 그 서버만의 일이다
constexpr std::string_view kNowhere[] = {"disconnect.loginFailedInfo", "multiplayer.disconnect.duplicate_login", "multiplayer.disconnect.name_taken", "multiplayer.disconnect.unverified_username"};
template <class Keys> static bool says(const Component& c, const Keys& keys) {
    if (c.type == Component::Translate) for (const auto key : keys) if (c.text.compare(0, key.size(), key) == 0) return true;
    const auto part = [&](const Component& p) { return says(p, keys); };
    return std::any_of(c.with.begin(), c.with.end(), part) || std::any_of(c.extra.begin(), c.extra.end(), part);
}

std::string plain(const Component& text, const Language* language) {
    static const Language none;
    std::u16string line;
    for (const auto& part : flatten(text, language ? *language : none)) line += part.text;
    std::size_t n = 0;
    for (std::size_t i = 0; i < line.size(); ++i) {
        if (line[i] == 0xa7 && i + 1 < line.size()) ++i;
        else line[n++] = line[i];
    }
    return widgets::utf8(std::u16string_view(line).substr(0, n));
}

Reconnect depart(Departure info, const Component& reason, const Language* language, bool denied) {
    if (!Controls::leaving) return {};
    info.reason = plain(reason, language);
    Reconnect retry;
    Controls::leaving(info, retry);
    if (retry.waits.empty() || denied || info.kind == Departure::Left || info.kind == Departure::Transfer || says(reason, kNowhere)) return {};
    retry.barred = says(reason, kBarred);
    return retry;
}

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
        Controls::Action action;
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
        [](const char* text) { logInfo("%s", text); },
        [](const char* channel, const void* data, size_t size) { now->to.send(Writer().utf(channel).raw(data, size).data); },
        [](const char* name) { return now->to.keys.find(name); }, [](int key) { return int(now->to.keys.isDown(key)); }, []() { return int(now->to.screen()); },
        []() { return now->to.camera(); }, [](int camera) { if (camera >= 0 && camera < 3) now->to.look(camera); },
        [](const char* registry, const char* name) { return now->to.game.registries.id(registry, name); }, block, serializer, display, where, particle, []() { return now->to.particles(); },
        [](int steps, double ahead, int most) { now->mount.asked = true, now->lead(steps, ahead, most); },
        []() { Game& game = now->to.game; if (Entity* me = game.entities.find(game.playerId)) me->info.reset(), game.playersRevision++; }};
};

Link::Link(Bridge b) : to(std::move(b)) {
    const Desk::Turn turn(this);
    open = ordered<Session>([](const Addon* a) { return a->open ? a->open(Desk::table) : nullptr; });
}

template <class F> void Link::each(F f) {  // 애드온이 던진 것이 접속을 끊지 않게
    const Desk::Turn turn(this);
    for (const auto& s : open) try { f(*s); } catch (const std::exception& e) { logError("Error in an add-on: %s", e.what()); }
}
void Link::event(Event what) {
    if (what == Leave && Controls::leaving) depart({}, {}, nullptr);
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
void Link::away(bool on) {
    if (on && Controls::leaving) depart({Departure::Tab}, {}, nullptr);
    if (on) release();
    each([&](Session& s) { s.away(on); });
}

void Link::lead(int steps, double ahead, int most) {  // GCB-mod 의 MountPrediction
    const auto plus = [](const Double3& a, const Double3& b, double k = 1) { return Double3{a[0] + b[0] * k, a[1] + b[1] * k, a[2] + b[2] * k}; };
    const auto square = [](const Double3& v) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; };
    Game& game = to.game;
    const Entity* me = game.entities.find(game.playerId);
    Entity* v = me && me->rides() ? game.entities.find(me->vehicle) : nullptr;
    if (!v || !motion::isMob(*v) || motion::controlled(*v, game.entities) || v->glide.kind == Glide::Direct) return release();
    Glide& g = v->glide;
    if (mount.life != v->life) release(), mount.asked = true, mount.id = v->id, mount.life = v->life, mount.steps = g.steps;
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
    if (Entity* old = to.game.entities.find(mount.id); old && old->life == mount.life) old->glide.steps = mount.steps;
    mount = {};
}

}  // namespace mc::addons
