#include "chat_signing.h"

#include "crypto.h"
#include "entity_packets.h"
#include "gen/packet_ids.h"
#include "widgets.h"

#include <algorithm>
#include <chrono>

namespace mc::signing {
namespace {

namespace in = packets::play_in;
namespace out = packets::play_out;
constexpr int window = 20;

bool passed(std::int64_t now, std::int64_t start, std::int64_t duration) {
    return start <= INT64_MAX - duration && now > start + duration;
}

Uuid sessionId() {
    const auto random = randomBytes(16);
    Uuid id;
    std::copy(random.begin(), random.end(), id.begin());
    id[6] = (id[6] & 15) | 64;
    id[8] = (id[8] & 63) | 128;
    return id;
}

Writer startPayload(const Uuid& profile, const Uuid& session, int index,
                    std::string_view text, Stamp stamp, int count) {
    Writer w;
    w.data.reserve(64 + text.size() + sizeof(Signature) * count);
    // 패킷과 달리 버전·번호·길이는 고정 4바이트, 시각은 음수도 내림한 초다.
    const auto seconds = stamp.timestamp / 1000 - (stamp.timestamp % 1000 < 0);
    w.i32(1).uuid(profile).uuid(session).i32(index).i64(stamp.salt).i64(seconds)
        .i32(int(text.size())).raw(text.data(), text.size()).i32(count);
    return w;
}

void writeSignature(Writer& w, const Signature& sig) {
    w.raw(sig.data(), sig.size());
}

Signature readSignature(Reader& r) {
    Signature sig;
    std::memcpy(sig.data(), r.take(sig.size()), sig.size());
    return sig;
}

struct LastSeen {
    struct Slot {
        Signature value;
        bool shown = false, pending = false;
        std::uint8_t checksum = 0;
    };
    std::array<Slot, window> slots{};
    std::optional<Signature> previous;
    int tail = 0, offset = 0;

    void ack(Chat& chat) {
        if (!offset) return;
        Writer w;
        w.varint(offset);
        offset = 0;
        chat.send(out::CHAT_ACK, w);
    }

    void add(Chat& chat, const Signature& sig, bool shown) {
        if (previous && *previous == sig) return;
        previous = sig;
        auto& slot = slots[tail];
        tail = (tail + 1) % window;
        slot.pending = slot.shown = shown;
        if (shown) {
            slot.value = sig;
            std::uint8_t sum = 1;
            for (auto b : sig) sum = std::uint8_t(sum * 31 + b);
            slot.checksum = sum;
        }
        if (++offset > 64) ack(chat);
    }

    void ignore(const Signature& sig) {
        for (auto& slot : slots) if (slot.pending && slot.value == sig) {
            slot.shown = slot.pending = false;
            break;
        }
    }

    Bytes payload(const Uuid& sender, const Uuid& session, int index, std::string_view text, Stamp stamp) const {
        int count = 0;
        for (const auto& slot : slots) count += slot.shown;
        auto w = startPayload(sender, session, index, text, stamp, count);
        for (int i = 0; i < window; ++i) {
            const auto& slot = slots[(i + tail) % window];
            if (slot.shown) writeSignature(w, slot.value);
        }
        return std::move(w.data);
    }

    void update(Writer& w) {
        int mask = 0;
        std::uint8_t sum = 1;
        for (int i = 0; i < window; ++i) {
            auto& slot = slots[(i + tail) % window];
            if (!slot.shown) continue;
            slot.pending = false;
            mask |= 1 << i;
            sum = std::uint8_t(sum * 31 + slot.checksum);
        }
        w.varint(offset).u8(mask).u8(mask >> 8).u8(mask >> 16).u8(sum ? sum : 1);
        offset = 0;
    }
};

struct SignatureCache {
    // 이동하는 것은 번호뿐이다. 한 패킷의 모든 참조를 푼 뒤에야 덮어쓴다.
    std::array<Signature, 128> data;
    std::array<std::uint8_t, 128> order{};
    int used = 0;

