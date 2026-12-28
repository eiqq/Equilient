#include "inventory.h"
#include "entities.h"
#include "gen/packet_ids.h"

#include <fstream>
#include <iostream>
#include <sstream>

namespace mc {
namespace {

Bytes menuWire(std::string_view hex) {
    auto digit = [](char h) {
        if (h >= '0' && h <= '9') return h - '0';
        if (h >= 'a' && h <= 'f') return h - 'a' + 10;
        throw ProtocolError("메뉴 정답지의 16진수 오류");
    };
    if (hex.size() % 2) throw ProtocolError("메뉴 정답지 바이트 누락");
    Bytes out;
    out.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) out.push_back(std::uint8_t(digit(hex[i]) * 16 + digit(hex[i+1])));
    return out;
}

std::string describeStack(const ItemStack& s) {
    return s.empty() ? "empty" : s.item + "*" + std::to_string(s.count);
}

bool sameMenuTag(const Nbt& a, const Nbt& b) {
    if (a.type != b.type || a.integer != b.integer || std::memcmp(&a.real, &b.real, sizeof a.real) ||
        a.text != b.text || a.numbers != b.numbers || a.fields.size() != b.fields.size() || a.list.size() != b.list.size()) return false;
    for (const auto& entry : a.fields) {
        auto value = b.find(entry.first);
        if (!value || !sameMenuTag(*value, entry.second)) return false;
    }
    for (std::size_t i = 0; i < a.list.size(); ++i)
        if (!sameMenuTag(a.list[i], b.list[i])) return false;
    return true;
}

// 전체 슬롯을 다시 읽는다. 패킷의 changedSlots에 나타나지 않는 보조 손과 장비도 검사한다.
std::string menuDifference(const Inventory& inv, const Registries& reg, const Bytes& bytes) {
    Reader r(bytes);
    using std::to_string;
    auto number = [&](const char* name, int got) {
        int want = r.varint();
        return want == got ? std::string{} : std::string(name) + " expected " + to_string(want) + ", got " + to_string(got);
    };
    auto stack = [&](const char* which, int index, const ItemStack& got) -> std::string {
        ItemStack want = readItemStack(r, reg);
        if (want.empty() && got.empty()) return {};
        if (want.item != got.item || want.count != got.count)
            return which + to_string(index) + " expected " + describeStack(want) + ", got " + describeStack(got);
        for (const auto& pair : want.components) {
            auto value = got.component(pair.first);
            if (!value || !sameMenuTag(*value, pair.second))
                return which + to_string(index) + " " + pair.first + " expected " + snbt(pair.second) + ", got " + (value ? snbt(*value) : "absent");
        }
        if (want.components.size() != got.components.size()) return which + to_string(index) + " extra components";
        return {};
    };
    if (auto d = number("container", inv.containerId()); !d.empty()) return d;
    if (auto d = number("state", inv.stateId()); !d.empty()) return d;
    if (auto d = number("selected", inv.selected()); !d.empty()) return d;
    if (auto d = stack("cursor", 0, inv.carried()); !d.empty()) return d;
    if (auto d = number("slots", inv.size()); !d.empty()) return d;
    for (int i = 0; i < inv.size(); ++i)
        if (auto d = stack("slot", i, inv.slot(i)); !d.empty()) return d;
    const int count = r.varint();
    for (int i = 0; i < count; ++i)
        if (auto d = stack("inventory", i, inv.item(i)); !d.empty()) return d;
    if (r.remaining()) throw ProtocolError("메뉴 정답지에 남은 바이트");
    return {};
}

std::string clickDifference(const Bytes& got, const Bytes& want) {
    if (got == want) return {};
    std::size_t at = 0;
    while (at < got.size() && at < want.size() && got[at] == want[at]) ++at;
    auto byte = [at](const Bytes& b) { return at == b.size() ? std::string("end") : std::to_string(b[at]); };
    return "packet byte " + std::to_string(at) + " expected " + byte(want) + ", got " + byte(got);
}

}  // namespace

