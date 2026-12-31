// 서버·창 없이 실제 수신 경로와 가방 입력을 함께 검사한다.
#include "../commands.h"
#include "../container_screen.h"
#include "../edit_screens.h"
#include "../gen/packet_ids.h"
#include "../item_tooltip.h"
#include "../option_screens.h"
#include "../version.h"

#include <filesystem>
#include <fstream>
#include <iostream>

using namespace mc;
namespace in = packets::play_in;
namespace out = packets::play_out;

int main() try {
    Game g{"data", nullptr};
    Interaction play(g);
    auto& inv = play.inventory;
    Options options;
    Language language;
    ScreenHost host{g, play, options};
    host.language = &language;
    std::vector<Packet> sent;
    host.send = [&](int id, const Writer& w) { sent.push_back({id, w.data}); };
    auto check = [](bool ok, const char* where) { if (!ok) throw std::runtime_error(where); };
    auto entity = [&](int id, const char* name) -> Entity& {
        return g.entities.add(id, g.registries.id("minecraft:entity_type", name));
    };
    inv.handle({in::LOGIN, {}});
    g.playerId = g.entities.playerId = 1;
    g.entities.context.inventory = &inv;
    entity(1, "player");
    g.gameMode = 1;
    const auto stone = newItemStack("minecraft:stone");
    Writer stack;
    stack.varint(1).varint(g.registries.id("minecraft:item", stone.item)).varint(0).varint(0);
    auto creative = creativeScreen(host);
    creative->layout(500, 300);
    inv.carried() = stone;
    play.handle({in::SET_CURSOR_ITEM, {0}}, isCreativeScreen(creative.get()));
    check(inv.carried().item == stone.item, "creative cursor");
    auto drop = [&] {
        const MousePress click{0, 0, 3};
        creative->pressed(click);
        creative->released(click);
    };
    for (int i = 0; i < 64; ++i) {
        inv.carried() = stone;
        drop();
        check(inv.carried().empty() && sent.size() == std::size_t(i + 1) && sent.back().id == out::SET_CREATIVE_MODE_SLOT, "creative drop");
    }
    inv.carried() = stone;
    drop();
    check(sent.size() == 64 && !inv.carried().empty(), "drop throttling");
    inv.tick();
    drop();
    check(sent.size() == 65 && inv.carried().empty(), "drop recovery");
    creative.reset();
    play.handle({in::SET_CURSOR_ITEM, stack.data});
    check(!inv.carried().empty(), "normal cursor");

    {   // 이 서버가 모르는 아이템이 든 단축바는 다른 단축바를 저장해도 남는다
        auto& bars = containers::hooks(host).hotbarFile = std::filesystem::temp_directory_path() / "equilient_hotbar_check.nbt";
        auto key = [](Writer& w, int type, std::string_view s) -> Writer& { return w.u8(type).u16(int(s.size())).raw(s.data(), s.size()); };
        Writer w;
        key(w.u8(Nbt::Compound).u16(0), Nbt::List, "0").u8(Nbt::Compound).i32(9);
        key(w, Nbt::String, "id").u16(11).raw("other:thing", 11);
        for (int i = 0; i < 10; ++i) w.u8(0);
        std::ofstream(bars, std::ios::binary).write(reinterpret_cast<const char*>(w.data.data()), std::streamsize(w.data.size()));
        inv.item(4) = stone;
        creativeHotbar(host, 1, false);
        std::ifstream file(bars, std::ios::binary);
        Bytes data(std::istreambuf_iterator<char>{file}, {});
        file.close();
        std::filesystem::remove(bars);
        Reader r(data);
        r.u8(), r.u16();
        const Nbt tag = Nbt::read(r, Nbt::Compound);
        const Nbt *first = tag.find("0"), *second = tag.find("1");
        check(first && first->list.size() == 9 && first->list[0].string("id") == "other:thing", "unknown hotbar item kept");
        check(second && second->list.size() == 9 && second->list[4].string("id") == stone.item && tag.i32("DataVersion") == MC_DATA, "hotbar saved");
        inv.item(4) = {};
    }
    for (int length : {10, 50, 51}) {  // 50자가 넘는 이름의 아이템을 모루에 올려도 이름을 바꾸겠다고 하지 않는다
        Writer w;
        w.varint(1).varint(g.registries.id("minecraft:menu", "anvil")).u8(Nbt::String).u16(1).raw("a", 1);
        inv.handle({in::OPEN_SCREEN, w.data});
        inv.slot(0) = stone;
        inv.slot(0).components["minecraft:custom_name"] = parseSnbt('"' + std::string(std::size_t(length), 'n') + '"');
        sent.clear();
        const auto anvil = containerScreen(host);
        anvil->layout(500, 300);
        check(sent.size() == (length > 50 ? 0u : 1u) && (sent.empty() || sent[0].id == out::RENAME_ITEM), "anvil name");
        inv.slot(1) = stone;
        inv.performed();
        check(sent.size() == (length > 50 ? 0u : 1u), "anvil second slot");
        inv.close(host.send);
    }

    {   // 모루로 글을 받는 플러그인: 서버가 채워 둔 결과와 가격은 이름 칸을 맞춘 뒤에도 남는다
        inv.handle({in::OPEN_SCREEN, Writer().varint(1).varint(g.registries.id("minecraft:menu", "anvil")).u8(Nbt::String).u16(1).raw("a", 1).data});
        inv.slot(0) = stone;
        inv.slot(0).components["minecraft:custom_name"] = parseSnbt("'Search'");
        inv.slot(2) = stone;
        inv.handle({in::CONTAINER_SET_DATA, Writer().varint(1).u16(0).u16(5).data});
        const auto anvil = containerScreen(host);
        anvil->layout(500, 300);
        check(inv.slot(2).item == stone.item && inv.data(0) == 5, "anvil result of the server");
        inv.close(host.send);
    }

    entity(2, "horse");
    entity(3, "item");
    auto mount = [&](int id) { play.handle({in::MOUNT_SCREEN_OPEN, Writer().varint(7).varint(0).i32(id).data}); };
    mount(2);
    check(inv.openedMount() && inv.containerId() == 7, "mount");
    mount(3);
    check(!inv.openedMount() && inv.containerId() == 7, "unsupported mount");
    mount(4);
    check(!inv.openedMount() && inv.containerId() == 7, "removed mount");
    inv.close(host.send);
    auto equip = [&](int id) {
        Writer w;
        w.varint(id).u8(128).raw(stack.data.data(), stack.data.size()).u8(5).raw(stack.data.data(), stack.data.size());
        g.handle(State::Play, {in::SET_EQUIPMENT, w.data});
    };
    inv.select(3);
    equip(1);
    check(inv.item(0).empty() && inv.item(3).item == stone.item && inv.item(39).item == stone.item, "local equipment");
    equip(3);
    check(g.entities.find(3)->equipment.empty(), "nonliving equipment");
    g.handle(State::Play, {in::ENTITY_EVENT, Writer().i32(1).u8(55).data});
    check(inv.hand().empty() && inv.hand(1).item == stone.item, "hand swap");

    sent.clear();
    inv.sync(host.send);
    sent.clear();
    InteractionInput input;
    input.slotSynced = true;
    inv.select(2);
    input.swap = 1;
    play.tick(host.send, input);
    check(sent.size() == 1 && sent.front().id == out::PLAYER_ACTION, "swap order");
    inv.sync(host.send);
    check(sent.size() == 2 && sent.back().id == out::SET_CARRIED_ITEM, "next tick selection");
    entity(4, "command_block_minecart");
    Commands commands;
    std::unique_ptr<Screen> editor;
    host.open = [&](std::unique_ptr<Screen> s) { editor = std::move(s); };
    input = {};
    input.use = 1;
    input.hit.emplace();
    input.hit->type = HitResult::Entity;
    input.hit->entity = 4;
    auto interact = [&](bool master) {
        editor.reset();
        input.gameMaster = master;
        play.tick(host.send, input, [&](const InteractionEvent& e) {
            if (e.kind == InteractionEvent::EditMinecart || e.kind == InteractionEvent::EditBlock)
                edit::openEditor(host, e, commands);
        });
    };
    inv.hand(1) = {};
    interact(false);
    check(!editor, "denied editor");
    interact(true);
    check(bool(editor), "command cart");

    Writer dimension, biome, login, chunk;
    dimension.utf("dimension_type").varint(1).utf("overworld").boolean(true).u8(Nbt::Compound)
        .u8(Nbt::Int).u16(5).raw("min_y", 5).i32(0).u8(Nbt::Int).u16(6).raw("height", 6).i32(16).u8(0);
    biome.utf("worldgen/biome").varint(1).utf("plains").boolean(true).u8(Nbt::Compound).u8(0);
    g.registries.readRegistryData(Reader(dimension.data));
    g.registries.readRegistryData(Reader(biome.data));
    login.i32(1).boolean(false).varint(0).varint(1).varint(2).varint(2).u8(0).u8(0).u8(0).varint(0).utf("overworld").i64(0);
    g.world.handle(in::LOGIN, Reader(login.data));
    chunk.i32(0).i32(0).varint(0).varint(8).i64(0);
    for (int i = 0; i < 7; ++i) chunk.varint(0);
    g.world.handle(in::LEVEL_CHUNK_WITH_LIGHT, Reader(chunk.data));
    {   // 표지판의 내용이 청크와 따로 온다 (Paper 는 한 청크에 아주 많으면 넘친 것을 청크 뒤에 보낸다)
        Writer section, signs;
        section.u16(4096).u16(0).u8(0).varint(g.blocks.defaultState("minecraft:oak_sign")).u8(0).varint(0);
        signs.i32(1).i32(0).varint(0).varint(int(section.data.size())).raw(section.data.data(), section.data.size());
        for (int i = 0; i < 7; ++i) signs.varint(0);
        g.world.handle(in::LEVEL_CHUNK_WITH_LIGHT, Reader(signs.data));
        const BlockPos at{20, 3, 5};
        const auto send = [&](const char* type) {
            g.world.handle(in::BLOCK_ENTITY_DATA, Reader(Writer().i64(World::packed(at)).varint(g.registries.id("minecraft:block_entity_type", type)).u8(Nbt::Compound).u8(Nbt::Byte).u16(1).raw("a", 1).u8(1).u8(0).data));
        };
        check(!g.world.blockEntity(at), "sign without its data");
        send("chest");
        check(!g.world.blockEntity(at), "data of another block entity");
        send("sign");
        check(g.world.blockEntity(at) && g.world.blockEntity(at)->data.i32("a") == 1, "sign after its chunk");
    }
    for (int i = 100; i < 140; ++i) {  // 높이 쌓아 태워도 맨 위까지 따라온다
        entity(i, "armor_stand").pos = {8, 2, 8};
        if (i > 100) g.handle(State::Play, {in::SET_PASSENGERS, Writer().varint(i - 1).varint(1).varint(i).data});
    }
    g.entities.find(100)->pos[0] = 9;
    g.entities.tick(true, 10);
    check(g.entities.find(139)->pos[0] == 9 && g.entities.find(139)->pos[1] > g.entities.find(138)->pos[1], "tall stack of riders");
    input.hit->type = HitResult::Block;
    input.hit->pos = {1, 1, 1};
    for (auto* name : {"minecraft:command_block", "minecraft:structure_block", "minecraft:jigsaw",
                       "minecraft:test_block", "minecraft:test_instance_block"}) {
        g.world.setBlock(input.hit->pos, g.blocks.defaultState(name));
        interact(false);
        check(!editor, "denied block editor");
        interact(true);
        check(bool(editor), name);
    }

    g.handle(State::Configuration, {packets::configuration_in::UPDATE_ENABLED_FEATURES,
        Writer().varint(1).utf("minecraft:minecart_improvements").data});
    inv.hand() = stone;
    input.attack = 1;
    sent.clear();
    play.tick(host.send, input);
    check(sent.empty() && g.entities.context.newMinecarts, "disabled item actions");
    inv.hand() = {};
    input.attack = 0;
    interact(true);
    check(!editor && sent.size() == 1 && sent[0].id == out::USE_ITEM_ON, "disabled block");
    const auto tip = itemTooltip(stone, false, &g.registries);
    check(!tip.empty() && tip.back().text == "item.disabled", "disabled item tooltip");
    const auto info = optionClientInformation(options, true);
    Reader r(info.data);
    r.utf(); r.u8(); r.varint(); r.boolean(); r.u8(); r.varint();
    check(r.boolean(), "text filtering");
    std::cout << "interaction packets OK\n";
    return 0;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
