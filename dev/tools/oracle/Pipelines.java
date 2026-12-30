import com.mojang.renderpearl.api.pipeline.BindGroupLayout;
import com.mojang.renderpearl.api.pipeline.BlendEquation;
import com.mojang.renderpearl.api.pipeline.ColorTargetState;
import com.mojang.renderpearl.api.pipeline.DepthStencilState;
import com.mojang.renderpearl.api.pipeline.RenderPipeline;
import com.mojang.renderpearl.api.pipeline.ShaderType;
import com.mojang.renderpearl.api.vertex.VertexFormat;
import com.mojang.renderpearl.backend.vulkan.VulkanConst;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.stream.Collectors;
import java.util.stream.Stream;
import net.minecraft.SharedConstants;
import net.minecraft.client.renderer.RenderPipelines;
import net.minecraft.server.Bootstrap;

/** 바닐라 렌더 파이프라인 전부를 C++ 표로 뽑는다 (숫자는 Vulkan 상수). 사용: Pipelines src/gen/pipelines.h */
public class Pipelines {
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        List<String> out = new ArrayList<>(List.of(
            "#pragma once",
            "// 만든 파일: dev/tools/oracle.sh Pipelines src/gen/pipelines.h   손으로 고치지 않는다.",
            "// 칸(탭): RenderPipelines 의 필드 이름, 종류, 정점 셰이더, 조각 셰이더, 매크로, 토폴로지 이름, 토폴로지, 폴리곤 모드, 뒷면 버리기, 깊이(비교,쓰기,기울기,상수),",
            "//         푸시 상수 크기, 색 출력(형식,마스크[,섞기 6개])|..., 정점 버퍼(크기,단계:이름@위치@형식;...)|..., 유니폼 이름:종류:형식;...",
            "#include <string_view>",
            "namespace mc::gen {",
            "constexpr std::string_view kPipelines[] = {"));
        List<String> rows = new ArrayList<>();
        all().forEach((name, p) -> rows.add(row("minecraft:pipeline/" + name, p, RenderPipelines.optionalPipelines().contains(p) ? "optional" : "required")));
        rows.add(row("minecraft:post_template", RenderPipeline.builder(RenderPipelines.POST_PROCESSING_SNIPPET).withLocation("post_template")
            .withVertexShader("core/screenquad").withFragmentShader("core/screenquad").withColorTargetState(ColorTargetState.DEFAULT).build(), "post"));
        rows.stream().sorted().forEach(r -> out.add("    \"" + r.replace("\t", "\\t") + "\","));
        out.add("};");
        out.add("}  // namespace mc::gen");
        Files.createDirectories(Path.of(args[0]).getParent());
        Files.write(Path.of(args[0]), out);
        System.out.println("파이프라인 " + rows.size() + "개");
        System.exit(0);
    }

    /** 필드 이름으로 모은 바닐라 파이프라인 전부. 등록 이름은 서로 겹치는 것이 있어서(item_cutout 셋) 열쇠로 쓸 수 없다 */
    static java.util.Map<String, RenderPipeline> all() throws IllegalAccessException {
        java.util.Map<String, RenderPipeline> out = new java.util.TreeMap<>();
        for (java.lang.reflect.Field f : RenderPipelines.class.getDeclaredFields()) {
            f.setAccessible(true);
            if (!java.lang.reflect.Modifier.isStatic(f.getModifiers())) continue;
            String name = f.getName().toLowerCase(java.util.Locale.ROOT);
            Object v = f.get(null);
            if (v instanceof RenderPipeline p) out.put(name, p);
            if (v instanceof net.minecraft.client.renderer.oit.OitPipelineSet s) {
                out.put(name + "_depth_bounds", s.depthBoundsPipeline());
                out.put(name + "_transmittance", s.transmittancePipeline());
                out.put(name + "_accumulate", s.accumulatePipeline());
            }
        }
        return out;
    }

    private static String row(String name, RenderPipeline p, String kind) {
        DepthStencilState d = p.getDepthStencilState();
        return String.join("\t", name, kind,
            p.getShaders().get(ShaderType.VERTEX).toString(), p.getShaders().get(ShaderType.FRAGMENT).toString(),
            Stream.concat(p.getShaderDefines().values().entrySet().stream().map(e -> e.getKey() + "=" + e.getValue()), p.getShaderDefines().flags().stream())
                .collect(Collectors.joining(";")),
            p.getPrimitiveTopology().name(), "" + VulkanConst.toVk(p.getPrimitiveTopology()), "" + VulkanConst.toVk(p.getPolygonMode()), p.isCull() ? "1" : "0",
            d == null ? "-" : VulkanConst.toVk(d.depthTest()) + "," + (d.writeDepth() ? 1 : 0) + "," + d.depthBiasScaleFactor() + "," + d.depthBiasConstant(),
            "" + p.pushConstantSize(),
            p.getColorTargetStates().stream().map(Pipelines::target).collect(Collectors.joining("|")),
            p.getVertexFormatBindings().stream().map(Pipelines::vertex).collect(Collectors.joining("|")),
            BindGroupLayout.flattenUniforms(p.getBindGroupLayouts()).stream().map(u -> u.name() + ":" + switch (u.type()) {
                case UNIFORM_BUFFER -> 6;
                case COMBINED_IMAGE_SAMPLER -> 1;
                case TEXEL_BUFFER -> 4;
            } + ":" + (u.gpuFormat() == null ? 0 : VulkanConst.toVk(u.gpuFormat()))).collect(Collectors.joining(";")));
    }

    private static String target(ColorTargetState c) {
        if (c == null) return "-";
        return VulkanConst.toVk(c.format()) + "," + VulkanConst.toVk(c) + c.blendFunction().map(b -> "," + equation(b.color()) + "," + equation(b.alpha())).orElse("");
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
