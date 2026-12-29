import com.google.common.cache.CacheBuilder;
import com.google.common.cache.CacheLoader;
import com.google.gson.JsonElement;
import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import com.mojang.blaze3d.font.GlyphInfo;
import com.mojang.blaze3d.font.GlyphProvider;
import com.mojang.blaze3d.font.UnbakedGlyph;
import com.mojang.blaze3d.platform.NativeImage;
import com.mojang.blaze3d.systems.RenderSystem;
import com.mojang.blaze3d.vertex.BufferBuilder;
import com.mojang.blaze3d.vertex.ByteBufferBuilder;
import com.mojang.blaze3d.vertex.MeshData;
import com.mojang.renderpearl.api.GpuFormat;
import com.mojang.renderpearl.api.buffers.GpuBuffer;
import com.mojang.renderpearl.api.buffers.GpuBufferSlice;
import com.mojang.renderpearl.api.commands.CommandEncoder;
import com.mojang.renderpearl.api.device.DeviceFeatures;
import com.mojang.renderpearl.api.device.DeviceInfo;
import com.mojang.renderpearl.api.device.DeviceLimits;
import com.mojang.renderpearl.api.device.DeviceType;
import com.mojang.renderpearl.api.device.GpuDevice;
import com.mojang.renderpearl.api.device.HintsAndWorkarounds;
import com.mojang.renderpearl.api.pipeline.PrimitiveTopology;
import com.mojang.renderpearl.api.textures.GpuTexture;
import com.mojang.renderpearl.api.textures.GpuTextureView;
import com.mojang.serialization.DataResult;
import com.mojang.serialization.JsonOps;
import it.unimi.dsi.fastutil.ints.IntArrayList;
import it.unimi.dsi.fastutil.ints.IntList;
import java.awt.image.BufferedImage;
import java.io.BufferedOutputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Optional;
import java.util.Random;
import java.util.Set;
import java.util.TreeMap;
import java.util.TreeSet;
import java.util.concurrent.CompletableFuture;
import java.util.function.Supplier;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.stream.Stream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;
import net.minecraft.SharedConstants;
import net.minecraft.client.DeltaTracker;
import net.minecraft.client.KeyMapping;
import net.minecraft.client.Minecraft;
import net.minecraft.client.OptionInstance;
import net.minecraft.client.Options;
import net.minecraft.client.gui.ActiveTextCollector;
import net.minecraft.client.gui.Font;
import net.minecraft.client.gui.font.FontManager;
import net.minecraft.client.gui.font.FontSet;
import net.minecraft.client.gui.font.TextRenderable;
import net.minecraft.client.gui.navigation.ScreenRectangle;
import net.minecraft.client.renderer.PlayerSkinRenderCache;
import net.minecraft.client.renderer.state.gui.GuiTextRenderState;
import net.minecraft.client.renderer.texture.ExternalTextureProvider;
import net.minecraft.client.renderer.texture.SpriteContents;
import net.minecraft.client.renderer.texture.TextureAtlas;
import net.minecraft.client.renderer.texture.TextureAtlasSprite;
import net.minecraft.client.renderer.texture.TextureManager;
import net.minecraft.client.renderer.texture.TextureResources;
import net.minecraft.client.resources.language.ClientLanguage;
import net.minecraft.client.resources.metadata.animation.FrameSize;
import net.minecraft.client.resources.model.sprite.AtlasManager;
import net.minecraft.locale.Language;
import net.minecraft.nbt.NbtIo;
import net.minecraft.nbt.NbtOps;
import net.minecraft.nbt.Tag;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.ComponentSerialization;
import net.minecraft.network.chat.FontDescription;
import net.minecraft.network.chat.MutableComponent;
import net.minecraft.network.chat.Style;
import net.minecraft.network.chat.TextColor;
import net.minecraft.network.chat.contents.KeybindResolver;
import net.minecraft.resources.Identifier;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackLocationInfo;
import net.minecraft.server.packs.PackResources;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.PathPackResources;
import net.minecraft.server.packs.repository.KnownPack;
import net.minecraft.server.packs.repository.Pack;
import net.minecraft.server.packs.repository.PackSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.server.packs.resources.PreparableReloadListener;
import net.minecraft.server.packs.resources.ResourceManager;
import net.minecraft.util.FormattedCharSequence;
import net.minecraft.util.RandomSource;
import org.joml.Matrix3x2f;
import org.joml.Matrix4f;
import org.lwjgl.system.MemoryUtil;
import sun.misc.Unsafe;

/**
 * 글꼴 정답지: 진짜 바닐라 FontManager, FontSet, Font 를 화면 없이 돌려 시험 문장의 정점, 줄, 글자 페이지를 적는다.
 * C++ 쪽 verify_fonts 가 같은 일을 하고 비교한다.   사용: Fonts dev/packs.txt build/fonts [팩 이름 일부]
 * 만드는 것: build/fonts/assets (에셋 인덱스의 폰트와 ko_kr), build/fonts/edge (일부러 까다롭게 만든 팩), build/fonts/oracle/*.bin (팩마다 하나)
 */
public class Fonts {
    static final Identifier BLOCKS = Identifier.withDefaultNamespace("blocks"), ITEMS = Identifier.withDefaultNamespace("items");
    static DataOutputStream out;
    static Random random;
    static Map<String, Integer> names;  // 되풀이되는 이름(페이지, 파이프라인)은 번호로 적는다

    // ---- 가짜 그래픽 장치: 글자 페이지에 그려지는 것을 받아 적는다

    static final class Page implements GpuTexture {
        final String label;
        final GpuFormat format;
        final int width, height, bytes;
        final byte[] data;

        Page(String label, GpuFormat format, int width, int height) {
            this.label = label;
            this.format = format;
            this.width = width;
            this.height = height;
            this.bytes = format == GpuFormat.R8_UNORM ? 1 : 4;
            this.data = new byte[width * height * this.bytes];
        }

        void put(ByteBuffer from, int fromWidth, int fromX, int fromY, int x, int y, int w, int h) {
            for (int row = 0; row < h; row++) from.get(from.position() + (fromX + (fromY + row) * fromWidth) * this.bytes, this.data, (x + (y + row) * this.width) * this.bytes, w * this.bytes);
        }

        public int getWidth(int mip) { return this.width; }
        public int getHeight(int mip) { return this.height; }
        public int getDepthOrLayers() { return 1; }
        public int getMipLevels() { return 1; }
        public GpuFormat getFormat() { return this.format; }
        public int usage() { return 0; }
        public String getLabel() { return this.label; }
        public boolean isClosed() { return false; }
        public void close() { }
    }

    record View(GpuTexture texture) implements GpuTextureView {
        public boolean isClosed() { return false; }
        public int baseMipLevel() { return 0; }
        public int mipLevels() { return 1; }
        public int getWidth(int mip) { return this.texture.getWidth(0); }
        public int getHeight(int mip) { return this.texture.getHeight(0); }
        public void close() { }
    }

