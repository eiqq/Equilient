#include "mesher.h"

#include "atlas.h"
#include "image.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <emmintrin.h>

namespace mc {
namespace {

// 가운데 구역과 그 둘레 두 칸(-2~17)을 납작한 배열로 펴 놓고 본다. 그늘 계산이 두 칸 밖까지 보기 때문이다
constexpr int kSide = 20, kRow = kSide, kLayer = kSide * kSide;
constexpr int spot(int x, int y, int z) { return ((y + 2) * kSide + z + 2) * kSide + x + 2; }
constexpr int kNext[6] = {-kLayer, kLayer, -kRow, kRow, -1, 1};
constexpr int kD = int(Direction::Down), kU = int(Direction::Up), kN = int(Direction::North), kS = int(Direction::South), kW = int(Direction::West), kE = int(Direction::East);
constexpr int kReach = 7, kWide = 16 + 2 * kReach;  // 바이옴 색을 섞을 때 보는 가장 먼 거리

#if MC < 260400
struct Fiddle { double x = 0, y = 0, z = 0; bool ready = false; };
#endif

struct Work {  // 스레드마다 하나 두고 다시 쓴다
    std::array<std::uint16_t, kSide * kLayer> state;
    std::array<std::uint8_t, kSide * kLayer> light;  // 블록빛 | 하늘빛 << 4. -1~16 만 채운다
    std::array<std::uint32_t, 18 * 18> solid;        // [(y+1)*18 + z+1] 의 비트 x+1: 여섯 면이 다 꽉 막힌 블록
#if MC >= 260400
    std::array<std::vector<BlockFace>, 3> out;
    std::array<std::vector<ShapeCorner>, 3> shapes;
    std::array<std::array<std::uint32_t, 1024>, 3> recent;  // 모양의 지문마다 지난번에 적은 번호
#else
    std::array<std::vector<BlockVertex>, 3> out;
#endif
    std::vector<const ModelPart*> parts;
    std::array<std::uint32_t, 8200> rows;           // 아직 가 볼 줄(위 16비트)과 그 줄의 칸들. 이어진 칸 묶음은 2,048개를 넘지 않고 하나마다 넷까지 넣는다
    std::array<std::array<int, 17 * 256>, 4> tints;  // [종류 - 1][(y+1)*256 + z*16 + x]. 0 이면 아직 모름
    std::array<std::array<std::uint8_t, 17>, 4> asked;  // 그 판에서 하나씩 셈한 칸 수
    std::array<std::int8_t, kWide * kWide> swamp;    // 늪의 풀 무늬. 높이와 상관없다. -1 이면 아직 모름
#if MC < 260400
    std::array<std::uint16_t, 17 * kWide * kWide> biomes;
    std::array<Fiddle, 600> fiddles;
#endif
};

// ---- 색 (바닐라 ARGB) ----

int rgb(int r, int g, int b) { return int(0xFF000000u | unsigned(r & 255) << 16 | unsigned(g & 255) << 8 | unsigned(b & 255)); }
int gray(float brightness, float face) {  // scaleRGB(gray(brightness), face). 밝기는 음수가 아니어서 floor 대신 자른다
    const int c = std::clamp(int(float(int(brightness * 255.0f) & 255) * face), 0, 255);
#if MC >= 260400
    return c;  // 색과 따로 적는다 (QuadInstance.brightness)
#else
    return rgb(c, c, c);
#endif
}
int channel(int color, int shift) { return color >> shift & 255; }
int scaled(int color, float scale) {
    const auto one = [&](int shift) { return unsigned(std::clamp(int(float(channel(color, shift)) * scale), 0, 255)) << shift; };
    return int((unsigned(color) & 0xFF000000u) | one(16) | one(8) | one(0));
}
int multiplied(int a, int b) {
    if (a == -1) return b;
    if (b == -1) return a;
    const auto one = [&](int shift) { return unsigned(channel(a, shift) * channel(b, shift) / 255) << shift; };
    return int(one(24) | one(16) | one(8) | one(0));
}
std::uint32_t bytes(int argb) { return (unsigned(argb) & 0xFF00FF00u) | unsigned(channel(argb, 16)) | unsigned(channel(argb, 0)) << 16; }  // 메모리 순서 R,G,B,A

// ---- 빛 (바닐라 LightCoordsUtil) ----

int blockOf(int coords) { return coords >> 4 & 15; }
int skyOf(int coords) { return coords >> 20 & 15; }
int brighter(int a, int b) { return std::max(blockOf(a), blockOf(b)) << 4 | std::max(skyOf(a), skyOf(b)) << 20; }
int withEmission(int coords, int emission) { return emission == 0 ? coords : std::max(blockOf(coords), emission) << 4 | std::max(skyOf(coords), emission) << 20; }
int blend(int a, int b, int c, int center) {
    if (skyOf(center) > 2 || blockOf(center) > 2)
        for (int* n : {&a, &b, &c})
            if (*n == 0) *n = center;
            else if (skyOf(*n) == 0) *n |= center & 0xFF0000;
    return (a + b + c + center) >> 2 & 0xFF00FF;
}
int weighted(const int (&c)[4], const float (&w)[4]) {
    const auto mix = [&](int shift) {
        return int(float(c[0] >> shift & 255) * w[0] + float(c[1] >> shift & 255) * w[1] + float(c[2] >> shift & 255) * w[2] + float(c[3] >> shift & 255) * w[3]) & 255;
    };
    return mix(0) | mix(16) << 16;
}

// ---- 수학 (바닐라 Mth) ----

double atan2Table(double y, double x) {
    struct Tables {
        double asin[257], cos[257];
        Tables() {
            for (int i = 0; i < 257; i++) asin[i] = std::asin(i / 256.0), cos[i] = std::cos(asin[i]);
        }
    };
    static const Tables t;
    const double d2 = x * x + y * y;
    const bool negY = y < 0, negX = x < 0;
    if (negY) y = -y;
    if (negX) x = -x;
    const bool steep = y > x;
    if (steep) std::swap(x, y);
    std::int64_t bits;
    std::memcpy(&bits, &d2, 8);
    bits = 6910469410427058090LL - (bits >> 1);
    double inverse;
    std::memcpy(&inverse, &bits, 8);
    inverse = inverse * (1.5 - 0.5 * d2 * inverse * inverse);
    x *= inverse;
    y *= inverse;
    constexpr std::int64_t kBias = 4805340802404319232LL;
    double bias;
    std::memcpy(&bias, &kBias, 8);
    const double yp = bias + y;
    std::memcpy(&bits, &yp, 8);
    const int i = int(bits);
    const double sPhi = yp - bias, sd = y * t.cos[i] - x * sPhi;
    double theta = t.asin[i] + (6.0 + sd * sd) * sd * 0.16666666666666666;
    constexpr double kPiD = 3.14159265358979323846;
    if (steep) theta = kPiD / 2 - theta;
    if (negX) theta = kPiD - theta;
    return negY ? -theta : theta;
}

// Biome.BIOME_INFO_NOISE: 늪의 풀 색이 바뀌는 무늬 (SimplexNoise, 씨앗 2345)
class SwampNoise {
public:
    SwampNoise() {
        for (int i = 0; i < 6; i++) next(i % 2 ? 27 : 26);  // 쓰지 않는 offset 셋
        for (int i = 0; i < 256; i++) perms[i] = i;
        for (int i = 0; i < 256; i++) std::swap(perms[i], perms[i + below(256 - i)]);
    }
    float get(double x, double y) const {
        static const double root = std::sqrt(3.0), f2 = 0.5 * (root - 1.0), g2 = (3.0 - root) / 6.0;
        const double s = (x + y) * f2;
        const int i = int(std::floor(x + s)), j = int(std::floor(y + s));
        const double t = (i + j) * g2, x0 = x - (i - t), y0 = y - (j - t);
        const int i1 = x0 > y0 ? 1 : 0, j1 = 1 - i1, ii = i & 255, jj = j & 255;
        const double n0 = corner(at(ii + at(jj)) % 12, x0, y0);
        const double n1 = corner(at(ii + i1 + at(jj + j1)) % 12, x0 - i1 + g2, y0 - j1 + g2);
        const double n2 = corner(at(ii + 1 + at(jj + 1)) % 12, x0 - 1.0 + 2.0 * g2, y0 - 1.0 + 2.0 * g2);
        return float(70.0 * (n0 + n1 + n2));
    }

private:
    int perms[256];
    std::uint64_t seed = (2345ull ^ 25214903917ull) & 0xFFFFFFFFFFFFull;

