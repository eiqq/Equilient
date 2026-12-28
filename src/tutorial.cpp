#include "tutorial.h"

namespace mc {
namespace {
using namespace tutorial_data;
constexpr auto treeTag = "minecraft:completes_find_tree_tutorial";
constexpr auto logTag = "minecraft:logs";
constexpr auto plankTag = "minecraft:planks";

Component key(const char* name) {
    Component c;
    c.type = Component::Keybind;
    c.text = name;
    c.style.bold = true;
    return c;
}
}  // namespace

void Tutorial::advance(Step next) {
    if (toast) toasts.hide(*toast), toast.reset();
    step = next;
    ticks = resets = 0;
    host.options.set("tutorialStep", hints[step].name);
    if (save) save();
}

void Tutorial::show(Icon icon, const Hint& hint) {
    toast = icon;
    std::vector<Component> title, body;
    if (icon == Icon::MovementKeys) {
        title = {key("key.forward"), key("key.left"), key("key.back"), key("key.right")};
        body = {key("key.jump")};
    } else if (step == punch_tree) body = {key("key.attack")};
    else if (step == open_inventory) body = {key("key.inventory")};
    toasts.tutorial(icon, Component::translatable(hint.title, std::move(title)), Component::translatable(hint.description, std::move(body)),
                    step == movement || step == punch_tree);
}

void Tutorial::move(bool moved) {
    if (moved && movedAt < 0 && ++moves > moveTime) {
        movedAt = ticks;
        if (toast) toasts.hide(*toast), toast.reset();
    }
    if (std::exchange(turned, false) && turns <= lookTime) ++turns;
    if (movedAt >= 0 && turns > lookTime) return advance(host.game.gameMode == 0 ? find_tree : none);
    if (toast) {
        toasts.progress(*toast, movedAt < 0 ? float(moves) / moveTime : float(turns) / lookTime);
    } else if (ticks >= hints[movement].delay) {
        if (movedAt < 0) show(Icon::MovementKeys, hints[movement]);
        else if (ticks - movedAt >= look.delay) show(Icon::Mouse, look);
    }
}

void Tutorial::tick(bool moved) {
    if (!started) {
        started = true;
        if (!host.options.joinedFirstServer) {
            toasts.socialInteractions();
            host.options.joinedFirstServer = true;
            if (save) save();
        }
        const auto name = host.options.get("tutorialStep");
        for (int i = 0; i < int(none); ++i) if (name == hints[i].name) step = Step(i);
        if (step != none) {
            host.play.inventory.onGetItem = [this](const ItemStack& item) { getItem(item); };
            host.play.onDestroyBlock = [this](int state, float value) { destroyBlock(state, value); };
        }
        return;
    }
    if (step == none) return;
    ++ticks;
    if (step == movement) return move(moved);
    if (host.game.gameMode != 0) return advance(none);
    if (ticks == 1 && step != open_inventory) {
        for (int i = 0; i < 43; ++i) {
            getItem(host.play.inventory.item(i));
            if (ticks == 0) return;
        }
        const auto& reg = host.game.registries;
        if (step == craft_planks) {
            if (menus::hasStatistic(stats, reg.tag("minecraft:item", plankTag), true)) return advance(none);
        } else if (menus::hasStatistic(stats, reg.tag("minecraft:block", treeTag), false)) return advance(craft_planks);
    }
    if (!toast && (ticks >= hints[step].delay || resets > 3))
        show(step == craft_planks ? Icon::WoodenPlanks : step == open_inventory ? Icon::RecipeBook : Icon::Tree, hints[step]);
}

bool Tutorial::tree(int state) {
    const auto& g = host.game;
    if (revision != g.registries.tagRevision) {
        revision = g.registries.tagRevision;
        trees.assign(g.blocks.types.size(), 0);
        auto mark = [&](const char* tag, unsigned char bit) {
            if (auto ids = g.registries.tag("minecraft:block", tag))
                for (int id : *ids) if (id >= 0 && id < int(trees.size())) trees[id] |= bit;
        };
        mark(treeTag, 1);
        mark(logTag, 2);
    }
    return (trees[g.blocks[state].block] & (step == find_tree ? 1 : 2)) != 0;
}

void Tutorial::lookAt(const HitResult& hit) {
    const auto p = hit.pos;
    if (step == find_tree && hit.type == HitResult::Block && tree(host.game.world.block(p.x, p.y, p.z))) advance(punch_tree);
}

void Tutorial::destroyBlock(int state, float progress) {
    if (step != punch_tree) return;
    const bool log = tree(state);
    if (log && progress >= 1) return advance(open_inventory);
    if (toast) toasts.progress(*toast, log && progress > 0 ? progress : 0);
    else if (log && progress <= 0) ++resets;
}

void Tutorial::getItem(const ItemStack& item) {
    if ((step != find_tree && step != punch_tree && step != craft_planks) || item.empty()) return;
    const auto& reg = host.game.registries;
    const auto tag = step == find_tree ? treeTag : step == punch_tree ? logTag : plankTag;
    if (reg.tagged("minecraft:item", tag, reg.id("minecraft:item", item.item))) advance(step == craft_planks ? none : craft_planks);
}

void Tutorial::openInventory() {
    if (step == open_inventory) advance(craft_planks);
}
}  // namespace mc
