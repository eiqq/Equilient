import com.mojang.blaze3d.vertex.BufferBuilder;
import com.mojang.blaze3d.vertex.PoseStack;
import com.mojang.blaze3d.vertex.QuadInstance;
import net.minecraft.client.model.geom.builders.UVPair;
import net.minecraft.client.renderer.feature.ItemFeatureRenderer;
import net.minecraft.client.resources.model.cuboid.ItemTransform;
import net.minecraft.client.resources.model.geometry.BakedQuad;
import net.minecraft.core.Direction;
import net.minecraft.world.item.ItemDisplayContext;
import org.joml.Vector3f;
import com.mojang.blaze3d.pipeline.RenderPipeline;
import com.mojang.blaze3d.platform.Window;
import com.mojang.blaze3d.vertex.ByteBufferBuilder;
import com.mojang.renderpearl.api.GpuFormat;
import com.mojang.renderpearl.api.textures.GpuTextureView;
import java.io.BufferedWriter;
import java.lang.reflect.Method;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.HexFormat;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import net.minecraft.SharedConstants;
import net.minecraft.client.Camera;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.GuiPipeline;
import net.minecraft.client.gui.navigation.ScreenRectangle;
import net.minecraft.client.gui.render.DynamicAtlasAllocator;
import net.minecraft.client.gui.render.GuiItemAtlas;
import net.minecraft.client.gui.render.GuiRenderer;
import net.minecraft.client.gui.render.TextureSetup;
import net.minecraft.client.gui.render.pip.GuiSkinRenderer;
import net.minecraft.client.gui.render.pip.OversizedItemRenderer;
import net.minecraft.client.gui.render.pip.PictureInPictureRenderer;
import net.minecraft.client.renderer.GameRenderer;
import net.minecraft.client.renderer.Sheets;
import net.minecraft.client.renderer.StagedVertexBuffer;
import net.minecraft.client.renderer.UiLightmap;
import net.minecraft.client.renderer.item.TrackingItemStackRenderState;
import net.minecraft.client.renderer.pipeline.RenderPipelines;
import net.minecraft.client.renderer.pipeline.variant.ItemRenderPipelineVariant;
import net.minecraft.client.renderer.item.ItemModelResolver;
import net.minecraft.client.renderer.item.ItemStackRenderState;
import net.minecraft.client.renderer.state.GameRenderState;
import net.minecraft.client.renderer.state.gui.*;
import net.minecraft.client.renderer.state.gui.pip.GuiSkinRenderState;
import net.minecraft.client.renderer.texture.*;
import net.minecraft.client.resources.language.ClientLanguage;
import net.minecraft.client.resources.metadata.gui.GuiMetadataSection;
import net.minecraft.client.resources.model.sprite.AtlasManager;
import net.minecraft.data.AtlasIds;
import net.minecraft.locale.Language;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.FontDescription;
import net.minecraft.network.chat.Style;
import net.minecraft.resources.Identifier;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.server.packs.resources.Resource;
import net.minecraft.server.packs.resources.ResourceManager;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.entity.HumanoidArm;
import net.minecraft.world.entity.player.Inventory;
import net.minecraft.world.phys.AABB;
import org.joml.Matrix3x2f;

// dev/tools/oracle.sh Gui dev/packs.txt build/gui/oracle.tsv [팩 번호] [--full]
// --full은 검사에 쓰이지 않는 글꼴까지 메모리에 올린다.
// 창과 그래픽 장치만 대체하고 GuiRenderer.prepare 직후, 업로드 전의 정점 조각들을 읽는다.
public class Gui {
    static final HexFormat HEX = HexFormat.of();
    static int frames, elements, draws;

    static Object get(Object o, String key) throws Exception {
        return Fonts.field(o.getClass(), key).get(o);
    }
    static void set(Object o, String key, Object value) throws Exception {
        Fonts.field(o.getClass(), key).set(o, value);
    }
    static void option(Minecraft mc, String key, Object value) throws Exception {
        var option = Fonts.blank(net.minecraft.client.OptionInstance.class);
        set(option, "value", value);
        set(mc.options, key, option);
    }
    static Object call(Object o, String name, Class<?>[] types, Object... args) throws Exception {
        Method m = o.getClass().getDeclaredMethod(name, types);
        m.setAccessible(true);
        return m.invoke(o, args);
    }
    static Fonts.View texture(String name) {
        return new Fonts.View(new Fonts.Page(name, GpuFormat.RGBA8_UNORM, 1, 1));
    }
    static Identifier id(String path) { return Identifier.withDefaultNamespace(path); }

