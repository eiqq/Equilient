#pragma once
// 스킨 그림의 모양 (SkinTextureDownloader)
#include "image.h"

namespace mc {

Image modernSkin(Image in);  // 옛 모양(64x32)을 펴고 비치면 안 되는 곳을 막는다. 크기가 다르면 예외

}  // namespace mc
