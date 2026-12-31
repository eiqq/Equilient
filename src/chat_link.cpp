#include "chat_link.h"
#include "addons/addon_api.h"

#include "gen/packet_ids.h"
#include "item_codec.h"
#include "item_tooltip.h"
#include "widgets.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <iterator>
#include <random>

namespace mc {
namespace {

// DataOutput.writeUTF는 0과 BMP 밖 문자도 UTF-16 단위로 적는다.
void tagString(Writer& out, const std::string& value) {
    const auto pos = out.data.size();
    out.u16(0);
    for (char16_t c : utf16(value)) {
        if (c && c < 128) out.u8(c);
        else if (c < 2048) out.u8(0xc0 | (c >> 6)).u8(0x80 | (c & 63));
        else out.u8(0xe0 | (c >> 12)).u8(0x80 | ((c >> 6) & 63)).u8(0x80 | (c & 63));
    }
    const auto size = out.data.size() - pos - 2;
    if (size > 65535) throw ProtocolError("클릭 이벤트의 NBT 문자열이 너무 김");
    out.data[pos] = std::uint8_t(size >> 8);
    out.data[pos + 1] = std::uint8_t(size);
}

void tagValue(Writer& out, const Nbt& n) {
    switch (n.type) {
        case Nbt::End: break;
        case Nbt::Byte: out.u8(int(n.integer)); break;
        case Nbt::Short: out.u16(int(n.integer)); break;
        case Nbt::Int: out.i32(int(n.integer)); break;
        case Nbt::Long: out.i64(n.integer); break;
        case Nbt::Float: out.f32(float(n.real)); break;
        case Nbt::Double: out.f64(n.real); break;
        case Nbt::String: tagString(out, n.text); break;
        case Nbt::ByteArray: case Nbt::IntArray: case Nbt::LongArray:
            out.i32(int(n.numbers.size()));
            for (auto v : n.numbers) {
                if (n.type == Nbt::ByteArray) out.u8(int(v));
                else if (n.type == Nbt::IntArray) out.i32(int(v));
                else out.i64(v);
            }
            break;
        case Nbt::List: {
            auto type = n.list.empty() ? Nbt::End : n.list.front().type;
            for (const auto& e : n.list) if (e.type != type) type = Nbt::Compound;
            out.u8(type).i32(int(n.list.size()));
            for (const auto& e : n.list) {
                // 서로 다른 종류를 섞을 때는 빈 이름의 태그로 한 번 감싼다.
                const bool wrap = type == Nbt::Compound &&
                    (e.type != type || (e.fields.size() == 1 && e.fields.front().first.empty()));
                if (wrap) out.u8(e.type).u16(0);
                tagValue(out, e);
                if (wrap) out.u8(0);
            }
            break;
        }
        case Nbt::Compound: {
            // 대화 상자가 새로 만든 필드도 Java HashMap 순서로 보낸다.
            unsigned cap = 16;
            while (cap / 4 * 3 < n.fields.size()) cap *= 2;
            std::vector<std::pair<unsigned, std::size_t>> order;
            order.reserve(n.fields.size());
            for (const auto& field : n.fields) {
                unsigned hash = 0;
                for (char16_t c : utf16(field.first)) hash = hash * 31 + c;
                order.emplace_back((hash ^ (hash >> 16)) & (cap - 1), order.size());
            }
            std::sort(order.begin(), order.end());
            for (auto index : order) {
                const auto& field = n.fields[index.second];
                out.u8(field.second.type);
                tagString(out, field.first);
                tagValue(out, field.second);
            }
            out.u8(0);
            break;
        }
    }
}

std::string entityUuid(const Nbt& n) {
    if (n.type == Nbt::String) {
        std::string value = n.text;
        for (char& c : value) c = char(std::tolower(static_cast<unsigned char>(c)));
        return value;
    }
    const bool array = n.type == Nbt::IntArray;
    if ((array ? n.numbers.size() : n.list.size()) != 4) return {};
    std::string value;
    value.reserve(36);
    for (int i = 0; i < 4; ++i) {
        const auto word = std::uint32_t(array ? n.numbers[i] : n.list[i].i32());
        for (int shift = 28; shift >= 0; shift -= 4) {
            const int pos = int(value.size());
            if (pos == 8 || pos == 13 || pos == 18 || pos == 23) value += '-';
            value += "0123456789abcdef"[(word >> shift) & 15];
        }
    }
    return value;
}

bool webLink(const std::string& url) {
    std::string scheme = url.substr(0, url.find(':'));
    for (char& c : scheme) c = char(std::tolower(static_cast<unsigned char>(c)));
    if ((scheme != "http" && scheme != "https") || url.size() <= scheme.size() + 1) return false;
    for (unsigned char c : url) if (c <= 32 || c == 127 || c == '\\') return false;
    return true;
}

}  // namespace

void ChatSession::runCommand(std::string command) {
    if (!command.empty() && command.front() == '/') command.erase(0, 1);
    if (host.localCommand(command)) return;
    const auto result = commands.check(host.game, command);
    auto run = [send = host.send, command] {
        if (send) send(packets::play_out::CHAT_COMMAND, Writer().utf(command));
    };
    if (result.valid && !result.message && !result.restricted) return run();
    if (!confirmCommand) return;
    // 화면 안의 링크에서 서명 인자가 필요하면 확인 뒤에도 복사만 한다.
    const bool copy = result.valid && result.message;
    const char* reason = !result.valid ? "multiplayer.confirm_command.parse_errors"
        : copy ? "multiplayer.confirm_command.signature_required" : "multiplayer.confirm_command.permissions_required";
    auto label = Component::literal(command);
    label.style.color = 0xffff55;
    std::function<void()> accept = std::move(run);
    if (copy) accept = [put = host.copy, command] { if (put) put("/" + command); };
    confirmCommand(Component::translatable("multiplayer.confirm_command.title"), Component::translatable(reason, {std::move(label)}),
                   Component::translatable(copy ? "chat.copy" : "multiplayer.confirm_command.run_command"), std::move(accept));
}

int chatClick(ScreenHost& host, const Style& style, bool shift,
              const std::function<void(const std::string&, bool)>& insert, ChatSession* chat) {
    if (shift) {
        if (style.insertion && insert) insert(*style.insertion, false);
        return -1;
    }
    if (!style.clickEvent) return -1;
    const auto& event = *style.clickEvent;
    const auto action = event.string("action");
    if (action == "change_page") return event.i32("page", -1);
    if (action == "open_url") {
        const auto url = event.string("url");
        if (host.link && webLink(url)) host.link(url);
    } else if (action == "open_file") {
        if (const auto path = event.string("path"); host.browse && host.files.count(path)) host.browse(path);
    } else if (action == "suggest_command" || action == "run_command") {
        const auto command = event.string("command");
        for (auto c : utf16(command)) if (c == 167 || c < 32 || c == 127) return -1;
        if (action == "suggest_command") {
            if (insert) insert(command, true);
        } else if (chat) chat->runCommand(command);
        else return -1;
    } else if (action == "copy_to_clipboard") {
        if (host.copy) host.copy(event.string("value"));
    } else if (action == "show_dialog") {
        if (const auto* dialog = event.find("dialog"); dialog && host.dialog) host.dialog(*dialog);
    } else if (action == "custom") {
        const auto id = splitId(event.string("id"));
        if (!validNamespace(id.first) || !validPath(id.second) || !host.send) return -1;
        Writer data;
        if (const auto* payload = event.find("payload")) {
            data.u8(payload->type);
            tagValue(data, *payload);
        } else data.u8(0);
        if (data.data.size() > 65536) return -1;
        Writer body;
        body.utf(id.first + ":" + id.second).varint(int(data.data.size())).raw(data.data.data(), data.data.size());
        host.send(packets::play_out::CUSTOM_CLICK_ACTION, body);
    } else return -1;
    return 0;
}

void chatHover(GuiGraphics& g, const Style& style, int x, int y, const ScreenHost& host) {
    const bool advanced = host.options.advancedItemTooltips;
    chatHover(g, style, x, y, [&](const ItemStack& stack) {
        std::vector<StyledText> lines;
        for (const Component& c : itemTooltip(stack, advanced, &host.game.registries, host.game.gameMode == 1)) lines.push_back(visualOrder(flatten(c, g.language)));
        return lines;
    }, advanced);
}

void chatHover(GuiGraphics& g, const Style& style, int x, int y,
               const std::function<std::vector<StyledText>(const ItemStack&)>& item, bool advanced) {
    if (!style.hoverEvent) return;
    const auto& event = *style.hoverEvent;
    const auto action = event.string("action");
    if (action == "show_text") {
        if (const auto* value = event.find("value"))
            g.deferTooltip(g.font.split(flatten(Component::fromNbt(*value), g.language), std::max(200, g.width() / 2)), x, y);
    } else if (action == "show_item" && item) {
        const auto stack = itemFromNbt(event);
        const auto* tooltip = stack.component("minecraft:tooltip_style");
        if (addons::Controls::tooltip) return showItemLines(g,stack,item(stack),x,y,1,{},-1,-1,advanced);
        g.deferTooltip(item(stack), x, y, tooltip ? tooltip->text : std::string{}, true);
    } else if (action == "show_entity" && advanced) {
        const auto* uuid = event.find("uuid");
        if (!uuid) return;
        auto id = splitId(event.string("id"));
        std::replace(id.second.begin(), id.second.end(), '/', '.');
        auto type = Component::translatable("entity." + id.first + "." + id.second);
        std::vector<StyledText> lines;
        auto add = [&](const Component& c) { lines.push_back(visualOrder(flatten(c, g.language))); };
        if (const auto* name = event.find("name")) add(Component::fromNbt(*name));
        add(Component::translatable("gui.entity_tooltip.type", {std::move(type)}));
        add(Component::literal(entityUuid(*uuid)));
        g.deferTooltip(std::move(lines), x, y);
    }
}

namespace {

bool whitespace(char16_t c) {
    return (c >= 9 && c <= 13) || (c >= 28 && c <= 32) || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200a && c != 0x2007) || c == 0x2028 || c == 0x2029 || c == 0x205f || c == 0x3000;
}

std::int64_t randomSalt() {
    std::random_device random;
    const std::uint64_t high = random();
    return std::int64_t((high << 32) | random());
}

ChatSession::Signature readSignature(Reader& r) {
    ChatSession::Signature bytes;
    std::memcpy(bytes.data(), r.take(bytes.size()), bytes.size());
    return bytes;
}

}  // namespace

