#include "environment.h"
#include "version.h"

#include <algorithm>

namespace mc {
namespace {

Float4 mix(float t, const Float4& a, const Float4& b) {
    Float4 o;
    for (std::size_t i = 0; i < 4; i++) o[i] = mth::lerp(t, a[i], b[i]);
    return o;
}

Float4 fromArgb(std::uint32_t c) { return {float(c >> 16 & 255) / 255.0f, float(c >> 8 & 255) / 255.0f, float(c & 255) / 255.0f, float(c >> 24) / 255.0f}; }
float channel(float v) { return float(mth::floor(v * 255.0f)) / 255.0f; }  // 8비트로 내렸다가 올린 값 (ARGB.colorFromFloat)

const char* const kMoonPhases[] = {"full_moon", "waning_gibbous", "third_quarter", "waning_crescent", "new_moon", "waxing_crescent", "first_quarter", "waxing_gibbous"};

}  // namespace

void Clocks::advance(std::int64_t now) {
    const std::int64_t delta = now - last;
    last = gameTime = now;
    for (auto& [id, c] : clocks) {
        const double partial = c.partial + double(delta) * c.rate;
        const auto full = std::int64_t(std::floor(partial));
        c.partial = float(partial - double(full));
        c.total += full;
    }
}

void Clocks::setTime(Reader r) {
    advance(r.i64());
    for (int n = r.varint(); n-- > 0;) {
        const int id = r.varint();
        std::uint64_t total = 0;
        for (int shift = 0;; shift += 7) {  // VarLong
            const std::uint8_t b = r.u8();
            total |= std::uint64_t(b & 127) << shift;
            if (!(b & 128)) break;
        }
        const float partial = r.f32(), rate = r.f32();
        clocks[id] = {std::int64_t(total), partial, rate};
    }
}

std::int64_t Clocks::total(int id) const { return clocks[id].total; }

const std::map<std::string, Environment::Attribute>& Environment::table() {
    constexpr float kAny = 3.4e38f;
    static const std::map<std::string, Attribute> t = {
        {"visual/fog_color", {Kind::Rgb, fromArgb(0xFF000000), -kAny, kAny, true}},
        {"visual/fog_start_distance", {Kind::Float, {0}, -kAny, kAny, true}},
        {"visual/fog_end_distance", {Kind::Float, {1024}, 0, kAny, true}},
        {"visual/sky_fog_end_distance", {Kind::Float, {512}, 0, kAny, true}},
        {"visual/cloud_fog_end_distance", {Kind::Float, {2048}, 0, kAny, true}},
        {"visual/water_fog_color", {Kind::Rgb, fromArgb(std::uint32_t(-16448205)), -kAny, kAny, true}},
        {"visual/water_fog_start_distance", {Kind::Float, {-8}, -kAny, kAny, true}},
        {"visual/water_fog_end_distance", {Kind::Float, {96}, 0, kAny, true}},
        {"visual/sky_color", {Kind::Rgb, fromArgb(0xFF000000), -kAny, kAny, true}},
        {"visual/sunrise_sunset_color", {Kind::Argb, {}, -kAny, kAny, true}},
        {"visual/cloud_color", {Kind::Argb, {}, -kAny, kAny, true}},
        {"visual/cloud_height", {Kind::Float, {192.33f}, -kAny, kAny, true}},
        {"visual/sun_angle", {Kind::Angle, {}, -kAny, kAny, true}},
        {"visual/moon_angle", {Kind::Angle, {}, -kAny, kAny, true}},
        {"visual/star_angle", {Kind::Angle, {}, -kAny, kAny, true}},
        {"visual/moon_phase", {Kind::MoonPhase, {}, -kAny, kAny, false}},
        {"visual/star_brightness", {Kind::Float, {}, 0, 1, true}},
        {"gameplay/sky_light_level", {Kind::Float, {15}, 0, 15, false}},
        {"visual/block_light_tint", {Kind::Rgb, fromArgb(std::uint32_t(-10100)), -kAny, kAny, true}},
        {"visual/sky_light_color", {Kind::Rgb, fromArgb(0xFFFFFFFF), -kAny, kAny, true}},
        {"visual/sky_light_factor", {Kind::Float, {1}, 0, 1, true}},
        {"visual/night_vision_color", {Kind::Rgb, fromArgb(std::uint32_t(-6710887)), -kAny, kAny, true}},
        {"visual/ambient_light_color", {Kind::Rgb, fromArgb(std::uint32_t(-16777216)), -kAny, kAny, true}},
#if MC >= 260400
        {"visual/has_sky_occluder", {Kind::Flag, {}, -kAny, kAny, false}},
#endif
    };
    return t;
}

Float4 Environment::parse(Kind kind, Op op, const Nbt& v) {
    if (op == Op::BlendToGray) return {float(v.number("brightness")), float(v.number("factor"))};
    if (kind == Kind::MoonPhase) {
        const auto at = std::find(std::begin(kMoonPhases), std::end(kMoonPhases), v.text);
        return {float(at == std::end(kMoonPhases) ? 0 : at - std::begin(kMoonPhases))};
    }
    if (kind == Kind::Flag) return {float(v.number() != 0)};
    if (kind == Kind::Float || kind == Kind::Angle) {
        if (op != Op::AlphaBlend) return {float(v.number())};
        return v.isNumber() ? Float4{float(v.number()), 1} : Float4{float(v.number("value")), float(v.number("alpha", 1))};
    }
    // 색: "#rrggbb", "#aarrggbb" 또는 숫자. 섞기의 인자는 바탕이 RGB 라도 투명도를 가진다
    std::uint32_t c = std::uint32_t(v.integer);
    if (v.type == Nbt::String) c = std::uint32_t(std::stoul(v.text.substr(1), nullptr, 16)) | (v.text.size() <= 7 ? 0xFF000000u : 0u);
    if (kind == Kind::Rgb && op != Op::AlphaBlend) c |= 0xFF000000u;
    return fromArgb(c);
}

Environment::Modifier Environment::parseEntry(Kind kind, const Nbt& v) {
    static const std::map<std::string, Op> ops = {{"override", Op::Override}, {"alpha_blend", Op::AlphaBlend}, {"add", Op::Add}, {"subtract", Op::Subtract},
        {"multiply", Op::Multiply}, {"blend_to_gray", Op::BlendToGray}, {"minimum", Op::Minimum}, {"maximum", Op::Maximum},
        {"and", Op::And}, {"nand", Op::Nand}, {"or", Op::Or}, {"nor", Op::Nor}, {"xor", Op::Xor}, {"xnor", Op::Xnor}};
    const Nbt* argument = v.find("argument");
    if (!argument) return {Op::Override, parse(kind, Op::Override, v)};
    const Op op = ops.at(v.string("modifier", "override"));
    return {op, parse(kind, op, *argument)};
}

Float4 Environment::apply(Kind kind, Op op, const Float4& s, const Float4& a) {
    if (op == Op::Override) return a;
    if (kind == Kind::Flag) {  // BooleanModifier
        const bool x = s[0] != 0, y = a[0] != 0;
        return {float(op == Op::And ? x && y : op == Op::Nand ? !(x && y) : op == Op::Or ? x || y : op == Op::Nor ? !(x || y) : op == Op::Xor ? x != y : x == y)};
    }
    if (kind == Kind::Float || kind == Kind::Angle) {
        switch (op) {
            case Op::AlphaBlend: return {mth::lerp(a[1], s[0], a[0])};
            case Op::Add: return {s[0] + a[0]};
            case Op::Subtract: return {s[0] - a[0]};
            case Op::Multiply: return {s[0] * a[0]};
            case Op::Minimum: return {std::min(s[0], a[0])};
            default: return {std::max(s[0], a[0])};
        }
    }
    Float4 o = s;
    switch (op) {
        case Op::Add: for (std::size_t i = 0; i < 3; i++) o[i] = std::min(s[i] + a[i], 1.0f); break;
        case Op::Subtract: for (std::size_t i = 0; i < 3; i++) o[i] = std::max(s[i] - a[i], 0.0f); break;
        case Op::Multiply: for (std::size_t i = 0; i < (kind == Kind::Argb ? 4u : 3u); i++) o[i] = s[i] * a[i]; break;
        case Op::BlendToGray: {
            const float grey = std::clamp((s[0] * 0.3f + s[1] * 0.59f + s[2] * 0.11f) * a[0], 0.0f, 1.0f);
            for (std::size_t i = 0; i < 3; i++) o[i] = mth::lerp(a[1], s[i], grey);
            break;
        }
        case Op::AlphaBlend:
            if (kind == Kind::Rgb) {
                for (std::size_t i = 0; i < 3; i++) o[i] = mth::lerp(a[3], s[i], a[i]);
            } else if (a[3] == 1) {
                o = a;
            } else if (a[3] != 0) {
                o[3] = a[3] + s[3] * (1 - a[3]);
                for (std::size_t i = 0; i < 3; i++) o[i] = (a[i] * a[3] + s[i] * (o[3] - a[3])) / o[3];
            }
            break;
        default: break;
    }
    return o;
}

Environment::Environment(const Registries& reg, int dimensionType, bool weatherHere, const Clocks& c, const Weather& w, const ViewTweaks& shown) : clocks(c), weather(w), tweaks(shown), canHaveWeather(weatherHere) {
    auto readMap = [](const Nbt* attributes) {
        std::map<std::string, Modifier> out;
        if (attributes)
            for (const auto& [id, v] : attributes->fields) {
                const std::string name = splitId(id).second;
                if (const auto a = table().find(name); a != table().end()) out[name] = parseEntry(a->second.kind, v);
            }
        return out;
    };
    const Nbt* type = reg.value("minecraft:dimension_type", dimensionType);
    if (!type) throw ProtocolError("모르는 차원 종류");
    dimension = readMap(type->find("attributes"));
    for (int i = 0; i < reg.size("minecraft:worldgen/biome"); i++) biomes.push_back(readMap(reg.value("minecraft:worldgen/biome", i)->find("attributes")));

    const std::string kTimeline = "minecraft:timeline";
    std::vector<int> ids;
    if (const Nbt* t = type->find("timelines")) {
        std::vector<std::string> names;
        if (t->type == Nbt::String) names.push_back(t->text);
        for (const Nbt& e : t->list) names.push_back(e.text);
        for (const std::string& n : names) {
            if (!n.empty() && n[0] == '#') {
                if (const auto* tagged = reg.tag(kTimeline, n.substr(1))) ids.insert(ids.end(), tagged->begin(), tagged->end());
            } else if (const int id = reg.id(kTimeline, n); id >= 0) {
                ids.push_back(id);
            }
        }
    }
    const auto need = [](const Nbt* n) -> const Nbt& { if (!n) throw ProtocolError("시간표가 이상함"); return *n; };
    for (const int id : ids) {
        const Nbt* line = reg.value(kTimeline, id);
        const Nbt* tracks = line ? line->find("tracks") : nullptr;
        if (!tracks) continue;
        for (const auto& [attribute, t] : tracks->fields) {
            const std::string name = splitId(attribute).second;
            const auto a = table().find(name);
            if (a == table().end()) continue;
            Track track;
            Nbt wrapped = t;  // 수정자만 빌려 읽는다
            wrapped.fields.emplace_back("argument", Nbt{});
            track.op = t.find("modifier") ? parseEntry(a->second.kind == Kind::MoonPhase ? Kind::Float : a->second.kind, wrapped).op : Op::Override;
            for (const Nbt& f : need(t.find("keyframes")).list) track.frames.emplace_back(f.i32("ticks"), parse(a->second.kind, track.op, need(f.find("value"))));
            if (track.frames.empty()) throw ProtocolError("키프레임이 없는 시간표");
            if (const Nbt* ease = t.find("ease")) {
                if (const Nbt* b = ease->find("cubic_bezier")) {
                    if (b->list.size() != 4) throw ProtocolError("곡선의 수가 넷이 아님");
                    track.curved = true;
                    for (std::size_t i = 0; i < 4; i++) track.bezier[i] = float(b->list[i].number());
                } else {
                    track.constant = ease->text == "constant";
                    // ponytail: 바닐라 시간표에는 linear, constant, cubic_bezier 만 나온다. 데이터팩이 다른 이징을 쓰면 직선으로 보인다 → EasingType 표를 옮기면 됨
                }
            }
            track.period = line->i32("period_ticks");
            track.clock = reg.id("minecraft:world_clock", line->string("clock"));
            timelines[name].push_back(std::move(track));
        }
    }
}

static float bezier(const Float4& c, float x) {
    struct Curve {
        float a, b, c;
        float at(float t) const { return ((a * t + b) * t + c) * t; }
        float slope(float t) const { return (3 * a * t + 2 * b) * t + c; }
    };
    auto curve = [](float v1, float v2) { return Curve{3 * v1 - 3 * v2 + 1, -6 * v1 + 3 * v2, 3 * v1}; };
    const Curve cx = curve(c[0], c[2]), cy = curve(c[1], c[3]);
    float t = x;
    for (int i = 0; i < 4; i++) {
        const float error = cx.at(t) - x;
        if (std::fabs(error) < 1e-5f) return cy.at(t);
        const float slope = cx.slope(t);
        if (slope < 1e-5f) break;
        t -= std::clamp(error / slope, -0.25f, 0.25f);
    }
    float t0 = 0, t1 = 1;
    for (; t0 < t1; t = (t1 + t0) / 2) {
        const float error = cx.at(t) - x;
        if (std::fabs(error) < 1e-5f) break;
        (error < 0 ? t0 : t1) = t;
    }
    return cy.at(t);
}

Float4 Environment::sample(const Track& k, Kind kind, std::int64_t ticks) {
    const auto& f = k.frames;
    if (f.size() == 1) return f[0].second;
    const std::int64_t now = k.period ? ((ticks % k.period) + k.period) % k.period : ticks;
    std::pair<std::int64_t, Float4> from = f.front(), to = f.back();
    if (k.period && now < f.front().first) {
        from = {f.back().first - k.period, f.back().second}, to = f.front();
    } else if (k.period && now >= f.back().first) {
        from = f.back(), to = {f.front().first + k.period, f.front().second};
    } else {
        for (std::size_t i = 0; i + 1 < f.size(); i++) {
            from = f[i], to = f[i + 1];
            if (now < f[i + 1].first) break;
        }
    }
    if (now <= from.first) return from.second;
    if (now >= to.first) return to.second;
    float a = float(now - from.first) / float(to.first - from.first);
    a = k.constant ? 0 : k.curved ? bezier(k.bezier, a) : a;
    if (kind == Kind::MoonPhase || kind == Kind::Flag) return a >= 1 ? to.second : from.second;
    return mix(a, from.second, to.second);
}

Float4 Environment::compute(const std::string& name, const Attribute& a) const {
    Float4 v = a.value;
    if (const auto d = dimension.find(name); d != dimension.end()) v = apply(a.kind, d->second.op, v, d->second.argument);
    if (!biomeWeights.empty()) {
        auto ofBiome = [&](int id) {
            const auto& map = biomes[std::size_t(id)];
            const auto m = map.find(name);
            return m == map.end() ? v : apply(a.kind, m->second.op, v, m->second.argument);
        };
        if (!a.spatial) {
            v = ofBiome(a.kind == Kind::Flag ? here : biomeWeights.front().first);  // ponytail: 공간 보간을 안 하는 것은 달 모양과 하늘 가리개뿐이다. 달 모양은 바이옴이 정하지 않는다
        } else {
            Float4 result = ofBiome(biomeWeights.front().first);
            double sum = biomeWeights.front().second;
            for (std::size_t i = 1; i < biomeWeights.size(); i++) {
                sum += biomeWeights[i].second;
                result = mix(float(biomeWeights[i].second / sum), result, ofBiome(biomeWeights[i].first));
            }
            v = result;
        }
    }
    if (const auto t = timelines.find(name); t != timelines.end())
        for (const Track& k : t->second) v = apply(a.kind, k.op, v, sample(k, a.kind, clocks.seen(k.clock, tweaks)));

    if (canHaveWeather) {  // WeatherAttributes
        static const Float4 night{channel(0.48f), channel(0.48f), 1, 0};
        auto withAlpha = [](Float4 c, float alpha) { return c[3] = channel(alpha), c; };
        auto rule = [&](bool thunder) -> std::optional<Modifier> {
            const float alpha = thunder ? 0.52734375f : 0.3125f;
            const Float4 dim = thunder ? Float4{channel(0.25f), channel(0.25f), channel(0.3f), 1} : Float4{channel(0.5f), channel(0.5f), channel(0.6f), 1};
            if (name == "visual/sky_color") return Modifier{Op::BlendToGray, thunder ? Float4{0.24f, 0.94f} : Float4{0.6f, 0.75f}};
            if (name == "visual/fog_color" || name == "visual/sunrise_sunset_color") return Modifier{Op::Multiply, dim};
            if (name == "visual/cloud_color") return Modifier{Op::BlendToGray, thunder ? Float4{0.095f, 0.94f} : Float4{0.24f, 0.5f}};
            if (name == "visual/sky_light_color") return Modifier{Op::AlphaBlend, withAlpha(night, alpha)};
            if (name == "visual/sky_light_factor") return Modifier{Op::AlphaBlend, {0.24f, alpha}};
            if (name == "visual/star_brightness") return Modifier{Op::Override, {}};
            if (name == "gameplay/sky_light_level") return Modifier{Op::AlphaBlend, {4, alpha}};
            return std::nullopt;
        };
        const Weather sky = weather.seen(tweaks);
        const float thunder = sky.thunderLevel(), rain = sky.rainLevel() - thunder;
        if (const auto m = rule(false); m && rain > 0) v = mix(rain, v, apply(a.kind, m->op, v, m->argument));
        if (const auto m = rule(true); m && thunder > 0) v = mix(thunder, v, apply(a.kind, m->op, v, m->argument));
    }
    if (a.kind == Kind::Float) v[0] = std::clamp(v[0], a.min, a.max);
    return v;
}

void Environment::tick(double x, double y, double z, const BiomeAt& biomeAt, int standing) {
    here = standing;
    for (auto it = probes.begin(); it != probes.end();) {
        if (!it->second.fresh) {
            it = probes.erase(it);  // 지난 틱에 아무도 안 쓴 값은 이어서 보간하지 않는다
            continue;
        }
        it->second.last = it->second.now;
        it->second.fresh = false;
        ++it;
    }
    biomeWeights.clear();
    // GaussianSampler
    constexpr double kernel[] = {0, 1, 4, 6, 4, 1, 0};
    const double px = x * 0.25 - 0.5, py = y * 0.25 - 0.5, pz = z * 0.25 - 0.5;
    const int ix = mth::floor(px), iy = mth::floor(py), iz = mth::floor(pz);
    for (int k = 0; k < 6; k++) {
        const double wz = mth::lerp(pz - iz, kernel[k + 1], kernel[k]);
        for (int i = 0; i < 6; i++) {
            const double wx = mth::lerp(px - ix, kernel[i + 1], kernel[i]);
            for (int j = 0; j < 6; j++) {
                const double w = wx * mth::lerp(py - iy, kernel[j + 1], kernel[j]) * wz;
                const int biome = biomeAt(ix - 2 + i, iy - 2 + j, iz - 2 + k);
                const auto known = std::find_if(biomeWeights.begin(), biomeWeights.end(), [&](const auto& b) { return b.first == biome; });
                if (known == biomeWeights.end()) biomeWeights.emplace_back(biome, w);
                else known->second += w;
            }
        }
    }
}

Float4 Environment::get(const std::string& name, float partial) {
    const Attribute& a = table().at(name);
    const auto [it, created] = probes.try_emplace(name);
    Probe& p = it->second;
    if (!p.fresh) {
        p.now = compute(name, a);
        p.fresh = true;
        if (created) p.last = p.now;
    }
    if (a.kind == Kind::MoonPhase || a.kind == Kind::Flag) return partial >= 1 ? p.now : p.last;
    if (a.kind == Kind::Angle) {
        const float delta = mth::wrapDegrees(p.now[0] - p.last[0]);
        return {std::fabs(delta) >= 90 ? p.now[0] : p.last[0] + partial * delta};
    }
    return mix(partial, p.last, p.now);
}

}  // namespace mc
