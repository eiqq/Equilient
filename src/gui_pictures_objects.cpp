#include "gui_pictures.h"
#include "item_codec.h"
#include "maps.h"

namespace mc {
namespace {
const std::string kBook = "minecraft:textures/entity/enchantment/enchanting_table_book.png";
const std::string kBanner = "minecraft:textures/atlas/banner_patterns.png";

EntityPose picturePose(const Mat4& base) {
    EntityPose p;
    p.pose = base;
    p.normal.scale(1, 1, -1);
    return p;
}

int dye(std::string_view name) {
    for (int i = 0; i < 16; ++i) if (wire::enumName("DyeColor", i) == name) return i;
    return 0;
}

// 레지스트리 참조와 직접 지정된 무늬는 이름이 같아도 다른 그림일 수 있다.
struct Pattern {
    std::string_view name, color;
    bool direct;
    explicit Pattern(const Nbt& layer) : direct(false) {
        if (const auto* p = layer.find("pattern")) {
            direct = p->type != Nbt::String;
            if (!direct) name = p->text;
            else if (const auto* asset = p->find("asset_id")) name = asset->text;
        }
        if (const auto* c = layer.find("color")) color = c->text;
    }
    std::string sprite(const BlockEntityCallbacks& cb) const {
        auto asset = fullId(name);
        if (!direct) {
            if (cb.pattern) asset = cb.pattern(asset);
            else if (const auto* reg = cb.registries) {
                const std::string key = "minecraft:banner_pattern";
                if (const auto* value = reg->value(key, reg->id(key, asset))) asset = value->string("asset_id", asset);
            }
        }
        const auto [ns, path] = splitId(asset);
        return ns + ":entity/banner/" + path;
    }
};
struct BannerLayer {
    Float4 uv;
    std::uint32_t tint;
    std::string name, color;
    bool direct = false;
};
struct BannerLayers {
    std::string item;
    std::vector<BannerLayer> layers;
    bool matches(const std::string& id, const Nbt* patterns, std::size_t count) const {
        if (item != id || layers.size() != count + 2) return false;
        for (std::size_t i = 0; i < count; ++i) {
            const Pattern p(patterns->list[i]);
            const auto& l = layers[i + 2];
            if (p.name != l.name || p.color != l.color || p.direct != l.direct) return false;
        }
        return true;
    }
};
}  // namespace

struct GuiPictures::Objects {
    EntityModel book{}, flag{};
    const gpu::Texture *cover = nullptr, *sheet = nullptr;
    ModelPlacement placed;
    std::shared_ptr<const BannerLayers> banner;
};

void GuiPictures::book(GuiGraphics& g, GuiRect box, float scale, float open, float flip) {
    g.picture(box, scale, [this, open, flip, y = float(17 * g.guiScale())](Features& out, const Mat4& base) {
        light(Light::Entity);
        auto p = picturePose(base);
        p.pose.m[13] = y;  // 책은 위에서 17칸에 맞춘다.
        const float closed = 1 - open;
        p.rotateY(kPi).rotateX(25 * kDegToRad).translate(closed * .2f, closed * .1f, closed * .25f)
            .rotateY((-closed * 90 - 90) * kDegToRad).rotateX(kPi);
        if (!objects) objects = std::make_shared<Objects>();
        auto& model = objects->book;
        if (!model.layer) {
            model = models.bake("book");
            if (callbacks.texture) objects->cover = callbacks.texture(kBook);
        }
        const float angle = 1.25f * open;
        const auto page = [angle](float v) {
            return angle - angle * 2 * std::clamp((v - std::floor(v)) * 1.6f - .3f, 0.f, 1.f);
        };
        model["left_lid"].yRot = kPi + angle;
        model["right_lid"].yRot = model["right_pages"].yRot = -angle;
        model["left_pages"].yRot = angle;
        model["flip_page1"].yRot = page(flip + .25f);
        model["flip_page2"].yRot = page(flip + .75f);
        const float x = mth::sin(angle);
        for (const char* part : {"left_pages", "right_pages", "flip_page1", "flip_page2"}) model[part].x = x;
        RenderType type;
        type.pipeline = "entity_solid";
        type.texture = objects->cover;
        model.submit(out.submit(Features::Solid, Features::Model, distanceSqOf(p.pose)), type, p, kFullBright, kNoOverlay, 0xffffffff);
    });
}

std::optional<FontManager::Uv> GuiPictures::bannerSprite(const std::string& sprite) const {
    if (callbacks.atlasSprite) {
        static const std::string atlas = "minecraft:banner_patterns";
        const auto& s = callbacks.atlasSprite(atlas, sprite);
        return FontManager::Uv{s.u0, s.v0, s.u1, s.v1};
    }
    if (!callbacks.sprite) return {};
    const auto uv = callbacks.sprite(sprite);
    return FontManager::Uv{uv[0], uv[1], uv[2], uv[3]};
}

void GuiPictures::banner(GuiGraphics& g, GuiRect box, const ItemStack& stack) {
    if (stack.empty()) return;
    if (!objects) objects = std::make_shared<Objects>();
    const auto* patterns = stack.component("minecraft:banner_patterns");
    const auto count = patterns ? std::min<std::size_t>(16, patterns->list.size()) : 0;
    // 제출 전에 슬롯이 바뀌어도 이미 추출한 그림은 유지한다.
    if (!objects->banner || !objects->banner->matches(stack.item, patterns, count)) {
        auto data = std::make_shared<BannerLayers>();
        data->item = stack.item;
        data->layers.reserve(count + 2);
        auto uv = [this](const std::string& sprite) {
            const auto s = bannerSprite(sprite);
            return s ? Float4{s->u0, s->v0, s->u1, s->v1} : Float4{0, 0, 1, 1};
        };
        const auto id = splitId(stack.item).second;
        const auto color = dye(std::string_view(id).substr(0, id.rfind("_banner")));
        data->layers.push_back({uv("minecraft:entity/banner/banner_base"), 0xffffffff});
        data->layers.push_back({uv("minecraft:entity/banner/base"), models.dye(color)});
        for (std::size_t i = 0; i < count; ++i) {
            const Pattern p(patterns->list[i]);
            data->layers.push_back({uv(p.sprite(callbacks)), models.dye(dye(p.color)), std::string(p.name), std::string(p.color), p.direct});
        }
        objects->banner = std::move(data);
    }
    g.picture(box, 16, [this, data = objects->banner](Features& out, const Mat4& base) {
        light(Light::Flat);
        auto& flag = objects->flag;
        if (!flag.layer) {
            flag = models.bake("standing_banner#flag");
            flag["flag"].xRot = (-.0125f + .01f) * kPi;
            if (callbacks.texture) objects->sheet = callbacks.texture(kBanner);
        }
        auto p = picturePose(base);
        p.translate(0, .25f, 0);
        objects->placed.place(flag, p);
        RenderType type;
        type.pipeline = "entity_solid";
        type.texture = objects->sheet;
        int order = 0;
        for (const auto& l : data->layers) {
            // 반투명 무늬도 바닐라는 불투명 단계에서 한 겹씩 정렬한다.
            if (order == 1) type.pipeline = "banner_pattern", type.sort = true;
            auto& to = out.submit(Features::Solid, Features::Model, distanceSqOf(p.pose), order++);
            flag.submit(to, type, objects->placed, kFullBright, kNoOverlay, l.tint, &models, &l.uv);
        }
    });
}

void GuiPictures::map(GuiGraphics& g, GuiRect box, float scale, const ItemStack& stack) {
    // Maps 쪽에는 장식 이름의 색·글꼴까지 남아 있다.
    if (maps) return maps->picture(g, stack, box, scale);
    const auto* id = stack.component("minecraft:map_id");
    if (!id || !callbacks.map) return;
    g.live = true;
    const auto data = callbacks.map(id->i32());
    if (data.texture.empty()) return;
    g.push();
    g.translate(float(box.x), float(box.y));
    g.scale(scale, scale);
    g.blit(data.texture, 0, 0, 128, 128, 0, 1, 0, 1);
    for (const auto& d : data.decorations) {
        if (!d.renderOnFrame) continue;
        const float x = float(d.x) / 2 + 64, y = float(d.y) / 2 + 64;
        if (!d.atlas.empty()) {
            g.push();
            g.translate(x, y);
            g.rotate(kDegToRad * float(d.rotation) * 360 / 16);
            g.scale(4, 4);
            g.translate(-.125f, .125f);
            // 같은 장식을 액자는 텍스처 경로로, GUI는 아틀라스 번호로 찾는다.
            static const std::string markers = "minecraft:map_decorations";
            const bool sheet = d.atlas == "textures/atlas/map_decorations.png" || d.atlas == "minecraft:textures/atlas/map_decorations.png";
            g.blit(sheet ? markers : d.atlas, -1, -1, 1, 1, d.uv[0], d.uv[2], d.uv[3], d.uv[1]);
            g.pop();
        }
        if (!d.label.empty()) {
            const auto text = visualOrder({{{}, utf16(d.label)}});
            const float w = float(g.font.width(text));
            const float k = w > 0 ? std::min(25 / w, 6.f / 9) : 6.f / 9;
            g.push();
            g.translate(x - w * k / 2, y + 4);
            g.scale(k, k);
            g.text(text, 0, 0, 0xffffffff, false, 0x80000000);
            g.pop();
        }
    }
    g.pop();
}

void GuiPictures::sign(GuiGraphics& g, const std::string& wood, bool hanging, bool wall) {
    // 편집 화면은 블록 모델 대신 팩의 전용 2D 그림을 쓴다.
    g.push();
    if (hanging) {
        const int top = MC >= 260400 ? -16 : -8;
        if constexpr (MC < 260400) g.translate(0, -13);
        g.scale(4.5f, 4.5f);
        g.blit("minecraft:textures/gui/hanging_signs/" + wood + ".png", -8, top, 8, top + 16, 0, 1, 0, 1);
    } else {
        const int h = wall ? 12 : 26;
        if constexpr (MC < 260400) g.translate(0, 27);
        g.scale(3.9f, 3.9f);
        g.blit("minecraft:textures/gui/signs/" + wood + ".png", -12, -13, 12, h - 13, 0, 1, 0, float(h) / 26);
    }
    g.pop();
}

}  // namespace mc
