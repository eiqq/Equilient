#include "debug_screen.h"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace mc {
namespace {

struct Decimal { double number; int digits; };
struct Padded { std::int64_t number; int width; char pad = '0'; };

// 줄마다 지난 프레임의 저장소를 그대로 쓴다.
struct Line {
    std::string& s;
    Line& operator<<(std::string_view str) { s.append(str); return *this; }
    Line& operator<<(Padded p) {
        char data[24];
        auto end = std::to_chars(data, data + sizeof(data), p.number).ptr;
        int extra = p.width - int(end - data);
        const char* begin = data;
        if (extra > 0) {
            if (p.number < 0 && p.pad == '0') s += *begin++;
            s.append(std::size_t(extra), p.pad);
        }
        s.append(begin, std::size_t(end - begin));
        return *this;
    }
    Line& operator<<(std::int64_t n) { return *this << Padded{n, 0}; }
    Line& operator<<(Decimal d) {
        // Formatter는 이진수에서 바로 짝수 쪽으로 반올림하지 않고 최단 십진 표현에서 5를 올린다.
        if (std::isnan(d.number)) return *this << "NaN";
        if (std::signbit(d.number)) s += '-';
        if (std::isinf(d.number)) return *this << "Infinity";
        char buf[352];
        char* start = buf + 1;
        char* end = std::to_chars(start, buf + sizeof(buf), std::abs(d.number), std::chars_format::fixed).ptr;
        char* dot = std::find(start, end, '.');
        if (dot == end && d.digits) *end++ = '.';
        char* stop = dot + (d.digits ? 1 + d.digits : 0);
        while (end < stop) *end++ = '0';
        char* next = stop + (d.digits ? 0 : 1);
        if (next < end && *next >= '5') {
            char* i = stop;
            bool carry = true;
            while (i > start) {
                if (*--i == '.') continue;
                if (*i != '9') { ++*i; carry = false; break; }
                *i = '0';
            }
            if (carry) *--start = '1';
        }
        s.append(start, std::size_t(stop - start));
        return *this;
    }
};

struct Column {
    std::vector<std::string>& rows;
    std::size_t used = 0;
    Line add() {
        if (used == rows.size()) rows.emplace_back();
        auto& row = rows[used++];
        row.clear();
        return {row};
    }
    void gap() { if (used && !rows[used - 1].empty()) add(); }
};

const Options& settings(const Options* options) {
    if (options) return *options;
    static const Options defaults;
    return defaults;
}

std::string_view filtering(const Language* lang, int method) {
    static const std::string keys[]{"options.textureFiltering.none","options.textureFiltering.rgss","options.textureFiltering.anisotropic"};
    static constexpr const char* names[]{"None", "RGSS", "Anisotropic"};
    int i = std::clamp(method, 0, 2);
    if (!lang) return names[i];
    auto it = lang->entries.find(keys[i]);
    return it == lang->entries.end() ? keys[i] : it->second;
}

using Input = DebugScreen::Input;
constexpr std::int64_t mib = 1024 * 1024;
void memory(Column& dst, const Input& in, bool detailed, bool normal) {
    auto detail = [&](const Input::Memory& m, const char* kind) {
        dst.add() << "Memory (" << kind << "): i=" << Padded{m.init / mib, 3} << "MiB u=" << Padded{m.used / mib, 3}
                  << "MiB c=" << Padded{m.committed / mib, 3} << "MiB m=" << Padded{m.max / mib, 3} << "MiB";
    };
    if (detailed) {
        detail(in.heap, "heap");
        detail(in.nonHeap, "non-heap");
    }
    if (normal) {
        const auto& m = in.heap;
        auto percent = [&](std::int64_t n) { return Padded{m.max > 0 ? n * 100 / m.max : 0, 2, ' '}; };
        dst.add() << "Mem: " << percent(m.used) << "% " << Padded{m.used / mib, 3} << "/" << Padded{m.max / mib, 3} << "MiB";
        dst.add() << "Allocation rate: " << Padded{in.allocationRate / mib, 3} << "MiB/s";
        dst.add() << "Allocated: " << percent(m.committed) << "% " << Padded{m.committed / mib, 3} << "MiB";
    }
    dst.gap();
}

void target(Column& out, const Input::Target& t, bool state, bool tags, const char* kind) {
    if (t.id.empty()) return;
    if (state) {
        if (kind) out.add() << "§nTargeted " << kind << ": " << t.x << ", " << t.y << ", " << t.z;
        else out.add() << "§nTargeted Entity";
        out.add() << t.id;
        if (kind) for (const auto& [key, value] : t.properties) {
            out.add() << key << ": " << (value == "true" ? "§a" : value == "false" ? "§c" : "") << value;
        }
    }
    if (tags) for (const auto& tag : t.tags) out.add() << "#" << tag;
    out.gap();
}

void position(Column& out, const Input& in, bool xyz, bool section, bool speed) {
    int x = mth::floor(in.x), y = mth::floor(in.y), z = mth::floor(in.z);
    if (xyz) {
        int cx = x >> 4, cz = z >> 4;
        static constexpr const char* faces[]{"south (Towards positive Z)", "west (Towards negative X)",
                                              "north (Towards negative Z)", "east (Towards positive X)"};
        int dir = mth::floor(in.yaw / 90.0 + 0.5) & 3;
        out.add() << "XYZ: " << Decimal{in.x, 3} << " / " << Decimal{in.y, 5} << " / " << Decimal{in.z, 3};
        out.add() << "Block: " << x << " " << y << " " << z;
        out.add() << "Chunk: " << cx << " " << (y >> 4) << " " << cz << " [" << (cx & 31) << " " << (cz & 31)
                  << " in r." << (cx >> 5) << "." << (cz >> 5) << ".mca]";
        out.add() << "Facing: " << faces[dir] << " (" << Decimal{mth::wrapDegrees(in.yaw), 1} << " / "
                  << Decimal{mth::wrapDegrees(in.pitch), 1} << ")";
        out.add() << in.dimension << " FC: 0";
    }
    if (section) out.add() << "Section-relative: " << Padded{x & 15, 2} << " " << Padded{y & 15, 2} << " " << Padded{z & 15, 2};
    if (speed) out.add() << "Speed: " << Decimal{in.speed, 3} << " blocks/tick";
    out.gap();
}

void systemStats(Column& out, const Input& in) {
    int w = in.windowWidth ? in.windowWidth : in.pixelWidth, h = in.windowHeight ? in.windowHeight : in.pixelHeight;
    out.add() << "Java: " << in.javaVersion;
    out.add() << "CPU: " << in.cpu;
    out.add() << "Display: " << in.pixelWidth << "x" << in.pixelHeight << " (" << in.vendor << ")";
    out.add() << "Window: " << w << "x" << h << " (" << Decimal{in.pixelDensity, 2} << "x pixel density)";
    auto gpu = out.add();
    gpu << in.gpu;
    if (!in.gpuType.empty()) gpu << " (" << in.gpuType << ")";
    out.add() << in.backend << " " << std::string_view(in.driver).substr(0, in.driver.find_first_of("\r\n"));
    out.add();
}

}  // namespace

