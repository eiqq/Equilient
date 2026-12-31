import com.google.gson.Gson;
import com.google.gson.JsonArray;
import com.google.gson.JsonElement;
import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import com.mojang.blaze3d.platform.NativeImage;
import com.mojang.blaze3d.systems.RenderSystem;
import com.mojang.blaze3d.vertex.PoseStack;
import com.mojang.renderpearl.api.device.DeviceFeatures;
import com.mojang.renderpearl.api.device.DeviceInfo;
import com.mojang.renderpearl.api.device.DeviceLimits;
import com.mojang.renderpearl.api.device.DeviceType;
import com.mojang.renderpearl.api.device.GpuDevice;
import com.mojang.renderpearl.api.device.HintsAndWorkarounds;
import com.mojang.serialization.JsonOps;
import io.netty.buffer.Unpooled;
import it.unimi.dsi.fastutil.ints.IntList;
import java.awt.image.BufferedImage;
import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.UncheckedIOException;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.MethodHandles;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.IdentityHashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Optional;
import java.util.Random;
import java.util.Set;
import java.util.TreeMap;
import java.util.TreeSet;
import java.util.concurrent.Callable;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.CompletionException;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.stream.Collectors;
import java.util.stream.Stream;
import javax.imageio.ImageIO;
import net.minecraft.SharedConstants;
import net.minecraft.client.ClientBootstrap;
import net.minecraft.client.KeyMapping;
import net.minecraft.client.Minecraft;
import net.minecraft.client.OptionInstance;
import net.minecraft.client.Options;
import net.minecraft.client.TextureFilteringMethod;
import net.minecraft.client.model.geom.EntityModelSet;
import net.minecraft.client.multiplayer.CacheSlot;
import net.minecraft.client.multiplayer.ClientLevel;
import net.minecraft.client.player.LocalPlayer;
import net.minecraft.client.renderer.PlayerSkinRenderCache;
import net.minecraft.client.renderer.block.dispatch.BlockModelRotation;
import net.minecraft.client.renderer.block.dispatch.BlockStateModel;
import net.minecraft.client.renderer.block.dispatch.BlockStateModelPart;
import net.minecraft.client.renderer.item.ClientItem;
import net.minecraft.client.renderer.item.ItemModelResolver;
import net.minecraft.client.renderer.item.ItemStackRenderState;
import net.minecraft.client.renderer.texture.SpriteContents;
import net.minecraft.client.renderer.texture.SpriteLoader;
import net.minecraft.client.renderer.texture.TextureAtlasSprite;
import net.minecraft.client.resources.LegacyStuffWrapper;
import net.minecraft.client.resources.metadata.gui.GuiMetadataSection;
import net.minecraft.client.resources.metadata.gui.GuiSpriteScaling;
import net.minecraft.client.resources.model.BlockStateDefinitions;
import net.minecraft.client.resources.model.BlockStateModelLoader;
import net.minecraft.client.resources.model.ClientItemInfoLoader;
import net.minecraft.client.resources.model.ModelBakery;
import net.minecraft.client.resources.model.ModelManager;
import net.minecraft.client.resources.model.ResolvableModel;
import net.minecraft.client.resources.model.ResolvedModel;
import net.minecraft.client.resources.model.UnbakedModel;
import net.minecraft.client.resources.model.cuboid.ItemTransform;
import net.minecraft.client.resources.model.cuboid.UnbakedCuboidGeometry;
import net.minecraft.client.resources.model.geometry.BakedQuad;
import net.minecraft.client.resources.model.geometry.ItemQuads;
import net.minecraft.client.resources.model.geometry.UnbakedGeometry;
import net.minecraft.client.resources.model.sprite.AtlasManager;
import net.minecraft.client.resources.model.sprite.Material;
import net.minecraft.client.resources.model.sprite.MaterialBaker;
import net.minecraft.client.resources.model.sprite.SpriteGetter;
import net.minecraft.core.BlockPos;
import net.minecraft.core.Direction;
import net.minecraft.core.GlobalPos;
import net.minecraft.core.Holder;
import net.minecraft.core.HolderLookup;
import net.minecraft.core.Registry;
import net.minecraft.core.RegistryAccess;
import net.minecraft.core.component.DataComponentInitializers;
import net.minecraft.core.component.DataComponents;
import net.minecraft.core.component.TypedDataComponent;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.core.registries.Registries;
import net.minecraft.data.AtlasIds;
import net.minecraft.data.registries.VanillaRegistries;
import net.minecraft.nbt.CompoundTag;
import net.minecraft.nbt.NbtOps;
import net.minecraft.network.FriendlyByteBuf;
import net.minecraft.network.chat.Component;
import net.minecraft.resources.Identifier;
import net.minecraft.resources.ResourceKey;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackLocationInfo;
import net.minecraft.server.packs.PackResources;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.PathPackResources;
import net.minecraft.server.packs.repository.Pack;
import net.minecraft.server.packs.repository.PackSource;
import net.minecraft.server.packs.repository.ServerPacksSource;
import net.minecraft.server.packs.resources.IoSupplier;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.server.packs.resources.ResourceManager;
import net.minecraft.tags.TagLoader;
import net.minecraft.util.RandomSource;
import net.minecraft.world.TickRateManager;
import net.minecraft.world.attribute.EnvironmentAttributeSystem;
import net.minecraft.world.attribute.EnvironmentAttributes;
import net.minecraft.world.effect.MobEffect;
import net.minecraft.world.effect.MobEffectInstance;
import net.minecraft.world.entity.Entity;
import net.minecraft.world.entity.EntityType;
import net.minecraft.world.entity.EntityTypes;
import net.minecraft.world.entity.HumanoidArm;
import net.minecraft.world.entity.ItemOwner;
import net.minecraft.world.entity.monster.zombie.Zombie;
import net.minecraft.world.entity.player.Inventory;
import net.minecraft.world.entity.projectile.FishingHook;
import net.minecraft.world.inventory.ChestMenu;
import net.minecraft.world.item.BundleItem;
import net.minecraft.world.item.CrossbowItem;
import net.minecraft.world.item.ItemCooldowns;
import net.minecraft.world.item.ItemDisplayContext;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.alchemy.Potion;
import net.minecraft.world.item.component.ResolvableProfile;
import net.minecraft.world.level.GrassColor;
import net.minecraft.world.level.Level;
import net.minecraft.world.level.MoonPhase;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.block.state.properties.Property;
import net.minecraft.world.level.storage.LevelData;
import net.minecraft.world.phys.Vec3;
import net.minecraft.world.scores.PlayerTeam;
import net.minecraft.world.scores.Scoreboard;
import net.minecraft.world.scores.TeamColor;
import org.joml.Matrix4f;
import org.joml.Vector3fc;
import sun.misc.Unsafe;

/**
 * 아틀라스, 블록 모델, 아이템 모델의 정답지. 진짜 바닐라 로더(SpriteLoader, BlockStateModelLoader, ModelDiscovery, ModelBakery, ItemModelResolver)를
 * 화면 없이 돌리고 결과를 해시로 적는다. C++ 쪽 verify_models 가 같은 것을 셈해 비교한다.
 *   Models tables src/item_models.gen.h        C++ 에 필요한 표 (물약 색, 키 이름)
 *   Models check dev/packs.txt build/models [팩...]   정답지. 함정을 모아 둔 시험용 팩도 만들어서 목록 끝에 붙인다. 팩을 적으면 그것만 다시 만든다
 *   Models detail build/models 팩 A|B|I 이름          하나만 자세히 (다를 때 원인 찾기)
 * 환경 변수 THREADS 로 스레드 수를 정한다 (기본 2)
 */
@SuppressWarnings({"unchecked", "rawtypes", "deprecation", "removal"})
public class Models {
    static final Unsafe UNSAFE = unsafe();
    static final long[] SEEDS = {0, 42, 1, -1, 123456789, 987654321987L, -5555555555555L, 1L << 47};
    static final int THREADS = Integer.parseInt(System.getenv().getOrDefault("THREADS", "2"));
    static ExecutorService pool = Executors.newFixedThreadPool(THREADS, r -> {
        Thread t = new Thread(r);
        t.setDaemon(true);
        return t;
    });
    static HolderLookup.Provider registries;
    static List<AtlasManager.AtlasConfig> atlasConfigs;
    static StringBuilder trace;  // detail 일 때만
    static EntityModelSet entityModels;
    static Map<String, String> vanillaItems;  // 바닐라의 아이템 정의. 팩이 바꾸지 않은 것은 조건을 다시 다 따져 보지 않는다

    // ---- 해시. C++ 과 똑같이 셈한다 ----

    static long mix(long h, long v) {
        h = (h ^ v) * 0x9E3779B97F4A7C15L;
        return h ^ (h >>> 32);
    }

    static long mix(long h, float v) {
        return mix(h, Integer.toUnsignedLong(bits(v)));
    }

    static long mix(long h, String s) {
        for (int i = 0; i < s.length(); i++) h = mix(h, (long)s.charAt(i));
        return mix(h, 0xFFFFL);
    }

    public static void main(String[] args) throws Exception {
        long start = System.nanoTime();
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        ClientBootstrap.bootstrap();
        Stubs.fill();
        FakeMinecraft mc = make(FakeMinecraft.class);
        field(Minecraft.class, "instance").set(null, mc);
        UNSAFE.putObject(mc, UNSAFE.objectFieldOffset(Minecraft.class.getDeclaredField("options")), new Options(mc, new File("build/models")));
        if (args[0].equals("tables")) {
            tables(Path.of(args[1]));
            System.exit(0);
        }
        KeyMapping.get("key.jump").setDown(true);

        // 장치는 정보만 답하면 된다
        DeviceInfo info = new DeviceInfo("oracle", "", "", true, "Vulkan", 1.0F, new DeviceLimits(16, 64, 16384, 1L << 32, 1 << 20, 8, 1 << 20),
            new DeviceFeatures(false, true, true, true, true, true, true, true, true), Set.of(), new HintsAndWorkarounds(false, false, false, false), DeviceType.DISCRETE);
        field(RenderSystem.class, "DEVICE").set(null, Proxy.newProxyInstance(Models.class.getClassLoader(), new Class<?>[]{GpuDevice.class}, (p, m, a) -> {
            if (m.getName().equals("getDeviceInfo")) return info;
            throw new UnsupportedOperationException(m.toString());
        }));

        // 아이템의 기본 구성요소와 태그는 데이터팩에서 온다
        registries = VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(registries).forEach(DataComponentInitializers.PendingComponents::apply);
        var repository = ServerPacksSource.createVanillaTrustedRepository();
        repository.reload();
        repository.setSelected(List.of("vanilla"));
        TagLoader.loadTagsForExistingRegistries(new MultiPackResourceManager(PackType.SERVER_DATA, repository.openAllSelected()), RegistryAccess.fromRegistryOfRegistries(BuiltInRegistries.REGISTRY)).forEach(Registry.PendingTags::apply);
        atlasConfigs = (List<AtlasManager.AtlasConfig>)field(AtlasManager.class, "KNOWN_ATLASES").get(null);

        entityModels = EntityModelSet.vanilla();

        boolean detail = args[0].equals("detail");
        Path dir = Files.createDirectories(Path.of(args[detail ? 1 : 2]));
        Set<String> only = detail ? Set.of(args[2]) : Set.of(Arrays.copyOfRange(args, 3, args.length));
        if (!detail) {
            Path pack = dir.resolve("시험용");
            if (only.isEmpty() || only.contains("시험용")) {
                deleteTree(pack);
                TestPack.write(pack);
            }
            List<String> list = new ArrayList<>(Files.readAllLines(Path.of(args[1])).stream().filter(l -> !l.isBlank()).toList());
            list.add("시험용\t" + pack.toAbsolutePath().toString().replace('\\', '/'));
            Files.write(dir.resolve("packs.txt"), list);
        }
        List<ItemStack> stacks = Stacks.common();
        if (!detail) writeStacks(dir.resolve("stacks.bin"), stacks);

        Path answers = dir.resolve("oracle.tsv");
        List<String> before = !detail && !only.isEmpty() ? Files.readAllLines(answers) : List.of(), out = new ArrayList<>();
        PackResources vanilla = null;
        int index = 0;
        for (String line : Files.readAllLines(dir.resolve("packs.txt"))) {
            String[] c = line.split("\t");
            List<PackResources> stack = new ArrayList<>();
            if (vanilla == null) {
                stack.add(vanilla = remembering(openPack(c[0], Path.of(c[1])).get(0)));
                vanillaItems = itemDefinitions(new MultiPackResourceManager(PackType.CLIENT_RESOURCES, stack));
            } else {
                stack.add(vanilla);
                stack.addAll(openPack(c[0], Path.of(c[1])));
            }
            if (only.isEmpty() || only.contains(c[0])) {
                if (detail) trace = new StringBuilder();
                long t = System.nanoTime();
                new Session(c[0], index == 0, new MultiPackResourceManager(PackType.CLIENT_RESOURCES, stack), dir.resolve("extra_" + index + ".bin"), detail ? args[3] : null, detail ? args[4] : null).run(stacks, out);
                System.out.printf("%s: %.1f초%n", c[0], (System.nanoTime() - t) / 1e9);
            } else {
                before.stream().filter(l -> l.split("\t", 3)[1].equals(c[0])).forEach(out::add);
            }
            index++;
        }
        if (detail) {
            Files.writeString(dir.resolve("detail_java.txt"), trace);
        } else {
            Files.write(answers, out);
            System.out.printf("정답 %d줄, %.1f초 (CPU %.1f초)%n", out.size(), (System.nanoTime() - start) / 1e9, ProcessHandle.current().info().totalCpuDuration().orElseThrow().toMillis() / 1e3);
        }
        System.exit(0);
    }

