// dev/tools/oracle.sh Signing build/signing/oracle.bin
// OUT=build/signing ./build.sh verify_signing && ./build/signing/verify_signing.exe
// dev/tools/oracle.sh Signing build/signing/oracle.bin build/signing/cpp.bin
#include "../chat_signing.h"
#include "../account.h"
#include "../chat_link.h"
#include "../entity_packets.h"
#include "../gen/packet_ids.h"
#include "../widgets.h"

#include <fstream>
#include <iostream>

namespace {
using namespace mc;
using namespace mc::signing;

Bytes block(Reader& reader) {
    const int size = reader.varint();
    const auto* p = reader.take(std::size_t(size));
    return {p, p + size};
}

struct Checks {
    std::map<std::string, std::pair<int, int>> groups;
    int failed = 0;
    void check(const char* group, bool ok, int row = -1) {
        auto& count = groups[group];
        ++count.second;
        if (ok) ++count.first;
        else if (++failed <= 20) std::cerr << group << " failed at " << row << '\n';
    }
    int report() const {
        int total = 0;
        for (const auto& [group, counts] : groups) {
            std::cout << group << " " << counts.first << "/" << counts.second << '\n';
            total += counts.second;
        }
        std::cout << "total " << total - failed << "/" << total << '\n';
        return failed ? 1 : 0;
    }
};

struct Fixture {
    Uuid sender, session;
    std::int64_t now, expires, refresh;
    std::string response, cache;
    Bytes service, update, commands, info, registry;
    explicit Fixture(Reader& r) : sender(r.uuid()), session(r.uuid()), now(r.i64()), expires(r.i64()), refresh(r.i64()),
        response(r.utf()), cache(r.utf()), service(block(r)), update(block(r)), commands(block(r)), info(block(r)), registry(block(r)) {}
};

void checkKeys(Checks& t, const Fixture& f, const ProfileKeyPair& pair) {
    t.check("times", pair.publicKey.expiresAt == f.expires && pair.refreshedAfter == f.refresh);
    t.check("times", !pair.expired(f.expires) && pair.expired(f.expires + 1));
    t.check("times", !pair.dueRefresh(f.refresh) && pair.dueRefresh(f.refresh + 1));
    const PublicKey service(f.service);
    t.check("certificate", service.verifyProfile(f.sender, pair.publicKey));
    t.check("certificate", !service.verifyProfile(f.session, pair.publicKey));
    auto changed = pair.publicKey;
    ++changed.expiresAt;
    t.check("certificate", !service.verifyProfile(f.sender, changed));
    changed = pair.publicKey;
    changed.signature.back() ^= 1;
    t.check("certificate", !service.verifyProfile(f.sender, changed));
    const auto cache = ProfileKeyPair::parse(f.cache);
    t.check("cache", cache.publicKey.key == pair.publicKey.key && cache.sign(f.service) == pair.sign(f.service));
    const auto root = std::filesystem::path("build/signing");
    pair.save(root, f.sender);
    const auto copy = ProfileKeyPair::load(root, f.sender);
    t.check("cache", copy && copy->sign(f.update) == pair.sign(f.update) && copy->refreshedAfter == f.refresh
            && service.verifyProfile(f.sender, copy->publicKey));
    t.check("cache", !ProfileKeyPair::load(root, f.session));
}

void checkRefresh(Checks& t, const Fixture& f) {
    ProfileKeys store(f.sender, "build/signing");
    int requests = 0;
    auto unavailable = [&]() -> std::string { ++requests; throw std::runtime_error("unavailable"); };
    t.check("refresh", store.prepare(f.now, unavailable).has_value() && requests == 0);
    t.check("refresh", !store.shouldRefresh(f.refresh) && store.shouldRefresh(f.refresh + 1));
    t.check("refresh", store.prepare(f.refresh + 1, unavailable).has_value() && requests == 1);
    t.check("refresh", !store.shouldRefresh(f.refresh + 3600001) && store.shouldRefresh(f.refresh + 3600002));
    t.check("refresh", !store.prepare(f.expires + 1, unavailable) && requests == 2);
    ProfileKeys empty(f.sender), fresh(f.sender);
    t.check("refresh", !empty.prepare(f.expires + 1, [&] { return f.response; }));
    t.check("refresh", fresh.prepare(f.now, [&] { return f.response; }).has_value());
    for (auto field : {"privateKey", "publicKey", "publicKeySignatureV2", "expiresAt", "refreshedAfter"}) {
        auto corrupt = f.response;
        const auto begin = corrupt.find('"', corrupt.find(':', corrupt.find(std::string("\"") + field + "\""))) + 1;
        corrupt[begin] = '!';
        bool rejected = false;
        try { ProfileKeyPair::parse(corrupt); } catch (const std::runtime_error&) { rejected = true; }
        t.check("invalid JSON fields", rejected);
    }
}

void checkAccount(Checks& t, const Fixture& f) {
    using namespace account;
    constexpr auto token = "dummy";
    auto transport = [&](const Request& req) -> HttpReply {
        const bool post = req.method == "POST";
        t.check("request", req.contentType == (post ? "application/json; charset=utf-8" : ""));
        if (req.url == "https://discovery.minecraftservices.com/minecraft/client") {
            t.check("request", req.authorization.empty() && req.method == "GET");
            return {200, R"({"discovery":{"player":{"endpoints":{
                "getCertificates":{"uri":"https://api.minecraftservices.com/player/certificates"},
                "getAttributes":{"uri":"https://api.minecraftservices.com/player/attributes"},
                "getBlocklist":{"uri":"https://api.minecraftservices.com/privacy/blocklist"}}},
                "authentication":{"endpoints":{"getPublicKeys":{"uri":"https://api.minecraftservices.com/publickeys"}}}}})"};
        }
        if (req.url == "https://api.minecraftservices.com/publickeys") {
            t.check("request", req.authorization.empty() && req.method == "GET");
            return {200, R"({"playerCertificateKeys":[{"publicKey":"AQID"}],"profilePropertyKeys":[{"publicKey":"BQYH"}]})"};
        }
        t.check("request", req.authorization == "Bearer dummy");
        if (req.url == "https://api.minecraftservices.com/player/certificates" && post) return {200, f.response};
        if (req.url == "https://api.minecraftservices.com/player/attributes" && req.method == "GET")
            return {200, R"({"privileges":{"onlineChat":{"enabled":false},"multiplayerServer":{"enabled":true}},
                "chatPreferences":{"textCommunication":"FRIENDS_ONLY"},"profanityFilterPreferences":{"profanityFilterOn":true},
                "banStatus":{"bannedScopes":{"MULTIPLAYER":{"reason":"test","expires":"2027-01-01T00:00:00Z"}}}})"};
        if (req.url == "https://api.minecraftservices.com/privacy/blocklist" && req.method == "GET")
            return {200, R"({"blockedProfiles":["aAbBccDdee0000000000000000000000","00000000-0000-0000-0000-000000000001",
                "00000000-0000-0000-0000-000000000000","00000000000000000000000000000001"]})"};
        return {404, {}};
    };
    const auto urls = discover(transport);
    t.check("account", certificates(token, transport, urls) == f.response);
    t.check("account", certificateKeys(transport, urls) == std::vector<Bytes>{{1, 2, 3}});
    auto a = attributes(token, transport, urls);
    t.check("account", a.chatAllowed && a.chatFriendsOnly && a.profanityFilter && a.serversAllowed
            && !a.allowsMultiplayer() && a.multiplayerBan && a.multiplayerBan->reason == "test");
    const auto list = blocklist(token, transport, urls);
    Uuid single{};
    single.back() = 1;
    t.check("account", list.size() == 2 && list.contains(single) && list.contains({0xaa,0xbb,0xcc,0xdd,0xee}) && !list.contains({}));
    auto none = [](const Request&) { return HttpReply{204, {}}; };
    t.check("account", certificates(token, none).empty() && !attributes(token, none).chatAllowed && !blocklist(token, none).size());
    auto allowed = attributes(token, [](const Request&) {
        return HttpReply{200, R"({"privileges":{"onlineChat":{"enabled":true},"multiplayerServer":{"enabled":true}}})"};
    });
    t.check("account", allowed.chatAllowed && !allowed.chatFriendsOnly && allowed.allowsMultiplayer());
    auto reject = [&](const auto& run, int status) {
        bool failed = false;
        try { run(); } catch (const Error& e) {
            failed = e.status == status && std::string_view(e.what()).find(token) == std::string_view::npos;
        }
        t.check("account errors", failed);
    };
    int calls = 0;
    auto fail = [&](const Request& req) -> HttpReply { ++calls; throw std::runtime_error(req.authorization); };
    reject([&] { certificates("", fail); }, 0);
    reject([&] { blocklist("x\r\ny", fail); }, 0);
    auto changed = urls;
    changed.attributes = "https://api.minecraftservices.com.invalid/player/attributes";
    reject([&] { attributes(token, fail, changed); }, 0);
    t.check("account errors", !calls);
    reject([&] { attributes(token, fail); }, 0);
    reject([&] { attributes(token, [](const Request& req) { return HttpReply{401, req.authorization}; }); }, 401);
    reject([&] { blocklist(token, [](const Request&) { return HttpReply{200, R"({"blockedProfiles":["oops"]})"}; }); }, 0);
    reject([&] { attributes(token, [](const Request&) { return HttpReply{200, "[]"}; }); }, 0);
}