    record Buffer(ByteBuffer data) implements GpuBuffer {
        public long size() { return this.data.capacity(); }
        public int usage() { return 0; }
        public boolean isClosed() { return false; }
        public GpuBufferSlice.MappedView map(long offset, long length, boolean read, boolean write) {
            return new GpuBufferSlice.MappedView(this.slice(offset, length), this.data.slice((int)offset, (int)length), () -> { });
        }
        public void close() { MemoryUtil.memFree(this.data); }
    }

    static final Map<String, Page> pages = new TreeMap<>();  // 폰트 페이지만

    @SuppressWarnings("unchecked")
    static <T> T fake(Class<T> type, java.lang.reflect.InvocationHandler h) { return (T)Proxy.newProxyInstance(Fonts.class.getClassLoader(), new Class<?>[]{type}, h); }

    static void installDevice() throws Exception {
        Stubs.fill();
        DeviceInfo info = new DeviceInfo("oracle", "", "", true, "Vulkan", 1.0F, new DeviceLimits(16, 64, 16384, 1L << 32, 1 << 20, 1 << 20, 1 << 27),
            new DeviceFeatures(false, true, true, true, true, true, true, true, true), Set.of(), new HintsAndWorkarounds(false, false, false, false), DeviceType.DISCRETE);
        CommandEncoder encoder = fake(CommandEncoder.class, (p, m, a) -> {
            if (m.getName().equals("writeToTexture")) ((Page)a[0]).put((ByteBuffer)a[1], (int)a[6], 0, 0, (int)a[4], (int)a[5], (int)a[6], (int)a[7]);
            else if (m.getName().equals("copyBufferToTexture")) ((Page)a[5]).put(((Buffer)((GpuBufferSlice)a[0]).buffer()).data(), (int)a[3], (int)a[1], (int)a[2], (int)a[6], (int)a[7], (int)a[8], (int)a[9]);
            else throw new UnsupportedOperationException(m.toString());
            return null;
        });
        GpuDevice device = fake(GpuDevice.class, (p, m, a) -> switch (m.getName()) {
            case "getDeviceInfo" -> info;
            case "createCommandEncoder" -> encoder;
            case "createTexture" -> {
                String label = a[0] instanceof Supplier<?> s ? String.valueOf(s.get()) : String.valueOf(a[0]);
                Page page = new Page(label, (GpuFormat)a[2], (int)a[3], (int)a[4]);
                if (label.matches(".*:.*/\\d+") && page.width == 256) pages.put(label, page);
                yield page;
            }
            case "createTextureView" -> new View((GpuTexture)a[0]);
            case "createBuffer" -> new Buffer(MemoryUtil.memAlloc(((Long)a[2]).intValue()));
            default -> throw new UnsupportedOperationException(m.toString());
        });
        field(RenderSystem.class, "DEVICE").set(null, device);
    }

    static Field field(Class<?> c, String name) throws Exception {
        Field f = c.getDeclaredField(name);
        f.setAccessible(true);
        return f;
    }

    /** 26.4 는 시간을 인자로 주지 않는다. 그리는 쪽이 Minecraft.deltaTracker 에서 읽는다 (GuiGraphicsExtractor.partialTicks, deltaTracker) */
    static void clock(Minecraft minecraft, float ticks, float partial, float real) throws Exception {
        var timer = blank(DeltaTracker.Timer.class);
        field(DeltaTracker.Timer.class, "deltaTicks").set(timer, ticks);
        field(DeltaTracker.Timer.class, "deltaTickResidual").set(timer, partial);
        field(DeltaTracker.Timer.class, "realtimeDeltaTicks").set(timer, real);
        field(Minecraft.class, "deltaTracker").set(minecraft, timer);
    }

    /** 이미 있는 그림 하나를 그 이름의 텍스처로 */
    static void texture(TextureManager textures, Identifier id, GpuTextureView view) { textures.registerProvider(id, new ExternalTextureProvider(new TextureResources(view.texture(), view, null))); }

    static void texture(TextureManager textures, TextureAtlas atlas, GpuTextureView view) throws Exception {
        field(TextureAtlas.class, "texture").set(atlas, new TextureResources(view.texture(), view, null));
        if (textures != null) texture(textures, atlas.location(), view);
    }

    static <T> T blank(Class<T> c) throws Exception { return c.cast(((Unsafe)field(Unsafe.class, "theUnsafe").get(null)).allocateInstance(c)); }

    // ---- 적기

    static void str(String s) throws IOException {
        byte[] b = s.getBytes(StandardCharsets.UTF_8);
        varint(b.length);
        out.write(b);
    }

    static void varint(int v) throws IOException {
        for (; (v & ~127) != 0; v >>>= 7) out.writeByte(v & 127 | 128);
        out.writeByte(v);
    }

    static void name(String s) throws IOException {
        Integer known = names.get(s);
        varint(known != null ? known : names.size());
        if (known == null) {
            names.put(s, names.size());
            str(s);
        }
    }

    static long mix(long h, long v) { return (h ^ v) * 0x100000001b3L; }
    static final long SEED = 0xcbf29ce484222325L;

    static long hash(byte[] b) {
        long h = SEED;
        for (byte x : b) h = mix(h, x & 0xff);
        return h;
    }

    // ---- 팩

    static List<PackResources> openPack(String name, Path path) {
        // 26.4 는 menu.custom_options, menu.custom_screen_info 로 시작하는 글을 바닐라 팩에서만 받는다 (ClientLanguage.NON_REPLACEABLE_PREFIXES)
        PackLocationInfo location = new PackLocationInfo(name, Component.literal(name), PackSource.BUILT_IN, List.of("vanilla", "index", "assets", "lang").contains(name) ? Optional.of(KnownPack.vanilla("core")) : Optional.empty());
        var supplier = new PathPackResources.PathResourcesSupplier(path);
        Pack.Metadata meta = Pack.readPackMetadata(location, supplier, SharedConstants.getCurrentVersion().packVersion(PackType.CLIENT_RESOURCES), PackType.CLIENT_RESOURCES);
        return meta == null ? List.of(new PathPackResources(location, path)) : supplier.openResources(location, meta).toList();
    }

    // 바닐라 자원의 둘째 층: 한글이 든 unifont.zip 과 ko_kr.json 은 jar 가 아니라 에셋 인덱스에 있다
    static void unpackAssetIndex(Path to) throws IOException {
        String[] where = Files.readString(Path.of("dev/assets.txt")).strip().split("\t");  // 에셋 폴더, 목록 이름
        String dir = where[0], index = where[1];
        JsonObject objects = JsonParser.parseString(Files.readString(Path.of(dir, "indexes", index + ".json"))).getAsJsonObject().getAsJsonObject("objects");
        for (Map.Entry<String, JsonElement> e : objects.entrySet()) {
            if (!e.getKey().startsWith("minecraft/font/") && !e.getKey().equals("minecraft/lang/ko_kr.json")) continue;
            String hash = e.getValue().getAsJsonObject().get("hash").getAsString();
            Path file = to.resolve("assets").resolve(e.getKey());
            Files.createDirectories(file.getParent());
            if (!Files.exists(file)) Files.copy(Path.of(dir, "objects", hash.substring(0, 2), hash), file);
        }
    }

    // ---- 바닐라 글꼴 한 벌