namespace debug_format {
void appendTenths(std::string& out, double value) { Line{out} << Decimal{value, 1}; }
}

// 도움말에 적을 키의 이름
void DebugScreen::nameKeys(const Options& options, const Language* lang) {
    const auto& keys = options.keys;
    static const int ids[]{keys.find("key.debug.modifier"), keys.find("key.debug.profilingChart"), keys.find("key.debug.fpsCharts"),
                           keys.find("key.debug.networkCharts"), keys.find("key.debug.lightmapTexture"), keys.find("key.debug.debugOptions")};
    static const char* fallback[]{"F3","1","2","3","4","F6"};
    for (int i = 0; i < 6; ++i) {
        int code = keys[ids[i]].key;
        if (lastLanguage_ == lang && lastKeys_[i] == code && !keyLabels_[i].empty()) continue;
        lastKeys_[i] = code;
        if (lang) {
            std::u16string caption;
            for (const auto& part : flatten(keys.display(ids[i], *lang), *lang)) caption += part.text;
            keyLabels_[i] = widgets::utf8(caption);
        } else keyLabels_[i] = code == keys[ids[i]].defaultKey ? fallback[i] : KeyBinds::name(code);
    }
    lastLanguage_ = lang;
}

#if MC >= 260400
namespace {

struct Fact {  // DebugFact
    std::string& s;
    template<class T> Fact& value(T v) { s += '\1'; Line{s} << v; s += '\2'; return *this; }
    Fact& text(std::string_view t) { s += t; return *this; }
    Fact& mark(char color, std::string_view t) { s += color; s += t; s += '\2'; return *this; }
};
// DebugGroups 의 제목, 끝에 두르는 색(-1 이면 없음), 먼저 서려는 쪽(-1 이면 짧은 쪽)
struct Look { const char* title; std::int64_t accent; int side; };
constexpr Look looks[]{{"", -1, 0}, {"", -1, 1}, {"Position", 0xffffff, 0}, {"Performance Impactors", 0x00ff00, 1}, {"Memory", 0xff9b00, 1}, {"System Specs", 0xff0000, 1},
    {"Light", 0xffff00, -1}, {"Looking At Block", 0xcc00ff, -1}, {"Looking At Fluid", 0xffcc00, -1}, {"Looking At Entity", 0x00ffcc, -1},
    {"Chunk Rendering", 0xf0b0a0, -1}, {"Heightmap", 0x00aaff, -1}, {"", -1, -1}, {"Help", -1, -1}};
constexpr int kLightmap = 64, kSection = 3, kStep = 5;  // DebugEntryLightmapTexture, DebugEntryChunkSectionStatus

StyledText factText(const std::string& s) {
    std::vector<TextPart> parts(1);
    for (std::size_t i = 0, from = 0; i <= s.size(); ++i) {
        if (i < s.size() && (s[i] < 1 || s[i] > 4)) continue;
        if (i > from) parts.back().text = utf16(std::string_view(s).substr(from, i - from));
        if (i == s.size()) break;
        from = i + 1;
        if (!parts.back().text.empty()) parts.emplace_back();
        parts.back().style = {};
        if (s[i] != 2) parts.back().style.color = s[i] == 1 ? 0xffffffu : s[i] == 3 ? 0x00ff00u : 0xff0000u;
    }
    if (parts.back().text.empty()) parts.pop_back();
    return visualOrder(parts);
}

}  // namespace

