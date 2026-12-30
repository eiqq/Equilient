import com.mojang.blaze3d.vertex.CompactVectorArray;
import com.mojang.blaze3d.vertex.MeshData;
import com.mojang.blaze3d.vertex.VertexSorting;
import java.io.BufferedOutputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.lang.reflect.Method;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.IdentityHashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Optional;
import java.util.Random;
import java.util.Set;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.Executor;
import net.minecraft.client.ClientBootstrap;
import net.minecraft.client.Options;
import net.minecraft.client.TextureFilteringMethod;
import net.minecraft.client.color.block.BlockColors;
import net.minecraft.client.model.geom.EntityModelSet;
import net.minecraft.client.model.geom.builders.UVPair;
import net.minecraft.client.renderer.SectionBufferBuilderPack;
import net.minecraft.client.renderer.block.BlockStateModelSet;
import net.minecraft.client.renderer.block.FluidModel;
import net.minecraft.client.renderer.block.FluidStateModelSet;
import net.minecraft.client.renderer.block.dispatch.BlockStateModelPart;
import net.minecraft.client.renderer.chunk.ChunkSectionLayer;
import net.minecraft.client.renderer.chunk.RenderRegionCache;
import net.minecraft.client.renderer.chunk.SectionCompiler;
import net.minecraft.client.renderer.texture.SpriteLoader;
import net.minecraft.client.renderer.texture.TextureAtlas;
import net.minecraft.client.renderer.texture.TextureAtlasSprite;
import net.minecraft.client.resources.LegacyStuffWrapper;
import net.minecraft.client.resources.model.BlockStateModelLoader;
import net.minecraft.client.resources.model.ClientItemInfoLoader;
import net.minecraft.client.resources.model.ModelBakery;
import net.minecraft.client.resources.model.ModelManager;
import net.minecraft.client.resources.model.ResolvedModel;
import net.minecraft.client.resources.model.geometry.BakedQuad;
import net.minecraft.client.resources.model.sprite.Material;
import net.minecraft.client.resources.model.sprite.MaterialBaker;
import net.minecraft.core.BlockPos;
import net.minecraft.core.Direction;
import net.minecraft.core.SectionPos;
import net.minecraft.data.AtlasIds;
import net.minecraft.network.chat.Component;
import net.minecraft.resources.Identifier;
import net.minecraft.server.packs.PackLocationInfo;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.PathPackResources;
import net.minecraft.server.packs.repository.PackSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.server.packs.resources.ResourceManager;
import net.minecraft.util.Mth;
import net.minecraft.util.RandomSource;
import net.minecraft.world.level.DryFoliageColor;
import net.minecraft.world.level.FoliageColor;
import net.minecraft.world.level.GrassColor;
import net.minecraft.world.level.block.LeavesBlock;
import net.minecraft.world.level.block.RenderShape;
import net.minecraft.world.level.block.entity.BlockEntity;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.chunk.LevelChunk;
import net.minecraft.world.level.material.Fluids;
import org.joml.Vector3f;

/**
 * 정답지: World.Client 가 캡처로 만든 진짜 ClientLevel 의 구역들을 진짜 SectionCompiler 로 정점으로 바꿔 면마다 해시를 적는다.
 * C++ 쪽이 모델 굽기와 상관없이 돌도록, 바닐라가 구운 면과 구역마다 고른 모델도 함께 적는다. 비교는 src/app/verify_mesher.cpp
 * 사용: Mesher <바닐라 팩 폴더> <캡처> <멈출 때마다 고를 구역 수> <정답> [<캡처> <수> <정답>...]
 */
public class Mesher {
    static final int STOP_EVERY = 9973; // 캡처를 되풀이하다 이만큼마다, 그리고 차원이 바뀌기 직전과 끝에서 멈춘다. C++ 쪽도 같다
    static BlockStateModelSet models;
    static FluidStateModelSet fluids;
    static BlockColors colors;
    static final Map<BlockStateModelPart, Integer> parts = new IdentityHashMap<>();
    static final List<BlockStateModelPart> partList = new ArrayList<>();
    static final Map<List<Integer>, Integer> choices = new LinkedHashMap<>();
    static final long[] totals = new long[4]; // 구역, 면, 반투명 면, 블록 엔티티