    Signature read(Reader& r, int* lost = nullptr) const {  // lost: 없는 것을 가리켜도 된다. 센 수를 적은 빈 서명을 준다 (서로 달라야 자리가 밀리지 않는다)
        const int id = r.varint();
        if (!id) return readSignature(r);
        if (id > used && lost) {
            Signature none{};
            for (std::size_t i = 0, n = std::size_t(++*lost); i < 4; i++) none[none.size() - 1 - i] = std::uint8_t(n >> i * 8);
            return none;
        }
        if (id < 0 || id > used) throw ProtocolError("multiplayer.disconnect.invalid_packet");
        return data[order[id - 1]];
    }
    static bool missing(const Signature& s) { return std::all_of(s.begin(), s.end() - 4, [](auto b) { return !b; }); }

    void push(const Signature* entries, int count) {
        if (!count) return;
        int end = count, free = 0;
        std::array<std::uint8_t, 128> next;
        for (int i = 0; i < used; ++i) {
            const auto slot = order[i];
            if (end == int(order.size()) || (end > i && std::find(entries, entries + count, data[slot]) != entries + count))
                next[free++] = slot;
            else next[end++] = slot;
        }
        while (free < count) next[free++] = std::uint8_t(used++);
        for (int i = 0; i < count; ++i) data[next[i]] = entries[count - 1 - i];
        std::copy_n(next.begin(), used, order.begin());
    }
};

struct Mask {
    int type = 0;
    Bytes bits;
    void read(Reader& r) {
        type = r.varint();
        if (type != 1 && type != 2) type = 0;
        if (type != 2) return;
        // 26.3의 BIT_SET은 BitSet.toByteArray()의 낮은 바이트부터 온다.
        int n = wire::count(r);
        const auto* bytes = r.take(std::size_t(n));
        while (n && !bytes[n - 1]) --n;
        bits.assign(bytes, bytes + n);
    }
    bool test(std::size_t i) const {
        return i / 8 < bits.size() && (bits[i / 8] >> (i % 8) & 1);
    }
    Component apply(std::u16string_view text) const {
        Component result;
        for (std::size_t i = 0, j; i < text.size(); i = j) {
            const bool masked = test(i);
            for (j = i + 1; j < text.size() && test(j) == masked; ++j) {}
            Component part = Component::literal(masked ? std::string(j - i, '#') : widgets::utf8(text.substr(i, j - i)));
            if (masked) {
                static const auto hover = Component::fromJson(Json::parse(
                    R"({"text":"","hover_event":{"action":"show_text","value":{"translate":"chat.filtered"}}})")).style.hoverEvent;
                part.style.color = 0x555555;
                part.style.hoverEvent = hover;
            }
            result.extra.push_back(std::move(part));
        }
        return result;
    }
};

bool equalComponent(const Component& a, const Component& b) {
    auto same = [](const auto& x, const auto& y) {
        return x.size() == y.size() && std::equal(x.begin(), x.end(), y.begin(), equalComponent);
    };
    return a.type == b.type && a.text == b.text && a.style == b.style && a.fallback == b.fallback
        && (a.object == b.object || (a.object && b.object && *a.object == *b.object))
        && same(a.with, b.with) && same(a.extra, b.extra);
}

struct Remote {
    Uuid session;
    std::int64_t expires;
    PublicKey key;
    bool valid = true;
    int lastIndex = 0;
    std::int64_t lastTimestamp = 0;
    std::optional<Signature> previous;
    std::optional<Component> lastUnsigned;
    Mask lastFilter;

    Remote(const Uuid& id, const ProfilePublicKey& profile) : session(id), expires(profile.expiresAt), key(profile.key) {}