// 켠 항목들을 이름의 차례로 (DebugEntry*.display)
void DebugScreen::gather(const Input& in, const Language* lang) {
    for (Group& g : groups_) g.facts.clear(), g.lines.clear(), g.lightmap = g.sections = false;
    order_.clear();
    const auto group = [&](Kind k) -> Group& {
        if (std::find(order_.begin(), order_.end(), k) == order_.end()) order_.push_back(k);
        return groups_[int(k)];
    };
    const auto fact = [&](Kind k, std::string name) { return Fact{group(k).facts.emplace_back(std::move(name), std::string()).second}; };
    const auto priority = [&](std::string line) {
        auto &a = groups_[int(Kind::TopLeft)].lines, &b = groups_[int(Kind::TopRight)].lines;
        (a.size() > b.size() ? b : a).push_back(std::move(line));
    };
    const bool world = in.level && in.camera;
    if (enabled(Id::Biome) && world && !in.biome.empty()) fact(Kind::Position, "Biome").value(in.biome);
    if (enabled(Id::ChunkRenderStats) && in.level && in.totalSections >= 0) {
        fact(Kind::Rendering, "Chunk Sections").value(in.renderedSections).text(" / ").value(in.totalSections);
        if (!in.smartCull) fact(Kind::Rendering, "Culling").value("off");
        fact(Kind::Rendering, "View Distance").value(in.viewDistance);
        if (in.queueSize >= 0) fact(Kind::Rendering, "Queued").value(in.queueSize), fact(Kind::Rendering, "Avail Buffers").value(in.freeBuffers);
    }
    if (enabled(Id::ChunkSectionStatus) && in.level && !in.sections.empty()) group(Kind::Rendering).sections = true;
    if (enabled(Id::ChunkSourceStats) && in.level) {
        fact(Kind::Impactors, "Client Chunks").value(in.loadedChunks).text(" loaded (").value(in.chunkCapacity).text(" max)");
        fact(Kind::Impactors, "Client Entities").value(in.entities).text(" in ").value(in.entitySections).text(" sections (").value(in.tickingChunks).text(" ticking chunks)");
    }
    if (enabled(Id::DayCount) && in.level && in.day) fact(Kind::Misc, "Day").value(*in.day);
    if (enabled(Id::DetailedMemory)) for (const auto& [name, m] : {std::pair{"Heap", &in.heap}, {"Non-heap", &in.nonHeap}})
        fact(Kind::Memory, name).text("i=").value(Padded{m->init / mib, 3}).text("MiB u=").value(Padded{m->used / mib, 3})
            .text("MiB c=").value(Padded{m->committed / mib, 3}).text("MiB m=").value(Padded{m->max / mib, 3}).text("MiB");
    if (enabled(Id::EntityRenderStats) && in.level) {
        fact(Kind::Misc, "Entities").value(in.renderedEntities).text(" / ").value(in.entities);
        fact(Kind::Misc, "Simulation Distance").value(in.simulationDistance);
    }
    if (enabled(Id::Fps)) {
        std::string line;
        Line out{line};
        out << in.fps << " fps T: ";
        if (in.fpsLimit == 260) out << "inf";
        else out << in.fpsLimit;
        if (!in.presentMode.empty()) out << " (" << in.presentMode << ")";
        out << " @" << in.refreshRate << "Hz";
        priority(std::move(line));
    }
    if (enabled(Id::GameVersion)) priority("Minecraft " + in.version + " (" + in.launchedVersion + "/" + in.clientBrand + ")");
    if (enabled(Id::GpuUtilization)) {
        if (in.gpuUtilization > 100) fact(Kind::Misc, "GPU Utilization").mark('\4', "100%");
        else fact(Kind::Misc, "GPU Utilization").value(std::int64_t(std::floor(in.gpuUtilization + .5))).text("%");
    }
    if (enabled(Id::Heightmap) && world && in.chunk) {  // 서버에만 있는 것은 이름만 나온다
        fact(Kind::Heights, "(WG) Surface");
        fact(Kind::Heights, "Surface").value(in.surfaceHeight);
        fact(Kind::Heights, "(WG) Ocean Floor");
        fact(Kind::Heights, "Ocean Floor");
        fact(Kind::Heights, "Motion").value(in.motionHeight);
        fact(Kind::Heights, "Motion (w/o Leaves)").value(in.motionNoLeavesHeight);
    }
    if (enabled(Id::LightLevels) && world) fact(Kind::Misc, "Light").value(in.rawLight).text(" (").value(in.skyLight).text(" sky, ").value(in.blockLight).text(" block)");
    if (enabled(Id::LightmapTexture) && in.level) group(Kind::Light).lightmap = true;
    const auto state = [&](Kind k, const Input::Target& t) {
        if (t.id.empty()) return;
        fact(k, "Coordinates").value(t.x).text(", ").value(t.y).text(", ").value(t.z);
        fact(k, "Type").value(t.id);
        for (const auto& [name, value] : t.properties) {
            Fact f = fact(k, name);
            if (value == "true" || value == "false") f.mark(value == "true" ? '\3' : '\4', value);
            else f.value(value);
        }
    };
    const auto tags = [&](Kind k, const Input::Target& t) {
        if (!t.id.empty()) for (const auto& tag : t.tags) group(k).lines.push_back("#" + tag);
    };
    if (enabled(Id::LookingAtBlockState) && world) state(Kind::Block, in.block);
    if (enabled(Id::LookingAtBlockTags) && world) tags(Kind::Block, in.block);
    if (enabled(Id::LookingAtEntity) && !in.entity.id.empty()) {
        const Double3& p = in.entity.at;
        fact(Kind::Entity, "Coordinates").value(Decimal{p[0], 2}).text(", ").value(Decimal{p[1], 2}).text(", ").value(Decimal{p[2], 2});
        fact(Kind::Entity, "Type").value(in.entity.id);
    }
    if (enabled(Id::LookingAtEntityTags)) tags(Kind::Entity, in.entity);
    if (enabled(Id::LookingAtFluidState) && world) state(Kind::Fluid, in.fluid);
    if (enabled(Id::LookingAtFluidTags) && world) tags(Kind::Fluid, in.fluid);
    if (enabled(Id::Memory)) {
        const auto& m = in.heap;
        const auto percent = [&](std::int64_t n) { return Padded{m.max > 0 ? n * 100 / m.max : 0, 2, ' '}; };
        fact(Kind::Memory, "Used").value(percent(m.used)).text("% ").value(Padded{m.used / mib, 3}).text("/").value(Padded{m.max / mib, 3}).text("MiB");
        fact(Kind::Memory, "Alloc rate").value(Padded{in.allocationRate / mib, 3}).text("MiB/s");
        fact(Kind::Memory, "Allocated").value(percent(m.committed)).text("% ").value(Padded{m.committed / mib, 3}).text("MiB");
    }
    if (enabled(Id::ParticleRenderStats)) {
        std::string line;
        Line out{line};
        int total = 0;
        for (const auto& [name, n] : in.particles) out << name << " " << n << " ", total += n;
        out << "T " << total;
        fact(Kind::Impactors, "Particles").value(line);
    }
    const int x = mth::floor(in.x), y = mth::floor(in.y), z = mth::floor(in.z);
    if (enabled(Id::PlayerPosition) && in.camera) {
        static constexpr const char* faces[][2]{{"south", "Towards positive Z"}, {"west", "Towards negative X"}, {"north", "Towards negative Z"}, {"east", "Towards positive X"}};
        const auto& face = faces[mth::floor(in.yaw / 90.0 + 0.5) & 3];
        const int cx = x >> 4, cz = z >> 4;
        fact(Kind::Position, "XYZ").value(Decimal{in.x, 3}).text(" / ").value(Decimal{in.y, 5}).text(" / ").value(Decimal{in.z, 3});
        fact(Kind::Position, "Block").value(x).text(" ").value(y).text(" ").value(z);
        fact(Kind::Position, "Chunk").value(cx).text(" ").value(y >> 4).text(" ").value(cz).text(" [").value(cx & 31).text(" ").value(cz & 31)
            .text(" in ").value("r." + std::to_string(cx >> 5) + "." + std::to_string(cz >> 5) + ".mca").text("]");
        fact(Kind::Position, "Facing").value(face[0]).text(" (").value(face[1]).text(") (").value(Decimal{mth::wrapDegrees(in.yaw), 1}).text(" / ").value(Decimal{mth::wrapDegrees(in.pitch), 1}).text(")");
        fact(Kind::Position, "Dimension").value(in.dimension);
    }
    if (enabled(Id::PlayerSectionPosition) && in.camera) {
        std::string at;
        Line{at} << Padded{x & 15, 2} << " " << Padded{y & 15, 2} << " " << Padded{z & 15, 2};
        fact(Kind::Position, "Section-Relative").value(at);
    }
    if (enabled(Id::PlayerSpeed) && in.camera) fact(Kind::Position, "Speed").value(Decimal{in.speed, 3}).text(" blocks/tick");
    if (enabled(Id::PostEffects) && !in.postEffects.empty()) {
        std::string all;
        for (const auto& one : in.postEffects) all += (all.empty() ? "" : ", ") + one;
        fact(Kind::Misc, "Post Effects").value(all);
    }
    if (enabled(Id::SimplePerformanceImpactors)) {
        const Options& o = settings(in.options);
        fact(Kind::Impactors, "OIT").value(o.improvedTransparency ? "On" : "Off");
        fact(Kind::Impactors, "Clouds").value(o.clouds == Options::Clouds::Off ? "Off" : o.clouds == Options::Clouds::Fast ? "Fast" : "Fancy");
        fact(Kind::Impactors, "Biome Blend").value(o.biomeBlendRadius);
        Fact f = fact(Kind::Impactors, "Filtering").value(filtering(lang, o.textureFiltering));
        if (o.textureFiltering == 2) f.text(" ").value(o.anisotropy()).text("x");
        fact(Kind::Impactors, "Multi-draw").value(in.multiDrawIndirect ? "On" : "Off");
    }
    if (enabled(Id::SoundCache)) fact(Kind::Misc, "Sound Cache").value(in.soundBuffers).text(" buffers, ").value((in.soundBytes + mib - 1) / mib).text(" MiB");
    if (enabled(Id::SoundMood) && in.player) {
        fact(Kind::Misc, "Sounds").value(in.staticSounds).text("/").value(in.maxStaticSounds).text(" static + ").value(in.streams).text("/").value(in.maxStreams).text(" streaming");
        fact(Kind::Misc, "Mood").value(Decimal{double(in.mood * 100.0f), 2}).text("%");
    }
    if (enabled(Id::SystemSpecs)) {
        const int w = in.windowWidth ? in.windowWidth : in.pixelWidth, h = in.windowHeight ? in.windowHeight : in.pixelHeight;
        fact(Kind::Specs, "Java").value(in.javaVersion);
        fact(Kind::Specs, "CPU").value(in.cpu);
        fact(Kind::Specs, "Display").value(in.pixelWidth).text("x").value(in.pixelHeight).text(" (").value(in.vendor).text(")");
        fact(Kind::Specs, "Window").value(w).text("x").value(h).text(" (").value(Decimal{in.pixelDensity, 2}).text("x pixel density)");
        fact(Kind::Specs, "DXGI").value("Off");
        auto& lines = group(Kind::Specs).lines;
        lines.push_back(in.gpu + (in.gpuType.empty() ? "" : " (" + in.gpuType + ")"));
        lines.push_back(in.backend + " " + in.driver.substr(0, in.driver.find_first_of("\r\n")));
    }
    if (enabled(Id::Tps) && in.connected && in.level) {
        Fact server = fact(Kind::Misc, "Server").text("\"").value(in.serverBrand).text("\"");
        if (in.stepping || in.frozen) server.text(" (").value(in.stepping ? "frozen - stepping" : "frozen").text(")");
        fact(Kind::Misc, "Packets").value(Decimal{in.tx, 0}).text(" tx, ").value(Decimal{in.rx, 0}).text(" rx");
    }
    if (const auto misc = std::find(order_.begin(), order_.end(), Kind::Misc); misc != order_.end()) std::rotate(misc, misc + 1, order_.end());
    if (overlay() && mask_) {
        nameKeys(settings(in.options), lang);
        const auto status = [](bool visible) { return visible ? " visible" : " hidden"; };
        auto& lines = group(Kind::Help).lines;
        lines.push_back("Debug charts: " + keyName(1) + " Profiler" + status(profiler()) + "; " + keyName(2) + " fps" + status(chart() == Chart::Fps) + ";");
        lines.push_back(keyName(3) + " Bandwidth + Ping" + status(chart() == Chart::Network) + "; " + keyName(4) + " Lightmap" + status(enabled(Id::LightmapTexture)));
        lines.push_back("To edit: press " + keyName(5));
    }
}