    static FontManager fonts;
    static Font font, strictFont;

    static PlayerSkinRenderCache skins(TextureManager textures) throws Exception {
        PlayerSkinRenderCache skins = new PlayerSkinRenderCache(textures, null, null);
        field(PlayerSkinRenderCache.class, "renderInfoCache").set(skins, CacheBuilder.newBuilder().build(new CacheLoader<Object, Object>() {
            public Object load(Object profile) { return CompletableFuture.completedFuture(Optional.empty()); }  // 스킨을 내려받지 않는다
        }));
        return skins;
    }

    static void loadFonts(ResourceManager manager, boolean uniform, boolean japanese) throws Exception {
        pages.clear();
        Options options = blank(Options.class);
        field(Options.class, "forceUnicodeFont").set(options, OptionInstance.createBoolean("a", uniform));
        field(Options.class, "japaneseGlyphVariants").set(options, OptionInstance.createBoolean("b", japanese));
        Minecraft minecraft = blank(Minecraft.class);
        field(Minecraft.class, "options").set(minecraft, options);
        field(Minecraft.class, "instance").set(null, minecraft);

        TextureManager textures = new TextureManager(manager);
        AtlasManager atlases = blank(AtlasManager.class);
        Map<Identifier, Object> byId = new HashMap<>();
        for (Identifier id : List.of(BLOCKS, ITEMS)) byId.put(id, atlas(id));
        field(AtlasManager.class, "atlasById").set(atlases, byId);
        fonts = new FontManager(textures, atlases, skins(textures));
        fonts.reload(new PreparableReloadListener.SharedState(manager), Runnable::run, new PreparableReloadListener.PreparationBarrier() {
            public <T> CompletableFuture<T> wait(T t) { return CompletableFuture.completedFuture(t); }
        }, Runnable::run).join();
        font = fonts.createFont();
        strictFont = fonts.createFontFilterFishy();
        // §k 후보 목록은 해시 순서라서 정렬해 둔다. 바닐라의 난수 씨앗은 실행마다 달라 순서에는 뜻이 없다
        for (FontSet set : sets().values()) for (Object list : ((Map<?, ?>)field(FontSet.class, "glyphsByWidth").get(set)).values()) ((IntList)list).sort(null);
        for (Object list : ((Map<?, ?>)field(FontSet.class, "glyphsByWidth").get(field(FontManager.class, "missingFontSet").get(fonts))).values()) ((IntList)list).sort(null);
    }

    // 그림 셋(missing, stone, diamond)만 든 아틀라스
    static Object atlas(Identifier id) throws Exception {
        TextureAtlas atlas = new TextureAtlas(null, id.withSuffix("_texture"));
        Constructor<TextureAtlasSprite> make = TextureAtlasSprite.class.getDeclaredConstructor(Identifier.class, SpriteContents.class, int.class, int.class, int.class, int.class, int.class);
        make.setAccessible(true);
        Map<Identifier, TextureAtlasSprite> sprites = new HashMap<>();
        for (String n : List.of("missingno", "block/stone", "item/diamond")) {
            Identifier name = Identifier.withDefaultNamespace(n);
            sprites.put(name, make.newInstance(id, new SpriteContents(name, new FrameSize(16, 16), new NativeImage(16, 16, true)), 100, 60, sprites.size() * 17, id == ITEMS ? 20 : 0, sprites.size()));
        }
        field(TextureAtlas.class, "texturesByName").set(atlas, sprites);
        field(TextureAtlas.class, "missingSprite").set(atlas, sprites.get(Identifier.withDefaultNamespace("missingno")));
        texture(null, atlas, new View(new Page(id.toString(), GpuFormat.RGBA8_UNORM, 1, 1)));
        Class<?> entry = Class.forName(AtlasManager.class.getName() + "$AtlasEntry");
        Constructor<?> c = entry.getDeclaredConstructors()[0];
        c.setAccessible(true);
        return c.newInstance(atlas, new AtlasManager.AtlasConfig(id, id, false));
    }

    @SuppressWarnings("unchecked")
    static Map<Identifier, FontSet> sets() throws Exception { return new TreeMap<>((Map<Identifier, FontSet>)field(FontManager.class, "fontSets").get(fonts)); }

    @SuppressWarnings("unchecked")
    static List<GlyphProvider> providers(FontSet set) throws Exception { return (List<GlyphProvider>)field(FontSet.class, "activeProviders").get(set); }

    // ---- 시험

    static final int LANG = 1, FONTS = 2, METRICS = 3, TEXT = 4, PAGES = 5, BACKGROUND = 6;

    static void language(ResourceManager manager, String code) throws IOException {
        ClientLanguage language = ClientLanguage.loadFrom(manager, code.equals("en_us") ? List.of(code) : List.of("en_us", code), false);
        Language.inject(language);
        long sum = 0;
        Map<?, ?> storage;
        try {
            storage = (Map<?, ?>)field(ClientLanguage.class, "storage").get(language);
        } catch (Exception e) {
            throw new IOException(e);
        }
        for (Map.Entry<?, ?> e : storage.entrySet()) sum += hash((e.getKey() + "\0" + e.getValue()).getBytes(StandardCharsets.UTF_8));
        out.writeByte(LANG);
        str(code);
        out.writeInt(storage.size());
        out.writeLong(sum);
    }

    // 폰트가 가진 모든 글자의 폭 (any 와 nonFishy)
    static void metrics(Identifier id, FontSet set) throws Exception {
        TreeSet<Integer> all = new TreeSet<>();
        for (GlyphProvider p : providers(set)) all.addAll(p.getSupportedGlyphs());
        Method compute = FontSet.class.getDeclaredMethod("computeGlyphInfo", int.class);
        compute.setAccessible(true);
        Class<?> selected = Class.forName(FontSet.class.getName() + "$SelectedGlyphs"), delayed = Class.forName(FontSet.class.getName() + "$DelayedBake");
        Field[] kinds = {field(selected, "any"), field(selected, "nonFishy")};
        Field unbaked = field(delayed, "unbaked");
        long h = SEED;
        for (int c : all) {
            Object glyphs = compute.invoke(set, c);
            h = mix(h, c);
            for (Field kind : kinds) {
                Object bake = kind.get(glyphs);
                GlyphInfo info = delayed.isInstance(bake) ? ((UnbakedGlyph)unbaked.get(bake)).info() : net.minecraft.client.gui.font.glyphs.SpecialGlyphs.MISSING;
                h = mix(mix(mix(h, Float.floatToRawIntBits(info.getAdvance())), Float.floatToRawIntBits(info.getAdvance(true))), Float.floatToRawIntBits(info.getShadowOffset()));
            }
        }
        out.writeByte(METRICS);
        str(id.toString());
        out.writeInt(all.size());
        out.writeLong(h);
    }

    enum Route { JSON, NBT, FORWARD }  // FORWARD: 스타일 하나짜리 글자를 바이디 없이 (아랍·히브리 글자의 그림도 재려고)

    static float round(double v) { return (float)v; }