    int next(int bits) {  // LegacyRandomSource
        seed = (seed * 25214903917ull + 11) & 0xFFFFFFFFFFFFull;
        return int(std::uint32_t(seed >> (48 - bits)));
    }
    int below(int bound) {
        if ((bound & (bound - 1)) == 0) return int(std::int64_t(bound) * next(31) >> 31);
        for (;;) {
            const int sample = next(31), rest = sample % bound;
            if (std::int64_t(sample) - rest + (bound - 1) <= 0x7FFFFFFF) return rest;
        }
    }
    int at(int i) const { return perms[i & 255]; }
    static double corner(int gradient, double x, double y) {
        static constexpr int g[12][2] = {{1, 1}, {-1, 1}, {1, -1}, {-1, -1}, {1, 0}, {-1, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {0, 1}, {0, -1}};
        double t = 0.5 - x * x - y * y;
        if (t < 0) return 0;
        t *= t;
        return t * t * (g[gradient][0] * x + g[gradient][1] * y);
    }
};

struct Lit { int color[4], light[4]; };

}  // namespace

std::int64_t Mesher::seed(int x, int y, int z) {
    std::uint64_t s = std::uint64_t(std::int64_t(std::int32_t(std::uint32_t(x) * 3129871u))) ^ std::uint64_t(std::int64_t(z)) * 116129781ull ^ std::uint64_t(std::int64_t(y));
    s = s * s * 42317861ull + s * 11ull;
    return std::int64_t(s) >> 16;
}

struct Mesher::Job {
    const Mesher& m;
    const Region& r;
    Work& w;
    SectionMesh out;
    bool states = false;
    const Blocks& blocks = m.blocks;
    const float* shade = r.netherShade ? blocks.netherShade : blocks.dayShade;
    const int ox = r.at.x * 16, oy = r.at.y * 16, oz = r.at.z * 16;
#if MC >= 260400
    int onlyBiome = -1;  // oneBiome 일 때의 그 바이옴
    bool oneBiome = true, swampReady = false, tintsReady[4]{};
#else
    bool oneBiome = true, biomesReady = false, swampReady = false, tintsReady[4]{};
#endif

    const BlockFacts& facts(int c) const { return blocks[w.state[std::size_t(c)]]; }
    int lightAt(const BlockFacts& f, int c) const {  // LightCoordsUtil.getLightCoords
        if (f.is(BlockFacts::Emissive)) return 0xF000F0;
        const int raw = w.light[std::size_t(c)];
        return std::max(raw & 15, int(f.lightEmission)) << 4 | (raw >> 4) << 20;
    }

    // ---- 펼치기 ----

    static std::uint64_t lightRow(const Region::Light& l, int y, int z) {  // x 0~15 의 밝기 16개
        const Nibbles* n = l.data.get();
        if (!n || n->data.empty()) return std::uint64_t(n ? n->value : l.value) * 0x1111111111111111ull;
        std::uint64_t row;
        std::memcpy(&row, &n->data[std::size_t(cellIndex(0, l.flat ? 0 : y, z) >> 1)], 8);
        return row;
    }

    void unfold() {
        for (int y = -2; y < 18; y++)
            for (int z = -2; z < 18; z++) {
                std::uint16_t* const to = &w.state[std::size_t(spot(-2, y, z))];
                const std::size_t row = std::size_t(((y >> 4) + 1) * 3 + ((z >> 4) + 1) * 9);
                static constexpr int kFrom[3] = {14, 0, 0}, kCount[3] = {2, 16, 2}, kTo[3] = {0, 2, 18};
                for (std::size_t i = 0; i < 3; i++) {
                    if (const Section* s = r.sections[row + i].get()) s->blocks.copy(cellIndex(kFrom[i], y, z), kCount[i], to + kTo[i]);
                    else std::fill_n(to + kTo[i], kCount[i], std::uint16_t(0));
                }
                if (y < -1 || y > 16 || z < -1 || z > 16) continue;
                std::uint32_t solid = 0;
                for (int x = 0; x < 18; x++) solid |= std::uint32_t(blocks[to[x + 1]].flags >> 1 & 1) << x;  // BlockFacts::SolidRender
                w.solid[std::size_t((y + 1) * 18 + z + 1)] = solid;
                std::uint8_t* const light = &w.light[std::size_t(spot(0, y, z))];
                const auto both = [&](std::size_t i, int x) { return std::uint8_t((lightRow(r.blockLight[row + i], y, z) >> x * 4 & 15) | (lightRow(r.skyLight[row + i], y, z) >> x * 4 & 15) << 4); };
                light[-1] = both(0, 15), light[16] = both(2, 0);
                constexpr std::uint64_t kEven = 0x0F0F0F0F0F0F0F0Full;
                const std::uint64_t b = lightRow(r.blockLight[row + 1], y, z), k = lightRow(r.skyLight[row + 1], y, z);
                const __m128i even = _mm_cvtsi64_si128(std::int64_t((b & kEven) | (k & kEven) << 4)), odd = _mm_cvtsi64_si128(std::int64_t((b >> 4 & kEven) | (k & ~kEven)));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(light), _mm_unpacklo_epi8(even, odd));
            }
#if MC >= 260400
        for (std::size_t i = 0; i < r.climate.size(); i++) {
            const Section* s = r.climate[i].get();
            if (!s && i >= 9 && r.climate[i - 9]) continue;  // 맨 아래 구역의 아래는 보지 않는다
            const int b = s ? s->biomes.only() : r.plains;
            if (i == 0) onlyBiome = b;
            oneBiome &= b >= 0 && b == onlyBiome;
        }
#else
        for (const std::uint16_t b : r.biomes) oneBiome &= b == r.biomes[0];
#endif
    }