    /** 바닐라 팩은 팩마다 다시 읽으므로 한 번 읽은 파일을 기억해 둔다. */
    static PackResources remembering(PackResources real) {
        Map<Identifier, Optional<byte[]>> files = new ConcurrentHashMap<>();
        Map<String, List<Identifier>> lists = new ConcurrentHashMap<>();
        java.util.function.Function<Identifier, Optional<byte[]>> read = id -> files.computeIfAbsent(id, k -> {
            IoSupplier<InputStream> file = real.getResource(PackType.CLIENT_RESOURCES, k);
            if (file == null) return Optional.empty();
            try (InputStream in = file.get()) {
                return Optional.of(in.readAllBytes());
            } catch (IOException e) {
                throw new UncheckedIOException(e);
            }
        });
        return (PackResources)Proxy.newProxyInstance(Models.class.getClassLoader(), new Class<?>[]{PackResources.class}, (p, m, a) -> {
            switch (m.getName()) {
                case "getResource":
                    return read.apply((Identifier)a[1]).map(bytes -> (IoSupplier<InputStream>)() -> new ByteArrayInputStream(bytes)).orElse(null);
                case "listResources":
                    List<Identifier> found = lists.computeIfAbsent(a[1] + ":" + a[2], k -> {
                        List<Identifier> out = new ArrayList<>();
                        real.listResources(PackType.CLIENT_RESOURCES, (String)a[1], (String)a[2], (id, file) -> out.add(id));
                        return out;
                    });
                    for (Identifier id : found) ((PackResources.ResourceOutput)a[3]).accept(id, () -> new ByteArrayInputStream(read.apply(id).orElseThrow()));
                    return null;
                case "hashCode":
                    return System.identityHashCode(p);
                case "equals":
                    return p == a[0];
                default:
                    return m.invoke(real, a);
            }
        });
    }

    static TreeMap<String, String> itemDefinitions(ResourceManager manager) {
        TreeMap<String, String> out = new TreeMap<>();
        manager.listResources("items", i -> i.getPath().endsWith(".json")).forEach((id, resource) -> {
            try (InputStream in = resource.open()) {
                out.put(id.getNamespace() + ":" + id.getPath().substring(6, id.getPath().length() - 5), new String(in.readAllBytes(), StandardCharsets.UTF_8));
            } catch (IOException e) {
                throw new UncheckedIOException(e);
            }
        });
        return out;
    }

    /** 팩 하나. */
    static class Session {
        final String pack, wantKind, wantName;
        final boolean vanilla;
        final ResourceManager manager;
        final Path extraFile;
        final Map<String, SpriteLoader.Preparations> atlases = new TreeMap<>();
        final Map<Identifier, String> atlasNames = new HashMap<>();
        final Map<TextureAtlasSprite, Long> spriteHashes = new ConcurrentHashMap<>();
        Map<Identifier, ResolvedModel> resolved;
        ResolvedModel missingModel;

        Session(String pack, boolean vanilla, ResourceManager manager, Path extraFile, String wantKind, String wantName) {
            this.pack = pack;
            this.vanilla = vanilla;
            this.manager = manager;
            this.extraFile = extraFile;
            this.wantKind = wantKind;
            this.wantName = wantName;
        }

        void run(List<ItemStack> stacks, List<String> out) throws Exception {
            for (AtlasManager.AtlasConfig c : atlasConfigs) {
                SpriteLoader.Preparations p = this.atlas(c, 4, 0, 16384);
                String id = c.definitionLocation().toString();
                this.atlases.put(id, p);
                this.atlasNames.put(c.textureId(), id);
                if (this.wantKind != null) {
                    if (this.wantKind.equals("A") && this.wantName.startsWith(id)) this.traceAtlas(p, this.wantName.substring(id.length()).trim());
                    continue;
                }
                out.add(String.join("\t", "A", this.pack, id + " " + p.width() + "x" + p.height() + "x" + p.mipLevel(), hex(this.composed(p))));
                for (Map.Entry<Identifier, TextureAtlasSprite> e : new TreeMap<>(p.regions()).entrySet())
                    out.add(String.join("\t", "S", this.pack, id + " " + e.getKey(), hex(this.spriteHash(e.getValue()))));
            }
            // 설정을 바꿨을 때의 블록 아틀라스: 밉 단계, 이방성 필터, 텍스처 크기 한도 (작은 팩 하나로 충분하다)
            if (this.pack.equals("시험용") && this.wantKind == null)
                for (int[] o : OPTIONS) {
                    AtlasManager.AtlasConfig c = atlasConfigs.stream().filter(x -> x.definitionLocation().equals(AtlasIds.BLOCKS)).findFirst().orElseThrow();
                    String result;
                    try {
                        SpriteLoader.Preparations p = this.atlas(c, o[0], o[1], o[2]);
                        long h = this.composed(p);
                        for (Map.Entry<Identifier, TextureAtlasSprite> e : new TreeMap<>(p.regions()).entrySet()) h = mix(h, this.spriteHash(e.getValue()));
                        result = hex(h);
                    } catch (CompletionException e) {
                        result = hex(0);  // 다 들어가지 않는다
                    }
                    out.add(String.join("\t", "O", this.pack, o[0] + " " + o[1] + " " + o[2], result));
                }

            Map<Identifier, UnbakedModel> unbaked = ((CompletableFuture<Map<Identifier, UnbakedModel>>)call(ModelManager.class, "loadBlockModels", this.manager, pool)).join();
            BlockStateModelLoader.LoadedModels states = BlockStateModelLoader.loadBlockStates(this.manager, pool).join();
            ClientItemInfoLoader.LoadedClientInfos items = ClientItemInfoLoader.scheduleLoad(this.manager, pool).join();
            if (this.wantKind != null && this.wantKind.equals("A")) return;
            Object found = call(ModelManager.class, "discoverModelDependencies", unbaked, states, items);
            Method missing = found.getClass().getDeclaredMethod("missing"), models = found.getClass().getDeclaredMethod("models");
            missing.setAccessible(true);
            models.setAccessible(true);
            this.resolved = (Map<Identifier, ResolvedModel>)models.invoke(found);
            this.missingModel = (ResolvedModel)missing.invoke(found);
            SpriteLoader.Preparations blocks = this.atlases.get(AtlasIds.BLOCKS.toString());
            SpriteGetter anySprite = id -> blocks.missing();
            ModelBakery bakery = new ModelBakery(entityModels, anySprite, make(FakeSkins.class), states.models(), items.contents(), this.resolved, this.missingModel);
            ModelBakery.BakingResult baked = bakery.bakeModels(new MaterialBaker(blocks, this.atlases.get(AtlasIds.ITEMS.toString())), pool).join();
            if (this.wantKind == null || this.wantKind.equals("B")) this.blocks(baked, states, out);
            if (this.wantKind == null || this.wantKind.equals("I")) this.items(baked, items, stacks, out);
        }

        // ---- 아틀라스 ----

        static final int[][] OPTIONS = {{0, 0, 16384}, {2, 0, 16384}, {4, 1, 16384}, {4, 3, 16384}, {3, 2, 16384}, {4, 0, 256}, {4, 0, 512}, {4, 0, 1024}, {4, 0, 2048}};

        SpriteLoader.Preparations atlas(AtlasManager.AtlasConfig c, int mipmapLevels, int anisotropyBit, int maxSize) throws Exception {
            Options options = Minecraft.getInstance().options;
            Field value = field(OptionInstance.class, "value");
            value.set(options.textureFiltering(), anisotropyBit == 0 ? TextureFilteringMethod.NONE : TextureFilteringMethod.ANISOTROPIC);
            value.set(options.maxAnisotropyBit(), anisotropyBit == 0 ? 2 : anisotropyBit);
            SpriteLoader.Preparations p = new SpriteLoader(c.textureId(), maxSize).loadAndStitch(this.manager, c.definitionLocation(), c.createMipmaps() ? mipmapLevels : 0, pool, c.additionalMetadata()).join();
            p.readyForUpload().join();
            return p;
        }

        long spriteHash(TextureAtlasSprite s) throws Exception {
            SpriteContents c = s.contents();
            long h = 0;
            for (int v : new int[]{s.getX(), s.getY(), PADDING.getInt(s), c.width(), c.height()}) h = mix(h, (long)v);
            for (float f : new float[]{s.getU0(), s.getU1(), s.getV0(), s.getV1()}) h = mix(h, f);
            h = mix(h, (c.transparency().hasTransparent() ? 1L : 0L) + (c.transparency().hasTranslucent() ? 2L : 0L));
            int[][] frames = frames(c);
            h = mix(h, (long)frames.length);
            for (int[] f : frames) h = mix(mix(h, (long)f[0]), (long)f[1]);
            Object animated = ANIMATED.get(c);
            if (animated != null) h = mix(mix(h, (long)field(animated.getClass(), "frameRowSize").getInt(animated)), field(animated.getClass(), "interpolateFrames").getBoolean(animated) ? 1L : 0L);
            GuiSpriteScaling scaling = c.getAdditionalMetadata(GuiMetadataSection.TYPE).orElse(GuiMetadataSection.DEFAULT).scaling();
            if (scaling instanceof GuiSpriteScaling.Tile t)
                for (int v : new int[]{1, t.width(), t.height()}) h = mix(h, (long)v);
            if (scaling instanceof GuiSpriteScaling.NineSlice n)
                for (int v : new int[]{2, n.width(), n.height(), n.border().left(), n.border().top(), n.border().right(), n.border().bottom(), n.stretchInner() ? 1 : 0}) h = mix(h, (long)v);
            for (NativeImage im : (NativeImage[])MIPS.get(c)) {
                h = mix(mix(h, (long)im.getWidth()), (long)im.getHeight());
                for (int p : im.getPixelsABGR()) h = mix(h, Integer.toUnsignedLong(p));
            }
            return h;
        }

        static final Field PADDING = field(TextureAtlasSprite.class, "padding"), ANIMATED = field(SpriteContents.class, "animatedTexture"), MIPS = field(SpriteContents.class, "byMipLevel");

        static int[][] frames(SpriteContents c) throws Exception {
            Object animated = ANIMATED.get(c);
            if (animated == null) return new int[0][];
            List<?> frames = (List<?>)field(animated.getClass(), "frames").get(animated);
            int[][] out = new int[frames.size()][];
            for (int i = 0; i < out.length; i++) out[i] = new int[]{field(frames.get(i).getClass(), "index").getInt(frames.get(i)), field(frames.get(i).getClass(), "time").getInt(frames.get(i))};
            return out;
        }

        /** 바닐라가 core/animate_sprite 셰이더로 아틀라스에 찍는 일을 텍셀마다 그대로 셈한다. */
        long composed(SpriteLoader.Preparations p) throws Exception {
            long h = 0;
            for (int level = 0; level <= p.mipLevel(); level++) {
                int l = level, width = p.width() >> level;
                int[] atlas = new int[width * (p.height() >> level)];
                List<Callable<Void>> jobs = new ArrayList<>();
                for (TextureAtlasSprite s : p.regions().values())
                    jobs.add(() -> {
                        SpriteContents c = s.contents();
                        NativeImage[] mips = (NativeImage[])MIPS.get(c);
                        int[][] frames = frames(c);
                        int row = frames.length == 0 ? 1 : mips[0].getWidth() / c.width(), frame = frames.length == 0 ? 0 : frames[0][0];
                        int padding = PADDING.getInt(s), w = c.width() >> l, height = c.height() >> l;
                        int fx = frame % row * c.width() >> l, fy = frame / row * c.height() >> l;
                        int outWidth = c.width() + padding * 2 >> l, outHeight = c.height() + padding * 2 >> l;
                        float padU = (float)padding / c.width(), padV = (float)padding / c.height();
                        int[] pixels = mips[l].getPixelsABGR(), tx = new int[outWidth];
                        for (int x = 0; x < outWidth; x++) tx[x] = fx + Math.clamp((long)Math.floor((-padU + (x + 0.5F) / outWidth * (1 + 2 * padU)) * w), 0, w - 1);
                        for (int y = 0; y < outHeight; y++) {
                            int from = (fy + Math.clamp((long)Math.floor((-padV + (y + 0.5F) / outHeight * (1 + 2 * padV)) * height), 0, height - 1)) * mips[l].getWidth();
                            int to = (s.getX() >> l) + ((s.getY() >> l) + y) * width;
                            for (int x = 0; x < outWidth; x++) atlas[to + x] = pixels[from + tx[x]];
                        }
                        return null;
                    });
                for (Future<Void> f : pool.invokeAll(jobs)) f.get();
                for (int v : atlas) h = mix(h, Integer.toUnsignedLong(v));
            }
            return h;
        }

        void traceAtlas(SpriteLoader.Preparations p, String name) throws Exception {
            for (Map.Entry<Identifier, TextureAtlasSprite> e : new TreeMap<>(p.regions()).entrySet()) {
                if (!name.isBlank() && !name.equals(e.getKey().toString())) continue;
                SpriteContents c = e.getValue().contents();
                trace.append(String.format("%s %d,%d %dx%d 투명 %d 장면 %s%n", e.getKey(), e.getValue().getX(), e.getValue().getY(), c.width(), c.height(),
                    (c.transparency().hasTransparent() ? 1 : 0) + (c.transparency().hasTranslucent() ? 2 : 0), Arrays.deepToString(frames(c))));
                if (name.isBlank()) continue;
                for (NativeImage im : (NativeImage[])MIPS.get(c)) {
                    int[] pixels = im.getPixelsABGR();
                    for (int i = 0; i < pixels.length; i++) trace.append(String.format("%08x%s", pixels[i], i % im.getWidth() == im.getWidth() - 1 ? "\n" : " "));
                    trace.append("\n");
                }
            }
        }

        // ---- 면 ----

        long sprite(TextureAtlasSprite s) {
            return this.spriteHashes.computeIfAbsent(s, k -> mix(mix(7L, k.contents().name().toString()), this.atlasNames.get(k.atlasLocation())));
        }

