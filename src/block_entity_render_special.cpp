#include "block_entity_render.h"
#include "connection.h"

namespace mc::ber {
namespace {
std::string mapped(std::string_view id, std::string_view prefix, const char* suffix = "") {
    const auto [ns, path] = splitId(id);
    return ns + ":" + std::string(prefix) + path + suffix;
}

// getExtentsForGui 는 꼭짓점을 합치지 않고 visit 순서대로 넘긴다.
void gatherExtents(const EntityModel& model, std::vector<Float3>& out, int id = 0, EntityPose p = {}) {
    const auto& node = model.layer->nodes[id];
    model.parts[id].apply(p);
    for (const auto& cube : node.cubes) for (const auto& face : cube.faces)
        for (const auto& pt : face.vertices) out.push_back(p.point(pt.pos));
    for (int i = id + 1; i < node.end; i = model.layer->nodes[i].end) gatherExtents(model, out, i, p);
}

int defaultSkin(const Nbt& profile) {
    std::uint32_t hash = 0;
    if (const Nbt* id = profile.find("id"); id && id->numbers.size() == 4) {
        for (auto n : id->numbers) hash ^= std::uint32_t(n);
    } else {
        const auto name = profile.type == Nbt::String ? profile.text : profile.string("name");
        if (!name.empty()) {
            const auto uuid = offlineUuid(name);
            for (int i = 0; i < 16; ++i) hash ^= std::uint32_t(uuid[i]) << (8 * (3 - i % 4));
        }
    }
    return (int(hash) % 18 + 18) % 18;
}

std::string patternAsset(const Registries* reg, const std::string& registry, const std::string& id, std::string fallback) {
    if (reg) {
        const Nbt* value = reg->value(registry, reg->id(registry, id));
        if (value) return value->string("asset_id", std::move(fallback));
    }
    return fallback;
}

void patternLayers(const Render& r, const EntityModel& model, const Nbt* patterns, const std::string& base, bool shield) {
    auto ordered = r;
    const auto layer = [&](const std::string& asset, const std::string& color, int order) {
        ordered.order = order;
        ordered.draw(model, r.pose, shield ? "minecraft:shield_patterns" : "minecraft:banner_patterns", "banner_pattern",
               r.models.dye(r.dye(color)), mapped(asset, shield ? "entity/shield/" : "entity/banner/"));
    };
    layer("base", base, 1);
    if (!patterns) return;
    for (std::size_t i = 0; i < 16 && i < patterns->list.size(); ++i) {
        const auto& entry = patterns->list[i];
        const Nbt* pattern = entry.find("pattern");
        if (!pattern) continue;
        std::string asset = pattern->string("asset_id");
        if (pattern->type == Nbt::String) {
            asset = fullId(pattern->text);
            asset = r.cb.pattern ? r.cb.pattern(asset) : patternAsset(r.cb.registries, "minecraft:banner_pattern", asset, asset);
        }
        if (!asset.empty()) layer(asset, entry.string("color", "white"), int(i) + 2);
    }
}

std::string decoration(const Render& r, const Nbt* side) {
    if (!side) return {};
    const auto resolve = [&](const std::string& id) {
        return patternAsset(r.cb.registries, "minecraft:decorated_pot_pattern", id, id + "_pottery_pattern");
    };
    if (const Nbt* patch = side->find("components")) {
        if (patch->find("!minecraft:provides_pottery_pattern") || patch->find("!provides_pottery_pattern")) return {};
        const auto id = patch->string("minecraft:provides_pottery_pattern", patch->string("provides_pottery_pattern"));
        if (!id.empty()) return resolve(fullId(id));
    }
    const auto id = side->type == Nbt::String ? side->text : side->string("id");
    if (id.empty()) return {};
    const auto asset = r.sherd(fullId(id));
    const auto at = asset.rfind("_pottery_pattern");
    return at == std::string::npos ? asset : resolve(asset.substr(0, at));
}

void pot(const Render& r, const Nbt* decorations, std::vector<Float3>* extents) {
    // 목과 위아래 판만 GUI 범위에 들어간다. 옆면은 부위마다 그림이 다르다.
    auto parts = [&](const char* layer, std::initializer_list<const char*> names, bool sides) {
        auto model = r.models.bake(layer);
        for (const char* name : names) model[name].visible = false;
        for (const char* name : names) {
            if (extents) {
                gatherExtents(model, *extents, model.layer->index.at(name));
                continue;
            }
            std::string asset = "decorated_pot_base";
            if (sides) {
                asset = decoration(r, decorations ? decorations->find(name) : nullptr);
                if (asset.empty()) asset = "decorated_pot_side";
            }
            model[name].visible = true;
            r.draw(model, r.pose, "minecraft:decorated_pot", "entity_solid", 0xffffffff, mapped(asset, "entity/decorated_pot/"));
            model[name].visible = false;
        }
    };
    parts("decorated_pot_base", {"neck", "top", "bottom"}, false);
    if (!extents) parts("decorated_pot_sides", {"front", "back", "left", "right"}, true);
}
}  // namespace

bool Render::special(const SpecialModel& spec, const ItemStack& stack, ItemDisplayContext, bool foil, std::vector<Float3>* extents) const {
    std::string_view specialType = spec.type;
    if (specialType.substr(0, 10) == "minecraft:") specialType.remove_prefix(10);
    const auto& data = spec.data;
    const auto str = [&](const char* key, const char* fallback = "") {
        const auto* j = data.find(key);
        return j && j->is(Json::Type::String) ? j->string() : std::string(fallback);
    };
    const auto value = [&](const char* key) {
        const auto* j = data.find(key);
        return j && j->is(Json::Type::Number) ? j->f32() : 0.f;
    };
    const auto emit = [&](const EntityModel& model, const std::string& texture, const std::string& pipeline, const std::string& sprite = {}, bool glint = false) {
        if (extents) gatherExtents(model, *extents);
        else draw(model, pose, texture, pipeline, 0xffffffff, sprite, glint);
    };
    if (specialType == "chest") {
        const auto half = str("chest_type", "single");
        auto model = models.bake(half == "single" ? "chest" : "double_chest_" + half);
        const float closed = 1 - anim[0];
        const float open = world ? 1 - closed * closed * closed : value("openness");
        model["lid"].xRot = model["lock"].xRot = -(open * (kPi / 2));
        emit(model, "minecraft:chests", "entity_cutout_cull", mapped(str("texture"), "entity/chest/"));
    } else if (specialType == "shulker_box") {
        auto model = models.bake("shulker_box");
        const float progress = world ? anim[0] : value("openness");
        auto& lid = model["lid"];
        lid.x = lid.z = 0;
        lid.y = 24 - progress * .5f * 16;
        lid.yRot = 270 * progress * kDegToRad;
        emit(model, "minecraft:shulker_boxes", "entity_cutout", mapped(str("texture"), "entity/shulker/"));
    } else if (specialType == "bell") {
        auto model = models.bake("bell");
        const float t = anim[0], angle = mth::sin(t / kPi) / (4 + t / 3);
        auto& body = model["bell_body"];
        body.xRot = anim[1] == 2 ? -angle : anim[1] == 3 ? angle : 0.f;
        body.zRot = anim[1] == 5 ? -angle : anim[1] == 4 ? angle : 0.f;
        emit(model, "minecraft:blocks", "entity_solid", "minecraft:entity/bell/bell_body");
    } else if (specialType == "book") {
        auto model = models.bake("book");
        const float a = world ? anim[0] : value("open_angle") * kDegToRad;
        model["left_lid"].yRot = kPi + a;
        model["right_lid"].yRot = model["right_pages"].yRot = -a;
        model["left_pages"].yRot = a;
        model["flip_page1"].yRot = a - a * 2 * (world ? anim[1] : value("page1"));
        model["flip_page2"].yRot = a - a * 2 * (world ? anim[2] : value("page2"));
        for (const char* name : {"left_pages", "right_pages", "flip_page1", "flip_page2"}) model[name].x = mth::sin(a);
        emit(model, "minecraft:blocks", "entity_solid", "minecraft:entity/enchantment/enchanting_table_book");
    } else if (specialType == "conduit") {
        emit(models.bake("conduit#shell"), "minecraft:blocks", "entity_solid", "minecraft:entity/conduit/base");
    } else if (specialType == "copper_golem_statue") {
        const auto variant = str("pose");
        auto model = models.bake(variant == "standing" ? "copper_golem" : "copper_golem_" + variant);
        model["root"].y = 0;
        model["root"].zRot = kPi;
        emit(model, fullId(str("texture")), "entity_cutout");
    } else if (specialType == "decorated_pot") {
        pot(*this, stack.component("minecraft:pot_decorations"), extents);
    } else if (specialType == "end_cube") {
        if (extents) {
            const auto& vertices = cubeVertices();
            extents->insert(extents->end(), vertices.begin(), vertices.end());
        } else endCube(str("effect") == "gateway");
    } else if (specialType == "trident") {
        emit(models.bake("trident"), "minecraft:textures/entity/trident/trident.png", foil ? "entity_solid_glint" : "entity_solid", {}, foil);
    } else if (specialType == "banner") {
        // 벽에 걸린 깃발의 GUI 범위도 세운 깃발과 같다.
        const std::string name = !extents && str("attachment") == "wall" ? "wall_banner" : "standing_banner";
        auto flag = models.bake(name + "#flag");
        flag["flag"].xRot = (-.0125f + .01f * mth::cos(2 * kPi * (world ? anim[0] : 0.f))) * kPi;
        const auto stand = models.bake(name);
        emit(stand, "minecraft:banner_patterns", "entity_solid", "minecraft:entity/banner/banner_base");
        emit(flag, "minecraft:banner_patterns", "entity_solid", "minecraft:entity/banner/banner_base");
        const auto* layers = stack.component("minecraft:banner_patterns");
        if (breaking()) {
            const int layer = (layers ? int(layers->list.size()) : 0) + 2;
            crumbling(stand, pose, layer, false);
            crumbling(flag, pose, layer, false);
        }
        if (!extents) patternLayers(*this, flag, layers, str("color"), false);
    } else if (specialType == "shield") {
        auto model = models.bake("shield");
        const auto* base = stack.component("minecraft:base_color");
        const auto* patterns = stack.component("minecraft:banner_patterns");
        const bool patterned = base || (patterns && !patterns->list.empty());
        const auto* sprite = patterned ? "minecraft:entity/shield/shield_base" : "minecraft:entity/shield/shield_base_nopattern";
        const bool combined = foil && !patterned;
        emit(model, "minecraft:shield_patterns", combined ? "entity_solid_glint" : "entity_solid", sprite, combined);
        if (patterned && !extents) {
            patternLayers(*this, model, patterns, base ? base->text : "white", true);
            if (foil) {
                auto glint = *this;
                glint.order = (patterns ? int(patterns->list.size()) : 0) + 2;
                glint.draw(model, pose, "minecraft:shield_patterns", "glint", 0xffffffff, sprite, true);
            }
        }
    } else if (specialType == "head" || specialType == "player_head") {
        const auto kind = specialType == "player_head" ? "player" : str("kind");
        const bool skull = kind == "dragon" || kind == "skeleton" || kind == "wither_skeleton";
        auto model = models.bake(kind + (skull ? "_skull" : "_head"));
        const float t = (world ? anim[0] : value("animation")) * kPi * .2f;
        model["head"].xRot = model["head"].yRot = 0;
        if (kind == "dragon") model["jaw"].xRot = float(std::sin(double(t)) + 1) * .2f;
        if (kind == "piglin") {
            model["left_ear"].zRot = float(-(std::cos(double(t * 1.2f)) + 2.5)) * .2f;
            model["right_ear"].zRot = float(std::cos(double(t)) + 2.5) * .2f;
        }
        if (extents) {
            gatherExtents(model, *extents);
            return true;
        }
        auto texture = str("texture");
        texture = texture.empty() ? skullTexture(kind) : mapped(texture, "textures/entity/", ".png");
        bool translucent = false;
        if (specialType == "player_head") {
            const auto* profile = stack.component("minecraft:profile");
            translucent = !world || profile;
            if (profile) {
                const auto patch = profile->string("texture");
                if (!patch.empty()) texture = mapped(patch, "textures/", ".png");
                else {
                    texture = cb.skin ? cb.skin(*profile) : std::string{};
                    if (texture.empty()) texture = skullTexture("player" + std::to_string(defaultSkin(*profile)));
                }
            }
        }
        // submitSkull 은 아이템이 받은 덧씌움 좌표를 무시한다.
        auto r = *this;
        r.overlay = kNoOverlay;
        r.draw(model, pose, texture, translucent ? "entity_translucent" : "entity_cutout_z_offset");
    } else return false;
    return true;
}
}  // namespace mc::ber
