#include "text_objects.h"
#include "skins.h"

namespace mc {

RenderType TextObjects::type(TextMode mode, const gpu::Texture* image) {
    static const PipelineName pipelines[] = {
        textPipeline(TextMode::Normal, true), textPipeline(TextMode::SeeThrough, true),
        textPipeline(TextMode::PolygonOffset, true), textPipeline(TextMode::Gui, true)};
    RenderType type;
    type.pipeline = pipelines[std::size_t(mode)];
    type.texture = image;  // 원래 그림의 필터와 밉을 그대로 쓴다
    type.vertexSize = mode == TextMode::SeeThrough || mode == TextMode::Gui ? 24 : 28;
    type.sort = textSorted(mode, true);
    return type;
}

void TextObjects::write(Features::Submit& submit, const TextQuad& q, const Mat4& pose, int light, TextMode mode) {
    const FontDescription* source = q.source.get();
    if (!source || q.page >= 0) return;
    if (last != source) {
        last = source;
        texture = nullptr;
        if (source->kind == FontDescription::AtlasSprite) {
            if (const auto* atlas = atlases.find(source->id)) texture = &atlas->texture();
        } else if (source->kind == FontDescription::PlayerSprite) {
            texture = skins.get(source->profile, {}, false).body;
        }
    }
    // Font::prepare 가 모자와 그림자를 이미 따로 펴 두었다.
    if (texture) q.write(submit.vertices(type(mode, texture)), pose, light, mode);
}

}  // namespace mc