std::string ChatSession::normalize(std::string_view input) {
    auto text = utf16(input);
    std::size_t size = 0;
    bool space = false;
    for (char16_t c : text) {
        if (whitespace(c)) {
            if (size && !space) text[size++] = u' ';
            space = true;
        } else {
            text[size++] = c == 0xa0 ? u' ' : c;
            space = false;
        }
    }
    std::size_t first = 0;
    while (first < size && text[first] <= 32) ++first;
    while (size > first && text[size - 1] <= 32) --size;
    size = std::min(size, first + 256);
    // Netty는 잘린 대리쌍을 물음표로 내보낸다.
    if (size > first && text[size - 1] >= 0xd800 && text[size - 1] <= 0xdbff) text[size - 1] = u'?';
    return widgets::utf8({text.data() + first, size - first});
}

void ChatSession::restoreHistory(std::deque<std::string> saved) {
    while (saved.size() > 50) saved.pop_front();
    savedCommands = std::move(saved);
    history = savedCommands;
}

bool ChatSession::signIn(std::string_view command) {
    static constexpr std::string_view names[] = {"login","l","log","register","reg","changepassword","changepass","cp","unregister","unreg",
                                                "auth","authme","2fa","totp","email","recovery","captcha","pin","premium","password"};
    while (!command.empty() && (command.front() == '/' || static_cast<unsigned char>(command.front()) <= 32)) command.remove_prefix(1);
    auto first = command.substr(0, command.find_first_of(" \t\r\n"));
    first.remove_prefix(first.rfind(':') + 1);
    while (!first.empty() && first.front() == '/') first.remove_prefix(1);
    if (first.empty() || first.size() > 14) return false;
    std::string word(first);
    for (auto& c : word) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return std::find(std::begin(names), std::end(names), word) != std::end(names);
}

