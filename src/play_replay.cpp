// 다시 보기: 서버 대신 녹화(replay.h)를 넣어 돌리는 접속. 아무것도 내보내지 않고 디스크에 적지 않는다
//   두 시계: 세계의 틱은 녹화의 시계(watch)로, 화면과 애드온의 틱은 실제 초당 20번(watchTick)으로 돈다. 멈춰 두어도 카메라와 화면은 움직인다
//   뒤로 가기는 처음부터 다시다. 서버가 다시 설정하러 보낸 것과 같은 길(START_CONFIGURATION)로 세계를 비운다
#include "play.h"

#include "gen/packet_ids.h"
#include "log.h"
#include "profile.h"
#include "replay.h"
#include "server_packs.h"
#include "words.h"

namespace mc {
namespace {

namespace config = packets::configuration_in;
namespace in_ = packets::play_in;
struct Hush {  // 건너뛰는 동안 지나가는 말과 제목을 애드온에 하나하나 들려주지 않는다
    int filters = std::exchange(addons::Controls::filters, 0);
    decltype(addons::Controls::title) title = std::exchange(addons::Controls::title, nullptr);
    ~Hush() { addons::Controls::filters = filters, addons::Controls::title = title; }
};
}  // namespace

bool Play::arrived() const { return joined() && (!view.game.replaying || (replay && !replay->rushing && packs && stock().settled())); }

void Play::watch() {
    PROFILE("다시 보기");
    if (!replay) {  // 차례표가 없는 파일은 통째로 훑는다. 게임은 기다리지 않는다
        if (!opening.valid()) opening = background([at = target.replay] { return std::make_unique<Replay>(at); });
        if (opening.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        replay = opening.get();
    }
    Replay& r = *replay;
    const double start = r.head().startMs, before = r.clock;
    const std::int64_t now = view.shell.millis();
    const bool lobby = stage && stage != &view.ui;  // 팩을 읽는 동안에는 켠 때에서 기다린다
    const bool built = std::exchange(r.scene, view.scene.get()) != view.scene.get();
    const bool unseen = view.scene && !view.reel->seen;  // 창을 내려 둔 채로 열었다. 처음 그린 때부터 흐른다
    if (reel.film && reel.film->cancel) reel.film->frame = nullptr, reel.film.reset();
    if (reel.film && reel.film->at) {  // 뒤로 가거나 멀리 뛰는 것은 s:time 과 같은 길로. 앞에 시킨 것이 남아 있어도 이 장의 시각이 먼저다
        const double aim = std::min(start + *reel.film->at * 1000, r.end()), leap = aim - r.clock;  // 깨진 녹화는 도중에 짧아진다
        if (reel.goal || leap < -.5 || leap >= 2000) reel.goal = reel.film->there ? std::nullopt : std::optional((aim - start) / 1000);
        else if (leap <= 1e-6) reel.film->there = true;
    }
    const double passed = r.looked < 0 || built || unseen ? 0 : double(std::clamp<std::int64_t>(now - r.looked, 0, 250));  // 오래 멈칫해도 그만큼 건너뛰지 않는다
    r.looked = now;
    if (reel.goal && !r.rushing && std::abs(start + *reel.goal * 1000 - r.clock) < .01) reel.goal.reset();  // 이미 거기다
    bool there = false;
    if (reel.goal) {
        const double to = std::clamp(start + *reel.goal * 1000, start, r.end());
        if (!std::exchange(r.rushing, true) && view.scene) view.scene->sound.stop(), view.scene->particles.clear();
        if (to < r.ticked || (to <= start && r.past)) rewind();
        const Hush hush;
        there = roll(to);
        r.clock = there ? std::max(std::min(to, r.end()), r.ticked) : r.ticked;
        if (there && joined()) {
            reel.goal.reset(), r.rushing = false, r.drawn = nullptr, extensions->event(addons::Skip);
            if (reel.film) reel.film->there = true;
        }
    } else if (!behind && !lobby && (reel.film ? reel.film->at && !reel.film->there : reel.speed > 0)) {  // 뒤에 있는 탭은 기다린다
        const double to = reel.film && reel.film->at ? std::clamp(start + *reel.film->at * 1000, r.clock, std::max(r.clock, r.end())) : std::min(r.clock + passed * reel.speed, r.end());
        there = roll(to);
        if (reel.film) reel.film->there = there;
        r.clock = std::max(there ? std::min(to, r.end()) : before, r.ticked);  // 이 빠르기를 따라가지 못하면 돈 데까지다
    }
    if (there && !r.started) Replay::unreadable();  // 켠 때까지 가지 못하고 끝났다
    if (there && !joined()) {  // 세계 없이 끝났다: 앞에서부터 깨졌거나, 서버를 옮기는 도중에 녹화가 끝났다. 옮기기 앞이 끝이다
        if (r.left - 1 <= start) Replay::unreadable();
        r.cut(r.left - 1), reel.goal = (r.end() - start) / 1000;
    }
    if (joined() && !r.rushing) {
        const std::string& where = view.game.world.dimension().name;
        if (!r.dimension.empty() && r.dimension != where) view.debug.clearMarkers(), extensions->event(addons::Dimension);
        else if (r.rewound) extensions->event(addons::Rewind);
        r.dimension = where, r.rewound = false;
    }
    if (joined() && (!r.rushing || !view.scene)) wearPacks();
    const double length = view.game.sight.timing.length();
    view.reel->partial = r.clock >= r.end() ? 1 : float(std::clamp((r.clock - r.ticked) / length, 0., 1.));  // 끝에서는 마지막 자리에 선다
    view.reel->passed = float(std::clamp(view.reel->passed + (r.clock - before) / length, 0., 10.));  // 창을 내려 그리지 않는 동안에는 쌓기만 한다
    reel.time = std::max(0., (r.clock - start) / 1000), reel.length = (r.end() - start) / 1000;
}

bool Play::roll(double until) {
    Replay& r = *replay;
    const auto begun = std::chrono::steady_clock::now();
    const auto left = [&] { return Replay::slice - std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count(); };
    for (;;) {
        if (!r.await(left())) return false;
        const Captured* c = r.here();
        if (!c) return true;
        const bool tick = c->state == State::Tick, start = c->state == State::Own && c->packet.id == Own::Start;
        const double due = tick ? r.due(*c, view.game.sight.timing.length()) : 0;
        if (tick && r.started && due > until && joined()) return true;  // 세계가 없는 채로 멈추지 않는다
        r.past |= r.started, r.pop();
        if (tick) r.ticked = due, step(Reader(c->packet.body).take(5)[4] != 0);
        else feed(*c);  // 넣는 동안에도 살아 있다. 다음 await 까지다
        view.stale = true;
        if (start && until <= r.head().startMs && joined()) return true;
        if (joined() && view.scene && !r.rushing && registries != view.game.registryEpoch) return false;  // 장면부터 새로 짓는다 (frame)
        if (left() <= 0) return false;
    }
}

void Play::feed(const Captured& c) {
    Replay& r = *replay;
    const Packet& p = c.packet;
    const bool setup = c.state == State::Configuration;
    if (c.state == State::Own) {
        Reader own(p.body);
        if (p.id == Own::Me) view.game.myUuid = own.uuid(), view.game.myName = own.utf();
        else if (p.id == Own::Act) act(own);
        else if (p.id == Own::Start) stand();
        else if (p.id == Own::Pack) {
            const Uuid id = own.uuid();
            for (auto& one : r.packs) if (one.id == id) one.hash = RecordingHead::hash(own.utf(40));
        } else dress(c);
        return;
    }
    if (!Recording::keeps(c.state, p.id)) return;
    if (p.id == (setup ? int(config::RESOURCE_PACK_PUSH) : int(in_::RESOURCE_PACK_PUSH))) {
        Session::PackPush pack = menus::readPack(Reader(p.body)).pack;
        pack.hash.clear();  // 다 받은 때부터 쓴다 (Own::Pack)
        r.packs.erase(std::remove_if(r.packs.begin(), r.packs.end(), [&](const auto& one) { return one.id == pack.id; }), r.packs.end());
        return r.packs.push_back(pack);
    }
    if (p.id == (setup ? int(config::RESOURCE_PACK_POP) : int(in_::RESOURCE_PACK_POP))) {
        Reader body(p.body);
        const auto which = body.boolean() ? std::optional<Uuid>(body.uuid()) : std::nullopt;
        return void(r.packs.erase(std::remove_if(r.packs.begin(), r.packs.end(), [&](const auto& one) { return !which || one.id == *which; }), r.packs.end()));
    }
    if (setup && r.skipping) {
        if (p.id == config::FINISH_CONFIGURATION) r.skipping = false, session->state = State::Play;
        return;
    }
    if (!setup) switch (p.id) {
        case in_::START_CONFIGURATION: r.simple = false, r.rewound = true, r.left = r.ticked; return clear();  // 세계가 바뀌었다. 애드온에는 되감은 것과 같다
        case in_::UPDATE_TAGS: r.simple = false; break;
        case in_::OPEN_SCREEN: case in_::MOUNT_SCREEN_OPEN: case in_::PLAYER_COMBAT_KILL: return;  // 녹화한 사람의 화면
        case in_::GAME_EVENT: if (const int event = Reader(p.body).u8(); event == packet::GameEvent::WinGame || event == packet::GameEvent::Demo) return; break;
        default: break;
    }
    session->feed(p);
}

void Play::act(Reader r) {  // Recording::event 의 차례
    InteractionEvent e{InteractionEvent::Kind(r.varint())};
    e.pos.x = r.i32(), e.pos.y = r.i32(), e.pos.z = r.i32();
    e.state = r.varint(), e.face = r.varint(), e.hand = r.varint(), e.stage = r.varint(), e.animation = r.utf(), e.duration = r.varint(), e.entity = r.varint();
    e.use = InteractionEvent::Use(r.varint()), e.sound = r.varint(), e.strength = r.f32();
    if (e.face < -1 || e.face > 5 || e.hand < 0 || e.hand > 1 || e.stage < -1 || e.stage > 10) throw ProtocolError("녹화의 동작이 이상함");  // 남이 준 파일일 수 있다
    Nbt rule;
    if (const std::size_t n = r.remaining()) {
        const std::uint8_t* text = r.take(n);
        rule = parseSnbt({reinterpret_cast<const char*>(text), n}), e.transform = &rule;
    }
    Game& game = view.game;
    if (e.kind == InteractionEvent::Crack) game.destroyProgress(game.playerId, e.pos, e.stage);
    if (Entity* me = game.entities.find(game.playerId); me && e.kind == InteractionEvent::Swing) me->startSwing(e.hand != 0, e.animation, e.duration);
    if (!view.scene || replay->rushing) return;
    if (view.scene->self) view.scene->self->event(e);
    if (view.scene->effects && e.kind != InteractionEvent::Riptide) view.scene->effects->interaction(e);
}

void Play::dress(const Captured& c) {  // 적힌 몸이나 가방의 한 칸
    Reader own(c.packet.body);
    if (c.packet.id == Own::Body) return void(replay->body = RecordedBody::read(own));
    if (c.packet.id != Own::Item) return;
    Inventory& bag = view.play.inventory;
    const int slot = own.u8();
    const std::size_t n = own.remaining();
    const std::string text(reinterpret_cast<const char*>(own.take(n)), n);
    const ItemStack stack = text == "{}" ? ItemStack() : itemFromNbt(parseSnbt(text));
    if (!Inventory::same(bag.item(slot), stack)) bag.item(slot) = stack;
}

void Play::stand() {  // 녹화를 켠 때의 자리에 바로 선다. 여기서부터 보인다
    Replay& r = *replay;
    r.started = true;
    Entity* me = view.game.entities.find(view.game.playerId);
    if (!r.body || !me) return;
    view.play.mirror(*r.body), control.moved = nullptr, control.mirror(*r.body), view.game.playerPhysics = &control.body();
    view.game.settleEyes();
    view.eyes.tick(view.game, &control.body(), true);
    me->old = me->pos, me->oldYRot = me->yRot, me->oldXRot = me->xRot, me->oldHeadYRot = me->headYRot;
}

void Play::step(bool loaded) {  // Play::tick 에서 조작을 뺀 것
    Replay& r = *replay;
    for (const Captured* c = r.here(); c && c->state == State::Own && (c->packet.id == Own::Body || c->packet.id == Own::Item); r.pop(), c = r.here()) dress(*c);  // 이 틱을 끝낸 몸과 가방이 바로 뒤에 있다
    if (!loaded) r.body.reset();  // 불러오는 동안에는 서버가 놓은 자리에 있다
    if (!joined()) return;
    Game& game = view.game;
    const Options& o = view.shell.options;
    const bool here = view.scene && !r.rushing;
    Effects* effects = here ? view.scene->effects.get() : nullptr;
    game.entities.context.keys = std::uint8_t(r.body ? r.body->keys : 0), game.entities.context.rotateWithMinecart = o.rotateWithMinecart;
    game.fovEffectScale = o.fovEffectScale, game.firstPerson = view.eyes.firstPerson(game);
    const bool dug = view.play.destroying();
    if (r.body) view.play.mirror(*r.body);
    if (dug && !view.play.destroying()) game.destroyProgress(game.playerId, {}, -1);  // 그만둔 것은 따로 적히지 않는다
    if (loaded) view.play.inventory.tick();
    game.drawingBow = view.play.usingItem() && view.play.activeItem().item == "minecraft:bow" ? view.play.useDuration() - view.play.useRemaining() : 0;
    game.ready = r.body.has_value();  // 녹화를 켜기 전에는 내 몸이 적혀 있지 않다
    view.eyes.tick(game, &control.body());
    ticking = true;
    game.tick();
    ticking = false;
    if (r.body) {
        Sight::PlayerInput seen;
        seen.inPortal = effects && effects->inPortal(), seen.hideLightningFlashes = o.hideLightningFlash;
        if (Entity* me = game.entities.find(game.playerId); me && !me->removed) {
            seen.random = &me->random, seen.portalProcessed = true;
            game.sight.player.updatePortal(seen);
            if (effects && game.sight.player.trigger) effects->triggerPortal(game.sight.player.portalPitch);
            if (game.running()) game.world.tickPistons();  // 내 몸이 있으면 Game::tick 이 하지 않는다
        }
        control.moved = [this, effects](const PlayerPhysics& p) { view.eyes.moved(p); if (effects) effects->playerTick(p); };
        control.mirror(*r.body);
        game.playerPhysics = &control.body();
        game.see(seen);
    }
    secure->onlyShowSecureChat = false, secure->receivePlayers = o.chatVisibility == 0, secure->receiveSystem = o.chatVisibility != 2;
    chatTick++, secure->tick(chatTime());
    if (r.rushing) view.hud.tick();
    else view.tick(WorldView::OfWorld);
}

void Play::clear() {  // 화면과 애드온은 그대로 두고 세계만 비운다. 나머지는 곧 오는 LOGIN 이 비운다
    static const Packet p{in_::START_CONFIGURATION, {}};
    static const Language none;
    if (view.scene) view.scene->sound.stop();
    secure->receive(p.id, Reader(p.body), none, chatTime());
    view.game.handle(State::Play, p);
    session->state = State::Configuration;
}

void Play::rewind() {
    Replay& r = *replay;
    clear();
    view.game.registries.dropPending();
    r.skipping = std::exchange(r.simple, true);
    r.rewind(), r.body.reset(), r.packs.clear(), r.rewound = true;
    view.hud.hud.clearChat(), view.game.clocks = {};  // 시각은 서버가 알려 줄 때까지 뒤의 것이 남아 있다
}

void Play::wearPacks() {  // 받아 둔 것만 건다. 없는 것은 내려받지 않고 알린다
    Replay& r = *replay;
    std::vector<Session::PackPush> want;
    for (const auto& pack : r.packs) if (!pack.hash.empty()) want.push_back(pack);
    // 달라진 데부터 다시 쌓는다: 뒤의 것이 앞의 것을 덮으니 차례도 같아야 한다
    const auto [old, next] = std::mismatch(r.given.begin(), r.given.end(), want.begin(), want.end(), [](const auto& a, const auto& b) { return a.id == b.id && a.hash == b.hash; });
    for (auto it = old; it != r.given.end(); ++it) stock().pop(it->id);
    for (auto it = next; it != want.end(); ++it) {
        std::error_code none;
        if (std::filesystem::is_regular_file(ServerPacks::place(view.shell.home, it->id, it->hash), none)) stock().push(*it);
        else missing(it->hash);
    }
    r.given = std::move(want);
}

void Play::missing(const std::string& hash) {  // 없거나 못 쓰는 팩. 하나에 한 번만 알린다
    if (replay->missed.insert(hash).second)
        view.hud.hud.addChat(Component::literal(phrase("This recording used a resource pack of the server that is no longer on this PC: ", "이 녹화가 쓰던 서버의 리소스팩이 이 PC 에 없습니다: ") + hash));
}

void Play::watchTick() {
    if (!joined() || !replay) return view.ui.tick();
    Replay& r = *replay;
    InteractionInput none;
    if (!view.ui.now() && !view.ui.overlay) keybinds(none);
    if (view.scene && !r.rushing && registries == view.game.registryEpoch) {
        if (std::exchange(r.drawn, view.scene.get()) != view.scene.get()) r.hushed = false, view.tick(WorldView::OfScene);  // HUD 의 틱은 옮기는 동안 돌았다
        SoundEngine& sound = view.scene->sound;
        const bool still = reel.speed <= 0 || r.clock >= r.end();
        if (std::exchange(r.hushed, still) != still) still ? sound.pauseAllExcept({SoundSource::MUSIC, SoundSource::UI}) : sound.resume();
        if (still) sound.tick(true);
    }
    view.tick(WorldView::OfScreens);
    if (!view.reel->veiled) extensions->tick();
}

}  // namespace mc