// DebugScreenOverlay.extractRenderState, DebugColumn, DebugGroupContents.extract
void DebugScreen::drawGroups(GuiGraphics& g, const Input& in, int w, int h) {
    if (lastFont_ != &g.font) lastFont_ = &g.font, lastLanguage_ = nullptr, lineCache_.clear();
    if (std::exchange(arranged_, revision_) != revision_) for (Side& s : sides_) s = {};
    gather(in, &g.language);
    texts_ = 0;
    const auto put = [&](const std::string& s, bool measure = true) {  // 달라진 글만 다시 잰다
        if (texts_ == lineCache_.size()) lineCache_.emplace_back();
        CachedLine& line = lineCache_[texts_++];
        if (line.value != s || line.text.empty()) line.value = s, line.text = factText(s), line.width = -1;
        if (measure && line.width < 0) line.width = g.font.width(line.text);
        return line.width;
    };
    const auto box = [&](const Group& group, const Look& look, int side) {
        // DebugGroupContents.extract 가 재는 차례(줄, 제목, 이름, 값)대로 글리프가 글자판에 붙는다. 이름 뒤의 쌍점은 재지 않는다
        const std::size_t first = texts_, count = group.facts.size();
        int names = 0, width = 0;
        for (const auto& line : group.lines) width = std::max(width, put(line));
        const int titleWidth = *look.title ? put(look.title) : 0;
        int height = int(count + group.lines.size()) * 9 + (titleWidth ? 9 : 0);
        width = std::max(width, titleWidth + 3);
        for (const auto& [name, value] : group.facts) names = std::max(names, put(name));
        for (const auto& [name, value] : group.facts) width = std::max(width, names + 5 + put(value));
        for (const auto& [name, value] : group.facts) put(name + ":", false);
        const int map = int(std::lround(std::sqrt(double(in.sections.size())))), mapSize = map * kStep - 2;
        if (group.lightmap) width = std::max(width, kLightmap), height += kLightmap;
        if (group.sections) width = std::max(width, mapSize), height += mapSize;
        Side& column = sides_[side];
        const int top = column.height, left = side ? w - 3 - width : 3;
        int y = top;
        const CachedLine *lines = lineCache_.data() + first, *text = lines + group.lines.size();
        if (titleWidth) {
            g.fill(left - 1, y - 1, left + width + 1, y + 8, 0x90303030);
            g.text((text++)->text, left + 3, y, 0xffffffff, false);
            y += 9;
        }
        g.fill(left - 1, y - 1, left + width + 1, top + height + 1, 0x90505050);
        for (std::size_t i = 0; i < count; ++i, y += 9) {
            g.text(text[count * 2 + i].text, left + names - text[i].width, y, 0xffe0e0e0, false);
            g.text(text[count + i].text, left + names + 5, y, 0xffd0d0d0, false);
        }
        if (count && !group.lines.empty()) y += 2;
        for (std::size_t i = 0; i < group.lines.size(); ++i, y += 9) if (!group.lines[i].empty()) g.text(lines[i].text, left, y, 0xffe0e0e0, false);
        if (group.lightmap) g.blit(lightmapTexture, left, y, left + kLightmap, y + kLightmap, 0, 1, 1, 0), y += kLightmap;
        if (group.sections) for (std::size_t i = 0; i < in.sections.size(); ++i) {
            const int x0 = left + int(i) / map * kStep, y0 = y + int(i) % map * kStep;
            if (in.sections[i].first) g.fill(x0 - 1, y0 - 1, x0 + kSection + 1, y0 + kSection + 1, 0xffffffff);
            g.fill(x0, y0, x0 + kSection, y0 + kSection, in.sections[i].second);
        }
        if (look.accent >= 0) g.fill(side ? w - 1 : 0, top - 1, side ? w : 1, top + height + 1, 0xff000000 | std::uint32_t(look.accent));
        column.height += height + 9;
    };
    const auto add = [&](Kind kind, int side) { box(groups_[int(kind)], looks[int(kind)], side), sides_[side].now.push_back(kind); };
    for (Side& s : sides_) s.before = std::move(s.now), s.now.clear(), s.height = 2;
    for (int side : {0, 1}) if (!groups_[side].lines.empty()) add(Kind(side), side);
    order_.erase(std::remove_if(order_.begin(), order_.end(), [&](Kind k) { return groups_[int(k)].empty(); }), order_.end());
    const auto full = [&](int side) { return sides_[side].height >= h; };
    for (int side : {0, 1}) for (const Kind k : sides_[side].before) {
        const auto it = std::find(order_.begin(), order_.end(), k);
        if (!full(side) && it != order_.end()) order_.erase(it), add(k, side);
    }
    for (std::size_t i = 0; i < order_.size();) {
        const Kind k = order_[i];
        const int side = looks[int(k)].side;
        if (side < 0 || full(side)) { ++i; continue; }
        add(k, side), order_.erase(order_.begin() + std::ptrdiff_t(i));
    }
    for (const Kind k : order_) {
        if (sides_[0].height < sides_[1].height && !full(0)) add(k, 0);
        else if (!full(1)) add(k, 1);
    }
    if (overlay() && addons::Controls::debug) addons::Controls::debug([&](const addons::DebugLines& one) {
        for (int side : {0, 1}) if (const auto& rows = side ? one.right : one.left; !rows.empty() && !full(side)) {
            Group group;
            group.lines = rows;
            box(group, {one.name.c_str(), -1, side}, side);
        }
    });
}

