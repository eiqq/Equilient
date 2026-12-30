import com.mojang.blaze3d.pipeline.PipelineCache;
import com.mojang.blaze3d.pipeline.RenderPipeline;
import com.mojang.blaze3d.vertex.VertexFormat;
import com.mojang.renderpearl.api.GpuFormat;
import com.mojang.renderpearl.api.pipeline.BindGroupLayout;
import com.mojang.renderpearl.api.pipeline.BlendEquation;
import com.mojang.renderpearl.api.pipeline.ColorTargetState;
import com.mojang.renderpearl.api.pipeline.DepthStencilState;
import com.mojang.renderpearl.api.pipeline.PrimitiveTopology;
import com.mojang.renderpearl.api.pipeline.RenderPassLayout;
import com.mojang.renderpearl.api.pipeline.ShaderType;
import com.mojang.renderpearl.backend.vulkan.VulkanConst;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.function.Function;
import java.util.stream.Collectors;
import java.util.stream.IntStream;
import java.util.stream.Stream;
import net.minecraft.SharedConstants;
import net.minecraft.client.CloudStatus;
import net.minecraft.client.renderer.RenderPassLayouts;
import net.minecraft.client.renderer.ShaderManager;
import net.minecraft.client.renderer.SkyRenderer;
import net.minecraft.client.renderer.oit.OitStage;
import net.minecraft.client.renderer.pipeline.RenderPipelines;
import net.minecraft.client.renderer.pipeline.variant.*;
import net.minecraft.client.renderer.state.OptionsRenderState;
import net.minecraft.server.Bootstrap;

/**
 * 26.4 의 렌더 파이프라인 전부를 C++ 표로 뽑는다 (숫자는 Vulkan 상수). 사용: MCV=26.4 dev/tools/oracle.sh Pipelines src/gen/26.4/pipelines.h
 * 26.4 는 파이프라인을 필요할 때 조합으로 만든다. 부를 수 있는 조합을 모두 만들어 26.3 때의 이름(필드 이름)을 붙인다: 우리 소스는 두 버전에서 같은 이름을 쓴다.
 * 새로 생긴 것만 새 이름이다. 지형은 <층>_terrain_multidraw[_fog|_fog_clouds][_mask] 와 oit_terrain_multidraw[_fog_clouds][_mask]_<단계>
 */
