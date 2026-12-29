import io.netty.buffer.ByteBuf;
import io.netty.buffer.Unpooled;
import it.unimi.dsi.fastutil.longs.LongOpenHashSet;
import it.unimi.dsi.fastutil.objects.Object2IntOpenHashMap;
import it.unimi.dsi.fastutil.shorts.ShortArraySet;
import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.lang.reflect.Field;
import java.lang.reflect.Modifier;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.BitSet;
import java.util.List;
import java.util.Map;
import java.util.Random;
import java.util.Set;
import java.util.function.Predicate;
import net.minecraft.SharedConstants;
import net.minecraft.client.Minecraft;
import net.minecraft.client.OptionInstance;
import net.minecraft.client.Options;
import net.minecraft.client.SectionUpdateTracker;
import net.minecraft.client.ClientClockManager;
import net.minecraft.client.multiplayer.ClientDebugSubscriber;
import net.minecraft.client.multiplayer.ClientLevel;
import net.minecraft.client.multiplayer.ClientPacketListener;
import net.minecraft.client.multiplayer.ClientRegistryLayer;
import net.minecraft.client.multiplayer.KnownPacksManager;
import net.minecraft.client.multiplayer.RegistryDataCollector;
import net.minecraft.client.renderer.blockentity.BlockEntityRenderDispatcher;
import net.minecraft.client.renderer.extract.LevelExtractor;
import net.minecraft.client.resources.model.ModelManager;
import net.minecraft.core.BlockPos;
import net.minecraft.core.Holder;
import net.minecraft.core.RegistryAccess;
import net.minecraft.core.SectionPos;
import net.minecraft.core.registries.Registries;
import net.minecraft.network.PacketProcessor;
import net.minecraft.network.RegistryFriendlyByteBuf;
import net.minecraft.network.VarInt;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.network.protocol.Packet;
import net.minecraft.network.protocol.common.ClientboundUpdateTagsPacket;
import net.minecraft.network.protocol.configuration.ClientboundRegistryDataPacket;
import net.minecraft.network.protocol.configuration.ClientboundSelectKnownPacks;
import net.minecraft.network.protocol.configuration.ConfigurationProtocols;
import net.minecraft.network.protocol.game.*;
import net.minecraft.server.Bootstrap;
import net.minecraft.sounds.SoundEvent;
import net.minecraft.sounds.SoundSource;
import net.minecraft.world.Difficulty;
import net.minecraft.world.entity.Entity;
import net.minecraft.world.level.ChunkPos;
import net.minecraft.world.level.LevelHeightAccessor;
import net.minecraft.world.level.LightLayer;
import net.minecraft.world.level.biome.Biome;
import net.minecraft.world.level.block.*;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.entity.BlockEntity;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.chunk.DataLayer;
import net.minecraft.world.level.chunk.LevelChunk;
import net.minecraft.world.level.chunk.LevelChunkSection;
import net.minecraft.world.level.chunk.PalettedContainer;
import net.minecraft.world.level.levelgen.Heightmap;
import net.minecraft.world.level.lighting.LayerLightEventListener;
import net.minecraft.world.level.lighting.LightEngine;

/**
 * 정답지: 받아 적은 패킷을 진짜 ClientPacketListener 의 처리기에 넣어 진짜 ClientLevel(청크, 빛 엔진, 바이옴)을 만들고, 칸마다 해시를 적는다.
 *   World check <캡처> <정답> <간격> 간격은 비교 지점 사이의 패킷 수. src/app/verify_world.cpp 가 같은 캡처를 C++ World 에 넣고 비교한다
 *   World synth <캡처> <새 캡처>     모든 블록 상태, 아무 빛, 아무 바이옴이 섞인 가짜 월드를 바닐라 코덱으로 적는다 (설정 단계는 캡처의 것)
 */
public class World {
    static final int PACKETS_PER_FRAME = 16; // 이만큼 처리할 때마다 한 프레임 (ClientLevel.update). C++ 쪽도 같은 곳에서 넘긴다

    public static void main(String[] args) throws Exception {
        boot();
        Stubs.fill();
        if (args[0].equals("synth")) new Synthetic(Path.of(args[1]), Path.of(args[2])).write();
        else check(Path.of(args[1]), Path.of(args[2]), Integer.parseInt(args[3]));
        System.exit(0);
    }