    /** 컴포넌트 하나: 읽기 -> 줄 나누기 -> 펴기 -> 면 만들기 -> 정점 */
    static void text(Route route, JsonElement json, Component forward, int maxWidth, int variant) throws Exception {
        boolean strict = variant % 7 == 6, outline = variant % 11 == 10, shadow = random.nextBoolean();
        float x = variant % 3 == 0 ? random.nextInt(200) : random.nextFloat() * 300 - 100, y = variant % 3 == 0 ? random.nextInt(100) : random.nextFloat() * 300 - 100;
        int color = variant % 4 == 0 ? -1 : random.nextInt(), background = variant % 5 == 0 ? random.nextInt() : 0, mode = outline ? 0 : random.nextInt(4), light = random.nextInt(16) << 20 | random.nextInt(16) << 4;
        long seed = random.nextLong();
        Matrix4f pose = new Matrix4f();
        switch (variant % 6) {
            case 1 -> pose.translate(random.nextFloat() * 100, -random.nextFloat() * 50, random.nextFloat() * 9).rotateY(random.nextFloat() * 6).scale(-0.025F, -0.025F, -0.025F);
            case 2 -> pose.rotateXYZ(random.nextFloat() * 6, random.nextFloat() * 6, random.nextFloat() * 6).translate(random.nextFloat(), random.nextFloat(), 1);
            case 3 -> pose.set(new float[]{random.nextFloat(), random.nextFloat(), random.nextFloat(), 0, random.nextFloat(), random.nextFloat(), random.nextFloat(), 0,
                random.nextFloat(), random.nextFloat(), random.nextFloat(), 0, random.nextFloat() * 1000, random.nextFloat() * 1000, random.nextFloat() * 1000, 1});
            case 4 -> pose.translate(random.nextFloat() * 100, -random.nextFloat() * 50, 0);
            case 5 -> pose.mul(new Matrix3x2f().translate(random.nextInt(300), random.nextFloat() * 200).scale(1 + random.nextInt(3)).rotate(random.nextInt(2) * random.nextFloat()));  // GlyphRenderState
            default -> { }
        }

        out.writeByte(TEXT);
        DataResult<Component> parsed;
        out.writeByte(route == Route.JSON ? 0 : 1);
        if (route == Route.JSON) {
            str(Pattern.compile("[\\ud800-\\udfff]").matcher(json.toString()).replaceAll(m -> String.format("\\\\u%04x", (int)m.group().charAt(0))));  // 짝 없는 대리 글자는 UTF-8 로 적을 수 없다
            parsed = ComponentSerialization.CODEC.parse(JsonOps.INSTANCE, json);
        } else {
            Tag tag = forward != null ? ComponentSerialization.CODEC.encodeStart(NbtOps.INSTANCE, forward).getOrThrow() : JsonOps.INSTANCE.convertTo(NbtOps.INSTANCE, json);
            ByteArrayOutputStream bytes = new ByteArrayOutputStream();
            NbtIo.writeAnyTag(tag, new DataOutputStream(bytes));
            varint(bytes.size());
            bytes.writeTo(out);
            parsed = ComponentSerialization.CODEC.parse(NbtOps.INSTANCE, tag);
        }
        out.writeInt(maxWidth);
        out.writeFloat(x);
        out.writeFloat(y);
        out.writeInt(color);
        out.writeBoolean(shadow);
        out.writeInt(background);
        out.writeByte(mode);
        out.writeInt(light);
        for (float f : pose.get(new float[16])) out.writeFloat(f);
        out.writeLong(seed);
        out.writeBoolean(strict);
        out.writeBoolean(outline);
        out.writeBoolean(parsed.isSuccess());
        if (!parsed.isSuccess()) return;

        Component component = parsed.getOrThrow();
        Font f = strict ? strictFont : font;
        field(Font.class, "random").set(f, RandomSource.create(seed));
        record Line(FormattedCharSequence text, boolean wrapped) { }
        List<Line> lines = new ArrayList<>();
        if (route == Route.FORWARD) lines.add(new Line(FormattedCharSequence.forward(component.getString(), component.getStyle()), false));
        else if (maxWidth < 0) lines.add(new Line(component.getVisualOrderText(), false));
        else f.getSplitter().splitLines(component, maxWidth, Style.EMPTY, (text, wrapped) -> lines.add(new Line(Language.getInstance().getVisualOrder(text), wrapped)));
        varint(lines.size());
        for (Line line : lines) {
            out.writeBoolean(line.wrapped);
            runs(line.text);
            out.writeInt(f.width(line.text));
            Font.PreparedText prepared = outline ? f.prepare8xTextOutline(line.text, x, y, color) : f.prepareText(line.text, x, y, color, shadow, false, background);
            quads(prepared, pose, mode, light);
        }
        if (!outline) for (Line line : lines) areas(f, line.text, seed);
    }

    static void runs(FormattedCharSequence text) throws IOException {
        List<Style> styles = new ArrayList<>();
        List<IntArrayList> runs = new ArrayList<>();
        text.accept((position, style, c) -> {
            if (position == 0) {
                styles.add(style);
                runs.add(new IntArrayList());
            }
            runs.getLast().add(c);
            return true;
        });
        varint(runs.size());
        for (int i = 0; i < runs.size(); i++) {
            Style s = styles.get(i);
            int bits = 0;
            for (String n : List.of("bold", "italic", "underlined", "strikethrough", "obfuscated")) {
                Boolean b;
                try {
                    b = (Boolean)field(Style.class, n).get(s);
                } catch (Exception e) {
                    throw new IOException(e);
                }
                bits = bits * 3 + (b == null ? 0 : b ? 2 : 1);
            }
            out.writeByte(bits);
            out.writeLong(s.getColor() == null ? -1 : s.getColor().getValue());
            out.writeLong(s.getShadowColor() == null ? -1 : s.getShadowColor() & 0xffffffffL);
            out.writeByte((s.getClickEvent() != null ? 1 : 0) + (s.getHoverEvent() != null ? 2 : 0));
            str(s.getInsertion() == null ? "-" : "+" + s.getInsertion());
            name(switch (s.getFont()) {
                case FontDescription.Resource r -> r.id().toString();
                case FontDescription.AtlasSprite a -> a.atlasId() + " " + a.spriteId();
                case FontDescription.PlayerSprite p -> "player " + p.hat() + " " + p.profile().name().orElse("");
                default -> "?";
            });
            varint(runs.get(i).size());
            for (int c : runs.get(i)) varint(c);
        }
    }

    static final ByteBufferBuilder memory = new ByteBufferBuilder(1 << 16);

