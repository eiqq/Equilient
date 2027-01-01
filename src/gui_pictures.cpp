#include "gui_pictures.h"
#include "container_screen.h"
#include "entity_scene.h"

namespace mc {
namespace {
Float3 unit(float x, float y, float z) {
    const float k = 1 / std::sqrt(x * x + (y * y + z * z));
    return {x * k, y * k, z * k};
}

bool matches(const Nbt& a, const Nbt& b) {
    if (a.type != b.type || a.integer != b.integer || a.real != b.real || a.text != b.text || a.numbers != b.numbers ||
        a.list.size() != b.list.size() || a.fields.size() != b.fields.size()) return false;
    for (std::size_t i = 0; i < a.list.size(); i++) if (!matches(a.list[i], b.list[i])) return false;
    for (std::size_t i = 0; i < a.fields.size(); i++)
        if (a.fields[i].first != b.fields[i].first || !matches(a.fields[i].second, b.fields[i].second)) return false;
    return true;
}

bool matches(const ItemStack& a, const ItemStack& b) {
    if (a.empty() || b.empty()) return a.empty() == b.empty();
    if (a.count != b.count || a.item != b.item || a.components.size() != b.components.size()) return false;
    return std::equal(a.components.begin(), a.components.end(), b.components.begin(), [](const auto& x, const auto& y) {
        return x.first == y.first && matches(x.second, y.second);
    });
}

void equip(EntityView& v, const char* slot, const ItemStack& stack) {
    if (matches(v.item(slot), stack)) return;
    if (stack.empty()) v.equipment.erase(slot);
    else v.equipment[slot] = stack;
    v.worn.is.reset();
}

void smith(EntityView& v, const ItemStack& result) {
    if (v.type.empty()) {
        v.type = "armor_stand";
        v.data.set("showBasePlate", 0);
        v.data.set("showArms", 1);
    }
    if (v.equipment.empty() ? result.empty() : matches(v.equipment.begin()->second, result)) return;
    v.equipment.clear();
    v.worn.is.reset();
    if (result.empty()) return;
    const auto* eq = result.component("minecraft:equippable");
    auto slot = eq ? eq->string("slot") : "";
    if (slot != "head" && slot != "chest" && slot != "legs" && slot != "feet") slot = "offhand";
    v.equipment.emplace(slot, result);
}

// 월드에서만 필요한 이름표와 그림자를 빼되 불꽃은 카메라를 향하게 한다.
void preview(const EntityModels& models, EntityView& v, const EntityCallbacks& cb, Features& out,
             const Mat4& base, float x, float y) {
    const bool stand = v.type == "armor_stand";
    struct Restore {
        EntityView& v;
        int light = v.light;
        float tick = v.partialTick, scale = v.scale, w = v.width, h = v.height;
        bool glow = v.glowing;
        Quat camera = v.cameraRotation;
        ~Restore() {
            v.light = light, v.partialTick = tick, v.scale = scale, v.width = w, v.height = h;
            v.glowing = glow, v.cameraRotation = camera;
        }
    } restore{v};
    v.glowing = false;
    v.light = kFullBright;
    v.partialTick = stand ? 0.f : 1.f;
    if (v.scale > 0) v.width /= v.scale, v.height /= v.scale;
    v.scale = 1;
    entity::Render r{models, v, &out, cb, {}};
    r.pose.pose = base;
    r.pose.pose.m[13] *= .5f;
    r.pose.normal.scale(1, 1, -1);
    r.age = float(v.tickCount) + v.partialTick;
    r.yaw = v.yaw;
    r.pitch = v.pitch;
    if (stand) {
        r.bodyRot = x;
        r.xRot = y;
        r.pose.translate(0, 1, 0).rotate(JomlMatrix::rotationXYZ(y * kDegToRad, 0, kPi));
    } else {
        // 머리 각도를 몸 각도에 더했다가 다시 빼면 마지막 비트가 달라진다.
        r.yRot = x * 20;
        r.bodyRot = 180 + r.yRot;
        r.xRot = v.pose == "fall_flying" ? 0 : -y * 20;
        const Quat pitch = Quat::axis(1, 0, 0, y * 20 * kDegToRad);
        v.cameraRotation = pitch.conjugate() * Quat::axis(0, 1, 0, kPi);
        r.pose.translate(0, v.height / 2 + (v.type == "player" ? .0625f : .25f), 0);
        r.pose.rotate(Quat::axis(0, 0, 1, kPi) * pitch);
    }
    r.upsideDown = (v.name == "Dinnerbone" || v.name == "Grumm") &&
                   (v.type != "player" || (v.i("DATA_PLAYER_MODE_CUSTOMISATION", 127) & 1));
    if (!v.riding && !v.deathTime) {
        r.walkPos = v.walkPos * v.f("walkPositionScale", v.baby ? 3.f : 1.f);
        r.walkSpeed = std::min(mth::lerp(v.partialTick, v.prevWalkSpeed, v.walkSpeed), 1.f);
    }
    r.swim = mth::lerp(v.partialTick, v.prevSwim, v.swim);
    r.attack = mth::lerp(v.partialTick, v.prevAttack, v.attack < v.prevAttack ? v.attack + 1 : v.attack);
    r.death = v.deathTime > 0 ? float(v.deathTime) + v.partialTick : 0;
    r.overlay = v.hurtTime || v.deathTime ? 3 << 16 : kNoOverlay;
    const auto origin = r.pose;
    if (entity::humanoid(r) || entity::mobs(r) || entity::other(r)) {
        r.pose = origin;
        entity::effects(r);
    }
}

void sync(EntityView& v, const Entity& e, const EntityScene* scene) {
    if (v.id != e.id || e.age < v.tickCount) v = {};
    if (v.revision != e.revision || v.tickCount != e.age || v.looks != e.looks) {
        const bool changed = v.revision != e.revision || v.looks != e.looks;
        mc::tick(v, e);
        if (changed) {
            v.pose = v.str("DATA_POSE", "standing");
            for (char& c : v.pose) if ('A' <= c && c <= 'Z') c = char(c + 32);
            v.crouching = v.pose == "crouching";
            v.baby = v.i("DATA_BABY_ID") || v.i("DATA_BABY");
            v.invisible = (v.i("DATA_SHARED_FLAGS_ID") & 32) != 0;
            v.frozen = v.i("DATA_TICKS_FROZEN") >= v.i("ticksRequiredToFreeze", 140);
            v.spin = (v.i("DATA_LIVING_ENTITY_FLAGS") & 4) != 0;
            if (v.type != "player") v.name = v.str("DATA_CUSTOM_NAME");
        }
        if (v.baby) {
            if (v.type == "camel" || v.type == "camel_husk") {
                v.width = .95f * v.scale;
                v.height = (v.pose == "sitting" ? .425f : 1.4f) * v.scale;
            } else {
                const float k = v.type == "horse" || v.type == "skeleton_horse" || v.type == "zombie_horse" ? .7f : .5f;
                const auto& type = entityType(e.type);
                v.width = type.width * k * v.scale;
                v.height = type.height * k * v.scale;
            }
        }
        // 화면을 열기 전부터 이어진 보간과 날개·망토의 운동은 월드가 이미 계산했다.
        if (const auto* s = scene ? scene->viewOf(e.id) : nullptr) {
            v.hurtTime = s->hurtTime, v.deathTime = s->deathTime;
            v.swingTicks = s->swingTicks, v.swingDuration = s->swingDuration;
            v.attack = s->attack, v.prevAttack = s->prevAttack, v.swim = s->swim, v.prevSwim = s->prevSwim;
            v.walkPos = s->walkPos, v.walkSpeed = s->walkSpeed, v.prevWalkSpeed = s->prevWalkSpeed;
            v.wing = s->wing, v.prevWing = s->prevWing, v.flyingTicks = s->flyingTicks;
            v.bodyYaw = s->bodyYaw, v.prevBodyYaw = s->prevBodyYaw;
            v.cloak = s->cloak, v.prevCloak = s->prevCloak;
            v.bob = s->bob, v.prevBob = s->prevBob, v.walkDist = s->walkDist, v.prevWalkDist = s->prevWalkDist;
            if (v.animations != s->animations) v.animations = s->animations;
            if (v.type != "player") {
                for (const char* key : {"eatAnimO", "eatAnimation", "standAnimO", "standAnimation",
                                        "mouthAnimO", "feedingAnimation", "tailCounter"}) {
                    const auto found = s->data.find(key);
                    if (found != s->data.end() && v.f(key) != s->f(key)) v.data[key] = found->second;
                }
            }
        }
    }
    v.inWater = e.inWater;
    v.riding = e.rides();
    v.data.set("isRidden", !e.passengers.empty());
}
}  // namespace

struct GuiPictures::Actors {
    EntityView player, mount, stand, avatar;
    EntityModel skins[2]{}, cloth{};
    EntityCallbacks cb;
    ScreenHost* host = nullptr;
    struct Hand { ItemStack stack; ItemRender render; };
    Hand hands[3];
    EntityView* current = nullptr;
    Features* output = nullptr;
    int epoch = -1, lives = -1, players = -1, skinsRevision = -1;
    float partial = 0;
    explicit Actors(const EntityCallbacks& source) : cb(source) {
        cb.nameTag = nullptr;
        cb.shadowBlock = nullptr;
    }
};

GuiPictures::GuiPictures(RenderContext& context, ModelDrawer& d, Textures& t, const EntityScene* s, Maps* m, const ItemModels* i)
    : gfx(&context), drawer(&d), textures(&t), scene(s), maps(m), items(i), models(d.models), callbacks(d.callbacks) {}

GuiPictures::GuiPictures(const EntityModels& m, const BlockEntityCallbacks& cb) : models(m), callbacks(cb) {}

GuiPictures::Actors& GuiPictures::cast() {
    if (!actors) {
        actors = std::make_shared<Actors>(callbacks);
        if (textures) actors->cb.paletted = [this](const std::string& id, const std::string& palette) {
            return std::pair<std::string, Float4>{textures->paletted(id, palette), {0, 0, 1, 1}};
        };
        if (drawer) actors->cb.item = [this](const ItemStack& s, ItemDisplayContext c, const EntityPose& p, int l, int o) {
            held(s, c, p, l, o);
        };
    }
    return *actors;
}

void GuiPictures::held(const ItemStack& s, ItemDisplayContext where, const EntityPose& p, int l, int o) {
    auto& a = *actors;
    auto& v = *a.current;
    auto& saved = a.hands[where == ItemDisplayContext::Head ? 2 : int(isLeftHand(where))];
    const bool same = items && saved.render.context == where && matches(saved.stack, s);
    if (same && !saved.render.contextual) return drawer->item(*a.output, s, saved.render, p, l, o);
    ItemContext ctx;
    const bool local = &v == &a.player;
    if (a.host && (local || &v == &a.stand)) {
        auto& host = *a.host;
        auto& resolve = containers::hooks(host).itemContext;
        if (resolve) resolve(ctx, s, a.partial);
        ctx.level = true;
        ctx.gameTime = host.game.clocks.gameTime;
        ctx.viewEntity = local && host.game.cameraEntity() == host.game.entities.find(v.id);
        if (local) {
            ctx.selected = &s == &v.item("mainhand");
            ctx.usingItem = host.play.usingItem() && &s == &v.item(host.play.usedHand() == 1 ? "offhand" : "mainhand");
            if (ctx.usingItem) ctx.crossbowChargeDuration = host.play.useChargeDuration();
            ctx.useTicksRemaining = host.play.useRemaining();
            ctx.useDuration = host.play.useDuration();
            ctx.cooldown = host.play.inventory.cooldownPercent(s);
        }
    }
    // 대장장이 화면의 아이템에는 들고 있는 주체가 없다.
    ctx.localPlayer = local;
    ctx.owner = ctx.living = v.type != "armor_stand";
    ctx.player = v.type == "player";
    if (ctx.owner) {
        ctx.entityType = fullId(v.type);
        ctx.seed = v.id + int(where);
        ctx.leftHanded = !v.i("DATA_PLAYER_MAIN_HAND", 1);
        ctx.x = v.pos[0], ctx.y = v.pos[1], ctx.z = v.pos[2], ctx.yaw = v.yaw;
    } else ctx.seed = 0;
    if (!items) return callbacks.drawItem(s, where, ctx, p, l, o);
    if (!same) saved.stack = s;
    items->resolve(s, where, ctx, saved.render);
    drawer->item(*a.output, s, saved.render, p, l, o);
}

const Std140& GuiPictures::lighting(Light kind) {
    static const auto inventory = Std140().vec3(unit(.2f, -1, 1)).vec3(unit(-.2f, -1, 0));
    static const auto flat = [] {
        const auto m = JomlMatrix::rotation(1, -kPi / 8) * JomlMatrix::rotation(0, 3 * kPi / 4);
        return Std140().vec3(m.direction(unit(.2f, 1, -.7f))).vec3(m.direction(unit(-.2f, 1, .7f)));
    }();
    return kind == Light::Flat ? flat : inventory;
}

void GuiPictures::light(Light kind) {
    selected = kind;
    if (!gfx) return;
    // std140의 마지막 정렬까지 한 번만 채운다.
    auto padded = [](Light k) {
        std::array<std::uint8_t, 32> block{};
        const auto& bytes = lighting(k).data;
        std::copy(bytes.begin(), bytes.end(), block.begin());
        return block;
    };
    static const auto entityLight = padded(Light::Entity), flatLight = padded(Light::Flat);
    const auto& block = kind == Light::Flat ? flatLight : entityLight;
    gfx->lighting = gfx->device.transient(block.data(), block.size());
}

PlayerSkin GuiPictures::profile(const Game& game, const Uuid& id) const {
    if (!drawer) return {};
    const auto it = game.players.find(id);
    static const Nbt empty;
    return drawer->skins.get(it == game.players.end() ? empty : it->second.profile, id, true);
}

void GuiPictures::picture(ScreenHost& host, GuiGraphics& g, const std::string& kind, GuiRect box, float scale,
                          float x, float y, float partial) {
    auto& inv = host.play.inventory;
    if (kind == "book") return book(g, box, scale, x, y);
    if (kind == "banner") return banner(g, box, inv.slot(3));
    if (kind == "map") return map(g, box, scale, inv.slot(0));
#if MC >= 260400
    if (kind.size() == 22 && kind.compare(0, 6, "avatar") == 0) {  // PlayerOptionsScreen: 이름 뒤에 UUID, partial 은 지난 틱
        Uuid id;
        std::copy(kind.begin() + 6, kind.end(), id.begin());
        auto& v = cast().avatar;
        const auto p = profile(host.game, id);
        v.type = "player", v.tickCount = int(partial) - 1;
        v.skin = p.body, v.cape = p.cape, v.elytra = p.elytra, v.slim = p.slim;
        return entity(g, box, scale, v, x, y, .0025f);
    }
#endif
    if (kind != "armor_stand" && kind != "player" && kind != "mount") return;
    auto& a = cast();
    auto& game = host.game;
    if (a.host != &host || a.epoch != game.epoch || a.lives != game.lives) {
        a.host = &host, a.epoch = game.epoch, a.lives = game.lives, a.players = -1;
        a.player = {}, a.mount = {}, a.stand = {};
    }
    const bool local = kind == "player", stand = kind == "armor_stand";
    auto& v = local ? a.player : stand ? a.stand : a.mount;
    if (stand) smith(v, inv.slot(3));
    else {
        const auto* e = game.entities.find(local ? game.playerId : containers::hooks(host).mountEntity);
        if (!e) return;
        sync(v, *e, scene);
        v.gameTime = int(game.clocks.gameTime);
        v.seeInvisible = game.ghost();
        if (local) {
            if (a.players != game.playersRevision || (drawer && a.skinsRevision != drawer->skins.revision)) {
                a.players = game.playersRevision;
                a.skinsRevision = drawer ? drawer->skins.revision : -1;
                const auto* info = game.infoOf(*e);
                const auto p = drawer ? drawer->skins.get(info ? info->profile : Nbt(), e->uuid, true) : PlayerSkin{};
                v.skin = p.body, v.cape = p.cape, v.elytra = p.elytra, v.slim = p.slim;
                if (info) v.name = info->profile.string("name");
            }
            v.data.set("DATA_PLAYER_MODE_CUSTOMISATION", host.options.modelParts);
            v.data.set("DATA_PLAYER_MAIN_HAND", host.options.get("mainHand") != "\"left\"");
            v.data.set("isSpectator", game.ghost());
            v.data.set("isUsingItem", host.play.usingItem());
            v.data.set("useOffhand", host.play.usedHand() == 1);
            if (host.play.usingItem()) v.data.set("ticksUsingItem", host.play.useDuration() - host.play.useRemaining() + 1);
            equip(v, "mainhand", inv.hand());
            equip(v, "offhand", inv.hand(1));
            equip(v, "head", inv.item(39));
            equip(v, "chest", inv.item(38));
            equip(v, "legs", inv.item(37));
            equip(v, "feet", inv.item(36));
        } else if (inv.size() >= 2) {
            equip(v, "saddle", inv.slot(0));
            equip(v, "body", inv.slot(1));
        }
    }
    a.partial = partial;
    entity(g, box, scale, v, x, y);
}

void GuiPictures::entity(GuiGraphics& g, GuiRect box, float scale, EntityView& v, float x, float y, [[maybe_unused]] float turn) {
    if (v.type != "armor_stand") {
#if MC >= 260400  // EntityPortraitWidget: 상자의 가운데가 아니라 눈에서 본다
        const float size = v.scale > 0 ? v.scale : 1;
        const float eyes = (v.height / size / 2 + (v.type == "player" ? .0625f : .25f) - v.eyeHeight / size) * scale;
        x = float(std::atan(double((float(box.x + box.right()) / 2 - x) * turn)));
        y = float(std::atan(double((float(box.y + box.bottom()) / 2 + eyes - y) * turn)));
#else
        x = float(std::atan(double((float(box.x + box.right()) / 2 - x) / 40)));
        y = float(std::atan(double((float(box.y + box.bottom()) / 2 - y) / 40)));
#endif
    }
    g.live = true;
    g.picture(box, scale, [this, &v, x, y](Features& out, const Mat4& base) {
        light(Light::Entity);
        if (drawer) drawer->aim(out);
        auto& a = cast();
        a.output = &out, a.current = &v;
        preview(models, v, a.cb, out, base, x, y);
        a.output = nullptr, a.current = nullptr;
    });
}

void GuiPictures::face(GuiGraphics& g, const std::string& texture, int x, int y, int size, bool hat, bool flip, std::uint32_t color) {
    const float top = flip ? .25f : .125f, bottom = flip ? .125f : .25f;
    g.blit(texture, x, y, x + size, y + size, .125f, .25f, top, bottom, color);
    if (hat) g.blit(texture, x, y, x + size, y + size, .625f, .75f, top, bottom, color);
}

void GuiPictures::dragSkin(float& x, float& y, double dx, double dy) {
    x = std::clamp(x - float(dy) * 2.5f, -50.f, 50.f);
    y += float(dx) * 2.5f;
}

struct GuiPictures::Skin {
    GuiPictures* owner;
    const gpu::Texture *texture, *cape;
    float x, y;
    bool slim;