namespace in = packets::play_in;
namespace out = packets::play_out;

struct Harness {
    Chat chat;
    const Language& language;
    int sent = -1, sentCount = 0, shown = 0;
    Bytes packet;
    Message last;
    Time time;
    Harness(const Fixture& f, const Registries& reg, const Language& lang, bool roots = true)
        : chat(reg, roots ? std::vector<Bytes>{f.service} : std::vector<Bytes>{}), language(lang), time{f.now, 10000, 100} {
        chat.send = [&](int id, const Writer& w) { sent = id; packet = w.data; ++sentCount; };
        chat.display = [&](Message&& m) { ++shown; last = std::move(m); };
        chat.reset(true, true);
    }
    bool feed(int id, const Bytes& b) { return chat.receive(id, Reader(b), language, time); }
};

bool correctTag(const Message& m) {
    if (m.trust == Trust::Secure) return !m.tag;
    if (!m.tag || !m.tag->tooltip) return false;
    const auto& tag = *m.tag;
    if (m.trust == Trust::Modified) {
        const auto& parts = tag.tooltip->extra;
        return tag.modified && tag.color == 0x606060 && parts.size() == 3 && parts[0].text == "chat.tag.modified" &&
            parts[1].text == "\n" && parts[2].style.color == 0xaaaaaa;
    }
    if (tag.modified) return false;
    if (m.trust == Trust::Invalid) return tag.tooltip->text == "chat.tag.error" && tag.color == 0xff5555;
    return tag.color == 0xd0d0d0 && tag.tooltip->text == (m.trust == Trust::System ? "chat.tag.system" : "chat.tag.not_secure");
}

