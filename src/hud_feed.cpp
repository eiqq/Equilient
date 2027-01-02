#include "hud_feed.h"
#include "addons/addons.h"

#include "gen/packet_ids.h"
#include "item_codec.h"
#include "transient_blocks.h"

#include <algorithm>
#include <limits>

namespace mc {
namespace {

std::optional<Component> maybe(const Nbt& n) { return n ? std::optional<Component>(Component::fromNbt(n)) : std::nullopt; }

}  // namespace

Component HudFeed::decorate(Reader& r, Component content, Component* from) const {
    const int id = r.varint();
    Nbt direct;  // 레지스트리에 없는 종류를 내용째 보냈다. 뒤의 것은 읽어 주는 글이다
    if (id == 0) direct = packet::chatDecoration(r), packet::chatDecoration(r);
    Component sender = Component::fromNbt(readTag(r));
    if (from) *from = sender;
    std::optional<Component> target;
    if (r.boolean()) target = Component::fromNbt(readTag(r));
    const Nbt* type = game.registries.value("minecraft:chat_type", id - 1);
    const Nbt* chat = id == 0 ? &direct : type ? type->find("chat") : nullptr;
    if (!chat) return content;
    std::vector<Component> with;
    if (const Nbt* parameters = chat->find("parameters"))
        for (const Nbt& p : parameters->list) with.push_back(p.text == "sender" ? sender : p.text == "target" ? target.value_or(Component::literal("")) : content);
    Component out = Component::translatable(chat->string("translation_key"), std::move(with));
    if (const Nbt* style = chat->find("style"); style && *style) {  // 스타일만 든 글로 읽어 옮긴다
        Nbt probe = *style, text;
        text.type = Nbt::String;
        probe.fields.emplace_back("text", text);
        out.style = Component::fromNbt(probe).style;
    }
    return out;
}

void HudFeed::playerChat(Reader& r) {
    r.varint();  // 전체 번호
    const auto uuid = r.uuid();
    r.varint();
    const bool signedMessage = r.boolean();
    if (signedMessage) r.take(256);
    const std::string content = r.utf(256);
    r.i64(), r.i64();  // 시각, 소금
    for (int n = r.varint(); n-- > 0;)
        if (r.varint() == 0) r.take(256);
    std::optional<Component> unsignedContent;
    if (r.boolean()) unsignedContent = Component::fromNbt(readTag(r));
    const int filter = r.varint();
    if (filter == 2)
        for (int n = r.varint(); n-- > 0;) r.i64();
    std::optional<Component> sender;
    Component text = decorate(r, unsignedContent ? *unsignedContent : Component::literal(content), addons::Controls::filters ? &sender.emplace() : nullptr);
    if (filter == 1) return;  // 통째로 걸러진 말
    // ponytail: 서명은 붙어 있는지만 본다. 확인과 읽음 알림(chat_ack)은 채팅 보내기를 붙일 때
    std::optional<HudInput::Tag> tag;
    if (!signedMessage) tag.emplace().tooltip = Component::translatable("chat.tag.not_secure");
    if (!sender) return chat(std::move(text), std::move(tag));
    ChatInfo info{"player", &*sender, &uuid, "not_secure"};
    hud.addChat(std::move(text), std::move(tag), 0, Hud::ChatSource::Player, &info);
}

void HudFeed::boss(Reader& r, std::int64_t millis) {
    auto p = packet::BossEvent::read(r, game.registries);
    using P = packet::BossEvent;
    static const char* const kColors[] = {"pink", "blue", "red", "green", "yellow", "purple", "white"};
    constexpr int kNotches[] = {0, 6, 10, 12, 20};
    if (p.operation == P::Remove) {
        bosses.erase(p.id);
        bossOrder.erase(std::remove(bossOrder.begin(), bossOrder.end(), p.id), bossOrder.end());
        return;
    }
    if (p.operation != P::Add && !bosses.count(p.id)) return;
    HudInput::Boss& b = bosses[p.id];
    if (p.operation == P::Add) {
        b = {};
        b.progress = p.progress;
        if (std::find(bossOrder.begin(), bossOrder.end(), p.id) == bossOrder.end()) bossOrder.push_back(p.id);
    }
    if (p.operation == P::Add || p.operation == P::Name) b.name = Component::fromNbt(p.name);
    if (p.operation == P::Progress) b.update(p.progress, millis);
    if (p.operation == P::Add || p.operation == P::Style) b.color = kColors[std::clamp(p.color, 0, 6)], b.notches = kNotches[std::clamp(p.overlay, 0, 4)];
}

bool HudFeed::handle(int id, Reader r, std::int64_t millis) {
    namespace in_ = packets::play_in;
    const Registries& reg = game.registries;
    if (waypoints.handle(id, r)) return true;
    switch (id) {
        case in_::LOGIN:
            hud.clearTitles();  // 접속마다 HUD가 생긴다. 재설정 때는 RESET_CHAT만 기록을 지운다.
            bosses.clear(), bossOrder.clear(), effects.clear();
            header.reset(), footer.reset();
            return true;
        case in_::RESPAWN:  // 새 LocalPlayer
            effects.clear();
            experience = 0, level = 0, saturation = 5;
            return true;
        case in_::SYSTEM_CHAT: {
            Component text = Component::fromNbt(readTag(r));
            if (r.boolean()) {
                hud.overlayChat(std::move(text));
            }
            else hud.addChat(std::move(text), {}, 0, Hud::ChatSource::Server);
            return true;
        }
        case in_::DISGUISED_CHAT: {
            Component content = Component::fromNbt(readTag(r));
            HudInput::Tag tag;
            tag.tooltip = Component::translatable("chat.tag.system");
            if (addons::Controls::filters) {
                Component sender;
                ChatInfo info{"disguised", &sender};
                hud.addChat(decorate(r, std::move(content), &sender), tag, 0, Hud::ChatSource::Player, &info);
            } else chat(decorate(r, std::move(content)), tag);
            return true;
        }
        case in_::PLAYER_CHAT: playerChat(r); return true;
        case in_::SET_ACTION_BAR_TEXT: hud.setOverlayMessage(Component::fromNbt(readTag(r))); return true;
        case in_::SET_TITLE_TEXT: hud.setTitle(Component::fromNbt(readTag(r))); return true;
        case in_::SET_SUBTITLE_TEXT: hud.setSubtitle(Component::fromNbt(readTag(r))); return true;
        case in_::SET_TITLES_ANIMATION: {
            const int fadeIn = r.i32(), stay = r.i32(), fadeOut = r.i32();
            hud.setTimes(fadeIn, stay, fadeOut);
            return true;
        }
        case in_::CLEAR_TITLES: {
            const bool reset = r.boolean();
            if (addons::Controls::title && !addons::Controls::title("clear", nullptr, nullptr)) return true;
            hud.clearTitles();
            if (reset) {
                addons::Controls::Action internal;
                hud.setTimes(10, 70, 20);
            }
            return true;
        }
        case in_::TAB_LIST: {
            auto filled = [&]() -> std::optional<Component> {
                static const Language empty;
                Component value = Component::fromNbt(readTag(r));
                for (const auto& part : flatten(value, language ? *language : empty)) if (!part.text.empty()) return value;
                return std::nullopt;
            };
            header = filled(), footer = filled();
            return true;
        }
        case in_::BOSS_EVENT: boss(r, millis); return true;
        case in_::SET_EXPERIENCE: {
            const auto p = packet::SetExperience::read(r, reg);
            if (p.progress != experience) xpAge = 0;  // LocalPlayer.setExperienceValues
            experience = p.progress, level = p.level;
            return true;
        }
        case in_::SET_HEALTH: {
            const auto p = packet::SetHealth::read(r, reg);
            saturation = p.saturation;
            return true;
        }
        case in_::UPDATE_MOB_EFFECT: {
            const auto p = packet::UpdateMobEffect::read(r, reg);
            if (p.id == game.playerId) effects[p.effect] = {p.duration, p.amplifier, p.ambient, p.visible, p.showIcon};
            return true;
        }
        case in_::REMOVE_MOB_EFFECT: {
            const auto p = packet::RemoveMobEffect::read(r, reg);
            if (p.id == game.playerId) effects.erase(p.effect);
            return true;
        }
        default: return false;
    }
}

void HudFeed::hands(const Entity& me) {
    const Inventory& bag = play->inventory;
    static const std::string kSun = "visual/sun_angle", kMoon = "visual/moon_phase";
    const float sun = game.environment ? game.environment->number(kSun, 1) : 0;
    const int moon = game.environment ? int(game.environment->number(kMoon, 1)) : 0;
    const bool watching = game.cameraEntity() == &me;
    auto slot = [&](const ItemStack& stack, int hand) {
        HudInput::Slot s;
        if (stack.empty()) return s;
        s.stack = stack;
        s.pop = float(stack.popTime);
        s.cooldown = bag.cooldownPercent(stack);
        s.context.level = s.context.owner = s.context.living = s.context.player = s.context.localPlayer = true;
        s.context.entityType = "minecraft:player";
        s.context.dimension = game.world.dimension().name;
        s.context.gameTime = game.clocks.gameTime;
        s.context.sunAngle = sun, s.context.moonPhase = moon;
        s.context.tickRateNormal = game.running();
        s.context.viewEntity = watching;
        s.context.selected = hand == 0;
        s.context.usingItem = play->usingItem() && play->usedHand() == hand;
        s.context.useTicksRemaining = play->useRemaining(), s.context.useDuration = play->useDuration();
        if (s.context.usingItem) s.context.crossbowChargeDuration = play->useChargeDuration();
        s.context.x = me.pos[0], s.context.y = me.pos[1], s.context.z = me.pos[2], s.context.yaw = me.yRot;
        s.context.cooldown = s.cooldown;
        if (game.spawn) s.context.spawn = ItemContext::Place{game.spawn->dimension, game.spawn->pos[0], game.spawn->pos[1], game.spawn->pos[2]};
        if (game.lastDeath) s.context.lastDeath = ItemContext::Place{game.lastDeath->dimension, game.lastDeath->pos[0], game.lastDeath->pos[1], game.lastDeath->pos[2]};
        return s;
    };
    in.selected = bag.selected();
    for (std::size_t i = 0; i < 9; i++) {
        const ItemStack& stack = bag.item(int(i));
        in.hotbar[i] = slot(stack, int(i) == in.selected ? 0 : -1);
    }
    in.offhand = slot(bag.item(40), 1);
    static constexpr std::pair<const char*, int> kArmor[] = {{"feet", 36}, {"legs", 37}, {"chest", 38}, {"head", 39}};
    for (const auto& [name, index] : kArmor) if (!bag.item(index).empty()) in.equipment.emplace_back(name, bag.item(index));
    std::tie(in.strength, in.attackDelay) = play->attackGauge(me);
    in.scoping = play->usingItem() && play->activeItem().item == "minecraft:spyglass";
}

void HudFeed::tick() {
    xpAge++;
    for (auto& [id, e] : effects) if (e.duration > 0) e.duration--;

    HudInput last = std::move(in);
    in = {};
    in.millis = last.millis;  // 26.4 부터 다친 뒤의 하트를 틱에서 셈한다 (Hud.tickPlayerHealth). 시각이 0 이면 "아까 체력"이 늘 0 이라 깜빡이는 하트가 비어 보인다
    waypoints.tick(game.entities);
    in.onlineMode = online, in.head = head, in.hardcore = hardcore;
    static const int kAbsorption = entityField("Player.DATA_PLAYER_ABSORPTION_ID"), kAir = entityField("Entity.DATA_AIR_SUPPLY_ID");
    const Entity *me = game.entities.find(game.playerId), *watching = game.cameraEntity();
    if (me && play && !me->eyeInWater && play->inventory.item(39).item == "minecraft:turtle_helmet") {  // Player.turtleHelmetTick: 물 밖에서는 늘 10초로 채운다
        const auto [it, fresh] = effects.try_emplace("minecraft:water_breathing", Effect{200, 0, false, false, true});
        if (!fresh && it->second.amplifier == 0 && it->second.duration >= 0 && it->second.duration < 200) it->second.duration = 200;
    }
    in.loading = !me;
    in.cameraPlayer = watching && entityType(watching->type).name == "minecraft:player";
    in.spectator = game.spectator();
    in.survival = game.gameMode == 0 || game.gameMode == 2;
    in.vignette = options.vignette;
    in.attack = HudInput::Attack(std::clamp(options.attackIndicator, 0, 2));
    in.leftHanded = in.cameraPlayer && watching->playerLeftHanded(), in.firstPerson = firstPerson;
    in.notificationTime = options.notificationDisplayTime;
    in.backgroundForChatOnly = options.backgroundForChatOnly, in.backgroundOpacity = float(options.textBackgroundOpacity);
    in.showSubtitles = options.showSubtitles;
    in.chat.colors = options.chatColors, in.chat.width = options.chatWidth, in.chat.scale = options.chatScale, in.chat.spacing = options.chatLineSpacing;
    in.chat.height = options.chatHeightUnfocused, in.chat.focusedHeight = options.chatHeightFocused, in.chat.opacity = float(options.chatOpacity);
    in.screenEffectScale = options.screenEffectScale;
    if (me) {
        const Sight::PlayerState& seen = game.sight.player;
        in.brightness = seen.brightness, in.frozen = seen.frozen, in.sleepTimer = seen.sleepTimer, in.portalOld = seen.portalOld, in.portal = seen.portal, in.portalSprite = portalSprite;
        in.health = game.health, in.maxHealth = float(me->attribute("minecraft:max_health", 20)), in.food = game.food, in.saturation = saturation;
        in.armor = mth::floor(me->attribute("minecraft:armor", 0));
        if (const float* v = me->get<float>(kAbsorption)) in.absorption = *v;
        if (const int* v = me->get<int>(kAir)) in.air = *v;
        in.underwater = me->eyeInWater;
        in.damageCooldown = me->damageCooldown;
        if (play) hands(*me);
        else for (const auto& [slot, stack] : me->equipment) in.equipment.emplace_back(slot, stack);
        if (watching) in.borderWarning = game.border.warning(watching->pos[0], watching->pos[2]);
        if (const Entity* mount = in.cameraPlayer && watching->rides() ? game.entities.find(watching->vehicle) : nullptr) {
            static const int kHealth = entityField("LivingEntity.DATA_HEALTH_ID");
            if (const float* h = mount->get<float>(kHealth)) in.mountHealth = *h, in.mountMaxHealth = float(mount->attribute("minecraft:max_health", 20));
        }
    }
    in.experience = experience, in.level = level, in.ticksSinceExperience = xpAge;
    for (const auto& [id, e] : effects) in.effects.push_back(HudInput::effect(id, e.duration, e.ambient, e.icon));
    for (const Uuid& id : bossOrder) in.bosses.push_back(bosses[id]);

    in.header = header, in.footer = footer;
    const Scoreboard& board = game.scoreboard;
    const std::pair seen{board.changes, game.playersChanges};
    if (std::exchange(listed, seen) == seen) {  // 사람과 팀이 많으면 무거우니 바뀐 것이 없으면 지난 틱의 것을 쓴다
        in.teams = std::move(last.teams), in.players = std::move(last.players), in.sidebar = std::move(last.sidebar), in.objective = last.objective;
        return hud.tick(in);
    }
    for (const auto& [name, t] : board.teams) {
        HudInput::Team team;
        team.name = name;
        if (t.displayName) team.display = Component::fromNbt(t.displayName);
        if (t.prefix) team.prefix = Component::fromNbt(t.prefix);
        if (t.suffix) team.suffix = Component::fromNbt(t.suffix);
        if (t.color) team.color = Scoreboard::rgb(*t.color);
        in.teams.push_back(std::move(team));
    }
    auto teamName = [&](const std::string& member) {
        const std::string* name = board.teamName(member);
        return name ? *name : std::string();
    };
    std::string mine;
    if (const auto* info = game.myInfo()) mine = info->profile.string("name");
    std::string side = board.slots[1];
    if (const Scoreboard::Team* t = board.teamOf(mine); t && t->color && !board.slots[std::size_t(3 + *t->color)].empty()) side = board.slots[std::size_t(3 + *t->color)];
    if (const auto o = board.objectives.find(side); o != board.objectives.end()) {
        HudInput::Sidebar bar;
        bar.title = Component::fromNbt(o->second.displayName);
        if (const auto all = board.scores.find(side); all != board.scores.end())
            for (const auto& [owner, s] : all->second) bar.scores.push_back({owner, teamName(owner), s.value, maybe(s.display), s.formatted(o->second)});
        in.sidebar = std::move(bar);
    }

    const auto list = board.objectives.find(board.slots[0]);
    if (list != board.objectives.end()) in.objective = list->second.renderType == 1 ? HudInput::Objective::Hearts : HudInput::Objective::Number;
    for (const auto& [id, p] : game.players) {
        HudInput::Player out;
        out.name = p.profile.string("name"), out.team = teamName(out.name), out.uuid = id;
        if (out.name == "Dinnerbone" || out.name == "Grumm") {
            game.entities.each([&](const Entity& e) {
                if (e.uuid == out.uuid && !e.removed && entityType(e.type).name == "minecraft:player") out.flip = true;
            });
            listed = {};  // 곁에 있는지에 달려 있으니 다음 틱에도 다시 본다
        }
        out.order = p.listOrder, out.ping = p.latency, out.spectator = p.gameMode == 3, out.hat = p.showHat, out.listed = p.listed;
        out.display = maybe(p.displayName);
        if (list != board.objectives.end())
            if (const auto all = board.scores.find(board.slots[0]); all != board.scores.end())
                if (const auto s = all->second.find(out.name); s != all->second.end()) out.score = s->second.value, out.formatted = s->second.formatted(list->second);
        in.players.push_back(std::move(out));
    }
    hud.tick(in);
}

const HudInput& HudFeed::input(float partial, std::int64_t millis, float deltaTicks, bool tabHeld, const Camera* seen, float fov) {
    in.partial = partial, in.millis = millis, in.deltaTicks = deltaTicks, in.tab = tabHeld, in.hidden = hidden, in.portalSprite = portalSprite;  // 팩을 다시 읽으면 지난 틱의 그림은 없다
    in.inGameScreen = inGameScreen, in.effectsOnScreen = effectsOnScreen;
    if (in.spectator && hud.spectatorActive() && language) {
        static const auto indices = [this] {
            std::array<int, 9> ids{};
            for (int i = 0; i < 9; ++i) ids[i] = options.keys.find("key.hotbar." + std::to_string(i + 1));
            return ids;
        }();
        for (int i = 0; i < 9; ++i) {
            const int index = indices[i];
            if (index < 0) continue;
            if (labelCodes[i] != options.keys[index].key) {
                labelCodes[i] = options.keys[index].key;
                labels[i] = visualOrder(flatten(options.keys.display(index, *language), *language));
            }
            in.hotbarKeys[i] = &labels[i];
        }
    }
    in.spectatorInteractable = in.livingTargetInRange = false;
    if (play && hit) {
        if (const Entity* e = hit->type == HitResult::Entity ? game.entities.find(hit->entity) : nullptr) {
            static const int kHealth = entityField("LivingEntity.DATA_HEALTH_ID");
            const float* h = e->get<float>(kHealth);
            in.livingTargetInRange = h && *h > 0 && withinAttackReach(game, play->activeItem(), hit->location);
            in.spectatorInteractable = in.spectator && play->menuProvider(*e);
        } else if (in.spectator && hit->type == HitResult::Block && outliner) {
            const BlockPos p = hit->pos;
            in.spectatorInteractable = outliner->spectator(game, p, game.world.block(p.x, p.y, p.z));
        }
    }
    hud.chatVisibility(options.chatVisibility);
    hud.chatLimit = addons::on("chat-history") ? 16384 : addons::Controls::chatLimit;
    bool relay = false;
    for (const auto& guest : hud.guests) relay |= guest->settings([&](const char* id) { return options.extra(id); });
    if (relay) hud.relayChat();
    in.chat.queued = queued ? queued() : 0;
    in.until = std::numeric_limits<std::int64_t>::max();
    in.nausea = game.sight.blend(Sight::Effect::Nausea, partial);
    if (in.nausea > 0) in.moving();
    if (play)
        for (int i = 0; i < 10; i++) {
            HudInput::Slot& s = i < 9 ? in.hotbar[std::size_t(i)] : in.offhand;
            s.context.shiftDown = options.keys.shiftDown;
            if (s.cooldown > 0) s.cooldown = s.context.cooldown = play->inventory.cooldownPercent(s.stack, partial);
        }
    const Camera c = game.camera(partial);
    in.listener = c.position;
    const Float3 f = c.rotation.rotate({0, 0, -1}), side = c.rotation.rotate({1, 0, 0});
    in.forward = {f[0], f[1], f[2]}, in.right = {side[0], side[1], side[2]};
    waypoints.fill(in, game.entities, game.cameraEntity(), seen ? *seen : c, fov, game.running());
    return in;
}

}  // namespace mc