    Mat4 draw(Features& out, const Mat4& base) const {
        owner->light(Light::Skin);
        auto& model = owner->cast().skins[slim];
        if (!model.layer) model = owner->models.bake(slim ? "player_slim" : "player");
        EntityPose p;
        p.pose = base;
        p.normal.scale(1, 1, -1);
        p.rotateY(-y * kDegToRad).translate(0, -1.6010001f, 0);
        RenderType type;
        type.pipeline = "entity_translucent", type.texture = texture, type.sort = true;
        model.submit(out.submit(Features::TranslucentModels, Features::Model, distanceSqOf(p.pose)), type, p, kFullBright, kNoOverlay, 0xffffffff);
        if (cape) {  // 바닐라의 이 그림에는 없다. 가만히 서 있을 때의 망토 (CapeLayer)
            auto& cloth = owner->cast().cloth;
            if (!cloth.layer) cloth = owner->models.bake("player#cape");
            cloth["cape"].xRot = -6 * kDegToRad;
            RenderType plain;
            plain.pipeline = "entity_solid", plain.texture = cape;
            cloth.submit(out.submit(Features::Solid, Features::Model), plain, p, kFullBright, kNoOverlay, 0xffffffff);
        }
        const float pivot = base.m[5] * 1.0625f;
        // rotationX는 각도가 음수여도 나머지 두 성분을 +0으로 둔다.
        const float half = x * kDegToRad * .5f, sine = joml::sin(half);
        Mat4 view = Mat4::rotation({sine, 0, 0, joml::cosFromSin(sine, half)});
        view.m[13] = pivot - view.m[5] * pivot;
        view.m[14] = 0.f - view.m[6] * pivot;
        return view;
    }

    void operator()(Features& out, const Mat4& base) const {
        const auto view = draw(out, base);
        // view를 받지 않는 기존 GuiGpu에서도 기울기와 회전 중심을 유지한다.
        if (auto* context = owner->gfx) {
            const auto proj = Mat4::ortho(base.m[12] * 2, base.m[13], -1000, 1000, true);
            context->projection = context->uniform(Std140().mat4(proj * view));
        }
    }
};

Mat4 GuiPictures::submit(const GuiGraphics::Submit& draw, Features& out, const Mat4& pose) {
    if (auto* skin = draw.target<Skin>()) return skin->draw(out, pose);
    if (draw) draw(out, pose);
    return {};
}

void GuiPictures::skin(GuiGraphics& g, GuiRect box, const PlayerSkin& player, float x, float y) {
    auto* texture = player.body;
    if (!texture && callbacks.texture) texture = callbacks.texture(player.bodyId);
    g.picture(box, .97f * float(box.h) / 2.125f, Skin{this, texture, player.cape, x, y, player.slim});
}

}  // namespace mc
