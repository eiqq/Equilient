#include "game.h"
#include "mesher.h"

#include <algorithm>

namespace mc::effect_biome {
namespace {

// 기온과 늪의 풀 색은 같은 2차원 SimplexNoise를 씨앗만 다르게 쓴다.
class Simplex {
    std::uint8_t perm[256]{};

    int at(int i) const { return perm[i & 255]; }

    double corner(int i, int j, double x, double z) const {
        static constexpr int g[12][2] = {{1,1},{-1,1},{1,-1},{-1,-1},{1,0},{-1,0},{1,0},{-1,0},{0,1},{0,-1},{0,1},{0,-1}};
        double t = 0.5 - x*x - z*z;
        if (t < 0) return 0;
        const auto& v = g[at(i + at(j)) % 12];
        t *= t;
        return t*t * (v[0]*x + v[1]*z);
    }

public:
    explicit Simplex(LegacyRandom& r) {
        // 축의 위치 보정을 쓰지 않아도 그 난수 셋은 소비한다.
        for (int i = 0; i < 3; ++i) r.nextDouble();
        for (int i = 0; i < 256; ++i) perm[i] = std::uint8_t(i);
        for (int i = 0; i < 256; ++i) std::swap(perm[i], perm[i + r.nextInt(256 - i)]);
    }

    float sample(double x, double z) const {
        static const double root = std::sqrt(3.0), skew = 0.5 * (root - 1.0), unskew = (3.0 - root) / 6.0;
        const double s = (x + z) * skew;
        const int i = mth::floor(x + s), j = mth::floor(z + s);
        const double t = (i + j) * unskew;
        x -= i - t;
        z -= j - t;
        const int a = x > z ? 1 : 0, b = 1 - a;
        const double n0 = corner(i, j, x, z);
        const double n1 = corner(i + a, j + b, x - a + unskew, z - b + unskew);
        const double n2 = corner(i + 1, j + 1, x - 1.0 + 2.0*unskew, z - 1.0 + 2.0*unskew);
        return float(70.0 * (n0 + n1 + n2));
    }
};

struct Noises {
    Simplex temperature, biome, frozen[3];

    Noises(LegacyRandom t, LegacyRandom b, LegacyRandom f)
        : temperature(t), biome(b), frozen{Simplex(f), Simplex(f), Simplex(f)} {}

    bool icePatch(int x, int z) const {
        const double u = x * 0.05, v = z * 0.05;
        float noise = frozen[0].sample(u, v) * 0.14285715f;
        noise += frozen[1].sample(u * 0.5, v * 0.5) * 0.2857143f;
        noise += frozen[2].sample(u * 0.25, v * 0.25) * 0.5714286f;
        return double(noise * 7.f) + biome.sample(x * 0.2, z * 0.2) < 0.3 && biome.sample(x * 0.09, z * 0.09) < 0.8;
    }
};

const Noises& noises() {
    static const Noises n{LegacyRandom(1234), LegacyRandom(2345), LegacyRandom(3456)};
    return n;
}

int color(const BiomeTint& t, TintSource::Kind kind, int x, int z) {
    if (kind == TintSource::Water) return t.water;
    if (kind == TintSource::Foliage) return t.foliage;
    if (kind == TintSource::DryFoliage) return t.dryFoliage;
    if (t.grassModifier == BiomeTint::DarkForest) return int(0xff000000u | unsigned(((t.grass & 16711422) + 2634762) >> 1));
    if (t.grassModifier == BiomeTint::Swamp) return noises().biome.sample(x * 0.0225, z * 0.0225) < -0.1 ? -11766212 : -9801671;
    return t.grass;
}

}  // namespace

bool rain(const Game& game, Int3 p, int seaLevel) {
    static const std::string key = "minecraft:worldgen/biome";
    const auto* b = game.registries.value(key, game.world.biome(p[0], p[1], p[2]));
    if (!b || !b->i32("has_precipitation")) return false;
    float temperature = float(b->number("temperature"));
    const auto* modifier = b->find("temperature_modifier");
    if (modifier && modifier->text == "frozen" && noises().icePatch(p[0], p[2])) temperature = 0.2f;
    const int line = int(std::uint32_t(seaLevel) + 17u);
    if (p[1] > line) {
        const float delta = noises().temperature.sample(float(p[0]) / 8.f, float(p[2]) / 8.f) * 8.f;
        temperature -= (delta + float(p[1]) - float(line)) * 0.05f / 40.f;
    }
    return temperature >= 0.15f;
}

int tint(const Game& game, const std::vector<BiomeTint>& table, TintSource source, Int3 p, int blend) {
    if (source.kind == TintSource::Constant) return source.value;
    p[1] += source.value;
    const auto at = [&](int x, int z) {
        const auto id = std::size_t(game.world.biome(x, p[1], z));
        return id < table.size() ? color(table[id], source.kind, x, z) : -1;
    };
    if (blend <= 0) return at(p[0], p[2]);
    const int radius = std::min(blend, 7);
    int red = 0, green = 0, blue = 0;
    for (int z = -radius; z <= radius; ++z) for (int x = -radius; x <= radius; ++x) {
        const int c = at(p[0] + x, p[2] + z);
        red += c >> 16 & 255;
        green += c >> 8 & 255;
        blue += c & 255;
    }
    const int count = (2*radius + 1) * (2*radius + 1);
    return int(0xff000000u | unsigned(red / count << 16 | green / count << 8 | blue / count));
}

int tint(const Game& game, const std::vector<BiomeTint>& table, int state, Int3 p, int blend) {
    if (unsigned(state) >= unsigned(game.blocks.size())) return -1;
    const auto& list = game.blocks.tints(game.blocks[state].tint);
    if (list.empty()) return -1;
    auto source = list.front();
    // 잔디 블록의 흙은 풀 색을 곱하지 않고, 물 입자는 유체의 색을 쓴다.
    const auto& name = game.blocks.type(state).name;
    if (name == "minecraft:grass_block") return -1;
    if (name == "minecraft:water" || name == "minecraft:bubble_column") source = {TintSource::Water, 0};
    return tint(game, table, source, p, blend);
}

}  // namespace mc::effect_biome