#else
const DebugScreen::Lines& DebugScreen::lines(const Input& in) { return makeLines(in, in.language); }

const DebugScreen::Lines& DebugScreen::makeLines(const Input& in, const Language* lang) {
    const bool added = overlay() && addons::Controls::debug;
    if (!mask_ && !added) {
        lines_.left.clear();
        lines_.right.clear();
        return lines_;
    }
    Column left{lines_.left}, right{lines_.right};
    if (enabled(Id::Fps)) {
        auto line = left.add();
        line << in.fps << " fps T: ";
        if (in.fpsLimit == 260) line << "inf";
        else line << in.fpsLimit;
        if (!in.presentMode.empty()) line << " (" << in.presentMode << ")";
        line << " @" << in.refreshRate << "Hz";
    }
    if (enabled(Id::GameVersion))
        (left.used ? right : left).add() << "Minecraft " << in.version << " (" << in.launchedVersion << "/" << in.clientBrand << ")";
    left.gap();
    right.gap();

    // 일반 줄과 그룹을 각각 반으로 나눈다. 그룹 안의 줄 수는 열을 고를 때 세지 않는다.
    bool world = in.level && in.camera;
    bool biome = enabled(Id::Biome) && world && !in.biome.empty();
    bool chunks = enabled(Id::ChunkRenderStats) && in.level && in.totalSections >= 0;
    bool source = enabled(Id::ChunkSourceStats) && in.level;
    bool day = enabled(Id::DayCount) && in.level && in.day;
    bool entities = enabled(Id::EntityRenderStats) && in.level;
    bool gpu = enabled(Id::GpuUtilization);
    bool particles = enabled(Id::ParticleRenderStats);
    bool post = enabled(Id::PostEffects) && !in.postEffects.empty();
    bool performance = enabled(Id::SimplePerformanceImpactors);
    bool sounds = enabled(Id::SoundCache);
    bool mood = enabled(Id::SoundMood) && in.player;
    bool server = enabled(Id::Tps) && in.connected && in.level;
    int split = (biome + chunks + source + day + entities + gpu + particles + post + performance * 3 + sounds + mood + server + 1) / 2;
    auto regular = [&]() { return (split-- > 0 ? left : right).add(); };
    if (biome) regular() << "Biome: " << in.biome;
    if (chunks) {
        auto row = regular();
        row << "C: " << in.renderedSections << "/" << in.totalSections << (in.smartCull ? " (s) D: " : " D: ") << in.viewDistance << ", ";
        if (in.queueSize < 0) row << "null";
        else row << "pC: " << Padded{in.queueSize, 3} << ", aB: " << Padded{in.freeBuffers, 2};
    }
    if (source) regular() << "Chunks[C] W: " << in.chunkCapacity << ", " << in.loadedChunks << " E: " << in.entities << "," << in.entitySections << "," << in.tickingChunks;
    if (day) regular() << "Day #" << *in.day;
    if (entities) regular() << "E: " << in.renderedEntities << "/" << in.entities << ", SD: " << in.simulationDistance;
    if (gpu) {
        auto row = regular();
        row << "GPU: ";
        if (in.gpuUtilization > 100) row << "§c100%";
        else row << std::int64_t(std::floor(in.gpuUtilization + .5)) << "%";
    }
    if (particles) {
        auto row = regular();
        row << "P: ";
        int total = 0;
        for (const auto& [group, count] : in.particles) { row << group << " " << count << " "; total += count; }
        row << "T " << total;
    }
    if (post) {
        auto row = regular();
        row << "Post: ";
        for (std::size_t i = 0; i < in.postEffects.size(); ++i) row << (i ? ", " : "") << in.postEffects[i];
    }
    if (performance) {
        const auto& opts = settings(in.options);
        const char* clouds = opts.clouds == Options::Clouds::Off ? "" : opts.clouds == Options::Clouds::Fast ? "fast-clouds " : "fancy-clouds ";
        regular() << (opts.improvedTransparency ? "improved-transparency " : "") << clouds << "B: " << opts.biomeBlendRadius;
        auto row = regular();
        row << "Filtering: " << filtering(lang, opts.textureFiltering);
        if (opts.textureFiltering == 2) row << " " << opts.anisotropy() << "x";
        regular() << "Terrain Rendering: " << (in.multiDrawIndirect ? "multidrawindirect" : "naive");
    }
    if (sounds) regular() << "Sound cache: " << in.soundBuffers << " buffers, " << (in.soundBytes + mib - 1) / mib << " MiB";
    if (mood) regular() << "Sounds: " << in.staticSounds << "/" << in.maxStaticSounds << " + " << in.streams << "/" << in.maxStreams
                        << " (Mood " << int(std::floor(in.mood * 100.0f + .5)) << "%)";
    if (server) {
        const char* status = in.stepping ? " (frozen - stepping)" : in.frozen ? " (frozen)" : "";
        regular() << "\"" << in.serverBrand << "\" server" << status << ", " << Decimal{in.tx, 0} << " tx, " << Decimal{in.rx, 0} << " rx";
    }
    left.gap();
    right.gap();

    bool detailed = enabled(Id::DetailedMemory), mem = enabled(Id::Memory);
    bool height = enabled(Id::Heightmap) && world && in.chunk, light = enabled(Id::LightLevels) && world;
    bool block = world && (enabled(Id::LookingAtBlockState) || enabled(Id::LookingAtBlockTags));
    bool entity = enabled(Id::LookingAtEntity) || enabled(Id::LookingAtEntityTags);
    bool fluid = world && (enabled(Id::LookingAtFluidState) || enabled(Id::LookingAtFluidTags));
    bool pos = in.camera && (enabled(Id::PlayerPosition) || enabled(Id::PlayerSectionPosition) || enabled(Id::PlayerSpeed));
    bool specs = enabled(Id::SystemSpecs);
    split = ((detailed || mem) + height + light + block + entity + fluid + pos + specs + 1) / 2;
    auto group = [&]() -> Column& { return split-- > 0 ? left : right; };
    if (detailed) memory(group(), in, true, mem);
    if (height) {
        auto& out = group();
        out.add() << "CH S: " << in.surfaceHeight << " M: " << in.motionHeight << " ML: " << in.motionNoLeavesHeight;
        out.add() << "SH S: ?? O: ?? M: ?? ML: ??";
        out.gap();
    }
    if (light) {
        auto& out = group();
        out.add() << "Client Light: " << in.rawLight << " (" << in.skyLight << " sky, " << in.blockLight << " block)";
        out.gap();
    }
    // 빗나간 조준도 빈 그룹 하나를 차지한다.
    if (block) target(group(), in.block, enabled(Id::LookingAtBlockState), enabled(Id::LookingAtBlockTags), "Block");
    if (entity) target(group(), in.entity, enabled(Id::LookingAtEntity), enabled(Id::LookingAtEntityTags), nullptr);
    if (fluid) target(group(), in.fluid, enabled(Id::LookingAtFluidState), enabled(Id::LookingAtFluidTags), "Fluid");
    if (!detailed && mem) memory(group(), in, false, true);
    if (pos) position(group(), in, enabled(Id::PlayerPosition), enabled(Id::PlayerSectionPosition), enabled(Id::PlayerSpeed));
    if (specs) systemStats(group(), in);

    if (overlay() && mask_) {
        nameKeys(settings(in.options), lang);
        auto key = [&](Line row, int i) { row << keyName(i); };
        auto status = [](bool visible) { return visible ? " visible" : " hidden"; };
        left.add();
        auto top = left.add();
        top << "Debug charts: ";
        key(top, 1);
        top << " Profiler" << status(profiler()) << "; ";
        key(top, 2);
        top << " fps" << status(chart() == Chart::Fps) << ";";
        auto bottom = left.add();
        key(bottom, 3);
        bottom << " Bandwidth + Ping" << status(chart() == Chart::Network) << "; ";
        key(bottom, 4);
        bottom << " Lightmap" << status(chart() == Chart::Lightmap);
        key(left.add() << "To edit: press ", 5);
    }
    if (added) addons::Controls::debug([&](const addons::DebugLines& one) {
        for (bool side : {false, true}) if (const auto& rows = side ? one.right : one.left; !rows.empty()) {
            auto& out = side ? right : left;
            out.gap();
            out.add() << "§n" << one.name;
            for (const auto& row : rows) out.add() << row;
        }
    });
    lines_.left.resize(left.used);
    lines_.right.resize(right.used);
    return lines_;
}

