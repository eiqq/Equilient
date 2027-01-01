#pragma once
// 게임 밖의 그림 파일: 윈도우의 디코더로 풀고, 탐색기의 창으로 고른다. 게임의 그림(PNG)은 바닐라처럼 Image::decode 로 읽는다
#include "bytes.h"
#include "image.h"

namespace mc {

std::optional<Image> decodePicture(const Bytes& data, int width, int height);  // JPEG, PNG, GIF, WebP ... 크면 이 크기에 들게 줄인다. 그림이 아니면 빈 값. 아무 스레드에서나
std::optional<std::string> encodePicture(const Image& image, bool jpeg, int quality, int width);  // PNG 나 JPEG 로. 이 너비를 넘으면 줄인다. 비침은 버린다. 아무 스레드에서나
bool copyPicture(const Image& image);                                          // 클립보드로
enum class Ask { Picture, Addon, Skin, Zip, SaveZip };
std::optional<std::filesystem::path> chooseFile(void* window, Ask what, const std::string& name = {});  // 탐색기의 창. 그만두면 빈 값. name: 저장할 때 적어 둘 이름

}  // namespace mc