    bool validate(const Uuid& sender, int index, const std::optional<Signature>& sig, std::string_view text,
                  Stamp stamp, const Signature* seen, int count, const std::optional<Component>& decoration,
                  const Mask& filter, std::int64_t now) {
        if (!valid || !sig || passed(now, expires, 8 * 3600000)) return valid = false;
        auto w = startPayload(sender, session, index, text, stamp, count);
        for (int i = 0; i < count; ++i) writeSignature(w, seen[i]);
        if (!key.verify(w.data, *sig)) return valid = false;
        // 누락은 허용한다. 동일 번호는 밀리초·장식·필터까지 같은 재전송만 허용한다.
        if (previous && index <= lastIndex) {
            valid = index == lastIndex && *previous == *sig && lastTimestamp == stamp.timestamp
                && lastFilter.type == filter.type && lastFilter.bits == filter.bits
                && bool(decoration) == bool(lastUnsigned) && (!decoration || equalComponent(*decoration, *lastUnsigned));
            return valid;
        }
        previous = sig;
        lastIndex = index;
        lastTimestamp = stamp.timestamp;
        lastUnsigned = decoration;
        lastFilter = filter;
        return true;
    }
};

Style chatStyle(Nbt n) {
    Nbt empty;
    empty.type = Nbt::String;
    n.fields.emplace_back("text", std::move(empty));
    return Component::fromNbt(n).style;
}

struct Decoration {
    std::string translation;
    std::vector<int> parameters;
    Style style;
    Component sender, target;

    void direct(Reader& r) {
        translation = r.utf();
        for (int i = wire::count(r); i > 0; --i) parameters.push_back(r.varint());
        style = chatStyle(Nbt::read(r));
    }

    Decoration(Reader& r, const Registries& registries) {
        const int id = r.varint();
        if (id == 0) {
            direct(r);
            Decoration narration;
            narration.direct(r);
        } else {
            const auto* type = id > 0 ? registries.value("minecraft:chat_type", id - 1) : nullptr;
            const auto* chat = type ? type->find("chat") : nullptr;
            if (!chat) throw ProtocolError("채팅 종류가 레지스트리에 없음");
            translation = chat->string("translation_key");
            if (auto* params = chat->find("parameters"))
                for (const auto& p : params->list) parameters.push_back(p.text == "content" ? 2 : p.text == "target" ? 1 : 0);
            if (auto* s = chat->find("style")) style = chatStyle(*s);
        }
        sender = Component::fromNbt(Nbt::read(r));
        if (r.boolean()) target = Component::fromNbt(Nbt::read(r));
    }