void DebugScreen::drawLines(GuiGraphics& g, const Input& in, int scaledWidth) {
    if (lastFont_ != &g.font) {
        lastFont_ = &g.font;
        lastLanguage_ = nullptr;
        lineCache_.clear();
    }
    const auto& text = makeLines(in, &g.language);
    const auto size = text.left.size() + text.right.size();
    if (lineCache_.size() < size) lineCache_.resize(size);
    std::size_t first = 0;
    auto drawColumn = [&](const std::vector<std::string>& rows, bool left) {
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].empty()) continue;
            auto& line = lineCache_[first + i];
            if (line.value != rows[i]) {
                line.value = rows[i];
                if (std::all_of(line.value.begin(), line.value.end(), [](unsigned char c) { return c < 128; })) {
                    line.text.resize(1);
                    line.text[0].style = {};
                    line.text[0].text.assign(line.value.begin(), line.value.end());
                } else line.text = visualOrder({{{}, utf16(line.value)}});
                line.width = g.font.width(line.text);
            }
            int x = left ? 2 : scaledWidth - 2 - line.width, y = 2 + 9 * int(i);
            g.fill(x - 1, y - 1, x + line.width + 1, y + 8, 0x90505050);
        }
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].empty()) continue;
            auto& line = lineCache_[first + i];
            g.text(line.text, left ? 2 : scaledWidth - 2 - line.width, 2 + 9 * int(i), 0xffe0e0e0, false);
        }
        first += rows.size();
    };
    drawColumn(text.left, true);
    drawColumn(text.right, false);
}
#endif

}  // namespace mc
