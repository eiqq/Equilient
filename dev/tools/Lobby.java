import java.nio.file.*;
import java.lang.reflect.Proxy;
import java.util.*;
import java.util.function.Function;
import com.mojang.blaze3d.platform.InputConstants;
import com.mojang.serialization.JsonOps;
import net.minecraft.SharedConstants;
import net.minecraft.server.Bootstrap;
import net.minecraft.client.*;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.contents.TranslatableContents;
import net.minecraft.client.gui.screens.*;
import net.minecraft.client.gui.screens.options.*;
import net.minecraft.client.gui.components.AbstractWidget;
import net.minecraft.client.gui.components.SplashRenderer;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.multiplayer.ServerData;
import net.minecraft.client.input.*;
import net.minecraft.client.renderer.*;
import net.minecraft.client.renderer.state.GameRenderState;
import net.minecraft.client.renderer.state.gui.GuiRenderState;
import net.minecraft.client.renderer.texture.*;
import net.minecraft.client.resources.model.sprite.AtlasManager;

// dev/tools/oracle.sh Lobby --options data
public class Lobby {
    static final class Table {
        StringBuilder lines = new StringBuilder();
        void line(Object... fields) {
            for (int i = 0; i < fields.length; ++i) {
                if (i > 0) lines.append('\t');
                lines.append(fields[i]);
            }
            lines.append('\n');
        }
        void write(Path dir, String name) throws Exception {
            Files.writeString(dir.resolve("lobby_" + name + ".tsv"), lines);
        }
    }
    static String caption(Component c) {
        return c.getContents() instanceof TranslatableContents t ? t.getKey() : c.getString();
    }
    static Map<String,OptionInstance<?>> getOptions(Options o) throws Exception {
        var map = new LinkedHashMap<String,OptionInstance<?>>();
        Class<?> access = Class.forName("net.minecraft.client.Options$FieldAccess");
        var process = Options.class.getDeclaredMethod("processOptions", access);
        process.setAccessible(true);
        process.invoke(o, Proxy.newProxyInstance(access.getClassLoader(), new Class[]{access}, (p,m,a) -> {
            if (a[1] instanceof OptionInstance<?> instance) map.put((String)a[0], instance);
            return a[1];
        }));
        return map;
    }
    static <T> String encode(OptionInstance<T> option, T value) {
        return option.codec().encodeStart(JsonOps.INSTANCE, value).getOrThrow().toString();
    }
    @SuppressWarnings("unchecked")
    static <T> void describe(Table t, String name, OptionInstance<T> o) throws Exception {
        var label = caption((Component)Fonts.field(OptionInstance.class, "caption").get(o));
        var display = (Function<T,Component>)Fonts.field(OptionInstance.class, "toString").get(o);
        var values = new LinkedHashSet<T>();
        String type = "cycle";
        if (o.values() instanceof OptionInstance.ClampingLazyMaxIntRange) type = "scale";
        else if (o.values() instanceof OptionInstance.SliderableValueSet<T> slider) {
            type = "slider";
            for (int i = 0; i <= 1024; ++i) values.add(slider.fromSliderValue(i / 1024.0));
            if (values.size() == 1025) { type = "unit"; values.clear(); }
        } else if (o.values() instanceof OptionInstance.Enum<T> e) values.addAll(e.values());
        else if (o.values() instanceof OptionInstance.AltEnum<T> e) values.addAll(e.values());
        var ids = new StringJoiner("|");
        var labels = new StringJoiner("|");
        for (T v : values) {
            ids.add(encode(o, v));
            try { labels.add(caption(display.apply(v))); }
            catch (NullPointerException unavailable) { labels.add(""); }
        }
        t.line(name, label, type, ids, labels);
    }
    static String menuText(Component c) {
        return net.minecraft.network.chat.ComponentSerialization.CODEC.encodeStart(JsonOps.INSTANCE, c).getOrThrow().toString();
    }
    @SuppressWarnings("unchecked")
    static <T> void menuLabels(Table out, String key, OptionInstance<T> option) throws Exception {
        var display = (Function<T,Component>)Fonts.field(OptionInstance.class, "toString").get(option);
        var help = (OptionInstance.TooltipSupplier<T>)Fonts.field(OptionInstance.class, "tooltip").get(option);
        var message = Fonts.field(net.minecraft.client.gui.components.Tooltip.class, "message");
        var choices = new LinkedHashSet<T>();
        boolean delayed = false, arrows = false, squared = false;
        if (option.values() instanceof OptionInstance.ClampingLazyMaxIntRange) return;
        if (option.values() instanceof OptionInstance.SliderableValueSet<T> slider) {
            delayed = !slider.applyValueImmediately();
            arrows = slider.next(slider.fromSliderValue(.5)).isPresent();
            for (int i = 0; i <= 1024; ++i) choices.add(slider.fromSliderValue(i / 1024.0));
            if (choices.size() == 1025) {
                squared = slider.fromSliderValue(.5).equals(.25);
                choices.clear();
                choices.add(option.get());
            }
        } else if (option.values() instanceof OptionInstance.Enum<T> e) choices.addAll(e.values());
        else if (option.values() instanceof OptionInstance.AltEnum<T> e) choices.addAll(e.values());
        out.line("mode", key, delayed, arrows, squared);
        String lastTip = "";
        int i = 0;
        for (T value : choices) {
            String label;
            try { label = menuText(display.apply(value)); }
            catch (NullPointerException missingDevice) { label = ""; }
            var tooltip = help.apply(value);
            String tip = tooltip == null ? "" : menuText((Component)message.get(tooltip));
            out.line("choice", key, i++, label, tip.equals(lastTip) ? "=" : tip);
            lastTip = tip;
        }
    }
    static void menus(Path dir, Options o, Map<String,OptionInstance<?>> instances) throws Exception {
        var out = new Table();
        var names = new IdentityHashMap<OptionInstance<?>,String>();
        for (var kv : instances.entrySet()) {
            names.put(kv.getValue(), kv.getKey());
            menuLabels(out, kv.getKey(), kv.getValue());
        }
        for (var cls : List.of("AccessibilityOptionsScreen", "ChatOptionsScreen", "controls.ControlsScreen",
                "MouseSettingsScreen", "FontOptionsScreen", "VideoSettingsScreen")) {
            for (var method : Class.forName("net.minecraft.client.gui.screens.options." + cls).getDeclaredMethods()) {
                if (method.getReturnType() != OptionInstance[].class || !java.lang.reflect.Modifier.isStatic(method.getModifiers())
                        || method.getParameterCount() != 1 || method.getParameterTypes()[0] != Options.class) continue;
                method.setAccessible(true);
                var row = new StringJoiner("|");
                for (var option : (OptionInstance<?>[])method.invoke(null, o)) row.add(Objects.requireNonNull(names.get(option)));
                out.line("page", cls + "." + method.getName(), row);
            }
        }
        for (var part : net.minecraft.world.entity.player.PlayerModelPart.values())
            out.line("part", part.getMask(), caption(part.getName()));
        for (var source : net.minecraft.sounds.SoundSource.values())
            out.line("sound", names.get(o.getSoundSourceOptionInstance(source)));
        try (var stream = Lobby.class.getResourceAsStream("/pack.mcmeta")) {
            if (stream != null) {
                var json = com.google.gson.JsonParser.parseReader(new java.io.InputStreamReader(stream, java.nio.charset.StandardCharsets.UTF_8));
                var language = json.getAsJsonObject().getAsJsonObject("language");
                if (language != null) for (var row : language.entrySet()) {
                    var info = net.minecraft.client.resources.language.LanguageInfo.CODEC.parse(JsonOps.INSTANCE, row.getValue()).getOrThrow();
                    out.line("lang", row.getKey(), info.name(), info.region());
                }
            }
        }
        out.write(dir, "menus");
    }
    static void keySteps(Path dir, Options o) throws Exception {
        var out = new Table();
        var count = Fonts.field(KeyMapping.class, "clickCount");
        KeyMapping.resetMapping();
        for (var command : List.of("down key.sneak", "up key.sneak", "down key.forward", "down key.use", "up key.use",
                "down key.jump", "up key.jump", "down key.jump", "down key.pickItem", "down key.debug.overlay", "release", "release",
                "restore", "restore", "down key.sneak", "down key.sprint", "up key.sprint", "down key.attack", "up key.attack",
                "down key.sneak", "reset", "consume", "consume", "consume")) {
            var parts = command.split(" ");
            switch (parts[0]) {
                case "release" -> KeyMapping.releaseAll();
                case "restore" -> KeyMapping.restoreToggleStatesOnScreenClosed();
                case "reset" -> KeyMapping.resetToggleKeys();
                case "consume" -> { for (var k : o.keyMappings) k.consumeClick(); }
                default -> {
                    var key = InputConstants.getKey(KeyMapping.get(parts[1]).saveString());
                    boolean pressed = parts[0].equals("down");
                    KeyMapping.set(key, pressed);
                    if (pressed) KeyMapping.click(key);
                }
            }
            var states = new StringJoiner(",");
            for (var key : o.keyMappings) states.add((key.isDown() ? "+" : "-") + count.getInt(key));
            out.line(command, states);
        }
        out.write(dir, "input");
    }
    static void keyNames(Path dir) throws Exception {
        var displays = new Table();
        for (int i = -8; i < 512; ++i) {
            var key = (i < 0 ? InputConstants.Type.MOUSE : InputConstants.Type.KEYBOARD).getOrCreate(Math.abs(i));
            if (key.getName().equals("key.keyboard." + i)) continue;
            var c = key.getDisplayName();
            boolean translated = c.getContents() instanceof TranslatableContents;
            displays.line(i, net.minecraft.locale.Language.getInstance().has(key.getName()) ? 1 : 0, translated ? 1 : 0,
                HexFormat.of().formatHex(caption(c).getBytes(java.nio.charset.StandardCharsets.UTF_8)));
        }
        displays.write(dir, "display");
    }
    static <T> void evaluate(Table out, String key, OptionInstance<T> o, String raw) {
        T v = o.codec().parse(JsonOps.INSTANCE, com.google.gson.JsonParser.parseString(raw)).getOrThrow();
        o.set(v);
        out.line(key, raw, encode(o, o.get()));
    }
    static void validate(Path dir, Map<String,OptionInstance<?>> instances) throws Exception {
        var out = new Table();
        for (var e : instances.entrySet()) {
            String key = e.getKey();
            var o = e.getValue();
            if (o.get() instanceof Boolean) {
                evaluate(out, key, o, "false");
                evaluate(out, key, o, "true");
            } else if (o.get() instanceof Double && o.values() instanceof OptionInstance.SliderableValueSet<?> slider &&
                        slider.fromSliderValue(.0).equals(.0) && slider.fromSliderValue(1.0).equals(1.0)) {
                for (String raw : List.of("0.125", "0.3", "0.000125")) evaluate(out, key, o, raw);
            }
        }
        for (var test : List.of("fov 0.599", "maxFps 89", "mouseWheelSensitivity 2.222", "chatDelay 5.5678",
                "notificationDisplayTime 7.55", "entityDistanceScaling 2.888", "chunkSectionFadeInTime 0.659",
                "particles -1", "attackIndicator 8", "chatVisibility 7", "renderClouds false", "renderClouds true",
                "textureFiltering -5", "guiScale 5", "debugGuiScale -1")) {
            var p = test.split(" ");
            evaluate(out, p[0], instances.get(p[0]), p[1]);
        }
        out.write(dir, "validation");
    }
    static void options(Path dir) throws Exception {
        var mc = Fonts.blank(Minecraft.class);
        Fonts.field(Minecraft.class, "instance").set(null, mc);
        Path tmp = Files.createTempDirectory(Path.of("build"), "lobby-");
        var o = new Options(mc, tmp.toFile());
        Fonts.field(Minecraft.class, "options").set(mc, o);
        var instances = getOptions(o);
        // 오라클은 900 MB로 실행되지만 일반 클라이언트에서는 32청크까지 고른다.
        for (var name : List.of("renderDistance", "simulationDistance")) {
            var option = instances.get(name);
            var source = (OptionInstance.IntRange)option.values();
            var range = new OptionInstance.IntRange(source.minInclusive(), 32, source.applyValueImmediately());
            Fonts.field(OptionInstance.class, "values").set(option, range);
            Fonts.field(OptionInstance.class, "codec").set(option, range.codec());
        }
        var options = new Table();
        var presets = new Table();
        var defaults = new LinkedHashMap<String,String>();
        Path file = tmp.resolve("options.txt");
        o.save();
        for (String line : Files.readAllLines(file)) {
            var kv = line.split(":",2);
            defaults.put(kv[0], kv[1]);
            options.line(kv[0], kv[1]);
        }
        options.write(dir,"options");
        var keys = new Table();
        var categories = (List<?>)Fonts.field(KeyMapping.Category.class,"SORT_ORDER").get(null);
        for (var key : o.keyMappings) {
            var def = key.getDefaultKey();
            keys.line(key.getName(), caption(key.getCategory().label()), categories.indexOf(key.getCategory()),
                Fonts.field(KeyMapping.class,"order").get(key), def.getType() == InputConstants.Type.MOUSE ? -def.getValue() : def.getValue(),
                key instanceof ToggleKeyMapping ? Fonts.field(ToggleKeyMapping.class,"shouldRestore").get(key) : "-");
        }
        keys.write(dir,"keys");
        var codes = new Table();
        for (int i = -8; i < 512; ++i) {
            var key = (i < 0 ? InputConstants.Type.MOUSE : InputConstants.Type.KEYBOARD).getOrCreate(Math.abs(i));
            if (!key.getName().equals("key.keyboard." + i)) codes.line(i, key.getName());
        }
        codes.write(dir,"codes");
        var controls = new Table();
        for (var kv : instances.entrySet()) describe(controls, kv.getKey(), kv.getValue());
        controls.write(dir, "controls");
        Map<String,List<String>> values = new LinkedHashMap<>();
        for (var preset : GraphicsPreset.values()) {
            if (preset == GraphicsPreset.CUSTOM) continue;
            o.graphicsPreset().set(preset);
            o.applyGraphicsPreset(preset);
            o.save();
            for (var line : Files.readAllLines(file)) {
                var kv = line.split(":",2);
                values.computeIfAbsent(kv[0], k -> new ArrayList<>()).add(kv[1]);
            }
        }
        for (var kv : values.entrySet()) {
            if (kv.getValue().stream().anyMatch(v -> !v.equals(defaults.get(kv.getKey()))))
                presets.line(kv.getKey(), String.join("\t", kv.getValue()));
        }
        presets.write(dir, "presets");
        var changed = new Table();
        o.fov().set(95);
        o.gamma().set(0.812345678901234);
        o.keyJump.setKey(InputConstants.Type.MOUSE.getOrCreate(5));
        o.resourcePacks = List.of("vanilla", "file/테스트 팩.zip", "file/a&b");
        o.incompatibleResourcePacks = List.of("file/a&b");
        o.languageCode = "ko_kr";
        o.lastMpIp = "localhost:25566";
        o.toggleCrouch().set(true);
        o.toggleUse().set(true);
        o.getSoundSourceOptionInstance(net.minecraft.sounds.SoundSource.MUSIC).set(0.37);
        o.setModelPart(net.minecraft.world.entity.player.PlayerModelPart.HAT, false);
        o.setModelPart(net.minecraft.world.entity.player.PlayerModelPart.RIGHT_PANTS_LEG, false);
        keySteps(dir, o);
        o.save();
        for (String line : Files.readAllLines(file)) changed.line((Object[])line.split(":",2));
        changed.write(dir, "changed");
        Files.delete(file);
        Files.delete(tmp);
        menus(dir, o, instances);
        validate(dir, instances);
        keyNames(dir);
        System.out.println(defaults.size() + " options, " + instances.size() + " controls, " + o.keyMappings.length + " keys");
    }
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        com.mojang.blaze3d.systems.RenderSystem.initRenderThread();
        Fonts.installDevice();
        if (args[0].equals("--options")) options(Path.of(args[1]));
        if (args[0].equals("screens")) LobbyScreens.run(args);
    }
}