struct Row {
    std::string text;
    Stamp stamp;
    std::string command, name;
    Bytes payload;
    Signature java;
    Bytes sent, received;
    Trust trust;
    bool shown;
    Bytes deletion;
    explicit Row(Reader& r) : text(r.utf()), stamp{r.i64(), r.i64()}, command(r.utf()), name(r.utf()), payload(block(r)) {
        std::memcpy(java.data(), r.take(java.size()), java.size());
        sent = block(r);
        received = block(r);
        trust = Trust(r.u8());
        shown = r.boolean();
        deletion = block(r);
    }
};

void scenarios(Checks& t, const Fixture& f, Reader& r, const Registries& reg, const Language& lang) {
    const int count = r.varint();
    t.check("scenario count", count == 8);
    for (int i = 0; i < count; ++i) {
        auto name = r.utf();
        auto info = block(r);
        Harness normal(f, reg, lang), secure(f, reg, lang);
        secure.chat.onlyShowSecureChat = true;
        normal.feed(in::PLAYER_INFO_UPDATE, info);
        secure.feed(in::PLAYER_INFO_UPDATE, info);
        for (int n = r.varint(); n > 0; --n) {
            auto packet = block(r);
            const bool valid = r.boolean();
            for (Harness* h : {&normal, &secure}) {
                const auto value = r.u8();
                const auto trust = valid ? Trust(value) : Trust::Invalid;
                const bool hide = h == &secure && trust == Trust::NotSecure;
                int before = h->shown;
                h->feed(in::PLAYER_CHAT, packet);
                bool matches = h->shown == before + int(!hide);
                if (!hide) matches = matches && h->last.trust == trust && correctTag(h->last)
                    && h->last.signature.has_value() == valid;
                t.check(h == &secure ? "secure only" : "validation", matches, i * 10 + n);
                if (!matches) std::cerr << "scenario " << name << '\n';
            }
        }
    }
}