    static void boot() {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        Set<String> names = Set.of("login", "respawn", "level_chunk_with_light", "light_update", "block_update", "section_blocks_update", "forget_level_chunk",
            "chunks_biomes", "set_chunk_cache_center", "set_chunk_cache_radius", "block_entity_data");
        GameProtocols.CLIENTBOUND_TEMPLATE.details().listPackets((type, id) -> {
            if (names.contains(type.id().getPath())) WORLD_PACKETS.set(id);
            if (type.id().getPath().equals("respawn")) respawnId = id;
        });
        if (WORLD_PACKETS.cardinality() != names.size()) throw new IllegalStateException("패킷 이름이 바뀜");
    }

    // ---- 화면 없는 진짜 클라이언트 ----

    static final sun.misc.Unsafe UNSAFE;
    static {
        try {
            Field f = sun.misc.Unsafe.class.getDeclaredField("theUnsafe");
            f.setAccessible(true);
            UNSAFE = (sun.misc.Unsafe)f.get(null);
        } catch (ReflectiveOperationException e) {
            throw new ExceptionInInitializerError(e);
        }
    }

    @SuppressWarnings("unchecked")
    static <T> T allocate(Class<T> c) {
        try {
            return (T)UNSAFE.allocateInstance(c);
        } catch (InstantiationException e) {
            throw new IllegalStateException(e);
        }
    }

    static Field field(Class<?> c, String name) throws NoSuchFieldException {
        for (Class<?> k = c; k != null; k = k.getSuperclass())
            for (Field f : k.getDeclaredFields())
                if (f.getName().equals(name)) return f;
        throw new NoSuchFieldException(c + "." + name);
    }

    static void set(Object target, Class<?> c, String name, Object value) {
        try {
            Field f = field(c, name);
            Object base = Modifier.isStatic(f.getModifiers()) ? UNSAFE.staticFieldBase(f) : target;
            long at = Modifier.isStatic(f.getModifiers()) ? UNSAFE.staticFieldOffset(f) : UNSAFE.objectFieldOffset(f);
            if (f.getType() == int.class) UNSAFE.putInt(base, at, (int)value);
            else UNSAFE.putObject(base, at, value);
        } catch (NoSuchFieldException e) {
            throw new IllegalStateException(e);
        }
    }

    static Object get(Object target, String name) {
        try {
            Field f = field(target.getClass(), name);
            f.setAccessible(true);
            return f.get(target);
        } catch (ReflectiveOperationException e) {
            throw new IllegalStateException(e);
        }
    }

    static OptionInstance<?> option(Object value) {
        OptionInstance<?> o = allocate(OptionInstance.class);
        set(o, OptionInstance.class, "value", value);
        return o;
    }

    /** 화면·소리·입력은 빈 껍데기로 두고, 패킷 처리기와 월드만 진짜로 쓴다 */
    static class Client {
        final Minecraft minecraft = allocate(Minecraft.class);
        final ClientPacketListener listener = allocate(ClientPacketListener.class);
        final LongOpenHashSet dirty = new LongOpenHashSet();
        final LevelExtractor extractor = allocate(LevelExtractor.class);
        final KnownPacksManager known = new KnownPacksManager();
        RegistryDataCollector registries = new RegistryDataCollector();
        RegistryAccess.Frozen access;
        StreamCodec<ByteBuf, Packet<? super ClientGamePacketListener>> play;
        ClientLevel level;
        int chunkRadius, played;

