#include "blocks.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace mc {
namespace {

// 구분자로 자르며 앞에서부터 읽는다
class Cells {
public:
    Cells(std::string_view text, char separator) : rest(text), sep(separator), more(!text.empty()) {}
    bool next(std::string_view& out) {
        if (!more) return false;
        const auto at = rest.find(sep);
        out = rest.substr(0, at);
        more = at != std::string_view::npos;
        rest = more ? rest.substr(at + 1) : std::string_view{};
        return true;
    }
    std::string_view text() {
        std::string_view s;
        if (!next(s)) throw std::runtime_error("블록 표의 칸이 모자람");
        return s;
    }
    template <class T = int>
    T number(int base = 10) { return parse<T>(text(), base); }
    template <class T>
    static T parse(std::string_view s, int base = 10) {
        T v{};
        std::from_chars_result r;
        if constexpr (std::is_floating_point_v<T>) r = std::from_chars(s.data(), s.data() + s.size(), v);
        else r = std::from_chars(s.data(), s.data() + s.size(), v, base);
        if (r.ec != std::errc{} || r.ptr != s.data() + s.size()) throw std::runtime_error("블록 표의 숫자가 이상함: " + std::string(s));
        return v;
    }

private:
    std::string_view rest;
    char sep;
    bool more;
};

void readBits(std::string_view hex, std::uint8_t* out, std::size_t size) {
    for (std::size_t i = 0; i < hex.size(); i++) {
        const int v = Cells::parse<int>(hex.substr(i, 1), 16);
        for (std::size_t b = 0; b < 4 && i * 4 + b < size; b++) out[i * 4 + b] = std::uint8_t(v >> b & 1);
    }
}

}  // namespace

Blocks::Blocks(const std::filesystem::path& tsv) {
    std::ifstream in(tsv, std::ios::binary);
    if (!in) throw std::runtime_error("블록 표를 열 수 없음: " + tsv.u8string());
    const std::string all{std::istreambuf_iterator<char>(in), {}};
    std::vector<BlockFacts> kinds;
    Cells lines(all, '\n');
    for (std::string_view line; lines.next(line);) {
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty()) continue;
        Cells c(line, '\t');
        const std::string_view what = c.text();
        if (what == "sizes") {
            const std::size_t rows = c.number<std::size_t>(), faceCount = (skipColumns = c.number<std::size_t>(), c.number<std::size_t>());
            skip.resize(rows * skipColumns);
            faces.resize(faceCount);
            hide.resize(faceCount * faceCount);
            merge.resize(faceCount * faceCount);
        } else if (what == "skip") {
            const std::size_t row = c.number<std::size_t>();
            readBits(c.text(), &skip[row * skipColumns], skipColumns);
        } else if (what == "face") {
            const std::size_t id = c.number<std::size_t>();
            faces[id].y = c.number<double>(), faces[id].x = c.number<double>(), faces[id].z = c.number<double>();
            readBits(c.text(), &hide[id * faces.size()], faces.size());
            readBits(c.text(), &merge[id * faces.size()], faces.size());
        } else if (what == "box") {
            c.number();
            auto& boxes = shapes.emplace_back();
            Cells each(c.text(), ';');
            for (std::string_view box; each.next(box);) {
                Cells n(box, ',');
                Box b{};
                for (double& v : b.min) v = n.number<double>();
                for (double& v : b.max) v = n.number<double>();
                boxes.push_back(b);
            }
        } else if (what == "tint") {
            c.number();
            auto& list = tintLists.emplace_back();
            Cells each(c.text(), ',');
            for (std::string_view tint; each.next(tint);) {
                Cells n(tint, ':');
                const int kind = n.number();
                list.push_back({TintSource::Kind(kind), n.number()});
            }
        } else if (what == "shade") {
            float* to = c.text() == "nether" ? netherShade : dayShade;
            for (int i = 0; i < 6; i++) to[i] = c.number<float>();
        } else if (what == "ao") {
            AoFace& a = ao[c.number()];
            for (int& v : a.corners) v = c.number();
            for (auto& vertex : a.weights)
                for (int& v : vertex) v = c.number();
            for (int& v : a.vertex) v = c.number();
        } else if (what == "block") {
            BlockType& b = types.emplace_back();
            b.name = c.text();
            b.firstState = c.number(), b.states = c.number(), b.defaultState = c.number();
            for (float* f : {&b.friction, &b.speedFactor, &b.jumpFactor, &b.bounceRestitution, &b.fallDistanceReduction, &b.destroyTime}) *f = c.number<float>();
            b.blockEntity = c.number();
            b.hasBlockEntity = c.number() != 0;
            Cells keep(c.text(), ',');
            for (std::string_view old; keep.next(old);) b.keepsEntityOf.push_back(Cells::parse<int>(old));
        } else if (what == "kind") {
            c.number();
            BlockFacts& k = kinds.emplace_back();
            k.flags = c.number<std::uint32_t>(16);
            k.lightEmission = std::uint8_t(c.number()), k.lightDampening = std::uint8_t(c.number());
            k.shade = c.number<float>();
            k.sturdy = std::uint8_t(c.number());
            for (auto& f : k.face) f = std::uint16_t(c.number());
            for (auto& r : k.skipRow) r = std::uint16_t(c.number());
            k.skipColumn = std::uint16_t(c.number());
            k.fluid = Fluid(c.number()), k.fluidAmount = std::uint8_t(c.number()), k.fluidHeight = c.number<float>();
            const int offset = c.number();
            k.offset = std::uint8_t(offset > 2 ? offset - 2 : offset), k.shapeOffset = offset > 2;
            k.maxHorizontalOffset = c.number<float>(), k.maxVerticalOffset = c.number<float>();
            k.collision = std::uint16_t(c.number()), k.outline = std::uint16_t(c.number()), k.tint = std::uint16_t(c.number());
            Cells seed(c.text(), ',');
            for (auto& v : k.seedFrom) v = std::int8_t(seed.number());
        } else if (what == "states") {
            states.reserve(c.number<std::size_t>());
            Cells runs(c.text(), ',');
            for (std::string_view run; runs.next(run);) {
                Cells n(run, '*');
                const std::size_t kind = n.number<std::size_t>();
                states.insert(states.end(), n.number<std::size_t>(), kinds.at(kind));
            }
        } else {
            throw std::runtime_error("모르는 블록 표 줄: " + std::string(what));
        }
    }
    for (std::size_t b = 0; b < types.size(); b++)
        for (int s = 0; s < types[b].states; s++) states.at(std::size_t(types[b].firstState + s)).block = std::uint16_t(b);
    water = defaultState("minecraft:water"), lava = defaultState("minecraft:lava");
}

