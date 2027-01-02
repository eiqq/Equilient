#include "play.h"
#include "log.h"

#include "account.h"
#include "ambience.h"
#include "container_screen.h"
#include "edit_screens.h"
#include "gen/packet_ids.h"
#include "http.h"
#include "item_tooltip.h"
#include "option_screens.h"
#include "profile.h"
#include "recipe_book.h"
#include "recording.h"
#include "replay.h"
#include "server_packs.h"
#include "server_ping.h"
#include "view_clock.h"
#include "world_options.h"

#include <fstream>

namespace mc {
namespace {

namespace in_ = packets::play_in;
namespace out_ = packets::play_out;
namespace config = packets::configuration_in;
namespace config_out = packets::configuration_out;

namespace fs = std::filesystem;

}  // namespace
namespace {

Component tr(const char* key) { return Component::translatable(key); }

int playerScore(const Game& game) {
    const auto* me = game.entities.find(game.playerId);
    const auto* score = me ? me->get<int>(entityField("Player.DATA_SCORE_ID")) : nullptr;
    return score ? *score : 0;
}

struct Keys {  // options.keys 의 번호. 이름은 한 번만 찾는다
    int attack, use, pick, forward, back, left, right, jump, sneak, sprint, drop, inventory, chat, command, social, toggleGui, perspective, shaders, swap, save, load, advancements, quick, spectator, zoom, hotbar[9];
    explicit Keys(const KeyBinds& k) {
        const std::pair<int*, const char*> all[] = {{&attack, "attack"}, {&use, "use"}, {&pick, "pickItem"}, {&forward, "forward"}, {&back, "back"}, {&left, "left"}, {&right, "right"}, {&jump, "jump"}, {&sneak, "sneak"},
            {&sprint, "sprint"}, {&drop, "drop"}, {&inventory, "inventory"}, {&chat, "chat"}, {&command, "command"}, {&social, MC >= 260400 ? "otherPlayers" : "socialInteractions"}, {&toggleGui, "toggleGui"}, {&perspective, "togglePerspective"}, {&shaders, "toggleSpectatorShaderEffects"}, {&swap, "swapOffhand"},
            {&save, "saveToolbarActivator"}, {&load, "loadToolbarActivator"}, {&advancements, "advancements"}, {&quick, "quickActions"}, {&spectator, "spectatorHotbar"}};
        for (const auto& [to, name] : all) *to = k.find(std::string("key.") + name);
        for (int i = 0; i < 9; i++) hotbar[i] = k.find("key.hotbar." + std::to_string(i + 1));
        zoom = k.find("key.equilient.zoom");
    }
};

const Keys& keysOf(const KeyBinds& k) {
    static const Keys keys(k);
    return keys;
}

bool ends(const std::string& s, std::string_view tail) { return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0; }

bool ownInventory(const std::string& type) {  // HasCustomInventoryScreen: 탄 채로 가방을 열면 서버가 그쪽 창을 연다
    return ends(type, "_chest_boat") || ends(type, "_chest_raft") || ends(type, "horse") || ends(type, "llama") || ends(type, "nautilus") || ends(type, ":donkey") || ends(type, ":mule") || ends(type, ":camel") || ends(type, ":camel_husk");
}

#if MC >= 260400
std::function<void(const Component&)> systemChat(WorldView& view) {  // ChatComponent.addClientSystemMessage
    return [&view](const Component& c) { view.hud.hud.addChat(c); };
}
#endif

}  // namespace

namespace {

const std::vector<Bytes>* knownKeys = nullptr;  // 이미 받아 둔 것
const std::vector<Bytes>& mojangKeys(bool ask) {  // 남의 채팅 열쇠를 확인할 모장의 공개 키. 정품 계정일 때만 한 번 묻는다
    static const std::vector<Bytes> none;
    if (!ask) return none;
    static const std::vector<Bytes> keys = [] {
        try {
            return account::certificateKeys(account::send);
        } catch (const std::exception&) {
            return std::vector<Bytes>{};
        }
    }();
    knownKeys = &keys;
    return keys;
}

}  // namespace

class Play::Packs : public ServerPacks {
public:
    Packs(Session& s, WorldView& view, ToastManager* const& board)
        : ServerPacks([this, &s, &view](const Uuid& id, Session::PackReply r) {
              s.replyPack(id, r);
              if (const auto& recording = view.ui.host.recording; recording && r == Session::Loaded) recording->stored(id, key(id));
              if (missing && (r == Session::FailedDownload || r == Session::FailedReload)) missing(id);
          }, downloader(view.shell.account, view.shell.home, view.game.replaying)) {
        const auto toasts = [&view, &board]() -> ToastManager& { return board ? *board : view.toasts; };
        progress = [this, toasts](int index, int count, std::int64_t bytes, std::int64_t size) {
            if (!token) token = toasts().downloadToken();
            toasts().download(*token, index, count, bytes, size);
        };
        finished = [this, toasts](int failed, int count) {
            if (!token && failed) token = toasts().downloadToken();
            if (token) toasts().downloadFinished(*token, failed, count), token.reset();
        };
    }
    std::function<void(const Uuid&)> missing;  // 다시 보기: 못 쓰는 팩
    std::optional<Component> prompt;
    struct Prompt {
        std::vector<menus::PackRequest> requests;
        std::unique_ptr<Screen> parent;
        const Screen* question = nullptr;
    };
    std::weak_ptr<Prompt> asking;  // 로비가 사라지면 그 화면에 딸린 부모도 함께 사라진다
    std::optional<ToastManager::System> token;
    const Screen* connecting = nullptr;
    bool lobbyChanged = false;
};

std::optional<ServerTarget> Play::Target::other(bool origin) const {
    std::optional<ServerTarget> at = origin ? std::nullopt : from;
    if (const auto first = origin ? parseServerAddress(server.ip) : std::nullopt) at = ServerTarget{first->host, first->port, first->properties};
    if (at && at->host == host && at->port == port && at->properties == properties) at.reset();
    return at;
}
Play::Target Play::Target::anew(const std::optional<ServerTarget>& at) const {
    Target t = *this;
    t.transferred = t.quiet = t.warned = false, t.cookies = {};
    if (at) t.host = at->host, t.port = at->port, t.properties = at->properties, t.from.reset();
    return t;
}
bool Play::depart(bool origin) {
    const auto at = target.other(origin);
    if (ending || !joined() || replay || !at) return false;
    return leave(), onward = target.anew(at), true;
}
Play::Target Play::Target::moved(const ServerTarget& to, bool played) const {
    Target t = *this;
    if (played) t.from = ServerTarget{host, port, properties};
    t.host = asciiHost(to.host), t.port = to.port, t.properties = to.properties, t.transferred = true, t.quiet = false;
    return t;
}

Play::Play(Shell& shell, Target to)
    : target(std::move(to)), view(shell), control(view.game, "data"), chat(view.ui.host), menus(menus::makeSession()), dialogs(std::make_shared<DialogOptions>()) {
    if (!target.replay.empty()) {  // 이어질 곳이 없다. 계정에도 묻지 않는다
        std::promise<std::pair<std::unique_ptr<Connection>, ServerAddress>> nowhere;
        nowhere.set_value({std::make_unique<Connection>(), ServerAddress{}});
        dialing = nowhere.get_future();
        view.game.replaying = true, view.hud.hud.logged = false, target.warned = true, reel.goal = 0;
        view.reel = std::make_unique<WorldView::Reel>(), view.reel->steady = Sight::Timing(shell.millis());
        wire();
        return;
    }
    logFile("Connecting to %s, %d", target.host.c_str(), int(target.port));
    dialing = background([asked = ServerAddress{target.host, target.port, target.properties, {}}, stop = cancelled] {
        const auto real = resolveServerAddress(asked);
        if (!real || stop->load()) throw std::runtime_error("unknownHost");
        return std::pair{std::make_unique<Connection>(real->host, real->port, stop.get()), introduction(asked, *real)};
    });
    if (!shell.account.token.empty()) allowing = background([token = shell.account.token] {
        try {
            const account::Attributes a = account::attributes(token, account::send);
            return std::pair{a.profanityFilter, a.chatAllowed};
        } catch (const std::exception&) { return std::pair{false, true}; }  // 물을 수 없으면 막지 않는다 (UserApiService.OFFLINE)
    });
    wire();
}

Play::~Play() {
    if (!finished && (joined() || (replay && replay->met)) && addons::Controls::leaving) {  // 되감는 중에는 세계가 비어 있다
        leave();
        finish();
    }
    extensions.reset();
    view.game.playerPhysics = nullptr;
    cancelled->store(true);
    if (board && packs && packs->token) board->downloadFinished(*packs->token, 0, 0);  // 팩을 받다가 그만두었다
    if (!ending || !stage || stage == &view.ui) return;
    if (ending->transfer && packs && stage->now() != packs->connecting) stage->take();
    if (packs && packs->lobbyChanged && stage->applyPacks) {
        try { stage->applyPacks({}); } catch (const std::exception& e) { logWarn("%s", e.what()); }
    }
}

void Play::wire() {
    ScreenHost& h = view.ui.host;
    h.saveControls = view.shell.save;
    h.serverName = target.server.name;
    h.address = target.port == 25565 ? target.host : target.host + ":" + std::to_string(target.port);
    h.send = [this](int id, const Writer& body) { if (session && session->state == State::Play && joined()) net->send(id, body); };
    h.disconnect = [this] { leave(); };
    h.turn = [this](double dx, double dy) { control.turn(dx, dy); };
    h.say = [this](std::string_view text) { return chat.submitTyped(text); };
    h.chat = [this](const std::string& text) { openChat(text); };
    h.link = [this](const std::string& url) {
        const Options& o = view.shell.options;
        if (!o.chatLinks) return;
        if (!o.chatLinksPrompt) return view.ui.host.browse(url);
        auto shared = std::make_shared<std::unique_ptr<Screen>>(view.ui.take());
        view.ui.open(menus::confirmLink(view.ui.host, url, false, [this, url, shared](bool ok) {
            if (ok) view.ui.host.browse(url);
            view.ui.open(std::move(*shared));
        }));
    };
    h.dialog = [this](const Nbt& dialog) {
        auto below = view.ui.take();
        if (below) below->closed();
        view.ui.adopt(dialogScreen(view.ui.host, dialog, *dialogs, std::move(below)));
    };
    dialogs->commands = &chat.commands;
    dialogs->configuring = [this] { return session && session->state == State::Configuration; };
    dialogs->suggestCommand = [this](const std::string& text) { openChat(text); };
    dialogs->disconnectWithReason = [this](const Component& reason) { ending = Ending{tr("disconnect.lost"), reason, false, {}}; ending->denied = true; };
    dialogs->insertText = [](Screen& screen, const std::string& text) {
        if (auto* input = dynamic_cast<ChatScreen*>(&screen)) input->insertText(text, true);
    };
    chat.sender = [this](std::string_view text, bool command) {
        if (!secure) return;
        if (!command) return secure->sendChat(text);
        const auto all = chat.commands.signedArguments(view.game, text);
        if (all.empty()) return view.ui.host.send(out_::CHAT_COMMAND, Writer().utf(text));
        std::vector<signing::Argument> arguments;
        for (const auto& [name, value] : all) arguments.push_back({name, value});
        secure->sendCommand(text, arguments);
    };
    chat.confirmCommand = [this](Component title, Component message, Component accept, std::function<void()> then) {
        view.ui.open(menus::confirm(view.ui.host, std::move(title), std::move(message), [this, then](bool ok) {
            view.ui.open(nullptr);
            if (ok) then();
        }, std::move(accept)));
    };
    const fs::path history = view.shell.home / "command_history.txt";
    {
        std::ifstream file(history);
        std::deque<std::string> lines;
        for (std::string line; std::getline(file, line);) if (!line.empty()) lines.push_back(line);
        chat.restoreHistory(std::move(lines));
    }
    chat.saveHistory = [history](const std::deque<std::string>& all) {
        std::ofstream file(history, std::ios::binary);
        for (const std::string& line : all) file << line << '\n';
    };
    auto& hooks = containers::hooks(view.ui.host);
    const Account& profile = view.shell.account;
    std::string idText;
    constexpr char hex[] = "0123456789abcdef";
    for (auto b : profile.id.value_or(offlineUuid(profile.name))) idText += hex[b >> 4], idText += hex[b & 15];
    hooks.hotbarFile = view.shell.home / "hotbar.nbt";  // 바닐라의 자리. 12/31 까지의 판은 계정마다 따로 두었다
    std::error_code none;
    if (const auto old = view.shell.home / ("hotbar_" + idText + ".nbt"); !view.game.replaying && !std::filesystem::exists(hooks.hotbarFile, none)) std::filesystem::rename(old, hooks.hotbarFile, none);
    hooks.hotbarSaved = [this](Component c) { view.hud.hud.setOverlayMessage(std::move(c)); };
    view.ui.playable = true;
    view.ui.fallback = [this] { return instead(); };
    view.ui.escape = [this] { pause(); };
    view.ui.wheel = [this](float x, float y) { wheel(x, y); };
    view.game.entities.context.inventory = &view.play.inventory;
    view.game.entities.context.send = [this](int id, const Bytes& body) {
        Writer w;
        w.data = body;
        if (ticking) control.riding.emplace_back(id, body);
        else view.ui.host.send(id, w);
    };
}

signing::Time Play::chatTime() const {
    using namespace std::chrono;
    if (replay) return {replay->head().date + std::int64_t(replay->ticked), view.shell.millis(), chatTick};  // 그때의 서명은 그때의 시각으로 본다
    return {duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count(), view.shell.millis(), chatTick};
}

Component Play::status() const {  // ClientHandshakePacketListenerImpl.State
    if (!session) return tr(target.transferred ? "connect.transferring" : "connect.connecting");
    return tr(session->state == State::Login ? session->loginStatus : "connect.joining");
}

void Play::moveTo(ServerTarget to, bool quiet) {
    ending = Ending{{}, {}, false, std::move(to)};
    ending->quiet = quiet;
    target.cookies = session->cookies, target.warned = target.warned || view.toasts.warned();
}

void Play::askTransfer() {  // 묻는 동안 이 서버와는 이어져 있다. 끊기면 로비에서 이어 묻는다 (client.cpp)
    target.cookies = session->cookies;
    view.ui.open(menus::transfer(view.ui.host, hold->name(), [this](int what) {
        if (ending) return;  // 그사이 끊겼다. 물음은 로비에서 잇는다
        auto to = std::exchange(hold, std::nullopt);
        if (what == 3) return;  // 버리고 남는다
        if (to && what < 2) moveTo(std::move(*to), what == 1);
        else leave();
    }, holdStays));
}

addons::Reconnect Play::finish() {
    using D = addons::Departure;
    if (std::exchange(finished, true) || !ending) return {};
    if (session && !ending->transfer && !view.game.replaying) {
        static const Language none;
        const Language* words = view.ui.host.language;
        if (logOpened()) logWarn("Client disconnected with reason: %s", plainText(ending->asked ? tr("multiplayer.status.quitting") : ending->reason, words ? *words : none).c_str());
    }
    const auto& end = *ending;
    const bool astray = target.transferred && !end.asked && !end.transfer;  // 서버가 넘긴 곳에 들어가지 못했다
    if (!addons::Controls::leaving || (!joined() && !attempt && !astray)) return {};
    D info;
    info.address = view.ui.host.address;
    if (end.transfer) {
        info.kind = D::Transfer;
        info.target = end.transfer->host;
        if (end.transfer->port != 25565) info.target += ":" + std::to_string(end.transfer->port);
    } else if (end.asked) info.kind = D::Left;
    else if (!joined()) info.kind = D::Failed, info.attempt = attempt;
    else info.kind = end.kicked ? D::Kicked : D::Lost;
    const auto* language = stage ? stage->host.language : view.ui.host.language;
    auto plan = addons::depart(std::move(info), end.reason, language, end.denied);
    return view.game.replaying ? addons::Reconnect{} : plan;  // 다시 이을 서버가 없다
}

void Play::fail(const std::exception& e) {
    if (ending) return;
    const auto* told = dynamic_cast<const Disconnected*>(&e);
    const char* title = joined() ? "disconnect.lost" : target.transferred ? "connect.failed.transfer" : "connect.failed";
    if (told && told->reason) ending = Ending{tr(title), Component::fromNbt(told->reason), false, {}};
    else if (told && told->format == Disconnected::LoginJson) {
        try { ending = Ending{tr(title), Component::fromJson(Json::parse(told->what(), true)), false, {}}; }
        catch (const std::exception&) { ending = Ending{tr(title), tr("disconnect.packetError"), false, {}}; ending->denied = true; }
    } else if (told && told->format == Disconnected::Auth) {
        auto cause = Component::translatable(std::string("disconnect.loginFailedInfo.") + told->what());
        ending = Ending{tr(title), Component::translatable("disconnect.loginFailedInfo", {cause}), false, {}};
    }
    else if (told && std::string(told->what()) == "disconnect.timeout") ending = Ending{tr(title), tr("disconnect.timeout"), false, {}};
    else if (told) ending = Ending{tr(title), Component::literal(told->what()), false, {}};
    else if (std::string(e.what()) == "unknownHost") ending = Ending{tr(title), tr("disconnect.unknownHost"), false, {}};
    else if (const auto* closed = dynamic_cast<const ConnectionClosed*>(&e); closed && !closed->reset)
        ending = Ending{tr(title), tr("multiplayer.disconnect.generic"), false, {}};  // 바닐라의 "End of stream" 은 이미 닫힌 연결에는 적히지 않는다 (Connection.disconnect)
    else {
        ending = Ending{tr(title), Component::translatable("disconnect.genericReason", {Component::literal(e.what())}), false, {}};
        if (closed && session && session->state != State::Login) report(e);  // createDisconnectionInfo
    }
    ending->kicked = told && (told->reason || told->format == Disconnected::LoginJson);
    if (told && told->format == Disconnected::Auth) ending->denied = true;
}

void Play::receive(double seconds) try {
    auto& recording = view.ui.host.recording;
    if (ending) return recording.reset();  // 끊긴 탭은 닫을 때까지 남아 있다. 녹화는 여기서 마친다
    if (!session) {
        if (dialing.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        if (allowing.valid()) {
            if (allowing.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            std::tie(view.game.textFiltering, view.game.chatAllowed) = allowing.get();
        }
        auto [line, me] = dialing.get();
        net = std::move(line);
        session = std::make_unique<Session>(*net, me.host, me.port, view.shell.account, target.transferred && !target.quiet, target.cookies);
        if (addons::Controls::brand) view.clientBrand = session->clientBrand = *addons::Controls::brand;
        if (view.game.replaying) session->state = State::Configuration;
        else if (addons::Controls::record) recording = std::make_shared<Recording>(view.game, view.shell.home / Recording::kFolder, Recording::shownName(target.server, target.host, view.shell.options.hideServerAddress));
        packs = std::make_unique<Packs>(*session, view, board);
        packs->connecting = stage ? stage->now() : nullptr;
        if (view.game.replaying) packs->apart = true, packs->missing = [this](const Uuid& id) { for (const auto& one : replay->given) if (one.id == id) return missing(one.hash); };
        extensions = std::make_unique<addons::Link>(addons::Bridge{view.game, view.shell.options.keys,
            [this](const Bytes& body) { net->send(session->state == State::Configuration ? int(config_out::CUSTOM_PAYLOAD) : int(out_::CUSTOM_PAYLOAD), Writer().raw(body.data(), body.size())); }, [this] { return view.ui.now() != nullptr; }, [this] { return int(view.eyes.type); },
            [this](int camera) {
                const bool first = view.eyes.type == CameraType::FirstPerson;
                view.eyes.type = CameraType(camera);
                if (first != (view.eyes.type == CameraType::FirstPerson)) spectate(first ? nullptr : view.game.cameraEntity());
            },
            [this] { return view.scene && view.scene->effects ? &view.scene->particles : nullptr; }});
        if (behind) extensions->away(true);  // 뒤에 있는 동안 다른 서버로 넘어갔거나 다시 이었다
        const Account who = view.game.replaying ? Account{} : view.shell.account;  // 다시 보기는 내 계정으로 묻는 것이 없다
        secure = std::make_unique<signing::Chat>(view.game.registries, view.game.replaying && knownKeys ? *knownKeys : mojangKeys(!who.token.empty()));
        secure->partial = view.game.replaying;
        view.hud.queued = [this] { return int(secure->queued()); };
        secure->send = view.ui.host.send;
        secure->display = [this](signing::Message&& m) {
            Hud& hud = view.hud.hud;
            view.stale = true;
            if (m.overlay) hud.overlayChat(std::move(m.text));
            else if (m.replace) hud.replaceChat(m.id, std::move(m.text), std::move(m.tag));
            else if (m.player && (addons::Controls::filters || !hud.guests.empty())) {
                using signing::Trust;
                const bool disguised = m.trust == Trust::System;
                const char* trust = disguised ? nullptr : m.trust == Trust::Secure ? "secure" : m.trust == Trust::Modified ? "modified" : "not_secure";
                ChatInfo info{disguised ? "disguised" : "player", m.author ? &m.author->name : nullptr, !disguised && m.author ? &m.author->uuid : nullptr, trust};
                hud.addChat(std::move(m.text), std::move(m.tag), m.id, Hud::ChatSource::Player, &info);
            }
            else hud.addChat(std::move(m.text), std::move(m.tag), m.id, m.player ? Hud::ChatSource::Player : Hud::ChatSource::Server);
        };
        std::shared_future<account::Blocklist> barred;  // 마이크로소프트 계정에서 차단한 사람 (PlayerSocialManager.startOnlineMode)
        if (!who.token.empty()) barred = background([token = who.token] {
            try { return account::blocklist(token, account::send); } catch (const std::exception&) { return account::Blocklist(); }  // 못 받으면 아무도 막지 않는다
        }).share();
        secure->blocked = [this, barred](const Uuid& id) {  // 바닐라는 첫 말을 목록이 올 때까지 붙잡지만 우리는 기다리지 않는다
            return menus::hidden(menus, id) || (barred.valid() && barred.wait_for(std::chrono::seconds(0)) == std::future_status::ready && barred.get().contains(id));
        };
        if (!who.token.empty() && who.id && !addons::Controls::unsignedChat) profileKeys = std::make_shared<signing::ProfileKeys>(*who.id);
        session->information = [this] { return optionClientInformation(view.shell.options, view.game.textFiltering); };
        session->onPacket = [this](State state, const Packet& p) { packet(state, p); };
        session->ready = [this] { return settled(); };
        session->prepare = [&world = std::as_const(view.game.world)](Packet& p) {
            if (p.id != in_::LEVEL_CHUNK_WITH_LIGHT) return;  // 설정 단계의 번호는 이보다 작다
            try {
                p.ready = world.prepare(Reader(p.body));
            } catch (const std::exception&) {}  // 이상한 청크. 주 스레드가 다시 풀면서 알린다
        };
        session->lan = target.server.lan;
        session->selectPacks = [this] { return view.game.registries.knownPacks(); };
        // 묶음 안의 직전 탑승·회전까지 반영한 실제 좌표로 확인한다.
        session->readPose = [this] {
            if (const Entity* me = view.game.entities.find(view.game.playerId)) {
                session->x = me->pos[0], session->y = me->pos[1], session->z = me->pos[2];
                session->yRot = me->yRot, session->xRot = me->xRot;
            }
        };
        session->afterTeleport = [this] { view.play.stopDestroy(view.ui.host.send); };
        session->onPack = [this](const Session::PackPush& p) {  // handleResourcePackPush
            using P = ServerData::Pack;
            const P policy = target.server.pack;
            if (policy == P::Enabled) return packs->push(p);
            if (policy == P::Disabled && !p.required) return session->replyPack(p.id, Session::Declined);
            auto request = packs->asking.lock();
            if (!request || request->question != stage->now()) {
                request = std::make_shared<Packs::Prompt>();
                request->parent = stage->take();
                packs->asking = request;
            }
            request->requests.push_back({p, packs->prompt});
            auto restore = [this, request] { stage->open(std::move(request->parent)); };
            auto answer = [this, required = p.required](const Session::PackPush& pack, Session::PackReply reply) {
                if (reply == Session::Accepted || !required) {
                    const P policyAfter = reply == Session::Accepted ? P::Enabled : P::Disabled;
                    if (target.server.pack != policyAfter) {
                        target.server.pack = policyAfter;
                        target.server.saveSingle(view.shell.home / "servers.dat");
                    }
                } else {
                    ending = Ending{tr("disconnect.lost"), tr("multiplayer.requiredTexturePrompt.disconnect"), false, {}};
                    ending->denied = true;
                }
                if (reply == Session::Accepted) packs->push(pack);
                else session->replyPack(pack.id, reply);
            };
            stage->open(menus::resourcePacks(stage->host, request->requests, answer, restore, joined()));
            request->question = stage->now();
        };
        session->onConduct = [this](const std::string& text) {  // CodeOfConductScreen
            if (target.server.hasAcceptedCodeOfConduct(text)) return session->acceptConduct();
            stage->open(menus::codeOfConduct(stage->host, stage->take(), text, [this, text](bool ok, bool remember) {
                if (ok && remember) target.server.acceptCodeOfConduct(text);
                else target.server.acceptedCodeOfConduct = 0;
                target.server.saveSingle(view.shell.home / "servers.dat");
                if (ok) session->acceptConduct();
                else {
                    ending = Ending{tr("disconnect.lost"), tr("multiplayer.disconnect.code_of_conduct"), false, {}};
                    ending->denied = true;
                }
            }));
        };
        dialogs->sendConfiguration = [this](int id, const Writer& body) {
            if (session->state == State::Configuration) net->send(id, body);
        };
    }
    if (view.game.replaying) return watch();
    const auto begun = std::chrono::steady_clock::now();
    const auto spent = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count(); };
    chunkCame = false;
    while (spent() < (chunkCame ? 0.002 : seconds)) {  // 청크가 몰려오면 한 프레임에 2 ms 까지만 끼운다. 남은 것은 다음 프레임에
        chunkCame = false;
        if (!session->poll()) break;
        view.stale = true;
        if (session->transfer) {
            ServerTarget to = *std::exchange(session->transfer, std::nullopt);
            if (hold) continue;  // 앞의 것을 묻는 중이다
            using C = addons::Controls;
            const int wish = joined() && !behind && C::transfer ? C::transfer(view.ui.host.address, to.name()) : C::Follow;
            returns = (wish & C::Back) != 0;
            if (!(wish & C::AskFirst)) return moveTo(std::move(to));
            hold = std::move(to), holdStays = (wish & C::AskOrStay) == C::AskOrStay, askTransfer();
        }
        // 다음 화면 패킷을 받기 전에 로비에서 월드로 호스트와 자원을 넘긴다.
        if (joined() && (stage != &view.ui || registries != view.game.registryEpoch)) break;
    }
    if (net->timedOut()) throw Disconnected("disconnect.timeout");
} catch (const std::exception& e) {
    if (session && session->state != State::Login && session->handling >= 0 && !view.game.replaying &&
        !dynamic_cast<const Disconnected*>(&e) && !dynamic_cast<const ConnectionClosed*>(&e)) return packetError(e);
    fail(e);
}

void Play::packet(State state, const Packet& p) {
    if (const auto& recording = view.ui.host.recording) recording->packet(state, p);
    Game& game = view.game;
    const bool configuring = state == State::Configuration;
    chunkCame = state == State::Play && p.id == in_::LEVEL_CHUNK_WITH_LIGHT;
    if (state != State::Login && p.id == (configuring ? int(config::CUSTOM_PAYLOAD) : int(in_::CUSTOM_PAYLOAD))) {
        Reader r(p.body);
        if (fullId(r.utf()) == "minecraft:brand") view.brand = r.utf();
        extensions->payload(p.body);
    }
    if (p.id == (configuring ? int(config::RESOURCE_PACK_PUSH) : int(in_::RESOURCE_PACK_PUSH)) && state != State::Login) packs->prompt = menus::readPack(Reader(p.body)).prompt;
    if (p.id == (configuring ? int(config::RESOURCE_PACK_POP) : int(in_::RESOURCE_PACK_POP)) && state != State::Login) {
        Reader r(p.body);
        packs->pop(r.boolean() ? std::optional<Uuid>(r.uuid()) : std::nullopt);
    }
    if (configuring && p.id == config::UPDATE_TAGS) chat.commands.readTags(Reader(p.body)), recipeBook(view.ui.host).readTags(view.ui.host, Reader(p.body));
#if MC >= 260400
    if (configuring && p.id == config::COMMANDS) chat.commands.readTree(Reader(p.body), game.registries);
#endif
    if (state != State::Play) {
        if (configuring && p.id == config::RESET_CHAT) view.hud.hud.clearChat();
        game.handle(state, p);
        return show(state, p);
    }
    switch (p.id) {  // 엔티티가 움직였다는 것은 엔티티 목록만 본다. 사람과 디스플레이가 많은 서버에서는 틱마다 수백 개가 와서, 아래의 스무 곳에 돌리지 않는다
#if MC >= 260400
        case in_::ADD_ENTITY_MOTION:
#endif
        case in_::MOVE_ENTITY_POS: case in_::MOVE_ENTITY_POS_ROT: case in_::MOVE_ENTITY_ROT: case in_::ENTITY_POSITION_SYNC: case in_::TELEPORT_ENTITY: case in_::ROTATE_HEAD: case in_::SET_ENTITY_MOTION:
            game.handle(state, p);
            return;
        default: break;
    }
    const std::string before = p.id == in_::RESPAWN ? game.world.dimension().name : std::string();
    const bool dead = game.health <= 0;
    static const Language none;  // 첫 장면을 만들기 전에 온 말
    const bool said = secure->receive(p.id, Reader(p.body), view.ui.host.language ? *view.ui.host.language : none, chatTime());
    if (p.id == in_::START_CONFIGURATION) {
        view.ui.host.sentInformation.reset();
        extensions->event(addons::Leave);
        for (const auto& guest : view.hud.hud.guests) guest->left();
        // 채팅 확인을 보낸 뒤부터는 이전 화면의 종료 콜백도 플레이 패킷을 보낼 수 없다.
        game.handle(state, p);
        if (view.scene) view.scene->sound.stop();
        view.quiet.reset();
        loading.reset();
        sleeping = nullptr;
        registries = -1;
        view.ui.playable = false;
        view.ui.turnX = view.ui.turnY = wheelX = wheelY = 0;
        return stage->open(menus::reconfiguring(stage->host, [this] { leave(); }));
    }
    const bool pickup = p.id == in_::TAKE_ITEM_ENTITY;
    if (pickup && view.scene && view.scene->effects) view.scene->effects->handle(p.id, Reader(p.body));  // 묶음을 줄이기 전에 입자용 그림을 뜬다.
    if (p.id == in_::RESPAWN && view.play.inventory.containerId()) view.play.inventory.close(view.ui.host.send);
    const bool creativeCursor = p.id == in_::SET_CURSOR_ITEM && isCreativeScreen(view.ui.now());
    if (!view.play.handle(p, creativeCursor)) {  // 내가 미리 놓거나 캔 블록에 대한 답은 상호작용이 처리한다
        game.handle(state, p);
        if (!said) view.hud.handle(p.id, Reader(p.body), view.shell.millis());
    }
    const bool rushing = replay && replay->rushing;
    if (rushing) {  // 건너뛰는 동안의 소리와 입자는 없다
    } else if (view.scene) {
        if (p.id == in_::RESPAWN && before != game.world.dimension().name) view.scene->sound.stop();
        view.scene->renderer.transient.handle(p.id, Reader(p.body), std::chrono::steady_clock::now().time_since_epoch().count());
        view.scene->sounds.handle(p.id, Reader(p.body));
        if (!pickup && view.scene->effects) view.scene->effects->handle(p.id, Reader(p.body));
    } else if (view.quiet) {
        if (p.id == in_::RESPAWN && before != game.world.dimension().name) view.quiet->sound.stop();
        view.quiet->sounds.handle(p.id, Reader(p.body));
    }
    view.maps.handle(p);
    (void)(rushing || view.toasts.handle(p, secure->enforced(), !target.warned)), view.debug.handle(p, view.shell.millis()), view.apply(view.debugKeys.handle(view.ui.host, p));
    containerPacket(view.ui.host, p);
    if (!said) chat.receive(p.id, Reader(p.body));
    menus::handle(menus, game, p);
    worldOptionsPacket(view.ui.host, view.ui.now(), p);
    switch (p.id) {
        case in_::LOGIN: {
            Reader r(p.body);
            const auto login = mc::packet::Login::read(r, game.registries);
            hardcore = login.hardcore, immediateRespawn = !login.showDeathScreen;
            updateKey(true);
            view.ui.playable = true;
            view.hud.online = login.onlineMode, view.hud.hardcore = hardcore;
            waitForWorld(menus::LoadReason::Other);
            attempt = 0;
            if (!replay || !std::exchange(replay->met, true)) extensions->event(addons::Join);
            break;
        }
        case in_::RESPAWN: {
            spectate(nullptr);
            const std::string& now = game.world.dimension().name;
            auto either = [&](const char* name) { return now == name || before == name; };
            if (now != before && !replay) view.debug.clearMarkers(), extensions->event(addons::Dimension);  // 다시 보기는 다 옮긴 다음에 알린다 (watch)
            waitForWorld(dead ? menus::LoadReason::Other : either("minecraft:the_nether") ? menus::LoadReason::Nether : either("minecraft:the_end") ? menus::LoadReason::End : menus::LoadReason::Other);
            break;
        }
        case in_::SERVER_DATA:
            target.server.update(Reader(p.body));
            target.server.saveSingle(view.shell.home / "servers.dat");
            break;
        case in_::SET_CAMERA: spectate(game.cameraEntity()); break;
        case in_::ADD_ENTITY: case in_::REMOVE_ENTITIES:  // 보던 것이 사라져 내 눈으로 돌아왔으면 그 눈의 효과도 끝난다
            if (const Entity* e = spectated.empty() ? nullptr : game.cameraEntity(); e && e->id == game.playerId) spectate(nullptr);
            break;
        case in_::ENTITY_EVENT: {
            Reader r(p.body);
            if (r.i32() == game.playerId && r.u8() == 35 && !rushing && view.scene && view.scene->self)
                view.scene->self->protect(view.shell.millis());
            break;
        }
        case in_::SET_PASSENGERS: {
            if (!game.entities.justBoarded) break;
            const auto* vehicle = game.entities.find(Reader(p.body).varint());
            if (!vehicle) break;
            const auto& keys = view.shell.options.keys;
            const auto shift = keys.display(keys.find("key.sneak"), view.ui.host.language ? *view.ui.host.language : none);
            const bool sit = entityType(vehicle->type).name == "minecraft:cushion";
            view.hud.hud.setOverlayMessage(Component::translatable(sit ? "mount.sit" : "mount.onboard", {shift}));
            break;
        }
#if MC < 260400  // 그 뒤로는 밀려남이 ADD_ENTITY_MOTION 으로 온다
        case in_::EXPLODE: {
            Reader r(p.body);
            const auto boom = mc::packet::Explode::read(r, game.registries);
            const auto& push = boom.knockback;  // 유한하지 않으면 버린다 (Entity.push)
            if (Entity* me = game.entities.find(game.playerId); me && push && std::isfinite((*push)[0]) && std::isfinite((*push)[1]) && std::isfinite((*push)[2]))
                for (std::size_t i = 0; i < 3; i++) me->motion[i] += (*push)[i];
            break;
        }
#endif
        case in_::GAME_EVENT: {
            Reader r(p.body);
            const int event = r.u8();
            const float value = r.f32();
            if (event == mc::packet::GameEvent::NoRespawnBlock) {
                view.hud.hud.addChat(tr("block.minecraft.spawn.not_valid"), {}, 0, Hud::ChatSource::Server);
            } else if (event == mc::packet::GameEvent::Demo) {
                menus::demoEvent(view.ui.host, view.hud.hud, value);
            } else if (event == mc::packet::GameEvent::WinGame) {
                view.ui.open(menus::win(view.ui.host, view.shell.account.name,
                    [this](GuiGraphics& g) { if (view.scene) view.scene->pictures.portal(g); },
                    [this] { if (view.scene && view.scene->effects) view.scene->effects->ambience().screenMusic.reset(); }));
            }
            if (event == 11) immediateRespawn = value != 0;       // IMMEDIATE_RESPAWN
            if (event == 13 && loading) loading->packetsReceived = true;  // LEVEL_CHUNKS_LOAD_START
            break;
        }
        case in_::PLAYER_COMBAT_KILL: {
            Reader r(p.body);
            if (r.varint() != game.playerId) break;
            if (immediateRespawn) view.ui.host.send(out_::CLIENT_COMMAND, Writer().varint(0));
            else view.ui.open(menus::death(view.ui.host, Component::fromNbt(readTag(r)), playerScore(game), hardcore));
            break;
        }
        default: break;
    }
    show(state, p);
}

void Play::show(State state, const Packet& p) {
    if (view.game.replaying) return;  // 녹화한 사람의 화면이다. 보는 사람의 화면을 여닫지 않는다
    ScreenStack& ui = *stage;
    if (state == State::Play && joined()) {
        if (edit::handle(ui.host, p, view.game.textFiltering, &chat)) return;
        if (ui.now() && edit::handle(*ui.now(), p)) return;
        if (p.id == in_::OPEN_SCREEN || (p.id == in_::MOUNT_SCREEN_OPEN && view.play.inventory.openedMount()))
            return ui.open(containerScreen(ui.host));
        if (p.id == in_::CONTAINER_CLOSE) return ui.open(nullptr);
    }
    namespace c = config;
    const bool config = state == State::Configuration;
    for (const int id : {config ? int(c::SHOW_DIALOG) : int(in_::SHOW_DIALOG), config ? int(c::CLEAR_DIALOG) : int(in_::CLEAR_DIALOG), config ? int(c::SERVER_LINKS) : int(in_::SERVER_LINKS), config ? int(c::UPDATE_TAGS) : int(in_::UPDATE_TAGS)})
        if (p.id == id && (config || state == State::Play)) {
            dialogs->configuration = config;
            return ui.adopt(dialogPacket(ui.host, ui.take(), state, p, *dialogs));
        }
}

void Play::waitForWorld(menus::LoadReason reason) {
    if (view.game.replaying) return;
    if (dynamic_cast<ChatScreen*>(view.ui.now())) {
        preservedChat = view.ui.take();
        preservedChat->closed();
    }
    loading = std::make_shared<menus::Terrain>();
    loading->reason = reason, loading->nether = [this] { return view.hud.portalSprite; };
    loading->portal = [this](GuiGraphics& g) { if (view.scene) view.scene->pictures.portal(g); };
    view.ui.open(menus::loading(view.ui.host, loading));
}

bool Play::settled() const {
    if ((behind || view.game.tweaks.hidden[ViewTweaks::Level]) && session && session->chunksArriving()) return true;  // 그리지 않으니 지형을 기다릴 것이 없다
    if (!view.scene || !session || !session->chunksArriving()) return false;
    const Camera eye = view.game.camera(1);
    const int x = mth::floor(eye.position[0]), y = mth::floor(eye.position[1]), z = mth::floor(eye.position[2]);
    const Dimension& d = view.game.world.dimension();
    return y < d.minY || y >= d.minY + d.height || view.game.ghost() || view.game.health <= 0 || view.scene->renderer.ready(x, y, z);
}

std::unique_ptr<Screen> Play::instead() {  // Gui.setScreen(null)
    if (view.game.replaying) return nullptr;
    if (joined() && view.game.health > 0 && preservedChat) return std::move(preservedChat);
    if (joined() && view.game.health <= 0) {
        if (!immediateRespawn) return menus::death(view.ui.host, std::nullopt, playerScore(view.game), hardcore);
        view.ui.host.send(out_::CLIENT_COMMAND, Writer().varint(0));
    }
    return nullptr;
}

ServerPacks& Play::stock() const { return *packs; }
std::vector<std::shared_ptr<Pack>> Play::serverPacks() const { return packs ? packs->list() : std::vector<std::shared_ptr<Pack>>(); }

void Play::pause() {
    menus::PauseOptions o;
    o.showMenu = true;  // 멀티플레이에서는 F3+Esc로도 월드가 멈추지 않는다
    o.nowPlaying = [this](GuiGraphics& g) { view.toasts.drawNowPlaying(g); };
    o.session = menus, o.dialogs = dialogs, o.options = openOptions;
    o.worldOptions = [this] { view.ui.open(worldOptions(view.ui.host, [this] { pause(); })); };
    o.social.serverName = target.server.name;
    o.social.skin = [this](const Uuid& id) { return view.skinOf(id); };
#if MC >= 260400
    o.social.chat = systemChat(view);
#endif
    view.ui.open(menus::pause(view.ui.host, std::move(o)));
    view.play.stopDestroy(view.ui.host.send);
#if MC >= 260400
    view.play.cancelUse(view.ui.host.send);
#endif
}

void Play::spectate(const Entity* e) {  // GameRenderer.checkEntityPostEffect
    const std::string name = e ? entityType(e->type).name : "";
    spectated = name == "minecraft:creeper" ? "minecraft:creeper" : name == "minecraft:spider" || name == "minecraft:cave_spider" ? "minecraft:spider" : name == "minecraft:enderman" ? "minecraft:invert" : "";
    if (!spectated.empty()) spectating = true;
    if (view.scene) view.scene->renderer.spectated = spectating ? spectated : "";
}

void Play::openChat(const std::string& text, bool inBed) {
    std::unique_ptr<Screen> next = inBed ? menus::sleeping(view.ui.host, chat, view.hud.hud, text)
                                         : std::make_unique<ChatScreen>(view.ui.host, chat, view.hud.hud, text);
    auto* screen = static_cast<ChatScreen*>(next.get());
    screen->acceptQueued = [this] {
        secure->acceptNext(chatTime());
        view.stale = true;
    };
    screen->openRestrictions = [this] {
        auto saved = std::make_shared<std::unique_ptr<Screen>>(view.ui.take());
        (*saved)->closed();
        auto back = [this, saved] {
            static_cast<ChatScreen*>(saved->get())->readOptions();
            view.ui.open(std::move(*saved));
        };
        view.ui.open(menus::restrictions(view.ui.host, back, [this, back] {
            OptionHooks hooks;
            hooks.inGame = true, hooks.back = back, hooks.save = view.shell.save;
            view.ui.open(optionScreen(view.ui.host, OptionPage::Chat, std::move(hooks)));
        }));
    };
    screen->visibleLine = [this](int row) { return view.hud.hud.visibleChatLine(row); };
    screen->itemTooltip = [this](const ItemStack& stack) {
        std::vector<StyledText> lines;
        for (const Component& c : itemTooltip(stack, view.shell.options.advancedItemTooltips, &view.game.registries)) lines.push_back(visualOrder(flatten(c, *view.ui.host.language)));
        return lines;
    };
    view.ui.open(std::move(next));
}

void Play::wheel(float x, float y) {  // MouseHandler.onScroll, ScrollWheelHandler
    if (addons::Controls::wheel && joined() && !view.ui.now() && addons::Controls::wheel(y ? y : -x)) return;
    auto add = [](double& sum, double v) {
        if (sum != 0 && (v > 0) - (v < 0) != (sum > 0) - (sum < 0)) sum = 0;
        sum += v;
    };
    add(wheelX, double(x)), add(wheelY, double(y));
    const int dx = int(wheelX), dy = int(wheelY);
    if (!dx && !dy) return;
    wheelX -= dx, wheelY -= dy;
    const int turn = dy == 0 ? -dx : dy;
    const KeyBinds& keys = view.shell.options.keys;
    if (const int zoom = keysOf(keys).zoom; zoom >= 0 && keys.isDown(zoom)) { zoomTo = std::clamp(zoomTo * std::pow(1.25, turn), 1.25, 50.0); return; }
    if (view.game.replaying) return;
    Game& game = view.game;
    if (game.ghost()) {
        if (view.hud.hud.spectatorActive()) view.hud.hud.scrollSpectator(view.hud.input(1, view.shell.millis(), 0, false), -turn);
        else game.flySpeed = std::clamp(game.flySpeed + float(dy) * 0.005f, 0.0f, 0.2f);
    } else {
        view.play.inventory.select(((view.play.inventory.selected() - (turn > 0 ? 1 : -1)) % 9 + 9) % 9);
    }
    view.stale = true;
}

void Play::keybinds(InteractionInput& in) {
    KeyBinds& keys = view.shell.options.keys;
    const Keys& k = keysOf(keys);
    ScreenStack& ui = view.ui;
    Game& game = view.game;
    if (game.replaying) {  // 보는 키만 된다
        for (const int key : {k.shaders, k.advancements, k.social, k.chat, k.command, k.inventory, k.quick, k.swap, k.drop, k.attack, k.use, k.pick, k.spectator}) while (keys.consumeClick(key)) {}
        for (const int key : k.hotbar) while (keys.consumeClick(key)) {}
    }
    while (keys.consumeClick(k.perspective)) {
        const bool first = view.eyes.type == CameraType::FirstPerson;
        view.eyes.cycle();
        if (first != (view.eyes.type == CameraType::FirstPerson)) spectate(first ? nullptr : game.cameraEntity());
    }
    static const int smooth = keys.find("key.smoothCamera");
    while (keys.consumeClick(smooth)) {
        view.shell.options.smoothCamera = !view.shell.options.smoothCamera;
        lastTurn = std::chrono::steady_clock::now();
        turnX = {}, turnY = {};
    }
    while (keys.consumeClick(k.shaders)) if (view.scene) spectating = !spectating, view.scene->renderer.spectated = spectating ? spectated : "";
    while (keys.consumeClick(k.toggleGui)) view.hud.hidden = !view.hud.hidden;
    while (keys.consumeClick(k.advancements)) ui.open(menus::advancements(ui.host, menus));
    while (keys.consumeClick(k.social)) {
        view.toasts.hideSocialInteractions();
        menus::SocialOptions o;
        o.serverName = target.server.name;
        o.skin = [this](const Uuid& id) { return view.skinOf(id); };
#if MC >= 260400
        o.chat = systemChat(view);
#endif
        ui.open(menus::social(ui.host, menus, {}, std::move(o)));
    }
    while (keys.consumeClick(k.chat)) openChat("");
    if (!ui.now() && keys.consumeClick(k.command)) openChat("/");
    auto pick = [&](int slot) {
        if (const auto who = view.hud.hud.selectSpectator(view.hud.input(1, view.shell.millis(), 0, false), slot)) net->send(out_::TELEPORT_TO_ENTITY, Writer().uuid(*who));
    };
    for (int i = 0; i < 9; i++) {
        const bool save = keys.isDown(k.save), load = keys.isDown(k.load);
        if (!keys.consumeClick(k.hotbar[i])) continue;
        if (game.ghost()) pick(i);
        else if (game.gameMode != 1 || ui.now() || (!save && !load)) view.play.inventory.select(i);
        else creativeHotbar(ui.host, i, load);
    }
    for (int real = k.inventory < 0 ? 0 : keys[k.inventory].clicks; keys.consumeClick(k.inventory); --real) {
        const Entity* me = game.entities.find(game.playerId);
        const Entity* mount = me && me->rides() ? game.entities.find(me->vehicle) : nullptr;
        if (mount && ownInventory(entityType(mount->type).name)) net->send(out_::PLAYER_COMMAND, Writer().varint(game.playerId).varint(5).varint(0));
        else if (real > 0) tutorial.openInventory(), ui.open(containerScreen(ui.host));
        else {
            addons::Controls::Action action;
            tutorial.openInventory(), ui.open(containerScreen(ui.host));
        }
    }
    while (keys.consumeClick(k.quick)) {  // Minecraft.getQuickActionsDialog
        const auto it = dialogs->tags.find("minecraft:quick_actions");
        if (it == dialogs->tags.end() || it->second.empty()) continue;
        Nbt which;
        which.type = Nbt::String;
        which.text = it->second.size() == 1 ? game.registries.name("minecraft:dialog", it->second.front()) : "minecraft:quick_actions";
        ui.host.dialog(which);
    }
    bool changed = false;
    for (const auto& guest : view.hud.hud.guests) changed |= guest->keys(view.shell.options, view.hud.hud);
    if (changed) view.shell.save();
    for (const addons::Addon* a : addons::active()) for (const addons::Setting& s : a->settings) {  // 키로 켜고 끄는 애드온의 설정
        if (s.kind == addons::Setting::KeyRow && s.key && s.open) {
            for (const int id = keys.find(s.key); keys.consumeClick(id);) if (!ui.now() && !ui.overlay) {
                OptionHooks hooks;
                hooks.inGame = true, hooks.save = view.shell.save;
                hooks.directory = view.shell.home / "resourcepacks";
                hooks.back = [this] { view.ui.open(nullptr); };
                s.open(ui.host, view.shell.home, hooks.back, &hooks);
            }
        }
        if (s.press && s.key) for (const int id = keys.find(s.key); keys.consumeClick(id);) s.press();
        if (s.kind != addons::Setting::Toggle || !s.key) continue;
        for (const int id = keys.find(s.key); keys.consumeClick(id);) {
            int& on = view.shell.options.extras[s.id];
            on = !on, view.shell.save();
            view.hud.hud.setOverlayMessage(Component::translatable("options.generic_value", {Component::translatable("options.equilient." + std::string(s.id)), Component::translatable(on ? "options.on" : "options.off")}));
        }
    }
    while (keys.consumeClick(k.swap)) if (!game.ghost()) in.swap++;
    while (keys.consumeClick(k.drop)) if (!game.ghost()) in.drop++;
    if (addons::Controls::watchHands) {
        in.realAttack = keys[k.attack].clicks;
        in.realUse = keys[k.use].clicks;
    }
    while (keys.consumeClick(k.attack)) in.attack++;
    while (keys.consumeClick(k.use)) in.use++;
    while (keys.consumeClick(k.pick)) in.pick++;
#if MC >= 260400
    while (keys.consumeClick(k.spectator)) if (game.ghost()) pick(-1);
#else
    if (game.ghost()) while (keys.consumeClick(k.spectator)) pick(-1);
#endif
}

void Play::updateKey(bool login) {
    if (!profileKeys || !secure->online() || *view.shell.account.id != view.game.myUuid) return;
    const auto now = chatTime().utc;
    if (login && currentKey && !currentKey->expired(now)) secure->setKeyPair(view.game.myUuid, *currentKey);
    if (certificate.valid()) {
        if (certificate.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        currentKey = certificate.get();
        if (currentKey && !currentKey->expired(now)) secure->setKeyPair(view.game.myUuid, *currentKey);
    }
    // prepare가 돌아가는 동안에는 캐시를 읽지 않는다.
    if (profileKeys->shouldRefresh(now))
        certificate = background([keys = profileKeys, token = view.shell.account.token, now] {
            return keys->prepare(now, [&] { return account::certificates(token, account::send); });
        });
}

void Play::tick() try {
    if (!session || ending) return;
    if (view.game.replaying) return watchTick();
    view.debug.logBandwidth(net->takeReceivedBytes());
    if (!joined() || session->state != State::Play) return view.ui.tick();
    // 숫자 키가 바꾼 칸은 같은 틱에 공격·사용하지 않으면 다음 틱에 전송한다.
    view.play.inventory.sync(view.ui.host.send);
    updateKey(false);
    session->tickConnection();
    Game& game = view.game;
    KeyBinds& keys = view.shell.options.keys;
    const Keys& k = keysOf(keys);
    std::uint8_t moves = 0;
    const std::pair<int, int> bindings[] = {{k.forward, PlayerPhysics::Forward}, {k.back, PlayerPhysics::Backward}, {k.left, PlayerPhysics::Left}, {k.right, PlayerPhysics::Right}, {k.jump, PlayerPhysics::Jump}, {k.sneak, PlayerPhysics::Shift}, {k.sprint, PlayerPhysics::Sprint}};
    for (const auto& [key, bit] : bindings) moves |= std::uint8_t(keys.isDown(key) ? bit : 0);
    game.entities.context.keys = moves;
    game.entities.context.rotateWithMinecart = view.shell.options.rotateWithMinecart;
    game.fovEffectScale = view.shell.options.fovEffectScale;
    game.firstPerson = view.eyes.firstPerson(game);
    game.drawingBow = view.play.usingItem() && view.play.activeItem().item == "minecraft:bow" ? view.play.useDuration() - view.play.useRemaining() : 0;
    game.ready = session->playerLoaded;
    if (joined()) {
        Entity* me = game.entities.find(game.playerId);
        static const int kPose = entityField("Entity.DATA_POSE");
        const std::string* pose = me ? me->get<std::string>(kPose) : nullptr;
        const bool asleep = pose && *pose == "sleeping";
        if (!view.ui.now()) {  // Gui.tick
            if (game.health <= 0) view.ui.open(nullptr);
            else if (asleep) openChat("", true), sleeping = view.ui.now();
        } else if (view.ui.now() == sleeping && !asleep) {
            static_cast<ChatScreen*>(view.ui.now())->wokeUp();
        }
        InteractionInput in;
        if (tutorial.finding()) {
            in.hit = view.play.target();
            tutorial.lookAt(*in.hit);
        }
        in.slotSynced = true;
        if (!view.ui.now() && !view.ui.overlay) keybinds(in);
        in.screen = view.ui.now() != nullptr;
        in.overlay = view.ui.overlay;
        in.grabbed = view.shell.window.mouseGrabbed();
        int count = 0;
        const bool* board = view.shell.window.keyboard(count);
        in.control = count > 228 && (board[224] || board[228]);
        in.sneak = control.shiftDown();
#if MC >= 260400
        in.submerged = me && me->eyeInWater;  // 26.4 는 움직인 뒤에 유체를 다시 보지 않는다. 물속에서 캐는 속도도 틱을 시작할 때의 눈을 따른다
#endif
        in.busy = me && view.play.rowing(*me);  // 입력과 손은 직전 탑승 틱의 노 젓기를 본다
        in.gameMaster = game.permission >= 2;  // 즉시 건설 능력은 Interaction이 패킷에서 읽는다
        if (addons::Controls::watchHands) {
            in.autoAttack = keys[k.attack].held && !keys[k.attack].down;
            in.autoUse = keys[k.use].held && !keys[k.use].down;
        }
        in.attackHeld = keys.isDown(k.attack), in.useHeld = keys.isDown(k.use), in.pickHeld = keys.isDown(k.pick), in.dropHeld = keys.isDown(k.drop), in.swapHeld = keys.isDown(k.swap);
        Effects* effects = view.scene ? view.scene->effects.get() : nullptr;
        Recording* recording = view.ui.host.recording.get();
        if (session->state == State::Play && session->playerLoaded) {
            // 삼지창을 놓는 것과 때리는 것은 내 몸의 속도도 바꾼다
            view.play.tick([&](int id, const Writer& body) {
                net->send(id, body);
                if (id != int(out_::ATTACK)) return;
                if (Entity* target = game.entities.find(Reader(body.data).varint())) {
                    if (control.struck(*target, view.play.attackTicks()) && view.scene)
                        view.scene->particles.track(target->id, Particle{"minecraft:crit"});
                }
            }, in, [&](const InteractionEvent& e) {
                if (recording) recording->event(e);
                if (e.kind == InteractionEvent::Riptide) return control.riptide(e.strength);
                if (view.scene && view.scene->self) view.scene->self->event(e);
                if (effects) effects->interaction(e);
                if (e.kind == InteractionEvent::EditBlock || e.kind == InteractionEvent::EditMinecart)
                    edit::openEditor(view.ui.host, e, chat.commands);
                else if (!view.ui.now()) edit::handle(view.ui.host, e, game.textFiltering);
            });
        }
        // 조준과 공격은 이번 틱의 엔티티 보간보다 먼저 한다.
        view.eyes.tick(game, &control.body());
        ticking = true;
        if (recording) recording->tick(session->state == State::Play && session->playerLoaded);
        { PROFILE("게임 틱"); game.tick(); }
        ticking = false;
        if (session->state == State::Play && session->playerLoaded) {
            Sight::PlayerInput seen;
            seen.inPortal = effects && effects->inPortal();
            seen.loading = menus::isLoading(view.ui.now());
            seen.hideLightningFlashes = view.shell.options.hideLightningFlash;
            if (me && !me->removed) {
                seen.random = &me->random;
                seen.portalProcessed = true;
                if (game.sight.player.updatePortal(seen)) {
                    if (const Screen* screen = view.ui.now(); screen && screen->inPortal() != Screen::Portal::Keep) {
                        if (screen->inPortal() == Screen::Portal::Container) view.play.inventory.close(view.ui.host.send);
                        view.ui.open(nullptr);
                    }
                    if (effects && game.sight.player.trigger) effects->triggerPortal(game.sight.player.portalPitch);
                }
            }
            control.autoJump = view.shell.options.autoJump, control.sprintWindow = view.shell.options.sprintWindow;
            control.moved = [this, effects](const PlayerPhysics& p) { view.eyes.moved(p); if (effects) effects->playerTick(p); };
            control.tick(*net, moves, view.play);
            if (recording) recording->body(view.play, control.body());
            game.playerPhysics = &control.body();
            if (view.scene) view.scene->renderer.obstacles = [this] { return control.obstacles(); };
            game.see(seen);
        }
        constexpr int movementKeys = PlayerPhysics::Forward | PlayerPhysics::Backward | PlayerPhysics::Left | PlayerPhysics::Right | PlayerPhysics::Jump;
        tutorial.tick(session->playerLoaded && (moves & movementKeys) != 0);
        if (loading && session->playerLoaded) loading->sectionReady = true, loading.reset();
    }
    view.tick();
    const Options& o = view.shell.options;
    secure->onlyShowSecureChat = o.onlyShowSecureChat, secure->hideMatchedNames = o.get("hideMatchedNames") != "false";
    secure->receivePlayers = o.chatVisibility == 0 && view.game.chatAllowed, secure->receiveSystem = o.chatVisibility != 2, secure->delayMs = std::int64_t(o.chatDelay * 1000);
    chatTick++, secure->tick(chatTime());
    session->tick(false);
    extensions->tick();
} catch (const std::exception& e) {
    fail(e);
}

double Play::SmoothTurn::step(double delta, double time) {
    target += delta;
    double d = target - remaining;
    const double next = mth::lerp(0.5, last, d);
    if (d > 0 ? d > last : d < 0 && d < last) d = next;
    last = next;
    remaining += d * time;
    return d * time;
}

void Play::away(std::shared_ptr<Baked> words) {
    view.play.stopDestroy(view.ui.host.send);
#if MC >= 260400
    view.play.cancelUse(view.ui.host.send);
#endif
    if (extensions) extensions->away(true);
    behind = true;
    view.game.zoom = 1, view.game.tweaks = {};  // 앞에 있을 때 애드온이 옮긴 카메라
    view.rest(std::move(words));
}

void Play::back() try {
    behind = false;
    if (view.game.environment) {
        try { view.ui.applyPacks(packs->list()); }  // 뒤에 있는 동안 온 팩은 여기서 처음 읽는다
        catch (const std::exception& e) { logWarn("The server resource pack could not be used: %s", e.what()), packs->pop({}), view.load(), view.ui.refresh(); }
        registries = view.game.registryEpoch;
        spectate(view.game.cameraEntity());
    }
    unfocused = view.shell.millis(), lastTurn = std::chrono::steady_clock::now(), turnX = {}, turnY = {};
    if (extensions) extensions->away(false);
} catch (const std::exception& e) {
    fail(e);
}

void Play::idle() try {
    if (!session || ending) return;
    view.sent += net->outgoing.exchange(0), view.received += std::exchange(net->incoming, 0);
    packs->poll();
    if (packs->changed()) packs->apply([](const ServerPacks::List&) {});  // 받았다고 답한다. 읽는 것은 앞으로 올 때
    if (view.game.environment) registries = view.game.registryEpoch;
} catch (const std::exception& e) {
    fail(e);
}

void Play::frame() try {
    if (!session || ending) return;
    view.sent += net->outgoing.exchange(0), view.received += std::exchange(net->incoming, 0);
    packs->poll();
    Game& game = view.game;
    // 세계가 비어 있는 동안 앞으로 왔거나 팩을 다시 읽었으면 장면이 없거나 로비의 것이다
    const bool newWorld = game.environment && (registries != game.registryEpoch || !view.scene || !view.scene->self);
    // 다시 보기의 장면은 다 옮긴 다음에 짓는다. 아직 로비에 있으면 팩만 거기서 읽어 둔다
    const bool later = replay && (stage && stage != &view.ui ? !packs->changed() : replay->rushing);
    if (view.reel) view.reel->veiled = later && newWorld;
    if (later) {
    } else if (packs->changed()) {
        auto apply = [this] {
            try {
                packs->apply([this](const ServerPacks::List& extra) {
                    ScreenStack& ui = stage && stage->applyPacks ? *stage : view.ui;
                    ui.applyPacks(extra);
                    if (&ui != &view.ui) packs->lobbyChanged = !extra.empty();
                    else if (view.game.environment) registries = view.game.registryEpoch;
                });
            } catch (const std::exception& e) { fail(e); }
        };
        if (!game.environment || newWorld || !view.scene) apply();
        else if (!view.reloading()) view.whenCovered(apply);
    } else if (newWorld) {
        view.load(packs->list()), registries = game.registryEpoch;
    }
    if (!joined()) return;
    // Minecraft.runTick: 창을 떠난 지 0.5초가 지나면 일시 정지 화면
    const std::int64_t now = view.shell.millis();
    if (view.shell.window.focused() || !view.shell.options.pauseOnLostFocus || !joined() || reel.film) unfocused = now;
    else if (now - unfocused > 500 && !view.ui.now()) pause();
#if MC >= 260400
    else if (now - unfocused > 500) view.play.cancelUse(view.ui.host.send);  // Minecraft.pauseGame 은 다른 화면이 떠 있어도 쓰던 것을 그만둔다
#endif
    if (hold && !view.ui.now()) askTransfer();  // 서버가 그 위에 띄운 것을 닫았다
    extensions->frame(replay ? reel.time : double(now) / 1000);
    const Options& o = view.shell.options;
    const auto frameTime = std::chrono::steady_clock::now();
    const double dt = std::chrono::duration<double>(frameTime - lastTurn).count();
    lastTurn = frameTime;
    // 줌 (addons/basics): 누르는 동안 부드럽게 당기고, 휠로 배율을 바꾸고, 그만큼 마우스를 늦춘다. 그 애드온을 켜지 않았으면 키가 없다
    const int zoomKey = keysOf(o.keys).zoom;
    const bool zooming = zoomKey >= 0 && o.keys.isDown(zoomKey);
    if (zoomKey >= 0 && !zooming) zoomTo = o.extra("zoom");
    if (const double goal = zooming ? zoomTo : 1; baseZoom != goal) {
        baseZoom *= std::pow(goal / baseZoom, 1 - std::exp(-18 * dt));
        if (std::abs(baseZoom / goal - 1) < .001) baseZoom = goal;
    }
    game.zoom = baseZoom, game.tweaks = {};
    double sensitivity = baseZoom;
    if (addons::Controls::lens) {
        auto lens = addons::Controls::lens(ViewClock::now());
        game.zoom *= lens.magnification, game.tweaks = std::move(lens.view);
        sensitivity /= lens.mouse;
    }
    if ((o.smoothCamera || view.ui.turnX != 0 || view.ui.turnY != 0) && view.shell.window.mouseGrabbed() && view.shell.window.focused()) {
        const double k = PlayerControl::mouseScale(o.mouseSensitivity);
        double dx = view.ui.turnX * k, dy = view.ui.turnY * k;
        if (o.smoothCamera) {
            dx = turnX.step(dx, dt * k), dy = turnY.step(dy, dt * k);
        } else if (view.eyes.firstPerson(game) && game.scoping) dx /= 8, dy /= 8;
        dx /= sensitivity, dy /= sensitivity;
        tutorial.mouse(dx, dy);
        if (o.invertXMouse) dx = -dx;
        if (o.invertYMouse) dy = -dy;
        if ((dx != 0 || dy != 0) && !(addons::Controls::turn && addons::Controls::turn(dx * PlayerControl::kTurn, dy * PlayerControl::kTurn)) && !game.replaying) control.turn(dx, dy);
    }
} catch (const std::exception& e) {
    fail(e);
}

}  // namespace mc