int verifyInteractionMenus(const std::filesystem::path& script, const Registries& reg) {
    std::ifstream in(script);
    if (!in) throw ProtocolError("메뉴 정답지를 열 수 없음");
    Inventory inv(reg);
    Entities mounts(reg);
    std::set<std::string> names;
    std::string line, name;
    int row = 0, count = 0, packetsOk = 0, statesOk = 0, received = 0, badInput = 0;
    int seen = 0, failures = 0, tradeCount = 0, tradesOk = 0;
    int actions = 0, actionsOk = 0, cooldowns = 0, cooldownsOk = 0, tick = 0;
    bool ended = false;
    std::set<std::string> reported;
    char op = 0;
    auto report = [&](const std::string& message) {
        if (reported.insert(name + op).second) std::cerr << "menus.tsv line " << row << " " << name << " " << message << '\n';
        ++failures;
    };
    auto complete = [&]() {
        if (!name.empty() && seen != 127) throw ProtocolError(name + " 클릭 종류 누락");
    };
    while (std::getline(in, line)) {
        ++row;
        std::istringstream fields(line);
        std::string hex, snapshot;
        if (ended || !(fields >> op)) throw ProtocolError("메뉴 정답지 행 오류");
        if (op == 'H') {
            complete();
            int id;
            if (!(fields >> name >> id) || !names.insert(name).second || reg.id("minecraft:entity_type", name) < 0)
                throw ProtocolError("탈것 정답지 오류");
            mounts.add(id, reg.id("minecraft:entity_type", name));
            seen = 0;
        } else if (op == 'M') {
            complete();
            if (!(fields >> name) || !names.insert(name).second || (name != "minecraft:player" && reg.id("minecraft:menu", name) < 0))
                throw ProtocolError("메뉴 이름 오류");
            seen = 0;
        } else if (op == 'I') {
            if (!(fields >> hex)) throw ProtocolError("메뉴 수신 패킷 누락");
            const Bytes bytes = menuWire(hex);
            Reader r(bytes);
            Packet packet;
            packet.id = r.varint();
            const auto n = r.remaining();
            const auto* p = r.take(n);
            packet.body.assign(p, p + n);
            if (packet.id == packets::play_in::SET_ENTITY_DATA) mounts.handle(packet.id, Reader(packet.body));
            else inv.handle(packet, &mounts);
            ++received;
            if (packet.id == packets::play_in::CONTAINER_CLOSE && inv.containerId() != 0) {
                ++badInput;
                report("container_close");
            } else if (packet.id == packets::play_in::CONTAINER_SET_DATA) {
                Reader data(packet.body);
                const int id = data.varint(), index = data.u16(), value = std::int16_t(data.u16());
                if (inv.containerId() != id || inv.data(index) != value) {
                    ++badInput;
                    report("container_set_data");
                }
            }
        } else if (op == 'X') {
            int arg, x, y, z;
            std::string action;
            if (!(fields >> action >> arg >> x >> y >> z >> hex >> snapshot)) throw ProtocolError("단축키 정답지 오류");
            std::vector<Bytes> sent;
            auto send = [&](int id, const Writer& body) {
                sent.push_back(Writer().varint(id).raw(body.data.data(), body.data.size()).data);
            };
            if (action == "select" || action == "selectSync") inv.select(arg);
            else if (action == "swap") inv.swap(send);
            else if (action == "drop") inv.drop(send, arg != 0);
            else if (action == "block") inv.pickBlock(send, x, y, z, arg != 0);
            else if (action == "entity") inv.pickEntity(send, x, arg != 0);
            else if (action != "sync") throw ProtocolError("모르는 단축키");
            if (action == "sync" || action == "selectSync") inv.sync(send);
            std::vector<Bytes> expected;
            if (hex != "-") {
                std::istringstream list(hex);
                for (std::string s; std::getline(list, s, ',');) expected.push_back(menuWire(s));
            }
            std::string packet;
            if (sent.size() != expected.size()) packet = "packets expected " + std::to_string(expected.size()) + ", got " + std::to_string(sent.size());
            else for (std::size_t i = 0; i < sent.size() && packet.empty(); ++i) packet = clickDifference(sent[i], expected[i]);
            auto state = menuDifference(inv, reg, menuWire(snapshot));
            ++actions;
            if (packet.empty() && state.empty()) ++actionsOk;
            else report(action + " " + packet + " " + state);
        } else if (op == 'Y') {
            inv.tick();
            ++tick;
        } else if (op == 'K') {
            int step, index, active;
            std::uint32_t expected;
            float partial;
            if (!(fields >> step >> index >> partial >> expected >> active) || step != tick)
                throw ProtocolError("재사용 대기시간 정답지 오류");
            const ItemStack& stack = inv.item(index);
            const float percent = inv.cooldownPercent(stack, partial);
            std::uint32_t actual;
            std::memcpy(&actual, &percent, sizeof actual);
            ++cooldowns;
            if (actual == expected && int(inv.cooling(stack)) == active) ++cooldownsOk;
            else report("cooldown bits expected " + std::to_string(expected) + ", got " + std::to_string(actual));
        } else if (op == 'S') {
            int index;
            if (!(fields >> index >> hex >> snapshot)) throw ProtocolError("거래 선택 누락");
            Writer wire;
            inv.selectTrade([&](int id, const Writer& body) {
                wire.varint(id).raw(body.data.data(), body.data.size());
            }, index);
            ++tradeCount;
            auto packet = clickDifference(wire.data, menuWire(hex));
            auto state = menuDifference(inv, reg, menuWire(snapshot));
            if (packet.empty() && state.empty()) ++tradesOk;
            else report("select_trade " + std::to_string(index) + " " + packet + " " + state);
        } else if (op == 'T') {
            int level, xp, future, n;
            if (!(fields >> level >> xp >> future >> n)) throw ProtocolError("거래 정답지 오류");
            const auto& t = inv.merchant();
            bool same = t.level == level && t.xp == xp && t.futureXp == future && n == int(t.offers.size());
            for (int i = 0; i < n; ++i) {
                int price, uses;
                if (!(fields >> price >> uses)) throw ProtocolError("거래 비용 누락");
                if (same && (t.offers.at(i).price[0].count != price || t.offers.at(i).uses != uses)) same = false;
            }
            ++tradeCount;
            if (same) ++tradesOk;
            else report("merchant xp " + std::to_string(t.xp) + "/" + std::to_string(xp) + ", future " + std::to_string(t.futureXp) + "/" + std::to_string(future));
        } else if (op == 'C') {
            int mode, index, button, action;
            if (name.empty() || !(fields >> mode >> index >> button >> action >> hex >> snapshot) || action < 0 || action > 6)
                throw ProtocolError("메뉴 클릭 정답지 오류");
            ++count;
            seen |= 1 << action;
            Writer wire;
            int sent = 0;
            inv.click([&](int id, const Writer& body) {
                ++sent;
                wire.varint(id).raw(body.data.data(), body.data.size());
            }, index, button, action, mode);
            auto packet = sent == 1 ? clickDifference(wire.data, menuWire(hex)) : "sent " + std::to_string(sent);
            auto state = inv.type() == name ? menuDifference(inv, reg, menuWire(snapshot)) : "type " + inv.type();
            if (packet.empty()) ++packetsOk;
            if (state.empty()) ++statesOk;
            if (!packet.empty() || !state.empty())
                report("slot " + std::to_string(index) + " button " + std::to_string(button) + " action " + std::to_string(action) + " " + packet + " " + state);
        } else if (op == 'E') {
            complete();
            int menus, clicks;
            if (!(fields >> menus >> clicks) || menus != int(names.size()) || menus != reg.size("minecraft:menu") + 4 || mounts.size() != 3 || clicks != count)
                throw ProtocolError("메뉴 정답지 개수 오류");
            if (actions != 12 || cooldowns != 16 * 3 * 3 || tradeCount != 6)
                throw ProtocolError("단축키, 재사용 대기시간 또는 거래 검사 누락");
            ended = true;
        } else throw ProtocolError("메뉴 정답지 명령 오류");
    }
    if (!ended) throw ProtocolError("메뉴 정답지 잘림");
    std::cout << "단축키와 고르기 " << actionsOk << "/" << actions << ", 재사용 대기시간 " << cooldownsOk << "/" << cooldowns << '\n'
              << "메뉴 " << names.size() - mounts.size() << "종 및 탈것 " << mounts.size() << "종, 입력 패킷 " << received << "개, 클릭 패킷 " << packetsOk << "/" << count
              << ", 클릭 후 상태 " << statesOk << "/" << count << ", 수신 즉시 오류 " << badInput << '\n'
              << "거래 선택 및 상태 " << tradesOk << "/" << tradeCount << '\n'
              << "메뉴 미검사 범위는 일부 탈것, 맞춤 레시피, 중첩 묶음과 특수 제작 결과의 전체 조합입니다.\n";
    return failures;
}

}  // namespace mc