    // 글자마다 이름표(insertion)를 달고 아무 데나 눌러, 바닐라가 마지막으로 찾은 글자를 적는다
    static void areas(Font f, FormattedCharSequence text, long seed) throws Exception {
        int[] count = {0}, found = {0};
        FormattedCharSequence marked = sink -> text.accept((position, style, c) -> sink.accept(0, style.withInsertion("" + count[0]++), c));
        for (int i = 0; i < 6; i++) {
            float scale = List.of(1F, 1F, 2F, 0.5F, 0.73F, 1.37F).get(random.nextInt(6)), shift = random.nextInt(2) * 4;
            int x = random.nextInt(300) - 50, y = random.nextInt(200) - 50;
            count[0] = 0;
            found[0] = -1;
            field(Font.class, "random").set(f, RandomSource.create(seed));
            GuiTextRenderState state = new GuiTextRenderState(f, marked, new Matrix3x2f().scale(scale, scale).translate(shift, 0), x, y, -1, 0, true, true, null);
            ScreenRectangle b = state.bounds();
            int px = b == null ? x : (int)Math.clamp((long)b.left() - 2 + random.nextLong(Math.clamp((long)b.width() + 4, 1, 4000)), -1000000, 1000000);
            int py = b == null ? y : (int)Math.clamp((long)b.top() - 2 + random.nextLong(Math.clamp((long)b.height() + 4, 1, 4000)), -1000000, 1000000);
            ActiveTextCollector.findElementUnderCursor(state, px, py, style -> found[0] = Integer.parseInt(style.getInsertion()));
            out.writeFloat(scale);
            out.writeFloat(shift);
            for (int v : new int[]{x, y, px, py, found[0]}) out.writeInt(v);
        }
    }

    static void quads(Font.PreparedText text, Matrix4f pose, int mode, int light) throws IOException {
        List<TextRenderable> all = new ArrayList<>();
        text.visit(new Font.GlyphVisitor() {
            public void acceptRenderable(TextRenderable r) { all.add(r); }
        });
        faces(all, pose, mode, light);
        ScreenRectangle b = text.bounds();
        out.writeBoolean(b != null);
        if (b != null) for (int v : new int[]{b.position().x(), b.position().y(), b.width(), b.height()}) out.writeInt(v);
    }

    static void faces(List<TextRenderable> all, Matrix4f pose, int mode, int light) throws IOException {
        varint(all.size());
        for (TextRenderable r : all) {
            var type = mode == 3 ? null : r.renderType(Font.DisplayMode.values()[mode]);
            var pipeline = type == null ? r.guiPipeline().pipeline() : OldNames.of(type);
            BufferBuilder builder = new BufferBuilder(memory, PrimitiveTopology.QUADS, pipeline.getVertexFormatBinding(0));
            r.render(pose, builder, light, mode == 3);
            try (MeshData mesh = builder.buildOrThrow()) {
                byte[] bytes = new byte[mesh.vertexBuffer().remaining()];
                mesh.vertexBuffer().get(bytes);
                name(r.getClass().getName().contains("PlayerGlyphProvider") ? "player" : r.textureView().texture().getLabel());
                name("pipeline/" + (type == null ? OldNames.pipeline(pipeline) : OldNames.pipeline(type)) + (type != null && type.sortOnUpload() ? " 정렬" : ""));
                varint(mesh.drawState().vertexCount() / 4);
                out.write(bytes);
            }
        }
    }

    /** 텍스트 디스플레이의 판 */
    static void background() throws IOException {
        float x = random.nextFloat() * 50, y = random.nextFloat() * 50, w = random.nextFloat() * 300;
        int color = random.nextInt(), mode = random.nextInt(4), light = random.nextInt(16) << 20;
        Matrix4f pose = new Matrix4f().rotateY(random.nextFloat() * 6).scale(-0.025F, -0.025F, -0.025F);
        out.writeByte(BACKGROUND);
        for (float f : new float[]{x, y, x + w, y + 9}) out.writeFloat(f);
        out.writeInt(color);
        out.writeByte(mode);
        out.writeInt(light);
        for (float f : pose.get(new float[16])) out.writeFloat(f);
        faces(List.of(font.prepareBackground(x, y, x + w, y + 9, color)), pose, mode, light);
    }

    static void pages() throws IOException {
        out.writeByte(PAGES);
        varint(pages.size());
        for (Page p : pages.values()) {
            str(p.label);
            out.writeBoolean(p.bytes == 4);
            out.writeLong(hash(p.data));
        }
    }