    // 여섯 이웃이 모두 꽉 막아서 어느 면도 보이지 않는 칸들: 비트 x
    std::uint32_t buried(int y, int z) const {
        const std::uint32_t* s = &w.solid[std::size_t((y + 1) * 18 + z + 1)];
        return (s[0] << 1 & s[0] >> 1 & s[-1] & s[1] & s[-18] & s[18]) >> 1;
    }

    // ---- 바이옴 색 ----

#if MC >= 260400
    int biomeAt(int x, int y, int z) const {  // ChunkAccess.getBiome. 가로 -7~22, 세로 -1~15
        if (oneBiome) return onlyBiome;
        const std::size_t column = std::size_t((x >> 4) + 1 + ((z >> 4) + 1) * 3);
        const Section* s = y < 0 ? r.climate[column + 9].get() : nullptr;
        if (!s) s = r.climate[column].get(), y = std::max(y, 0);  // 월드의 바닥 아래는 바닥 칸과 같다
        return s ? s->biomes.get(cellIndex(x, y, z)) : r.plains;
    }
#else
    int biomeAt(int x, int y, int z) {
        if (oneBiome) return r.biomes[0];
        if (!biomesReady) {
            biomesReady = true;
            w.biomes.fill(0xFFFF);
            for (Fiddle& f : w.fiddles) f.ready = false;
        }
        std::uint16_t& known = w.biomes[std::size_t(((y + 1) * kWide + z + kReach) * kWide + x + kReach)];
        if (known != 0xFFFF) return known;
        const int qx = (x - 2) >> 2, qy = (y - 2) >> 2, qz = (z - 2) >> 2, q = qx + 3 + (qz + 3) * 10 + (qy + 1) * 100;
        const auto corner = [q](int i) { return std::size_t(q + (i >> 2 & 1) + (i & 1) * 10 + (i >> 1 & 1) * 100); };
        int best = 0;
        bool same = true;
        for (int i = 1; i < 8; i++) same &= r.biomes[corner(i)] == r.biomes[corner(0)];
        if (!same) {  // BiomeManager.getBiome: 여덟 모서리 중 흔들린 거리가 가장 가까운 것
            const double fx = ((x - 2) & 3) / 4.0, fy = ((y - 2) & 3) / 4.0, fz = ((z - 2) & 3) / 4.0;
            double nearest = 1e300;
            for (int i = 0; i < 8; i++) {
                const int sx = i >> 2 & 1, sy = i >> 1 & 1, sz = i & 1;
                Fiddle& f = w.fiddles[corner(i)];
                if (!f.ready) {
                    const auto v = biomeFiddle(r.biomeSeed, r.at.x * 4 + qx + sx, r.at.y * 4 + qy + sy, r.at.z * 4 + qz + sz);
                    f = {v[0], v[1], v[2], true};
                }
                const double dx = fx - sx + f.x, dy = fy - sy + f.y, dz = fz - sz + f.z, sum = dz * dz + dy * dy + dx * dx;
                if (nearest > sum) nearest = sum, best = i;
            }
        }
        return known = r.biomes[corner(best)];
    }
#endif

    int colorIn(int biome, TintSource::Kind kind, int x, int z) {  // BiomeColors 의 ColorResolver 들
        const BiomeTint& t = m.tints[std::size_t(biome)];
        switch (kind) {
            case TintSource::Foliage: return t.foliage;
            case TintSource::DryFoliage: return t.dryFoliage;
            case TintSource::Water: return t.water;
            default: break;
        }
        if (t.grassModifier == BiomeTint::DarkForest) return int(0xFF000000u | unsigned(((t.grass & 16711422) + 2634762) >> 1));
        if (t.grassModifier == BiomeTint::Swamp) {
            static const SwampNoise noise;
            if (!swampReady) swampReady = true, w.swamp.fill(-1);
            std::int8_t& dark = w.swamp[std::size_t((z + kReach) * kWide + x + kReach)];
            if (dark < 0) dark = noise.get((ox + x) * 0.0225, (oz + z) * 0.0225) < -0.1;
            return dark ? -11766212 : -9801671;
        }
        return t.grass;
    }

    // 판 하나(종류, 높이)를 한꺼번에: 둘레의 색을 한 번씩만 구하고, 네모난 창을 가로로 민 다음 세로로 밀며 더한다. 정수의 합이라 칸마다 처음부터 더한 것과 같다
    void blendLayer(TintSource::Kind kind, int y, std::array<int, 17 * 256>& table) {
        const int reach = m.options.biomeBlend, before = reach * 2, side = 16 + before, n = (before + 1) * (before + 1);
        constexpr std::uint64_t kField = (1 << 21) - 1;  // 색 하나에 21비트. 225칸을 더해도 넘치지 않는다
        std::uint64_t across[16][kWide];
        for (int z = 0; z < side; z++) {
            std::uint64_t cells[kWide], sum = 0;
            for (int x = 0; x < side; x++) {
                const int c = colorIn(biomeAt(x - reach, y, z - reach), kind, x - reach, z - reach);
                cells[x] = std::uint64_t(channel(c, 16)) << 42 | std::uint64_t(channel(c, 8)) << 21 | std::uint64_t(channel(c, 0));
            }
            for (int x = 0; x < before; x++) sum += cells[x];
            for (int x = 0; x < 16; x++) sum += cells[x + before], across[x][z] = sum, sum -= cells[x];
        }
        for (int x = 0; x < 16; x++) {
            std::uint64_t sum = 0;
            for (int z = 0; z < before; z++) sum += across[x][z];
            for (int z = 0; z < 16; z++) {
                sum += across[x][z + before];
                table[std::size_t((y + 1) * 256 + z * 16 + x)] = rgb(int(sum >> 42) / n, int(sum >> 21 & kField) / n, int(sum & kField) / n);
                sum -= across[x][z];
            }
        }
    }

    int biomeColor(TintSource::Kind kind, int x, int y, int z) {  // ClientLevel.calculateBlockTint
        auto& table = w.tints[std::size_t(kind - 1)];
        if (!std::exchange(tintsReady[kind - 1], true)) table.fill(0), w.asked[std::size_t(kind - 1)].fill(0);
        int& known = table[std::size_t((y + 1) * 256 + z * 16 + x)];
        if (known) return known;
        const int reach = m.options.biomeBlend;
        if (reach == 0) return known = colorIn(biomeAt(x, y, z), kind, x, z);
#if MC < 260400
        const int onlyBiome = r.biomes[0];
#endif
        if (oneBiome && (kind != TintSource::Grass || m.tints[onlyBiome].grassModifier != BiomeTint::Swamp)) return known = int(0xFF000000u | unsigned(colorIn(onlyBiome, kind, x, z)));
        if (++w.asked[std::size_t(kind - 1)][std::size_t(y + 1)] > 8) return blendLayer(kind, y, table), known;  // 드문드문 묻는 판은 아래처럼 하나씩이 빠르다
        int red = 0, green = 0, blue = 0;
        for (int dz = -reach; dz <= reach; dz++)
            for (int dx = -reach; dx <= reach; dx++) {
                const int c = colorIn(biomeAt(x + dx, y, z + dz), kind, x + dx, z + dz);
                red += channel(c, 16), green += channel(c, 8), blue += channel(c, 0);
            }
        const int n = (reach * 2 + 1) * (reach * 2 + 1);
        return known = rgb(red / n, green / n, blue / n);
    }

