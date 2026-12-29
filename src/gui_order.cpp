// dev/tools/oracle.sh Gui 의 K 행 (RenderPipeline.getSortKey)
#include "version.h"
#include <string_view>
namespace mc {
int guiPipelineOrder(std::string_view name) {
#if MC >= 260400  // GuiPipeline 의 상수가 적힌 차례 (getSortKey)
    constexpr std::string_view order[] = {"gui", "gui_invert", "gui_text_highlight", "gui_textured", "gui_textured_premultiplied_alpha", "gui_opaque_textured_background",
                                          "gui_nausea_overlay", "vignette", "crosshair", "mojang_logo", "gui_text", "gui_text_grayscale", "end_portal"};
    for (int i = 0; i < 13; ++i) if (name == order[i]) return i;
    return -1;
#else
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
#endif
}
}  // namespace mc