    // 한글, 라틴, 숫자, 기호, 그림 문자, 사설 영역, § 코드, 번역, 인자, 그림과 플레이어 머리, 그리고 바닐라가 거절하는 모양들
    static final String[] COMPONENTS = {
        "'plain string'", "{text:'안녕하세요 Hello 123 ☃ ★ é ñ ß — “따옴표” …'}", "['', {text:'a',bold:true}, {text:'b',italic:true}, 'c', ['d', 'e']]",
        "{text:'빨강 ',color:red,extra:[{text:'굵게 ',bold:true,extra:[{text:'안굵게 ',bold:false,color:'#12AB9F'}]},{text:'밑줄 친 글',underlined:true},{text:'취소선',strikethrough:true,italic:true}]}",
        "{text:'가운데 그어진 밑줄',underlined:true,strikethrough:true,bold:true,extra:[{text:' 이어서',color:gold},{text:' 같은 스타일',color:gold},{text:' 끝',color:gold,underlined:false}]}",
        "{translate:'chat.type.text',with:['Player',{text:'메시지',color:gold}]}", "{translate:'commands.give.success.single',with:[5,{translate:'item.minecraft.diamond_sword'},'Steve'],color:aqua}",
        "{translate:'no.such.key'}", "{translate:'no.such.key',fallback:'폴백 %s 와 %2$s 와 %1$s 와 %s 는 %%',with:['하나',{text:'둘',color:green}]}",
        "{translate:'x',fallback:'100% sure %s',with:['a']}", "{translate:'x',fallback:'%d 개',with:[1]}", "{translate:'x',fallback:'%1$d 개',with:[1]}", "{translate:'x',fallback:'%'}", "{translate:'x',fallback:'%%'}",
        "{translate:'x',fallback:'%3$s 없음',with:['a']}", "{translate:'x',fallback:'%0$s',with:['a']}", "{translate:'x',fallback:'%1$%',with:['a']}", "{translate:'x',fallback:'%1 $s',with:['a']}",
        "{translate:'x',fallback:'앞 %s%s%s 뒤',with:['a','b']}", "{translate:'x',fallback:'%99999999999$s',with:['a']}", "{translate:'x',fallback:'%s\\n',with:['줄']}", "{translate:'x',fallback:'%',with:['a']}", "{translate:'x',fallback:5}",
        "{translate:'x',fallback:'%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s',with:[1,-5,1.5,0.1,1e10,1.0E-5,123456789012,true,false,100.0,1e21,3.0e-3,0.0009,9999999.5,1.0E7,12345678.9,-0.0,'']}",
        "{keybind:'key.jump'}", "{keybind:'key.no.such',bold:true}", "{selector:'@a[limit=1]',color:blue}", "{score:{name:'@p',objective:'o'},extra:['뒤']}", "{score:{name:'a'},extra:['뒤']}",
        "{nbt:'a.b',entity:'@s',extra:['x']}", "{nbt:'a',block:'~ ~ ~',extra:['x']}", "{nbt:'a',storage:'a:b',extra:['x']}", "{nbt:'a',extra:['x']}",
        "{object:atlas,sprite:'minecraft:block/stone'}", "['그림 ',{sprite:'item/diamond',atlas:'minecraft:items',color:red,underlined:true,bold:true},' 뒤',{object:atlas,sprite:'no/such'},{object:atlas,atlas:'no_atlas',sprite:'x'}]",
        "['머리 ',{player:'Notch'},{object:player,player:{name:'Steve'},hat:false,shadow_color:-65536},{player:{id:[1,2,3,4]},obfuscated:true}]", "{object:player,sprite:'a'}", "{object:nope,sprite:'a'}", "{sprite:'Bad Name'}",
        "'§c빨강 §l굵게 §r원래 §kabc가나다§r §x§1 §'", "{text:'§A대문자 §Kk가§R a§§b §o기울임§n밑줄§m취소§f흰색',bold:true,color:yellow}", "'§0a§1b§2c§3d§4e§5f§6g§7h§8i§9j§ak§bl§cm§dn§eo§fp'",
        "'첫 줄\\n둘째 줄\\n\\n넷째'", "'끝에 줄바꿈\\n'", "'\\n'", "'\\n\\n'", "'   앞에 공백   여러 개   '", "'supercalifragilisticexpialidocious pneumonoultramicroscopic'", "''", "['','','']",
        "'동해물과백두산이마르고닳도록하느님이보우하사우리나라만세무궁화삼천리화려강산대한사람대한으로길이보전하세'", "'남산 위에 저 소나무 철갑을 두른 듯 바람 서리 불변함은 우리 기상일세'",
        "['섞인 ',{text:'굵은 글이 줄을 ',bold:true,color:red},{text:'넘어 §a초록 §r돌아온 글이 ',italic:true},'계속\\n',{text:'새 줄 ',underlined:true},'그리고 끝']",
        "['a b',{text:' c d ',color:red},{text:'\\ne',color:blue},{text:' ',bold:true},{text:'ffffffff',bold:true}]",
        "'😀👍🏽 👨‍👩‍👧 \\uE000\\uF8FF \\uDAFF\\uDFFD 𝕳𝖊𝖑𝖑𝖔 ①②③→←■□▲▼♥♪'", "'\\uD83D 짝 없는 \\uDE00 글자'", "'\\u0000\\u0001\\t탭 \\u00A0\\u200B\\u200C\\u3000\\uFFFD\\uFFFC'",
        "{text:'그림자',shadow_color:-1}", "{text:'그림자',shadow_color:[1,0.5,0.25,0.5],bold:true,underlined:true}", "{text:'그림자 없음',shadow_color:0}", "{text:'큰 수',shadow_color:4278190080}", "{text:'소수',shadow_color:-16777216.7}", "{text:'x',shadow_color:[1,2,3]}",
        "{text:'a',click_event:{action:run_command,command:'/x'},underlined:true,extra:[{text:'b'},{text:'c',click_event:{action:copy_to_clipboard,value:z}},{text:'d',click_event:{action:run_command,command:'/x'}},{text:'e',insertion:i,hover_event:{action:show_text,value:'h'}}]}",
        "{text:'이름공간',font:'minecraft:alt'}", "{text:'Illager',font:illageralt}", "{text:'균일 uniform',font:uniform,strikethrough:true}", "{text:'없는 폰트',font:'a:b/c'}", "{text:'x',font:'Bad Font'}",
        "{}", "[]", "5", "true", "null", "{text:5}", "{text:a,color:nope}", "{text:a,color:'#GG0000'}", "{text:a,color:'#1000000'}", "{text:a,color:'#+12'}", "{text:a,color:'#0000000ff'}", "{text:a,color:'#'}", "{text:a,extra:[]}", "{text:a,extra:b}",
        "{text:a,bold:1}", "{text:a,bold:'true'}", "{text:a,type:translatable}", "{type:text,text:ok}", "{type:nope,text:a}", "{type:translatable,translate:'gui.done',text:a}", "{translate:a,with:[{}]}", "{translate:a,with:b}", "{translate:a,with:[]}",
        "{text:a,extra:[{bad:1}]}", "{text:a,insertion:5}", "{text:a,click_event:5}", "{keybind:5,translate:'gui.cancel'}", "[['a','b'],['c']]", "{text:a,extra:[5]}", "{text:a,extra:['x',{text:y},['z']]}",
        "{translate:'x',fallback:'§c빨강 %s 이어서 %s 끝',with:['§l인자',{text:'§r둘째 §n밑줄',italic:true}],color:green}",
        "[" + String.join(",", Stream.of("black", "dark_blue", "dark_green", "dark_aqua", "dark_red", "dark_purple", "gold", "gray", "dark_gray", "blue", "green", "aqua", "red", "light_purple", "yellow", "white").map(c -> "{text:'" + c + "',color:" + c + "}").toList()) + "]",
        "{translate:'edge.format',with:[1,2,3]}", "{translate:'edge.shared'}", "{translate:'chat.square_brackets',with:[{translate:'chat.square_brackets',with:['겹침'],bold:true}],italic:true}",
    };