    static class Mouse extends net.minecraft.client.MouseHandler {
        int x, y;
        Mouse() { super(null); }
        @Override public double getScaledXPos(Window window) { return x; }
        @Override public double getScaledYPos(Window window) { return y; }
        @Override public void onInputTypeChanged(net.minecraft.client.InputType type) {}  // 진짜는 SDL 로 커서를 숨기고 보인다
    }
    /** 26.4 의 위젯은 마우스 자리를 인자가 아니라 그리는 곳에서 읽는다 */
    static GuiGraphicsExtractor at(GuiGraphicsExtractor g, int x, int y) {
        try {
            set(g, "mouseX", x);
            set(g, "mouseY", y);
        } catch (Exception e) { throw new IllegalStateException(e); }
        return g;
    }
    static void input(net.minecraft.client.InputType type) {
        try { set(Minecraft.getInstance(), "lastInputType", type); } catch (Exception e) { throw new IllegalStateException(e); }
    }
    /** KeyboardHandler.keyPress 가 화면에 건네기 전에 하는 것까지. 26.4 는 마지막 입력이 키보드일 때만 초점을 강조한다 */
    static boolean key(net.minecraft.client.gui.screens.Screen screen, net.minecraft.client.input.KeyEvent event) {
        if (event.isCycleFocus()) input(net.minecraft.client.InputType.KEYBOARD_TAB);
        else if (!screen.isInputCaptured() && !event.repeat()) {
            if (event.isSelection()) input(net.minecraft.client.InputType.KEYBOARD_SELECTION);
            else if (event.isLeft() || event.isRight() || event.isUp() || event.isDown()) input(net.minecraft.client.InputType.KEYBOARD_ARROW);
        }
        return screen.keyPressed(event);
    }
    /** 26.4 의 한 프레임: update 가 목록에서 가리킨 줄을 정하고(마우스는 MouseHandler 에서) 그다음 그린다. 부분 틱도 인자가 아니라 deltaTracker 에서 온다 */
    static void draw(Minecraft mc, net.minecraft.client.gui.screens.Screen screen, GuiGraphicsExtractor g, float a) throws Exception {
        Fonts.clock(mc, a, 0, 0);
        var mouse = Fonts.blank(Mouse.class);
        mouse.x = g.mouseX();
        mouse.y = g.mouseY();
        set(mc, "mouseHandler", mouse);
        screen.update(mc.getDeltaTracker());
        screen.extractRenderStateWithTooltipAndSubtitles(g);
    }

    static void gui(Minecraft mc, GuiGraphicsExtractor g) {
        var p = GuiPipeline.TEXTURED;
        g.fill(46, 35, 8, 5, 0x80123456);
        g.fillGradient(6, 12, 37, 45, 0xff102030, 0x70506070);
        g.outline(0, 0, 71, 43, 0xffabcdef);
        g.blitSprite(p, id("hud/hotbar"), 5, 70, 182, 22);
        g.blitSprite(p, id("widget/button"), 84, 10, 73, 31, 0xd01b42fa);
        g.blitSprite(p, id("widget/button"), 92, 20, 11, 4, 111, 45, 54, 15);
        g.pose().pushMatrix().translate(13.25f, 6.75f).scale(1.25f, .75f);
        g.enableScissor(3, 7, 101, 59);
        g.fill(-3, 15, 100, 62, 0xff765432);
        g.enableScissor(6, 4, 19, 38);
        g.blitSprite(p, id("hud/crosshair"), 4, 3, 21, 21);
        g.disableScissor();
        g.disableScissor();
        g.pose().popMatrix();
        g.pose().pushMatrix().translate(180.25f, 50.5f).rotate(.375f);
        g.fill(-8, -6, 18, 14, 0x69ef1059);
        g.pose().popMatrix();
        g.nextStratum();
        g.blurBeforeThisStratum();
        g.text(mc.font, "Test 123", 8, 9, 0xb0fedcba, true);
        g.centeredText(mc.font, "Hello!", g.guiWidth() / 2, 28, -1);
        g.textWithWordWrap(mc.font, Component.literal("red blue green white"), 30, 43, 43, 0xffcc3355, false);
    }

