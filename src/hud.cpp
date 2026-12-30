#include "hud.h"
#include "random.h"
#include "version.h"

#include <algorithm>
#include <cmath>

namespace mc {
namespace {
using Color = std::uint32_t;
constexpr Color white = 0xffffffffu;
Color alpha(int a) { return Color(a) << 24; }
Color fade(float a) { return alpha(mth::floor(a * 255)) | 0xffffff; }
Color rgb(float r, float g, float b) {
    auto c = [](float f) { return Color(std::clamp(int(f * 255), 0, 255)); };
    return 0xff000000 | (c(r) << 16) | (c(g) << 8) | c(b);
}
Color rainbow(float t) {
    const float h = t / 50 * 6, v = 0.6f, s = 0.7f;
    const int i = int(h) % 6;
    const float f = h - float(i), p = v * (1 - s), q = v * (1 - f * s), u = v * (1 - (1 - f) * s);
    switch (i) {
        case 0: return rgb(v, u, p);
        case 1: return rgb(q, v, p);
        case 2: return rgb(p, v, u);
        case 3: return rgb(p, q, v);
        case 4: return rgb(u, p, v);
        default: return rgb(v, p, q);
    }
}
int widthOf(GuiGraphics& g, const Component& c) { return g.font.width(visualOrder(flatten(c, g.language))); }
int progress(float amount) { return mth::floor(amount * 181) + (amount > 0 ? 1 : 0); }
Component nameOf(const ItemStack& stack) {
    if (const auto* name = stack.component("minecraft:custom_name")) return Component::fromNbt(*name);
    if (const auto* book = stack.component("minecraft:written_book_content")) {
        if (const auto* field = book->find("title")) {
            auto raw = field->type == Nbt::String ? field->text : field->string("raw");
            if (raw.find_first_not_of(" \t\r\n") != std::string::npos) return Component::literal(raw);
        }
    }
    const auto& id = stack.item;
    if (id == "minecraft:compass" && stack.component("minecraft:lodestone_tracker"))
        return Component::translatable("item.minecraft.lodestone_compass");
    if (id == "minecraft:shield") {
        if (const auto* color = stack.component("minecraft:base_color")) return Component::translatable("item.minecraft.shield." + color->text);
    } else if (id == "minecraft:player_head") {
        if (const auto* profile = stack.component("minecraft:profile")) {
            const auto player = profile->type == Nbt::String ? profile->text : profile->string("name");
            if (!player.empty()) return Component::translatable("block.minecraft.player_head.named", {Component::literal(player)});
        }
    } else if (id == "minecraft:potion" || id == "minecraft:tipped_arrow" || id == "minecraft:splash_potion" || id == "minecraft:lingering_potion") {
        if (const auto* potion = stack.component("minecraft:potion_contents")) {
            auto effect = splitId(potion->type == Nbt::String ? potion->text : potion->string("potion", "empty")).second;
            if (effect.rfind("long_", 0) == 0) effect.erase(0, 5);
            else if (effect.rfind("strong_", 0) == 0) effect.erase(0, 7);
            return Component::translatable("item.minecraft." + splitId(id).second + ".effect." + potion->string("custom_name", effect));
        }
    }
    if (const auto* name = stack.component("minecraft:item_name")) return Component::fromNbt(*name);
    return {};
}
Component styledName(const Component& name, const ItemStack& stack) {
    Component display;
    display.extra.push_back(name);
    const auto* rarity = stack.component("minecraft:rarity");
    const auto* enchanted = stack.component("minecraft:enchantments");
    std::string r = rarity ? rarity->text : "common";
    if (enchanted && !enchanted->fields.empty()) r = r == "rare" || r == "epic" ? "epic" : "rare";
    display.style.applyLegacy(r == "epic" ? u'd' : r == "rare" ? u'b' : r == "uncommon" ? u'e' : u'f');
    if (stack.component("minecraft:custom_name")) display.style.italic = true;
    return display;
}
bool has(const HudInput& in, const char* id) {
    for (const auto& e : in.effects) if (fullId(e.id) == id) return true;
    return false;
}
}  // namespace

void HudParts::begin(unsigned parts) {
    static constexpr unsigned group[] = {
        Hud::Hotbar, Hud::Hotbar, Hud::Health, Hud::Health, Hud::Health, Hud::Health, Hud::Health,
        Hud::Bars, Hud::Bars, Hud::Bars, Hud::Bars, Hud::Hotbar, Hud::Crosshair, Hud::Effects, Hud::Boss,
        Hud::Sidebar, Hud::Chat, Hud::Titles, Hud::Action, Hud::Tab, Hud::Subtitles, Hud::Camera, Hud::Camera,
        Hud::Camera, Hud::Camera, Hud::Camera, Hud::Camera, Hud::Sleep, Hud::Hotbar | Hud::Crosshair, Hud::Hotbar, Hud::Hotbar, Hud::Camera};
    static_assert(std::size(group) == Count);
    for (int i = 0; i < Count; ++i) if (parts & group[i]) entries[i].drawn = false;
    if (parts & Hud::Health) lift = 0;
}

Hud::Layer Hud::layer(GuiGraphics& g, const HudInput& in, HudParts::Id id, GuiRect box, Portion portion) {
    Layer out;
    auto& p = custom->entries[id];
    if (p.hidden || box.w < 0) {
        out.draw = false;
        return out;
    }
    p.drawn |= portion != Middle;
    p.box = {box.x + p.dx, box.y + p.dy, int(std::lround(float(box.w) * p.scale)), int(std::lround(float(box.h) * p.scale))};
    const bool first = portion == Whole || portion == First;
    out.g = &g, out.in = &in, out.part = &p, out.id = id;
    if (p.opacity < 1) g.push(), g.opacity(p.opacity), out.faded = true;
    if (first) for (auto* guest : p.before) guest->part(id + HudParts::Before, g, in, p.box);
    if (p.replacement) {
        if (first) p.replacement->part(id, g, in, p.box);
        out.draw = false;
    } else if (p.dx || p.dy || p.scale != 1) {
        g.push(), out.moved = true;
        g.translate(float(p.box.x), float(p.box.y));
        g.scale(p.scale, p.scale);
        g.translate(float(-box.x), float(-box.y));
    }
    out.last = portion == Whole || portion == Last;
    return out;
}
void Hud::Layer::close() {
    if (moved) g->pop();
    if (last) for (auto* guest : part->after) guest->part(id + HudParts::After, *g, *in, part->box);
    if (faded) g->pop();
}

void Hud::crosshair(GuiGraphics& g, const HudInput& in) {
    if (!in.firstPerson || in.debugCrosshair || (in.spectator && !in.spectatorInteractable)) return;
    g.nextStratum();
    if (auto part = custom ? layer(g, in, HudParts::Crosshair, {(g.width() - 15) / 2, (g.height() - 15) / 2, 15, 15}) : Layer{})
        g.sprite("hud/crosshair", (g.width() - 15) / 2, (g.height() - 15) / 2, 15, 15, white, "crosshair");
    if (in.attack != HudInput::Attack::Crosshair) return;
    const int x = g.width() / 2 - 8, y = g.height() / 2 + 9;
    if (in.strength < 1) {
        auto part = custom ? layer(g, in, HudParts::Attack, {x, y, 16, 4}) : Layer{};
        if (!part) return;
        g.sprite("hud/crosshair_attack_indicator_background", x, y, 16, 4, white, "crosshair");
        g.spritePart("hud/crosshair_attack_indicator_progress", 16, 4, 0, 0, x, y, int(in.strength * 17), 4, white, "crosshair");
    } else if (in.livingTargetInRange && in.attackDelay > 5) {
        if (auto part = custom ? layer(g, in, HudParts::Attack, {x, y, 16, 16}) : Layer{})
            g.sprite("hud/crosshair_attack_indicator_full", x, y, 16, 16, white, "crosshair");
    }
}
void Hud::hotbar(GuiGraphics& g, const HudInput& in) {
    const int x = g.width() / 2, y = g.height();
    const GuiRect bar{x - 91, y - 22, 182, 22}, hand{x + (in.leftHanded ? 91 : -120), y - 23, 29, 24};
    if (auto part = custom ? layer(g, in, HudParts::Hotbar, bar, First) : Layer{}) {
        g.sprite("hud/hotbar", x - 91, y - 22, 182, 22);
        g.sprite("hud/hotbar_selection", x - 92 + in.selected * 20, y - 23, 24, 23);
    }
    if (!in.offhand.stack.empty()) if (auto part = custom ? layer(g, in, HudParts::Offhand, hand, First) : Layer{}) {
        if (in.leftHanded) g.sprite("hud/hotbar_offhand_right", x + 91, y - 23, 29, 24);
        else g.sprite("hud/hotbar_offhand_left", x - 120, y - 23, 29, 24);
    }
    auto slot = [&](const HudInput::Slot& s, int left, int seed) {
        if (s.stack.empty()) return;
        const float pop = s.pop > 0 ? s.pop - in.partial : 0;
        if (s.pop > 0 || s.cooldown > 0) in.moving();
        if (pop > 0) {
            const float squeeze = 1 + pop / 5;
            g.push();
            g.translate(float(left + 8), float(y - 7));
            g.scale(1 / squeeze, (squeeze + 1) / 2);
            g.translate(float(-left - 8), float(7 - y));
        }
        auto ctx = s.context;
        if (!ctx.owner) {
            ctx.owner = ctx.living = ctx.player = ctx.localPlayer = ctx.viewEntity = true;
            ctx.entityType = "minecraft:player";
        }
        ctx.seed = seed;
        ctx.selected = seed <= 9 && seed - 1 == in.selected;
        ctx.leftHanded = in.leftHanded;
        g.item(s.stack, left, y - 19, ctx);
        if (pop > 0) g.pop();
        g.itemDecorations(s.stack, left, y - 19, s.cooldown);
        if (auto draw = addons::Controls::item) draw(g, s.stack, left, y - 19, "hotbar");
    };
    if (auto part = custom ? layer(g, in, HudParts::Hotbar, bar, Last) : Layer{})
        for (int i = 0; i < 9; ++i) slot(in.hotbar[i], x - 88 + i * 20, i + 1);
    if (!in.offhand.stack.empty()) if (auto part = custom ? layer(g, in, HudParts::Offhand, hand, Last) : Layer{})
        slot(in.offhand, x + (in.leftHanded ? 101 : -117), 10);
    if (in.attack == HudInput::Attack::Hotbar && in.strength < 1) {
        const int left = x + (in.leftHanded ? -113 : 97), h = int(in.strength * 19);
        auto part = custom ? layer(g, in, HudParts::Attack, {left, y - 20, 18, 18}) : Layer{};
        if (!part) return;
        g.sprite("hud/hotbar_attack_indicator_background", left, y - 20, 18, 18);
        g.spritePart("hud/hotbar_attack_indicator_progress", 18, 18, 0, 18 - h, left, y - 2 - h, 18, h);
    }
}
void Hud::effects(GuiGraphics& g, const HudInput& in) {
    if (in.effectsOnScreen || in.effects.empty()) return;
    auto list = in.effects;
    std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
        if (a.ambient != b.ambient) return a.ambient;
        if (!a.ambient && std::min(a.duration, b.duration) <= 32147 && a.duration != b.duration)
            return a.duration == -1 || (b.duration != -1 && a.duration > b.duration);
        return a.color > b.color;
    });
    int good = 0, bad = 0;
    auto part = custom ? layer(g, in, HudParts::Effects, [&] {
        int a = 0, b = 0;
        for (const auto& e : list) if (e.showIcon) ++(e.beneficial ? a : b);
        int w = 25 * std::max(a, b);
        return GuiRect{g.width() - w, a ? 1 : 27, w - 1, a && b ? 50 : 24};
    }()) : Layer{};
    if (!part) return;
    for (const auto& e : list) {
        if (!e.showIcon) continue;
        const int x = g.width() - 25 * (e.beneficial ? ++good : ++bad), y = e.beneficial ? 1 : 27;
        g.sprite(e.ambient ? "hud/effect_background_ambient" : "hud/effect_background", x, y, 24, 24);
        float opacity = 1;
        if (!e.ambient && e.duration >= 0 && e.duration <= 200) {
            const float left = float(e.duration), used = float(10 - e.duration / 20);
            opacity = std::clamp(left / 10 / 5 * 0.5f, 0.0f, 0.5f)
                + mth::cos(left * kPi / 5) * std::clamp(used / 10 * 0.25f, 0.0f, 0.25f);
            opacity = std::clamp(opacity, 0.0f, 1.0f);
        }
        const auto id = splitId(e.id);
        g.sprite(id.first + ":mob_effect/" + id.second, x + 3, y + 3, 18, 18, fade(opacity));
    }
}
void Hud::bosses(GuiGraphics& g, const HudInput& in) {
    if (in.bosses.empty()) return;
    g.nextStratum();
    int y = 12;
    const int x = g.width() / 2 - 91;
    auto part = custom ? layer(g, in, HudParts::Bosses, {x, 3, 182, 19 * std::min(int(in.bosses.size()), std::max(1, (g.height() / 3 + 6) / 19)) - 5}) : Layer{};
    if (!part) return;
    for (const auto& boss : in.bosses) {
        auto bar = [&](const char* suffix, int width) {
            if (width <= 0) return;
            g.spritePart("boss_bar/" + boss.color + suffix, 182, 5, 0, 0, x, y, width, 5);
            if (boss.notches) g.spritePart("boss_bar/notched_" + std::to_string(boss.notches) + suffix, 182, 5, 0, 0, x, y, width, 5);
        };
        bar("_background", 182);
        if (boss.previous && in.millis - boss.changedAt <= 100) in.moving();
        bar("_progress", progress(boss.value(in.millis)));
        g.text(boss.name, g.width() / 2 - widthOf(g, boss.name) / 2, y - 9, white);
        y += 19;
        if (y >= g.height() / 3) break;
    }
}
float HudInput::Boss::value(std::int64_t now) const {
    return previous ? mth::lerp(std::clamp(float(now - changedAt) / 100, 0.0f, 1.0f), *previous, progress) : progress;
}
void HudInput::Boss::update(float next, std::int64_t now) {
    previous = value(now);
    progress = next;
    changedAt = now;
}
std::uint32_t HudInput::background(float fallback) const {
    return alpha(mth::floor((backgroundForChatOnly ? fallback : backgroundOpacity) * 255));
}
bool Hud::same(const Component& a, const Component& b) {
    if (a.type != b.type || a.text != b.text || a.fallback != b.fallback || !(a.style == b.style)) return false;
    if (a.object != b.object && (!a.object || !b.object || !(*a.object == *b.object))) return false;
    return std::equal(a.with.begin(), a.with.end(), b.with.begin(), b.with.end(), same)
        && std::equal(a.extra.begin(), a.extra.end(), b.extra.begin(), b.extra.end(), same);
}
#if MC >= 260400
void Hud::tickHealth(const HudInput& in) {
    if (!in.cameraPlayer) return;
    const int hp = int(std::ceil(in.health));
    if (hp != lastHealth && in.damageCooldown > 0) healthTime = in.millis, blinkUntil = ticks + (hp < lastHealth ? 20 : 10);
    if (in.millis - healthTime > 1000) displayHealth = hp, healthTime = in.millis;
    lastHealth = hp;
}
#endif
void Hud::tick(const HudInput& in) {
    if (actionTime > 0) --actionTime;
    if (titleTime > 0 && --titleTime == 0) clearTitles();
    ++ticks;
#if MC >= 260400
    tickHealth(in);
#endif
    vignette += (std::clamp(1 - in.brightness, 0.0f, 1.0f) - vignette) * 0.01f;
    const auto& stack = in.hotbar[std::clamp(in.selected, 0, 8)].stack;
    if (stack.empty()) {
        highlight = 0;
        held.clear();
    } else {
        Component name = in.hoverName ? *in.hoverName : nameOf(stack);
        if (held != stack.item || !same(name, heldName)) highlight = int(40 * in.notificationTime);
        else if (highlight > 0) --highlight;
        held = stack.item;
        heldName = std::move(name);
        heldDisplay = styledName(heldName, stack);
    }
}
void Hud::setTitle(Component text) {
    if (addons::Controls::title && !addons::Controls::title("title", &text, nullptr)) return;
    title = std::move(text); titleTime = fadeIn + stay + fadeOut;
}
void Hud::setSubtitle(Component text) {
    if (addons::Controls::title && !addons::Controls::title("subtitle", &text, nullptr)) return;
    subtitle = std::move(text);
}
void Hud::setTimes(int a, int b, int c) {
    if (auto filter = addons::Controls::title) {
        int times[] = {a,b,c};
        if (!filter("times", nullptr, times)) return;
        a = times[0], b = times[1], c = times[2];
    }
    if (a >= 0) fadeIn = a;
    if (b >= 0) stay = b;
    if (c >= 0) fadeOut = c;
    if (titleTime > 0) titleTime = fadeIn + stay + fadeOut;
}
void Hud::clearTitles() { title.reset(); subtitle.reset(); titleTime = 0; }
void Hud::setOverlayMessage(Component text, bool animate) {
    if (addons::Controls::title && !addons::Controls::title("actionbar", &text, nullptr)) return;
    action = std::move(text);
    animateAction = animate;
    actionTime = 60;
}
void Hud::backdrop(GuiGraphics& g, const HudInput& in, const Component& text, int x, int y, int width, Color color) {
    const auto bg = in.background(0);
    if (bg) g.fill(x - 2, y - 2, x + width + 2, y + 11, ((bg >> 24) * (color >> 24) / 255) << 24);
    g.text(text, x, y, color);
}
void Hud::titles(GuiGraphics& g, const HudInput& in, unsigned parts) {
    if ((parts & Action) && action && actionTime > 0) {
        const float t = float(actionTime) - in.partial;
        const int opacity = std::min(int(t * 255 / 20), 255);
        if (actionTime <= 21 || animateAction) in.moving();
        if (opacity > 0) {
            g.nextStratum();
            const int w = widthOf(g, *action), y = g.height() - 72 - (custom ? custom->lift : 0);
            if (auto part = custom ? layer(g, in, HudParts::Actionbar, {g.width() / 2 - w / 2, y, w, 9}) : Layer{}) {
                g.push();
                g.translate(float(g.width() / 2), float(y + 4));
                backdrop(g, in, *action, -w / 2, -4, w, alpha(opacity) | ((animateAction ? rainbow(t) : white) & 0xffffff));
                g.pop();
            }
        }
    }
    if (!(parts & Titles) || !title || titleTime <= 0) return;
    const float t = float(titleTime) - in.partial;
    int opacity = 255;
    if (titleTime > fadeOut + stay || titleTime <= fadeOut) in.moving();
    if (titleTime > fadeOut + stay) opacity = int((float(fadeIn + stay + fadeOut) - t) * 255 / float(fadeIn));
    if (titleTime <= fadeOut) opacity = int(t * 255 / float(fadeOut));
    if (opacity <= 0) return;
    g.nextStratum();
    auto part = custom ? layer(g, in, HudParts::Title, [&] {
        int w = widthOf(g, *title) * 4;
        if (subtitle) w = std::max(w, widthOf(g, *subtitle) * 2);
        return GuiRect{g.width() / 2 - w / 2, g.height() / 2 - 40, w, subtitle ? 68 : 36};
    }()) : Layer{};
    if (!part) return;
    g.push();
    g.translate(float(g.width() / 2), float(g.height() / 2));
    auto line = [&](const Component& c, float scale, int y) {
        g.push();
        g.scale(scale, scale);
        const int w = widthOf(g, c);
        backdrop(g, in, c, -w / 2, y, w, alpha(std::min(255, opacity)) | 0xffffff);
        g.pop();
    };
    line(*title, 4, -10);
    if (subtitle) line(*subtitle, 2, 5);
    g.pop();
}
void Hud::camera(GuiGraphics& g, const HudInput& in) {
    const int w = g.width(), h = g.height();
    const GuiRect full{0, 0, w, h};
    if (in.vignette) if (auto part = custom ? layer(g, in, HudParts::Vignette, full) : Layer{}) {
        const float k = std::clamp(in.borderWarning, 0.0f, 1.0f), b = std::clamp(vignette, 0.0f, 1.0f);
        const float gb = b + (1 - b) * k;
        g.blit("minecraft:textures/misc/vignette.png", 0, 0, w, h, 0, 1, 0, 1, rgb(b * (1 - k), gb, gb), "vignette");
    }
#if MC < 260400
    scope = mth::lerp(0.5f * in.deltaTicks, scope, 1.125f);
#endif
    if (in.firstPerson && in.scoping) {
        in.moving();
        const int size = mth::floor(float(std::min(w, h)) * scope);
        const int x = (w - size) / 2, y = (h - size) / 2;
        if (auto part = custom ? layer(g, in, HudParts::Scope, full) : Layer{}) {
            g.blit("minecraft:textures/misc/spyglass_scope.png", x, y, x + size, y + size, 0, 1, 0, 1);
            g.fill(0, y + size, w, h, 0xff000000);
            g.fill(0, 0, w, y, 0xff000000);
            g.fill(0, y, x, y + size, 0xff000000);
            g.fill(x + size, y, w, y + size, 0xff000000);
        }
    } else if (in.firstPerson) {
        scope = 0.5f;
        const auto covers = [](const auto& slot) {
            const auto* eq = slot.second.component("minecraft:equippable");
            return eq && eq->string("slot") == slot.first && eq->find("camera_overlay") ? eq : nullptr;
        };
        if (auto part = custom && std::any_of(in.equipment.begin(), in.equipment.end(), covers) ? layer(g, in, HudParts::Equipment, full) : Layer{})
            for (const auto& slot : in.equipment) if (const auto* eq = covers(slot)) {
                const auto id = splitId(eq->string("camera_overlay"));
                g.blit(id.first + ":textures/" + id.second + ".png", 0, 0, w, h, 0, 1, 0, 1);
            }
    }
    if (in.frozen > 0) if (auto part = custom ? layer(g, in, HudParts::Frozen, full) : Layer{})
        g.blit("minecraft:textures/misc/powder_snow_outline.png", 0, 0, w, h, 0, 1, 0, 1, fade(in.frozen));
    if (in.portalOld != in.portal) in.moving();
    float portal = mth::lerp(in.partial, in.portalOld, in.portal);
    if (portal > 0) {
        if (portal < 1) {
            portal *= portal;
            portal *= portal;
            portal = portal * 0.8f + 0.2f;
        }
        if (in.portalSprite) if (auto part = custom ? layer(g, in, HudParts::Portal, full) : Layer{})
            g.atlasSprite(*in.portalSprite, 0, 0, w, h, fade(portal), "gui_textured");
    } else if (in.nausea > 0 && in.screenEffectScale < 1) {
        auto part = custom ? layer(g, in, HudParts::Nausea, full) : Layer{};
        if (!part) return;
        const float k = in.nausea * (1 - in.screenEffectScale), scale = 2 - k;
        g.push();
        g.translate(float(w) / 2, float(h) / 2);
        g.scale(scale, scale);
        g.translate(float(-w) / 2, float(-h) / 2);
        g.blit("minecraft:textures/misc/nausea.png", 0, 0, w, h, 0, 1, 0, 1, rgb(0.2f * k, 0.4f * k, 0.2f * k), "gui_nausea_overlay");
        g.pop();
    }
}