// dev/tools/oracle.sh Lobby screens dev/packs.txt build/lobby/oracle.tsv
// SDL과 송신부를 대체하고 바닐라가 만든 그리기 명령과 입력의 결과를 모은다.
final class LobbyScreens {
    static Path packDirectory;
    static final class HeadlessMonitor extends com.mojang.blaze3d.platform.MonitorManager {
        @Override public com.mojang.blaze3d.platform.Monitor findBestMonitor(com.mojang.blaze3d.platform.Window window) { return null; }
    }
    static final StringBuilder effects = new StringBuilder();
    // 새 글자가 붙은 순서로 다음 화면까지 이어지는 UV 차이를 찾는다.
    static final Set<Integer> baked = new LinkedHashSet<>();
    static void traceGlyphs(Minecraft mc) throws Exception {
        var source = (net.minecraft.client.gui.Font.Provider)Gui.get(mc.font,"provider");
        Gui.set(mc,"font",new net.minecraft.client.gui.Font(new net.minecraft.client.gui.Font.Provider() {
            public net.minecraft.client.gui.font.glyphs.EffectGlyph effect() { return source.effect(); }
            public net.minecraft.client.gui.GlyphSource glyphs(net.minecraft.network.chat.FontDescription font) {
                var glyphs = source.glyphs(font);
                return new net.minecraft.client.gui.GlyphSource() {
                    public net.minecraft.client.gui.font.glyphs.BakedGlyph getGlyph(int c) {
                        baked.add(c);
                        return glyphs.getGlyph(c);
                    }
                    public net.minecraft.client.gui.font.glyphs.BakedGlyph getRandomGlyph(net.minecraft.util.RandomSource r,int w) {
                        return glyphs.getRandomGlyph(r,w);
                    }
                };
            }
        }));
    }
    static final class Silent extends GameNarrator {
        Silent() { super(null); }
        @Override public boolean isActive() { return false; }
        @Override public void saySystemNow(Component text) {}
    }
    static final class Editor extends com.mojang.blaze3d.platform.TextInputManager {
        Editor() { super(null); }
        @Override public void setTextInputArea(int a,int b,int c,int d) {}
        @Override public void onTextInputFocusChange(Object owner,boolean focused) {}
    }
    static final class Sounds extends net.minecraft.client.sounds.SoundManager {
        Sounds() { super(null); }
        @Override public net.minecraft.client.sounds.SoundEngine.PlayResult play(net.minecraft.client.resources.sounds.SoundInstance sound) {
            try {
                var c = net.minecraft.client.resources.sounds.AbstractSoundInstance.class;
                effects.append("S\t").append(sound.getIdentifier()).append('\t')
                    .append(Float.floatToIntBits(Fonts.field(c,"volume").getFloat(sound))).append('\t')
                    .append(Float.floatToIntBits(Fonts.field(c,"pitch").getFloat(sound))).append('\n');
            } catch (Exception e) { throw new RuntimeException(e); }
            return null;
        }
        @Override public List<String> getAvailableSoundDevices() { return List.of(); }
    }
    static final class Packets extends net.minecraft.client.multiplayer.ClientPacketListener {
        Packets() { super(null,null,null); }
        @Override public void send(net.minecraft.network.protocol.Packet<?> packet) {
            var p = (net.minecraft.network.protocol.common.ServerboundClientInformationPacket)packet;
            var buf = new net.minecraft.network.FriendlyByteBuf(io.netty.buffer.Unpooled.buffer());
            try {
                net.minecraft.network.protocol.common.ServerboundClientInformationPacket.STREAM_CODEC.encode(buf,p);
                effects.append("N\t").append(p.type().id().getPath()).append('\t').append(io.netty.buffer.ByteBufUtil.hexDump(buf)).append('\n');
            } finally { buf.release(); }
        }
    }
    static final class Menus extends net.minecraft.client.gui.Gui {
        Menus() { super(null,null,null); }
        Screen current;
        @Override public void setScreen(Screen s) {
            if (current != null) current.removed();
            effects.append("O\t").append(s == null ? "null" : s.getClass().getSimpleName()).append('\n');
        }
    }
    static void setup(Minecraft mc, Options options) throws Exception {
        Gui.set(mc, "options", options);
        Gui.set(options, "minecraft", mc);
        Gui.set(mc, "window", Fonts.blank(com.mojang.blaze3d.platform.Window.class));
        Gui.set(mc.getWindow(),"preferredFullscreenVideoMode",Optional.empty());
        Gui.set(mc.getWindow(),"monitorManager",Fonts.blank(HeadlessMonitor.class));
        Gui.set(mc,"gpuWarnlistManager",Fonts.blank(GpuWarnlistManager.class));
        var repository = new net.minecraft.server.packs.repository.PackRepository(
            new net.minecraft.client.resources.ClientPackSource(Path.of("build/fonts/assets/assets"),
                new net.minecraft.world.level.validation.DirectoryValidator(path -> false)));
        repository.reload();
        if (repository.getPack("vanilla") == null) throw new IllegalStateException("vanilla pack");
        Gui.set(mc, "resourcePackRepository", repository);
        Gui.set(mc, "font", Fonts.font);
        Gui.set(mc, "narrator", Fonts.blank(Silent.class));
        Gui.set(mc, "soundManager", Fonts.blank(Sounds.class));
        Gui.set(mc, "textInputManager", new Editor());
        var gui = Fonts.blank(Menus.class);
        Fonts.field(net.minecraft.client.gui.Gui.class,"hud").set(gui, Fonts.blank(net.minecraft.client.gui.Hud.class));
        Gui.set(mc, "gui", gui);
        Gui.set(mc, "lastInputType", InputType.MOUSE);
        Gui.set(mc, "userPropertiesFuture", java.util.concurrent.CompletableFuture.completedFuture(com.mojang.authlib.minecraft.UserApiService.OFFLINE_PROPERTIES));
        Gui.set(mc, "profileFuture", java.util.concurrent.CompletableFuture.completedFuture(null));
        Gui.set(mc, "playerSocialManager", Fonts.blank(net.minecraft.client.gui.screens.social.PlayerSocialManager.class));
        Gui.set(mc, "offlineDeveloperMode", true);
        Gui.set(mc, "deltaTracker", Fonts.blank(DeltaTracker.Timer.class));
        var renderer = Fonts.blank(GameRenderer.class);
        Gui.set(mc, "gameRenderer", renderer);
        Gui.set(renderer, "panorama", new Panorama());
        Gui.set(renderer, "mainCamera", Fonts.blank(Camera.class));
        Gui.set(renderer, "gameRenderState", new GameRenderState());
        Gui.set(renderer, "useUiLightmap", true);
    }
    static Screen screen(Minecraft mc, String name) throws Exception {
        var data = new ServerData("", "", ServerData.Type.OTHER);
        return switch (name) {
            case "title", "tab" -> {
                var title = new TitleScreen();
                Gui.set(title, "splash", new SplashRenderer(Component.literal("Hello!").withColor(0xffff00)));
                Gui.set(Gui.get(title,"logoRenderer"),"showEasterEgg",false);
                // 생성자가 Realms에 접속하므로 빈 껍데기만 두고 init 뒤 떼어 낸다.
                var overlay = Fonts.blank(com.mojang.realmsclient.gui.screens.RealmsNotificationsScreen.class);
                Fonts.field(Screen.class,"minecraft").set(overlay,mc);
                Gui.set(title,"realmsNotificationsScreen",overlay);
                yield title;
            }
            case "connect", "cancel", "transfer" -> {
                var ctor = ConnectScreen.class.getDeclaredConstructor(Screen.class,Component.class);
                ctor.setAccessible(true);
                var connecting = ctor.newInstance(null,Component.empty());
                if (name.equals("transfer")) Gui.set(connecting, "status", Component.translatable("connect.transferring"));
                yield connecting;
            }
            case "direct", "ip" -> new DirectJoinServerScreen(null, result -> {}, data);
            case "servers", "selected", "ping", "players" -> new LobbyOfflineList();
            case "edit" -> new ManageServerScreen(null, Component.translatable("manageServer.edit.title"), result -> {},
                new ServerData("A","127.0.0.1:25000",ServerData.Type.OTHER));
            case "delete" -> new ConfirmScreen(result -> {}, Component.translatable("selectServer.deleteQuestion"),
                Component.translatable("selectServer.deleteWarning","A"), Component.translatable("selectServer.deleteButton"),
                net.minecraft.network.chat.CommonComponents.GUI_CANCEL);
            case "add", "pack" -> new ManageServerScreen(null,Component.translatable("manageServer.add.title"),result -> {},data);
            case "warning" -> new net.minecraft.client.gui.screens.multiplayer.SafetyScreen(null);
            case "main" -> new OptionsScreen(null,mc.options);
            case "chat" -> new ChatOptionsScreen(null,mc.options);
            case "controls" -> new net.minecraft.client.gui.screens.options.controls.ControlsScreen(null,mc.options);
            case "mouse" -> new MouseSettingsScreen(null,mc.options);
            case "skin" -> new SkinCustomizationScreen(null,mc.options);
            case "sound" -> new SoundOptionsScreen(null, mc.options);
            case "font" -> new FontOptionsScreen(null, mc.options);
            case "binds", "bindselect", "bindconflict" -> new net.minecraft.client.gui.screens.options.controls.KeyBindsScreen(null, mc.options);
            case "language" -> new LanguageSelectScreen(null, mc.options, mc.getLanguageManager());
            case "video" -> new VideoSettingsScreen(null, mc, mc.options);
            case "accessibility" -> new AccessibilityOptionsScreen(null, mc.options);
            case "online" -> new OnlineOptionsScreen(null, mc.options);
            case "packs" -> new net.minecraft.client.gui.screens.packs.PackSelectionScreen(
                mc.getResourcePackRepository(), ignored -> {}, packDirectory, Component.translatable("resourcePack.title"));
            default -> throw new IllegalArgumentException(name);
        };
    }
    static void click(Screen screen,int x,int y) {
        var event = new MouseButtonEvent(x,y,new MouseButtonInfo(1,0));
        screen.mouseClicked(event,false);
        screen.mouseReleased(event);
    }
    static void frame(java.io.BufferedWriter out, Minecraft mc, String name, int w, int h, int scale) throws Exception {
        var window = mc.getWindow();
        Gui.set(window, "framebufferWidth", w);
        Gui.set(window, "framebufferHeight", h);
        window.setGuiScale(scale);
        var ws = mc.gameRenderer.gameRenderState().windowRenderState;
        ws.guiScale = scale;
        ws.width = w;
        ws.height = h;
        int width = window.getGuiScaledWidth(), height = window.getGuiScaledHeight();
        var state = new GuiRenderState();
        int x = 0, y = 0;
        boolean skin = name.equals("skin");
        if (skin) {
            mc.level = Fonts.blank(net.minecraft.client.multiplayer.ClientLevel.class);
            mc.player = Fonts.blank(net.minecraft.client.player.LocalPlayer.class);
            var conn = Fonts.blank(Packets.class);
            Fonts.field(net.minecraft.client.multiplayer.ClientPacketListener.class,"remoteClientInformation").set(conn,mc.options.buildPlayerInformation());
            Gui.set(mc.player,"connection",conn);
        }
        effects.setLength(0);
        var s = screen(mc,name);
        ((Menus)mc.gui).current = s;
        // GUI 배율 선택지가 모니터 대신 시험 창의 크기에서 계산되도록 한다.
        boolean oldRunning = mc.isRunning();
        if (name.equals("video")) Gui.set(mc, "running", true);
        try { s.init(width,height); }
        finally { if (name.equals("video")) Gui.set(mc, "running", oldRunning); }
        if (s instanceof TitleScreen) {
            for (int i = 0; i < 4; ++i) ((AbstractWidget)s.children().get(i)).active = i == 1;
            Gui.set(s,"realmsNotificationsScreen",null);
            x = width/2; y = height/4 + 79;
        }
        switch(name) {
            case "tab" -> { x = y = 0; s.keyPressed(new KeyEvent(43,9,0)); }
            case "ip" -> {
                "localhost:2556X".codePoints().forEach(c -> s.charTyped(new CharacterEvent(c)));
                s.keyPressed(new KeyEvent(42,8,0));
                s.charTyped(new CharacterEvent('5'));
            }
            case "pack" -> {
                "My server".codePoints().forEach(c -> s.charTyped(new CharacterEvent(c)));
                click(s,width/2,110);
                "localhost".codePoints().forEach(c -> s.charTyped(new CharacterEvent(c)));
                click(s,width/2,height/4+80);
            }
            case "cancel" -> click(s,width/2,height/4+138);
            case "selected" -> { x = width/2; y = 47; click(s,x,y); }
            case "ping" -> { x = width/2+140; y = 41; }
            case "players" -> { x = width/2+124; y = 41; }
            case "edit" -> {
                s.keyPressed(new KeyEvent(4,'a',64));
                s.charTyped(new CharacterEvent('B'));
            }
            case "bindselect", "bindconflict" -> {
                s.extractRenderStateWithTooltipAndSubtitles(new GuiGraphicsExtractor(mc,new GuiRenderState(),0,0),0,0,.25f);
                click(s,width/2+65,65);
                var keys = (net.minecraft.client.gui.screens.options.controls.KeyBindsScreen)s;
                if (keys.selectedKey == null) throw new IllegalStateException("binding not selected");
                if (name.equals("bindconflict")) s.keyPressed(new KeyEvent(30,'1',0));
            }
            case "skin" -> {
                s.extractRenderStateWithTooltipAndSubtitles(new GuiGraphicsExtractor(mc,new GuiRenderState(),0,0),0,0,.25f);
                click(s,width/2-80,47);
            }
        }
        var g = new GuiGraphicsExtractor(mc,state,x,y);
        s.extractRenderStateWithTooltipAndSubtitles(g,x,y,.25f);
        if (name.equals("packs")) s.onClose();
        if (name.equals("bindconflict")) {
            for (var key : mc.options.keyMappings) key.setKey(key.getDefaultKey());
            KeyMapping.resetMapping();
        }
        if (skin) {
            s.keyPressed(new KeyEvent(41,27,0));
            if (effects.indexOf("N\tclient_information\t") < 0) throw new IllegalStateException("client_information");
            mc.player = null;
            mc.level = null;
            mc.options.setModelPart(net.minecraft.world.entity.player.PlayerModelPart.CAPE,true);
        }
        var b = new StringBuilder("F\t"+name+"\t"+w+"\t"+h+"\t"+scale+"\t"+x+"\t"+y+"\n");
        Map<String,Integer> keys = new TreeMap<>();
        Gui.extractElements(b,state);
        Gui.extractDraws(b,keys,state,scale);
        for (var entry : keys.entrySet()) out.write("T\t"+entry.getKey()+"\t"+entry.getValue()+"\n");
        out.append(b).append(effects).append("Z\n");
    }
    static void run(String[] args) throws Exception {
        var output = Path.of(args[2]);
        Files.createDirectories(output.getParent());
        LobbyServerOracle.generate();
        net.minecraft.client.renderer.texture.atlas.SpriteSources.bootstrap();
        var paths = Files.readAllLines(Path.of(args[1])).stream().filter(s -> !s.isBlank()).map(s -> Path.of(s.split("\t")[1])).toList();
        var tmp = Files.createTempDirectory(output.getParent(),"mc-");
        packDirectory = tmp;
        Options options = null;
        try (var out = Files.newBufferedWriter(output)) {
            for (int num : new int[]{0,1,2}) {
                var stack = new ArrayList<>(Fonts.openPack("vanilla",paths.getFirst()));
                stack.addAll(Fonts.openPack("index",Path.of("build/fonts/assets")));
                if (num != 0) stack.addAll(Fonts.openPack("extra",paths.get(num)));
                try (var resources = new Gui.GuiResources(stack)) {
                    Fonts.loadFonts(resources,false,false);
                    var mc = Minecraft.getInstance();
                    if (options == null) options = new Options(mc,tmp.toFile());
                    setup(mc,options);
                    if (num == 0 && List.of(args).contains("--trace")) traceGlyphs(mc);
                    var p = new SpriteLoader(Sheets.GUI_SHEET,16384).loadAndStitch(resources, net.minecraft.data.AtlasIds.GUI, 0,
                        Runnable::run,Set.of(net.minecraft.client.resources.metadata.gui.GuiMetadataSection.TYPE)).join();
                    p.readyForUpload().join();
                    try (var light = new UiLightmap(); var textures = new TextureManager(resources); var atlases = new AtlasManager(textures,0)) {
                        Gui.set(mc.gameRenderer,"uiLightmap",light);
                        Gui.set(mc,"atlasManager",atlases);
                        Gui.set(mc,"textureManager",textures);
                        var atlas = atlases.getAtlasOrThrow(net.minecraft.data.AtlasIds.GUI);
                        Gui.set(atlas,"texturesByName",p.regions());
                        Gui.set(atlas,"missingSprite",p.regions().get(MissingTextureAtlasSprite.getLocation()));
                        Fonts.field(AbstractTexture.class,"textureView").set(atlas,Gui.texture("minecraft:gui"));
                        var unknown = Gui.id("textures/misc/unknown_server.png");
                        var icon = new SimpleTexture(unknown);
                        Fonts.field(AbstractTexture.class,"textureView").set(icon,Gui.texture(unknown.toString()));
                        textures.register(unknown,icon);
                        var missingPack = Gui.id("textures/misc/unknown_pack.png");
                        var noPack = new SimpleTexture(missingPack);
                        Fonts.field(AbstractTexture.class,"textureView").set(noPack,Gui.texture(missingPack.toString()));
                        textures.register(missingPack,noPack);
                        for (String path : List.of("title/minecraft","title/edition","title/background/panorama_overlay","menu_background","menu_list_background",
                            "header_separator","footer_separator","inworld_menu_background","inworld_menu_list_background","inworld_header_separator","inworld_footer_separator")) {
                            var id = Gui.id("textures/gui/"+path+".png");
                            var texture = new SimpleTexture(id);
                            Fonts.field(AbstractTexture.class,"textureView").set(texture,Gui.texture(id.toString()));
                            textures.register(id,texture);
                        }
                        var languages = new TreeMap<String,net.minecraft.client.resources.language.LanguageInfo>();
                        for (String code : List.of("en_us", "ko_kr")) {
                            var locale = net.minecraft.client.resources.language.ClientLanguage.loadFrom(resources,List.of(code),false);
                            languages.put(code, new net.minecraft.client.resources.language.LanguageInfo(
                                locale.getOrDefault("language.region"), locale.getOrDefault("language.name"), false));
                        }
                        for (String lang : List.of("en_us","ko_kr")) {
                            net.minecraft.locale.Language.inject(net.minecraft.client.resources.language.ClientLanguage.loadFrom(resources,
                                lang.equals("en_us") ? List.of(lang) : List.of("en_us",lang),false));
                            mc.options.languageCode = lang;
                            var manager = new net.minecraft.client.resources.language.LanguageManager(mc,lang,ignored -> {});
                            Gui.set(manager, "languages", languages);
                            Gui.set(mc, "languageManager", manager);
                            out.write("P\t"+num+"\t"+lang+"\n");
                            for (int[] v : new int[][]{{853,479,1},{1280,720,2},{1367,769,3},{1920,1080,4}})
                                for (String name : List.of("title","tab","connect","cancel","direct","ip","add","pack","warning","servers","selected","main","controls","mouse","chat","skin",
                                        "sound","font","binds","language","video","accessibility","online","packs",
                                        "edit","delete","ping","players","transfer","bindselect","bindconflict")) {
                                    var source = net.minecraft.util.Util.timeSource();
                                    try {
                                        net.minecraft.util.Util.setTimeSource(() -> 1234000000L);
                                        int start = baked.size();
                                        frame(out,mc,name,v[0],v[1],v[2]);
                                        if (baked.size() != start) {
                                            var extra = new StringBuilder();
                                            baked.stream().skip(start).forEach(extra::appendCodePoint);
                                            System.out.println("glyphs "+lang+" "+name+" "+extra);
                                        }
                                    } catch (Exception e) { throw new Exception(name,e); }
                                    finally { net.minecraft.util.Util.setTimeSource(source); }
                                }
                            out.flush();
                        }
                    } finally {
                        for (var sprite : p.regions().values()) sprite.contents().close();
                        Fonts.fonts.close();
                    }
                }
                System.out.println("lobby pack " + num);
            }
        } finally {
            Files.deleteIfExists(tmp.resolve("options.txt"));
            Files.delete(tmp);
        }
    }
}