    Component decorate(const Component& content) const {
        Component result = Component::translatable(translation);
        result.style = style;
        result.with.reserve(parameters.size());
        for (auto p : parameters) result.with.push_back(p == 2 ? content : p == 1 ? target : sender);
        return result;
    }
private:
    Decoration() = default;
};

Trust evaluate(const Component& decorated, const std::optional<Component>& original, const Language& language,
               std::u16string_view signedText, bool secure) {
    if (!secure) return Trust::NotSecure;
    std::u16string visible;
    for (const auto& part : flatten(decorated, language)) visible += part.text;
    if (visible.find(signedText) == visible.npos) return Trust::Modified;
    if (original) for (const auto& part : flatten(*original, language)) {
        const auto& font = part.style.font;
        if (font && (font->kind != FontDescription::Resource || font->id != "minecraft:default")) return Trust::Modified;
    }
    return Trust::Secure;
}

std::optional<HudInput::Tag> messageTag(Trust trust, const std::string& original = {}) {
    HudInput::Tag tag;
    switch (trust) {
        case Trust::Secure: return {};
        case Trust::System: tag.tooltip = Component::translatable("chat.tag.system"); break;
        case Trust::NotSecure: tag.tooltip = Component::translatable("chat.tag.not_secure"); break;
        case Trust::Invalid:
            tag.color = 0xff5555;
            tag.tooltip = Component::translatable("chat.tag.error");
            break;
        case Trust::Modified: {
            tag.color = 0x606060;
            tag.modified = true;
            auto text = Component::literal(original);
            text.style.color = 0xaaaaaa;
            tag.tooltip.emplace().extra = {Component::translatable("chat.tag.modified"), Component::literal("\n"), std::move(text)};
            break;
        }
    }
    return tag;
}

}  // namespace

bool ProfileKeys::shouldRefresh(std::int64_t now) const {
    return now > next && (!cached || cached->dueRefresh(now) || cached->expired(now));
}

std::optional<ProfileKeyPair> ProfileKeys::prepare(std::int64_t now, const std::function<std::string()>& fetch) {
    if (!next && !directory.empty()) cached = ProfileKeyPair::load(directory, id);
    if (now <= next) return cached && cached->expired(now) ? std::nullopt : cached;
    next = std::min<std::int64_t>(INT64_MAX - 3600000, now) + 3600000;
    if (cached && !cached->dueRefresh(now) && !cached->expired(now)) return cached;
    try {
        const auto response = fetch();
        if (response.empty()) cached.reset();
        else {
            auto pair = ProfileKeyPair::parse(response);
            if (!pair.expired(now)) {
                cached = std::move(pair);
                if (!directory.empty()) cached->save(directory, id);
            }
        }
    } catch (const std::exception&) {
        // 갱신 실패 때도 아직 유효한 키는 쓸 수 있다. 예외에 든 인증 정보는 남기지 않는다.
    }
    if (cached && cached->expired(now)) cached.reset();
    return cached;
}

Stamp Stamp::fresh() {
    using namespace std::chrono;
    auto now = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    return {now, Reader(randomBytes(8)).i64()};
}

struct Chat::Impl {
    Chat& chat;
    const Registries& registries;
    std::vector<PublicKey> services;
    bool online = false, enforce = false;
    Uuid profile{}, session{};
    std::optional<ProfileKeyPair> pair;
    std::uint32_t index = 0, global = 0;
    int lost = 0;
    LastSeen seen;
    SignatureCache cache;
    std::map<Uuid, std::unique_ptr<Remote>> players;
    std::map<std::string, Uuid, std::less<>> names;
    struct Pending {
        Message message;
        Uuid sender{};
        std::optional<Signature> invalid;
        bool hidden = false;
    };
    struct Visible {
        Signature signature;
        std::uint64_t id;
        int tick;
    };
    std::deque<Pending> delayed;
    std::deque<Visible> history;
    std::vector<Signature> deletions;
    std::int64_t previousTime = 0;
    std::uint64_t serial = 0;

    Impl(Chat& owner, const Registries& reg) : chat(owner), registries(reg) {}

    void updatePlayers(Reader& r) {
        using P = packet::PlayerInfoUpdate;
        if (!(Reader(r).u8() & (P::AddPlayer | P::InitializeChat))) return;
        auto packet = P::read(r, registries);
        if (packet.actions & P::AddPlayer) {
            for (const auto& p : packet.players)
                if (players.try_emplace(p.id).second) names[p.profile.string("name")] = p.id;
        }
        if (!(packet.actions & P::InitializeChat)) return;
        for (auto& p : packet.players) {
            auto it = players.find(p.id);
            if (it == players.end()) continue;
            auto& remote = it->second;
            remote.reset();
            if (!p.chatSession) continue;
            auto& info = *p.chatSession;
            if (info.key.size() > 512 || info.signature.size() > 4096)
                throw ProtocolError("multiplayer.disconnect.invalid_packet");
            ProfilePublicKey key{info.expiresAt, std::move(info.key), std::move(info.signature)};
            for (const auto& service : services) if (service.verifyProfile(p.id, key)) {
                remote = std::make_unique<Remote>(info.id, key);
                break;
            }
        }
    }

