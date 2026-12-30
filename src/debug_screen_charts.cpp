#include "debug_screen.h"

#include <algorithm>
#include <cmath>
#include <tuple>
#include <type_traits>

namespace mc {
namespace debug_format {
void appendTenths(std::string&, double);
}
namespace {

enum class Metric { Frame, Tick, Bandwidth, Ping };
constexpr std::uint32_t chartBackground = 0x90505050, foreground = 0xffe0e0e0, white = 0xffffffff;

int rounded(double x) {
    if (std::isnan(x) || x <= double(INT64_MIN)) return 0;
    if (x >= double(INT64_MAX)) return -1;
    double n = std::floor(x);
    return int(std::int64_t(n) + (x - n >= .5));
}

int bandwidthHeight(double bytes) {
    return rounded(std::log(bytes + 1.0) * 60.0 / std::log(1048576.0));
}

std::uint32_t gradient(double value, double lo, double mid, double hi, std::uint32_t first = 0xff00ff00, std::uint32_t middle = 0xffffff00) {
    if (lo == hi) return middle;
    value = std::clamp(value, lo, hi);
    float t = float(value < mid ? (value - lo) / (mid - lo) : (value - mid) / (hi - mid));
    if (value >= mid) { first = middle; middle = 0xffff0000; }
    std::uint32_t color = 0xff000000;
    for (int shift : {0, 8, 16}) {
        int a = (first >> shift) & 255, b = (middle >> shift) & 255;
        color |= std::uint32_t(a + mth::floor(t * float(b - a))) << shift;
    }
    return color;
}

struct Series {
    Metric metric;
    float mspt;
    int height(double sample) const {
        switch (metric) {
        case Metric::Bandwidth: return bandwidthHeight(sample * 20.0);
        case Metric::Ping: return rounded(sample * 60.0 / 500.0);
        default: return rounded(sample / 1000000.0 * 60.0 / (metric == Metric::Frame ? 33.333333333333336 : double(mspt)));
        }
    }
    std::uint32_t color(double sample) const {
        switch (metric) {
        case Metric::Bandwidth: return gradient(sample * 20.0, 0, 8192, 10485760, 0xff00ffff, 0xffa0a0ff);
        case Metric::Ping: return gradient(sample, 0, 250, 500);
        case Metric::Tick: return gradient(sample / 1000000.0, mspt, mspt * 1.125, mspt * 1.25);
        default: return gradient(sample / 1000000.0, 0, 28, 56);
        }
    }
    std::string display(double sample, const char* suffix) const {
        std::string str;
        if (metric == Metric::Bandwidth) {
            double rate = sample * 20.0;
            if (rate >= 1024.0) {
                bool mega = rate >= 1048576.0;
                debug_format::appendTenths(str, rate / (mega ? 1048576.0 : 1024.0));
                str += mega ? " MiB/s" : " KiB/s";
            } else {
                str = std::to_string(mth::floor(rate));
                str += " B/s";
            }
        } else {
            str = std::to_string(rounded(metric == Metric::Ping ? sample : sample / 1000000.0));
            str += " ms";
        }
        str += suffix;
        return str;
    }
};

}  // namespace

void DebugScreen::logFrame(std::int64_t nanos) { frames_.add({nanos}); }
void DebugScreen::logTick(std::array<std::int64_t,4> nanos) { ticks_.add(nanos); }
void DebugScreen::logPing(std::int64_t millis) { pings_.add({millis}); }
void DebugScreen::logBandwidth(std::int64_t bytesPerTick) { bandwidth_.add({bytesPerTick}); }

void DebugScreen::reset() {
    // 서버를 옮겨도 프레임 시간은 이어진다.
    subscribed_ = false;
    ticks_.clear();
    pings_.clear();
    bandwidth_.clear();
}

void DebugScreen::draw(GuiGraphics& g, const Input& in) {
    if (!mask_ && !(overlay_ && addons::Controls::debug)) return;
    g.nextStratum();
    int scale = g.guiScale();
    int w = g.width(), h = g.height();
    int px = in.pixelWidth > 0 ? in.pixelWidth : w * scale;
    int py = in.pixelHeight > 0 ? in.pixelHeight : h * scale;
    int wanted = in.options ? in.options->debugGuiScale : 0;
    g.push();
    if (wanted >= 0 && scale > 1) {
        int maximum = std::max(1, std::min(px / 320, py / 240));
        int debugScale = wanted ? std::min(wanted, maximum) : maximum;
        if (in.options && in.options->forceUnicodeFont && (debugScale & 1)) ++debugScale;
        if (!wanted) debugScale /= 2;
        if (debugScale > 0 && debugScale < scale) {
            float factor = float(debugScale) / float(scale);
            g.scale(factor, factor);
            w = px / debugScale;
            h = py / debugScale;
        }
    }
#if MC >= 260400
    drawGroups(g, in, w, h);
#else
    drawLines(g, in, w);
#endif
    if (!mask_) return g.pop();  // 게임의 줄은 모두 껐고 애드온의 줄만 있다
    g.nextStratum();
    if (overlay_ && chart_ != Chart::None) drawCharts(g, in, w, h);
    if (overlay_ && profiler_ && pie_) drawPie(g, w, h - (chart_ == Chart::Fps || (chart_ == Chart::Network && in.connected) ? 69 : 10));
    g.pop();
}

void DebugScreen::drawCharts(GuiGraphics& g, const Input& in, int w, int h) {
#if MC < 260400
    if (chart_ == Chart::Lightmap) {
        int x = w - 66, y = h - 66;
        g.fill(x - 1, y - 1, x + 65, y + 65, 0xff000000);
        g.blit(lightmapTexture, x, y, x + 64, y + 64, 0, 1, 1, 0);
        return;
    }
#endif
    if (chart_ == Chart::Network && !in.connected) return;

#if MC >= 260400
    std::size_t slot = texts_;
#else
    std::size_t slot = lines_.left.size() + lines_.right.size();
#endif
    auto label = [&](std::string_view str, int x, int y, int align = 0, bool shade = true) {
        if (slot == lineCache_.size()) lineCache_.emplace_back();
        auto& line = lineCache_[slot++];
        if (std::string_view(line.value) != str) {
            line.value = str;
            line.text.resize(1);
            line.text[0].style = {};
            line.text[0].text.assign(str.begin(), str.end());
            line.width = g.font.width(line.text);
        }
        if (shade) g.fill(x, y, x + line.width + 1, y + 9, chartBackground);
        g.text(line.text, x + int(shade) - line.width * align / 2, y + int(shade), foreground, !shade);
    };
    float mspt = in.level ? float(std::int64_t(1.0e9 / std::max(1.0f, in.tickRate))) / 1000000.0f : 0.0f;
    auto plot = [&](const auto& samples, Metric metric, bool right) {
        constexpr bool ticks = std::tuple_size_v<std::decay_t<decltype(samples[0])>> == 4;
        const Series series{metric, mspt};
        int capacity = int(samples.data.size());
        int width = std::min(capacity + 2, w / 2);
        int x = right ? w - width : 0;
        g.fill(x, h - 60, x + width, h, chartBackground);

        // 폭이 좁으면 아직 채우지 않은 칸도 포함해서 앞쪽을 버린다.
        int first = capacity - (width - 2), count = samples.size - first;
        std::int64_t minimum = INT32_MAX, maximum = INT32_MIN;
        std::uint64_t total = 0;
        for (int i = 0; i < count; ++i) {
            const auto& s = samples[first + i];
            std::int64_t value = s[0];
            if constexpr (ticks) value = std::int64_t(std::uint64_t(value) - std::uint64_t(s[3]));
            minimum = std::min(minimum, value);
            maximum = std::max(maximum, value);
            total += std::uint64_t(value);
            int px = x + i + 1;
            auto bar = [&](int bottom, std::int64_t ns, std::uint32_t color) {
                int top = int(unsigned(bottom) - unsigned(series.height(double(ns))));
                g.fill(px, top, px + 1, bottom, color);
                return top;
            };
            bar(h, s[0], series.color(double(s[0])));
            if constexpr (ticks) {
                // 전체 틱은 배경에 남기고, 일한 시간만 누적한다.
                int y = bar(h, s[1], 0xff991111);
                y = bar(y, s[2], 0xffba995f);
                bar(y, std::int64_t(std::uint64_t(value) - std::uint64_t(s[1]) - std::uint64_t(s[2])), 0xff5f0e8c);
            }
        }
        g.horizontalLine(x, x + width - 1, h - 60, white);
        g.horizontalLine(x, x + width - 1, h - 1, white);
        g.verticalLine(x, h - 60, h, white);
        g.verticalLine(x + width - 1, h - 60, h, white);
        if (count > 0) {
            label(series.display(double(minimum), " min"), x + 2, h - 69, 0, false);
            label(series.display(double(std::int64_t(total)) / count, " avg"), x + width / 2, h - 69, 1, false);
            label(series.display(double(maximum), " max"), x + width - 2, h - 69, 2, false);
        }
        switch (metric) {
        case Metric::Frame: {
            label("30 fps", x + 1, h - 59);
            label("60 fps", x + 1, h - 29);
            g.horizontalLine(x, x + width - 1, h - 30, white);
            int limit = in.options ? in.options->maxFps : in.fpsLimit;
            if (limit > 0 && limit <= 250)
                g.horizontalLine(x, x + width - 1, h - series.height(1.0e9 / limit) - 1, 0xff00ffff);
            break;
        }
        case Metric::Tick: {
            std::string text;
            debug_format::appendTenths(text, 1000.0f / mspt);
            text += " tps";
            label(text, x + 1, h - 59);
            break;
        }
        case Metric::Ping:
            label("500 ms", x + 1, h - 59);
            break;
        case Metric::Bandwidth:
            for (int bytes : {64, 1024, 16384, 1048576}) {
                int y = h - bandwidthHeight(bytes);
                label(series.display(bytes / 20.0, ""), x + 1, y + 1);
                if (bytes < 1048576) g.horizontalLine(x, x + width - 1, y, white);
            }
            break;
        }
    };
    if (chart_ == Chart::Fps) {
        plot(frames_, Metric::Frame, false);
        if (ticks_.size > 0) plot(ticks_, Metric::Tick, true);
    } else if (chart_ == Chart::Network) {
        plot(bandwidth_, Metric::Bandwidth, false);
        plot(pings_, Metric::Ping, true);
    }
}

}  // namespace mc