    int tint(const BlockFacts& f, int index, int x, int y, int z) {
        const auto& sources = blocks.tints(f.tint);
        if (index < 0 || index >= int(sources.size())) return -1;
        const TintSource& s = sources[std::size_t(index)];
        return s.kind == TintSource::Constant ? s.value : biomeColor(s.kind, x, y + s.value, z);
    }

    // ---- 면의 밝기 (BlockModelLighter) ----

    struct Shape { float at[12]; bool partial, cubic; };  // at: 아래 위 북 남 서 동, 그리고 1에서 뺀 것 (SizeInfo)

    static Shape shapeOf(const Quad& q, const BlockFacts& f) {
        float lo[3] = {32, 32, 32}, hi[3] = {-32, -32, -32};
        for (const auto& p : q.pos)
            for (int k = 0; k < 3; k++) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
        Shape s{{lo[1], hi[1], lo[2], hi[2], lo[0], hi[0]}, false, false};
        for (int i = 0; i < 6; i++) s.at[i + 6] = 1.0f - s.at[i];
        const int d = int(q.direction), axis = d < 2 ? 1 : d < 4 ? 2 : 0;
        for (int k = 0; k < 3; k++)
            if (k != axis) s.partial |= lo[k] >= 1.0e-4f || hi[k] <= 0.9999f;
        s.cubic = lo[axis] == hi[axis] && ((d & 1 ? hi[axis] > 0.9999f : lo[axis] < 1.0e-4f) || f.is(BlockFacts::FullCollision));
        return s;
    }

    float faceShade(const Quad& q) const { return shade[int(q.shadeDirection.value_or(q.direction))]; }

    void smooth(const Quad& q, const BlockFacts& f, int c, Lit& o) const {
        const Shape s = shapeOf(q, f);
        const int d = int(q.direction), base = s.cubic ? c + kNext[d] : c;
        const Blocks::AoFace& a = blocks.ao[d];
        int light[4], cornerLight[4];
        float dark[4], cornerDark[4];
        bool open[4];
        for (int i = 0; i < 4; i++) {
            const int at = base + kNext[a.corners[i]];
            const BlockFacts& n = facts(at);
            light[i] = lightAt(n, at), dark[i] = n.shade, open[i] = facts(at + kNext[d]).lightPermeable();
        }
        static constexpr int kPairs[4][2] = {{0, 3}, {0, 2}, {1, 2}, {1, 3}};
        for (int i = 0; i < 4; i++) {
            const int j = kPairs[i][0], k = kPairs[i][1];
            if (!open[k] && !open[j]) {
                cornerDark[i] = dark[0], cornerLight[i] = light[0];  // j 가 1 이어도 바닐라는 0번 것을 쓴다
            } else {
                const int at = base + kNext[a.corners[j]] + kNext[a.corners[k]];
                const BlockFacts& n = facts(at);
                cornerDark[i] = n.shade, cornerLight[i] = lightAt(n, at);
            }
        }
        const BlockFacts& front = facts(c + kNext[d]);
        const int centerLight = s.cubic || !front.is(BlockFacts::SolidRender) ? lightAt(front, c + kNext[d]) : lightAt(f, c);
        const float centerDark = s.cubic ? front.shade : f.shade, face = faceShade(q);
        float dim[4];
        int coords[4];
        for (int i = 0; i < 4; i++) {
            const int j = kPairs[i][0], k = kPairs[i][1];
            dim[i] = (dark[k] + dark[j] + cornerDark[i] + centerDark) * 0.25f;
            coords[i] = blend(light[k], light[j], cornerLight[i], centerLight);
        }
        for (int v = 0; v < 4; v++) {
            const int to = a.vertex[v];
            if (s.partial) {
                float share[4];
                for (int i = 0; i < 4; i++) share[i] = s.at[a.weights[v][i * 2]] * s.at[a.weights[v][i * 2 + 1]];
                o.color[to] = gray(std::clamp(dim[0] * share[0] + dim[1] * share[1] + dim[2] * share[2] + dim[3] * share[3], 0.0f, 1.0f), face);
                o.light[to] = weighted(coords, share);
            } else {
                o.color[to] = gray(dim[v], face);
                o.light[to] = coords[v];
            }
        }
    }

    void flat(const Quad& q, const BlockFacts& f, int c, int light, Lit& o) const {
        if (light < 0) light = lightAt(f, shapeOf(q, f).cubic ? c + kNext[int(q.direction)] : c);
        const int color = gray(faceShade(q), 1.0f);
        for (int v = 0; v < 4; v++) o.color[v] = color, o.light[v] = light;
    }

#if MC >= 260400
    // SectionBufferBuilder.addQuad. color 는 ARGB, lit 의 color 는 꼭짓점마다의 밝기. key: 모양의 지문
    void put(std::size_t layer, const float (&at)[3], const ShapeCorner (&four)[4], std::uint64_t key, int color, const Lit& lit) {
        auto& shapes = w.shapes[layer];
        std::uint32_t& shape = w.recent[layer][key * 0x9E3779B97F4A7C15ull >> 54];  // 같은 모양은 한 번만 적는다. 지문이 겹쳐 밀려나면 또 적을 뿐이다
        if (std::size_t(shape) * 4 >= shapes.size() || std::memcmp(&shapes[std::size_t(shape) * 4], four, sizeof four) != 0) shape = std::uint32_t(shapes.size() / 4), shapes.insert(shapes.end(), four, four + 4);
        const auto place = [&](int axis) { return std::uint32_t(int(std::floor(double(at[axis] * 15.0f) + 0.5)) + 7 & 255) << axis * 8; };  // Math.round
        const auto light = [&](int v) { return std::uint32_t(lit.light[v] & 255) | std::uint32_t(lit.light[v] >> 8 & 0xFF00); };
        w.out[layer].push_back({place(0) | place(1) | place(2), bytes(color) << 8, std::uint32_t(lit.color[0] | lit.color[1] << 8 | lit.color[2] << 16) | std::uint32_t(lit.color[3]) << 24,
                                {light(0) | light(1) << 16, light(2) | light(3) << 16}, shape, {}});
    }
#endif

    // ---- 모델 (ModelBlockRenderer) ----