    static ItemStack sword(int count) {
        var stack = new ItemStack(net.minecraft.core.Holder.direct(net.minecraft.world.item.Items.IRON_SWORD), count);
        stack.set(net.minecraft.core.component.DataComponents.MAX_DAMAGE, 250);
        stack.setDamageValue(77);
        return stack;
    }
    static void items(Minecraft mc, GuiGraphicsExtractor g, GuiRenderState state) throws Exception {
        mc.player = Hud.player(mc, false);
        var model = new TrackingItemStackRenderState();
        model.appendModelIdentityElement("sword");
        state.addItem(new GuiItemRenderState(new Matrix3x2f(g.pose()), model, 11, 22, null));
        g.itemDecorations(mc.font, sword(4), 11, 22);
        g.setComponentTooltipForNextFrame(mc.font, List.of(Component.literal("Sword"), Component.literal("Ready")), g.guiWidth() - 3, g.guiHeight() - 1);
        g.extractDeferredElements();
    }
    static class LeftHanded extends Hud.Player {
        @Override public ItemStack getOffhandItem() { return sword(2); }
        @Override public HumanoidArm getMainArm() { return HumanoidArm.LEFT; }
    }
    static void offhand(Minecraft mc, GuiGraphicsExtractor g) throws Exception {
        var p = Fonts.blank(LeftHanded.class);
        p.world = mc.level;
        p.slots = new Inventory(p, null);
        p.slots.setSelectedSlot(3);
        var item = sword(4);
        item.setPopTime(3);
        p.slots.setItem(2, item);
        mc.gameRenderer.mainCamera().setEntity(p);
        mc.player = p;
        set(mc, "itemModelResolver", new ItemModelResolver(null));
        option(mc, "attackIndicator", net.minecraft.client.AttackIndicatorStatus.HOTBAR);
        var hud = Fonts.blank(net.minecraft.client.gui.Hud.class);
        set(hud, "minecraft", mc);
        g.nextStratum();
        Hud.section(hud, "extractItemHotbar", g);
    }

    static class CachedSkin extends GuiSkinRenderer {
        @Override protected boolean textureIsReadyToBlit(GuiSkinRenderState state) { return true; }
    }
    static void cachedTexture(PictureInPictureRenderer<?> renderer, String name, int w, int h) throws Exception {
        var tex = new Fonts.Page(name, GpuFormat.RGBA8_UNORM, w, h);
        Fonts.field(PictureInPictureRenderer.class, "texture").set(renderer, tex);
        Fonts.field(PictureInPictureRenderer.class, "textureView").set(renderer, new Fonts.View(tex));
    }
    static void pip(GuiRenderState state) throws Exception {
        var clip = new ScreenRectangle(14, 9, 56, 52);
        state.addPicturesInPictureState(new GuiSkinRenderState(null, id("skin"), 0, 0, 0, 10, 10, 42, 38, 3, clip));
        var big = new TrackingItemStackRenderState();
        big.appendModelIdentityElement("big");
        big.setOversizedInGui(true);
        Fonts.field(ItemStackRenderState.class, "cachedModelBoundingBox").set(big, new AABB(-.75, -.625, 0, 1.125, .875, 0));
        state.addItem(new GuiItemRenderState(new Matrix3x2f(), big, 34, 19, clip));
    }

