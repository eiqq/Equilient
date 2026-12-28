#include "debug_screen.h"
#include "profile.h"

#include <algorithm>
#include <charconv>

namespace mc {
namespace {

// 실제로 잰 구간만 보인다. 자체 측정이 없는 부모는 바로 아래 구간의 합이다.
enum Section {
    Root, Packets, Tick, GameTick, DrawTick, Textures, EntityTick, BlockTick, HudTick, Effects,
    Frame, Extract, Level, Light, Sections, Entities, BlockEntities, Weather, Particles, Gui,
    Render, Fog, Upload, World, Post, Hand, DrawGui, ReuseGui, Present, Other, Count
};
struct SectionInfo { Section parent; const char* name; const char* stage = nullptr; };
constexpr SectionInfo sections[Count] = {
    {Root,"root"}, {Root,"scheduledPacketProcessing","패킷"}, {Root,"tick"}, {Tick,"level","게임 틱"},
    {Tick,"gameRenderer","그림 틱"}, {DrawTick,"textures","  움직이는 그림"}, {DrawTick,"entities","  엔티티 틱"},
    {DrawTick,"blockEntities","  블록 엔티티 틱"}, {Tick,"gui","HUD 틱"}, {Tick,"particles","입자와 소리 틱"},
    {Root,"frame"}, {Frame,"extract"}, {Extract,"level"}, {Level,"light","월드 빛"}, {Level,"sectionUpdates","지형 고르기"},
    {Level,"entities","엔티티"}, {Level,"blockEntities","블록 엔티티"}, {Level,"weather","비"}, {Level,"particles","입자"},
    {Extract,"gui","화면 만들기"}, {Frame,"render"}, {Render,"fog","안개"}, {Render,"prepareFeatures","정점 올리기"},
    {Render,"world","명령 적기와 나머지"}, {World,"postProcess","후처리와 손"}, {Post,"hand","손"},
    {Render,"gui","화면 그리기"}, {Render,"cachedGui","화면 그대로 그리기"}, {Frame,"present","내보내기"}, {Root,"unspecified"}
};

std::uint32_t sliceColor(int id) {
    std::uint32_t hash = 0;
    for (char c : std::string_view(sections[id].name)) hash = hash * 31 + std::uint32_t(c);
    return 0xff444444u + (hash & 0xaaaaaau);
}

} // namespace

struct DebugScreen::Pie {
    struct Link { int id; double before; };
    struct Slice { int id; double local, global; };
    std::vector<Link> links;
    std::array<double, Count> measured{}, total{};
    std::array<Slice, Count> slices{};
    int size = 0;
    std::array<CachedLine, 3 * Count + 6> labels;
    const Font* font = nullptr;

    void sample(double millis) {
        const auto& stages = profileStages();
        // PROFILE 지점은 그 코드를 처음 실행한 순간 등록된다.
        for (std::size_t i = links.size(); i < stages.size(); ++i) {
            const std::string_view name = stages[i]->name;
            int id = 1;
            while (id < Other && (!sections[id].stage || sections[id].stage != name)) ++id;
            links.push_back({id, millis == 0 ? stages[i]->wall : 0});
        }
        measured[Root] += millis;
        for (std::size_t i = 0; i < links.size(); ++i) {
            auto& link = links[i];
            const double now = stages[i]->wall;
            measured[link.id] += now < link.before ? now : now - link.before;
            link.before = now;
        }
        total.fill(0);
        for (int i = Other - 1; i > Root; --i) {
            total[i] = std::max(total[i], measured[i]);
            total[sections[i].parent] += total[i];
        }
        total[Root] = std::max(total[Root], measured[Root]);
    }

    void select(int node) {
        size = 0;
        if (total[node] <= 0) return;
        double children = 0;
        auto add = [&](int id, double time) {
            slices[size++] = {id, time * 100 / total[node], time * 100 / total[Root]};
        };
        for (int i = 1; i < Other; ++i) if (sections[i].parent == node && total[i] > 0) {
            children += total[i];
            add(i, total[i]);
        }
        if (float(total[node]) > float(children)) add(Other, float(total[node]) - float(children));
        std::sort(slices.begin(), slices.begin() + size, [](const Slice& a, const Slice& b) {
            return a.local == b.local ? std::string_view(sections[a.id].name) > sections[b.id].name : a.local > b.local;
        });
    }