        long quad(BakedQuad q) {
            long h = 1;
            for (int i = 0; i < 4; i++) {
                h = mix(mix(mix(h, q.position(i).x()), q.position(i).y()), q.position(i).z());
                h = mix(mix(h, q.packedUV(i) & 0xFFFFFFFFL), q.packedUV(i) >>> 32);  // 26.4 의 UVPair.pack 은 v 가 위, u 가 아래다 (26.3 과 반대)
            }
            BakedQuad.MaterialInfo m = q.materialInfo();
            // 아이템의 렌더 타입도 층과 아틀라스만으로 정해진다는 것을 여기서 함께 확인한다
            if (m.itemRenderType().hasBlending() != m.layer().translucent()) throw new IllegalStateException("렌더 타입이 층과 다름");
            for (int v : new int[]{q.direction().ordinal(), m.shadeDirectionOverride() == null ? -1 : m.shadeDirectionOverride().ordinal(), m.layer().ordinal(), m.tintIndex(), m.lightEmission()}) h = mix(h, (long)v);
            return mix(h, this.sprite(m.sprite()));
        }

        String text(BakedQuad q) {
            StringBuilder b = new StringBuilder();
            for (int i = 0; i < 4; i++) b.append(String.format("(%08x %08x %08x|%08x %08x)", bits(q.position(i).x()), bits(q.position(i).y()), bits(q.position(i).z()), (int)q.packedUV(i), (int)(q.packedUV(i) >>> 32)));
            BakedQuad.MaterialInfo m = q.materialInfo();
            return b.append(String.format(" %s 밝기 %d 층 %d 색 %d 빛 %d %s", q.direction(), m.shadeDirectionOverride() == null ? -1 : m.shadeDirectionOverride().ordinal(), m.layer().ordinal(), m.tintIndex(), m.lightEmission(), m.sprite().contents().name())).toString();
        }

        /** layerN 으로 만든 모델을 쓰는가. 그 옆면은 바닐라가 HashSet 에서 꺼내므로 켤 때마다 차례가 달라 비교할 수 없다. */
        boolean layered(ResolvableModel model) {
            boolean[] out = {false};
            model.resolveDependencies(id -> {
                ResolvedModel m = this.resolved.get(id);
                if (m != null && m.getTopGeometry() != UnbakedGeometry.EMPTY && !(m.getTopGeometry() instanceof UnbakedCuboidGeometry)) out[0] = true;
            });
            return out[0];
        }

        /** [차례까지 본 해시, layerN 모델의 옆면만 차례를 무시한 해시] */
        long[] quads(List<BakedQuad> all) {
            long a = 0, b = 0, sides = 0;
            int tint = Integer.MIN_VALUE, at = 0;
            for (BakedQuad q : all) {
                long h = this.quad(q);
                a = mix(a, h);
                if (q.materialInfo().tintIndex() != tint) {
                    b = mix(b, sides);
                    sides = 0;
                    at = 0;
                    tint = q.materialInfo().tintIndex();
                }
                if (at++ < 2) b = mix(b, h);
                else sides += h;
            }
            return new long[]{a, mix(b, sides)};
        }

        // ---- 블록 ----

        void blocks(ModelBakery.BakingResult baked, BlockStateModelLoader.LoadedModels states, List<String> out) throws Exception {
            Map<String, List<BlockState>> byBlock = new LinkedHashMap<>();
            for (BlockState s : Block.BLOCK_STATE_REGISTRY) byBlock.computeIfAbsent(BuiltInRegistries.BLOCK.getKey(s.getBlock()).toString(), k -> new ArrayList<>()).add(s);
            for (boolean glow : new boolean[]{false, true})
                byBlock.put(glow ? "minecraft:glow_item_frame" : "minecraft:item_frame", List.of(BlockStateDefinitions.getItemFrameFakeState(glow, false), BlockStateDefinitions.getItemFrameFakeState(glow, true)));
            List<Map.Entry<String, List<BlockState>>> all = new ArrayList<>(byBlock.entrySet());
            String[] lines = new String[all.size()];
            each(t -> {
                Map<BlockStateModelPart, long[]> known = new IdentityHashMap<>();
                List<BlockStateModelPart> parts = new ArrayList<>();
                for (int i = t; i < lines.length; i += THREADS) {
                    if (this.wantName != null && !this.wantName.equals(all.get(i).getKey())) continue;
                    long h = 0, g = 0;
                    boolean layered = false;
                    for (int s = 0; s < all.get(i).getValue().size(); s++) {
                        BlockState state = all.get(i).getValue().get(s);
                        BlockStateModel model = baked.getBlockStateModel(state);
                        layered = layered || states.models().containsKey(state) && this.layered(states.models().get(state));
                        h = mix(h, this.sprite(model.particleMaterial().sprite()));
                        g = mix(g, this.sprite(model.particleMaterial().sprite()));
                        for (long seed : SEEDS) {
                            parts.clear();
                            model.collectParts(RandomSource.createThreadLocalInstance(seed), parts);
                            h = mix(h, (long)parts.size());
                            g = mix(g, (long)parts.size());
                            for (BlockStateModelPart p : parts) {
                                long[] one = known.computeIfAbsent(p, this::part);
                                h = mix(h, one[0]);
                                g = mix(g, one[1]);
                            }
                            if (trace != null) this.traceParts(s, seed, parts);
                        }
                    }
                    lines[i] = String.join("\t", "B", this.pack, all.get(i).getKey(), layered ? hex(g) + "\tlayered" : hex(h));
                }
            });
            if (trace == null) out.addAll(List.of(lines));
        }

        void traceParts(int state, long seed, List<BlockStateModelPart> parts) {
            trace.append("상태 ").append(state).append(" 씨앗 ").append(seed).append(" 조각 ").append(parts.size()).append("\n");
            for (BlockStateModelPart p : parts) {
                trace.append(" ao ").append(p.useAmbientOcclusion() ? 1 : 0).append(" 입자 ").append(p.particleMaterial().sprite().contents().name()).append("\n");
                for (int d = -1; d < 6; d++)
                    for (BakedQuad q : p.getQuads(d < 0 ? null : Direction.values()[d])) trace.append("  ").append(d).append(" ").append(this.text(q)).append("\n");
            }
        }

        long[] part(BlockStateModelPart p) {
            long h = mix(mix(3L, p.useAmbientOcclusion() ? 1L : 0L), this.sprite(p.particleMaterial().sprite())), g = h;
            for (int d = -1; d < 6; d++) {
                long[] one = this.quads(p.getQuads(d < 0 ? null : Direction.values()[d]));
                h = mix(h, one[0]);
                g = mix(g, one[1]);
            }
            return new long[]{h, g};
        }

        // ---- 아이템 ----

        Optional<String> itemModel(Identifier id) {
            ResolvedModel m = this.resolved.getOrDefault(id, this.missingModel);
            List<BakedQuad> quads;
            try {
                quads = m.bakeTopGeometry(m.getTopTextureSlots(), null, BlockModelRotation.IDENTITY).getAll();
            } catch (NullPointerException e) {  // 구운 적이 없다: 특별한 모델의 base 로만 쓰였거나, 굽다가 실패했다 (그것은 아이템 줄에서 드러난다)
                return Optional.empty();
            }
            if (quads.stream().map(q -> q.materialInfo().sprite().atlasLocation()).distinct().count() > 1) return Optional.of(String.join("\t", "M", this.pack, id.toString(), hex(0)));
            long[] h = this.quads(quads);
            long more = mix(mix(1L, m.getTopGuiLight().lightLikeBlock() ? 1L : 0L), this.sprite(m.resolveParticleMaterial(m.getTopTextureSlots(), null).sprite()));
            for (ItemDisplayContext d : ItemDisplayContext.values()) {
                ItemTransform t = m.getTopTransforms().getTransform(d);
                more = mix(more, t == ItemTransform.NO_TRANSFORM ? 0L : 1L);
                for (Vector3fc v : List.of(t.rotation(), t.translation(), t.scale())) more = mix(mix(mix(more, v.x()), v.y()), v.z());
            }
            boolean layered = m.getTopGeometry() != UnbakedGeometry.EMPTY && !(m.getTopGeometry() instanceof UnbakedCuboidGeometry);
            return Optional.of(String.join("\t", "M", this.pack, id.toString(), layered ? hex(mix(h[1], more)) + "\tlayered" : hex(mix(h[0], more))));
        }

        void items(ModelBakery.BakingResult baked, ClientItemInfoLoader.LoadedClientInfos infos, List<ItemStack> stacks, List<String> out) throws Exception {
            GrassColor.init((int[])call(LegacyStuffWrapper.class, "getPixels", this.manager, Identifier.withDefaultNamespace("textures/colormap/grass.png")));
            ModelManager models = make(ModelManager.class);
            field(ModelManager.class, "bakedItemStackModels").set(models, baked.itemStackModels());
            field(ModelManager.class, "itemProperties").set(models, baked.itemProperties());
            field(ModelManager.class, "missingModels").set(models, baked.missingModels());
            ItemModelResolver resolver = new ItemModelResolver(models);

            // 아이템 정의가 가리키는 모델을 모두. 이미 구운 것이 모델 안에 남아 있어서 baker 없이 꺼낼 수 있다
            TreeSet<Identifier> used = new TreeSet<>();
            infos.contents().values().forEach(i -> i.model().resolveDependencies(used::add));
            for (Identifier id : used) this.itemModel(id).ifPresent(out::add);

            // 이 팩의 정의에 적힌 custom_model_data 값마다 그 값을 가진 아이템을 하나씩 더 시험한다
            TreeMap<String, String> definitions = itemDefinitions(this.manager);
            definitions.put("nothing:here", "{}");
            Map<String, List<ItemStack>> extra = new HashMap<>();
            definitions.forEach((id, json) -> extra.put(id, Stacks.forDefinition(json)));
            if (trace == null) {
                FriendlyByteBuf buf = new FriendlyByteBuf(Unpooled.buffer());
                List<String> with = definitions.keySet().stream().filter(k -> !extra.get(k).isEmpty()).toList();
                buf.writeVarInt(with.size());
                for (String id : with) {
                    buf.writeUtf(id);
                    buf.writeVarInt(extra.get(id).size());
                    for (ItemStack s : extra.get(id)) Stacks.write(buf, s);
                }
                write(this.extraFile, buf);
            }

            List<String> ids = new ArrayList<>(definitions.keySet());
            String[] lines = new String[ids.size()];
            each(t -> {
                Evaluator e = new Evaluator(this, resolver);
                List<ItemStack> mine = stacks.stream().map(ItemStack::copy).toList();
                for (int i = t; i < lines.length; i += THREADS) {
                    if (this.wantName != null && !this.wantName.equals(ids.get(i))) continue;
                    ClientItem.Properties p = baked.itemProperties().getOrDefault(Identifier.parse(ids.get(i)), ClientItem.Properties.DEFAULT);
                    String json = definitions.get(ids.get(i));
                    e.definition(ids.get(i), json, mine, extra.get(ids.get(i)), this.vanilla || this.wantKind != null || !json.equals(vanillaItems.get(ids.get(i))));
                    long h = mix(mix(mix(0L, p.handAnimationOnSwap() ? 1L : 0L), p.oversizedInGui() ? 1L : 0L), p.swapAnimationScale());
                    ClientItem info = infos.contents().get(Identifier.parse(ids.get(i)));
                    // 꾸러미 안의 아이템까지는 의존 관계에 나오지 않는다
                    boolean layered = info != null && (this.layered(info.model()) || json.contains("bundle/selected_item"));
                    lines[i] = String.join("\t", "I", this.pack, ids.get(i), layered ? hex(mix(e.grouped, h)) + "\tlayered" : hex(mix(e.ordered, h)));
                }
            });
            if (trace == null) out.addAll(List.of(lines));
        }
    }

    interface Work { void run(int thread) throws Exception; }

    static void each(Work work) throws Exception {
        List<Callable<Void>> jobs = new ArrayList<>();
        for (int t = 0; t < THREADS; t++) {
            int thread = t;
            jobs.add(() -> {
                work.run(thread);
                return null;
            });
        }
        if (trace != null)
            for (Callable<Void> j : jobs) j.call();
        else
            for (Future<Void> f : pool.invokeAll(jobs)) f.get();
    }

    /** 정의 하나를 여러 아이템, 여러 쓰임새, 여러 사정에서 그려 본다. 스레드마다 하나. */
    static class Evaluator {
        static final Class<?> LAYER = ItemStackRenderState.LayerRenderState.class;
        static final MethodHandle LAYERS = getter(ItemStackRenderState.class, "layers"), COUNT = getter(ItemStackRenderState.class, "activeLayerCount"), QUADS = getter(LAYER, "quads"),
            BLOCK_LIGHT = getter(LAYER, "usesBlockLight"), PARTICLE = getter(LAYER, "particleMaterial"), LOCAL = getter(LAYER, "localTransform"), FOIL = getter(LAYER, "foilType"),
            TINTS = getter(LAYER, "tintLayers"), SPECIAL = getter(LAYER, "specialRenderer"), APPLY = applyTransform();

        final Session session;
        final ItemModelResolver resolver;
        final ItemStackRenderState state = new ItemStackRenderState();
        final Map<ItemQuads, long[]> known = new IdentityHashMap<>();
        final FakeLevel overworld = FakeLevel.create(Level.OVERWORLD, new GlobalPos(Level.OVERWORLD, new BlockPos(100, 64, -200)), 90.0F, 3);
        final FakeLevel nether = FakeLevel.create(Level.NETHER, new GlobalPos(Level.NETHER, new BlockPos(10, 70, 20)), 200.5F, 5);
        final FakeMob mob = make(FakeMob.class);
        final FakePlayer player = FakePlayer.create();
        final float[] matrix = new float[16];
        long ordered, grouped;

        Evaluator(Session session, ItemModelResolver resolver) {
            this.session = session;
            this.resolver = resolver;
            this.mob.world = this.nether;
            this.player.world = this.overworld;
            FakeMinecraft.CAMERA.set(this.player);
        }

