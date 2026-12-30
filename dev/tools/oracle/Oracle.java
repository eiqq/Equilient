import com.mojang.blaze3d.systems.RenderSystem;
import com.mojang.renderpearl.api.device.DeviceFeatures;
import com.mojang.renderpearl.api.device.DeviceInfo;
import com.mojang.renderpearl.api.device.DeviceLimits;
import com.mojang.renderpearl.api.device.DeviceType;
import com.mojang.renderpearl.api.device.GpuDevice;
import com.mojang.renderpearl.api.device.HintsAndWorkarounds;
import com.mojang.renderpearl.api.pipeline.ColorTargetState;
import com.mojang.renderpearl.api.pipeline.RenderPipeline;
import com.mojang.renderpearl.api.pipeline.ShaderType;
import com.mojang.renderpearl.backend.api.SpvModule;
import com.mojang.renderpearl.frontend.shaders.GlslCompiler;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.Optional;
import java.util.Set;
import java.util.TreeMap;
import java.util.stream.Collectors;
import java.util.stream.Stream;
import net.minecraft.SharedConstants;
import net.minecraft.client.renderer.PostChainConfig;
import net.minecraft.client.renderer.RenderPipelines;
import net.minecraft.client.renderer.ShaderDefines;
import net.minecraft.client.renderer.ShaderManager;
import net.minecraft.network.chat.Component;
import net.minecraft.resources.Identifier;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackLocationInfo;
import net.minecraft.server.packs.PackResources;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.PathPackResources;
import net.minecraft.server.packs.repository.Pack;
import net.minecraft.server.packs.repository.PackSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.server.packs.resources.ResourceManager;

/**
 * 정답지: 진짜 바닐라 26.3 클래스(ShaderManager.loadConfigs, GlslCompiler)로 팩마다 모든 셰이더를 컴파일해
 * SPIR-V 의 크기와 해시를 적는다. C++ 쪽 verify_shaders 가 이 파일과 비교한다.
 * 사용: Oracle packs.txt oracle.tsv   (packs.txt = 이름<TAB>폴더, 첫 줄은 바닐라)
 */
public class Oracle {
    record Job(String kind, Identifier location, ShaderType stage, Identifier shader, ShaderDefines defines) {
        String definesText() {
            return Stream.concat(this.defines.values().entrySet().stream().map(e -> e.getKey() + "=" + e.getValue()), this.defines.flags().stream())
                .collect(Collectors.joining(";"));
        }
    }

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        // 화면 없이 돌리려고 장치 정보만 답하는 가짜 장치를 끼운다 (Vulkan, 깊이 0~1, shaderDrawParameters 있음)
        DeviceInfo info = new DeviceInfo("oracle", "", "", true, "Vulkan", 1.0F,
            new DeviceLimits(16, 64, 16384, 1L << 32, 1 << 20, 8, 1 << 20),
            new DeviceFeatures(true, true, true, true, true, true, true, true),
            Set.of(), new HintsAndWorkarounds(false, false, false, false), DeviceType.DISCRETE);
        GpuDevice device = (GpuDevice)Proxy.newProxyInstance(Oracle.class.getClassLoader(), new Class<?>[]{GpuDevice.class}, (p, m, a) -> {
            if (m.getName().equals("getDeviceInfo")) return info;
            throw new UnsupportedOperationException(m.toString());
        });
        Field deviceField = RenderSystem.class.getDeclaredField("DEVICE");
        deviceField.setAccessible(true);
        deviceField.set(null, device);
        Method loadConfigs = ShaderManager.class.getDeclaredMethod("loadConfigs", ResourceManager.class);
        loadConfigs.setAccessible(true);
        GlslCompiler compiler = new GlslCompiler(info.isZZeroToOne(), info.features().shaderDrawParameters());