    void geometry(Features& out, const Mat4& base) const {
        RenderType fan, side;
        fan.pipeline = "debug_triangle_fan", side.pipeline = "debug_quads";
        fan.vertexSize = side.vertexSize = 16;
        struct Vertex { Float3 p; std::uint32_t color; };
        static_assert(sizeof(Vertex) == 16);
        auto vertex = [&](Bytes& data, float x, float y, std::uint32_t color) {
            // 그림 속 그림의 기준점은 아래 가운데다.
            const Vertex v{base.point({x, y - 62, 0}), (color & 0xff00ff00u) | ((color & 255u) << 16) | ((color >> 16) & 255u)};
            const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
            data.insert(data.end(), p, p + sizeof v);
        };
        double offset = 0;
        for (int i = 0; i < size; ++i) {
            const auto& s = slices[i];
            const int steps = mth::floor(s.local / 4) + 1;
            const auto color = sliceColor(s.id), shade = 0xff000000u | ((color & 0xfefefeu) >> 1);
            auto& top = out.submit(Features::Solid, Features::Custom).vertices(fan);
            auto& edge = out.submit(Features::Solid, Features::Custom).vertices(side);
            vertex(top, 0, 0, color);
            float x0 = 0, y0 = 0;
            for (int j = steps; j >= 0; --j) {
                const float angle = float((offset + s.local * j / steps) * (kPi * 2) / 100);
                const float x = mth::sin(angle) * 105, y = mth::cos(angle) * 105 * .5f;
                vertex(top, x, y, color);
                if (j < steps && y0 + y >= 0) {
                    vertex(edge, x0, y0, shade), vertex(edge, x0, y0 + 10, shade);
                    vertex(edge, x, y + 10, shade), vertex(edge, x, y, shade);
                }
                x0 = x, y0 = y;
            }
            offset += s.local;
        }
    }
};

void DebugScreen::beginFrame(double seconds) {
    const auto now = std::int64_t(seconds * 1e9);
    const auto delta = frameNanos_ < 0 ? 0 : now - frameNanos_;
    frameNanos_ = now;
    if (delta > 0) logFrame(delta);
    if (!overlay_ || !profiler_) {
        if (pie_) pie_.reset();
    } else if (!pie_) {
        pie_ = std::make_shared<Pie>();
        pie_->sample(0);
    } else pie_->sample(double(delta) * 1e-6);
}

void DebugScreen::profilerKey(int digit) {
    if (!pie_ || !overlay_ || !profiler_) return;
    if (!digit) pieNode_ = sections[pieNode_].parent;
    else if (digit > 0 && digit <= pie_->size && pie_->slices[digit - 1].id != Other) pieNode_ = pie_->slices[digit - 1].id;
    pie_->select(pieNode_);
}

void DebugScreen::drawPie(GuiGraphics& g, int w, int bottom) {
    auto& p = *pie_;
    if (!p.total[Root]) return;
    p.select(pieNode_);
    const int right = w - 10, left = right - 260, list = bottom - 5 - p.size * 9, top = list - 129;
    const bool newFont = p.font != &g.font;
    p.font = &g.font;
    int used = 0;
    auto label = [&](std::string_view text) -> CachedLine& {
        auto& line = p.labels[used++];
        if (newFont || line.value != text) {
            line.value = text;
            line.text.resize(1);
            line.text.front().text.assign(text.begin(), text.end());
            line.width = g.font.width(line.text);
        }
        return line;
    };
    auto percent = [&](double value) -> CachedLine& {
        char buffer[32];
        auto end = std::to_chars(buffer, buffer + 31, value, std::chars_format::fixed, 2).ptr;
        *end++ = '%';
        return label({buffer, std::size_t(end - buffer)});
    };
    const auto& global = percent(p.total[pieNode_] * 100 / p.total[Root]);
    const int indent = label("[0] ").width;
    int path[Count], depth = 0;
    for (int i = pieNode_; i != Root; i = sections[i].parent) path[depth++] = i;
    path[depth++] = Root;
    char name[256];
    int count = 0;
    auto& line = p.labels.back();
    line.text.resize(1);
    auto& text = line.text.front().text;
    while (depth) {
        const int i = path[--depth];
        const int n = std::snprintf(name + count, sizeof name - std::size_t(count), "%s%s", i ? "." : pieNode_ ? "[0] " : "", sections[i].name);
        text.assign(name, name + count + n);
        if (count && g.font.width(line.text) > 255 - global.width - (used > 2 ? indent + 10 : 0)) {
            label({name, std::size_t(count)});
            std::memmove(name, name + count, std::size_t(n));
            count = 0;
        }
        count += n;
    }
    label({name, std::size_t(count)});
    const int first = top - (used - 3) * 9;
    g.fill(left - 5, first - 5, right + 5, bottom, 0x90505050);
    g.picture({left, top + 10, 260, 114}, 1, [&p](Features& out, const Mat4& base) { p.geometry(out, base); });
    for (int i = 2; i < used; ++i) g.text(p.labels[i].text, left + (i == 2 ? 0 : 10 + indent), first + (i - 2) * 9, 0xffffffff);
    g.text(global.text, right - global.width, first, 0xffffffff);
    for (int i = 0; i < p.size; ++i) {
        const auto& slice = p.slices[i];
        const auto color = sliceColor(slice.id);
        const int y = list + 9 * i;
        char row[64];
        if (slice.id == Other) std::snprintf(row, sizeof row, "[?] unspecified");
        else std::snprintf(row, sizeof row, "[%d] %s", i + 1, sections[slice.id].name);
        g.text(label(row).text, left, y, color);
        const auto& a = percent(slice.local);
        const auto& b = percent(slice.global);
        g.text(a.text, right - 50 - a.width, y, color);
        g.text(b.text, right - b.width, y, color);
    }
}
} // namespace mc
