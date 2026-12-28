#pragma once
#include "features.h"
#include "font.h"

namespace mc {
class Atlases;
class Skins;

// PreparedText 하나에 하나. 그림자·얼굴·모자는 같은 스킨을 쓴다.
class TextObjects {
public:
    TextObjects(const Atlases& atlases, Skins& skins) : atlases(atlases), skins(skins) {}
    void write(Features::Submit& submit, const TextQuad& q, const Mat4& pose, int light, TextMode mode);
    static RenderType type(TextMode mode, const gpu::Texture* texture);

private:
    const Atlases& atlases;
    Skins& skins;
    const FontDescription* last = nullptr;
    const gpu::Texture* texture = nullptr;
};

}  // namespace mc
