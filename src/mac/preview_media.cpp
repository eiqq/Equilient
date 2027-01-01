// 맥의 빌드에서 preview_media.cpp 대신 들어간다. 그림과 움직이지 않는 첫 장면만. 영상(mp4)은 아직 열지 않는다
#include "../addons/previews/link_previews.h"
#include "../picture_file.h"

#include <cstring>

namespace mc {
std::shared_ptr<LinkPreviews::Picture> LinkPreviews::decode(File file, int size, bool, const Progress& progress) {
    if (!file || file->size() < 12 || file->size() > (16u << 20) || size < 1 || size > 1920 || progress.cancelled) return {};
    const auto* b = file->data();
    if (std::memcmp(b, "GIF", 3) && std::memcmp(b, "\x89PNG", 4) && std::memcmp(b, "\xff\xd8\xff", 3) && (std::memcmp(b, "RIFF", 4) || std::memcmp(b + 8, "WEBP", 4))) return {};
    auto p = std::make_shared<Picture>();
    auto image = decodePicture(*file, size, size);
    if (!image || image->width < 1 || image->height < 1) return {};
    p->file = std::move(file), p->frames.push_back(std::move(*image));
    return progress.cancelled ? nullptr : p;
}
}  // namespace mc