    static String rect(ScreenRectangle r) {
        return r == null ? "0\t0\t0\t0" : r.left() + "\t" + r.top() + "\t" + r.width() + "\t" + r.height();
    }
    static String pipeline(RenderPipeline p) { return OldNames.pipeline(p); }
    /** 26.4 는 화면의 차례를 GuiPipeline 이 만들어진 차례로 정한다. 화면에 겹쳐 그리는 효과(block, fire)는 이제 여기 들지 않는다 */
    static void sortKeys(java.io.Writer out) throws Exception {
        for (var field : GuiPipeline.class.getFields())
            if (field.get(null) instanceof GuiPipeline p) out.write("K\t" + pipeline(p.pipeline()) + "\t" + p.getSortKey() + "\n");
    }
    static String label(GpuTextureView v) { return v == null ? "-" : v.texture().getLabel(); }
    static void extractElements(StringBuilder b, GuiRenderState state) throws Exception {
        int stratum = 0;
        for (Object node : (List<?>)get(state, "strata")) {
            int layer = 0;
            for (; node != null; node = get(node, "up"), layer++) {
                for (String key : List.of("elementStates", "itemStates", "textStates", "picturesInPictureStates")) {
                    var list = (List<?>)get(node, key);
                    if (list == null) continue;
                    for (Object element : list) {
                        String kind = switch (element) {
                            case ColoredRectangleRenderState r -> "fill";
                            case BlitRenderState r -> "blit";
                            case TiledBlitRenderState r -> "tile";
                            case GuiTextRenderState r -> "text";
                            case GuiItemRenderState r -> "item";
                            case GuiSkinRenderState r -> "pip";
                            default -> throw new IllegalArgumentException(element.toString());
                        };
                        b.append("E\t").append(stratum).append('\t').append(layer).append('\t').append(kind)
                            .append('\t').append(rect(((ScreenArea)element).bounds())).append('\n');
                        elements++;
                    }
                }
            }
            stratum++;
        }
    }