    // Dyed: 애드온이 칠한 색이 있다 (Region::dyes). 구역마다 처음에 한 번만 가른다
    template <bool Dyed> void model(const BlockFacts& f, int state, int c, int x, int y, int z, bool hidden) {
        if (hidden && !m.options.culledOnly.empty() && m.options.culledOnly[std::size_t(state)]) return;
        const int wx = ox + x, wy = oy + y, wz = oz + z;
        w.parts.clear();
        m.models(state, seed(wx + f.seedFrom[0], wy + f.seedFrom[1], wz + f.seedFrom[2]), w.parts);
        if (w.parts.empty() || (hidden && std::all_of(w.parts.begin(), w.parts.end(), [](const ModelPart* p) { return p->faces[6].empty(); }))) return;
        float at[3] = {float(x), float(y), float(z)};
        if (f.offset) {  // BlockBehaviour.OffsetType
            const std::int64_t s = seed(wx, 0, wz);
            const double most = f.maxHorizontalOffset;
            const auto side = [&](int shift) { return std::clamp((double(float(s >> shift & 15) / 15.0f) - 0.5) * 0.5, -most, most); };
            at[0] += float(side(0));
            at[2] += float(side(8));
            if (f.offset == 2) at[1] += float((double(float(s >> 4 & 15) / 15.0f) - 1.0) * double(f.maxVerticalOffset));
        }
        const bool round = m.options.ambientOcclusion && f.lightEmission == 0 && w.parts.front()->ambientOcclusion;
        const bool solid = !m.options.cutoutLeaves && f.is(BlockFacts::Leaves);
        [[maybe_unused]] BlockDye dye;
        if constexpr (Dyed) dye = (*r.dyes)[std::size_t(state)];
        const auto hue = [&](int index) {  // 이 면에 곱할 색. -1 이면 그대로
            if constexpr (Dyed) if (dye.color) return dye.whole || blocks.tinted(f, index) ? int(dye.color) : -1;
            return index == -1 ? -1 : tint(f, index, x, y, z);
        };
        signed char visible[6] = {-1, -1, -1, -1, -1, -1};
        Lit lit;
        for (const ModelPart* part : w.parts)
            for (int d = 0; d < 7; d++) {
                const auto& quads = part->faces[d];
                if (quads.empty()) continue;
                int light = -1;
                if (d < 6) {
                    if (visible[d] < 0) visible[d] = blocks.shouldRenderFace(f, facts(c + kNext[d]), d, m.options.cutoutLeaves);
                    if (!visible[d]) continue;
                    if (!round) light = lightAt(f, c + kNext[d]);
                }
                for (const Quad& q : quads) {
                    if (round) smooth(q, f, c, lit);
                    else flat(q, f, c, light, lit);
#if MC >= 260400
                    ShapeCorner four[4]{};
                    for (int v = 0; v < 4; v++) four[v] = {q.pos[v][0], q.pos[v][1], q.pos[v][2], q.uv[v][0], q.uv[v][1], {}}, lit.light[v] = withEmission(lit.light[v], q.lightEmission);
                    put(solid ? 0 : std::size_t(q.layer), at, four, reinterpret_cast<std::uintptr_t>(&q), hue(q.tintIndex), lit);
                    if (!solid && q.layer == Layer::Translucent && !(q.sprite && q.sprite->faint)) out.spots = true;
#else
                    if (const int color = hue(q.tintIndex); color != -1)
                        for (int& v : lit.color) v = multiplied(v, color);
                    BlockVertex four[4];
                    for (int v = 0; v < 4; v++)
                        four[v] = {q.pos[v][0] + at[0], q.pos[v][1] + at[1], q.pos[v][2] + at[2], bytes(lit.color[v]), q.uv[v][0], q.uv[v][1], std::uint32_t(withEmission(lit.light[v], q.lightEmission))};
                    auto& to = w.out[solid ? 0 : std::size_t(q.layer)];
                    if (!solid && q.layer == Layer::Translucent && !(q.sprite && q.sprite->faint)) out.spots = true;
                    to.insert(to.end(), four, four + 4);
#endif
                }
            }
    }

    // ---- 유체 (FluidRenderer) ----

    float height(const BlockFacts& f, Fluid fluid, int c) const {
        if (f.fluid != fluid) return f.is(BlockFacts::Solid) ? -1.0f : 0.0f;
        return facts(c + kLayer).fluid == fluid ? 1.0f : f.fluidHeight;
    }

    float corner(Fluid fluid, float self, float side1, float side2, int c) const {  // calculateAverageHeight
        if (side2 >= 1.0f || side1 >= 1.0f) return 1.0f;
        float sum = 0, weight = 0;
        const auto add = [&](float h) {
            if (h >= 0.8f) sum += h * 10.0f, weight += 10.0f;
            else if (h >= 0.0f) sum += h, weight += 1.0f;
        };
        if (side2 > 0.0f || side1 > 0.0f) {
            const float h = height(facts(c), fluid, c);
            if (h >= 1.0f) return 1.0f;
            add(h);
        }
        add(self), add(side2), add(side1);
        return sum / weight;
    }

    // FlowingFluid.getFlow 의 가로 성분
    void flowOf(const BlockFacts& f, int c, double& flowX, double& flowZ) const {
        constexpr int kRound[4] = {kN, kE, kS, kW};
        double x = 0, z = 0, y = 0;
        const auto affects = [&](const BlockFacts& o) { return o.fluid == Fluid::None || o.fluid == f.fluid; };
        for (const int d : kRound) {
            const BlockFacts& n = facts(c + kNext[d]);
            if (!affects(n)) continue;
            float distance = 0;
            if (n.fluidHeight == 0.0f) {
                if (!n.is(BlockFacts::BlocksFluidFlow))
                    if (const BlockFacts& below = facts(c + kNext[d] - kLayer); affects(below) && below.fluidHeight > 0.0f) distance = f.fluidHeight - (below.fluidHeight - 0.8888889f);
            } else if (n.fluidHeight > 0.0f) {
                distance = f.fluidHeight - n.fluidHeight;
            }
            if (distance != 0.0f) x += double(float(kSteps[d][0]) * distance), z += double(float(kSteps[d][2]) * distance);
        }
        const auto normalize = [&] {
            const double length = std::sqrt(x * x + y * y + z * z);
            if (length < double(1.0e-5f)) x = y = z = 0;
            else x /= length, y /= length, z /= length;
        };
        if (f.is(BlockFacts::FluidFalling))
            for (const int d : kRound) {
                const auto wall = [&](int at) {
                    const BlockFacts& n = facts(at);
                    return n.fluid != f.fluid && !n.is(BlockFacts::Ice) && (n.sturdy >> d & 1);
                };
                if (wall(c + kNext[d]) || wall(c + kNext[d] + kLayer)) {
                    normalize();
                    y += -6.0;
                    break;
                }
            }
        normalize();
        flowX = x, flowZ = z;
    }

