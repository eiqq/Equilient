// dev/tools/oracle.sh TutorialData --check build/tutorial/check.tsv
#include "../tutorial.h"
#include "../gen/packet_ids.h"
#include <fstream>
#include <iostream>

int main(int argc, char** argv) try {
    using namespace mc;
    using namespace packets::play_in;
    std::ifstream expected(argc > 1 ? argv[1] : "build/tutorial/check.tsv");
    if (!expected) throw std::runtime_error("튜토리얼 정답지 없음");
    Game game("data", nullptr);
    Interaction play(game);
    Options options;
    ScreenHost host{game, play, options};
    auto menus = menus::makeSession();
    ToastManager toasts(host);
    int saves = 0;
    menus::Action save = [&] { ++saves; };
    std::optional<Tutorial> tutorial;
    auto start = [&](const std::string& name) {
        options.set("tutorialStep", name);
        tutorial.emplace(host, toasts, menus, save);
        tutorial->tick(false);
    };
    const auto state = game.blocks.defaultState("minecraft:oak_log");
    const int wood = game.registries.id("minecraft:item", "oak_log"), plank = game.registries.id("minecraft:item", "oak_planks");
    Writer tags;
    tags.varint(2).utf("minecraft:block").varint(1).utf("logs").varint(1).varint(game.blocks[state].block)
        .utf("minecraft:item").varint(3).utf("logs").varint(1).varint(wood).utf("planks").varint(1).varint(plank)
        .utf("completes_find_tree_tutorial").varint(1).varint(wood);
    game.registries.readTags(Reader(tags.data));
    start("movement");
    if (!options.joinedFirstServer || saves != 1) throw std::runtime_error("첫 접속 저장 실패");
    int checks = 0, items = 0, punches = 0;
    for (std::string event, value, step; expected >> event >> value >> step;) {
        auto compare = [&] {
            ++checks;
            if (options.get("tutorialStep") != step) throw std::runtime_error(event + " " + value + " -> " + options.get("tutorialStep") + " != " + step);
        };
        if (event == "move") {
            tutorial->mouse(std::stod(value), 0);
            tutorial->tick(true);
        } else if (event == "item") {
            for (int id : {CONTAINER_SET_SLOT, SET_CURSOR_ITEM, SET_PLAYER_INVENTORY}) {
                start(value);
                Writer w;
                if (id == CONTAINER_SET_SLOT) w.varint(0).varint(1).u16(36);
                if (id == SET_PLAYER_INVENTORY) w.varint(1);
                w.varint(1).varint(value == "craft_planks" ? plank : wood).varint(0).varint(0);
                play.handle({id, w.data});
                compare();
                ++items;
            }
            continue;
        } else if (event == "punch") {
            if (!punches++) start("punch_tree");
            play.onDestroyBlock(state, std::stof(value));
        } else if (event == "open") tutorial->openInventory();
        else throw std::runtime_error(event);
        compare();
    }
    if (!expected.eof() || checks < 50 || items != 9 || punches != 4) throw std::runtime_error("튜토리얼 검사 누락");
    std::cout << "튜토리얼 " << checks << "개 일치\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