        /** thorough 가 아니면 (바닐라와 같은 정의) 몇 가지 아이템으로만 그려 본다. 조건은 바닐라 팩에서 다 따졌고, 모델마다의 면은 M 줄이 따로 비교한다. */
        void definition(String id, String json, List<ItemStack> stacks, List<ItemStack> extra, boolean thorough) {
            this.ordered = this.grouped = 0;
            Identifier model = Identifier.parse(id);
            // 1. 월드도 든 사람도 없을 때: 아이템 전부
            Optional<ItemStack> own = BuiltInRegistries.ITEM.getOptional(model).map(ItemStack::new).filter(s -> !s.isEmpty());
            own.ifPresent(s -> this.all(s, null, null));
            for (List<ItemStack> list : List.of(stacks, extra))
                for (int i = 0; i < list.size(); i++) {
                    ItemStack s = list.get(i);
                    if (!thorough && Arrays.binarySearch(Stacks.WITH_OWNER, i) < 0) continue;
                    s.set(DataComponents.ITEM_MODEL, model);
                    this.all(s, null, null);
                }
            // 2. 든 사람과 월드가 있을 때: 몇 개만. 목표가 없는 나침반과 random 시계는 바닐라가 진짜 난수를 써서 비교할 수 없다
            if (!thorough || json.contains("\"random\"") || json.contains("\"none\"")) return;
            List<ItemStack> some = new ArrayList<>();
            own.ifPresent(some::add);
            for (int i : Stacks.WITH_OWNER) some.add(stacks.get(i).copy());
            for (ItemStack s : some) {
                s.set(DataComponents.LODESTONE_TRACKER, stacks.get(Stacks.TRACKER).get(DataComponents.LODESTONE_TRACKER));
                if (!json.contains("\"recovery\"")) {  // 만회 나침반은 플레이어가 들어야 목표가 있다
                    this.overworld.time = 100;
                    this.all(s, this.overworld, null);
                    this.nether.time = 205;
                    this.mob.using = s;
                    if (!json.contains("\"lodestone\"")) this.all(s, this.nether, this.mob);  // 자석석은 오버월드에 있다
                    this.overworld.time = 400;
                    this.all(s, this.overworld, new Frame(this.overworld));
                }
                this.player.using = s;
                for (int time : new int[]{300, 301, 302, 305, 350}) {
                    this.overworld.time = time;
                    this.all(s, this.overworld, this.player);
                }
            }
        }

        void all(ItemStack stack, ClientLevel level, ItemOwner owner) {
            for (ItemDisplayContext display : ItemDisplayContext.values()) {
                try {
                    this.resolver.updateForTopItem(this.state, stack, display, level, owner, 1234 + display.ordinal());
                    this.add(stack, display);
                } catch (Throwable e) {
                    throw new RuntimeException(stack + " " + display, e);
                }
            }
        }

        void add(ItemStack stack, ItemDisplayContext display) throws Throwable {
            ItemStackRenderState.LayerRenderState[] layers = (ItemStackRenderState.LayerRenderState[])LAYERS.invoke(this.state);
            int count = (int)COUNT.invoke(this.state);
            long a = mix(mix(mix(0L, (long)count), this.state.isAnimated() ? 1L : 0L), this.state.isOversizedInGui() ? 1L : 0L), b = a;
            if (trace != null) trace.append(BuiltInRegistries.ITEM.getKey(stack.getItem())).append(" ").append(display.getSerializedName()).append(" 층 ").append(count).append(" 움직임 ").append(this.state.isAnimated() ? 1 : 0).append("\n");
            for (int i = 0; i < count; i++) {
                ItemStackRenderState.LayerRenderState l = layers[i];
                ItemQuads quads = (ItemQuads)QUADS.invoke(l);
                long[] q = this.known.computeIfAbsent(quads, k -> this.session.quads(k.all()));
                long h = mix(mix(5L, (boolean)BLOCK_LIGHT.invoke(l) ? 1L : 0L), this.session.sprite(((Material.Baked)PARTICLE.invoke(l)).sprite()));
                PoseStack.Pose pose = new PoseStack.Pose();
                APPLY.invoke(l, pose);
                pose.pose().get(this.matrix);
                for (float f : this.matrix) h = mix(h, f);
                ((Matrix4f)LOCAL.invoke(l)).get(this.matrix);
                for (float f : this.matrix) h = mix(h, f);
                h = mix(h, (long)((Enum<?>)FOIL.invoke(l)).ordinal());
                IntList tints = (IntList)TINTS.invoke(l);
                h = mix(h, tints == null ? 0L : tints.size());
                if (tints != null)
                    for (int k = 0; k < tints.size(); k++) h = mix(h, Integer.toUnsignedLong(tints.getInt(k)));
                Object special = SPECIAL.invoke(l);
                h = mix(h, special == null ? "" : specialName(special));
                a = mix(mix(a, h), q[0]);
                b = mix(mix(b, h), q[1]);
                if (trace != null) {
                    pose.pose().get(this.matrix);
                    trace.append("  면 ").append(quads.all().size()).append(" 반짝임 ").append(((Enum<?>)FOIL.invoke(l)).ordinal()).append(" 색");
                    for (int k = 0; tints != null && k < tints.size(); k++) trace.append(String.format(" %08x", tints.getInt(k)));
                    trace.append(" ").append(special == null ? "" : specialName(special)).append(" 자리");
                    for (float f : this.matrix) trace.append(String.format(" %08x", bits(f)));
                    trace.append("\n");
                    if (display == ItemDisplayContext.NONE)
                        for (BakedQuad k : quads.all()) trace.append("    ").append(this.session.text(k)).append("\n");
                }
            }
            this.ordered = mix(this.ordered, a);
            this.grouped = mix(this.grouped, b);
        }

        static String specialName(Object renderer) {
            String n = renderer.getClass().getSimpleName().replace("SpecialRenderer", "").replaceAll("(?<!^)([A-Z])", "_$1").toLowerCase(Locale.ROOT);
            return "minecraft:" + (n.equals("skull") ? "head" : n);
        }

        static MethodHandle applyTransform() {
            try {
                Method m = LAYER.getDeclaredMethod("applyTransform", PoseStack.Pose.class);
                m.setAccessible(true);
                return MethodHandles.lookup().unreflect(m);
            } catch (ReflectiveOperationException e) {
                throw new RuntimeException(e);
            }
        }
    }

    // ---- 시험에 쓰는 아이템 ----

    static class Stacks {
        static final int TRACKER = 23;
        static final int[] WITH_OWNER = {0, 26, 30, 37};  // 여러 사정에서도 그려 보는 것
        static final String[] JSON = {
            /* 0 */ "{'id':'stone'}",
            "{'id':'paper','count':37}",
            "{'id':'diamond_sword'}",
            "{'id':'diamond_sword','components':{'damage':1}}",
            "{'id':'diamond_sword','components':{'damage':800}}",
            /* 5 */ "{'id':'diamond_sword','components':{'damage':1560}}",
            "{'id':'diamond_sword','components':{'damage':1561,'unbreakable':{}}}",
            "{'id':'diamond_sword','components':{'enchantments':{'sharpness':3,'fire_aspect':1}}}",
            "{'id':'paper','components':{'enchantment_glint_override':true}}",
            "{'id':'diamond_sword','components':{'enchantments':{'sharpness':3},'enchantment_glint_override':false}}",
            /* 10 */ "{'id':'leather_chestplate','components':{'dyed_color':1193046,'trim':{'material':'gold','pattern':'coast'}}}",
            "{'id':'iron_chestplate','components':{'trim':{'material':'redstone','pattern':'sentry'}}}",
            "{'id':'iron_helmet','components':{'trim':{'material':{'palette_id':'trim/gold','description':'x'},'pattern':'sentry'}}}",
            "{'id':'potion','components':{'potion_contents':{'potion':'swiftness'}}}",
            "{'id':'potion','components':{'potion_contents':{'potion':'swiftness','custom_color':16711680}}}",
            /* 15 */ "{'id':'splash_potion','components':{'potion_contents':{'potion':'turtle_master','custom_effects':[{'id':'speed','amplifier':200,'duration':100},{'id':'luck','show_particles':false,'duration':5,'ambient':true}]}}}",
            "{'id':'tipped_arrow','components':{'potion_contents':{'custom_effects':[{'id':'luck','show_particles':false,'duration':5}]}}}",
            "{'id':'firework_star','components':{'firework_explosion':{'shape':'star','colors':[16711680],'has_trail':true}}}",
            "{'id':'firework_star','components':{'firework_explosion':{'shape':'creeper','colors':[16711680,65280,255,1],'fade_colors':[5],'has_twinkle':true}}}",
            "{'id':'firework_rocket','count':3,'components':{'fireworks':{'flight_duration':2,'explosions':[{'shape':'star','colors':[1]},{'shape':'burst','has_trail':true}]}}}",
            /* 20 */ "{'id':'paper','components':{'custom_model_data':{'floats':[1.5,2,-3.25],'flags':[true,false],'strings':['a','b'],'colors':[16711680,-1,[0.5,0.25,1.0]]}}}",
            "{'id':'paper','components':{'custom_model_data':{'floats':[0.5],'strings':['b']}}}",
            "{'id':'compass'}",
            "{'id':'compass','components':{'lodestone_tracker':{'target':{'dimension':'overworld','pos':[10,64,-30]},'tracked':true}}}",
            "{'id':'clock','components':{'enchantment_glint_override':true}}",
            /* 25 */ "{'id':'recovery_compass','components':{'enchantment_glint_override':true}}",
            "{'id':'crossbow'}",
            "{'id':'crossbow','components':{'charged_projectiles':[{'id':'arrow'}]}}",
            "{'id':'crossbow','components':{'charged_projectiles':[{'id':'arrow'},{'id':'firework_rocket'}],'enchantments':{'quick_charge':2}}}",
            "{'id':'bundle','components':{'bundle_contents':[{'id':'stone','count':5},{'id':'diamond_sword','components':{'damage':3,'enchantments':{'mending':1}}},{'id':'bundle','components':{'bundle_contents':[{'id':'egg','count':3}]}},{'id':'leather_boots','components':{'dyed_color':255}}]}}",
            /* 30 */ "{'id':'trident','components':{'enchantments':{'riptide':1}}}",
            "{'id':'light','components':{'block_state':{'level':'7'}}}",
            "{'id':'beehive','components':{'block_state':{'honey_level':'5','facing':'north'}}}",
            "{'id':'shield','components':{'base_color':'red','banner_patterns':[{'pattern':'creeper','color':'lime'}]}}",
            "{'id':'egg','count':16}",
            /* 35 */ "{'id':'bucket','count':5}",
            "{'id':'paper','components':{'custom_name':'Excalibur','item_name':{'text':'x','color':'red'},'lore':['a',{'text':'b','bold':true}]}}",
            "{'id':'bow','components':{'custom_name':{'text':'Excalibur','italic':false}}}",
            "{'id':'paper','components':{'custom_name':{'translate':'a.b','with':['x',{'text':'y'}]}}}",
            "{'id':'enchanted_book','components':{'stored_enchantments':{'mending':1}}}",
            /* 40 */ "{'id':'writable_book','components':{'writable_book_content':{'pages':['one','two']}}}",
            "{'id':'written_book','components':{'written_book_content':{'title':'T','author':'A','generation':2,'resolved':true,'pages':['p1',{'text':'p2','color':'blue'}]}}}",
            "{'id':'music_disc_cat'}",
            "{'id':'shulker_box','components':{'container':[{'slot':3,'item':{'id':'stone','count':7}},{'slot':5,'item':{'id':'diamond_axe','components':{'damage':5}}}]}}",
            "{'id':'elytra','components':{'damage':431}}",
            /* 45 */ "{'id':'villager_spawn_egg','components':{'villager/variant':'desert'}}",
            "{'id':'paper','components':{'custom_data':{'a':1,'b':{'c':'x','d':[1,2]},'e':1.5}}}",
            "{'id':'paper','components':{'max_stack_size':1,'rarity':'epic','map_id':5}}",
            "{'id':'player_head','components':{'profile':{'name':'Notch'}}}",
            "{'id':'bundle','components':{'bundle_contents':[{'id':'iron_sword','components':{'enchantment_glint_override':true}},{'id':'ender_pearl','count':16},{'id':'potion','components':{'potion_contents':{'potion':'healing'}}}]}}",
            /* 50 고른 것이 또 꾸러미 */ "{'id':'bundle','components':{'bundle_contents':[{'id':'bundle','components':{'bundle_contents':[{'id':'egg','count':3},{'id':'diamond_sword'}]}}]}}",
            /* 무게의 분모가 int 를 넘는다 */ "{'id':'bundle','components':{'bundle_contents':[" + String.join(",", Stream.of(99, 97, 95, 89, 83).map(n -> "{'id':'paper','components':{'max_stack_size':" + n + "}}").toList()) + "]}}",
        };

        static List<ItemStack> common() {
            var ops = registries.createSerializationContext(JsonOps.INSTANCE);
            List<ItemStack> out = new ArrayList<>();
            for (String s : JSON) out.add(ItemStack.CODEC.parse(ops, JsonParser.parseString(s.replace('\'', '"'))).getOrThrow());
            BundleItem.toggleSelectedItem(out.get(29), 1);
            BundleItem.toggleSelectedItem(out.get(49), 2);
            BundleItem.toggleSelectedItem(out.get(50), 0);
            return out;
        }

        static List<ItemStack> forDefinition(String json) {
            List<JsonObject> data = new ArrayList<>();
            try {
                walk(JsonParser.parseString(json), data);
            } catch (RuntimeException e) {
                return List.of();  // 틀린 json 도 시험한다
            }
            List<ItemStack> out = new ArrayList<>();
            for (JsonObject d : data.subList(0, Math.min(data.size(), 400))) {
                JsonObject stack = new JsonObject(), components = new JsonObject();
                stack.addProperty("id", "paper");
                components.add("custom_model_data", d);
                stack.add("components", components);
                ItemStack.CODEC.parse(registries.createSerializationContext(JsonOps.INSTANCE), stack).result().ifPresent(out::add);
            }
            return out;
        }