    void show(Message& m, Time time) {
        m.id = ++serial;
        m.tick = time.tick;
        while (!history.empty() && history.front().id + 100 <= serial) history.pop_front();
        if (const auto& known = m.signature ? m.signature : m.named) history.push_back({*known, m.id, m.tick});
        if (chat.display) chat.display(std::move(m));
    }

    bool deliver(Pending& p, Time time) {
        auto& m = p.message;
        const bool shown = !p.hidden && chat.receivePlayers &&
            (m.trust == Trust::System || !chat.blocked || !chat.blocked(p.sender));
        if (p.invalid) seen.add(chat, *p.invalid, false);
        if (m.signature) seen.add(chat, *m.signature, shown);
        if (shown) {
            m.player = true;
            show(m, time);
            previousTime = time.millis;
        }
        return shown;
    }

    void queue(Pending&& p, Time time) {
        if (chat.delayMs > 0) delayed.push_back(std::move(p));
        else deliver(p, time);
    }

    bool pop(Time time) {
        auto p = std::move(delayed.front());
        delayed.pop_front();
        return deliver(p, time);
    }

    bool remove(const Signature& sig, int tick) {
        auto it = std::find_if(history.rbegin(), history.rend(), [&](const Visible& v) { return v.signature == sig; });
        if (it == history.rend()) return true;
        if (std::int64_t(tick) < std::int64_t(it->tick) + 60) return false;
        Message m;
        m.id = it->id;
        m.tick = it->tick;
        m.replace = true;
        m.text = Component::translatable("chat.deleted_marker");
        m.text.style.color = 0xaaaaaa;
        m.text.style.italic = true;
        m.tag = messageTag(Trust::System);
        history.erase(std::next(it).base());
        if (chat.display) chat.display(std::move(m));
        return true;
    }

    void erase(const Signature& sig, int tick) {
        seen.ignore(sig);
        const auto end = std::remove_if(delayed.begin(), delayed.end(), [&](const Pending& p) {
            return p.message.signature && *p.message.signature == sig;
        });
        if (end != delayed.end()) delayed.erase(end, delayed.end());
        else if (!remove(sig, tick)) deletions.push_back(sig);
    }

    void playerChat(Reader& r, const Language& language, Time time) {
        const auto place = std::uint32_t(r.varint());
        if (place != global && !chat.partial) throw ProtocolError("multiplayer.disconnect.bad_chat_index");
        global = place + 1;
        Pending p;
        auto& m = p.message;
        p.sender = r.uuid();
        const int link = r.varint();
        if (r.boolean()) m.signature = readSignature(r);
        const std::string text = r.utf(256);
        const auto content = utf16(text);
        if (content.size() > 256) throw ProtocolError("multiplayer.disconnect.invalid_packet");
        const Stamp stamp{r.i64(), r.i64()};
        const int count = r.varint();
        if (count < 0 || count > window) throw ProtocolError("multiplayer.disconnect.invalid_packet");
        std::array<Signature, window + 1> entries;
        bool unknown = false;
        for (int i = 0; i < count; ++i) entries[i] = cache.read(r, chat.partial ? &lost : nullptr), unknown |= chat.partial && SignatureCache::missing(entries[i]);
        if (m.signature) entries[count] = *m.signature;
        cache.push(entries.data(), count + int(m.signature.has_value()));
        if (chat.partial) m.named = m.signature;

        std::optional<Component> decoration;
        if (r.boolean()) decoration = Component::fromNbt(Nbt::read(r));
        Mask mask;
        mask.read(r);
        Decoration bound(r, registries);
        auto it = players.find(p.sender);
        bool valid = it != players.end();
        if (valid && it->second && !unknown) {
            valid = it->second->validate(p.sender, link, m.signature, text, stamp, entries.data(),
                                        count, decoration, mask, time.utc);
        } else if (valid) {
            valid = !enforce || unknown;
            if (valid) m.signature.reset();  // 검증할 키가 없으면 읽음 알림에도 넣지 않는다.
        }
        if (!valid) {
            p.invalid = m.signature;
            m.signature.reset();
            m.trust = Trust::Invalid;
            Component error = Component::translatable("chat.validation_error");
            error.style.color = 0xff5555;
            error.style.italic = true;
            m.text = bound.decorate(error);
        } else {
            const bool secure = m.signature && !passed(time.utc, stamp.timestamp, 7 * 60000);
            m.text = bound.decorate(decoration && !chat.onlyShowSecureChat ? *decoration : Component::literal(text));
            m.trust = evaluate(m.text, decoration, language, content, secure);
            p.hidden = mask.type == 1 || (chat.onlyShowSecureChat && m.trust == Trust::NotSecure);
            if (!p.hidden && mask.type == 2) m.text = bound.decorate(mask.apply(content));
        }
        m.tag = messageTag(m.trust, text);
        if (addons::Controls::filters) m.author = std::make_shared<Message::Author>(Message::Author{std::move(bound.sender), p.sender});
        queue(std::move(p), time);
    }