int Blocks::defaultState(std::string_view block) const {
    for (const BlockType& b : types)
        if (b.name == block) return b.defaultState;
    throw std::runtime_error("없는 블록: " + std::string(block));
}

int Blocks::fluidBlock(int state) const {
    const BlockFacts& f = (*this)[state];
    const int still = f.fluid == Fluid::Water ? water : lava;
    return f.block == (*this)[still].block ? state : still;
}

bool Blocks::shouldRenderFace(const BlockFacts& self, const BlockFacts& neighbor, int direction, bool cutoutLeaves) const {
    const std::size_t occluder = neighbor.face[std::size_t(opposite(direction))];
    if (occluder == 1) return false;
    if (const std::size_t row = self.skipRow[std::size_t(direction)]; row && skip[row * skipColumns + neighbor.skipColumn]) return false;
    if (!cutoutLeaves && self.is(BlockFacts::Leaves) && neighbor.is(BlockFacts::Leaves)) return false;
    const std::size_t shape = self.face[std::size_t(direction)];
    return occluder == 0 || shape == 0 || !hide[shape * faces.size() + occluder];
}

bool Blocks::occludesFluid(int face, int direction, float height) const {
    if (face == 0) return false;
    if (face == 1) return direction != int(Direction::Up) || height == 1.0f;
    const Face& f = faces[std::size_t(face)];
    if (direction == int(Direction::Up)) return f.y != 0 && std::abs(double(height) - 1.0) <= 1.0e-7;
    if (direction == int(Direction::Down)) return f.y != 0;
    return height <= (direction >= int(Direction::West) ? f.x : f.z) + 1.0e-7;
}

std::array<double, 3> blockOffset(const BlockFacts& f, int x, int, int z) {
    if (!f.offset) return {};
    std::int64_t s = std::int64_t(std::int32_t(std::uint32_t(x) * 3129871u)) ^ std::int64_t(z) * 116129781LL;  // Mth.getSeed(x, 0, z)
    s = std::int64_t(std::uint64_t(s) * std::uint64_t(s) * 42317861ULL + std::uint64_t(s) * 11ULL) >> 16;
    auto sample = [&](int shift) { return double(float(s >> shift & 15) / 15.0f); };
    auto side = [&](int shift) { return std::clamp((sample(shift) - 0.5) * 0.5, -double(f.maxHorizontalOffset), double(f.maxHorizontalOffset)); };
    return {side(0), f.offset == 2 ? (sample(4) - 1) * double(f.maxVerticalOffset) : 0, side(8)};
}

}  // namespace mc