        private static void walk(JsonElement e, List<JsonObject> out) {
            if (e instanceof JsonArray a) a.forEach(x -> walk(x, out));
            if (!(e instanceof JsonObject o)) return;
            o.entrySet().forEach(x -> walk(x.getValue(), out));
            if (!o.has("property") || !o.get("property").getAsString().endsWith("custom_model_data")) return;
            int index = o.has("index") ? o.get("index").getAsInt() : 0;
            if (index < 0 || index > 64) return;
            if (o.has("entries")) {
                float scale = o.has("scale") ? o.get("scale").getAsFloat() : 1;
                TreeSet<Float> values = new TreeSet<>();
                for (JsonElement x : o.getAsJsonArray("entries")) {
                    float t = x.getAsJsonObject().get("threshold").getAsFloat() / scale;
                    values.addAll(List.of(t, t - 0.25F, t + 0.25F));
                }
                for (float v : values) out.add(at("floats", index, 0, v));
            }
            if (o.has("cases"))
                for (JsonElement x : o.getAsJsonArray("cases")) {
                    JsonElement when = x.getAsJsonObject().get("when");
                    for (JsonElement w : when instanceof JsonArray a ? a.asList() : List.of(when)) out.add(at("strings", index, "", w.getAsString()));
                }
            if (o.has("on_true")) out.add(at("flags", index, false, true));
        }

        private static JsonObject at(String list, int index, Object filler, Object value) {
            JsonArray a = new JsonArray();
            for (int i = 0; i <= index; i++) a.add(new Gson().toJsonTree(i == index ? value : filler));
            JsonObject o = new JsonObject();
            o.add(list, a);
            return o;
        }

        static void write(FriendlyByteBuf buf, ItemStack s) {
            FakePlayer user = FakePlayer.create();
            buf.writeUtf(BuiltInRegistries.ITEM.getKey(s.getItem()).toString());
            for (int v : new int[]{s.getCount(), BundleItem.getSelectedItemIndex(s) + 1, s.getUseDuration(user), CrossbowItem.getChargeDuration(s, user)}) buf.writeVarInt(v);
            CompoundTag tag = new CompoundTag();
            var ops = registries.createSerializationContext(NbtOps.INSTANCE);
            for (TypedDataComponent<?> c : s.getComponents())
                if (!c.type().isTransient()) tag.put(BuiltInRegistries.DATA_COMPONENT_TYPE.getKey(c.type()).toString(), c.encodeValue(ops).getOrThrow());
            buf.writeNbt(tag);
        }
    }

    /** 레지스트리와 태그는 서버가 보내는 패킷과 같은 모양으로 적는다. 그 뒤에 모든 아이템의 기본형, 시험할 아이템. */
    static void writeStacks(Path file, List<ItemStack> stacks) throws IOException {
        FriendlyByteBuf buf = new FriendlyByteBuf(Unpooled.buffer());
        List<ResourceKey<? extends Registry<?>>> dynamic = List.of(Registries.ENCHANTMENT, Registries.TRIM_MATERIAL, Registries.TRIM_PATTERN, Registries.JUKEBOX_SONG);
        buf.writeVarInt(dynamic.size());
        for (ResourceKey<? extends Registry<?>> key : dynamic) {
            FriendlyByteBuf one = new FriendlyByteBuf(Unpooled.buffer());
            List<String> names = names(key);
            one.writeUtf(key.identifier().toString());
            one.writeVarInt(names.size());
            for (String n : names) {
                one.writeUtf(n);
                one.writeBoolean(true);
                one.writeNbt(new CompoundTag());
            }
            buf.writeVarInt(one.readableBytes());
            buf.writeBytes(one);
        }
        FriendlyByteBuf tags = new FriendlyByteBuf(Unpooled.buffer());
        List<Registry<?>> tagged = List.of(BuiltInRegistries.ITEM, BuiltInRegistries.POTION, BuiltInRegistries.ATTRIBUTE);
        tags.writeVarInt(tagged.size());
        for (Registry<?> r : tagged) tags(tags, r);
        buf.writeVarInt(tags.readableBytes());
        buf.writeBytes(tags);

        List<ItemStack> own = BuiltInRegistries.ITEM.stream().map(ItemStack::new).filter(s -> !s.isEmpty()).toList();
        for (List<ItemStack> list : List.of(own, stacks)) {
            buf.writeVarInt(list.size());
            for (ItemStack s : list) Stacks.write(buf, s);
        }
        buf.writeVarInt(Stacks.TRACKER);
        buf.writeVarInt(Stacks.WITH_OWNER.length);
        for (int i : Stacks.WITH_OWNER) buf.writeVarInt(i);
        write(file, buf);
    }

    static <T> List<String> names(ResourceKey<? extends Registry<?>> key) {
        return registries.lookupOrThrow((ResourceKey<Registry<T>>)key).listElementIds().map(k -> k.identifier().toString()).toList();
    }

    static <T> void tags(FriendlyByteBuf buf, Registry<T> r) {
        buf.writeUtf(r.key().identifier().toString());
        var all = r.getTags().toList();
        buf.writeVarInt(all.size());
        for (var t : all) {
            buf.writeUtf(t.key().location().toString());
            buf.writeVarInt(t.size());
            for (Holder<T> h : t) buf.writeVarInt(r.getId(h.value()));
        }
    }

    static void write(Path file, FriendlyByteBuf buf) throws IOException {
        byte[] bytes = new byte[buf.readableBytes()];
        buf.readBytes(bytes);
        Files.write(file, bytes);
    }

    // ---- 가짜 월드와 엔티티. 생성자를 부르지 않고 만들어서, 아이템 모델이 묻는 것만 답한다 ----

    static class FakeMinecraft extends Minecraft {
        static final ThreadLocal<Entity> CAMERA = new ThreadLocal<>();

        FakeMinecraft() {
            super(null);
        }

        @Override
        public boolean hasShiftDown() {
            return true;
        }

        @Override
        public Entity getCameraEntity() {
            return CAMERA.get();
        }
    }

    static class FakeSkins extends PlayerSkinRenderCache {
        FakeSkins() {
            super(null, null, null);
        }

        @Override
        public RenderInfo getOrDefault(ResolvableProfile profile) {
            return null;
        }
    }

    static class FakeLevel extends ClientLevel {
        ResourceKey<Level> where;
        long time;
        LevelData.RespawnData spawn;
        EnvironmentAttributeSystem environment;
        TickRateManager ticks;
        RegistryAccess access;

        FakeLevel() {
            super(null, null, null, null, 0, 0, null, 0);
        }

        static FakeLevel create(ResourceKey<Level> where, GlobalPos spawn, float sun, int moon) {
            FakeLevel l = make(FakeLevel.class);
            l.where = where;
            l.spawn = new LevelData.RespawnData(spawn, 0, 0);
            l.environment = EnvironmentAttributeSystem.builder().addConstantLayer(EnvironmentAttributes.SUN_ANGLE, v -> sun).addConstantLayer(EnvironmentAttributes.MOON_PHASE, v -> MoonPhase.values()[moon]).build();
            l.ticks = new TickRateManager();
            l.access = (RegistryAccess)Proxy.newProxyInstance(Models.class.getClassLoader(), new Class<?>[]{RegistryAccess.class}, (p, m, a) -> {
                if (m.getName().equals("hashCode")) return 1;
                if (m.getName().equals("equals")) return p == a[0];
                try {
                    return m.invoke(registries, a);
                } catch (InvocationTargetException e) {
                    throw e.getCause();
                }
            });
            return l;
        }

        @Override
        public ResourceKey<Level> dimension() {
            return this.where;
        }

        @Override
        public long getGameTime() {
            return this.time;
        }

        @Override
        public LevelData.RespawnData getRespawnData() {
            return this.spawn;
        }

        @Override
        public EnvironmentAttributeSystem environmentAttributes() {
            return this.environment;
        }

        @Override
        public TickRateManager tickRateManager() {
            return this.ticks;
        }

        @Override
        public RegistryAccess registryAccess() {
            return this.access;
        }

        @Override
        public void registerForCleaning(CacheSlot<ClientLevel, ?> slot) {
        }
    }

    static class FakeMob extends Zombie {
        static final PlayerTeam TEAM = new PlayerTeam(new Scoreboard(), "t");
        static {
            TEAM.setColor(Optional.of(TeamColor.GREEN));
        }
        Level world;
        ItemStack using;

        FakeMob() {
            super(null);
        }

        @Override
        public Level level() {
            return this.world;
        }

        @Override
        public Vec3 position() {
            return new Vec3(1.5, 64, 2.25);
        }

        @Override
        public float getVisualRotationYInDegrees() {
            return 135;
        }

        @Override
        public boolean isUsingItem() {
            return true;
        }

        @Override
        public ItemStack getUseItem() {
            return this.using;
        }

        @Override
        public int getUseItemRemainingTicks() {
            return 10;
        }

        @Override
        public HumanoidArm getMainArm() {
            return HumanoidArm.LEFT;
        }

        @Override
        public PlayerTeam getTeam() {
            return TEAM;
        }

        @Override
        public Holder<EntityType<?>> typeHolder() {
            return (Holder)EntityTypes.ZOMBIE.builtInRegistryHolder();
        }
    }

    static class FakePlayer extends LocalPlayer {
        Level world;
        ItemStack using;
        Inventory inventory;

        FakePlayer() {
            super(null, null, null, null, null, null, false, null, null);
        }

        static FakePlayer create() {
            FakePlayer p = make(FakePlayer.class);
            FakeInventory inventory = make(FakeInventory.class);
            FakeMenu menu = make(FakeMenu.class);
            inventory.owner = menu.owner = p;
            p.using = ItemStack.EMPTY;
            p.fishing = make(FishingHook.class);
            p.inventory = inventory;
            p.containerMenu = menu;
            return p;
        }

        @Override
        public Level level() {
            return this.world;
        }

        @Override
        public Vec3 position() {
            return new Vec3(-30.25, 70, 12.75);
        }

        @Override
        public float getVisualRotationYInDegrees() {
            return -400;
        }

        @Override
        public boolean isUsingItem() {
            return true;
        }

        @Override
        public ItemStack getUseItem() {
            return this.using;
        }

        @Override
        public int getUseItemRemainingTicks() {
            return 13;
        }

        @Override
        public ItemStack getMainHandItem() {
            return this.using;
        }

        @Override
        public ItemStack getItemHeldByArm(HumanoidArm arm) {
            return this.using;
        }

        @Override
        public HumanoidArm getMainArm() {
            return HumanoidArm.RIGHT;
        }

        @Override
        public PlayerTeam getTeam() {
            return null;
        }

        @Override
        public Inventory getInventory() {
            return this.inventory;
        }

        @Override
        public Optional<GlobalPos> getLastDeathLocation() {
            return Optional.of(new GlobalPos(Level.OVERWORLD, new BlockPos(-500, 20, 77)));
        }

        @Override
        public ItemCooldowns getCooldowns() {
            return new ItemCooldowns() {
                @Override
                public float getCooldownPercent(ItemStack item, float a) {
                    return 0.4F;
                }
            };
        }

        @Override
        public Holder<EntityType<?>> typeHolder() {
            return (Holder)EntityTypes.PLAYER.builtInRegistryHolder();
        }
    }

    static class FakeInventory extends Inventory {
        FakePlayer owner;

        FakeInventory() {
            super(null, null);
        }

        @Override
        public ItemStack getSelectedItem() {
            return this.owner.using;
        }
    }

    static class FakeMenu extends ChestMenu {
        FakePlayer owner;

        FakeMenu() {
            super(null, 0, null, null, 0);
        }

        @Override
        public ItemStack getCarried() {
            return this.owner.using;
        }
    }

    record Frame(Level level) implements ItemOwner {
        @Override
        public Vec3 position() {
            return new Vec3(8.5, 65.5, 8.96875);
        }

        @Override
        public float getVisualRotationYInDegrees() {
            return 90;
        }
    }

    // ---- 함정을 모아 둔 시험용 팩 ----

    static class TestPack {
        static final Random RANDOM = new Random(20261227);
        static final String[] DIRECTIONS = {"down", "up", "north", "south", "west", "east"};
        static final int RANDOM_MODELS = 60;
        static Path root;
        static int items = 0;

        static void write(Path at) throws Exception {
            root = at;
            Files.createDirectories(root);
            Files.writeString(root.resolve("pack.mcmeta"), "{\"pack\":{\"description\":\"t\",\"min_format\":97,\"max_format\":97}}");
            textures();
            models();
            blockStates();
            items();
        }

        static void json(String path, String text) throws Exception {
            Path p = root.resolve("assets/" + path);
            Files.createDirectories(p.getParent());
            Files.writeString(p, text.replace('\'', '"'));
        }

        /** alpha: 0 불투명, 1 구멍, 2 반투명까지 */
        static void png(String path, int width, int height, int alpha) throws Exception {
            BufferedImage im = new BufferedImage(width, height, BufferedImage.TYPE_INT_ARGB);
            for (int y = 0; y < height; y++)
                for (int x = 0; x < width; x++) {
                    int a = alpha == 0 ? 255 : alpha == 1 ? (RANDOM.nextInt(3) == 0 ? 0 : 255) : RANDOM.nextInt(4) == 0 ? 0 : RANDOM.nextInt(256);
                    im.setRGB(x, y, a << 24 | RANDOM.nextInt(1 << 24));
                }
            Path p = root.resolve("assets/" + path + ".png");
            Files.createDirectories(p.getParent());
            ImageIO.write(im, "png", p.toFile());
        }

        static void png(String path, int width, int height, int alpha, String meta) throws Exception {
            png(path, width, height, alpha);
            json(path + ".png.mcmeta", meta);
        }

        static float number(float... choices) {
            return RANDOM.nextInt(3) == 0 ? choices[RANDOM.nextInt(choices.length)] : Math.round((RANDOM.nextFloat() * 48 - 16) * 100) / 100F;
        }