bool ChatSession::submitTyped(std::string_view input) {
    if (host.options.chatVisibility == 2) return false;
    EditBox box(host, {0, 0, 320, 12});
    box.setMaxLength(256);
    box.insertText(std::string(input));
    const auto text = normalize(box.value());
    if (text.empty()) return false;
    if (text[0] == '/' && !host.clientCommands.empty() && (host.escaped || (host.now && host.now()))) {
        const auto cmd = std::string_view(text).substr(1);
        if (host.clientCommands.count(cmd.substr(0, cmd.find(' ')))) return false;
    }
    if (host.options.chatVisibility != 0 || !host.game.chatAllowed) {
        if (box.value().front() != '/') return false;
        const auto cmd = std::string_view(text).substr(1);
        if (!host.extraCommands.count(cmd.substr(0, cmd.find(' '))) && commands.containsMessage(host.game, cmd)) return false;
    }
    addons::Controls::Action acting;
    return submit(box.value(), false);
}

bool ChatSession::submit(std::string_view input, bool remember) {
    auto text = normalize(input);
    if (text.empty()) return false;
    if (!host.send && host.extraCommands.empty()) return text[0] == '/' && host.localCommand(std::string_view(text).substr(1));
    const bool command = text[0] == '/';
    if (remember) {
        if (history.empty() || history.back() != text) {
            while (history.size() >= std::size_t(addons::Controls::sentLimit)) history.pop_front();
            history.push_back(text);
        }
        if (command && (savedCommands.empty() || savedCommands.back() != text)) {
            if (savedCommands.size() >= 50) savedCommands.pop_front();
            savedCommands.push_back(text);
            if (saveHistory) saveHistory(savedCommands);
        }
    }
    using namespace packets::play_out;
    Writer body;
    if (remember && addons::Controls::send && (!command || !signIn(std::string_view(text).substr(1)))) {
        std::string edit = text.substr(command ? 1 : 0);
        const bool local = command && host.extraCommands.count(edit.substr(0, edit.find(' ')));
        if (!addons::Controls::send(edit, command)) return false;
        if (edit != std::string_view(text).substr(command ? 1 : 0)) {
            EditBox box(host, {0,0,320,12});
            box.setMaxLength(256);
            box.insertText(command ? "/" + edit : edit);
            text = normalize(box.value());
            if (text.empty() || command != (text.front() == '/') || host.options.chatVisibility == 2) return false;
            const auto cmd = std::string_view(text).substr(command ? 1 : 0);
            const bool nextLocal = command && host.extraCommands.count(cmd.substr(0, cmd.find(' ')));
            if (local && !nextLocal) return false;
            if ((host.options.chatVisibility != 0 || !host.game.chatAllowed) && (!command || (!nextLocal && commands.containsMessage(host.game, cmd)))) return false;
        } else if (local && !host.extraCommands.count(edit.substr(0, edit.find(' ')))) return false;
    }
    const std::string_view value = std::string_view(text).substr(command ? 1 : 0);
    if (command && !host.extraCommands.empty() && !signIn(value)) {
        const auto end = value.find(' ');
        const auto it = host.extraCommands.find(value.substr(0, end));
        if (it != host.extraCommands.end()) {
            auto run = it->second.run;
            run(end == value.npos ? std::string() : std::string(value.substr(end + 1)));
            return true;
        }
    }
    if (command && host.localCommand(value)) return true;
    if (!host.send) return false;
    if (sender) return sender(value, command), true;
    body.utf(value);
    if (command && !commands.needsSigning(host.game, value)) {
        host.send(CHAT_COMMAND, body);
    } else {
        using namespace std::chrono;
        body.i64(timestamp ? timestamp() : duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
        body.i64(salt ? salt() : randomSalt());
        if (command) body.varint(0);  // 키가 없어 서명한 인자가 없다
        else body.boolean(false);
        writeUpdate(body);
        host.send(command ? CHAT_COMMAND_SIGNED : CHAT, body);
    }
    return true;
}

void ChatSession::processed(const Signature& signature, bool shown) {
    if (last && *last == signature) return;
    last = signature;
    Seen& entry = seen[tail];
    tail = (tail + 1) % int(seen.size());
    entry.shown = entry.pending = shown;
    if (shown) {
        entry.signature = signature;
        // Arrays.hashCode의 하위 8비트만 통신에 쓰인다.
        std::uint8_t sum = 1;
        for (auto b : signature) sum = std::uint8_t(sum * 31 + b);
        entry.checksum = sum;
    }
    if (++offset > 64) acknowledge();
}

void ChatSession::ignorePending(const Signature& signature) {
    for (auto& entry : seen) {
        if (entry.pending && entry.signature == signature) {
            entry.pending = entry.shown = false;
            return;
        }
    }
}

void ChatSession::acknowledge() {
    if (offset && host.send) {
        Writer body;
        body.varint(offset);
        offset = 0;
        host.send(packets::play_out::CHAT_ACK, body);
    }
}

void ChatSession::writeUpdate(Writer& body) {
    int mask = 0;
    std::uint8_t sum = 1;
    for (int i = 0; i < int(seen.size()); ++i) {
        Seen& entry = seen[(tail + i) % int(seen.size())];
        if (!entry.shown) continue;
        mask |= 1 << i;
        sum = std::uint8_t(sum * 31 + entry.checksum);
        entry.pending = false;
    }
    // BitSet은 다른 정수와 달리 낮은 바이트부터 쓴다.
    body.varint(offset).u8(mask).u8(mask >> 8).u8(mask >> 16).u8(sum ? sum : 1);
    offset = 0;
}

ChatSession::Signature ChatSession::unpack(Reader& r) const {
    const int id = r.varint();
    if (!id) return readSignature(r);
    if (id < 0 || id > int(cache.size())) throw ProtocolError("채팅 서명 번호가 잘못됨");
    return cache[id - 1];
}

void ChatSession::playerChat(Reader& r, bool shown) {
    r.varint();
    r.uuid();
    r.varint();
    std::optional<Signature> signature;
    if (r.boolean()) signature = readSignature(r);
    r.take(std::size_t(r.varint()));
    r.take(16);
    int count = r.varint();
    if (count < 0 || count > int(seen.size())) throw ProtocolError("읽은 채팅 목록이 너무 김");
    std::array<Signature, 21> entries;
    for (int i = 0; i < count; ++i) entries[i] = unpack(r);
    if (signature) entries[count++] = *signature;
    if (r.boolean()) Nbt::read(r);
    const int filter = r.varint();
    if (!count) return;

    // DELETE_CHAT은 최근 서명을 번호로 가리킨다. 받은 목록을 역순으로 앞에 옮긴다.
    cache.reserve(128);
    const auto end = entries.begin() + count;
    cache.erase(std::remove_if(cache.begin(), cache.end(), [&](const Signature& old) {
        return std::find(entries.begin(), end, old) != end;
    }), cache.end());
    if (int(cache.size()) + count > 128) cache.resize(128 - count);
    cache.insert(cache.begin(), std::make_reverse_iterator(end), entries.rend());
    if (signature) processed(*signature, shown && filter != 1);
}

bool ChatSession::receive(int packet, Reader body, bool shown) {
    namespace in = packets::play_in;
    switch (packet) {
        case in::LOGIN:
            tail = offset = 0;
            seen = {};
            last.reset();
            cache.clear();
            draft.clear();
            commands.handle(packet, body, host.game);
            return true;
        case in::START_CONFIGURATION: acknowledge(); return true;
        case in::PLAYER_CHAT: playerChat(body, shown); return true;
        case in::DELETE_CHAT: ignorePending(unpack(body)); return true;
        default: return commands.handle(packet, body, host.game);
    }
}

}  // namespace mc