// 상위 init은 LAN 수신기를 켠다. 이미 응답을 받은 목록을 주입하고 위젯 배치만 한다.
final class LobbyOfflineList extends net.minecraft.client.gui.screens.multiplayer.JoinMultiplayerScreen {
    LobbyOfflineList() { super(null); }
    @Override protected void init() {
        try {
            var base = net.minecraft.client.gui.screens.multiplayer.JoinMultiplayerScreen.class;
            var layout = (net.minecraft.client.gui.layouts.HeaderAndFooterLayout)Fonts.field(base,"layout").get(this);
            var servers = new net.minecraft.client.multiplayer.ServerList(minecraft);
            Fonts.field(base,"servers").set(this, servers);
            for (int i = 0; i < 2; ++i) {
                var server = new ServerData(i == 0 ? "A" : "B", "127.0.0.1:" + (25000+i), ServerData.Type.OTHER);
                server.setState(i == 0 ? ServerData.State.SUCCESSFUL : ServerData.State.INCOMPATIBLE);
                server.ping = 149;
                server.status = Component.literal("4/16");
                server.playerList = List.of(Component.literal("Alex"),Component.literal("Steve"));
                server.motd = Component.literal("Hello\n서버");
                if (i != 0) server.version = Component.literal("Old");
                servers.add(server, false);
            }
            layout.addTitleHeader(title, font);
            serverSelectionList = layout.addToContents(new net.minecraft.client.gui.screens.multiplayer.ServerSelectionList(
                this, minecraft, width, layout.getContentHeight(), layout.getHeaderHeight(), 36));
            var footer = layout.addToFooter(net.minecraft.client.gui.layouts.LinearLayout.vertical().spacing(4));
            footer.defaultCellSetting().alignHorizontallyCenter();
            for (var names : List.of(List.of("select","direct","add"), List.of("edit","delete","refresh","back"))) {
                var row = footer.addChild(net.minecraft.client.gui.layouts.LinearLayout.horizontal().spacing(4));
                for (String name : names) {
                    var label = name.equals("back") ? net.minecraft.network.chat.CommonComponents.GUI_BACK : Component.translatable("selectServer." + name);
                    var button = row.addChild(net.minecraft.client.gui.components.Button.builder(label, b -> {}).width(names.size() == 3 ? 100 : 74).build());
                    if (Set.of("select","edit","delete").contains(name))
                        Fonts.field(base,(name.equals("select") ? "join" : name)+"Button").set(this,button);
                }
            }
            serverSelectionList.updateOnlineServers(servers);
            layout.visitWidgets(this::addRenderableWidget);
            repositionElements();
            onSelectedChange();
        } catch (Exception e) { throw new IllegalStateException(e); }
    }
}