void Hud::health(GuiGraphics& g, const HudInput& in) {
    const int left = g.width() / 2 - 91, right = g.width() / 2 + 91, base = g.height() - 39;
    const int mount = std::clamp(int(in.mountMaxHealth + 0.5f) / 2, 0, 30);
    if (in.survival && !in.spectator) {
        const int hp = int(std::ceil(in.health)), absorb = int(std::ceil(in.absorption));
        // 피격 첫 프레임에는 새 깜박임 시각을 적용하지 않는다.
        const bool blink = blinkUntil > ticks && ((blinkUntil - ticks) / 3 % 2) == 1;
#if MC < 260400
        if (hp != lastHealth && in.damageCooldown > 0) {
            healthTime = in.millis;
            blinkUntil = ticks + (hp < lastHealth ? 20 : 10);
        }
        if (in.millis - healthTime > 1000) {
            displayHealth = hp;
            healthTime = in.millis;
        }
        in.lasts(healthTime + 1001);
        lastHealth = hp;
#endif
        LegacyRandom random(std::int32_t(std::uint32_t(ticks) * 312871u));
        const float maximum = std::max(in.maxHealth, float(std::max(displayHealth, hp)));
        const int rows = int(std::ceil((maximum + float(absorb)) / 2 / 10)), spacing = std::max(3, 12 - rows);
        const int raised = has(in, "minecraft:regeneration") ? ticks % int(std::ceil(maximum + 5)) : -1;
        if (in.armor > 0) if (auto part = custom ? layer(g, in, HudParts::Armor, {left, base - (rows - 1) * spacing - 10, 81, 9}) : Layer{}) {
            for (int i = 0; i < 10; ++i) {
                const int n = in.armor - 2 * i;
                g.sprite(n > 1 ? "hud/armor_full" : n == 1 ? "hud/armor_half" : "hud/armor_empty",
                         left + i * 8, base - (rows - 1) * spacing - 10, 9, 9);
            }
        }
        const std::string type = has(in, "minecraft:poison") ? "poisoned_" : has(in, "minecraft:wither") ? "withered_" : in.frozen >= 1 ? "frozen_" : "";
        const int hearts = int(std::ceil(maximum / 2));
        if (auto part = custom ? layer(g, in, HudParts::Health, {left, base - (rows - 1) * spacing, std::min(10, hearts + (absorb + 1) / 2) * 8 + 1, 9 + (rows - 1) * spacing}) : Layer{})
            for (int i = hearts + (absorb + 1) / 2 - 1; i >= 0; --i) {
                const int x = left + i % 10 * 8;
                int y = base - i / 10 * spacing;
                if (hp + absorb <= 4) y += random.nextInt(2);
                if (i < hearts && i == raised) y -= 2;
                auto heart = [&](const std::string& prefix, int n, bool blinking) {
                    if (n > 0) g.sprite("hud/heart/" + prefix + (in.hardcore ? "hardcore_" : "") +
                        (n == 1 ? "half" : "full") + (blinking ? "_blinking" : ""), x, y, 9, 9);
                };
                g.sprite(std::string("hud/heart/container") + (in.hardcore ? "_hardcore" : "") + (blink ? "_blinking" : ""), x, y, 9, 9);
                if (i >= hearts) heart(type == "withered_" ? type : "absorbing_", absorb - (i - hearts) * 2, false);
                if (blink) heart(type, displayHealth - i * 2, true);
                heart(type, hp - i * 2, false);
            }
        if (!mount || shown(HudParts::Food)) if (auto part = custom ? layer(g, in, HudParts::Food, {right - 81, base, 81, 9}) : Layer{}) {
            const bool hunger = has(in, "minecraft:hunger");
            for (int i = 0; i < 10; ++i) {
                const int x = right - i * 8 - 9, n = in.food - 2 * i;
                int y = base;
                if (in.saturation <= 0 && ticks % (in.food * 3 + 1) == 0) y += random.nextInt(3) - 1;
                g.sprite(hunger ? "hud/food_empty_hunger" : "hud/food_empty", x, y, 9, 9);
                if (n > 0) g.sprite(std::string(n == 1 ? "hud/food_half" : "hud/food_full") + (hunger ? "_hunger" : ""), x, y, 9, 9);
            }
        }
        if (in.maxAir > 0 && (in.underwater || in.air < in.maxAir)) {
            const int air = std::clamp(in.air, 0, in.maxAir), y = base - std::max(1, (mount + 9) / 10) * 10;
            auto bubbles = [&](int dt) { return int(std::ceil(float((air + dt) * 10) / float(in.maxAir))); };
            const int full = bubbles(-2), pop = bubbles(0), remaining = bubbles(air && in.underwater ? 1 : 0);
            if (!in.underwater) lastBubble = 0;
            else if (full != pop && lastBubble != pop) {
                if (popBubble) popBubble(10 - remaining);
                lastBubble = pop;
            }
            if (auto part = custom ? layer(g, in, HudParts::Air, {right - 81, y, 81, 9}) : Layer{})
                for (int i = 1; i <= 10; ++i) {
                    const int x = right - (i - 1) * 8 - 9;
                    if (i <= full) g.sprite("hud/air", x, y, 9, 9);
                    else if (full != pop && i == pop && in.underwater) g.sprite("hud/air_bursting", x, y, 9, 9);
                    else if (i > remaining) g.sprite("hud/air_empty", x, y + (remaining == 0 && ticks % 2 == 0 ? random.nextInt(2) : 0), 9, 9);
                }
        }
    }
    if (mount) if (auto part = custom ? layer(g, in, HudParts::Mount, {right - std::min(10, mount) * 8 - 1, base - (mount - 1) / 10 * 10,
                                                            std::min(10, mount) * 8 + 1, (mount - 1) / 10 * 10 + 9}) : Layer{})
        for (int i = 0; i < mount; ++i) {
            const int x = right - i % 10 * 8 - 9, y = base - i / 10 * 10, n = int(std::ceil(in.mountHealth)) - 2 * i;
            g.sprite("hud/heart/vehicle_container", x, y, 9, 9);
            if (n > 0) g.sprite(n == 1 ? "hud/heart/vehicle_half" : "hud/heart/vehicle_full", x, y, 9, 9);
        }
    if (custom && in.survival && !in.spectator) rows(g, in);
}