    struct Corner { float x, y, z, u, v; };

#if MC >= 260400
    // FluidRenderer.addFace. p 의 가로 자리는 구역의 것이라 블록의 자리를 뺀다 (바닐라도 그 차례로 셈한다)
    void face(std::size_t layer, const float (&at)[3], const Corner (&p)[4], int color, float brightness, int light, bool bothSides) {
        ShapeCorner four[4]{};
        std::uint64_t key = 0;
        for (int i = 0; i < 4; i++) {
            four[i] = {p[i].x - at[0], p[i].y, p[i].z - at[2], p[i].u, p[i].v, {}};
            std::uint32_t words[2];
            std::memcpy(words, &p[i].y, 4), std::memcpy(words + 1, &p[i].u, 4);
            key = (key * 31 + words[0]) * 31 + words[1];
        }
        Lit lit;
        for (int i = 0; i < 4; i++) lit.color[i] = int(std::floor(double(brightness * 255.0f) + 0.5)) & 255, lit.light[i] = light;  // Math.round
        put(layer, at, four, key, color, lit);
        if (bothSides) std::swap(four[1], four[3]), put(layer, at, four, ~key, color, lit);
    }
#else
    static void face(std::vector<BlockVertex>& to, const Corner (&p)[4], int color, int light, bool bothSides) {
        BlockVertex four[8];
        for (int i = 0; i < 4; i++) four[i] = {p[i].x, p[i].y, p[i].z, bytes(color), p[i].u, p[i].v, std::uint32_t(light)};
        four[4] = four[0], four[5] = four[3], four[6] = four[2], four[7] = four[1];
        to.insert(to.end(), four, four + (bothSides ? 8 : 4));
    }
#endif

    template <bool Dyed> void fluid(const BlockFacts& f, int c, int px, int py, int pz) {
        const BlockFacts* near[6];
        for (int d = 0; d < 6; d++) near[d] = &facts(c + kNext[d]);
        const auto open = [&](int d) { return near[d]->fluid != f.fluid && !blocks.occludesFluid(f.face[std::size_t(d)], opposite(d), 1.0f); };
        const auto covered = [&](int d, float h) { return blocks.occludesFluid(near[d]->face[std::size_t(opposite(d))], d, h); };
        bool show[6];
        show[kU] = near[kU]->fluid != f.fluid;
        show[kD] = open(kD) && !covered(kD, 0.8888889f);
        for (int d = 2; d < 6; d++) show[d] = open(d);
        if (!show[0] && !show[1] && !show[2] && !show[3] && !show[4] && !show[5]) return;

        const FluidModel& look = m.fluids[f.fluid == Fluid::Water ? 0 : 1];
        if (look.layer == Layer::Translucent && !look.faint) out.spots = true;
        int own = 0;
        if constexpr (Dyed) own = int((*r.dyes)[std::size_t(blocks.fluidBlock(w.state[std::size_t(c)]))].color);
        const int color = own ? own : look.tinted ? biomeColor(TintSource::Water, px, py, pz) : -1;
        const float self = height(f, f.fluid, c);
        float ne = 1, nw = 1, se = 1, sw = 1;
        if (self < 1.0f) {
            const float n = height(*near[kN], f.fluid, c - kRow), s = height(*near[kS], f.fluid, c + kRow), e = height(*near[kE], f.fluid, c + 1), w0 = height(*near[kW], f.fluid, c - 1);
            ne = corner(f.fluid, self, n, e, c - kRow + 1);
            nw = corner(f.fluid, self, n, w0, c - kRow - 1);
            se = corner(f.fluid, self, s, e, c + kRow + 1);
            sw = corner(f.fluid, self, s, w0, c + kRow - 1);
        }
        const float x = float(px), z = float(pz), bottom = show[kD] ? 0.001f : 0.0f;
#if MC >= 260400
        const float y = 0, at[3] = {x, float(py), z};  // 높이는 블록의 바닥에서 잰다
        const auto add = [&](const Corner (&p)[4], float brightness, int light, bool bothSides) { face(std::size_t(look.layer), at, p, color, brightness, light, bothSides); };
#else
        const float y = float(py);
        const auto add = [&](const Corner (&p)[4], float brightness, int light, bool bothSides) { face(w.out[std::size_t(look.layer)], p, scaled(color, brightness), light, bothSides); };
#endif
        const auto coords = [&](int at) { return brighter(lightAt(facts(at), at), lightAt(facts(at + kLayer), at + kLayer)); };
        const auto uv = [](const FluidModel::Uv& s, float u, float v) { return std::pair(s.u0 + (s.u1 - s.u0) * u, s.v0 + (s.v1 - s.v0) * v); };

        if (show[kU] && !covered(kU, std::min(std::min(nw, sw), std::min(se, ne)))) {
            nw -= 0.001f, sw -= 0.001f, se -= 0.001f, ne -= 0.001f;
            double fx = 0, fz = 0;
            flowOf(f, c, fx, fz);
            Corner p[4] = {{x + 0.0f, y + nw, z + 0.0f, 0, 0}, {x + 0.0f, y + sw, z + 1.0f, 0, 0}, {x + 1.0f, y + se, z + 1.0f, 0, 0}, {x + 1.0f, y + ne, z + 0.0f, 0, 0}};
            if (fx == 0.0 && fz == 0.0) {
                p[0].u = p[1].u = look.still.u0, p[2].u = p[3].u = look.still.u1;
                p[0].v = p[3].v = look.still.v0, p[1].v = p[2].v = look.still.v1;
            } else {
                const float angle = float(atan2Table(fz, fx)) - float(3.14159265358979323846 / 2);
                const float s = mth::sin(angle) * 0.25f, k = mth::cos(angle) * 0.25f;
                std::tie(p[0].u, p[0].v) = uv(look.flow, 0.5f + (-k - s), 0.5f + (-k + s));
                std::tie(p[1].u, p[1].v) = uv(look.flow, 0.5f + (-k + s), 0.5f + (k + s));
                std::tie(p[2].u, p[2].v) = uv(look.flow, 0.5f + (k + s), 0.5f + (k - s));
                std::tie(p[3].u, p[3].v) = uv(look.flow, 0.5f + (k - s), 0.5f + (-k - s));
            }
            bool fromBelow = false;  // FluidState.shouldRenderBackwardUpFace: 물속에서 올려다보이는가
            for (int dz = -1; dz <= 1; dz++)
                for (int dx = -1; dx <= 1; dx++) {
                    const BlockFacts& above = facts(c + kLayer + dz * kRow + dx);
                    fromBelow |= above.fluid != f.fluid && !above.is(BlockFacts::SolidRender);
                }
            add(p, shade[kU], coords(c), fromBelow);
        }
        if (show[kD]) {
            const FluidModel::Uv& s = look.still;
            const Corner p[4] = {{x, y + bottom, z, s.u0, s.v0}, {x + 1.0f, y + bottom, z, s.u1, s.v0}, {x + 1.0f, y + bottom, z + 1.0f, s.u1, s.v1}, {x, y + bottom, z + 1.0f, s.u0, s.v1}};
            add(p, shade[kD], coords(c - kLayer), false);
        }
        const int sideLight = coords(c);
        for (const int d : {kN, kE, kS, kW}) {
            if (!show[d]) continue;
            struct { float h0, h1, x0, z0, x1, z1; } e{};
            switch (d) {
                case kN: e = {nw, ne, x, z + 0.001f, x + 1.0f, z + 0.001f}; break;
                case kS: e = {se, sw, x + 1.0f, z + 1.0f - 0.001f, x, z + 1.0f - 0.001f}; break;
                case kW: e = {sw, nw, x + 0.001f, z + 1.0f, x + 0.001f, z}; break;
                default: e = {ne, se, x + 1.0f - 0.001f, z, x + 1.0f - 0.001f, z + 1.0f}; break;
            }
            if (covered(d, std::max(e.h0, e.h1))) continue;
            const bool overlay = look.hasOverlay && near[d]->is(BlockFacts::FluidOverlay);
            const FluidModel::Uv& s = overlay ? look.overlay : look.flow;
            const auto [u0, v01] = uv(s, 0.0f, (1.0f - e.h0) * 0.5f);
            const auto [u1, v02] = uv(s, 0.5f, (1.0f - e.h1) * 0.5f);
            const float v1 = uv(s, 0.0f, 0.5f).second;
            const Corner p[4] = {{e.x0, y + e.h0, e.z0, u0, v01}, {e.x1, y + e.h1, e.z1, u1, v02}, {e.x1, y + bottom, e.z1, u1, v1}, {e.x0, y + bottom, e.z0, u0, v1}};
            add(p, shade[kU] * (d < 4 ? shade[kN] : shade[kW]), sideLight, !overlay);
        }
    }