        Client() {
            ModelManager models = allocate(ModelManager.class);
            Object2IntOpenHashMap<BlockState> groups = new Object2IntOpenHashMap<>();
            groups.defaultReturnValue(-1); // 모양 묶음을 모르면 언제나 다시 그린다 (blockChanged 가 어차피 같은 구역을 더럽힌다)
            set(models, ModelManager.class, "modelGroups", groups);
            Options options = allocate(Options.class);
            set(options, Options.class, "biomeBlendRadius", option(2));
            BlockEntityRenderDispatcher dispatcher = allocate(BlockEntityRenderDispatcher.class);
            set(dispatcher, BlockEntityRenderDispatcher.class, "renderers", Map.of());
            set(extractor, LevelExtractor.class, "minecraft", minecraft);
            set(minecraft, Minecraft.class, "instance", minecraft);
            set(minecraft, Minecraft.class, "options", options);
            set(minecraft, Minecraft.class, "modelManager", models);
            set(minecraft, Minecraft.class, "blockEntityRenderDispatcher", dispatcher);
            set(minecraft, Minecraft.class, "levelExtractor", extractor);
            set(minecraft, Minecraft.class, "packetProcessor", new PacketProcessor(Thread.currentThread()));
            set(listener, ClientPacketListener.class, "minecraft", minecraft);
            set(listener, ClientPacketListener.class, "clockManager", new ClientClockManager());
            set(listener, ClientPacketListener.class, "debugSubscriber", new ClientDebugSubscriber(listener, null));
        }

        // 캡처 한 줄. 게임 단계의 패킷이면 참
        boolean feed(int state, int id, byte[] body) throws IOException {
            if (state == 0) return false;
            ByteBuf buf = Unpooled.buffer();
            VarInt.write(buf, id);
            buf.writeBytes(body);
            if (state == 1) {
                Packet<?> p = ConfigurationProtocols.CLIENTBOUND.codec().decode(buf);
                if (p instanceof ClientboundSelectKnownPacks k) known.trySelectingPacks(k.knownPacks());
                if (p instanceof ClientboundRegistryDataPacket r) registries.appendContents(r.registry(), r.entries());
                if (p instanceof ClientboundUpdateTagsPacket t) registries.appendTags(t.tags());
                return false;
            }
            if (play == null) {
                try (var data = known.createResourceManager()) {
                    access = registries.collectGameRegistries(data, ClientRegistryLayer.createRegistryAccess().compositeAccess(), false);
                }
                play = GameProtocols.CLIENTBOUND_TEMPLATE.bind(RegistryFriendlyByteBuf.decorator(access)).codec();
                set(listener, ClientPacketListener.class, "registryAccess", access);
            }
            played++;
            if (WORLD_PACKETS.get(id)) handle(play.decode(buf));
            return true;
        }

        void handle(Packet<? super ClientGamePacketListener> p) {
            if (p instanceof ClientboundLoginPacket login) {
                chunkRadius = login.chunkRadius();
                enter(login.commonPlayerSpawnInfo());
            } else if (p instanceof ClientboundRespawnPacket respawn) {
                if (respawn.commonPlayerSpawnInfo().dimension() != level.dimension()) enter(respawn.commonPlayerSpawnInfo());
            } else if (p instanceof ClientboundSetChunkCacheRadiusPacket radius) { // 처리기가 설정 화면도 건드려서 그 안의 두 줄만 한다
                chunkRadius = radius.getRadius();
                level.getChunkSource().updateViewRadius(chunkRadius);
            } else {
                p.handle(listener);
            }
        }

        // ClientPacketListener.handleLogin, handleRespawn 에서 월드를 만드는 줄
        void enter(CommonPlayerSpawnInfo info) {
            level = new ClientLevel(listener, new ClientLevel.ClientLevelData(Difficulty.NORMAL, false, info.isFlat()), info.dimension(), info.dimensionType(),
                chunkRadius, 8, extractor, info.seaLevel()) {
                // 신호기 같은 블록 엔티티는 사라질 때 소리를 낸다. 소리 장치가 없으니 아무것도 안 한다
                @Override public void playSeededSound(Entity except, double x, double y, double z, Holder<SoundEvent> sound, SoundSource source, float volume, float pitch, long seed) { }
                @Override public void playSeededSound(Entity except, Entity from, Holder<SoundEvent> sound, SoundSource source, float volume, float pitch, long seed) { }
            };
            set(listener, ClientPacketListener.class, "level", level);
            set(minecraft, Minecraft.class, "level", level);
            set(extractor, LevelExtractor.class, "level", level);
            dirty.clear();
            LevelHeightAccessor height = level;
            set(extractor, LevelExtractor.class, "sectionUpdateTracker", new SectionUpdateTracker(height, 0) {
                @Override public void setDirty(int x, int y, int z, boolean playerChanged) {
                    if (y >= height.getMinSectionY() && y <= height.getMaxSectionY()) dirty.add(SectionPos.asLong(x, y, z));
                }
            });
        }
    }