void chain(Checks& t, const Fixture& f, Reader& r, const ProfileKeyPair& pair, Game& game, const Language& lang,
           std::ostream& cpp) {
    Harness h(f, game.registries, lang);
    h.feed(in::PLAYER_INFO_UPDATE, f.info);
    auto& chat = h.chat;
    t.check("session", chat.setKeyPair(f.sender, pair, f.session) && h.sent == out::CHAT_SESSION_UPDATE && h.packet == f.update);
    t.check("session", !chat.setKeyPair(f.sender, pair) && h.sentCount == 1);
    Commands commands;
    commands.handle(in::COMMANDS, Reader(f.commands), game);
    const std::string execute = "execute as @s run say hi";
    t.check("unsigned command", !commands.needsSigning(game, execute));
    chat.sendCommand(execute, {});
    t.check("unsigned command", h.sent == out::CHAT_COMMAND && h.packet == Writer().utf(execute).data);
    const PublicKey verifier(pair.publicKey.key);
    const int rows = r.varint();
    t.check("chain length", rows == 192);
    for (int i = 0; i < rows; ++i) {
        Row a(r);
        const auto payload = chat.nextPayload(a.text, a.stamp);
        t.check("payload", payload == a.payload, i);
        t.check("Java to C++", verifier.verify(payload, a.java), i);
        const bool command = !a.command.empty();
        if (command) {
            t.check("command parser", commands.needsSigning(game, a.command), i);
            chat.sendCommand(a.command, {{a.name, a.text}}, a.stamp);
        } else chat.sendChat(a.text, a.stamp);
        t.check(command ? "command bytes" : "chat bytes", h.sent == (command ? out::CHAT_COMMAND_SIGNED : out::CHAT)
                && h.packet == a.sent, i);
        Reader sent(h.packet);
        sent.utf();
        sent.take(16);
        if (command) {
            if (sent.varint() != 1 || sent.utf() != a.name) throw ProtocolError("command");
        } else if (!sent.boolean()) throw ProtocolError("signature");
        const auto* signature = sent.take(a.java.size());
        t.check("signature bytes", !std::memcmp(signature, a.java.data(), a.java.size()), i);
        cpp.write(reinterpret_cast<const char*>(signature), std::streamsize(a.java.size()));
        const int before = h.shown;
        h.feed(in::PLAYER_CHAT, a.received);
        t.check("display", h.shown == before + int(a.shown) && (!a.shown ||
                (h.last.signature && *h.last.signature == a.java && h.last.trust == a.trust && correctTag(h.last))), i);
        if (a.shown && a.trust == Trust::Modified)
            t.check("modified tooltip", h.last.tag && h.last.tag->tooltip && h.last.tag->tooltip->extra.size() == 3 &&
                    h.last.tag->tooltip->extra[2].text == a.text, i);
        if (i % 13 == 5) {
            bool filtered = false;
            for (const auto& part : flatten(h.last.text, lang)) {
                if (part.text == u"#" && part.style.color == 0x555555 && part.style.hoverEvent) filtered = true;
            }
            t.check("partial filter", filtered, i);
        }
        if (!a.deletion.empty()) {
            auto id = h.last.id;
            auto tick = h.time.tick;
            h.feed(in::DELETE_CHAT, a.deletion);
            h.time.tick += 59;
            chat.tick(h.time);
            bool waited = h.shown == before + int(a.shown);
            ++h.time.tick;
            chat.tick(h.time);
            t.check("delete", waited && h.shown == before + 2 * int(a.shown) && (!a.shown ||
                (h.last.replace && h.last.tick == tick && h.last.id == id && !h.last.signature && h.last.text.text == "chat.deleted_marker" &&
                 h.last.text.style.color == 0xaaaaaa && h.last.text.style.italic == true && correctTag(h.last))), i);
        }
    }
}