    // ---- 구역을 가로질러 보이는가 (VisGraph) ----

    std::uint64_t openFaces(int opaque) {
        constexpr std::uint64_t kAll = (std::uint64_t(1) << 36) - 1;
        if (opaque < 256) return kAll;
        if (opaque == 4096) return 0;
        // 가로 16칸을 한 줄(비트)로 한꺼번에 퍼뜨린다. 겉면에 닿은 빈 칸에서 시작해 이어진 것마다 닿은 면들을 서로 잇는다
        unsigned open[256];
        for (int y = 0; y < 16; y++)
            for (int z = 0; z < 16; z++) open[y * 16 + z] = ~(w.solid[std::size_t((y + 1) * 18 + z + 1)] >> 1) & 0xFFFF;
        std::uint64_t result = 0;
        for (unsigned start = 0; start < 256; start++) {
            const unsigned outer = start < 16 || start >= 240 || (start & 15) == 0 || (start & 15) == 15 ? 0xFFFF : 0x8001;
            while (const unsigned left = open[start] & outer) {
                unsigned faces = 0;
                std::size_t waiting = 0;
                w.rows[waiting++] = start << 16 | (left & (0u - left));
                while (waiting) {
                    const unsigned at = w.rows[--waiting], row = at >> 16, y = row >> 4, z = row & 15;
                    unsigned found = at & open[row];
                    if (!found) continue;
                    for (unsigned up = open[row], down = up, by = 1; by < 16; by *= 2) found |= (up & found << by) | (down & found >> by), up &= up << by, down &= down >> by;  // 막힌 칸을 만날 때까지 양쪽으로
                    open[row] &= ~found;
                    if (found & 1) faces |= 1u << kW;
                    if (found & 0x8000) faces |= 1u << kE;
                    if (y == 0) faces |= 1u << kD; else w.rows[waiting++] = (row - 16) << 16 | found;
                    if (y == 15) faces |= 1u << kU; else w.rows[waiting++] = (row + 16) << 16 | found;
                    if (z == 0) faces |= 1u << kN; else w.rows[waiting++] = (row - 1) << 16 | found;
                    if (z == 15) faces |= 1u << kS; else w.rows[waiting++] = (row + 1) << 16 | found;
                }
                for (int a = 0; a < 6; a++)
                    if (faces >> a & 1) result |= std::uint64_t(faces) << (a * 6);
                if (result == kAll) return result;
            }
        }
        return result;
    }

