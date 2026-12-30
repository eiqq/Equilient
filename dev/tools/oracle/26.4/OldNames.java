import com.mojang.blaze3d.pipeline.RenderPipeline;
import java.util.Map;
import java.util.stream.Collectors;
import java.util.stream.Stream;
import net.minecraft.client.renderer.rendertype.RenderType;

/**
 * 26.4 는 파이프라인의 이름을 새로 지었다(RenderPipelines, pipeline/variant). C++ 은 26.3 의 이름을 열쇠로 쓰고 정답지를 읽는 쪽도 하나라서,
 * 하는 일이 같은 26.3 의 이름으로 적는다. 짝은 두 버전이 똑같이 쓰는 RenderTypes 의 이름으로 정했다. 여기 없는 이름은 두 버전이 같다.
 */
public class OldNames {
    // 26.4 의 이름=26.3 의 이름. 밑줄이 둘인 것은 바닐라가 그렇게 짓는다 (finishDynamicPipeline)
    static final Map<String, String> PIPELINES = pairs("""
        gui_default=gui gui_vignette=vignette gui_crosshair=crosshair gui_mojang_logo=mojang_logo text_gui=gui_text text_gui_grayscale=gui_text_grayscale end_portal_gui=end_portal
        block_solid=solid_block block_cutout=cutout_block block_translucent=translucent_block
        entity_armor_cutout_no_cull=armor_cutout_no_cull entity_armor_cutout_no_cull_glint=armor_cutout_no_cull_glint entity_armor_decal_cutout_no_cull=armor_decal_cutout_no_cull
        entity_wolf_armor_cracks=armor_translucent entity_end_crystal_beam=end_crystal_beam entity_banner_pattern=banner_pattern entity_breeze_wind=breeze_wind entity_eyes=eyes entity_energy_swirl=energy_swirl
        item_cutout_glint=item_cutout item_cutout_glint_special=item_cutout item_translucent_glint_special=item_translucent_glint
        beacon_beam__opaque=beacon_beam_opaque beacon_beam__translucent=beacon_beam_translucent additive_visual_effect__quads=lightning additive_visual_effect__triangles=dragon_rays
        text_world=text text_world_grayscale=text_grayscale text_world_polygon_offset=text_polygon_offset text_world_grayscale_polygon_offset=text_grayscale_polygon_offset
        text_world_see_through=text_see_through text_world_grayscale_see_through=text_grayscale_see_through
        lines_solid=lines lines_solid_with_depth_bias=lines_depth_bias debug_primitive_points=debug_points debug_primitive_quads=debug_quads debug_primitive_triangle_fan=debug_triangle_fan
        particles_opaque=opaque_particle particles_translucent=translucent_particle particles_weather=weather
        """);
    // 26.4 에서는 파이프라인 하나를 나눠 쓰고 깊이 밀기(LayeringTransform)나 쓰는 곳만 다른 것. 렌더 타입의 이름으로 가른다
    static final Map<String, String> TYPES = pairs("""
        entity_cutout_z_offset=entity_cutout_z_offset entity_solid_z_offset_forward=entity_solid_offset_forward debug_filled_box=debug_filled_box
        block_screen_effect=block_screen_effect fire_screen_effect=fire_screen_effect
        """);

    static Map<String, String> pairs(String text) {
        return Stream.of(text.strip().split("\\s+")).map(p -> p.split("=")).collect(Collectors.toMap(p -> p[0], p -> p[1]));
    }

    static String pipeline(RenderPipeline p) {
        String name = p.getLocation().getPath().replaceFirst("^pipeline/", "");
        return PIPELINES.getOrDefault(name, name);
    }

    // interaction_* 표의 클래스 이름. C++ 이 열쇠로 쓰는 것 가운데 26.4 가 이름만 바꾼 것
    static String type(String name) { return name.equals("PlaceOnFluidBlockItem") ? "PlaceOnWaterBlockItem" : name; }

    static RenderPipeline of(RenderType type) {
        return (RenderPipeline)read(type, "nonOitPipeline");
    }

    static String pipeline(RenderType type) {
        String name = TYPES.get((String)read(type, "name"));
        return name != null ? name : pipeline(of(type));
    }

    private static Object read(RenderType type, String field) {
        try {
            var f = RenderType.class.getDeclaredField(field);
            f.setAccessible(true);
            return f.get(type);
        } catch (ReflectiveOperationException e) { throw new IllegalStateException(e); }
    }
}