        static float uv() {
            return RANDOM.nextInt(2) == 0 ? RANDOM.nextInt(17) : Math.round(RANDOM.nextFloat() * 1600) / 100F;
        }

        static boolean outside(float[] v) {
            for (float f : v)
                if (f < 0 || f > 16) return true;
            return false;
        }

        static void textures() throws Exception {
            png("t/textures/block/solid", 16, 16, 0);
            png("t/textures/block/holes", 16, 16, 1);
            png("t/textures/block/glass", 16, 16, 2);
            png("t/textures/block/big", 64, 32, 1);
            png("t/textures/block/small", 8, 8, 1);
            png("t/textures/filtered_out", 16, 16, 0);
            png("t/textures/block/filtered_out", 16, 16, 0);
            png("t/textures/block/anim", 16, 64, 1, "{'animation':{'interpolate':true,'frametime':3}}");
            png("t/textures/block/anim2", 32, 32, 2, "{'animation':{'width':16,'height':16,'frames':[3,{'index':1,'time':5},0,9]}}");
            png("t/textures/block/anim_one", 16, 32, 1, "{'animation':{'frames':[1]}}");
            png("t/textures/block/anim_bad_size", 16, 24, 0, "{'animation':{}}");
            png("t/textures/block/anim_bad_time", 16, 32, 0, "{'animation':{'frametime':0}}");
            png("t/textures/block/bad_meta", 16, 16, 0, "{'animation':");
            png("t/textures/block/null_meta", 16, 16, 0, "{'texture':null}");
            png("t/textures/block/other_meta", 16, 16, 0, "{'whatever':3,'texture':{'blur':true,'clamp':false}}");
            for (String s : List.of("auto", "mean", "cutout", "strict_cutout", "dark_cutout"))
                for (int i = 0; i < 3; i++) png("t/textures/block/s_" + s + i, 16 << i % 2, 32, i, "{'texture':{'mipmap_strategy':'" + s + "','alpha_cutoff_bias':" + i * 0.1F + "}}");
            Files.write(root.resolve("assets/t/textures/block/not_png.png"), new byte[]{1, 2, 3});
            png("t/textures/sheets/sheet", 40, 40, 2);
            png("t/textures/block/pal_base", 16, 16, 0);
            BufferedImage base = ImageIO.read(root.resolve("assets/t/textures/block/pal_base.png").toFile());
            Files.createDirectories(root.resolve("assets/t/textures/palettes"));
            for (String name : List.of("key", "a", "b")) {
                BufferedImage im = new BufferedImage(name.equals("b") ? 5 : 4, 1, BufferedImage.TYPE_INT_ARGB);
                for (int x = 0; x < im.getWidth(); x++) im.setRGB(x, 0, name.equals("key") ? base.getRGB(x, 0) : 0x15FF0000 * x + 0x80112233);
                ImageIO.write(im, "png", root.resolve("assets/t/textures/palettes/" + name + ".png").toFile());
            }
            png("t/textures/item/blob", 16, 16, 1);
            png("t/textures/item/blob32", 32, 32, 1);
            png("t/textures/item/wide", 32, 16, 1);
            png("t/textures/item/blob_anim", 16, 48, 1, "{'animation':{'frametime':2}}");
            png("t/textures/item/glassy", 16, 16, 2);
            png("t/textures/gui/sprites/nine", 32, 32, 2, "{'gui':{'scaling':{'type':'nine_slice','width':32,'height':32,'border':{'left':3,'top':4,'right':5,'bottom':6},'stretch_inner':true}}}");
            png("t/textures/gui/sprites/nine_same", 32, 32, 2, "{'gui':{'scaling':{'type':'nine_slice','width':32,'height':32,'border':3}}}");
            png("t/textures/gui/sprites/nine_bad", 32, 32, 2, "{'gui':{'scaling':{'type':'nine_slice','width':8,'height':32,'border':4}}}");
            png("t/textures/gui/sprites/tile", 32, 32, 2, "{'gui':{'scaling':{'type':'tile','width':8,'height':9}}}");
            json("minecraft/atlases/blocks.json", """
                {'sources':[{'type':'single','resource':'t:sheets/sheet','sprite':'t:renamed'},{'type':'minecraft:single','resource':'t:nothing/here'},{'type':'single','resource':'t:filtered_out'},
                {'type':'unstitch','resource':'t:sheets/sheet','divisor_x':10,'divisor_y':10,'regions':[{'sprite':'t:cut/a','x':0,'y':0,'width':4,'height':4},
                {'sprite':'t:cut/b','x':4.5,'y':2.5,'width':4,'height':2},{'sprite':'t:cut/out','x':9,'y':9,'width':4,'height':4}]},
                {'type':'paletted_permutations','textures':['t:block/pal_base','t:nothing/x'],'palette_key':'t:key','permutations':{'a':'t:a','b':'t:b'},'separator':'-'},
                {'type':'filter','pattern':{'namespace':'t','path':'filtered_'}}]}""");
            json("minecraft/atlases/paintings.json", "{'sources':[{'type':'directory','source':'block','prefix':'x/'},{'type':'nope'}]}");
            json("minecraft/atlases/particles.json", "{'sources':[{'type':'directory','source':'block','prefix':'p/'}]}");
        }

        static void models() throws Exception {
            String textures = "'textures':{'a':'t:block/solid','b':'t:block/holes','c':'t:block/glass','d':'t:block/anim2','e':'#f','f':'#g','g':'t:block/big','h':{'sprite':'t:block/solid','force_translucent':true},"
                + "'loop1':'#loop2','loop2':'#loop1','gone':'t:block/no_such','particle':'#e'}";
            float[] angles = {0, 22.5F, 45, -45, 90, 180, 30};
            for (int m = 0; m < RANDOM_MODELS; m++) {
                List<String> elements = new ArrayList<>();
                for (int e = 0; e < 6; e++) {
                    float[] from = {number(0, 8), number(0, 8), number(0, 8)}, to = {number(16, 8), number(16, 8), number(16, 8)};
                    if (RANDOM.nextInt(4) == 0) {
                        int flat = RANDOM.nextInt(3);
                        to[flat] = from[flat];
                    }
                    StringBuilder b = new StringBuilder("{'from':" + Arrays.toString(from) + ",'to':" + Arrays.toString(to));
                    String origin = "'origin':[" + number(0, 8) + "," + number(0, 8) + "," + number(0, 8) + "]", rescale = RANDOM.nextInt(3) == 0 ? ",'rescale':true" : "";
                    switch (RANDOM.nextInt(4)) {
                        case 0 -> b.append(",'rotation':{" + origin + ",'axis':'" + "xyzXYZ".charAt(RANDOM.nextInt(6)) + "','angle':" + number(angles) + rescale + "}");
                        case 1 -> b.append(",'rotation':{" + origin + ",'x':" + number(angles) + ",'y':" + number(angles) + ",'z':" + number(angles) + rescale + "}");
                        case 2 -> b.append(",'rotation':{" + origin + ",'y':" + number(angles) + rescale + "}");
                        default -> { }
                    }
                    if (RANDOM.nextInt(4) == 0) b.append(",'shade_direction_override':'" + DIRECTIONS[RANDOM.nextInt(6)] + "'");
                    if (RANDOM.nextInt(4) == 0) b.append(",'light_emission':" + RANDOM.nextInt(16));
                    List<String> faces = new ArrayList<>();
                    for (int d : new int[]{3, 0, 5, 1, 4, 2}) {
                        if (RANDOM.nextInt(4) == 0 && !faces.isEmpty()) continue;
                        StringBuilder f = new StringBuilder("'" + DIRECTIONS[d] + "':{'texture':'" + new String[]{"#a", "#b", "#c", "#d", "#e", "#h", "a", "#loop1", "#gone", "#none"}[RANDOM.nextInt(10)] + "'");
                        // uv 를 안 적으면 자리에서 나온다. 자리가 0~16 밖이면 투명한 그림에서 굽기가 실패하므로 그때는 적어 준다
                        if (RANDOM.nextInt(2) == 0) f.append(",'uv':[" + uv() + "," + uv() + "," + uv() + "," + uv() + "]");
                        else if (outside(from) || outside(to)) f.append(",'uv':[0,0,16,16]");
                        if (RANDOM.nextInt(3) == 0) f.append(",'rotation':" + new int[]{90, 180, 270, -90, 360}[RANDOM.nextInt(5)]);
                        if (RANDOM.nextInt(2) == 0) f.append(",'cullface':'" + (RANDOM.nextInt(8) == 0 ? "nowhere" : DIRECTIONS[RANDOM.nextInt(6)]) + "'");
                        if (RANDOM.nextInt(3) == 0) f.append(",'tintindex':" + (RANDOM.nextInt(4) - 1));
                        faces.add(f + "}");
                    }
                    elements.add(b + ",'faces':{" + String.join(",", faces) + "}}");
                }
                json("t/models/block/r" + m + ".json", "{" + (m % 3 == 0 ? "'ambientocclusion':" + (m % 2 == 0 ? "false" : "'true'") + "," : "") + textures + ",'elements':[" + String.join(",", elements) + "]}");
            }
            json("t/models/block/child.json", "{'parent':'t:block/r1','textures':{'a':'t:block/holes','g':'t:block/anim','particle':'t:block/small'}}");
            json("t/models/block/grandchild.json", "{'parent':'t:block/child','textures':{'b':'#a','a':'t:cut/a'},'ambientocclusion':false}");
            json("t/models/block/orphan.json", "{'parent':'t:block/no_such','textures':{'particle':'t:block/solid','missingno':'t:block/glass'}}");
            json("t/models/block/cycle1.json", "{'parent':'t:block/cycle2'}");
            json("t/models/block/cycle2.json", "{'parent':'t:block/cycle1','textures':{'particle':'t:block/solid'}}");
            json("t/models/block/below_cycle.json", "{'parent':'t:block/cycle1'}");
            json("t/models/block/item_sprite.json", "{'textures':{'a':'t:item/blob','particle':'t:item/blob'},'elements':[{'from':[0,0,0],'to':[16,16,16],'faces':{'up':{'texture':'#a'}}}]}");
            json("t/models/block/flat.json", "{'parent':'builtin/generated','textures':{'layer0':'t:block/holes','layer1':'t:block/glass','layer3':'t:block/solid'}}");
            json("t/models/block/empty.json", "{'textures':{'particle':'t:block/solid'}}");
            // 투명한 그림의 uv 가 그림 밖이면 굽다가 실패한다. 불투명한 그림은 괜찮다
            json("t/models/block/uv_out_opaque.json", "{'textures':{'a':'t:block/solid'},'elements':[{'from':[0,0,0],'to':[16,16,16],'faces':{'up':{'texture':'#a','uv':[-4,0,20,16]}}}]}");
            json("t/models/block/uv_out_clear.json", "{'textures':{'a':'t:block/holes'},'elements':[{'from':[0,0,0],'to':[16,16,16],'faces':{'up':{'texture':'#a','uv':[-4,0,20,16]}}}]}");
            json("t/models/block/uv_animated.json", "{'textures':{'a':'t:block/anim2'},'elements':[{'from':[0,0,0],'to':[16,16,16],'faces':{'up':{'texture':'#a','uv':[4,4,5,5]},'down':{'texture':'#a','uv':[0,0,0.5,0.5]}}}]}");
            String cube = "'from':[0,0,0],'to':[16,16,16]", up = "'faces':{'up':{'texture':'#a'}}";
            String[] broken = {
                "{'elements':[{'from':[-17,0,0],'to':[16,16,16]," + up + "}]}", "{'elements':[{'from':[0,0,0],'to':[16,16,33]," + up + "}]}", "{'elements':[{" + cube + ",'faces':{}}]}",
                "{'elements':[{" + cube + ",'faces':{'top':{'texture':'#a'}}}]}", "{'elements':[{" + cube + ",'light_emission':16," + up + "}]}", "{'elements':[{" + cube + ",'faces':{'up':{'texture':'#a','rotation':45}}}]}",
                "{'elements':[{" + cube + ",'faces':{'up':{'uv':[0,0,1,1]}}}]}", "{'elements':[{" + cube + ",'rotation':{'origin':[0,0,0]}," + up + "}]}", "{'elements':[{" + cube + ",'rotation':{'origin':[0,0,0],'axis':'x'}," + up + "}]}",
                "{'elements':[{'from':[0,0],'to':[16,16,16]," + up + "}]}", "{'textures':{'a':''}}", "{'textures':{'a':'Not Valid'}}", "{'textures':{'a':3}}", "{'gui_light':'top'}", "{'display':{'gui':{'scale':[1,1]}}}",
                "{'parent':'Bad Name'}", "{'textures':{}", "[]", "{'elements':[{" + cube + ",'shade_direction_override':'x'," + up + "}]}", "{'elements':null}"};
            for (int i = 0; i < broken.length; i++) json("t/models/block/broken" + i + ".json", broken[i]);

            json("t/models/item/gen.json", "{'parent':'item/generated','textures':{'layer0':'t:item/blob','layer1':'t:item/blob32','layer2':'t:item/glassy'}}");
            json("t/models/item/gen_wide.json", "{'parent':'item/handheld','textures':{'layer0':'t:item/wide','particle':'t:item/blob'},'gui_light':'side'}");
            json("t/models/item/gen_anim.json", "{'parent':'item/generated','textures':{'layer0':'t:item/blob_anim'}}");
            json("t/models/item/gen_block_sprite.json", "{'parent':'item/generated','textures':{'layer0':'t:block/anim2'}}");
            json("t/models/item/gen_mixed.json", "{'parent':'item/generated','textures':{'layer0':'t:item/blob','layer1':'t:block/holes'}}");
            json("t/models/item/gen_gone.json", "{'parent':'item/generated','textures':{'layer0':'t:item/no_such'}}");
            json("t/models/item/gen_none.json", "{'parent':'item/generated'}");
            json("t/models/item/gen_force.json", "{'parent':'item/generated','textures':{'layer0':{'sprite':'t:item/blob','force_translucent':true}}}");
            json("t/models/item/display.json", """
                {'parent':'t:block/r2','gui_light':'front','display':{'gui':{'rotation':[30,225,-10.5],'translation':[1,90,-90],'scale':[0.625,5,-4.5]},'thirdperson_righthand':{'rotation':[75,45,0],'translation':[0,2.5,0],'scale':[0.375,0.375,0.375]},
                'firstperson_righthand':{'scale':[2,2,2]},'firstperson_lefthand':{'rotation':[0,-90,25],'translation':[1.13,3.2,1.13]},'ground':{},'head':{'rotation':[0,180,0]},'fixed':{'scale':[-1,1,1]},'on_shelf':{'translation':[0,0.1,0]}}}""");
            json("t/models/item/display_child.json", "{'parent':'t:item/display','display':{'gui':{'rotation':[1,2,3]},'firstperson_righthand':{'rotation':[4,5,6]}}}");
        }

