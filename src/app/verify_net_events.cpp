// ClientPacketListener와 WinScreen의 패킷 순서를 서버·창 없이 확인한다.
#include "../debug_screen.h"
#include "../entity_motion.h"
#include "../gen/packet_ids.h"
#include "../menu_screens.h"
#include "../toasts.h"
#include <cstdio>

namespace {
using namespace mc;
namespace in = packets::play_in;
namespace out = packets::play_out;

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

void entityEvents(Game& game) {
    auto& entities = game.entities;
    auto spawn = [&](int id, const char* type) -> Entity& { return entities.add(id, game.registries.id("minecraft:entity_type", type)); };
    auto receive = [&](int id, const Writer& w) { entities.handle(id, Reader(w.data)); };
    game.playerId = entities.playerId = 1;
    spawn(1, "player");
    auto& other = spawn(2, "player");
    other.equipment["mainhand"] = newItemStack("minecraft:stone", 2);
    other.equipment["offhand"] = newItemStack("minecraft:torch");
    const auto before = other.looks;
    receive(in::ENTITY_EVENT, Writer().i32(2).u8(55));
    check(other.looks != before && other.equipment.at("mainhand").item == "minecraft:torch" &&
          other.equipment.at("offhand").count == 2, "swap hands");

    auto& drop = spawn(3, "item");
    const int field = entityField("ItemEntity.DATA_ITEM");
    drop.data[field] = newItemStack("minecraft:apple", 7);
    auto take = [&](int id, int n) { receive(in::TAKE_ITEM_ENTITY, Writer().varint(id).varint(1).varint(n)); };
    take(3, 4);
    check(entities.find(3) && drop.get<ItemStack>(field)->count == 3, "partial pickup");
    take(3, 3);
    check(!entities.find(3), "last pickup");
    spawn(4, "experience_orb");
    take(4, 1);
    check(entities.find(4) != nullptr, "experience orb");
    spawn(5, "arrow");
    take(5, 1);
    check(!entities.find(5), "arrow pickup");

    spawn(6, "cushion");
    Writer passengers;
    passengers.varint(6).varint(1).varint(1);
    receive(in::SET_PASSENGERS, passengers);
    check(entities.justBoarded, "first mount");
    receive(in::SET_PASSENGERS, passengers);
    check(!entities.justBoarded, "same mount");

    receive(in::SET_PASSENGERS, Writer().varint(6).varint(0));
    auto &me = *entities.find(1), &rider = spawn(7, "player"), &hat = spawn(8, "armor_stand");
    receive(in::SET_PASSENGERS, Writer().varint(1).varint(1).varint(7));
    receive(in::SET_PASSENGERS, Writer().varint(7).varint(1).varint(8));
    me.pos = {10.25, 64, -3};
    entities.carry(me);
    check(rider.pos == riderPosition(me, rider, 0) && std::abs(rider.pos[0] - 10.25) < 1e-6 && rider.pos[1] > 65 && hat.pos == riderPosition(rider, hat, 0), "riders follow my own move");
    check(entities.root(hat) == 1 && entities.root(me) == 1, "root vehicle");
}

void inventory(Inventory& bag, const Registries& reg) {
    bag.handle({in::LOGIN, {}});
    const int item = reg.id("minecraft:item", "stone");
    auto set = [&](int slot, int count) {
        bag.handle({in::CONTAINER_SET_SLOT, Writer().varint(0).varint(1).u16(slot).varint(count).varint(item).varint(0).varint(0).data});
    };
    set(36, 2);
    set(45, 1);
    check(bag.item(0).popTime == 5 && bag.hand(1).popTime == 5, "hotbar increase");
    bag.tick();
    check(bag.item(0).popTime == 4, "pop countdown");
    set(36, 2);
    check(!bag.item(0).popTime, "same count");
    Writer all;
    all.varint(0).varint(2).varint(46);
    for (int i = 0; i < 46; ++i) {
        if (i == 36) all.varint(7).varint(item).varint(0).varint(0);
        else all.varint(0);
    }
    bag.handle({in::CONTAINER_SET_CONTENT, all.varint(0).data});
    check(bag.item(0).count == 7 && !bag.item(0).popTime, "full inventory");
}

void objectives(Game& game) {
    auto& board = game.scoreboard;
    auto receive = [&](int id, const Writer& w) { board.handle(id, Reader(w.data), game.registries); };
    receive(in::SET_PLAYER_TEAM, Writer().utf("team").u8(3).varint(1).utf("me"));
    receive(in::SET_SCORE, Writer().utf("me").utf("obj").varint(3).boolean(false).boolean(false));
    board.slots[2] = "previous";
    receive(in::SET_DISPLAY_OBJECTIVE, Writer().varint(2).utf("obj"));
    check(board.scores.empty() && board.teams.empty() && board.slots[2].empty(), "unknown objective/team");
}

void screens(ScreenHost& host) {
    int commands = 0, closed = 0, subscriptions = 0;
    host.send = [&](int id, const Writer& w) {
        if (id == out::CLIENT_COMMAND && w.data == Bytes{0}) ++commands;
        else if (id == out::DEBUG_SUBSCRIPTION_REQUEST && Reader(w.data).varint() == 1) ++subscriptions;
        else throw std::runtime_error("unexpected send");
    };
    host.open = [&](menus::ScreenPtr screen) { if (!screen) ++closed; };
    host.millis = [] { return 1000; };
    auto win = menus::win(host, "Test", {}, {});
    win->key({41});
    win->key({41});
    win->tick();
    check(commands == 1 && closed == 1, "win screen");
    DebugScreen debug("");
    debug.toggleChart(DebugScreen::Chart::Fps);
    debug.tick(host);
    debug.tick(host);
    check(subscriptions == 1, "duplicate subscription");
    debug.handle({in::GAME_TEST_HIGHLIGHT_POS, Writer().i64(0).i64(0).data}, 1000);
    check(debug.hasMarkers(), "test highlight");
    debug.handle({in::LOGIN, {}}, 1001);
    debug.tick(host);
    check(subscriptions == 2 && !debug.hasMarkers(), "reconfiguration");
    ToastManager toasts(host);
    check(toasts.handle({in::LOW_DISK_SPACE_WARNING, {}}), "disk warning");
}
}  // namespace

int main() try {
    auto game = std::make_unique<mc::Game>("data", nullptr);
    entityEvents(*game);
    objectives(*game);
    mc::Interaction play(*game);
    inventory(play.inventory, game->registries);
    mc::Options options;
    mc::ScreenHost host{*game, play, options};
    screens(host);
    std::puts("net events OK");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