public class Pipelines {
    record Entry(RenderPipeline pipeline, RenderPassLayout.Subpass subpass, String kind) {}  // kind 가 비면 언제 필요한지 셈한다

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        Map<String, Entry> all = all();
        List<String> out = new ArrayList<>(List.of(
            "#pragma once",
            "// 만든 파일: MCV=26.4 dev/tools/oracle.sh Pipelines src/gen/26.4/pipelines.h   손으로 고치지 않는다.",
            "// 칸(탭): 우리 이름(26.3 의 필드 이름), 종류(네 글자면 [개선된 안개 + 개선된 투명도 * 2] 의 설정에서 꼭 필요한가), 정점 셰이더, 조각 셰이더, 매크로, 토폴로지 이름, 토폴로지, 폴리곤 모드, 뒷면 버리기, 깊이(비교,쓰기,기울기,상수),",
            "//         푸시 상수 크기, 색 출력(형식,마스크[,섞기 6개])|..., 정점 버퍼(크기,단계:이름@위치@형식;...)|..., 유니폼 이름:종류:형식;...",
            "#include <string_view>",
            "namespace mc::gen {",
            "constexpr std::string_view kPipelines[] = {"));
        List<Map<String, PipelineCache.Key>> made = precompiled();
        all.forEach((name, e) -> out.add("    \"" + row(name, e, made).replace("\t", "\\t") + "\","));
        out.add("};");
        out.add("}  // namespace mc::gen");
        checkComplete(all, made);
        Files.createDirectories(Path.of(args[0]).getParent());
        Files.write(Path.of(args[0]), out);
        System.out.println("파이프라인 " + all.size() + "개");
        System.exit(0);
    }

    /** 바닐라가 팩을 읽을 때 미리 만드는 것 (여기 든 것이 하나라도 안 되면 팩을 끈다). [개선된 안개 + 개선된 투명도 * 2] */
    static List<Map<String, PipelineCache.Key>> precompiled() {
        List<Map<String, PipelineCache.Key>> out = new ArrayList<>();
        for (int bits = 0; bits < 4; bits++) {
            Map<String, PipelineCache.Key> made = new TreeMap<>();
            for (CloudStatus clouds : CloudStatus.values()) {
                OptionsRenderState options = new OptionsRenderState();
                options.improvedFog = (bits & 1) != 0;
                options.improvedTransparency = (bits & 2) != 0;
                options.cloudStatus = clouds;
                Stream.concat(RenderPipelines.staticPipelinesToPrecompile(), RenderPipelines.dynamicPipelinesToPrecompile(new ShaderManager.PipelineCompilationContext(options, true)))
                    .forEach(k -> made.put(content(k.pipeline(), k.subpass()), k));
            }
            out.add(made);
        }
        return out;
    }

    /** 검사: 어떤 설정에서든 바닐라가 미리 만드는 것과 내용이 같은 것이 표에 있다 */
    static void checkComplete(Map<String, Entry> all, List<Map<String, PipelineCache.Key>> made) {
        Set<RenderPipeline> same = all.values().stream().map(Entry::pipeline).collect(Collectors.toSet());  // 글자는 깊이 없는 곳에 그릴 것도 만들어 둔다
        Set<String> known = all.values().stream().map(e -> content(e.pipeline(), e.subpass())).collect(Collectors.toSet()), missing = new HashSet<>();
        for (var set : made) set.forEach((content, k) -> { if (!same.contains(k.pipeline()) && !known.contains(content)) missing.add(k.pipeline().getLocation().getPath()); });
        // 구름이 안개에 비치는 것은 개선된 투명도일 때뿐이라 비치는 지형은 단계로 나눈 것만 쓴다 (ChunkSectionsToRender.renderLayers). blit_clouds 는 단계 없이는 쓰지 않는다
        missing.removeAll(Set.of("pipeline/blit_clouds", "pipeline/terrain_translucent_improved_fog_with_clouds_multi_draw"));
        if (!missing.isEmpty()) throw new AssertionError("표에 없는 파이프라인: " + missing);
    }

    static final class Table extends TreeMap<String, Entry> {
        void add(String name, RenderPipeline p, RenderPassLayout.Subpass at, String kind) {
            if (put(("post".equals(kind) ? "minecraft:" : "minecraft:pipeline/") + name, new Entry(p, at, kind)) != null) throw new AssertionError("겹친 이름 " + name);
        }
        void add(String name, RenderPipeline p) {
            add(name, p, RenderPassLayouts.COLOR_DEPTH.subpass(0), null);
        }
        /** 단계 셋. of(null) 은 넣지 않는다 */
        void oit(String set, Function<OitStage, RenderPipeline> of) {
            for (OitStage s : OitStage.values()) add("oit_" + set + "_" + s.name().toLowerCase(Locale.ROOT), of.apply(s), s.subpass(), null);
        }
    }

    static Map<String, Entry> all() throws ReflectiveOperationException {
        Table t = new Table();
        // 필드로 있는 것. 26.3 에서 둘이던 screen_effect 는 두 이름으로 넣는다
        for (java.lang.reflect.Field f : RenderPipelines.class.getDeclaredFields())
            if (java.lang.reflect.Modifier.isStatic(f.getModifiers()) && f.getType() == RenderPipeline.class) {
                RenderPipeline p = (RenderPipeline) f.get(null);
                RenderPassLayout.Subpass at = RenderPipelines.staticPipelinesToPrecompile().filter(k -> k.pipeline() == p).findFirst().orElseThrow().subpass();
                for (String name : f.getName().equals("SCREEN_EFFECT") ? List.of("block_screen_effect", "fire_screen_effect") : List.of(f.getName().toLowerCase(Locale.ROOT))) t.add(name, p, at, null);
            }
        for (TerrainRenderPipelineVariant v : TerrainRenderPipelineVariant.values()) {
            for (int fog = 0; fog < 3; fog++) {  // 0 없음, 1 하늘, 2 하늘과 구름 (개선된 투명도면 구름까지, 아니면 하늘만)
                boolean sky = fog > 0, clouds = fog > 1;
                String tail = fog == 0 ? "" : fog == 1 ? "_fog" : "_fog_clouds";
                for (boolean mask : v.supportsOit() ? new boolean[]{false, true} : new boolean[]{false}) {
                    String last = tail + (mask ? "_mask" : "");
                    if (!v.supportsOit() || !clouds) t.add(v.name() + "_terrain_multidraw" + last, RenderPipelines.terrain(new RenderPipelines.TerrainParameters(v, sky, clouds, true, false, null, mask)));
                    if (v.supportsOit() && fog != 1) t.oit("terrain_multidraw" + last, s -> RenderPipelines.terrain(new RenderPipelines.TerrainParameters(v, sky, clouds, true, false, s, mask)));
                }
            }
        }
        for (BlockRenderPipelineVariant v : BlockRenderPipelineVariant.values()) {
            t.add(v.name() + "_block", RenderPipelines.block(new RenderPipelines.BlockParameters(v, null)));
            if (v.supportsOit()) t.oit(v.name() + "_block", s -> RenderPipelines.block(new RenderPipelines.BlockParameters(v, s)));
        }
        Set<String> plain = Set.of("armor_cutout_no_cull", "armor_cutout_no_cull_glint", "armor_decal_cutout_no_cull", "wolf_armor_cracks", "end_crystal_beam", "banner_pattern", "breeze_wind", "eyes", "energy_swirl");
        for (EntityRenderPipelineVariant v : EntityRenderPipelineVariant.values()) {
            t.add(plain.contains(v.name()) ? v.name() : "entity_" + v.name(), RenderPipelines.entity(new RenderPipelines.EntityParameters(v, null)));
            if (v.supportsOit()) t.oit(plain.contains(v.name()) ? v.name() : v.name().replaceFirst("translucent", "entity"), s -> RenderPipelines.entity(new RenderPipelines.EntityParameters(v, s)));
        }
        t.add("entity_cutout_z_offset", RenderPipelines.entity(new RenderPipelines.EntityParameters(EntityRenderPipelineVariant.CUTOUT, null)));  // 렌더 타입이 당기는 것만 다르다
        t.add("entity_solid_z_offset_forward", RenderPipelines.entity(new RenderPipelines.EntityParameters(EntityRenderPipelineVariant.SOLID, null)));
        for (ItemRenderPipelineVariant v : ItemRenderPipelineVariant.values()) {
            t.add("item_" + v.name(), RenderPipelines.item(new RenderPipelines.ItemParameters(v, null)));
            if (v.supportsOit()) t.oit(v.name().replaceFirst("translucent", "item"), s -> RenderPipelines.item(new RenderPipelines.ItemParameters(v, s)));
        }
        for (TextRenderPipelineVariant v : TextRenderPipelineVariant.values()) {
            String name = v.name().startsWith("gui") ? v.name().replaceFirst("gui", "gui_text") : v.name().replaceFirst("world", "text");
            t.add(name, RenderPipelines.text(new RenderPipelines.TextParameters(v, null)));
            if (v.supportsOit()) t.oit(name, s -> RenderPipelines.text(new RenderPipelines.TextParameters(v, s)));
        }
        for (LineRenderPipelineVariant v : LineRenderPipelineVariant.values())
            t.add(Map.of("solid", "lines", "solid_with_depth_bias", "lines_depth_bias").getOrDefault(v.name(), "lines_" + v.name()), RenderPipelines.lines(new RenderPipelines.LinesParameters(v, null)));
        t.oit("lines_translucent", s -> RenderPipelines.lines(new RenderPipelines.LinesParameters(LineRenderPipelineVariant.TRANSLUCENT_NO_DEPTH_WRITE, s)));  // 깊이를 미는 것도 단계에서는 같다
        t.add("secondary_block_outline", RenderPipelines.lines(new RenderPipelines.LinesParameters(LineRenderPipelineVariant.SOLID, null)));                  // 26.4 는 lines 를 쓴다
        for (ParticleRenderPipelineVariant v : ParticleRenderPipelineVariant.values()) {
            t.add(v.name().equals("weather") ? "weather" : v.name() + "_particle", RenderPipelines.particle(new RenderPipelines.ParticleParameters(v, null)));
            if (v.supportsOit()) t.oit(v.name().equals("weather") ? "weather" : "particle", s -> RenderPipelines.particle(new RenderPipelines.ParticleParameters(v, s)));
        }
        for (GuiRenderPipelineVariant v : GuiRenderPipelineVariant.values()) {
            String name = switch (v.name()) {
                case "default" -> "gui";
                case "vignette", "crosshair", "mojang_logo" -> v.name();
                default -> "gui_" + v.name();
            };
            t.add(name, RenderPipelines.gui(new RenderPipelines.GuiParameters(v)));
        }
        for (SkyRenderer.SkyElement e : SkyRenderer.SkyElement.values())
            t.add(e == SkyRenderer.SkyElement.SKY_DISC ? "sky" : e.name().toLowerCase(Locale.ROOT), RenderPipelines.sky(new RenderPipelines.SkyParameters(e)));
        Map.of("debug_points", DebugPrimitiveRenderPipelineVariant.POINTS, "debug_quads", DebugPrimitiveRenderPipelineVariant.QUADS, "debug_filled_box", DebugPrimitiveRenderPipelineVariant.QUADS, "debug_triangle_fan", DebugPrimitiveRenderPipelineVariant.TRIANGLE_FAN)
            .forEach((name, v) -> {
                t.add(name, RenderPipelines.debugPrimitive(new RenderPipelines.DebugPrimitiveParameters(v, null)));
                t.oit(name, s -> RenderPipelines.debugPrimitive(new RenderPipelines.DebugPrimitiveParameters(v, s)));
            });
        t.add("entity_shadow", RenderPipelines.entityShadow(null));
        t.oit("entity_shadow", RenderPipelines::entityShadow);
        t.add("crumbling", RenderPipelines.crumbling(null));
        t.oit("crumbling", RenderPipelines::crumbling);
        t.add("world_border", RenderPipelines.worldBorder(null));
        t.oit("world_border", RenderPipelines::worldBorder);
        t.oit("blit_clouds", RenderPipelines::blitClouds);
        t.add("beacon_beam_opaque", RenderPipelines.beaconBeam(new RenderPipelines.BeaconBeamParameters(false, null)));
        t.add("beacon_beam_translucent", RenderPipelines.beaconBeam(new RenderPipelines.BeaconBeamParameters(true, null)));
        t.oit("beacon_beam", s -> RenderPipelines.beaconBeam(new RenderPipelines.BeaconBeamParameters(true, s)));
        for (PrimitiveTopology shape : new PrimitiveTopology[]{PrimitiveTopology.QUADS, PrimitiveTopology.TRIANGLES}) {
            String name = shape == PrimitiveTopology.QUADS ? "lightning" : "dragon_rays";
            t.add(name, RenderPipelines.additiveVisualEffect(new RenderPipelines.AdditiveVisualEffectParameters(shape, null)));
            t.oit(name, s -> RenderPipelines.additiveVisualEffect(new RenderPipelines.AdditiveVisualEffectParameters(shape, s)));
        }
        t.add("end_portal", RenderPipelines.endPortal(new RenderPipelines.EndPortalParameters(false, false)));
        t.add("end_portal_gui", RenderPipelines.endPortal(new RenderPipelines.EndPortalParameters(false, true)));
        t.add("end_gateway", RenderPipelines.endPortal(new RenderPipelines.EndPortalParameters(true, false)));
        t.add("clouds", RenderPipelines.clouds(new RenderPipelines.CloudParameters(true)));
        t.add("flat_clouds", RenderPipelines.clouds(new RenderPipelines.CloudParameters(false)));
        t.add("post_template", RenderPipeline.builder(RenderPipelines.GLOBALS_SNIPPET).withPrimitiveTopology(PrimitiveTopology.TRIANGLES).withLocation("post_template")
            .withVertexShader("core/screentriangle").withFragmentShader("core/blit_screen").withColorTargetState(ColorTargetState.DEFAULT).build(), RenderPassLayouts.COLOR_ONLY.subpass(0), "post");
        return t;
    }

    private static String row(String name, Entry e, List<Map<String, PipelineCache.Key>> made) {
        String content = content(e.pipeline(), e.subpass()), when = made.stream().map(m -> m.containsKey(content) ? "1" : "0").collect(Collectors.joining());
        return String.join("\t", name, e.kind() != null ? e.kind() : when.equals("1111") ? "required" : when.equals("0000") ? "optional" : when, content);
    }

    private static String content(RenderPipeline p, RenderPassLayout.Subpass at) {
        DepthStencilState d = at.depthStencilAttachment() < 0 ? null : p.getDepthStencilState();  // 깊이 없이 그리면 깊이의 규칙은 아무 일도 하지 않는다 (물막이)
        List<GpuFormat> formats = at.renderPassLayout().attachmentFormats();
        List<ColorTargetState> states = p.getColorTargetStates();
        if (states.size() > at.colorAttachments().size()) throw new AssertionError(p + ": 그릴 곳보다 많은 색 출력");
        boolean idleClouds = !p.getShaderDefines().flags().contains("IMPROVED_FOG");  // 개선된 안개가 꺼져 있으면 셰이더가 구름의 매크로를 보지 않는다
        return String.join("\t",
            p.getShaders().get(ShaderType.VERTEX).toString(), p.getShaders().get(ShaderType.FRAGMENT).toString(),
            Stream.concat(p.getShaderDefines().values().entrySet().stream().map(x -> x.getKey() + "=" + x.getValue()), p.getShaderDefines().flags().stream()).filter(x -> !idleClouds || !x.equals("CLOUDS_IN_FOG")).sorted()
                .collect(Collectors.joining(";")),
            p.getPrimitiveTopology().name(), "" + VulkanConst.toVk(p.getPrimitiveTopology()), "" + VulkanConst.toVk(p.getPolygonMode()), p.isCull() ? "1" : "0",
            d == null ? "-" : VulkanConst.toVk(d.depthTest()) + "," + (d.writeDepth() ? 1 : 0) + "," + d.depthBiasScaleFactor() + "," + d.depthBiasConstant(),
            "" + p.pushConstantSize(),
            IntStream.range(0, at.colorAttachments().size()).mapToObj(i -> target(VulkanConst.toVk(formats.get(at.colorAttachments().getByte(i))), i < states.size() ? states.get(i) : null)).collect(Collectors.joining("|")),
            p.getVertexFormatBindings().stream().map(Pipelines::vertex).collect(Collectors.joining("|")),
            BindGroupLayout.flattenUniforms(p.getBindGroupLayouts()).stream().filter(u -> !idleClouds || !u.name().startsWith("Clouds")).map(u -> u.name() + ":" + switch (u.type()) {
                case UNIFORM_BUFFER -> 6;
                case COMBINED_IMAGE_SAMPLER -> 1;
                case TEXEL_BUFFER -> 4;
                case INPUT_ATTACHMENT -> 10;
            } + ":" + (u.gpuFormat() == null ? 0 : VulkanConst.toVk(u.gpuFormat()))).sorted().collect(Collectors.joining(";")));
    }

    private static String target(int format, ColorTargetState c) {
        if (c == null) return format + ",0";
        return format + "," + VulkanConst.toVk(c) + c.blendFunction().map(b -> "," + equation(b.color()) + "," + equation(b.alpha())).orElse("");
    }

    private static String equation(BlendEquation e) {
        return VulkanConst.toVk(e.sourceFactor()) + "," + VulkanConst.toVk(e.destFactor()) + "," + VulkanConst.toVk(e.op());
    }

    private static String vertex(VertexFormat f) {
        if (f == null) return "-";
        return f.getVertexSize() + "," + f.getStepRate() + ":"
            + f.getElements().stream().map(e -> e.name() + "@" + e.offset() + "@" + VulkanConst.toVk(e.format())).collect(Collectors.joining(";"));
    }
}