        static String key(BlockState s) {
            return s.getProperties().stream().map(p -> p.getName() + "=" + name(s, p)).collect(Collectors.joining(","));
        }

        private static <T extends Comparable<T>> String name(BlockState s, Property<T> p) {
            return p.getName(s.getValue(p));
        }

        static void state(String block, String text) throws Exception {
            json("minecraft/blockstates/" + block + ".json", text);
        }

        static void blockStates() throws Exception {
            // 모든 회전 × uvlock × 여러 모델
            List<String> all = new ArrayList<>();
            for (BlockState s : Blocks.NOTE_BLOCK.getStateDefinition().getPossibleStates()) {
                int i = all.size();
                all.add("'" + key(s) + "':{'model':'t:block/r" + (i / 128 * 7 + i % 5) % RANDOM_MODELS + "','x':" + (i & 3) * 90 + ",'y':" + (i >> 2 & 3) * 90 + ",'z':" + (i >> 4 & 3) * 90 + ",'uvlock':" + ((i >> 6 & 1) == 1) + "}");
            }
            state("note_block", "{'variants':{" + String.join(",", all) + "}}");
            // 나머지 모델을 블록 하나에 하나씩
            List<String> names = new ArrayList<>(List.of("child", "grandchild", "orphan", "cycle1", "below_cycle", "item_sprite", "flat", "empty", "uv_out_opaque", "uv_out_clear", "uv_animated", "no_such_model"));
            for (int k = 0; k < 20; k++) names.add("broken" + k);
            for (int k = 0; k < RANDOM_MODELS; k++) names.add("r" + k);
            List<String> plain = BuiltInRegistries.BLOCK.stream().filter(b -> b.getStateDefinition().getPossibleStates().size() == 1).map(b -> BuiltInRegistries.BLOCK.getKey(b).getPath()).toList();
            for (int k = 0; k < names.size(); k++) state(plain.get(k + 40), "{'variants':{'':{'model':'t:block/" + names.get(k) + "','y':" + k % 4 * 90 + ",'uvlock':" + (k % 8 >= 4) + "}}}");
            // 뽑기
            state("stone", "{'variants':{'':[{'model':'t:block/r0','weight':5},{'model':'t:block/r1','weight':1,'x':90},{'model':'t:block/r2'}]}}");
            state("dirt", "{'variants':{'':[{'model':'t:block/r0','weight':50},{'model':'t:block/r1','weight':33,'x':90},{'model':'t:block/r2','weight':17}]}}");
            state("sand", "{'variants':{'':[{'model':'t:block/r3','weight':32},{'model':'t:block/r4','weight':32}]}}");
            state("gravel", "{'variants':{'':[{'model':'t:block/r5'}]}}");
            state("clay", "{'variants':{'':[{'model':'t:block/r3'},{'model':'t:block/uv_out_clear'}]}}");
            state("bricks", "{'variants':{'':[{'model':'t:block/r3','weight':0}]}}");
            state("bookshelf", "{'variants':{'':[]}}");
            state("obsidian", "{'variants':{'':{'model':'t:block/r3','x':45}}}");
            state("netherrack", "{'variants':{'':{'model':'t:block/r3'}}");
            state("glowstone", "{}");
            // 겹침, 모르는 속성, 일부 상태만
            state("oak_log", "{'variants':{'axis=x':{'model':'t:block/r6'},'':{'model':'t:block/r7'},'axis=w':{'model':'t:block/r8'}}}");
            state("birch_log", "{'variants':{'axis=x':{'model':'t:block/r6'},'nope=1':{'model':'t:block/r7'},'axis':{'model':'t:block/r7'},'axis=y,axis=z':{'model':'t:block/r8','z':270}}}");
            state("furnace", "{'variants':{'facing=north,lit=true':{'model':'t:block/r9'},',lit=false,':{'model':'t:block/r10','y':-90}}}");
            // multipart
            state("oak_fence", """
                {'multipart':[{'apply':{'model':'t:block/r11'}},{'when':{'north':'true'},'apply':[{'model':'t:block/r12','weight':3},{'model':'t:block/r13','y':90}]},
                {'when':{'OR':[{'east':true,'west':'false'},{'AND':[{'south':'true'},{'waterlogged':'!true'}]}]},'apply':[{'model':'t:block/r14'},{'model':'t:block/r15','weight':2},{'model':'t:block/r16','weight':70}]},
                {'when':{'OR':[]},'apply':{'model':'t:block/r17'}},{'when':{'AND':[]},'apply':{'model':'t:block/r18','uvlock':true,'x':180}}]}""");
            state("redstone_wire", "{'multipart':[{'when':{'power':'0|3|!5'},'apply':{'model':'t:block/r19'}},{'when':{'power':7,'north':'side|up'},'apply':{'model':'t:block/r20','y':180}},{'when':{'power':'!1|2'},'apply':{'model':'t:block/r21'}}]}");
            state("spruce_fence", "{'multipart':[{'apply':{'model':'t:block/r11'}},{'when':{'nope':'true'},'apply':{'model':'t:block/r12'}}]}");
            state("birch_fence", "{'multipart':[{'apply':{'model':'t:block/r11'}},{'when':{'north':'maybe'},'apply':{'model':'t:block/r12'}}]}");
            state("jungle_fence", "{'multipart':[{'apply':{'model':'t:block/r11'}},{'when':{'north':'true'},'apply':{'model':'t:block/uv_out_clear'}}]}");
            state("acacia_fence", "{'multipart':[{'when':{'north':'true||false'},'apply':{'model':'t:block/r11'}}]}");
            state("dark_oak_fence", "{'multipart':[{'when':{},'apply':{'model':'t:block/r11'}}]}");
            state("cherry_fence", "{'variants':{'north=true':{'model':'t:block/r22'}},'multipart':[{'when':{'south':'false'},'apply':{'model':'t:block/r23'}}]}");
            state("item_frame", "{'variants':{'map=true':{'model':'t:block/r24'}}}");
            state("no_such_block", "{'variants':{'':{'model':'t:block/r24'}}}");
        }

        static void item(String model) throws Exception {
            json("t/items/i" + items++ + ".json", "{'model':" + model + "}");
        }