// 애드온이 하트와 허기 위에 쌓은 줄 (hud.bar). 아래에서부터 게임의 줄이 보이는 자리를 피해 쌓는다. 그래서 갑옷이나 공기가 나타나면 밀려 올라가고 사라지면 내려온다
void Hud::rows(GuiGraphics& g, const HudInput& in) {
    constexpr HudParts::Id game[] = {HudParts::Health, HudParts::Armor, HudParts::Food, HudParts::Air, HudParts::Mount};
    for (int side : {0, 1}) {
        int top = g.height() - 29;  // 앞줄의 위쪽. 줄 사이는 게임처럼 한 픽셀을 비운다
        for (const auto& row : custom->rows[side]) {
            GuiRect at{g.width() / 2 + (side ? 10 : -91), top - 1 - row.height, 81, row.height};
            for (std::size_t i = 0; i < std::size(game);) {
                const auto& p = custom->entries[game[i++]];
                const auto& b = p.box;
                if (p.drawn && at.x < b.right() && at.right() > b.x && at.y <= b.bottom() && at.bottom() >= b.y) at.y = b.y - 1 - at.h, i = 0;
            }
            top = at.y;
            custom->lift = std::max(custom->lift, g.height() - 49 - top);
            row.guest->part(row.id, g, in, at);
        }
    }
}

