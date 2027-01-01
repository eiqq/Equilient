#include "first_person.h"

#include <algorithm>

namespace mc {
namespace {

int flags(const Entity& e, int field) {
    const int* v = e.get<int>(field);
    return v ? *v : 0;
}

}  // namespace

FirstPerson::FirstPerson(Assets assets) : a(assets), blocks(assets.atlases.at("minecraft:blocks").atlas) {
    callbacks.texture = a.drawer.callbacks.texture;
    callbacks.bindDrawer(a.drawer);
    callbacks.bindSpecial(a.drawer.blockEntities, a.drawer.callbacks);
}

void FirstPerson::event(const InteractionEvent& e) {
    if (e.kind == InteractionEvent::ItemUsed) hands.itemUsed(FirstPersonHands::Hand(e.hand));
}

void FirstPerson::protect(std::int64_t seed) {
    LegacyRandom rng(seed);
    for (int hand = 0; hand < 2; ++hand) {
        const auto& stack = a.play.inventory.hand(hand);
        if (!stack.empty() && stack.component("minecraft:death_protection")) return effects.activate(stack, rng);
    }
    effects.activate(newItemStack("minecraft:totem_of_undying"), rng);
}

void FirstPerson::tick() {
    const Entity* me = a.game.entities.find(a.game.playerId);
    if (!me) return;
    effects.tick();
    if (life != a.game.lives) life = a.game.lives, hands = {}, lastSwing = 0;  // 바닐라는 부활하거나 월드를 옮길 때마다 LocalPlayer 를 새로 만들고, 불사의 토템 연출만 넘겨준다
    if (!a.game.ready) return;  // LocalPlayer.tick
    if (lastSwing != me->swing.serial) {
        using Swing = FirstPersonHands::Swing;
        const auto& s = me->swing;
        lastSwing = s.serial;
        if (me->swingTicks >= 0) hands.startSwing(s.offhand ? FirstPersonHands::Off : FirstPersonHands::Main,
            s.type == "none" ? Swing::None : s.type == "stab" ? Swing::Stab : Swing::Whack, s.duration);
    }
    const ItemStack& main = a.play.inventory.hand(0);
    FirstPersonHands::Input in;
    in.items[0] = main, in.items[1] = a.play.inventory.hand(1);
    in.models = &a.itemModels;
    in.busy = a.play.handsBusy();
    in.controlled = a.game.cameraEntity() == me;
    in.swapScale = std::clamp((float(a.play.swapTicks()) + 1) / float(1.0 / me->attribute("minecraft:attack_speed", 4) * 20), 0.0f, 1.0f);
    in.pitch = me->xRot, in.yaw = me->yRot;
    hands.tick(in);
}

FirstPersonView FirstPerson::view(const EntityView* seen, float partial, float depthFar, bool fluid) const {
    FirstPersonView v;
    const Entity* watching = a.game.cameraEntity();
    static const int kHealth = entityField("LivingEntity.DATA_HEALTH_ID");
    v.living = watching && watching->get<float>(kHealth);
    v.player = v.living && entityType(watching->type).name == "minecraft:player";
    v.fluid = fluid;
    v.depthFar = depthFar;
    const Sight::Overlay over = a.game.sight.overlay(partial);
    v.portal = over.portal, v.nausea = over.nausea, v.angle = over.angle;
    if (!v.living) return v;
    a.game.cameraDeath(v.dead, v.deathTime, partial);
    if (!seen) return v;
    if (v.player) v.walk = -(seen->walkDist + (seen->walkDist - seen->prevWalkDist) * partial), v.bob = mth::lerp(partial, seen->prevBob, seen->bob);
    v.hurtTime = float(seen->hurtTime) - partial;
    v.hurtDir = watching->hurtDir;
    return v;
}

void FirstPerson::draw(RenderContext& gfx, const Camera& camera, const FirstPersonView& view, const ItemContext& level, int skyDarken, float partial, const gpu::Texture& color,
                       const gpu::Texture& depth, const gpu::Texture& lightmap, const gpu::Texture& overlay, bool keepDepth, bool firstPerson) {
    const Entity* me = a.game.entities.find(a.game.playerId);
    if (!me) return;
    Hud3d::Frame f;
    f.view = view;
    f.keepDepth = keepDepth, f.noHands = noHands || a.game.spectator();
    auto& s = f.screen;
    const Entity* watching = a.game.cameraEntity();
    static const int bed = entityField("LivingEntity.SLEEPING_POS_ID");
    s.sleeping = view.living && watching && watching->get<Int3>(bed);
    s.firstPerson = firstPerson;
    s.spectator = a.game.ghost();
    s.hideGui = hidden;
    s.partialTick = partial;
    s.yaw = me->yRot, s.pitch = me->xRot;
    s.aspect = float(color.width) / float(color.height);
    static const int sharedId = entityField("Entity.DATA_SHARED_FLAGS_ID");
    const int shared = flags(*me, sharedId);
    const bool burning = (shared & 1) != 0;
    s.onFire = burning && !a.game.tweaks.hidden[ViewTweaks::Fire];
    s.eyeInWater = me->eyeInWater;
    if (!s.sleeping && !s.spectator) {
        // 블록 가림막은 3인칭에서도 카메라 대신 내 몸의 보간 전 눈을 검사한다.
        const auto& size = a.game.playerSize(*me);
        ScreenEffects::Head head;
        head.eye = me->pos;
        head.eye[1] += size.eyeHeight;
        head.width = size.width, head.scale = me->scale();
#if MC >= 260400
        head.camera = camera.position;
#endif
        head.skyDarken = skyDarken;
        head.view = camera.view;
        head.cullFov = std::max(a.options.fov, view.modifiedFov(a.options.fov * a.game.fovModifier(partial), a.options));
        head.depthFar = view.depthFar;
        s.extract(head, a.game.world, a.game.blocks, a.blockModels, blocks);
    }
    if (!firstPerson || s.sleeping || hidden || f.noHands) {
        if (!s.block && !(firstPerson && !s.sleeping && !s.spectator && (s.onFire || s.eyeInWater)) && !activating() && !hud.crosshairScale) return;
        if (activating()) f.player.context[0] = level;
        return hud.render3dHud(gfx, {a.drawer.models, a.itemModels, overlay, lightmap, callbacks}, a.options, camera, color, depth, f, hands, effects);
    }
    const Double3& eye = camera.position;
    static const int parts = entityField("Avatar.DATA_PLAYER_MODE_CUSTOMISATION");
    static const int living = entityField("LivingEntity.DATA_LIVING_ENTITY_FLAGS");
    const int looks = flags(*me, parts);

    auto& p = f.player;
    p.partialTick = partial;
    p.viewX = p.xRot = me->pitch(partial), p.viewY = me->yaw(partial);
    p.leftHanded = (watching ? watching : me)->playerLeftHanded();
    const auto* info = a.game.infoOf(*me);
    const PlayerSkin skin = a.drawer.skins.get(info ? info->profile : Nbt(), me->uuid, true);
    p.skin = skin.body, p.slim = skin.slim;
    p.leftSleeve = looks & 4, p.rightSleeve = looks & 8;
    p.invisible = shared & 32;
    p.spin = flags(*me, living) & 4;
    p.use = FirstPersonHands::Hand(a.play.usedHand());
    p.scoping = a.play.usingItem() && a.play.activeItem().item == "minecraft:spyglass";
    p.remaining = a.play.useRemaining();
    if (a.play.usingItem()) p.duration[p.use] = a.play.useDuration(), p.charge[p.use] = a.play.useChargeDuration();
    p.light = FirstPersonHands::packedLight(a.game.world, eye, burning);
    p.playerId = me->id;
    if (const auto& own = a.game.tweaks.hands) p.grips = own->data();
    for (int hand = 0; hand < 2; hand++) {
        ItemContext& c = p.context[hand];
        c = level;
        c.x = me->pos[0], c.y = me->pos[1], c.z = me->pos[2], c.yaw = me->yRot;
        c.cooldown = a.play.inventory.cooldownPercent(a.play.inventory.hand(hand));
        c.selected = hand == 0;
        if (a.game.lastDeath) c.lastDeath = ItemContext::Place{a.game.lastDeath->dimension, a.game.lastDeath->pos[0], a.game.lastDeath->pos[1], a.game.lastDeath->pos[2]};
    }

    hud.render3dHud(gfx, {a.drawer.models, a.itemModels, overlay, lightmap, callbacks}, a.options, camera, color, depth, f, hands, effects);
}

}  // namespace mc