        static void items() throws Exception {
            String a = "{'type':'model','model':'t:block/r25'}", b = "{'type':'model','model':'t:item/gen'}", c = "{'type':'minecraft:model','model':'t:item/display'}";
            for (int k = 0; k < RANDOM_MODELS; k++) item("{'type':'model','model':'t:block/r" + k + "'}");
            for (String m : List.of("item/gen", "item/gen_wide", "item/gen_anim", "item/gen_block_sprite", "item/gen_mixed", "item/gen_gone", "item/gen_none", "item/gen_force", "item/display", "item/display_child", "item/no_such",
                "block/child", "block/grandchild", "block/orphan", "block/cycle1", "block/item_sprite", "block/flat", "block/empty", "block/uv_out_clear", "block/broken0"))
                item("{'type':'model','model':'t:" + m + "'}");
            for (String m : List.of("{'type':'empty'}", "{'type':'nope'}", "{'type':'model'}", "{'type':'composite','models':[" + a + "," + b + "," + c + "]}", "{'type':'composite','models':[]}", "{'type':'composite','models':[" + a + ",{'type':'model','model':'t:item/gen_mixed'}]}")) item(m);
            // 위치 바꾸기
            String t1 = "{'translation':[1,-2.5,0.25],'left_rotation':[0.1,0.2,0.3,0.9],'scale':[1,2,-0.5],'right_rotation':{'angle':-1.2,'axis':[0,1,0]}}", t2 = "[1,0,0,0.5, 0,1,0,0, 0,0,1,0, 0,0,0,1]";
            for (String t : List.of(t1, t2, "[1,0.5,0,0, 0,2,0,3, 0.25,0,1,0, 0.1,0,0,1]", "[1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]", "[1,0,0]", "{'translation':[0,0,0]}",
                "{'translation':[0,0,0],'left_rotation':[0,0,0,1],'scale':[1,1,1],'right_rotation':[0,0,0,1]}", "{'translation':[0,0,0],'left_rotation':{'angle':7,'axis':[0.6,0,0.8]},'scale':[-1,1,1],'right_rotation':[0,0,0,2]}"))
                for (String m : List.of("item/display", "item/gen")) item("{'type':'model','model':'t:" + m + "','transformation':" + t + "}");
            item("{'type':'composite','transformation':" + t1 + ",'models':[{'type':'composite','transformation':" + t2 + ",'models':[" + a + "," + c + "]},{'type':'range_dispatch','property':'count','entries':[],'transformation':" + t1 + "},"
                + "{'type':'condition','property':'damaged','transformation':" + t2 + ",'on_true':" + b + ",'on_false':{'type':'special','base':'t:item/display','transformation':" + t1 + ",'model':{'type':'trident'}}}]}");
            // 색
            for (String t : List.of("{'type':'constant','value':123456}", "{'type':'constant','value':[0.5,0.25,1]}", "{'type':'constant','value':4294901760}", "{'type':'custom_model_data','default':5}", "{'type':'custom_model_data','index':2,'default':[1,1,1]}",
                "{'type':'dye','default':-6265536}", "{'type':'dye','default':77}", "{'type':'grass','temperature':0.5,'downfall':1}", "{'type':'grass','temperature':0.91,'downfall':0.13}", "{'type':'grass','temperature':1.5,'downfall':1}",
                "{'type':'firework','default':-7697782}", "{'type':'potion','default':-13083194}", "{'type':'team','default':3}", "{'type':'nope','default':3}", "{'type':'custom_model_data','index':-1,'default':5}", "{'type':'dye'}"))
                item("{'type':'model','model':'t:item/gen','tints':[{'type':'constant','value':-1}," + t + "]}");
            // 조건
            List<String> conditions = new ArrayList<>();
            for (String p : List.of("'damage','value':{'durability':{'min':1500}}", "'damage','value':{'damage':1}", "'damage','value':{'damage':{'min':5,'max':1}}", "'enchantments','value':[{'enchantments':'sharpness','levels':{'min':2}}]",
                "'enchantments','value':[{'levels':3},{}]", "'enchantments','value':[{'enchantments':['minecraft:mending','quick_charge']}]", "'enchantments','value':[{}]", "'enchantments','value':[]", "'enchantments','value':[{'enchantments':'riptide'}]", "'stored_enchantments','value':[{'enchantments':'mending'}]",
                "'potion_contents','value':{'potions':'swiftness'}", "'potion_contents','value':{'potions':['healing','nope']}", "'potion_contents','value':{'effects':{'contains':[{'minecraft:speed':{'amplifier':200}},{'luck':{'visible':false,'ambient':true}}]}}",
                "'potion_contents','value':{'effects':{'contains':[{'slowness':{'duration':{'min':100}}}],'size':{'min':2,'max':4}}}", "'custom_data','value':{'a':1}", "'custom_data','value':{'b':{'d':[2]}}", "'custom_data','value':{'b':{'d':[3]}}", "'custom_data','value':{'e':1.5}",
                "'custom_data','value':'{b:{c:\"x\"}}'", "'custom_data','value':{}", "'custom_data','value':3", "'container','value':{'items':{'contains':[{'items':'stone','count':{'min':7}}]}}", "'container','value':{'items':{'contains':[{'items':'#minecraft:axes','predicates':{'damage':{'damage':5}}}]}}",
                "'container','value':{'items':{'count':[{'test':{'components':{'damage':5}},'count':1}],'size':2}}", "'bundle_contents','value':{'items':{'size':{'max':3}}}", "'bundle_contents','value':{'items':{'contains':[{'items':['iron_sword','egg'],'components':{'enchantment_glint_override':true}}]}}",
                "'firework_explosion','value':{'shape':'star','has_trail':true}", "'firework_explosion','value':{'has_twinkle':false}", "'firework_explosion','value':{'shape':'cube'}", "'fireworks','value':{'flight_duration':2,'explosions':{'contains':[{'shape':'burst'}],'size':2}}",
                "'writable_book_content','value':{'pages':{'contains':['two']}}", "'written_book_content','value':{'author':'A','title':'T','generation':{'max':2},'resolved':true}", "'written_book_content','value':{'pages':{'contains':[{'text':'p2','color':'blue'}]}}",
                "'written_book_content','value':{'pages':{'contains':['p2']}}", "'attribute_modifiers','value':{'modifiers':{'contains':[{'attribute':'attack_damage','id':'base_attack_damage','amount':{'min':5},'operation':'add_value','slot':'mainhand'}]}}",
                "'attribute_modifiers','value':{'modifiers':{'contains':[{'slot':'chest'}]}}", "'attribute_modifiers','value':{'modifiers':{'size':0}}", "'trim','value':{'material':'redstone'}", "'trim','value':{'material':['gold','iron'],'pattern':'coast'}", "'jukebox_playable','value':{'song':'cat'}",
                "'jukebox_playable','value':{}", "'villager/variant','value':'desert'", "'villager/variant','value':['plains','nowhere']", "'minecraft:custom_name','value':{}", "'max_damage','value':{}", "'custom_name','value':3", "'nope','value':{}", "'damage'"))
                conditions.add("'property':'component','predicate':" + p);
            conditions.addAll(List.of("'property':'custom_model_data'", "'property':'custom_model_data','index':1", "'property':'custom_model_data','index':'x'", "'property':'using_item'", "'property':'broken'", "'property':'damaged'", "'property':'fishing_rod/cast'",
                "'property':'has_component','component':'damage'", "'property':'has_component','component':'damage','ignore_default':true", "'property':'has_component','component':'custom_name','ignore_default':true", "'property':'has_component','component':'enchantments','ignore_default':true",
                "'property':'has_component','component':'max_stack_size','ignore_default':true", "'property':'has_component','component':'nope'", "'property':'bundle/has_selected_item'", "'property':'selected'", "'property':'carried'", "'property':'extended_view'",
                "'property':'keybind_down','keybind':'key.jump'", "'property':'keybind_down','keybind':'key.attack'", "'property':'keybind_down','keybind':'key.nope'", "'property':'view_entity'", "'property':'nope'"));
            for (String p : conditions) item("{'type':'condition'," + p + ",'on_true':" + b + ",'on_false':" + a + "}");
            item("{'type':'condition','property':'damaged','on_true':" + b + "}");
            // 숫자로 고르기. 문턱이 16개를 넘으면 이진 탐색이고, 같은 문턱도 섞는다
            List<String> many = new ArrayList<>();
            for (int k = 0; k < 20; k++) many.add("{'threshold':" + k / 3 * 0.1F + ",'model':{'type':'model','model':'t:block/r" + k + "'}}");
            for (String p : List.of("'property':'custom_model_data'", "'property':'custom_model_data','index':1,'scale':0.1", "'property':'bundle/fullness'", "'property':'damage'", "'property':'damage','normalize':false,'scale':0.001", "'property':'cooldown'",
                "'property':'count'", "'property':'count','normalize':false,'scale':0.02", "'property':'crossbow/pull'", "'property':'use_cycle','period':7,'scale':0.1", "'property':'use_cycle','period':0", "'property':'use_duration','scale':0.03", "'property':'use_duration','remaining':true,'scale':0.03",
                "'property':'compass','target':'spawn'", "'property':'compass','target':'spawn','wobble':false", "'property':'compass','target':'lodestone'", "'property':'compass','target':'lodestone','wobble':false", "'property':'compass','target':'recovery'", "'property':'compass','target':'none'", "'property':'compass','target':'x'",
                "'property':'compass'", "'property':'time','source':'daytime'", "'property':'time','source':'daytime','wobble':false", "'property':'time','source':'moon_phase'", "'property':'time','source':'random'", "'property':'nope'"))
                item("{'type':'range_dispatch'," + p + ",'entries':[" + String.join(",", many) + "],'fallback':" + b + "}");
            item("{'type':'range_dispatch','property':'custom_model_data','entries':[{'threshold':2,'model':" + a + "},{'threshold':-1,'model':" + b + "},{'threshold':2,'model':" + c + "},{'threshold':0.5,'model':{'type':'empty'}}]}");
            item("{'type':'range_dispatch','property':'custom_model_data'}");
            // 이름으로 고르기
            for (String p : List.of("'property':'custom_model_data','cases':[{'when':'a','model':A},{'when':['b','c'],'model':B}]", "'property':'custom_model_data','index':1,'cases':[{'when':'b','model':A}]", "'property':'custom_model_data','cases':[{'when':'a','model':A},{'when':['b','a'],'model':B}]",
                "'property':'custom_model_data','cases':[]", "'property':'custom_model_data','cases':[{'when':[],'model':A}]", "'property':'custom_model_data','cases':[{'when':3,'model':A}]", "'property':'main_hand','cases':[{'when':'left','model':A},{'when':'right','model':B}]",
                "'property':'main_hand','cases':[{'when':'both','model':A}]", "'property':'charge_type','cases':[{'when':'none','model':A},{'when':'rocket','model':B}]", "'property':'trim_material','cases':[{'when':'gold','model':A},{'when':'minecraft:redstone','model':B}]",
                "'property':'block_state','block_state_property':'level','cases':[{'when':'7','model':A}]", "'property':'block_state','cases':[{'when':'7','model':A}]", "'property':'display_context','cases':[{'when':['gui','fixed','on_shelf'],'model':A},{'when':'thirdperson_lefthand','model':B}]",
                "'property':'display_context','cases':[{'when':'hand','model':A}]", "'property':'local_time','pattern':'yyyy','cases':[{'when':['" + java.util.stream.IntStream.range(2026, 2100).mapToObj(String::valueOf).collect(java.util.stream.Collectors.joining("','")) + "'],'model':A}]", "'property':'local_time','pattern':'EEE','locale':'ko_kr','time_zone':'Asia/Seoul','cases':[{'when':['월','화','수','목','금','토','일'],'model':A}]",
                "'property':'local_time','pattern':'EEEE','locale':'','cases':[{'when':['Mon','Tue','Wed','Thu','Fri','Sat','Sun'],'model':A}]", "'property':'local_time','pattern':'yyyy','time_zone':'Nowhere/Land','cases':[{'when':'1','model':A}]", "'property':'local_time','pattern':'yyyy nn','cases':[{'when':'1','model':A}]",
                "'property':'context_entity_type','cases':[{'when':'zombie','model':A},{'when':['player','no_such'],'model':B}]", "'property':'context_dimension','cases':[{'when':'overworld','model':A},{'when':'the_nether','model':B}]",
                "'property':'component','component':'custom_name','cases':[{'when':'Excalibur','model':A},{'when':{'text':'Excalibur','italic':false},'model':B}]", "'property':'component','component':'custom_name','cases':[{'when':{'translate':'a.b','with':['x','y']},'model':A}]",
                "'property':'component','component':'lore','cases':[{'when':['a',{'bold':true,'text':'b'}],'model':A},{'when':[['q'],['a']],'model':B}]", "'property':'component','component':'damage','cases':[{'when':[1,800],'model':A},{'when':0,'model':B}]",
                "'property':'component','component':'rarity','cases':[{'when':'epic','model':A},{'when':['common','rare'],'model':B}]", "'property':'component','component':'dyed_color','cases':[{'when':1193046,'model':A}]", "'property':'component','component':'item_model','cases':[{'when':'t:x','model':A}]",
                "'property':'component','component':'potion_contents','cases':[{'when':{'potion':'swiftness'},'model':A},{'when':{'potion':'minecraft:swiftness','custom_color':16711680,'custom_effects':[]},'model':B}]", "'property':'component','component':'enchantments','cases':[{'when':{},'model':A},{'when':{'sharpness':3,'minecraft:fire_aspect':1},'model':B}]",
                "'property':'component','component':'enchantments','cases':[{'when':{'riptide':1},'model':B}]", "'property':'component','component':'custom_data','cases':[{'when':{'e':1.5,'b':{'c':'x','d':[1,2]},'a':1},'model':A}]", "'property':'component','component':'unbreakable','cases':[{'when':{},'model':A}]",
                "'property':'component','component':'enchantment_glint_override','cases':[{'when':true,'model':A},{'when':false,'model':B}]", "'property':'component','component':'custom_model_data','cases':[{'when':{'floats':[0.5],'strings':['b']},'model':A}]", "'property':'component','component':'block_state','cases':[{'when':{'facing':'north','honey_level':'5'},'model':A}]",
                "'property':'component','component':'villager/variant','cases':[{'when':'desert','model':A}]", "'property':'component','component':'creative_slot_lock','cases':[{'when':{},'model':A}]", "'property':'component','component':'nope','cases':[{'when':{},'model':A}]", "'property':'nope','cases':[{'when':'a','model':A}]"))
                for (String f : List.of("", ",'fallback':" + c)) item("{'type':'select'," + p.replace("'model':A", "'model':" + a).replace("'model':B", "'model':" + b) + f + "}");
            // 특별한 모델
            for (String s : List.of("'bell'", "'banner','color':'red'", "'banner','color':'red','attachment':'wall'", "'banner','color':'nope'", "'banner'", "'book','open_angle':1,'page1':0.1,'page2':0.2", "'book','open_angle':1", "'conduit'", "'chest','texture':'normal'", "'chest','texture':'normal','openness':0.5,'chest_type':'left'",
                "'chest'", "'chest','texture':'normal','chest_type':'middle'", "'copper_golem_statue','texture':'x','pose':'sitting'", "'copper_golem_statue','texture':'x','pose':'lying'", "'head','kind':'dragon','animation':0.5", "'head','kind':'zombie','texture':'t:q'", "'head','kind':'nope'", "'player_head'",
                "'shulker_box','texture':'shulker'", "'shulker_box'", "'shield'", "'minecraft:trident'", "'decorated_pot'", "'end_cube','effect':'portal'", "'end_cube','effect':'x'", "'nope'"))
                item("{'type':'special','base':'t:item/display','model':{'type':" + s + "}}");
            item("{'type':'special','base':'t:item/gen_mixed','model':{'type':'bell'}}");
            item("{'type':'special','base':'t:no_such','model':{'type':'bell'}}");
            item("{'type':'special','model':{'type':'bell'}}");
            item("{'type':'bundle/selected_item'}");
            item("{'type':'condition','property':'bundle/has_selected_item','on_true':{'type':'composite','models':[" + a + ",{'type':'bundle/selected_item'}," + b + "]},'on_false':" + c + "}");
            json("t/items/props.json", "{'model':" + a + ",'hand_animation_on_swap':false,'oversized_in_gui':true,'swap_animation_scale':0.5}");
            json("t/items/props_unbaked.json", "{'model':{'type':'model','model':'t:item/gen_mixed'},'hand_animation_on_swap':false,'oversized_in_gui':true}");
            json("t/items/props_bad.json", "{'model':" + a + ",'oversized_in_gui':1}");
            json("t/items/not_json.json", "{'model':");
            json("t/items/no_model.json", "{}");
        }
    }

    // ---- 표 ----

    static void tables(Path file) throws Exception {
        List<String> out = new ArrayList<>(List.of(
            "#pragma once",
            "// 만든 파일: dev/tools/oracle.sh Models tables src/item_models.gen.h   손으로 고치지 않는다.",
            "namespace mc::gen {",
            "struct PotionEffect { const char *potion, *effect; int amplifier, duration; bool ambient, visible; };",
            "constexpr PotionEffect kPotionEffects[] = {"));
        for (Potion p : BuiltInRegistries.POTION)
            for (MobEffectInstance e : p.getEffects())
                out.add("    {\"" + BuiltInRegistries.POTION.getKey(p) + "\", \"" + e.getEffect().unwrapKey().orElseThrow().identifier() + "\", " + e.getAmplifier() + ", " + e.getDuration() + ", " + e.isAmbient() + ", " + e.isVisible() + "},");
        out.add("};");
        out.add("struct EffectColor { const char* effect; int color; };");
        out.add("constexpr EffectColor kEffectColors[] = {");
        for (MobEffect e : BuiltInRegistries.MOB_EFFECT) out.add("    {\"" + BuiltInRegistries.MOB_EFFECT.getKey(e) + "\", " + e.getColor() + "},");
        out.add("};");
        out.add("constexpr const char* kKeybinds[] = {  // 이 밖의 이름을 쓴 아이템 정의는 틀린 것이다");
        for (Object k : new TreeSet<>(((Map<?, ?>)field(KeyMapping.class, "ALL").get(null)).keySet())) out.add("    \"" + k + "\",");
        out.add("};");
        out.add("}  // namespace mc::gen");
        Files.write(file, out);
        System.out.println("표 " + out.size() + "줄");
    }

    // ---- 자잘한 도구 ----

    static List<PackResources> openPack(String name, Path path) {
        PackLocationInfo location = new PackLocationInfo(name, Component.literal(name), PackSource.BUILT_IN, Optional.empty());
        var supplier = new PathPackResources.PathResourcesSupplier(path);
        Pack.Metadata meta = Pack.readPackMetadata(location, supplier, SharedConstants.getCurrentVersion().packVersion(PackType.CLIENT_RESOURCES), PackType.CLIENT_RESOURCES);
        return meta == null ? List.of(new PathPackResources(location, path)) : supplier.openResources(location, meta).toList();
    }

    static void deleteTree(Path root) throws IOException {
        if (!Files.exists(root)) return;
        try (var all = Files.walk(root)) {
            for (Path p : all.sorted(java.util.Comparator.reverseOrder()).toList()) Files.delete(p);
        }
    }

    static Unsafe unsafe() {
        try {
            Field f = Unsafe.class.getDeclaredField("theUnsafe");
            f.setAccessible(true);
            return (Unsafe)f.get(null);
        } catch (ReflectiveOperationException e) {
            throw new RuntimeException(e);
        }
    }

    static <T> T make(Class<T> type) {
        try {
            return (T)UNSAFE.allocateInstance(type);
        } catch (InstantiationException e) {
            throw new RuntimeException(e);
        }
    }

    static Field field(Class<?> owner, String name) {
        try {
            Field f = owner.getDeclaredField(name);
            f.setAccessible(true);
            return f;
        } catch (ReflectiveOperationException e) {
            throw new RuntimeException(e);
        }
    }

    static MethodHandle getter(Class<?> owner, String name) {
        try {
            return MethodHandles.lookup().unreflectGetter(field(owner, name));
        } catch (IllegalAccessException e) {
            throw new RuntimeException(e);
        }
    }

    static Object call(Class<?> owner, String name, Object... args) throws Exception {
        for (Method m : owner.getDeclaredMethods())
            if (m.getName().equals(name) && m.getParameterCount() == args.length) {
                m.setAccessible(true);
                return m.invoke(null, args);
            }
        throw new NoSuchMethodException(name);
    }

    static int bits(float f) {
        return Float.floatToRawIntBits(f);
    }

    static String hex(long h) {
        return String.format("%016x", h);
    }
}