    static void run(String name, List<PackResources> stack, List<Path> folders, boolean uniform, boolean japanese, Path file) throws Exception {
        long start = System.nanoTime();
        random = new Random(20261227);
        names = new HashMap<>();
        out = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(file), 1 << 16));
        str(name);
        varint(folders.size());
        for (Path p : folders) str(p.toString().replace('\\', '/'));
        out.writeBoolean(uniform);
        out.writeBoolean(japanese);
        ResourceManager manager = new MultiPackResourceManager(PackType.CLIENT_RESOURCES, stack);
        loadFonts(manager, uniform, japanese);
        double loaded = (System.nanoTime() - start) / 1e9;

        language(manager, "en_us");
        Map<Identifier, FontSet> sets = sets();
        out.writeByte(FONTS);
        varint(sets.size());
        for (Identifier id : new TreeSet<>(sets.keySet().stream().map(Identifier::toString).toList()).stream().map(Identifier::parse).toList()) str(id.toString());
        for (var e : sets.entrySet()) metrics(e.getKey(), e.getValue());
        for (String s : COMPONENTS) if (s.contains("translate")) text(Route.NBT, JsonParser.parseString(s), null, -1, 0);
        language(manager, "ko_kr");

        // 폰트마다 제공자마다 글자를 고루 뽑아 스타일을 돌려 가며
        int variant = 0;
        List<String> ids = new ArrayList<>();
        for (var e : sets.entrySet()) {
            ids.add(e.getKey().toString());
            IntArrayList chars = new IntArrayList();
            List<GlyphProvider> providers = providers(e.getValue());
            for (GlyphProvider p : providers) {
                int[] all = p.getSupportedGlyphs().toIntArray();
                Arrays.sort(all);
                // 폰트가 아주 많은 팩은 덜 뽑는다 (페이지를 모두 들고 있어야 해서. 폭은 metrics 가 모든 글자를 본다)
                int want = sets.size() > 40 ? Math.clamp(400 / providers.size(), 1, 24) : p.getClass().getSimpleName().startsWith("TrueType") ? 120 : 24;
                if (name.equals("바닐라") && e.getKey().getPath().equals("default")) want = 3000;
                for (int i = 0; i < Math.min(all.length, want); i++) {
                    int c = all[(int)((long)i * all.length / Math.min(all.length, want))];
                    if (c != 167 && (c < 0xD800 || c >= 0xE000)) chars.add(c);
                }
            }
            for (int at = 0; at < chars.size(); at += 40) {
                int[] some = chars.subList(at, Math.min(at + 40, chars.size())).toIntArray();
                Style style = Style.EMPTY.withFont(new FontDescription.Resource(e.getKey()));
                for (int k = 0; k < (chars.size() > 1000 || sets.size() > 40 ? 1 : 2); k++, variant++) {
                    int r = random.nextInt();
                    Style s = style;
                    if ((r & 3) == 0) s = s.withBold(true);
                    if ((r >> 2 & 3) == 0) s = s.withItalic(true);
                    if ((r >> 4 & 7) == 0) s = s.withUnderlined(true);
                    if ((r >> 7 & 7) == 0) s = s.withStrikethrough(true);
                    if ((r >> 10 & 15) == 0) s = s.withObfuscated(true);
                    if ((r >> 14 & 3) == 0) s = s.withColor(TextColor.fromRgb(random.nextInt()));
                    if ((r >> 16 & 7) == 0) s = s.withShadowColor(random.nextInt());
                    text(Route.FORWARD, null, Component.literal(new String(some, 0, some.length)).withStyle(s), -1, variant);
                }
            }
        }

        // 문장들: JSON 과 NBT 로, 여러 폭에서, 팩의 폰트들로도
        int[] widths = {-1, 1, 40, 100, 200};
        for (String s : COMPONENTS) {
            JsonElement json = JsonParser.parseString(s);
            for (Route route : List.of(Route.JSON, Route.NBT)) for (int w = 0; w < 2; w++) text(route, json, null, widths[variant % widths.length], variant++);
        }
        List<String> own = ids.stream().filter(id -> !id.startsWith("minecraft:")).toList();
        for (int i = 0; i < Math.min(own.size(), 24); i++) {
            JsonObject root = new JsonObject();
            root.addProperty("text", "");
            root.addProperty("font", own.get(i * own.size() / Math.min(own.size(), 24)));
            for (String s : COMPONENTS) {
                JsonElement json = JsonParser.parseString(s);
                if (s.length() < 40 || !ComponentSerialization.CODEC.parse(JsonOps.INSTANCE, json).isSuccess()) continue;
                JsonObject wrapped = root.deepCopy();
                com.google.gson.JsonArray extra = new com.google.gson.JsonArray();
                extra.add(json);
                wrapped.add("extra", extra);
                text(Route.NBT, wrapped, null, widths[variant % widths.length], variant++);
            }
        }
        for (int i = 0; i < 20; i++) background();
        pages();
        out.writeByte(0);
        out.close();
        fonts.close();
        System.out.printf("%s: 폰트 %d개, 페이지 %d장, %.1fMB, 불러오기 %.1f초, 전체 %.1f초%n", name, sets.size(), pages.size(), Files.size(file) / 1e6, loaded, (System.nanoTime() - start) / 1e9);
    }

    // ---- 까다로운 경우를 모은 팩

    static void png(Path at, int type, int w, int h, java.util.function.IntBinaryOperator argb) throws IOException {
        BufferedImage image = new BufferedImage(w, h, type);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) image.setRGB(x, y, argb.applyAsInt(x, y));
        Files.createDirectories(at.getParent());
        javax.imageio.ImageIO.write(image, "png", at.toFile());
    }

    static String bitmap(String file, int height, int ascent, String... rows) {
        return "{'type':'bitmap','file':'" + file + "','height':" + height + ",'ascent':" + ascent + ",'chars':['" + String.join("','", rows) + "']}";
    }

    static void edgePack(Path root, Path ttf) throws IOException {
        Path font = root.resolve("assets/edge/font"), pictures = root.resolve("assets/edge/textures");
        Random r = new Random(5);
        java.util.function.IntBinaryOperator noise = (x, y) -> (x * 7 + y * 3) % 5 < 2 ? r.nextInt() : 0;
        png(pictures.resolve("grid.png"), BufferedImage.TYPE_INT_ARGB, 33, 19, noise);
        png(pictures.resolve("big.png"), BufferedImage.TYPE_INT_ARGB, 300, 20, (x, y) -> -1);
        png(pictures.resolve("full.png"), BufferedImage.TYPE_INT_ARGB, 256, 256, noise);
        png(pictures.resolve("wide.png"), BufferedImage.TYPE_INT_ARGB, 256, 9, noise);
        png(pictures.resolve("one.png"), BufferedImage.TYPE_INT_ARGB, 1, 1, (x, y) -> 0x80FF00FF);
        png(pictures.resolve("empty.png"), BufferedImage.TYPE_INT_ARGB, 16, 8, (x, y) -> 0x00FFFFFF);
        png(pictures.resolve("gray.png"), BufferedImage.TYPE_BYTE_GRAY, 16, 8, noise);
        png(pictures.resolve("gray16.png"), BufferedImage.TYPE_USHORT_GRAY, 16, 8, noise);
        png(pictures.resolve("indexed.png"), BufferedImage.TYPE_BYTE_INDEXED, 16, 8, noise);
        png(pictures.resolve("rgb.png"), BufferedImage.TYPE_3BYTE_BGR, 16, 8, noise);
        try (ZipOutputStream zip = new ZipOutputStream(Files.newOutputStream(Files.createDirectories(font).resolve("custom.zip")))) {
            String eight = "00183C7E183C7E0000000000FF000081", sixteen = eight + eight, blank = "0".repeat(32);
            for (String[] f : new String[][]{{"dir/b.hex", "0041:" + eight + "\n0042:" + sixteen + "\n1F600:" + sixteen + sixteen + "\n0043:" + blank + "\n0044:" + blank + blank + "\n"},
                {"readme.txt", "x"}, {"a.hex", "0041:" + sixteen + "\n000045:" + eight + sixteen + "\n0046:" + eight + "\n0047:" + eight}}) {
                zip.putNextEntry(new ZipEntry(f[0]));
                zip.write(f[1].getBytes(StandardCharsets.UTF_8));
            }
        }
        Files.copy(ttf, font.resolve("t.ttf"), java.nio.file.StandardCopyOption.REPLACE_EXISTING);
        Files.write(font.resolve("not.ttf"), new byte[]{1, 2, 3, 4});
        String x5 = "{'type':'space','advances':{'x':-5,'y':33,'z':31.5}}";
        Map<String, String> files = new TreeMap<>();
        files.put("space", "{'type':'space','advances':{' ':4,'a':-1201.5,'b':1e30,'c':1e-30,'d':32.0,'e':32.5,'f':31.5,'g':-0.25,'h':0,'i':3.4e38,'😀':7.25,'\\u200c':0.1}}");
        files.put("grid", bitmap("edge:grid.png", 8, 7, "abcd", "e\\u0000fg", "ahij") + "," + bitmap("edge:grid.png", 5, -3, "ABC", "DEF") + "," + bitmap("edge:grid.png", 100, 50, "1", "2") + "," + bitmap("edge:one.png", 1200, 600, "가"));
        files.put("big", bitmap("edge:big.png", 20, 10, "a") + "," + bitmap("edge:full.png", 256, 10, "b") + "," + bitmap("edge:wide.png", 9, 9, "c") + "," + bitmap("edge:one.png", 8, 8, "d") + "," + bitmap("edge:grid.png", 8, 8, "efghi"));
        files.put("formats", bitmap("edge:gray.png", 8, 7, "ab") + "," + bitmap("edge:gray16.png", 8, 7, "cd") + "," + bitmap("edge:indexed.png", 8, 7, "ef") + "," + bitmap("edge:rgb.png", 8, 7, "gh") + "," + bitmap("edge:empty.png", 8, 7, "ij"));
        files.put("defaults", "{'type':'bitmap','file':'font/ascii.png','ascent':7,'chars':['ab','cd']},{'type':'ttf','file':'edge:t.ttf'}");
        files.put("no_png", bitmap("edge:nope.png", 8, 7, "a") + "," + x5);
        files.put("uses_no_png", "{'type':'reference','id':'edge:no_png'}," + x5);
        files.put("uses_nothing", "{'type':'reference','id':'edge:nothing'}");
        files.put("cycle_a", "{'type':'reference','id':'edge:cycle_b'}," + x5);
        files.put("cycle_b", "{'type':'reference','id':'edge:cycle_a'}," + x5);
        files.put("self", x5 + ",{'type':'reference','id':'edge:self'}");
        files.put("uses_cycle", "{'type':'reference','id':'edge:self'}");
        files.put("bad_type", x5 + ",{'type':'nope'}");
        files.put("bad_filter", x5.replace("}}", "},'filter':{'nope':true}}"));
        files.put("bad_ascent", bitmap("edge:one.png", 8, 9, "a"));
        files.put("bad_rows", bitmap("edge:grid.png", 8, 8, "abc", "de"));
        files.put("bad_ttf", "{'type':'ttf','file':'edge:not.ttf'}");
        files.put("bad_shift", "{'type':'ttf','file':'edge:t.ttf','shift':[1]}");
        files.put("none", "");
        files.put("sub/filter", "{'type':'space','advances':{'x':1},'filter':{'uniform':true}},{'type':'space','advances':{'x':2},'filter':{'uniform':false,'jp':false}},{'type':'space','advances':{'x':3,'y':3},'filter':{'jp':true}},{'type':'space','advances':{'x':4,'y':4,'z':4}}");
        files.put("outer", "{'type':'reference','id':'edge:sub/filter','filter':{'uniform':true}},{'type':'reference','id':'edge:sub/filter','filter':{'jp':false}},{'type':'space','advances':{'z':9,'w':9}}");
        files.put("fishy", x5 + "," + bitmap("edge:grid.png", 8, 7, "xyzw") + "," + x5.replace("-5", "6"));
        files.put("hidden", x5 + "," + bitmap("edge:grid.png", 8, 7, "xy"));  // 둘째 제공자는 모두 가려져 빠진다
        files.put("ttf", "{'type':'ttf','file':'edge:t.ttf','size':9.7,'oversample':3.3,'shift':[1.5,-2.25],'skip':'가a'}," + bitmap("edge:grid.png", 8, 7, "a가"));
        files.put("ttf_big", "{'type':'ttf','file':'edge:t.ttf','size':40,'oversample':8,'skip':['b','나']},{'type':'ttf','file':'edge:t.ttf','size':3.2,'oversample':0.5}");
        files.put("hex", "{'type':'unihex','hex_file':'edge:font/custom.zip','size_overrides':[{'from':'B','to':'C','left':3,'right':12},{'from':'A','to':'F','left':-2,'right':40}]}");
        files.put("hex_plain", "{'type':'unihex','hex_file':'edge:font/custom.zip'}");
        for (var e : files.entrySet()) {
            Path at = font.resolve(e.getKey() + ".json");
            Files.createDirectories(at.getParent());
            Files.writeString(at, "{\"providers\":[" + e.getValue().replace('\'', '"') + "]}");
        }
        Files.writeString(font.resolve("bad_json.json"), "{\"providers\":[");
        // 바닐라 폰트 위에 얹기, 그리고 같은 번역 키를 세 이름공간에서
        Path minecraft = Files.createDirectories(root.resolve("assets/minecraft/font"));
        Files.writeString(minecraft.resolve("default.json"), "{\"providers\":[" + bitmap("edge:grid.png", 8, 7, "Aé").replace('\'', '"') + "]}");
        for (String ns : List.of("edge", "minecraft", "zeta", "b1", "n.x")) {
            Path lang = Files.createDirectories(root.resolve("assets/" + ns + "/lang"));
            Files.writeString(lang.resolve("en_us.json"), "{\"edge.shared\":\"" + ns + "\",\"edge.format\":\"" + ns + " %d %2$.3f %5.1d %x %1$s%%\",\"block.minecraft.grass\":\"지워질 옛 키\",\"gui.done\":\"" + ns + "\"}");
        }
        Files.writeString(root.resolve("assets/zeta/lang/ko_kr.json"), "{\"edge.shared\":\"ko zeta\"}");
    }

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        installDevice();
        KeybindResolver.setKeyResolver(KeyMapping::createNameSupplier);
        Path dir = Path.of(args[1]), oracle = Files.createDirectories(dir.resolve("oracle")), index = dir.resolve("assets"), edge = dir.resolve("edge");
        String only = args.length > 2 ? args[2] : "";
        unpackAssetIndex(index);
        if (only.isEmpty()) try (var old = Files.list(oracle)) {
            for (Path p : old.toList()) Files.delete(p);
        }

        record Job(String name, Path path, boolean uniform, boolean japanese) { }
        List<Job> jobs = new ArrayList<>();
        Path vanilla = null, ttf = null;
        for (String line : Files.readAllLines(Path.of(args[0]))) {
            if (line.isBlank()) continue;
            String[] c = line.split("\t");
            Path path = Path.of(c[1]);
            if (vanilla == null) vanilla = path;
            jobs.add(new Job(c[0], path == vanilla ? null : path, false, false));
            if (Files.exists(path.resolve("assets/bh/font/title.ttf"))) ttf = path.resolve("assets/bh/font/title.ttf");
        }
        edgePack(edge, ttf);
        jobs.add(new Job("바닐라 uniform", null, true, false));
        jobs.add(new Job("바닐라 jp", null, false, true));
        jobs.add(new Job("시험", edge, false, false));
        jobs.add(new Job("시험 uniform jp", edge, true, true));
        for (int i = 0; i < jobs.size(); i++) {
            Job job = jobs.get(i);
            if (!job.name.contains(only)) continue;
            List<PackResources> stack = new ArrayList<>(openPack("vanilla", vanilla));
            stack.addAll(openPack("index", index));
            List<Path> folders = new ArrayList<>(List.of(vanilla, index));
            if (job.path != null) {
                stack.addAll(openPack(job.name, job.path));
                folders.add(job.path);
            }
            run(job.name, stack, folders, job.uniform, job.japanese, oracle.resolve(String.format("%02d.bin", i)));
        }
        System.exit(0);  // 바닐라가 띄운 배경 스레드를 기다리지 않는다
    }
}
