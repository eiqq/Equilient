#pragma once
// dev/tools/oracle/TutorialData.java
namespace mc::tutorial_data {
enum Step { movement, find_tree, punch_tree, open_inventory, craft_planks, none, };
struct Hint { const char *name, *title, *description; int delay; };
constexpr Hint hints[] = {
    {"movement", "tutorial.move.title", "tutorial.move.description", 100},
    {"find_tree", "tutorial.find_tree.title", "tutorial.find_tree.description", 6000},
    {"punch_tree", "tutorial.punch_tree.title", "tutorial.punch_tree.description", 600},
    {"open_inventory", "tutorial.open_inventory.title", "tutorial.open_inventory.description", 600},
    {"craft_planks", "tutorial.craft_planks.title", "tutorial.craft_planks.description", 1200},
    {"none", nullptr, nullptr, 0},
};
constexpr Hint look{"", "tutorial.look.title", "tutorial.look.description", 20};
constexpr int moveTime = 40, lookTime = 40;
}
