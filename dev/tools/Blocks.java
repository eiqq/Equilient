import it.unimi.dsi.fastutil.objects.Reference2IntOpenHashMap;
import java.lang.reflect.Method;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.BitSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Random;
import java.util.StringJoiner;
import java.util.stream.Collectors;
import java.util.stream.IntStream;
import net.minecraft.SharedConstants;
import net.minecraft.client.color.block.BlockColors;
import net.minecraft.client.color.block.BlockTintSource;
import net.minecraft.client.renderer.BiomeColors;
import net.minecraft.client.renderer.block.BlockAndTintGetter;
import net.minecraft.core.BlockPos;
import net.minecraft.core.Direction;
import net.minecraft.core.Registry;
import net.minecraft.core.RegistryAccess;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.repository.ServerPacksSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.tags.BlockTags;
import net.minecraft.tags.TagLoader;
import net.minecraft.util.Mth;
import net.minecraft.world.level.CardinalLighting;
import net.minecraft.world.level.ColorResolver;
import net.minecraft.world.level.EmptyBlockGetter;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.EntityBlock;
import net.minecraft.world.level.block.HalfTransparentBlock;
import net.minecraft.world.level.block.IceBlock;
import net.minecraft.world.level.block.LeavesBlock;
import net.minecraft.world.level.block.RenderShape;
import net.minecraft.world.level.block.entity.BlockEntity;
import net.minecraft.world.level.block.entity.BlockEntityType;
import net.minecraft.world.level.block.state.BlockBehaviour;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.lighting.LevelLightEngine;
import net.minecraft.world.level.material.Fluid;
import net.minecraft.world.level.material.FluidState;
import net.minecraft.world.level.material.Fluids;
import net.minecraft.world.phys.AABB;
import net.minecraft.world.phys.Vec3;
import net.minecraft.world.phys.shapes.BooleanOp;
import net.minecraft.world.phys.shapes.CollisionContext;
import net.minecraft.world.phys.shapes.Shapes;
import net.minecraft.world.phys.shapes.VoxelShape;

/**
 * 블록 상태마다의 사실(빛, 가림, 충돌, 유체, 색 ...)을 진짜 바닐라에서 뽑는다. 읽는 쪽은 src/blocks.cpp.  사용: Blocks data/blocks.tsv
 * 모양 계산(VoxelShape)을 C++ 로 옮기지 않으려고, 서로 다른 면끼리의 판정을 미리 다 계산해 표로 적는다.
 */
public class Blocks {
    static final Direction[] DIRS = Direction.values();
    static final BlockPos ZERO = BlockPos.ZERO;
    static final EmptyBlockGetter EMPTY = EmptyBlockGetter.INSTANCE;
    // 자리에 따라 달라지는 것(흔들림, 씨앗)을 알아보려고 물어보는 자리. 음수와 짝홀을 섞는다
    static final BlockPos[] PROBES = {new BlockPos(3, 70, -5), new BlockPos(-118, -33, 1027), new BlockPos(40001, 12, 7), new BlockPos(-6, 201, -900)};

    static final Map<String, Integer> boxes = new LinkedHashMap<>(), faces = new LinkedHashMap<>(), tints = new LinkedHashMap<>(), kinds = new LinkedHashMap<>();
    static final List<VoxelShape> faceShapes = new ArrayList<>();
    static final Reference2IntOpenHashMap<VoxelShape> faceIds = new Reference2IntOpenHashMap<>();
    static int[] sizes;
    static final int[] usedFrom = new int[1 << 16]; // 면마다 어느 방향에서 쓰였는가

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        try (var data = vanillaData()) {
            TagLoader.loadTagsForExistingRegistries(data, RegistryAccess.fromRegistryOfRegistries(BuiltInRegistries.REGISTRY)).forEach(Registry.PendingTags::apply);
        }
        LeavesBlock.setCutoutLeaves(true); // 꺼졌을 때의 규칙(잎끼리는 안 그림)은 C++ 쪽 설정으로 더한다
        List<BlockState> states = new ArrayList<>();
        Block.BLOCK_STATE_REGISTRY.forEach(states::add);
        shapeId(Shapes.empty());
        shapeId(Shapes.block());
        faceId(Shapes.empty());
        faceId(Shapes.block());
        int[][] skipRow = new int[states.size()][];
        int[] skipColumn = new int[states.size()];
        List<String> out = new ArrayList<>(skipTable(states, skipRow, skipColumn));

