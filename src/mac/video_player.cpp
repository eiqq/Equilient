// 맥의 빌드에서 video_player.cpp 대신 들어간다. 게임 안의 유튜브 창은 아직 맥에 없다: 늘 실패한 상태다
#include "../addons/video_player.h"

namespace mc {
struct VideoPlayer::Impl {};
VideoPlayer::VideoPlayer(void*, std::filesystem::path, std::filesystem::path, int) {}
VideoPlayer::~VideoPlayer() = default;
void VideoPlayer::play(const std::string&, int, int, const std::string&) {}
void VideoPlayer::seek(double) {}
double VideoPlayer::time() const { return -1; }
void VideoPlayer::place(int, int, int, int, bool) {}
bool VideoPlayer::picture(Image&) { return false; }
void VideoPlayer::setVolume(int) {}
int VideoPlayer::heard() const { return -1; }
void VideoPlayer::stop() {}
VideoPlayer::State VideoPlayer::state() const { return State::Failed; }
bool VideoPlayer::ready() const { return false; }
int VideoPlayer::error() const { return 0; }
std::string VideoPlayer::takeLink() { return {}; }
}  // namespace mc