void Hud::loadWaypoints(const Resources& resources) {
    styles.clear();
    const std::string prefix = "waypoint_style/";
    for (const auto& key : resources.list("waypoint_style", ".json")) {
        const auto raw = resources.read(key);
        if (!raw) continue;
        try {
            const auto json = Json::parse(*raw);
            WayStyle style;
            style.nearDistance = json.integer("near_distance", 128);
            style.farDistance = json.integer("far_distance", 332);
            if (style.nearDistance <= 0 || style.nearDistance >= style.farDistance || style.farDistance > 60000000) continue;
            for (const auto& sprite : json.at("sprites").items()) {
                const auto id = splitId(codec::id(sprite));
                style.sprites.push_back(id.first + ":hud/locator_bar_dot/" + id.second);
            }
            auto id = splitId(key);
            if (!style.sprites.empty()) styles[id.first + ":" + id.second.substr(prefix.size(), id.second.size() - prefix.size() - 5)] = std::move(style);
        } catch (const JsonError&) {
            // 잘못된 스타일은 그림 없음으로 둔다.
        }
    }
}

namespace {
Color waypointColor(int hash) {
    const int r = hash >> 16 & 255, g = hash >> 8 & 255, b = hash & 255;
    const int hi = std::max({r, g, b}), lo = std::min({r, g, b});
    const float range = float(hi - lo), s = hi ? range / float(hi) : 0;
    constexpr float v = 0.9f;
    auto channel = [](float c) { return Color(std::round(c * 255)); };
    const Color top = channel(v);
    if (s == 0) return 0xff000000 | top * 0x010101;
    const float dr = float(hi - r) / range, dg = float(hi - g) / range, db = float(hi - b) / range;
    float hue = (r == hi ? db - dg : g == hi ? 2 + dr - db : 4 + dg - dr) / 6;
    if (hue < 0) hue += 1;
    const float h = (hue - std::floor(hue)) * 6, f = h - std::floor(h);
    const Color p = channel(v * (1 - s)), q = channel(v * (1 - s * f)), t = channel(v * (1 - s * (1 - f)));
    const Color values[][3] = {{top,t,p}, {q,top,p}, {p,top,t}, {p,q,top}, {t,p,top}, {top,p,q}};
    const auto& c = values[int(h) % 6];
    return 0xff000000 | (c[0] << 16) | (c[1] << 8) | c[2];
}
}  // namespace