    template <bool Dyed> void run() {
        out.at = r.at;
        if (!r.sections[13]) {  // 공기뿐이면 이웃을 볼 것도 없다
            out.openFaces = openFaces(0);
            return;
        }
        unfold();
        for (auto& v : w.out) v.clear();
#if MC >= 260400
        for (auto& v : w.shapes) v.clear();
#endif
        int opaque = 0;
        for (int z = 0; z < 16; z++)  // BlockPos.betweenClosed: x 가 가장 빠르고 z 가 가장 느리다
            for (int y = 0; y < 16; y++) {
                const std::uint32_t hidden = buried(y, z);
                for (unsigned left = w.solid[std::size_t((y + 1) * 18 + z + 1)] >> 1 & 0xFFFF; left; left &= left - 1) opaque++;
                for (int x = 0; x < 16; x++) {
                    const int c = spot(x, y, z), state = w.state[std::size_t(c)];
                    if (state == 0) continue;
                    const BlockFacts& f = blocks[state];
                    if (f.is(BlockFacts::Air)) continue;
                    if (!r.blockEntities.empty() && blocks.types[f.block].hasBlockEntity && std::binary_search(r.blockEntities.begin(), r.blockEntities.end(), std::uint16_t(cellIndex(x, y, z))))
                        out.blockEntities.push_back({ox + x, oy + y, oz + z});
                    const auto mark = [&](int id, bool water) {
                        for (int i = 0; i < 3; ++i) {
                            auto n = w.out[i].size() / (MC >= 260400 ? 1 : 4);
                            auto& extra = out.states[i];
                            while (extra.size()/4 < n) {
#if MC >= 260400
                                auto p = w.shapes[i].data()+4*w.out[i][extra.size()/4].shape;
#else
                                auto p = w.out[i].data()+extra.size();
#endif
                                // 면 가운데 UV, 법선, U 축과 좌우 방향
                                float du=p[1].u-p[0].u, dv=p[1].v-p[0].v;
                                float su=p[3].u-p[0].u, sv=p[3].v-p[0].v;
                                float ax=p[1].x-p[0].x, ay=p[1].y-p[0].y, az=p[1].z-p[0].z;
                                float bx=p[3].x-p[0].x, by=p[3].y-p[0].y, bz=p[3].z-p[0].z;
                                int sign=du*sv-dv*su<0?-1:1;
                                auto unit=[](float x,float y,float z) {
                                    float k=127/std::sqrt(std::max(1e-30f,x*x+y*y+z*z));
                                    auto byte=[&](float v){return unsigned(int(std::round(v*k)))&255u;};
                                    return byte(x) | (byte(y)<<8) | (byte(z)<<16);
                                };
                                auto uv=[](float v){return unsigned(std::clamp(v*.25f,0.f,1.f)*65535+.5f);};
                                extra.push_back(std::uint32_t(id) | (water ? 0x80000000u : 0));
                                extra.push_back(uv(p[0].u+p[1].u+p[2].u+p[3].u) | (uv(p[0].v+p[1].v+p[2].v+p[3].v)<<16));
                                extra.push_back(unit(ay*bz-az*by,az*bx-ax*bz,ax*by-ay*bx));
                                extra.push_back(unit(sign*(ax*sv-bx*dv),sign*(ay*sv-by*dv),sign*(az*sv-bz*dv)) | (sign>0?0x7f000000u:0x81000000u));
                            }
                        }
                    };
                    if (f.fluid != Fluid::None) {
                        fluid<Dyed>(f, c, x, y, z);
                        // 방벽이나 계단, 해초에 든 물도 쉐이더팩에는 물이다 (FluidState.createLegacyBlock)
                        if (states) mark(f.fluid == Fluid::Water && f.block != blocks[m.waterState].block ? m.waterState : state, f.fluid == Fluid::Water);
                    }
                    if (f.is(BlockFacts::HasModel)) model<Dyed>(f, state, c, x, y, z, (hidden >> x & 1) != 0);
                    if (states) mark(state, false);
                }
            }
#if MC >= 260400
        for (std::size_t i = 0; i < 3; i++) {
            const std::size_t faces = w.out[i].size();
            if (faces == 0) continue;
            out.faces[i] = std::uint32_t(faces);
            out.layers[i].resize(faces + w.shapes[i].size());
            std::memcpy(out.layers[i].data(), w.out[i].data(), faces * sizeof(BlockFace));
            std::memcpy(&out.layers[i][faces], w.shapes[i].data(), w.shapes[i].size() * sizeof(ShapeCorner));
        }
        const std::size_t clear = std::size_t(Layer::Translucent), faces = out.faces[clear];
        out.centers.reserve(faces);
        for (std::size_t i = 0; i < faces; i++) {
            const auto p = cornersOf(out.layers[clear], faces, i);
            out.centers.push_back({(p[0].x + p[2].x) / 2.0f, (p[0].y + p[2].y) / 2.0f, (p[0].z + p[2].z) / 2.0f});
        }
#else
        for (std::size_t i = 0; i < 3; i++) out.layers[i].assign(w.out[i].begin(), w.out[i].end());
        const auto& clear = out.layers[std::size_t(Layer::Translucent)];
        out.centers.reserve(clear.size() / 4);
        for (std::size_t i = 0; i < clear.size(); i += 4) {
            const BlockVertex &a = clear[i], &b = clear[i + 2];
            out.centers.push_back({(a.x + b.x) / 2.0f, (a.y + b.y) / 2.0f, (a.z + b.z) / 2.0f});
        }
#endif
        out.openFaces = openFaces(opaque);
    }
};

Mesher::Mesher(const Blocks& b, std::vector<BiomeTint> t, ModelOf f, FluidModel water, FluidModel lava, Options o)
    : blocks(b), tints(std::move(t)), models(std::move(f)), fluids{water, lava}, options(o), waterState(b.defaultState("minecraft:water")) {}

SectionMesh Mesher::build(const Region& region, bool states) const {
    thread_local const std::unique_ptr<Work> work = std::make_unique<Work>();
    Job job{*this, region, *work, {}, states};
    region.dyes ? job.run<true>() : job.run<false>();
    return std::move(job.out);
}

std::vector<std::uint8_t> sortedIndices(const std::vector<Float3>& centers, const Float3& camera) {
    std::vector<float> far(centers.size());
    std::vector<std::uint32_t> order(centers.size());
    for (std::size_t i = 0; i < centers.size(); i++) {
        const float x = camera[0] - centers[i][0], y = camera[1] - centers[i][1], z = camera[2] - centers[i][2];
        far[i] = x * x + (y * y + z * z);
        order[i] = std::uint32_t(i);
    }
    std::stable_sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) { return far[a] > far[b]; });
    const std::size_t width = centers.size() * 4 >= 65536 ? 4 : 2;
    std::vector<std::uint8_t> out(centers.size() * 6 * width);
    std::uint8_t* to = out.data();
    for (const std::uint32_t quad : order)
        for (const std::uint32_t corner : {0u, 1u, 2u, 2u, 3u, 0u}) {
            const std::uint32_t v = quad * 4 + corner;
            std::memcpy(to, &v, width);
            to += width;
        }
    return out;
}

std::vector<BiomeTint> loadBiomeTints(const Registries& registries, const Resources& resources) {
    const auto pixels = [&](const char* name) {
        const auto png = resources.read("minecraft:textures/colormap/" + std::string(name) + ".png");
        const auto image = png ? Image::decode(png->data(), png->size()) : std::nullopt;
        if (!image) throw std::runtime_error("바이옴 색 그림을 읽을 수 없음: " + std::string(name));
        std::vector<int> out;
        for (std::size_t i = 0; i < image->rgba.size(); i += 4) {
            const std::uint8_t* p = &image->rgba[i];
            out.push_back(int(unsigned(p[3]) << 24 | unsigned(p[0]) << 16 | unsigned(p[1]) << 8 | p[2]));
        }
        return out;
    };
    const std::vector<int> maps[3] = {pixels("grass"), pixels("foliage"), pixels("dry_foliage")};
    const auto color = [](const Nbt& n) {  // ExtraCodecs.STRING_RGB_COLOR
        if (n.type == Nbt::String) return int(0xFF000000u | std::stoul(n.text.substr(1), nullptr, 16));
        if (n.type != Nbt::List) return n.i32();
        const auto part = [&](std::size_t i) { return int(std::floor(float(n.list.at(i).number()) * 255.0f)); };
        return rgb(part(0), part(1), part(2));
    };
    std::vector<BiomeTint> out;
    const std::string biomes = "minecraft:worldgen/biome";
    for (int id = 0; id < registries.size(biomes); id++) {
        const Nbt& b = *registries.value(biomes, id);
        const Nbt* effects = b.find("effects");
        if (!effects) throw std::runtime_error("색이 없는 바이옴: " + registries.name(biomes, id));
        const double temperature = std::clamp(float(b.number("temperature")), 0.0f, 1.0f), rain = std::clamp(float(b.number("downfall")), 0.0f, 1.0f) * temperature;
        const std::size_t at = std::size_t(int((1.0 - rain) * 255.0) << 8 | int((1.0 - temperature) * 255.0));  // ColorMapColorUtil
        const auto pick = [&](const char* key, const std::vector<int>& map, int otherwise) {
            if (const Nbt* own = effects->find(key)) return color(*own);
            return at < map.size() ? map[at] : otherwise;
        };
        BiomeTint t;
        t.grass = pick("grass_color", maps[0], -65281);
        t.foliage = pick("foliage_color", maps[1], -12012264);
        t.dryFoliage = pick("dry_foliage_color", maps[2], -10732494);
        t.water = color(*effects->find("water_color"));
        const std::string modifier = effects->string("grass_color_modifier", "none");
        t.grassModifier = modifier == "swamp" ? BiomeTint::Swamp : modifier == "dark_forest" ? BiomeTint::DarkForest : BiomeTint::None;
        out.push_back(t);
    }
    return out;
}

}  // namespace mc