    bool blockedName(const Component& c, const Language& language) const {
        if (!chat.hideMatchedNames || !chat.blocked || names.empty()) return false;
        std::u16string text;
        for (const auto& part : flatten(c, language)) {
            decompose(part.text, part.style, part.style, [&](int, const Style&, char32_t ch) {
                text += ch <= 0xffff ? char16_t(ch) : u'\ufffd';
                return true;
            });
        }
        const auto left = text.find(u'<');
        if (left == text.npos) return false;
        const auto right = text.find(u'>', left + 1);
        if (right == text.npos) return false;
        auto it = names.find(widgets::utf8(std::u16string_view(text).substr(left + 1, right - left - 1)));
        return it != names.end() && chat.blocked(it->second);
    }
};

Chat::Chat(const Registries& reg, const std::vector<Bytes>& keys) : impl(std::make_unique<Impl>(*this, reg)) {
    for (const auto& der : keys) impl->services.emplace_back(der);
}
Chat::~Chat() = default;

void Chat::reset(bool onlineMode, bool enforcesSecureChat) {
    auto fresh = std::make_unique<Impl>(*this, impl->registries);
    fresh->services = std::move(impl->services);
    fresh->serial = impl->serial;
    fresh->online = onlineMode;
    fresh->enforce = enforcesSecureChat && !fresh->services.empty();
    impl = std::move(fresh);
}

bool Chat::online() const { return impl->online; }
bool Chat::enforced() const { return impl->enforce; }

bool Chat::setKeyPair(const Uuid& profile, const ProfileKeyPair& pair, std::optional<Uuid> session) {
    auto& s = *impl;
    if (!s.online) return false;
    const auto& key = pair.publicKey;
    if (s.pair && s.profile == profile && s.pair->refreshedAfter == pair.refreshedAfter &&
        s.pair->publicKey.expiresAt == key.expiresAt && s.pair->publicKey.key == key.key &&
        s.pair->publicKey.signature == key.signature) return false;
    s.profile = profile;
    s.session = session ? *session : sessionId();
    s.pair = pair;
    s.index = 0;
    Writer w;
    w.uuid(s.session).i64(key.expiresAt).varint(int(key.key.size())).raw(key.key.data(), key.key.size())
        .varint(int(key.signature.size())).raw(key.signature.data(), key.signature.size());
    send(out::CHAT_SESSION_UPDATE, w);
    return true;
}

Bytes Chat::nextPayload(std::string_view content, Stamp stamp) const {
    const auto& s = *impl;
    if (!s.pair || s.index > INT32_MAX) return {};
    return s.seen.payload(s.profile, s.session, int(s.index), content, stamp);
}

void Chat::sendChat(std::string_view content, Stamp stamp) {
    if (utf16(content).size() > 256) throw ProtocolError("채팅 길이 오류");
    Writer w;
    auto payload = nextPayload(content, stamp);
    w.utf(content).i64(stamp.timestamp).i64(stamp.salt).boolean(!payload.empty());
    if (!payload.empty()) {
        writeSignature(w, impl->pair->sign(payload));
        ++impl->index;
    }
    impl->seen.update(w);
    send(out::CHAT, w);
}

void Chat::sendCommand(std::string_view command, const std::vector<Argument>& args, Stamp stamp) {
    Writer w;
    w.utf(command);
    if (args.empty()) return send(out::CHAT_COMMAND, w);
    if (args.size() > 8) throw ProtocolError("서명할 명령 인자가 너무 많음");
    for (const auto& arg : args)
        if (utf16(arg.name).size() > 16) throw ProtocolError("서명할 인자 이름이 너무 김");
    auto& s = *impl;
    const auto count = s.pair ? std::min(std::uint32_t(args.size()), 0x80000000u - s.index) : 0u;
    w.i64(stamp.timestamp).i64(stamp.salt).varint(int(count));
    for (std::uint32_t i = 0; i < count; ++i) {
        auto payload = s.seen.payload(s.profile, s.session, int(s.index + i), args[i].value, stamp);
        writeSignature(w.utf(args[i].name), s.pair->sign(payload));
    }
    s.index += count;
    s.seen.update(w);
    send(out::CHAT_COMMAND_SIGNED, w);
}

bool Chat::receive(int packetId, Reader r, const Language& language, Time time) {
    auto& s = *impl;
    switch (packetId) {
        case in::LOGIN: {
            const auto login = packet::Login::read(r, s.registries);
            reset(login.onlineMode, login.enforcesSecureChat);
            return false;
        }
        case in::PLAYER_INFO_UPDATE: s.updatePlayers(r); return false;
        case in::PLAYER_INFO_REMOVE:
            for (const auto& id : packet::PlayerInfoRemove::read(r, s.registries).ids) s.players.erase(id);
            return false;
        case in::START_CONFIGURATION:
            while (!s.delayed.empty()) s.pop(time);
            s.seen.ack(*this);
            return false;
        case in::PLAYER_CHAT: s.playerChat(r, language, time); return true;
        case in::DELETE_CHAT: s.erase(s.cache.read(r, partial ? &s.lost : nullptr), time.tick); return true;
        case in::DISGUISED_CHAT: {
            Impl::Pending p;
            auto content = Component::fromNbt(Nbt::read(r));
            Decoration bound(r, s.registries);
            p.message.text = bound.decorate(content);
            if (addons::Controls::filters) p.message.author = std::make_shared<Message::Author>(Message::Author{std::move(bound.sender), {}});
            p.message.tag = messageTag(Trust::System);
            s.queue(std::move(p), time);
            return true;
        }
        case in::SYSTEM_CHAT: {
            Message m;
            m.text = Component::fromNbt(Nbt::read(r));
            m.overlay = r.boolean();
            if (m.overlay) {
                if (display) display(std::move(m));
            } else if (receiveSystem && !s.blockedName(m.text, language)) {
                m.tag = messageTag(Trust::System);
                s.show(m, time);
            }
            return true;
        }
        default: return false;
    }
}

std::size_t Chat::queued() const { return impl->delayed.size(); }
void Chat::acceptNext(Time time) {
    if (queued()) impl->pop(time);
}

void Chat::tick(Time time) {
    auto& s = *impl;
    if (!s.deletions.empty()) {
        auto& list = s.deletions;
        list.erase(std::remove_if(list.begin(), list.end(), [&](const Signature& sig) {
            return s.remove(sig, time.tick);
        }), list.end());
    }
    if (s.delayed.empty()) return;
    if (delayMs <= 0) {
        while (!s.delayed.empty()) s.pop(time);
        s.previousTime = 0;
    } else if (time.millis >= s.previousTime + delayMs) {
        while (!s.delayed.empty() && !s.pop(time)) {}
    }
}

}  // namespace mc::signing