        List<String> out = new ArrayList<>();
        PackResources vanilla = null;
        for (String line : Files.readAllLines(Path.of(args[0]))) {
            if (line.isBlank()) continue;
            String[] c = line.split("\t");
            List<PackResources> stack = new ArrayList<>();
            if (vanilla != null) stack.add(vanilla);
            stack.addAll(openPack(c[0], Path.of(c[1])));
            if (vanilla == null) vanilla = stack.get(0);
            ShaderManager.Configs configs = (ShaderManager.Configs)loadConfigs.invoke(null, new MultiPackResourceManager(PackType.CLIENT_RESOURCES, stack));

            Map<String, Job> jobs = new TreeMap<>();
            for (RenderPipeline p : all().values()) add(jobs, "pipeline", p);
            configs.postChains().forEach((id, chain) -> {
                for (int i = 0; i < chain.passes().size(); i++) {
                    PostChainConfig.Pass pass = chain.passes().get(i);
                    add(jobs, "post", RenderPipeline.builder(RenderPipelines.POST_PROCESSING_SNIPPET)
                        .withVertexShader(pass.vertexShaderId()).withFragmentShader(pass.fragmentShaderId())
                        .withLocation(id.withSuffix("/" + i)).withColorTargetState(ColorTargetState.DEFAULT).build());
                }
            });
            out.addAll(jobs.values().parallelStream().map(j -> c[0] + "\t" + run(compiler, configs, j)).toList());
        }
        Files.write(Path.of(args[1]), out);
        System.out.println("정답 " + out.size() + "줄: " + out.stream().collect(Collectors.groupingBy(s -> s.split("\t")[6], TreeMap::new, Collectors.counting())));
        System.exit(0); // 바닐라가 띄운 배경 스레드를 기다리지 않는다
    }

    // pack.mcmeta 를 읽고 오버레이까지 바닐라가 고르게 한다
    private static List<PackResources> openPack(String name, Path path) {
        PackLocationInfo location = new PackLocationInfo(name, Component.literal(name), PackSource.BUILT_IN, Optional.empty());
        var supplier = new PathPackResources.PathResourcesSupplier(path);
        Pack.Metadata meta = Pack.readPackMetadata(location, supplier, SharedConstants.getCurrentVersion().packVersion(PackType.CLIENT_RESOURCES), PackType.CLIENT_RESOURCES);
        return meta == null ? List.of(new PathPackResources(location, path)) : supplier.openResources(location, meta).toList();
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

    private static void add(Map<String, Job> jobs, String kind, RenderPipeline p) {
        p.getShaders().forEach((stage, id) -> {
            Job j = new Job(kind, p.getLocation(), stage, id, p.getShaderDefines());
            jobs.putIfAbsent(stage + "|" + id + "|" + j.definesText(), j);
        });
    }

    private static String run(GlslCompiler compiler, ShaderManager.Configs configs, Job j) {
        String status = "ok", message = "";
        byte[] data = new byte[0];
        String source = configs.getShader(j.shader(), j.stage());
        if (source == null) {
            status = "missing";
        } else {
            try (SpvModule spv = compiler.compileToSpv(j.shader().toString(), source, j.stage(), j.defines(), configs)) {
                ByteBuffer b = spv.spv().duplicate();
                data = new byte[b.remaining()];
                b.get(data);
            } catch (Exception e) {
                status = "error";
                message = String.valueOf(e.getMessage());
                data = message.getBytes(StandardCharsets.UTF_8);
            }
        }
        return String.join("\t", j.kind(), j.location().toString(), j.stage().getName(), j.shader().toString(), j.definesText(), status,
            Integer.toString(data.length), String.format("%016x", fnv(data)), message.replace('\t', ' ').replace("\r", "").replace("\n", " | "));
    }

    private static long fnv(byte[] data) {
        long h = 0xcbf29ce484222325L;
        for (byte b : data) h = (h ^ (b & 0xff)) * 0x100000001b3L;
        return h;
    }
}
