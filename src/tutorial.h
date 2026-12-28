#pragma once
#include "gen/tutorial.h"
#include "menu_screens.h"
#include "toasts.h"
#include <cmath>
#include <utility>

namespace mc {

class Tutorial {
public:
    Tutorial(ScreenHost& host, ToastManager& toasts, const menus::MenuSession& menus, const menus::Action& save)
        : host(host), toasts(toasts), stats(menus), save(save) {}
    void tick(bool moved);
    void mouse(double dx, double dy) {
        if (step == tutorial_data::movement && (std::abs(dx) > 0.01 || std::abs(dy) > 0.01)) turned = true;
    }
    bool finding() const { return step == tutorial_data::find_tree; }
    void lookAt(const HitResult& hit);
    void openInventory();

private:
    using Step = tutorial_data::Step;
    using Icon = ToastManager::Icon;
    ScreenHost& host;
    ToastManager& toasts;
    const menus::MenuSession& stats;
    const menus::Action& save;
    Step step = tutorial_data::none;
    std::optional<Icon> toast;
    bool started = false, turned = false;
    int ticks = 0, moves = 0, turns = 0, movedAt = -1, resets = 0;
    int revision = -1;
    std::vector<unsigned char> trees;
    void advance(Step next);
    void move(bool moved);
    void show(Icon icon, const tutorial_data::Hint& hint);
    void getItem(const ItemStack& stack);
    void destroyBlock(int state, float progress);
    bool tree(int state);
};

}  // namespace mc
