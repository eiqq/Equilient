// dev/tools/oracle.sh Gui 의 K 행 (RenderPipeline.getSortKey)
#include <string_view>
namespace mc {
int guiPipelineOrder(std::string_view name) {
    if (name == "gui_text") return 93;
    if (name == "gui_text_grayscale") return 98;
    if (name == "gui") return 169;
    if (name == "gui_invert") return 170;
    if (name == "gui_text_highlight") return 171;
    if (name == "gui_textured") return 172;
    if (name == "gui_textured_premultiplied_alpha") return 173;
    if (name == "block_screen_effect") return 174;
    if (name == "fire_screen_effect") return 175;
    if (name == "gui_opaque_textured_background") return 176;
    if (name == "gui_nausea_overlay") return 177;
    if (name == "vignette") return 178;
    if (name == "crosshair") return 179;
    if (name == "mojang_logo") return 180;
    return -1;
}
}  // namespace mc