void Hud::bars(GuiGraphics& g, const HudInput& in) {
    const bool canXp = in.survival && !in.spectator;
    const bool jumping = in.jumpable && (in.waypoints.empty() || in.jump > 0 || in.jumpCooldown > 0);
    const bool locator = !jumping && !in.waypoints.empty() && !(canXp && in.ticksSinceExperience < 100);
    const int x = (g.width() - 182) / 2, y = g.height() - 29;
    const GuiRect bar{x, y, 182, 5};
    if (jumping) if (auto part = custom ? layer(g, in, HudParts::Jump, bar) : Layer{}) {
        g.sprite("hud/jump_bar_background", x, y, 182, 5);
        if (in.jumpCooldown > 0) g.sprite("hud/jump_bar_cooldown", x, y, 182, 5);
        else if (int w = progress(in.jump); w > 0) g.spritePart("hud/jump_bar_progress", 182, 5, 0, 0, x, y, w, 5);
    }
    if (locator) if (auto part = custom ? layer(g, in, HudParts::Locator, bar, First) : Layer{}) {
        g.sprite("hud/locator_bar_background", x, y, 182, 5);
    }
    if (canXp && in.needsExperience && ((!jumping && !locator) || ((in.jumpable || in.mountMaxHealth > 0) && shown(HudParts::Experience)))) {
        if (auto part = custom ? layer(g, in, HudParts::Experience, bar) : Layer{}) {
            g.sprite("hud/experience_bar_background", x, y, 182, 5);
            if (int w = int(in.experience * 183); w > 0) g.spritePart("hud/experience_bar_progress", 182, 5, 0, 0, x, y, w, 5);
        }
    }
    if (canXp && in.level > 0) {
        const auto c = Component::translatable("gui.experience.level", {Component::literal(std::to_string(in.level))});
        const int w = widthOf(g, c), l = (g.width() - w) / 2, t = y - 6;
        if (auto part = custom ? layer(g, in, HudParts::Level, {l - 1, t - 1, w + 2, 11}) : Layer{}) {
            g.text(c, l + 1, t, 0xff000000, false);
            g.text(c, l - 1, t, 0xff000000, false);
            g.text(c, l, t + 1, 0xff000000, false);
            g.text(c, l, t - 1, 0xff000000, false);
            g.text(c, l, t, 0xff80ff20, false);
        }
    }
    if (!locator) return;
    auto part = custom ? layer(g, in, HudParts::Locator, bar, Last) : Layer{};
    if (!part) return;
    auto points = in.waypoints;
    std::stable_sort(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.distanceSq > b.distanceSq; });
    for (const auto& p : points) {
        if (p.camera || p.yaw <= -60 || p.yaw > 60) continue;
        const int pos = int(std::ceil(float(g.width() - 9) / 2)) + mth::floor(p.yaw * 173 / 2 / 60);
        std::string sprite = "hud/locator_bar_dot/missingno";
        if (auto it = styles.find(fullId(p.style)); it != styles.end()) {
            const auto& style = it->second;
            const float d = std::sqrt(float(p.distanceSq)), from = float(style.nearDistance), to = float(style.farDistance);
            const int last = int(style.sprites.size()) - 1;
            const int index = d < from || last == 0 ? 0 : d >= to ? last : 1 + mth::floor((d - from) / (to - from) * float(last - 1));
            sprite = style.sprites[index];
        }
        g.sprite(sprite, pos, y - 2, 9, 9, p.color ? *p.color : waypointColor(p.idHash));
        if (p.pitch) g.sprite(p.pitch > 0 ? "hud/locator_bar_arrow_up" : "hud/locator_bar_arrow_down", pos + 1, y + (p.pitch > 0 ? -6 : 6), 7, 5);
    }
}