// 소켓은 열지 않고 실제 코덱의 패킷 본문을 저장한다. 포트와 시각은 C++ 검사 때 채운다.
final class LobbyServerOracle {
    private static <T extends net.minecraft.network.PacketListener> void packet(java.io.DataOutputStream out,
            net.minecraft.network.ProtocolInfo<T> protocol, net.minecraft.network.protocol.Packet<? super T> value) throws Exception {
        var buf = io.netty.buffer.Unpooled.buffer();
        try {
            protocol.codec().encode(buf, value);
            out.writeInt(buf.readableBytes());
            buf.readBytes(out, buf.readableBytes());
        } finally { buf.release(); }
    }
    private static void text(java.io.DataOutputStream out, String value) throws Exception {
        byte[] bytes = value.getBytes(java.nio.charset.StandardCharsets.UTF_8);
        out.writeInt(bytes.length);
        out.write(bytes);
    }
    private static void component(java.io.DataOutputStream out, Component value) throws Exception {
        text(out, net.minecraft.network.chat.ComponentSerialization.CODEC.encodeStart(JsonOps.INSTANCE, value).getOrThrow().toString());
    }
    static void generate() throws Exception {
        var path = Path.of("build/lobby");
        var list = new net.minecraft.nbt.ListTag();
        var sample = new net.minecraft.client.multiplayer.ServerData("", "", net.minecraft.client.multiplayer.ServerData.Type.OTHER);
        for (int i = 0; i < 3; ++i) {
            var data = new net.minecraft.client.multiplayer.ServerData("서버🍀" + i, "localhost:" + (25000+i),
                net.minecraft.client.multiplayer.ServerData.Type.OTHER);
            data.setResourcePackStatus(net.minecraft.client.multiplayer.ServerData.ServerPackStatus.values()[i]);
            if (i == 0) {
                data.acceptCodeOfConduct("Hi");
                data.setIconBytes(new byte[]{0,1,-1,2});
            }
            var tag = data.write();
            tag.putBoolean("hidden", i == 2);
            list.add(tag);
        }
        var root = new net.minecraft.nbt.CompoundTag();
        root.put("servers", list);
        net.minecraft.nbt.NbtIo.write(root, path.resolve("servers.oracle.dat"));
        try (var out = new java.io.DataOutputStream(Files.newOutputStream(path.resolve("status.oracle.bin")))) {
            var requests = net.minecraft.network.protocol.status.StatusProtocols.SERVERBOUND;
            var responses = net.minecraft.network.protocol.status.StatusProtocols.CLIENTBOUND;
            packet(out, net.minecraft.network.protocol.handshake.HandshakeProtocols.SERVERBOUND,
                new net.minecraft.network.protocol.handshake.ClientIntentionPacket(SharedConstants.getProtocolVersion(), "127.0.0.1", 25565,
                    net.minecraft.network.protocol.handshake.ClientIntent.STATUS));
            packet(out, requests, net.minecraft.network.protocol.status.ServerboundStatusRequestPacket.INSTANCE);
            packet(out, requests, new net.minecraft.network.protocol.ping.ServerboundPingRequestPacket(0));
            packet(out, responses, new net.minecraft.network.protocol.ping.ClientboundPongResponsePacket(0));
            var png = new java.io.ByteArrayOutputStream();
            var image = new java.awt.image.BufferedImage(64, 64, java.awt.image.BufferedImage.TYPE_INT_ARGB);
            image.setRGB(0, 0, 0xffab2374);
            javax.imageio.ImageIO.write(image, "png", png);
            var players = new net.minecraft.network.protocol.status.ServerStatus.Players(16, 4, List.of(
                new net.minecraft.server.players.NameAndId(new java.util.UUID(0, 1), "A"),
                net.minecraft.server.MinecraftServer.ANONYMOUS_PLAYER_PROFILE));
            var message = Component.literal("Lobby").withStyle(net.minecraft.ChatFormatting.GREEN).append("서버");
            var active = net.minecraft.network.protocol.status.ServerStatus.Version.current();
            var old = new net.minecraft.network.protocol.status.ServerStatus.Version("Old", active.protocol() - 1);
            for (int i = 0; i < 3; ++i) {
                var status = new net.minecraft.network.protocol.status.ServerStatus(message,
                    i == 0 ? Optional.of(players) : Optional.empty(),
                    i == 2 ? Optional.empty() : Optional.of(i == 0 ? active : old),
                    i == 0 ? Optional.of(new net.minecraft.network.protocol.status.ServerStatus.Favicon(png.toByteArray())) : Optional.empty(), false);
                packet(out, responses, new net.minecraft.network.protocol.status.ClientboundStatusResponsePacket(status));
            }
            component(out, message);
            component(out, net.minecraft.client.multiplayer.ServerStatusPinger.formatPlayerCount(players.online(), players.max()));
            var cls = net.minecraft.client.gui.screens.multiplayer.ServerSelectionList.OnlineServerEntry.class;
            var entry = Fonts.blank(cls);
            Fonts.field(cls, "serverData").set(entry, sample);
            var refresh = cls.getDeclaredMethod("refreshStatus");
            refresh.setAccessible(true);
            var delays = new int[]{0,149,150,299,300,599,600,999,1000};
            out.writeInt(delays.length + 3);
            for (var state : net.minecraft.client.multiplayer.ServerData.State.values()) {
                if (state == net.minecraft.client.multiplayer.ServerData.State.PINGING) continue;
                sample.setState(state);
                for (int ms : state == net.minecraft.client.multiplayer.ServerData.State.SUCCESSFUL ? delays : new int[]{0}) {
                    sample.ping = ms;
                    refresh.invoke(entry);
                    out.writeInt(state.ordinal());
                    out.writeInt(ms);
                    text(out, Fonts.field(cls, "statusIcon").get(entry).toString());
                    component(out, (Component)Fonts.field(cls, "statusIconTooltip").get(entry));
                }
            }
            var inputs = List.of("localhost", "127.0.0.1:0", "[::1]:25566", "::1", "foo:", ":25565", "a:+22",
                                 "[foo]:88", "a:65536", "127.0.0.1:65535", "한글.kr", "a..b", "foo.bar.", "");
            out.writeInt(inputs.size());
            for (var input : inputs) {
                text(out, input);
                boolean valid = net.minecraft.client.multiplayer.resolver.ServerAddress.isValidAddress(input);
                out.writeBoolean(valid);
                if (valid) {
                    var address = net.minecraft.client.multiplayer.resolver.ServerAddress.parseString(input);
                    text(out, address.getHost());
                    out.writeInt(address.getPort());
                }
            }
            var notices = List.of(net.minecraft.client.server.LanServerPinger.createPingString("로컬", "25565"),
                "[/MOTD][AD]21[/AD]", "[MOTD]X[/MOTD][/MOTD][AD]23[/AD]", "[MOTD]no address[/MOTD]", "[AD]2[/AD]");
            out.writeInt(notices.size());
            for (var data : notices) {
                text(out, data);
                String port = net.minecraft.client.server.LanServerPinger.parseAddress(data);
                out.writeBoolean(port != null);
                if (port != null) {
                    text(out, net.minecraft.client.server.LanServerPinger.parseMotd(data));
                    text(out, port);
                }
            }
        }
    }
}
