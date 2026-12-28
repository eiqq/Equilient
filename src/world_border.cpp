#include "world_border.h"

#include "gen/packet_ids.h"
#include "matrix.h"

#include <algorithm>

namespace mc {

static std::int64_t varlong(Reader& r) {
    std::uint64_t v = 0;
    for (int shift = 0; shift < 70; shift += 7) {
        const std::uint8_t b = r.u8();
        v |= std::uint64_t(b & 127) << shift;
        if (!(b & 128)) return std::int64_t(v);
    }
    throw ProtocolError("VarLong 이 너무 김");
}

void WorldBorder::resize(double oldSize, double newSize, std::int64_t ticks) {
    if (oldSize == newSize || ticks <= 0) return resize(newSize);
    from = oldSize, to = newSize, duration = left = ticks;
    size = previous = from;
}

bool WorldBorder::handle(int packet, Reader r) {
    namespace in = packets::play_in;
    switch (packet) {
        case in::INITIALIZE_BORDER: {
            centerX = r.f64(), centerZ = r.f64();
            const double oldSize = r.f64(), newSize = r.f64();
            const std::int64_t ticks = varlong(r);
            maxSize = r.varint(), warningBlocks = r.varint(), warningTime = r.varint();
            resize(ticks > 0 ? oldSize : newSize, newSize, ticks);
            return true;
        }
        case in::SET_BORDER_CENTER: centerX = r.f64(), centerZ = r.f64(); return true;
        case in::SET_BORDER_LERP_SIZE: {
            const double oldSize = r.f64(), newSize = r.f64();
            resize(oldSize, newSize, varlong(r));
            return true;
        }
        case in::SET_BORDER_SIZE: resize(r.f64()); return true;
        case in::SET_BORDER_WARNING_DELAY: warningTime = r.varint(); return true;
        case in::SET_BORDER_WARNING_DISTANCE: warningBlocks = r.varint(); return true;
        default: return false;
    }
}

void WorldBorder::tick() {
    if (duration == 0) return;
    left--;
    previous = size;
    size = mth::lerp(std::min(1.0, double(duration - left) / double(duration)), from, to);
    if (left <= 0) resize(to);
}

float WorldBorder::warning(double x, double z) const {
    const auto [west, east, north, south] = edges(1);
    const float distance = float(std::min({x - west, east - x, z - north, south - z}));
    const double speed = duration ? std::abs(from - to) / double(duration) : 0;
    const double warn = std::max(double(warningBlocks), std::min(speed * warningTime, std::abs(to - size)));
    return distance < warn ? (warn > 0 ? 1 - float(distance / warn) : 1) : 0;
}

std::array<double, 4> WorldBorder::edges(float partial) const {
    const double half = mth::lerp(double(partial), previous, size) / 2;
    auto limit = [&](double v) { return std::clamp(v, -maxSize, maxSize); };
    return {limit(centerX - half), limit(centerX + half), limit(centerZ - half), limit(centerZ + half)};
}

}  // namespace mc
