#include "film.h"

#include "log.h"
#include "view_clock.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace mc {
using addons::FilmOrder;

constexpr VkFormat kColor = VK_FORMAT_R8G8B8A8_UNORM;
constexpr double kPatience = 10;  // 지형이 이만큼 지나도 다 되지 않으면 있는 대로 적는다 (초)

std::unique_ptr<Film> Film::begin(gpu::Device& device, const std::shared_ptr<FilmOrder>& order, const addons::Reel& reel) {
    // 그림 셋에, 반투명과 구름과 하늘을 겹쳐 그리는 중간 그림들까지 한 점에 84바이트쯤. 모자라면 게임이 통째로 꺼진다
    const auto memory = device.memory();
    if (memory.budget > 0 && memory.used + std::int64_t(order->width) * order->height * 96 > memory.budget) return order->frame = nullptr, order->fail("not enough graphics memory"), nullptr;
    try {
        return std::unique_ptr<Film>(new Film(device, order, reel.goal.value_or(reel.time)));
    } catch (const std::exception& e) {
        logWarn("The video could not be started: %s", e.what());
        return order->frame = nullptr, order->fail("the video could not be written"), nullptr;
    }
}

Film::Film(gpu::Device& d, std::shared_ptr<FilmOrder> what, double from)
    : order(std::move(what)), color(d.createTexture(kColor, order->width, order->height, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)),
      depth(d.createTexture(VK_FORMAT_D32_SFLOAT, order->width, order->height, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)), device(d),
      picture(d.mipView(d.createTexture(kColor, order->width, order->height, 0), 0, true)), video(order->file, {order->width, order->height, order->fps, order->bitrate, order->sound}), at(from) {
    device.clear(*color, 0, 0, 0, 1);  // 첫 장을 그리기 전에도 창에 보인다
    hold(true), begun = ViewClock::real();
}

Film::~Film() {
    stop();
    if (order->cancel) video.drop();  // 적는 도중에 게임을 끈다. 그만둔 것은 남기지 않는다
}

void Film::stop() {
    hold(false);
    if (!last) order->fail("cancelled"), video.drop();
    last = true, order->frame = nullptr;
    color.reset(), depth.reset(), picture.reset();
}

void Film::hold(bool on) {
    if (std::exchange(held, on) != on) on ? ViewClock::hold() : ViewClock::release();
}

void Film::next(const addons::Reel& reel) {
    if (!ready || last || !held) return;
    ready = false, asked = ViewClock::real(), arrived = 0;
    if (order->done) ViewClock::step(1. / order->fps), at += reel.speed / order->fps;
    const auto frame = order->frame;  // 부르는 동안 애드온이 꺼지면 order 의 것은 사라진다
    std::optional<double> chosen;
    if (frame && !frame(order->done + 1, chosen)) return order->fail("the add-on failed");
    if (chosen) at = *chosen;
    at = std::clamp(at, 0., reel.length);
    order->at = at, order->there = false;
}

bool Film::room() {
    if (video.stage() == VideoFile::Failed) order->fail("the video could not be written");
    if (last || order->cancel || video.room()) return !last && !order->cancel;
    const double now = ViewClock::real();
    Sleep(1), choked += ViewClock::real() - now;
    return false;
}

void Film::drawn(bool there, bool complete) {
    if (last || order->cancel || ready || !there) return;
    const double now = ViewClock::real();
    if (!arrived) arrived = now;
    if (!complete && now - arrived < kPatience) return;
    if (!video.room()) return;  // 소리는 한 번 받으면 시간이 간다
    const auto heard = [&](std::int64_t pictures) { return pictures * VideoFile::kRate / order->fps; };  // 나누어떨어지지 않는 나머지는 다음 장으로
    VideoFile::Sound pcm;
    if (order->sound && (pcm = ears(int(heard(order->done + 1) - heard(order->done)))).empty()) return order->fail("the sound could not be made");
    if (!video.add(device.read(*color), std::move(pcm))) return;
    ready = true, waited += now - asked, fetched += ViewClock::real() - now;
    if (++order->done < order->frames) return;
    last = true, order->state = FilmOrder::kSaving;
    logInfo("Video: %d pictures of %d x %d in %.1f s (drawing %.1f, reading %.1f, waiting for the encoder %.1f)", order->frames, order->width, order->height, ViewClock::real() - begun, waited, fetched, choked);
    video.finish(), stop();
}

bool Film::developed() {
    if (order->cancel) video.drop();
    const auto stage = video.stage();
    if (stage == VideoFile::Writing) return false;
    std::error_code none;
    if (order->cancel && stage == VideoFile::Saved) std::filesystem::remove(order->file, none);  // 이름을 바꾼 바로 다음에 그만두었다
    order->end(stage == VideoFile::Saved ? "saved" : "the video could not be written");
    return true;
}

const gpu::TexturePtr* Film::peek() {
    const double now = ViewClock::real();
    if (!picture || now - peeked < .05) return nullptr;
    peeked = now, device.blit(*color, *picture, true);
    return &picture;
}

}  // namespace mc