void events(Checks& t, const Fixture& f, Reader r, const ProfileKeyPair& pair, const Registries& reg, const Language& lang) {
    if (r.varint() < 66) throw ProtocolError("chain length");
    const Reader whole = r;
    Row first(r);
    auto checkError = [&](int packet, const Bytes& data, const char* key) {
        Harness h(f, reg, lang);
        bool caught = false;
        try { h.feed(packet, data); } catch (const ProtocolError& e) { caught = std::string_view(e.what()) == key; }
        t.check("disconnect", caught);
    };
    checkError(in::DELETE_CHAT, {1}, "multiplayer.disconnect.invalid_packet");
    checkError(in::DELETE_CHAT, {129, 1}, "multiplayer.disconnect.invalid_packet");
    auto broken = first.received;
    broken.front() = 1;
    checkError(in::PLAYER_CHAT, broken, "multiplayer.disconnect.bad_chat_index");
    Harness unknown(f, reg, lang), fallback(f, reg, lang, false);
    unknown.feed(in::PLAYER_CHAT, first.received);
    t.check("unknown", unknown.last.trust == Trust::Invalid && correctTag(unknown.last));
    fallback.feed(in::PLAYER_INFO_UPDATE, f.info);
    fallback.feed(in::PLAYER_CHAT, first.received);
    t.check("fallback", !fallback.chat.enforced() && fallback.last.trust == Trust::NotSecure && !fallback.last.signature);
    fallback.chat.reset(false, false);
    t.check("fallback", !fallback.chat.online() && !fallback.chat.setKeyPair(f.sender, pair));
    fallback.chat.sendChat("test", {1, 2});
    t.check("fallback", fallback.packet == Writer().utf("test").i64(1).i64(2).boolean(false).varint(0).u8(0).u8(0).u8(0).u8(1).data);
    fallback.chat.sendCommand("say hello", {{"message", "hello"}}, {1, 2});
    t.check("fallback", fallback.sent == out::CHAT_COMMAND_SIGNED &&
        fallback.packet == Writer().utf("say hello").i64(1).i64(2).varint(0).varint(0).u8(0).u8(0).u8(0).u8(1).data);

    Harness h(f, reg, lang);
    h.feed(in::PLAYER_INFO_UPDATE, f.info);
    h.chat.delayMs = 500;
    h.feed(in::PLAYER_CHAT, first.received);
    t.check("queue", !h.shown && h.chat.queued() == 1);
    h.feed(in::DELETE_CHAT, {1});
    h.chat.tick(h.time);
    t.check("queue", !h.shown && !h.chat.queued());
    h.feed(in::START_CONFIGURATION, {});
    t.check("queue", !h.sentCount);
    h.chat.blocked = [&](const Uuid& u) { return u == f.sender; };
    const auto system = Writer().u8(Nbt::String).u16(11).raw("<Tester> hi", 11).boolean(false).data;
    h.feed(in::SYSTEM_CHAT, system);
    t.check("system", !h.shown);
    h.chat.hideMatchedNames = false;
    h.feed(in::SYSTEM_CHAT, system);
    t.check("system", h.shown == 1 && correctTag(h.last) && h.last.trust == Trust::System && !h.last.overlay);
    h.chat.receiveSystem = false;
    h.feed(in::SYSTEM_CHAT, system);
    t.check("system", h.shown == 1);
    auto overlay = system;
    overlay.back() = 1;
    h.feed(in::SYSTEM_CHAT, overlay);
    t.check("system", h.shown == 2 && h.last.overlay && !h.last.tag);
    h.chat.delayMs = 0;
    for (int i = 1; i <= 65; ++i) h.feed(in::PLAYER_CHAT, Row(r).received);
    t.check("ack", h.shown == 2 && h.sentCount == 1 && h.sent == out::CHAT_ACK && h.packet == Bytes{65});
    h.feed(in::PLAYER_CHAT, Row(r).received);
    h.feed(in::START_CONFIGURATION, {});
    t.check("ack", h.sentCount == 2 && h.sent == out::CHAT_ACK && h.packet == Bytes{1});

    // 다시 보기: 앞의 40개가 없는 기록. 없는 서명을 가리키는 말도 끊지 않고 보이고, 가리키는 것이 모두 뒤에 온 것이면 다시 확인된다
    Harness late(f, reg, lang);
    late.chat.partial = true;
    late.feed(in::PLAYER_INFO_UPDATE, f.info);
    Reader tail = whole;
    int unsure = 0, sure = 0, wrongly = 0;
    for (int i = 0; i < 192; ++i) {
        const Row a(tail);
        if (i < 40) continue;
        const int before = late.shown;
        late.feed(in::PLAYER_CHAT, a.received);
        if (late.shown == before) { wrongly += a.shown; continue; }
        const bool checked = late.last.signature.has_value();
        checked ? ++sure : ++unsure;
        wrongly += checked ? late.last.trust != a.trust : late.last.trust != Trust::NotSecure;
        if (!checked && unsure == 1) {  // 확인하지 못한 말도 서버가 지우라고 하면 지워진다
            Reader said(a.received);
            said.varint(), said.uuid(), said.varint(), said.boolean();
            const auto id = late.last.id;
            late.time.tick += 100;
            late.feed(in::DELETE_CHAT, Writer().varint(0).raw(said.take(256), 256).data);
            t.check("late deletion", late.last.replace && late.last.id == id);
        }
    }
    std::cout << "late chat " << unsure << ' ' << sure << ' ' << wrongly << '\n';
    t.check("late", unsure > 0 && sure > 0 && !wrongly);

    Harness other(f, reg, lang);
    other.feed(in::PLAYER_INFO_UPDATE, f.info);
    other.feed(in::PLAYER_INFO_REMOVE, Writer().varint(1).uuid(f.sender).data);
    other.feed(in::PLAYER_CHAT, first.received);
    t.check("remove player", other.last.trust == Trust::Invalid);
    auto info = f.info;
    info[2] ^= 1;
    auto wrong = first.received;
    wrong[1] ^= 1;
    for (bool enforce : {false, true}) {
        other.chat.reset(true, enforce);
        other.feed(in::PLAYER_INFO_UPDATE, info);
        other.feed(in::PLAYER_CHAT, wrong);
        t.check("profile mismatch", other.last.trust == (enforce ? Trust::Invalid : Trust::NotSecure));
    }
}
}  // namespace

