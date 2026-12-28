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

const DebugScreen::Lines& DebugScreen::lines(const Input& in) { return makeLines(in, in.language); }

const DebugScreen::Lines& DebugScreen::makeLines(const Input& in, const Language* lang) {
    if (!mask_) {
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

    if (overlay()) {
        const auto& keys = settings(in.options).keys;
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
        auto key = [&](Line row, int i) {
            row << "[";
            if (lastKeys_[0]) row << keyLabels_[0] << "+";
            row << keyLabels_[i] << "]";
        };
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

}  // namespace mc