        Method horizontal = BlockBehaviour.class.getDeclaredMethod("getMaxHorizontalOffset"), vertical = BlockBehaviour.class.getDeclaredMethod("getMaxVerticalOffset");
        horizontal.setAccessible(true);
        vertical.setAccessible(true);
        BlockColors colors = BlockColors.createDefault();
        List<Integer> stateKinds = new ArrayList<>();
        List<String> blockRows = new ArrayList<>();
        for (Block b : BuiltInRegistries.BLOCK) {
            var keeps = BuiltInRegistries.BLOCK.stream().filter(old -> old != b && b instanceof EntityBlock && old instanceof EntityBlock
                && b.defaultBlockState().shouldChangedStateKeepBlockEntity(old.defaultBlockState())).map(old -> "" + BuiltInRegistries.BLOCK.getId(old));
            List<BlockState> own = b.getStateDefinition().getPossibleStates();
            blockRows.add(row("block", BuiltInRegistries.BLOCK.getKey(b), Block.getId(own.getFirst()), own.size(), Block.getId(b.defaultBlockState()),
                b.getFriction(), b.getSpeedFactor(), b.getJumpFactor(), b.getBounceRestitution(), b.getFallDistanceReduction(), b.defaultDestroyTime(),
                blockEntityType(b), b instanceof EntityBlock ? 1 : 0, keeps.collect(Collectors.joining(","))));
        }
        for (BlockState s : states) {
            Block b = s.getBlock();
            int id = stateKinds.size();
            FluidState f = s.getFluidState();
            long flags = 0;
            boolean[] bits = {s.isAir(), s.isSolidRender(), s.emissiveRendering(), s.useShapeForLightOcclusion(), s.canOcclude() && s.useShapeForLightOcclusion(),
                s.isCollisionShapeFullBlock(EMPTY, ZERO), s.getRenderShape() == RenderShape.MODEL, s.isSolid(), b instanceof LeavesBlock,
                b instanceof HalfTransparentBlock || b instanceof LeavesBlock, b instanceof IceBlock, s.is(BlockTags.BLOCKS_FLUID_FLOW), s.hasLargeCollisionShape(),
                s.canBeReplaced(), s.isSuffocating(EMPTY, ZERO), s.isViewBlocking(EMPTY, ZERO, new AABB(ZERO)), s.requiresCorrectToolForDrops(), s.shouldSpawnTerrainParticles(),
                f.isSource(), !f.isEmpty() && f.hasProperty(net.minecraft.world.level.material.FlowingFluid.FALLING) && f.getValue(net.minecraft.world.level.material.FlowingFluid.FALLING), b.hasDynamicShape(),
                net.minecraft.world.level.levelgen.Heightmap.Types.MOTION_BLOCKING.isOpaque().test(s)};
            for (int i = 0; i < bits.length; i++) if (bits[i]) flags |= 1L << i;
            int sturdy = 0;
            for (Direction d : DIRS) if (s.isFaceSturdy(EMPTY, ZERO, d)) sturdy |= 1 << d.ordinal();
            // 흔들림: 가로만 / 세로까지. 모양이 흔들림을 따라가면 흔들리기 전 모양을 적는다
            int offset = !s.hasOffsetFunction() ? 0 : IntStream.range(0, PROBES.length).anyMatch(i -> s.getOffset(PROBES[i]).y != 0) ? 2 : 1;
            boolean moves = offset != 0 && s.getShape(EMPTY, PROBES[0]) != s.getShape(EMPTY, PROBES[1]) && !same(s.getShape(EMPTY, PROBES[0]), s.getShape(EMPTY, PROBES[1]));
            VoxelShape collision = s.getCollisionShape(EMPTY, ZERO, CollisionContext.empty()), outline = s.getShape(EMPTY, ZERO, CollisionContext.empty());
            if (moves) {
                Vec3 back = s.getOffset(ZERO).scale(-1);
                collision = collision.isEmpty() ? collision : collision.move(back);
                outline = outline.move(back);
                for (BlockPos p : PROBES) if (!same(outline.move(s.getOffset(p)), s.getShape(EMPTY, p))) throw new IllegalStateException("모양이 흔들림을 따르지 않음 " + s);
            }
            StringJoiner kind = new StringJoiner("\t");
            kind.add(Long.toHexString(flags)).add("" + s.getLightEmission()).add("" + s.getLightDampening()).add("" + s.getShadeBrightness(EMPTY, ZERO)).add("" + sturdy);
            for (Direction d : DIRS) {
                int face = faceId(s.getFaceOcclusionShape(d));
                usedFrom[face] |= 1 << d.ordinal();
                kind.add("" + face);
            }
            for (Direction d : DIRS) kind.add("" + skipRow[id][d.ordinal()]);
            kind.add("" + skipColumn[id]).add("" + fluid(f.getType())).add("" + f.getAmount()).add("" + f.getOwnHeight());
            kind.add("" + (moves ? offset + 2 : offset)).add("" + (offset == 0 ? 0.0F : (float)horizontal.invoke(b))).add("" + (offset == 2 ? (float)vertical.invoke(b) : 0.0F));
            kind.add("" + shapeId(collision)).add("" + shapeId(outline)).add("" + intern(tints, tint(colors.getTintSources(s), s))).add(seedOffset(s));
            stateKinds.add(intern(kinds, kind.toString()));
        }
        faceTables(out);
        boxes.forEach((k, v) -> out.add(row("box", v, k)));
        tints.forEach((k, v) -> out.add(row("tint", v, k)));
        out.addAll(blockRows);
        kinds.forEach((k, v) -> out.add(row("kind", v, k)));
        StringJoiner runs = new StringJoiner(",");
        for (int i = 0, j; i < stateKinds.size(); i = j) {
            for (j = i; j < stateKinds.size() && stateKinds.get(j).equals(stateKinds.get(i)); ) j++;
            runs.add(stateKinds.get(i) + "*" + (j - i));
        }
        out.add(row("states", states.size(), runs));
        lighting(out);
        out.addFirst(row("sizes", sizes[0], sizes[1], faces.size()));
        Files.writeString(Path.of(args[0]), String.join("\n", out) + "\n"); // 줄 끝은 LF
        System.out.printf("블록 %d개, 상태 %d개 -> 종류 %d, 모양 %d, 가림 면 %d, 색 %d, 줄 %d%n", blockRows.size(), states.size(), kinds.size(), boxes.size(), faces.size(), tints.size(), out.size());
        System.exit(0);
    }

    // 면의 밝기(CardinalLighting)와 부드러운 그늘의 이웃·무게 표(BlockModelLighter 의 숨은 열거형)
    static void lighting(List<String> out) throws Exception {
        for (var type : CardinalLighting.Type.values())
            out.add(row("shade", type.getSerializedName(), java.util.Arrays.stream(DIRS).map(d -> "" + type.get().byFace(d)).collect(Collectors.joining("\t"))));
        String owner = "net.minecraft.client.renderer.block.BlockModelLighter$";
        Class<?> adjacency = Class.forName(owner + "AdjacencyInfo"), remap = Class.forName(owner + "AmbientVertexRemap"), size = Class.forName(owner + "SizeInfo");
        for (Direction d : DIRS) {
            StringJoiner line = new StringJoiner("\t");
            line.add("ao").add("" + d.ordinal());
            Object info = facing(adjacency, d), order = facing(remap, d);
            for (Object corner : (Object[])read(adjacency, info, "corners")) line.add("" + ((Direction)corner).ordinal());
            if (!(boolean)read(adjacency, info, "doNonCubicWeight")) throw new IllegalStateException("무게를 안 쓰는 면이 생김");
            for (int v = 0; v < 4; v++) for (Object weight : (Object[])read(adjacency, info, "vert" + v + "Weights")) line.add("" + read(size, weight, "index"));
            for (int v = 0; v < 4; v++) line.add("" + read(remap, order, "vert" + v));
            out.add(line.toString());
        }
    }

    static Object facing(Class<?> c, Direction d) throws Exception {
        Method m = c.getDeclaredMethod("fromFacing", Direction.class);
        m.setAccessible(true);
        return m.invoke(null, d);
    }

    static Object read(Class<?> c, Object from, String name) throws Exception {
        var f = c.getDeclaredField(name);
        f.setAccessible(true);
        return f.get(from);
    }

    static MultiPackResourceManager vanillaData() {
        var repository = ServerPacksSource.createVanillaTrustedRepository();
        repository.reload();
        repository.setSelected(List.of("vanilla"));
        return new MultiPackResourceManager(PackType.SERVER_DATA, repository.openAllSelected());
    }

    static String row(Object... cells) {
        return java.util.Arrays.stream(cells).map(String::valueOf).collect(Collectors.joining("\t"));
    }

    // 상태가 놓이면 저절로 생기는 블록 엔티티의 종류. 없으면 -1 (움직이는 피스톤은 따로 만들어 넣는 것이라 -1)
    static int blockEntityType(Block b) {
        if (!(b instanceof EntityBlock e)) return -1;
        try {
            if (e.newBlockEntity(ZERO, b.defaultBlockState()) == null) return -1;
        } catch (LinkageError notBound) { // 보관함(vault)은 서버가 아이템 구성요소를 줘야 만들어진다. 만들어지는 것은 맞다
        }
        List<BlockEntityType<?>> types = BuiltInRegistries.BLOCK_ENTITY_TYPE.stream().filter(t -> t.isValid(b.defaultBlockState())).toList();
        if (types.size() != 1) throw new IllegalStateException("블록 엔티티 종류가 하나가 아님 " + b + types);
        return BuiltInRegistries.BLOCK_ENTITY_TYPE.getId(types.getFirst());
    }

    static int intern(Map<String, Integer> table, String key) {
        return table.computeIfAbsent(key, k -> table.size());
    }

    static boolean same(VoxelShape a, VoxelShape b) {
        return a.isEmpty() == b.isEmpty() && (a.isEmpty() || !Shapes.joinIsNotEmpty(a, b, BooleanOp.NOT_SAME));
    }

    static String geometry(VoxelShape s) {
        return s.optimize().toAabbs().stream().map(b -> b.minX + "," + b.minY + "," + b.minZ + "," + b.maxX + "," + b.maxY + "," + b.maxZ).collect(Collectors.joining(";"));
    }

    static int shapeId(VoxelShape s) {
        return intern(boxes, geometry(s));
    }

    // 바닐라는 "같은 물건인가"(==)로 빈 면과 꽉 찬 면을 가르므로, 크기만 꽉 찬 다른 물건과 섞이지 않게 한다
    static int faceId(VoxelShape s) {
        return faceIds.computeIfAbsent(s, k -> {
            String key = s == Shapes.empty() ? "empty" : s == Shapes.block() ? "block" : geometry(s);
            int id = intern(faces, key);
            if (id == faceShapes.size()) faceShapes.add(s);
            return id;
        });
    }

    static String hex(BitSet bits) {
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < bits.length(); i += 4) b.append(Character.forDigit((bits.get(i) ? 1 : 0) | (bits.get(i + 1) ? 2 : 0) | (bits.get(i + 2) ? 4 : 0) | (bits.get(i + 3) ? 8 : 0), 16));
        return b.toString();
    }

    // skipRendering(이쪽, 저쪽, 방향)이 참인 짝: 이쪽은 (상태, 방향)마다 줄, 저쪽은 상태마다 칸
    static List<String> skipTable(List<BlockState> states, int[][] row, int[] column) throws Exception {
        Map<BitSet, Integer> rows = new LinkedHashMap<>();
        rows.put(new BitSet(), 0);
        for (int i = 0; i < states.size(); i++) {
            BlockState s = states.get(i);
            row[i] = new int[6];
            Class<?> owner = s.getBlock().getClass();
            while (java.util.Arrays.stream(owner.getDeclaredMethods()).noneMatch(m -> m.getName().equals("skipRendering"))) owner = owner.getSuperclass();
            if (owner == BlockBehaviour.class) continue;
            for (Direction d : DIRS) {
                BitSet hidden = new BitSet();
                for (int j = 0; j < states.size(); j++) if (s.skipRendering(states.get(j), d)) hidden.set(j);
                row[i][d.ordinal()] = rows.computeIfAbsent(hidden, k -> rows.size());
            }
        }
        List<BitSet> list = List.copyOf(rows.keySet());
        Map<BitSet, Integer> columns = new LinkedHashMap<>();
        columns.put(new BitSet(), 0);
        for (int j = 0; j < states.size(); j++) {
            BitSet in = new BitSet();
            for (int r = 0; r < list.size(); r++) if (list.get(r).get(j)) in.set(r);
            column[j] = columns.computeIfAbsent(in, k -> columns.size());
        }
        List<String> out = new ArrayList<>();
        sizes = new int[]{list.size(), columns.size()};
        List<BitSet> cols = List.copyOf(columns.keySet());
        for (int r = 0; r < list.size(); r++) {
            BitSet bits = new BitSet();
            for (int c = 0; c < cols.size(); c++) if (cols.get(c).get(r)) bits.set(c);
            out.add(row("skip", r, hex(bits)));
        }
        return out;
    }

    // face: 위아래 면으로서 꽉 찼는가, 옆면으로서 바닥부터 어느 높이까지 빈틈없이 막는가(X, Z) + hide, merge 표
    static void faceTables(List<String> out) {
        for (int a = 0; a < faceShapes.size(); a++) {
            VoxelShape s = faceShapes.get(a);
            BitSet hide = new BitSet(), merge = new BitSet();
            for (int b = 0; b < faceShapes.size(); b++) {
                if (!Shapes.joinIsNotEmpty(s, faceShapes.get(b), BooleanOp.ONLY_FIRST)) hide.set(b);
                if (Shapes.faceShapeOccludes(s, faceShapes.get(b))) merge.set(b);
            }
            out.add(row("face", a, covered(a, Direction.DOWN, Direction.UP), covered(a, Direction.WEST, Direction.EAST), covered(a, Direction.NORTH, Direction.SOUTH), hex(hide), hex(merge)));
        }
    }

    // d 쪽 면은 언제나 "반대쪽에서 다가오는 유체"를 가리는 데 쓰인다. 두 방향에서 다 쓰이는 면이면 답이 같아야 한다
    static double covered(int face, Direction... from) {
        double[] answers = java.util.Arrays.stream(from).filter(d -> (usedFrom[face] >> d.ordinal() & 1) != 0).mapToDouble(d -> covered(faceShapes.get(face), d.getOpposite())).distinct().toArray();
        if (answers.length > 1) throw new IllegalStateException("방향에 따라 다름 " + geometry(faceShapes.get(face)));
        return answers.length == 0 ? 0 : answers[0];
    }

    static double covered(VoxelShape s, Direction d) {
        if (s.isEmpty()) return 0;
        if (d.getAxis() == Direction.Axis.Y) { // 위아래: 높이와 상관없이 다 막거나 아니거나
            boolean full = Shapes.blockOccludes(Shapes.block(), s, d);
            if (d == Direction.DOWN && full != occludes(s, d, 0.8888889F)) throw new IllegalStateException("위아래 판정이 높이에 따라 다름");
            return full ? 1 : 0;
        }
        double best = 0;
        for (AABB b : s.toAabbs()) for (double h : new double[]{b.minY, b.maxY}) if (h > best && h <= 1 && occludes(s, d, h)) best = h;
        Random random = new Random(1);
        for (int i = 0; i < 400; i++) { // 이 한 숫자로 아무 높이나 맞게 답하는지 확인한다
            float h = i < 40 ? (float)best + (i - 20) * Math.ulp((float)best) : 0.02F + random.nextFloat() * 0.98F;
            if (h > 0.01F && h <= 1 && occludes(s, d, h) != h <= best + 1.0E-7) throw new IllegalStateException("높이 판정이 다름 " + geometry(s) + " " + d + " " + h + " " + best);
        }
        return best;
    }

    static boolean occludes(VoxelShape occluder, Direction d, double height) {
        return Shapes.blockOccludes(Shapes.box(0, 0, 0, 1, height, 1), occluder, d);
    }

    static int fluid(Fluid f) {
        return f == Fluids.EMPTY ? 0 : Fluids.WATER.isSame(f) ? 1 : Fluids.LAVA.isSame(f) ? 2 : 3;
    }

    // 색 칸마다 "종류:색 또는 y 차이". 바이옴 색을 물어보면 무엇을 어디서 물었는지 적어 둔다
    static String tint(List<BlockTintSource> sources, BlockState s) {
        Map<ColorResolver, Integer> resolvers = Map.of(BiomeColors.GRASS_COLOR_RESOLVER, 1, BiomeColors.FOLIAGE_COLOR_RESOLVER, 2, BiomeColors.DRY_FOLIAGE_COLOR_RESOLVER, 3, BiomeColors.WATER_COLOR_RESOLVER, 4);
        return sources.stream().map(t -> {
            String[] asked = {null};
            BlockPos at = PROBES[1];
            BlockAndTintGetter probe = new BlockAndTintGetter() {
                @Override public CardinalLighting cardinalLighting() { return CardinalLighting.DEFAULT; }
                @Override public LevelLightEngine getLightEngine() { return LevelLightEngine.EMPTY; }
                @Override public BlockEntity getBlockEntity(BlockPos p) { return null; }
                @Override public BlockState getBlockState(BlockPos p) { return s; }
                @Override public FluidState getFluidState(BlockPos p) { return s.getFluidState(); }
                @Override public int getHeight() { return 384; }
                @Override public int getMinY() { return -64; }
                @Override public int getBlockTint(BlockPos p, ColorResolver r) {
                    if (p.getX() != at.getX() || p.getZ() != at.getZ() || asked[0] != null) throw new IllegalStateException("모르는 색 규칙 " + s);
                    asked[0] = resolvers.get(r) + ":" + (p.getY() - at.getY());
                    return 0x123456;
                }
            };
            int color = t.colorInWorld(s, probe, at);
            if (asked[0] != null && color != 0x123456) throw new IllegalStateException("색을 더 바꿈 " + s);
            return asked[0] != null ? asked[0] : "0:" + color;
        }).collect(Collectors.joining(","));
    }

    // 모델 고르기 씨앗은 어느 자리의 것인가 (문·침대·키 큰 풀은 반대쪽 반의 자리를 쓴다)
    static String seedOffset(BlockState s) {
        for (int dy = 0; dy >= -1; dy--) for (int dx = -1; dx <= 1; dx++) for (int dz = -1; dz <= 1; dz++) {
            int x = dx, y = dy, z = dz;
            if (java.util.Arrays.stream(PROBES).allMatch(p -> s.getSeed(p) == Mth.getSeed(p.getX() + x, p.getY() + y, p.getZ() + z))) return String.format(Locale.ROOT, "%d,%d,%d", x, y, z);
        }
        throw new IllegalStateException("모르는 씨앗 규칙 " + s);
    }
}