    static final BitSet WORLD_PACKETS = new BitSet();
    static int respawnId;

    interface Each { void accept(int state, int id, byte[] body) throws IOException; }

    static void readCapture(Path capture, Each each) throws IOException {
        try (DataInputStream in = new DataInputStream(new BufferedInputStream(Files.newInputStream(capture), 1 << 16))) {
            for (int state; (state = in.read()) >= 0; ) {
                int id = in.readInt();
                each.accept(state, id, in.readNBytes(in.readInt()));
            }
        }
    }

    // ---- 정답지 ----

    static long mix(long h, long v) {
        h = (h ^ v) * 0x9E3779B97F4A7C15L;
        return h ^ h >>> 29;
    }

    static void check(Path capture, Path answers, int every) throws IOException {
        Client c = new Client();
        int[] counts = new int[2];
        try (DataOutputStream out = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(answers), 1 << 16))) {
            out.writeInt(every);
            readCapture(capture, (state, id, body) -> {
                if (state == 2 && id == respawnId && c.level != null) { // 차원이 바뀌기 직전
                    checkpoint(c, out);
                    counts[1]++;
                }
                if (!c.feed(state, id, body) || c.level == null) return;
                if (c.played % PACKETS_PER_FRAME == 0) {
                    c.level.update();
                    out.writeByte('F');
                    out.writeInt(c.dirty.size());
                    for (long node : c.dirty) out.writeLong(node);
                    c.dirty.clear();
                    counts[0]++;
                }
                if (c.played % every == 0) { // 프레임 사이(빛이 밀려 있을 때)도 본다
                    checkpoint(c, out);
                    counts[1]++;
                }
            });
            checkpoint(c, out);
            out.writeByte('E');
        }
        System.out.println("정답: 패킷 " + c.played + "개, 프레임 " + counts[0] + "번, 비교 지점 " + (counts[1] + 1) + "곳");
    }

    // 볼 수 있는 모든 청크 자리에서: 블록, 바이옴, 비었는가, 두 빛, 블록 엔티티
    static void checkpoint(Client c, DataOutputStream out) throws IOException {
        ClientLevel level = c.level;
        var biomes = level.registryAccess().lookupOrThrow(Registries.BIOME).asHolderIdMap();
        Object storage = get(level.getChunkSource(), "storage");
        int cx = (int)get(storage, "viewCenterX"), cz = (int)get(storage, "viewCenterZ"), r = (int)get(storage, "chunkRadius") + 1;
        out.writeByte('C');
        out.writeInt(c.played);
        out.writeInt((2 * r + 1) * (2 * r + 1));
        BlockPos.MutableBlockPos pos = new BlockPos.MutableBlockPos();
        for (int z = cz - r; z <= cz + r; z++) for (int x = cx - r; x <= cx + r; x++) {
            LevelChunk chunk = level.getChunkSource().getChunk(x, z, false);
            out.writeInt(x);
            out.writeInt(z);
            out.writeByte((chunk != null ? 1 : 0) | (level.getLightEngine().lightOnInColumn(SectionPos.getZeroNode(x, z)) ? 2 : 0));
            for (int y = level.getMinSectionY(); y <= level.getMaxSectionY(); y++) {
                long blocks = 0, biome = 0;
                LevelChunkSection s = chunk == null ? null : chunk.getSection(level.getSectionIndexFromSectionY(y));
                if (s != null) for (int i = 0; i < 4096; i++) blocks = mix(blocks, s.hasOnlyAir() ? 0 : Block.getId(s.getBlockState(i & 15, i >> 8, i >> 4 & 15)));
                // 26.4 는 바이옴이 칸마다 있고 흔들어 키우는 셈이 없다. 네 칸 묶음은 그 가운데 칸을 본다 (SpatialAttributeInterpolator.sampleBiomes)
                for (int i = 0; i < 64; i++) biome = mix(biome, biomes.getId(level.getBiome(x * 16 + (i & 3) * 4 + 2, y * 16 + (i >> 4) * 4 + 2, z * 16 + (i >> 2 & 3) * 4 + 2)));
                for (int i = 0; i < 6; i++) biome = mix(biome, biomes.getId(level.getBiome(pos.set(x * 16 + i * 3, y * 16 + (i * 7 & 15), z * 16 + (i * 5 & 15)))));
                out.writeLong(blocks);
                out.writeLong(biome);
                out.writeByte(s == null || s.hasOnlyAir() ? 1 : 0);
            }
            for (int y = level.getMinSectionY() - 1; y <= level.getMaxSectionY() + 1; y++)
                for (LightLayer layer : new LightLayer[]{LightLayer.BLOCK, LightLayer.SKY}) out.writeLong(light(level.getLightEngine().getLayerListener(layer), SectionPos.of(x, y, z)));
            long entities = 0;
            int count = 0;
            if (chunk != null) for (Map.Entry<BlockPos, BlockEntity> e : chunk.getBlockEntities().entrySet()) {
                entities += mix(mix(1, e.getKey().asLong()), net.minecraft.core.registries.BuiltInRegistries.BLOCK_ENTITY_TYPE.getId(e.getValue().getType()));
                count++;
            }
            out.writeInt(count);
            out.writeLong(entities);
            long rain = 0;
            for (int i = 0; i < 256; i++) rain = mix(rain, chunk == null ? level.getMinY() : level.getHeight(Heightmap.Types.MOTION_BLOCKING, x * 16 + (i & 15), z * 16 + (i >> 4)));
            out.writeLong(rain);
        }
    }

    // 4096칸의 밝기를 8칸씩 묶어 해시한다. 자료가 있으면 그대로 읽고(빠름), 없으면 진짜 getLightValue 로 물어본다
    static long light(LayerLightEventListener engine, SectionPos s) {
        byte[] data = new byte[2048];
        DataLayer layer = null;
        if (engine instanceof LightEngine<?, ?> e) {
            Object visible = get(get(e, "storage"), "visibleSectionData");
            layer = ((net.minecraft.world.level.lighting.DataLayerStorageMap<?>)visible).getLayer(s.asLong());
        }
        BlockPos.MutableBlockPos p = new BlockPos.MutableBlockPos();
        if (layer != null) {
            data = layer.copy().getData();
            int at = s.hashCode() & 4095; // 읽는 길도 맞는지 한 칸은 확인한다
            int value = engine.getLightValue(p.set(s.minBlockX() + (at & 15), s.minBlockY() + (at >> 8), s.minBlockZ() + (at >> 4 & 15)));
            if (value != (data[at >> 1] >> (at & 1) * 4 & 15)) throw new IllegalStateException("빛 자료를 잘못 읽음");
        } else {
            for (int i = 0; i < 4096; i++) // 자료가 없으면 높이와 상관없다: 맨 아래와 맨 위만 묻고 나머지는 같다고 본다
                data[i >> 1] |= (byte)((i >> 8) % 15 == 0 ? engine.getLightValue(p.set(s.minBlockX() + (i & 15), s.minBlockY() + (i >> 8), s.minBlockZ() + (i >> 4 & 15))) << (i & 1) * 4 : data[(i & 255) >> 1] & 15 << (i & 1) * 4);
        }
        long h = 0;
        for (int i = 0; i < 2048; i += 8) {
            long v = 0;
            for (int j = 7; j >= 0; j--) v = v << 8 | data[i + j] & 255;
            h = mix(h, v);
        }
        return h;
    }

    // ---- 가짜 월드 ----

    /** 진짜 서버가 보낼 법하지 않은 것까지 섞은 월드. 메시 비교(Mesher)도 이것을 쓴다 */
    static class Synthetic {
        final Path source, target;
        final Client c = new Client();
        final Random random = new Random(20261227);
        final List<BlockState> all = new ArrayList<>();
        final List<List<BlockState>> themes = new ArrayList<>();
        DataOutputStream out;

        Synthetic(Path source, Path target) {
            this.source = source;
            this.target = target;
            Block.BLOCK_STATE_REGISTRY.forEach(all::add);
            Predicate<Block> clear = b -> b instanceof HalfTransparentBlock || b instanceof IronBarsBlock || b instanceof LeavesBlock || b instanceof MangroveRootsBlock || b instanceof PowderSnowBlock;
            themes.add(all);
            themes.add(pick(s -> s.getBlock() instanceof LiquidBlock || s.getBlock() instanceof BubbleColumnBlock || clear.test(s.getBlock()) && random.nextInt(8) == 0 || !s.getFluidState().isEmpty() && random.nextInt(60) == 0));
            themes.add(pick(s -> clear.test(s.getBlock())));
            themes.add(pick(s -> s.canOcclude() && !s.isSolidRender() && random.nextInt(3) == 0));
            themes.add(pick(s -> s.isSolidRender() && random.nextInt(20) == 0));
            var colors = net.minecraft.client.color.block.BlockColors.createDefault();
            themes.add(pick(s -> !colors.getTintSources(s).isEmpty() && !(s.getBlock() instanceof RedstoneWireBlock)));
            themes.add(pick(s -> s.is(Blocks.GRASS_BLOCK) || s.is(Blocks.TALL_GRASS) || s.is(Blocks.SHORT_GRASS) || s.is(Blocks.FERN) || s.is(Blocks.SUGAR_CANE) || s.is(Blocks.WILDFLOWERS) || s.is(Blocks.PINK_PETALS)));
            themes.add(pick(s -> s.getLightEmission() > 0 || s.getLightDampening() == 1));
            themes.add(pick(s -> s.isAir() || s.getBlock() == Blocks.STONE || s.getBlock() == Blocks.WATER));
        }

        List<BlockState> pick(Predicate<BlockState> p) {
            return all.stream().filter(p).toList();
        }

        void write() throws IOException {
            try (DataOutputStream file = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(target), 1 << 16))) {
                out = file;
                try {
                    readCapture(source, (state, id, body) -> {
                        put(state, id, body);
                        c.feed(state, id, body);
                        if (c.level != null) throw new EndOfCapture(); // 설정 단계와 로그인까지만 빌린다
                    });
                } catch (EndOfCapture done) {
                }
                world(0, 0, 3, 3000);
                // 천장이 있고 하늘빛이 없는 곳, 높이가 다른 곳으로 옮겨 간다
                for (String name : new String[]{"the_nether", "the_end"}) {
                    var type = c.access.lookupOrThrow(Registries.DIMENSION_TYPE).get(net.minecraft.resources.Identifier.withDefaultNamespace(name)).orElseThrow();
                    var key = net.minecraft.resources.ResourceKey.create(Registries.DIMENSION, net.minecraft.resources.Identifier.withDefaultNamespace(name));
                    send(new ClientboundRespawnPacket(new CommonPlayerSpawnInfo(type, key, net.minecraft.world.level.GameType.CREATIVE, java.util.Optional.empty(), false, java.util.Optional.empty(), 0, 63), (byte)0));
                    world(random.nextInt(4000) - 2000, random.nextInt(4000) - 2000, 2, 1000);
                }
            }
            System.out.println("가짜 월드: 게임 패킷 " + c.played + "개, " + Files.size(target) / 1024 + "KB");
        }

        static class EndOfCapture extends RuntimeException { }

        void put(int state, int id, byte[] body) throws IOException {
            out.writeByte(state);
            out.writeInt(id);
            out.writeInt(body.length);
            out.write(body);
        }

        @SuppressWarnings({"unchecked", "rawtypes"})
        void send(Packet<? super ClientGamePacketListener> p) throws IOException {
            ByteBuf buf = Unpooled.buffer();
            ((StreamCodec)c.play).encode(buf, p);
            int id = VarInt.read(buf);
            byte[] body = new byte[buf.readableBytes()];
            buf.readBytes(body);
            put(2, id, body);
            c.feed(2, id, body);
            if (c.played % PACKETS_PER_FRAME == 0) c.level.update();
        }

        void world(int cx, int cz, int radius, int edits) throws IOException {
            send(new ClientboundSetChunkCacheRadiusPacket(radius));
            send(new ClientboundSetChunkCacheCenterPacket(cx, cz));
            List<ChunkPos> order = new ArrayList<>();
            for (int z = -radius - 1; z <= radius + 1; z++) for (int x = -radius - 1; x <= radius + 1; x++) order.add(new ChunkPos(cx + x, cz + z));
            java.util.Collections.shuffle(order, random);
            for (ChunkPos p : order) {
                if (random.nextInt(12) != 0) send(chunk(p)); // 가끔 빠진 청크도 있다
                if (random.nextInt(3) == 0) edit(cx, cz, radius);
            }
            for (int i = 0; i < edits; i++) edit(cx, cz, radius);
            for (int i = 0; i < 64; i++) edit(cx, cz, radius);
        }

        void edit(int cx, int cz, int radius) throws IOException {
            ChunkPos p = new ChunkPos(cx + random.nextInt(2 * radius + 3) - radius - 1, cz + random.nextInt(2 * radius + 3) - radius - 1);
            LevelChunk chunk = c.level.getChunkSource().getChunk(p.x(), p.z(), false);
            int height = c.level.getHeight(), sections = height / 16, y = c.level.getMinY() + random.nextInt(height);
            switch (random.nextInt(40)) {
                case 0 -> send(new ClientboundLightUpdatePacket(p.x(), p.z(), lights(4)));
                case 1 -> { if (random.nextInt(4) == 0) send(new ClientboundForgetLevelChunkPacket(p)); }
                case 2 -> send(chunk(p));
                case 3 -> {
                    LevelChunk other = new LevelChunk(c.level, p);
                    for (LevelChunkSection s : other.getSections()) biomes(s);
                    send(ClientboundChunksBiomesPacket.forChunks(List.of(other)));
                }
                case 4 -> { if (random.nextInt(6) == 0) send(new ClientboundSetChunkCacheCenterPacket(cx + random.nextInt(3) - 1, cz + random.nextInt(3) - 1)); else send(new ClientboundSetChunkCacheCenterPacket(cx, cz)); }
                case 5, 6, 7, 8, 9, 10, 11, 12 -> { // 한 구역에서 여러 개
                    if (chunk == null) return;
                    int index = random.nextInt(sections);
                    LevelChunkSection s = chunk.getSection(index).copy();
                    ShortArraySet cells = new ShortArraySet();
                    List<BlockState> theme = themes.get(random.nextInt(themes.size()));
                    for (int n = 1 + random.nextInt(60); n-- > 0; ) {
                        int at = random.nextInt(4096);
                        cells.add((short)at);
                        s.setBlockState(at >> 8 & 15, at & 15, at >> 4 & 15, random.nextInt(3) == 0 ? Blocks.AIR.defaultBlockState() : theme.get(random.nextInt(theme.size())), false);
                    }
                    send(new ClientboundSectionBlocksUpdatePacket(SectionPos.of(p, c.level.getSectionYFromSectionIndex(index)), cells, s));
                }
                default -> {
                    List<BlockState> theme = themes.get(random.nextInt(themes.size()));
                    BlockPos at = new BlockPos(p.getMinBlockX() + random.nextInt(16), y, p.getMinBlockZ() + random.nextInt(16));
                    send(new ClientboundBlockUpdatePacket(at, random.nextInt(3) == 0 ? Blocks.AIR.defaultBlockState() : theme.get(random.nextInt(theme.size()))));
                }
            }
        }

        ClientboundLevelChunkWithLightPacket chunk(ChunkPos p) {
            LevelChunk chunk = new LevelChunk(c.level, p);
            int top = random.nextInt(chunk.getSectionsCount() + 1); // 그 위는 하늘
            for (int i = 0; i < chunk.getSectionsCount(); i++) {
                LevelChunkSection s = chunk.getSection(i);
                biomes(s);
                if (i >= top || random.nextInt(5) == 0) continue;
                List<BlockState> theme = themes.get(random.nextInt(themes.size()));
                int distinct = new int[]{1, 2, 3, 12, 16, 17, 60, 200, 300, 4096}[random.nextInt(10)], filled = new int[]{4, 30, 60, 85, 100}[random.nextInt(5)];
                BlockState[] palette = new BlockState[distinct];
                for (int k = 0; k < distinct; k++) palette[k] = theme.get(random.nextInt(theme.size()));
                for (int k = 0; k < 4096; k++)
                    if (random.nextInt(100) < filled) s.setBlockState(k & 15, k >> 8, k >> 4 & 15, palette[random.nextInt(distinct)], false);
            }
            for (int i = 0; i < chunk.getSectionsCount(); i++) { // 블록 엔티티는 서버처럼 상태에 맞춰 만든다
                LevelChunkSection s = chunk.getSection(i);
                for (int k = 0; k < 4096; k++) {
                    BlockState state = s.getBlockState(k & 15, k >> 8, k >> 4 & 15);
                    if (!state.hasBlockEntity() || random.nextInt(4) == 0) continue;
                    BlockPos at = new BlockPos(p.getMinBlockX() + (k & 15), (chunk.getSectionYFromSectionIndex(i) << 4) + (k >> 8), p.getMinBlockZ() + (k >> 4 & 15));
                    BlockEntity e = ((EntityBlock)state.getBlock()).newBlockEntity(at, state);
                    if (e != null) chunk.getBlockEntities().put(at, e);
                }
            }
            chunk.getBlockEntities().values().forEach(e -> e.setLevel(c.level));
            Heightmap.primeHeightmaps(chunk, Set.of(Heightmap.Types.MOTION_BLOCKING));
            return new ClientboundLevelChunkWithLightPacket(p.x(), p.z(), new ClientboundLevelChunkPacketData(chunk), lights(1));
        }

        void biomes(LevelChunkSection s) {
            var ids = c.access.lookupOrThrow(Registries.BIOME).asHolderIdMap();
            PalettedContainer<Holder<Biome>> to = (PalettedContainer<Holder<Biome>>)s.getBiomes();
            int distinct = new int[]{1, 1, 2, 4, 7, 12, 20, 64}[random.nextInt(8)];  // 팔레트의 너비 0~6비트
            int[] palette = random.ints(distinct, 0, ids.size()).toArray();
            // 풀 색이 자리마다 달라지는 늪, 따로 셈하는 어두운 숲이 자주 섞이게 한다
            for (int i = 0; i < distinct; i++) if (random.nextInt(4) == 0) palette[i] = ids.getId(biome(random.nextInt(3) == 0 ? "dark_forest" : "swamp"));
            for (int i = 0; i < 4096; i++) to.getAndSetUnchecked(i & 15, i >> 8, i >> 4 & 15, ids.byIdOrThrow(palette[random.nextInt(distinct)]));
        }

        Holder<Biome> biome(String name) {
            return c.access.lookupOrThrow(Registries.BIOME).get(net.minecraft.resources.Identifier.withDefaultNamespace(name)).orElseThrow();
        }

        // 구역마다 빛 자료: 없음, 빈 것, 잡음, 층층이, 꽉 참. every 개에 하나만 보낸다
        ClientboundLightUpdatePacketData lights(int every) {
            BitSet[] masks = {new BitSet(), new BitSet(), new BitSet(), new BitSet()};
            List<List<byte[]>> data = List.of(new ArrayList<>(), new ArrayList<>());
            for (int layer = 0; layer < 2; layer++) for (int i = 0; i < c.level.getSectionsCount() + 2; i++) {
                if (random.nextInt(every) != 0) continue;
                int kind = random.nextInt(6);
                if (kind == 0) continue;
                if (kind == 1) { masks[layer + 2].set(i); continue; }
                masks[layer].set(i);
                byte[] bytes = new byte[2048];
                if (kind == 2) java.util.Arrays.fill(bytes, (byte)0xff);
                else for (int k = 0; k < 4096; k++) {
                    int v = kind == 3 ? random.nextInt(16) : kind == 4 ? Math.max(0, (k >> 8) - random.nextInt(2)) : random.nextInt(3) == 0 ? 0 : 15 - (k & 15);
                    bytes[k >> 1] |= (byte)(v << (k & 1) * 4);
                }
                data.get(layer).add(bytes);
            }
            return new ClientboundLightUpdatePacketData(masks[0], masks[1], masks[2], masks[3], data.get(0), data.get(1));
        }
    }
}