int main(int argc, char** argv) try {
    std::ifstream in(argc > 1 ? argv[1] : "build/signing/oracle.bin", std::ios::binary);
    if (!in) throw std::runtime_error("oracle");
    const Bytes data(std::istreambuf_iterator<char>{in}, {});
    Reader r(data);
    Checks t;
    const Fixture f(r);
    const auto pair = ProfileKeyPair::parse(f.response);
    checkKeys(t, f, pair);
    checkRefresh(t, f);
    checkAccount(t, f);
    auto game = std::make_unique<Game>("data", nullptr);
    game->registries.readRegistryData(Reader(f.registry));
    const auto lang = Language::load(Resources({Pack::open("dev/ref/vanilla")}), "en_us");
    std::ofstream cpp(argc > 2 ? argv[2] : "build/signing/cpp.bin", std::ios::binary);
    try {
        events(t, f, r, pair, game->registries, lang);
        chain(t, f, r, pair, *game, lang, cpp);
        cpp.close();
        t.check("output", bool(cpp));
        scenarios(t, f, r, game->registries, lang);
    } catch (const ProtocolError& e) {
        std::cerr << "패킷 검사 중 오류 " << e.what() << '\n';
        return 1;
    }
    t.check("fixture", !r.remaining());
    return t.report();
} catch (const std::exception&) {
    std::cerr << "서명 검사 중 예외 발생\n";
    return 1;
}
