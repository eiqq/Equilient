// 맥의 빌드에서 video_file.cpp 대신 들어간다. 영상 만들기는 아직 맥에서 되지 않는다: 늘 실패했다고 답하고 파일을 만들지 않는다
#include "../video_file.h"

namespace mc {
VideoFile::VideoFile(std::filesystem::path to, Shape s) : file(std::move(to)), part(file), shape(s), now(Failed), why(-1) {}
VideoFile::~VideoFile() = default;
bool VideoFile::room() { return false; }
bool VideoFile::add(Picture, Sound) { return false; }
void VideoFile::finish() {}
void VideoFile::drop() {}
VideoFile::Stage VideoFile::stage() { return Failed; }
int VideoFile::written() { return 0; }
long VideoFile::error() { return why; }
void VideoFile::run() {}
long VideoFile::write() { return -1; }
}  // namespace mc
