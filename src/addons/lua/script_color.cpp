#include "script.h"

#include "../../block_models.h"
#include "../../mesher.h"
#include "../../screen.h"

namespace mc::effect_biome {
int tint(const Game&, const std::vector<BiomeTint>&, TintSource, Int3, int);
}

namespace mc::addons::lua {
namespace {

struct Face {
    std::uint32_t rgb = 0;
    TintSource tint;
    bool known = false;
};

// 아틀라스 원본은 이미 비웠다. 윗면 그림의 첫 장면에서 보이는 점만 평균한다.
std::uint32_t average(const Resources& resources, const Sprite& sprite, std::uint32_t fallback) {
    const auto [ns, path] = splitId(sprite.name);
    const auto png = resources.read(ns + ":textures/" + path + ".png", 1u << 20);
    if (!png || png->size() < 24 || png->compare(12, 4, "IHDR")) return fallback;
    const auto side = [&](int at) {
        unsigned n = 0;
        for (int i = 0; i < 4; i++) n = n << 8 | std::uint8_t((*png)[at + i]);
        return n;
    };
    if (!side(16) || side(16) > 1024 || !side(20) || side(20) > 1024) return fallback;
    const auto image = Image::decode(png->data(), png->size());
    if (!image) return fallback;
    const int w = std::min(image->width, sprite.width), h = std::min(image->height, sprite.height);
    unsigned r = 0, g = 0, b = 0, n = 0;
    for (int y = 0; y < h; y += std::max(1, h / 32)) for (int x = 0; x < w; x += std::max(1, w / 32)) {
        const auto* p = &image->rgba[std::size_t(y * image->width + x) * 4];
        if (p[3]) r += p[0] * p[3], g += p[1] * p[3], b += p[2] * p[3], n += p[3];
    }
    return n ? (r / n << 16 | g / n << 8 | b / n) : fallback;
}
}  // namespace

struct Colors {
    std::vector<Face> states;
    std::map<const Sprite*, std::uint32_t> means;

    Face face(const ChatPlace& at, int state) {
        const Blocks& blocks = at.ui.game.blocks;
        const auto& facts = blocks[state];
        const auto& name = blocks.type(state).name;
        if (name == "minecraft:water" || name == "minecraft:bubble_column" || (facts.fluid == Fluid::Water && !facts.is(BlockFacts::HasModel)))
            return {0xffffff, {TintSource::Water, 0}, true};
        if (facts.fluid == Fluid::Lava) return {0xff5500, {}, true};
        const Sprite* sprite = nullptr;
        int index = 0;
        if (at.models) {
            std::vector<const ModelPart*> parts;
            at.models->parts(state, 0, parts);
            const Quad* top = nullptr;
            for (const auto* part : parts) for (int side : {1, 6}) for (const Quad& q : part->faces[side])
                if (q.direction == Direction::Up && (!top || top->pos[0][1] < q.pos[0][1])) top = &q;
            sprite = top ? top->sprite : at.models->particle(state);
            if (top) index = top->tintIndex;
        }
        const auto& list = blocks.tints(facts.tint);
        Face f{0x707070, {}, true};
        if (unsigned(index) < list.size()) f.tint = list[index], f.rgb = 0xffffff;
        if (sprite && at.ui.resources) {
            auto [i, fresh] = means.emplace(sprite, f.rgb);
            if (fresh) i->second = average(*at.ui.resources, *sprite, f.rgb);
            f.rgb = i->second;
        }
        return f;
    }
};

std::uint32_t View::color(int state, int x, int y, int z) {
    const Game& game = at.ui.game;
    if (game.blocks[state].is(BlockFacts::Air)) return 0xff000000;
    if (!colors) colors = std::make_shared<Colors>();
    if (colors->states.empty()) colors->states.resize(game.blocks.size());
    auto& f = colors->states[state];
    if (!f.known) f = colors->face(at, state);
    const bool plain = f.tint.kind == TintSource::Constant && f.tint.value == -1;
    const BlockDye dye = game.world.dyes ? (*game.world.dyes)[std::size_t(state)] : BlockDye{};
    if (plain && !(dye.color && dye.whole)) return f.rgb;
    const auto tint = dye.color ? dye.color : std::uint32_t(at.tints ? effect_biome::tint(game, *at.tints, f.tint, {x, y, z}, at.ui.options.biomeBlendRadius)
                                             : f.tint.kind == TintSource::Water ? 0x3f76e4 : f.tint.kind == TintSource::Constant ? f.tint.value : 0x83b955);
    const auto channel = [&](int shift) { return (f.rgb >> shift & 255) * (tint >> shift & 255) / 255 << shift; };
    return channel(16) | channel(8) | channel(0);
}

}  // namespace mc::addons::lua