    public static void main(String[] args) throws Exception {
        Stubs.fill();
        World.boot();
        ClientBootstrap.bootstrap(); // 아틀라스 목록(json)을 읽는 종류들이 여기서 등록된다
        colors = BlockColors.createDefault();
        World.Client setup = new World.Client();
        World.set(setup.minecraft.options, Options.class, "textureFiltering", World.option(TextureFilteringMethod.NONE));
        World.set(setup.minecraft.options, Options.class, "maxAnisotropyBit", World.option(0));
        Path pack = Path.of(args[0]); // 클라이언트의 jar 를 그대로 줘도 된다
        load(Files.isRegularFile(pack) ? java.nio.file.FileSystems.newFileSystem(pack).getPath("/") : pack);
        SectionBufferBuilderPack buffers = new SectionBufferBuilderPack();
        long size = 0;
        for (int i = 1; i + 2 < args.length; i += 3) {
            ByteArrayOutputStream body = new ByteArrayOutputStream();
            DataOutputStream out = new DataOutputStream(body);
            World.Client c = new World.Client();
            Random random = new Random(i);
            int count = Integer.parseInt(args[i + 1]);
            World.readCapture(Path.of(args[i]), (state, id, bytes) -> {
                if (state == 2 && id == World.respawnId && c.level != null) stop(c, out, buffers, random, count);
                if (!c.feed(state, id, bytes) || c.level == null) return;
                if (c.played % World.PACKETS_PER_FRAME == 0) c.level.update();
                if (c.played % STOP_EVERY == 0) stop(c, out, buffers, random, count);
            });
            stop(c, out, buffers, random, count);
            out.writeByte('E');
            Path answers = Path.of(args[i + 2]);
            try (DataOutputStream file = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(answers), 1 << 16))) {
                writeModels(file); // 여기까지 쓰인 모델 전부. 뒤의 캡처는 이어서 더해 간다
                body.writeTo(file);
            }
            size += Files.size(answers);
        }
        System.out.printf("정답: 구역 %d개, 면 %d개(반투명 %d개), 블록 엔티티 %d개, 모델 조각 %d개, 고른 묶음 %d가지, %dKB%n", totals[0], totals[1], totals[2], totals[3], partList.size(), choices.size(), size / 1024);
        System.exit(0);
    }

    // ---- 모델 굽기: ModelManager.reload 와 같은 순서로, 화면에 올리는 것만 뺀다 ----

    static void load(Path folder) throws Exception {
        ResourceManager manager = new MultiPackResourceManager(PackType.CLIENT_RESOURCES,
            List.of(new PathPackResources(new PackLocationInfo("vanilla", Component.literal("vanilla"), PackSource.BUILT_IN, Optional.empty()), folder)));
        GrassColor.init(LegacyStuffWrapper.getPixels(manager, Identifier.withDefaultNamespace("textures/colormap/grass.png")));
        FoliageColor.init(LegacyStuffWrapper.getPixels(manager, Identifier.withDefaultNamespace("textures/colormap/foliage.png")));
        DryFoliageColor.init(LegacyStuffWrapper.getPixels(manager, Identifier.withDefaultNamespace("textures/colormap/dry_foliage.png")));
        Executor here = Runnable::run;
        MaterialBaker materials = new MaterialBaker(
            new SpriteLoader(TextureAtlas.LOCATION_BLOCKS, 16384).loadAndStitch(manager, AtlasIds.BLOCKS, 4, here, Set.of()).join(),
            new SpriteLoader(TextureAtlas.LOCATION_ITEMS, 16384).loadAndStitch(manager, AtlasIds.ITEMS, 0, here, Set.of()).join());
        Method loadModels = ModelManager.class.getDeclaredMethod("loadBlockModels", ResourceManager.class, Executor.class);
        loadModels.setAccessible(true);
        Object unbaked = ((CompletableFuture<?>)loadModels.invoke(null, manager, here)).join();
        BlockStateModelLoader.LoadedModels states = BlockStateModelLoader.loadBlockStates(manager, here).join();
        Method discover = ModelManager.class.getDeclaredMethod("discoverModelDependencies", Map.class, BlockStateModelLoader.LoadedModels.class, ClientItemInfoLoader.LoadedClientInfos.class);
        discover.setAccessible(true);
        Object resolved = discover.invoke(null, unbaked, states, new ClientItemInfoLoader.LoadedClientInfos(Map.of()));
        @SuppressWarnings("unchecked")
        Map<Identifier, ResolvedModel> all = (Map<Identifier, ResolvedModel>)World.get(resolved, "models");
        ModelBakery.BakingResult baked = new ModelBakery(EntityModelSet.EMPTY, null, null, states.models(), Map.of(), all, (ResolvedModel)World.get(resolved, "missing"))
            .bakeModels(materials, here).join();
        models = new BlockStateModelSet(baked.blockStateModels(), baked.missingModels().block());
        fluids = new FluidStateModelSet(FluidStateModelSet.bake(materials), baked.missingModels().fluid());
    }

    static void writeModels(DataOutputStream out) throws IOException {
        long sines = 0;
        for (int i = 0; i < 65536; i++) sines = World.mix(sines, Float.floatToRawIntBits(Mth.sin((i + 0.5) / 10430.378350470453)) & 0xffffffffL);
        out.writeLong(sines);
        for (FluidModel f : List.of(fluids.get(Fluids.WATER.defaultFluidState()), fluids.get(Fluids.LAVA.defaultFluidState()))) {
            out.writeByte(f.layer().ordinal());
            for (Material.Baked m : new Material.Baked[]{f.stillMaterial(), f.flowingMaterial(), f.overlayMaterial()}) {
                TextureAtlasSprite s = m == null ? null : m.sprite();
                for (float v : s == null ? new float[4] : new float[]{s.getU0(), s.getV0(), s.getU1(), s.getV1()}) out.writeFloat(v);
            }
            out.writeByte((f.overlayMaterial() != null ? 1 : 0) | (f.tintSource() != null ? 2 : 0));
        }
        out.writeInt(partList.size());
        for (BlockStateModelPart part : partList) {
            out.writeByte(part.useAmbientOcclusion() ? 1 : 0);
            for (int d = 0; d < 7; d++) {
                List<BakedQuad> quads = part.getQuads(d < 6 ? Direction.values()[d] : null);
                out.writeInt(quads.size());
                for (BakedQuad q : quads) {
                    for (int v = 0; v < 4; v++) {
                        for (float f : new float[]{q.position(v).x(), q.position(v).y(), q.position(v).z(), UVPair.unpackU(q.packedUV(v)), UVPair.unpackV(q.packedUV(v))}) out.writeFloat(f);
                    }
                    BakedQuad.MaterialInfo m = q.materialInfo();
                    out.writeByte(q.direction().ordinal());
                    out.writeByte(m.shadeDirectionOverride() == null ? 6 : m.shadeDirectionOverride().ordinal());
                    out.writeByte(m.layer().ordinal());
                    out.writeByte(m.lightEmission());
                    out.writeInt(m.tintIndex());
                }
            }
        }
        out.writeInt(choices.size());
        for (List<Integer> list : choices.keySet()) {
            out.writeByte(list.size());
            for (int p : list) out.writeInt(p);
        }
    }

    // ---- 구역 고르기와 비교 자료 ----

    static void stop(World.Client c, DataOutputStream out, SectionBufferBuilderPack buffers, Random random, int count) throws IOException {
        Object storage = World.get(c.level.getChunkSource(), "storage");
        int cx = (int)World.get(storage, "viewCenterX"), cz = (int)World.get(storage, "viewCenterZ"), r = (int)World.get(storage, "chunkRadius");
        List<SectionPos> plain = new ArrayList<>(), rich = new ArrayList<>(); // rich: 유체나 블록 엔티티가 있는 구역
        for (int z = cz - r; z <= cz + r; z++) for (int x = cx - r; x <= cx + r; x++) {
            LevelChunk chunk = c.level.getChunkSource().getChunk(x, z, false);
            if (chunk == null) continue;
            for (int i = 0; i < chunk.getSectionsCount(); i++) {
                if (chunk.getSection(i).hasOnlyAir()) continue;
                SectionPos p = SectionPos.of(x, chunk.getSectionYFromSectionIndex(i), z);
                boolean special = chunk.getSection(i).hasFluid() || chunk.getBlockEntities().keySet().stream().anyMatch(b -> b.getY() >> 4 == p.y());
                (special ? rich : plain).add(p);
            }
        }
        java.util.Collections.shuffle(plain, random);
        java.util.Collections.shuffle(rich, random);
        List<SectionPos> chosen = new ArrayList<>(rich.subList(0, Math.min(rich.size(), Math.max(count / 2, count - plain.size()))));
        chosen.addAll(plain.subList(0, Math.min(plain.size(), count - chosen.size())));
        out.writeByte('S');
        out.writeInt(c.played);
        out.writeInt(chosen.size());
        for (int i = 0; i < chosen.size(); i++) section(c, out, buffers, random, chosen.get(i), i);
    }

    static void section(World.Client c, DataOutputStream out, SectionBufferBuilderPack buffers, Random random, SectionPos at, int index) throws IOException {
        // 대부분은 기본 설정으로, 일부는 다른 설정으로
        boolean smooth = index % 10 != 3, cutout = index % 10 != 6;
        int blend = index % 20 == 9 ? 0 : index % 20 == 19 ? 7 : 2;
        LeavesBlock.setCutoutLeaves(cutout);
        World.set(c.minecraft.options, Options.class, "biomeBlendRadius", World.option(blend));
        c.level.clearTintCaches();
        float[] camera = {random.nextFloat() * 60 - 22, random.nextFloat() * 60 - 22, random.nextFloat() * 60 - 22};
        out.writeInt(at.x());
        out.writeInt(at.y());
        out.writeInt(at.z());
        out.writeByte((smooth ? 1 : 0) | (cutout ? 2 : 0));
        out.writeByte(blend);
        for (float f : camera) out.writeFloat(f);

        var region = new RenderRegionCache().createRegion(c.level, at.asLong());
        RandomSource picker = RandomSource.createThreadLocalInstance(0L);
        List<BlockStateModelPart> got = new ArrayList<>();
        List<Integer> picks = new ArrayList<>();
        long seeds = 0;
        for (BlockPos p : BlockPos.betweenClosed(at.origin(), at.origin().offset(15, 15, 15))) {
            BlockState s = region.getBlockState(p);
            if (s.isAir() || s.getRenderShape() != RenderShape.MODEL) continue;
            long seed = s.getSeed(p);
            seeds = World.mix(seeds, seed);
            picker.setSeed(seed);
            got.clear();
            models.get(s).collectParts(picker, got);
            List<Integer> ids = got.stream().map(part -> parts.computeIfAbsent(part, k -> { partList.add(k); return partList.size() - 1; })).toList();
            picks.add(choices.computeIfAbsent(ids, k -> choices.size()));
        }
        out.writeLong(seeds);
        out.writeInt(picks.size());
        for (int p : picks) out.writeShort(p);
        if (choices.size() > 65535) throw new IllegalStateException("모델 묶음이 너무 많음");

        SectionCompiler.Results made = new SectionCompiler(smooth, cutout, models, fluids, colors).compile(at, region, VertexSorting.byDistance(camera[0], camera[1], camera[2]), buffers);
        long open = 0;
        for (Direction a : Direction.values()) for (Direction b : Direction.values()) if (made.visibilitySet.visibilityBetween(a, b)) open |= 1L << a.ordinal() + b.ordinal() * 6;
        out.writeLong(open);
        out.writeInt(made.blockEntities.size());
        for (BlockEntity e : made.blockEntities) out.writeLong(e.getBlockPos().asLong());
        totals[0]++;
        totals[3] += made.blockEntities.size();
        for (ChunkSectionLayer layer : ChunkSectionLayer.values()) {
            MeshData mesh = made.renderedLayers.get(layer);
            if (mesh == null) {
                out.writeInt(0);
                continue;
            }
            ByteBuffer v = mesh.vertexBuffer().duplicate().order(ByteOrder.LITTLE_ENDIAN);
            int quads = mesh.drawState().vertexCount() / 4;
            // SectionBufferBuilder: 면마다 32바이트, 그 뒤에 나눠 쓰는 모양들. 모양의 번호 대신 내용을 견준다. 쓰지 않는 칸은 지우지 않은 메모리라 뺀다
            if (layer.vertexBufferFaceSize() != 32 || layer.vertexBufferBakedFaceSize() != 128) throw new IllegalStateException("면의 크기가 바뀜");
            out.writeInt(quads);
            totals[1] += quads;
            for (int q = 0; q < quads; q++) {
                int face = v.position() + q * 32, shape = v.position() + quads * 32 + v.getInt(face + 20) * 128;
                long h = World.mix(0, v.getInt(face) & 0xffffffffL);
                h = World.mix(h, v.getInt(face + 4) >>> 8);
                h = World.mix(h, v.getInt(face + 8) & 0xffffffffL);
                h = World.mix(h, v.getLong(face + 12));
                for (int k = 0; k < 20; k++) h = World.mix(h, v.getInt(shape + k / 5 * 32 + k % 5 * 4) & 0xffffffffL);
                out.writeInt((int)(h >>> 32));
            }
            if (layer != ChunkSectionLayer.TRANSLUCENT) continue;
            totals[2] += quads;
            ByteBuffer order = mesh.indexBuffer().duplicate();
            out.writeInt(order.remaining());
            long h = 0;
            while (order.hasRemaining()) h = World.mix(h, order.get() & 255);
            CompactVectorArray centers = made.transparencyState.centroids();
            Vector3f p = new Vector3f();
            for (int q = 0; q < quads; q++) for (float f : new float[]{centers.get(q, p).x, p.y, p.z}) h = World.mix(h, Float.floatToRawIntBits(f) & 0xffffffffL);
            out.writeLong(h);
        }
        made.release();
        buffers.clearAll();
    }
}