    // 아이템은 이미 올라간 칸을 재사용한다. 모델 자체는 이 2D 검사에 포함하지 않는다.
    static void cachedItems(GuiRenderer renderer, GuiRenderState state, int scale) throws Exception {
        var atlas = Fonts.blank(GuiItemAtlas.class);
        int slot = scale * 16, size = GuiItemAtlas.computeTextureSizeFor(slot, state.getItemModelIdentities().size());
        var slots = new DynamicAtlasAllocator<Object>(size / slot, size / slot);
        var large = new java.util.HashMap<Object, OversizedItemRenderer>();
        var list = new ArrayList<GuiItemRenderState>();
        state.forEachItem(list::add);
        for (var item : list) {
            var key = item.itemStackRenderState().getModelIdentity();
            var bounds = item.oversizedItemBounds();
            if (bounds == null) slots.getOrAllocate(key, false);
            else {
                var oversized = Fonts.blank(OversizedItemRenderer.class);
                set(oversized, "modelOnTextureIdentity", key);
                cachedTexture(oversized, "@oversized/" + (scale - 1), bounds.width() * scale, bounds.height() * scale);
                large.put(key, oversized);
            }
        }
        set(renderer, "oversizedItemRenderers", large);
        set(atlas, "textureSize", size);
        set(atlas, "slotTextureSize", slot);
        set(atlas, "textureView", texture("@items"));
        set(atlas, "allocator", slots);
        set(renderer, "cachedGuiScale", scale);
        set(renderer, "itemAtlas", atlas);
    }
    static void extractDraws(StringBuilder b, Map<String, Integer> keys, GuiRenderState state, int scale) throws Exception {
        var renderer = Fonts.blank(GuiRenderer.class);
        set(renderer, "renderState", state);
        set(renderer, "draws", new ArrayList<>());
        try (var buffer = new StagedVertexBuffer(() -> "gui", 786432)) {
            set(renderer, "vertexBuffer", buffer);
            var pictures = new ArrayList<net.minecraft.client.renderer.state.gui.pip.PictureInPictureRenderState>();
            state.forEachPictureInPicture(pictures::add);
            for (var picture : pictures) {
                var skin = Fonts.blank(CachedSkin.class);
                cachedTexture(skin, "@pip/0", (picture.x1() - picture.x0()) * scale, (picture.y1() - picture.y0()) * scale);
                set(renderer, "pictureInPictureRenderers", Map.of(GuiSkinRenderState.class, skin));
            }
            if (!state.getItemModelIdentities().isEmpty()) cachedItems(renderer, state, scale);
            call(renderer, "prepare", new Class<?>[0]);
            call(buffer, "finishLastVertexBuilder", new Class<?>[0]);
            int blur = (int)get(renderer, "firstDrawIndexAfterBlur");
            int index = 0;
            for (Object group : (List<?>)get(renderer, "draws")) {
                var draw = (StagedVertexBuffer.Draw)get(group, "draw");
                var setup = (TextureSetup)get(group, "textureSetup");
                var p = (RenderPipeline)get(group, "pipeline");
                String texture = label(setup.texure0());
                keys.put(texture, setup.getSortKey());
                b.append("D\t").append(index++ < blur ? 0 : 1).append('\t').append(pipeline(p)).append('\t').append(texture)
                    .append('\t').append(rect((ScreenRectangle)get(group, "scissorArea"))).append('\t');
                for (Object part : (List<?>)get(draw, "vertexBufferSlices")) {
                    try (var result = (ByteBufferBuilder.Result)part) {
                        var slice = result.byteBuffer();
                        var data = new byte[slice.remaining()];
                        slice.get(data);
                        HEX.formatHex(b, data);
                    }
                }
                if (setup.texure1() != null) throw new IllegalStateException("Sampler1");
                b.append('\t').append(label(setup.texure2())).append('\n');
                draws++;
            }
        }
    }
    record Sample(Identifier font, int codepoint) {}
    static List<Sample> samples() throws Exception {
        var result = new ArrayList<Sample>();
        for (var entry : Fonts.sets().entrySet()) {
            if (entry.getKey().getNamespace().equals("minecraft")) continue;
            for (var provider : Fonts.providers(entry.getValue())) {
                if (provider.getClass().getSimpleName().startsWith("Space")) continue;
                int c = provider.getSupportedGlyphs().intStream().filter(v -> v > 32 && v != 167 && (v < 0xd800 || v > 0xdfff)).min().orElse(-1);
                if (c < 0) continue;
                result.add(new Sample(entry.getKey(), c));
                break;
            }
            if (result.size() == 8) break;
        }
        return result;
    }
    static void frame(BufferedWriter out, Minecraft mc, String name, int w, int h, int scale, Sample sample) throws Exception {
        Window window = mc.getWindow();
        set(window, "framebufferWidth", w);
        set(window, "framebufferHeight", h);
        window.setGuiScale(scale);
        var ws = mc.gameRenderer.gameRenderState().windowRenderState;
        ws.guiScale = scale;
        ws.width = w;
        ws.height = h;
        Fonts.clock(mc, 0, 0, 0);
        var state = new GuiRenderState();
        var g = new GuiGraphicsExtractor(mc, state, 0, 0);
        switch (name) {
            case "gui" -> gui(mc, g);
            case "items" -> items(mc, g, state);
            case "offhand" -> offhand(mc, g);
            case "pip" -> pip(state);
            case "font" -> g.text(mc.font, Component.literal(Character.toString(sample.codepoint))
                .withStyle(Style.EMPTY.withFont(new FontDescription.Resource(sample.font))), g.guiWidth() / 2, g.guiHeight() / 2, -1, true);
            case "score" -> Hud.score(mc, g);
            case "chat" -> Hud.chat(mc, g);
            case "camera", "tab", "subtitles", "jump", "blink", "locator", "spectator", "gear", "held", "scroll" -> Hud.extra(mc, g, name);
            default -> Hud.draw(mc, g, name);
        }
        StringBuilder b = new StringBuilder("F\t" + name + "\t" + w + "\t" + h + "\t" + scale);
        if (sample != null) b.append('\t').append(sample.font).append('\t').append(sample.codepoint);
        b.append('\n');
        Map<String, Integer> keys = new TreeMap<>();
        extractElements(b, state);
        extractDraws(b, keys, state, scale);
        for (var e : keys.entrySet()) out.write("T\t" + e.getKey() + "\t" + e.getValue() + "\n");
        out.append(b).append("Z\n");
        frames++;
    }
    // 수백 개의 글꼴을 전부 구워 버리지 않게, 검사할 글꼴과 그 참조가 가리키는 것까지 읽는다.
    static class GuiResources extends MultiPackResourceManager {
        boolean reduced, full;
        GuiResources(List<net.minecraft.server.packs.PackResources> packs) { super(PackType.CLIENT_RESOURCES, packs); }
        @Override public Map<Identifier, List<Resource>> listResourceStacks(String path, ResourceManager.Selector filter) {
            var all = super.listResourceStacks(path, filter);
            if (!path.equals("font") || full || all.size() <= 48) return all;
            var ids = net.minecraft.resources.FileToIdConverter.json("font");
            var result = new TreeMap<Identifier, List<Resource>>();
            var pending = new java.util.ArrayDeque<Identifier>();
            int count = 0;
            for (var key : all.keySet().stream().map(ids::fileToId).sorted().toList())
                if (key.getNamespace().equals("minecraft") || count++ < 12) pending.add(ids.idToFile(key));
            while (!pending.isEmpty()) {
                Identifier file = pending.remove();
                var stack = all.get(file);
                if (stack == null || result.putIfAbsent(file, stack) != null) continue;
                for (var layer : stack) try (var stream = layer.openAsReader()) {
                    var root = com.google.gson.JsonParser.parseReader(stream).getAsJsonObject();
                    for (var p : root.getAsJsonArray("providers")) {
                        var obj = p.getAsJsonObject();
                        if (obj.has("id")) pending.add(ids.idToFile(Identifier.parse(obj.get("id").getAsString())));
                    }
                } catch (Exception e) {
                    return all;
                }
            }
            reduced = true;
            return result;
        }
    }
    static void pack(BufferedWriter out, int num, Path base, Path extra, boolean full) throws Exception {
        long start = System.nanoTime();
        var stack = new ArrayList<>(Fonts.openPack("vanilla", base));
        if (num != 0) stack.addAll(Fonts.openPack("extra", extra));
        try (var resources = new GuiResources(stack)) {
            resources.full = full;
            Fonts.loadFonts(resources, false, false);
            if (resources.reduced && samples().size() < 8) {
                Fonts.fonts.close();
                resources.full = true;
                Fonts.loadFonts(resources, false, false);
            }
            Language.inject(ClientLanguage.loadFrom(resources, List.of("en_us"), false));
            var mc = Minecraft.getInstance();
            option(mc, "textureFiltering", net.minecraft.client.TextureFilteringMethod.NONE);
            set(mc, "font", Fonts.font);
            set(mc, "window", Fonts.blank(Window.class));
            set(mc, "gui", Fonts.blank(net.minecraft.client.gui.Gui.class));
            var renderer = Fonts.blank(GameRenderer.class);
            set(mc, "gameRenderer", renderer);
            set(renderer, "mainCamera", Fonts.blank(Camera.class));
            set(renderer, "gameRenderState", new GameRenderState());
            set(renderer, "useUiLightmap", true);
            var p = new SpriteLoader(Sheets.GUI_SHEET, 16384).loadAndStitch(resources, AtlasIds.GUI, 0, Runnable::run, Set.of(GuiMetadataSection.TYPE)).join();
            p.readyForUpload().join();
            try (var light = new UiLightmap(); var textures = new TextureManager(resources); var atlases = new AtlasManager(textures, 0)) {
                set(renderer, "uiLightmap", light);
                set(mc, "atlasManager", atlases);
                set(mc, "textureManager", textures);
                var atlas = atlases.getAtlasOrThrow(AtlasIds.GUI);
                set(atlas, "texturesByName", p.regions());
                set(atlas, "missingSprite", p.regions().get(MissingTextureAtlasSprite.getLocation()));
                Fonts.texture(textures, atlas, texture("minecraft:gui"));
                out.write("P\t" + num + "\n");
                var samples = samples();
                for (int[] v : new int[][]{{853, 479, 1}, {1280, 720, 2}, {1367, 769, 3}, {1920, 1080, 4}}) {
                    var errors = new ArrayList<Exception>();
                    for (String name : List.of("gui", "items", "hud", "hurt", "boss", "score", "chat", "camera", "tab", "subtitles",
                                                "jump", "blink", "locator", "spectator", "pip", "offhand", "gear", "held", "scroll")) {
                        try {
                            frame(out, mc, name, v[0], v[1], v[2], null);
                        } catch (Exception e) {
                            errors.add(new Exception("Failed " + name, e));
                            out.write("X\t" + name + "\n");
                        }
                    }
                    if (!errors.isEmpty()) {
                        var error = new Exception("Failed " + errors.size() + " cases in pack " + num);
                        errors.forEach(error::addSuppressed);
                        throw error;
                    }
                    for (var sample : samples) frame(out, mc, "font", v[0], v[1], v[2], sample);
                }
                out.flush();
            } finally {
                for (var sprite : p.regions().values()) sprite.contents().close();
                Fonts.fonts.close();
            }
        }
        System.out.printf("pack %d, %.2fs%n", num, (System.nanoTime() - start) / 1e9);
    }
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        com.mojang.blaze3d.systems.RenderSystem.initRenderThread();
        Fonts.installDevice();
        net.minecraft.client.core.registries.BuiltInClientRegistries.bootStrap();
        if (args[0].equals("--items")) {
            quads(Path.of(args[1]));
            return;
        }
        var paths = Files.readAllLines(Path.of(args[0])).stream().filter(s -> !s.isBlank()).map(s -> Path.of(s.split("\t")[1])).toList();
        Path target = Path.of(args[1]);
        Files.createDirectories(target.toAbsolutePath().getParent());
        try (var out = Files.newBufferedWriter(target)) {
            sortKeys(out);
            quads(out);
            boolean full = List.of(args).contains("--full");
            int only = args.length > 2 && !args[2].equals("--full") ? Integer.parseInt(args[2]) : -1;
            if (only >= paths.size()) throw new IllegalArgumentException("pack " + only);
            for (int i = 0; i < paths.size(); i++)
                if (only < 0 || only == i) pack(out, i, paths.getFirst(), paths.get(i), full);
        }
        System.out.printf("%d frames, %d elements, %d draws%n", frames, elements, draws);
    }

    static void quads(Path target) throws Exception {
        try (var out = Files.newBufferedWriter(target)) { quads(out); }
    }

    // 모델 명령을 따로 검사해 2D 칸의 UV뿐 아니라 아이템 자체의 정점도 비교한다.
    static void quads(BufferedWriter out) throws Exception {
        var matrix = new ItemTransform(new Vector3f(23, -37, 14), new Vector3f(.125f, -.25f, .0625f), new Vector3f(.75f, .5f, .625f));
        var info = new BakedQuad.MaterialInfo(null, null, null, null, null, 0, null, 0);
        var instance = new QuadInstance();
        instance.setColor(0x90a1b2c3);
        var decal = ItemFeatureRenderer.class.getDeclaredMethod("computeFoilDecalPose", ItemDisplayContext.class, PoseStack.Pose.class);
        decal.setAccessible(true);
        var pipelines = java.util.stream.Stream.of(ItemRenderPipelineVariant.CUTOUT, ItemRenderPipelineVariant.CUTOUT_GLINT, ItemRenderPipelineVariant.CUTOUT_GLINT_SPECIAL)
            .map(v -> RenderPipelines.item(new RenderPipelines.ItemParameters(v, null))).toList();
        for (int scale = 1; scale <= 4; ++scale) {
            float size = 16 * scale;
            var pose = new PoseStack();
            pose.translate(2.5f * size, 1.5f * size, 0);
            pose.scale(size, -size, size);
            matrix.apply(false, pose.last());
            var foilPose = (PoseStack.Pose)decal.invoke(null, ItemDisplayContext.GUI, pose.last());
            for (int foil = 0; foil < 3; ++foil) try (var buffer = new ByteBufferBuilder(2048)) {
                // 법선 끝 한 바이트는 쓰지 않은 패딩이라 할당 직후 초기값을 정해 둔다.
                org.lwjgl.system.MemoryUtil.memSet(buffer.reserve(0), 0, 2048);
                var p = pipelines.get(foil);
                // 세 파이프라인의 26.4 이름이 26.3 의 필드 이름과 같다 (item_cutout, item_cutout_glint, item_cutout_glint_special)
                String name = p.getLocation().getPath().replaceFirst("^pipeline/", "");
                var builder = new BufferBuilder(buffer, p.getPrimitiveTopology(), p.getVertexFormatBinding(0));
                for (var face : Direction.values()) {
                    var q = new BakedQuad(new Vector3f(.125f, .9375f, .3125f), new Vector3f(.125f, .25f, .3125f),
                        new Vector3f(.875f, .25f, .3125f), new Vector3f(.875f, .9375f, .3125f),
                        UVPair.pack(.25f, 0), UVPair.pack(.25f, .875f), UVPair.pack(.5f, .875f), UVPair.pack(.5f, 0), face, info);
                    if (foil == 2) builder.putBakedQuadWithGlint(pose.last(), q, instance, foilPose);
                    else builder.putBakedQuad(pose.last(), q, instance);
                }
                try (var mesh = builder.buildOrThrow()) {
                    var source = mesh.vertexBuffer();
                    var bytes = new byte[source.remaining()];
                    source.get(bytes);
                    out.write("Q\t" + scale + "\t" + foil + "\t" + name + "\tminecraft:items\t" + HEX.formatHex(bytes) + "\n");
                }
            }
        }
    }
}