void Hud::draw(GuiGraphics& g, const HudInput& in, unsigned parts) {
    struct Busy { bool& on; ~Busy() { on = false; } } busy{drawing = true};
    if (custom) custom->begin(parts);
#if MC >= 260400
    scope = in.firstPerson && in.scoping ? mth::lerp(0.5f * in.deltaTicks, scope, 1.125f) : 0.5f;  // Hud.update
#endif
    if (in.loading) return;
    // 통째로 감추거나 비치게 한 것은 따로 그리는 자막과 채팅창의 채팅에도 걸린다. 맨 밑과 맨 위에 그리는 것은 본 그림에서 한 번만
    const auto whole = custom ? layer(g, in, HudParts::Everything, {0, 0, g.width(), g.height()}, (parts & Camera) && !in.hidden ? Whole : Middle) : Layer{};
    if (!whole) return;
    if (!in.hidden) {
        if (parts & Camera) camera(g, in);
        if (parts & Crosshair) crosshair(g, in);
        if (parts & (Hotbar | Health | Bars | Effects)) g.nextStratum();
        const auto items = [&] {
            if (in.spectator) spectatorMenu(g, in, false);
            else if (in.cameraPlayer) hotbar(g, in);
        };
        if constexpr (MC < 260400) if (parts & Hotbar) items();
        if ((parts & Health) && in.cameraPlayer) health(g, in);
        if (parts & Bars) bars(g, in);
        if (parts & Hotbar) {
            if constexpr (MC >= 260400) items();  // 26.4 는 체력과 경험치 막대 다음에 그린다
            if (in.spectator) spectatorMenu(g, in, true);
            else if (highlight > 0) {
                const int w = widthOf(g, heldDisplay);
                const int x = (g.width() - w) / 2, y = g.height() - (in.survival ? 59 : 45) - (custom ? custom->lift : 0);
                if (auto part = custom ? layer(g, in, HudParts::HeldItem, {x, y, w, 9}) : Layer{})
                    backdrop(g, in, heldDisplay, x, y, w, alpha(std::min(highlight * 256 / 10, 255)) | 0xffffff);
            }
        }
        if (parts & Effects) effects(g, in);
        if (parts & Boss) bosses(g, in);
    }
    if ((parts & Sleep) && in.sleepTimer > 0) {
        g.nextStratum();
        const float amount = in.sleepTimer > 100 ? 1 - float(in.sleepTimer - 100) / 10 : float(in.sleepTimer) / 100;
        if (auto part = custom ? layer(g, in, HudParts::Sleep, {0, 0, g.width(), g.height()}) : Layer{})
            g.fill(0, 0, g.width(), g.height(), alpha(int(220 * amount)) | 1052704);
    }
    if (!in.hidden) {
        if ((parts & Sidebar) && in.sidebar) sidebar(g, in);
        titles(g, in, parts);
        if ((parts & Chat) && !guests.empty()) {
            prepareChat(g, in);
            for (const auto& guest : guests) guest->beforeChat(g, in);
        }
        if (parts & Chat) chat(g, in);
        if (parts & Chat) for (const auto& guest : guests) guest->draw(g, in);
        if (parts & Tab) tabList(g, in);
    }
    if ((parts & Subtitles) && (!in.hidden || in.inGameScreen) && in.showSubtitles) subtitles(g, in);
}

}  // namespace mc
