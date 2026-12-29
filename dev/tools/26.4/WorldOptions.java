import com.mojang.brigadier.arguments.IntegerArgumentType;
import io.netty.buffer.Unpooled;
import java.io.BufferedWriter;
import java.lang.reflect.Modifier;
import java.nio.file.*;
import java.util.*;
import net.minecraft.SharedConstants;
import net.minecraft.client.*;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.*;
import net.minecraft.client.gui.components.events.ContainerEventHandler;
import net.minecraft.client.gui.layouts.HeaderAndFooterLayout;
import net.minecraft.client.gui.screens.*;
import net.minecraft.client.gui.screens.options.InWorldGameRulesScreen;
import net.minecraft.client.input.*;
import net.minecraft.client.multiplayer.ClientLevel;
import net.minecraft.client.multiplayer.ClientPacketListener;
import net.minecraft.client.player.LocalPlayer;
import net.minecraft.client.renderer.*;
import net.minecraft.client.renderer.state.gui.GuiRenderState;
import net.minecraft.client.renderer.texture.*;
import net.minecraft.client.resources.language.ClientLanguage;
import net.minecraft.client.resources.metadata.gui.GuiMetadataSection;
import net.minecraft.client.resources.model.sprite.AtlasManager;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.core.registries.Registries;
import net.minecraft.data.AtlasIds;
import net.minecraft.locale.Language;
import net.minecraft.network.FriendlyByteBuf;
import net.minecraft.network.PacketProcessor;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.contents.TranslatableContents;
import net.minecraft.network.protocol.game.*;
import net.minecraft.resources.Identifier;
import net.minecraft.resources.ResourceKey;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.permissions.LevelBasedPermissionSet;
import net.minecraft.server.permissions.PermissionLevel;
import net.minecraft.util.TimeSource;
import net.minecraft.util.Util;
import net.minecraft.world.Difficulty;
import net.minecraft.world.flag.FeatureFlags;
import net.minecraft.world.level.Level;
import net.minecraft.world.level.gamerules.GameRule;

// dev/tools/oracle.sh WorldOptions --tables
// dev/tools/oracle.sh WorldOptions dev/packs.txt build/worldopts/oracle.tsv
public class WorldOptions {
    /** 정수 규칙의 범위. 26.4 는 규칙의 인자를 IntegerArgument 로 감싼다 (GameRule.argument) */
    static IntegerArgumentType integer(GameRule<?> rule) throws Exception {
        return Fonts.field(GameRule.class, "argument").get(rule) instanceof net.minecraft.commands.arguments.IntegerArgument a
            ? (IntegerArgumentType)Fonts.field(net.minecraft.commands.arguments.BrigadierWrapperArgument.class, "original").get(a) : null;
    }
    static String key(Component text) { return ((TranslatableContents)text.getContents()).getKey(); }
    static List<GameRule<?>> sortedRules() {
        return BuiltInRegistries.GAME_RULE.stream()
            .sorted(Comparator.<GameRule<?>, net.minecraft.resources.Identifier>comparing(r -> r.category().getDescriptionId())
                .thenComparing(GameRule::getDescriptionId)).toList();
    }
    static void tables() throws Exception {
        var rules = sortedRules();
        // 26.3 은 src/world_options_data.cpp 에 바로 쓴다. 여기서는 소스를 덮어쓰지 않고 따로 둔다
        try (var out = Files.newBufferedWriter(Files.createDirectories(Path.of("build/gen_src")).resolve("world_options_data.cpp"))) {
            out.write("// dev/tools/oracle.sh WorldOptions --tables\n#include \"world_options.h\"\n\nnamespace mc::world_options_detail {\n");
            out.write("const int requestRules = " + ServerboundClientCommandPacket.Action.REQUEST_GAMERULE_VALUES.ordinal() + ";\n");
            out.write("const int gamemaster = " + PermissionLevel.GAMEMASTERS.id() + ";\n");
            out.write("const int normalDifficulty = " + Difficulty.NORMAL.getId() + ";\n");
            out.write("const char* const difficultyKeys[] = {\n");
            for (var d : Difficulty.values()) {
                if (d.ordinal() != d.getId()) throw new AssertionError(d);
                out.write("    \"" + key(d.getDisplayName()) + "\",\n");
            }
            out.write("};\nconst Rule rules[] = {\n");
            for (var r : rules) {
                if (!r.getDescriptionId().equals("gamerule.minecraft." + r.id())) throw new AssertionError(r);
                out.write("    {\"" + r.id() + "\", \"" + key(r.category().label()) + "\", ");
                var arg = integer(r);
                if (arg != null) {
                    String min = arg.getMinimum() == Integer.MIN_VALUE ? "(-2147483647 - 1)" : "" + arg.getMinimum();
                    out.write("true, " + r.defaultValue() + ", " + min + ", " + arg.getMaximum());
                } else if (r.defaultValue() instanceof Boolean b) out.write("false, " + (b ? 1 : 0) + ", 0, 1");
                else throw new AssertionError(r);
                out.write("},\n");
            }
            out.write("};\nconst int ruleCount = int(sizeof(rules) / sizeof(*rules));\n}  // namespace mc::world_options_detail\n");
        }
        System.out.println(rules.size() + " game rules");
    }
    static class Screens extends Menus.Screens {
        Screen parent;
        int w, h;
        @Override public void setScreen(Screen next) {
            if (current != null) {
                current.clearFocus();
                current.removed();
            }
            current = next;
            if (next == parent) Menus.events.add("back");
            else {
                next.added();
                next.init(w, h);
            }
        }
    }
    static Screens screens;
    static void prepare(Minecraft mc) throws Exception {
        Menus.prepare(mc);
        screens = Fonts.blank(Screens.class);
        Fonts.field(net.minecraft.client.gui.Gui.class, "hud").set(screens, mc.gui.hud);
        Gui.set(mc, "gui", Menus.screens = screens);
        Gui.set(mc, "packetProcessor", new PacketProcessor(Thread.currentThread()));
        Fonts.field(LocalPlayer.class, "minecraft").set(mc.player, mc);
        // 실험 규칙(max_minecart_speed)까지 보내는 서버를 쓴다.
        Fonts.field(ClientPacketListener.class, "enabledFeatures").set(Menus.connection, FeatureFlags.REGISTRY.allFlags());
        mc.level = ((Menus.Player)mc.player).world;
    }
    static LevelBasedPermissionSet permission(int n) {
        return LevelBasedPermissionSet.forLevel(PermissionLevel.byId(n));
    }
    static void start(Minecraft mc, int op, boolean hardcore, Difficulty level, boolean locked) throws Exception {
        var data = new ClientLevel.ClientLevelData(level, hardcore, false);
        data.setDifficultyLocked(locked);
        Gui.set(mc.level, "clientLevelData", data);
        Fonts.field(ClientPacketListener.class, "levelData").set(Menus.connection, data);
        Fonts.field(LocalPlayer.class, "permissions").set(mc.player, permission(op));
        Gui.input(InputType.MOUSE);

        // 생성자가 LAN 포트를 여는 부분만 건너뛴다. 원격 화면은 이 값을 쓰지 않는다.
        var screen = Fonts.blank(WorldOptionsScreen.class);
        var title = (Component)Fonts.field(WorldOptionsScreen.class, "TITLE").get(null);
        screens.parent = new Screen(Component.empty()) {};
        var base = new Screen(title) {};
        for (var field : Screen.class.getDeclaredFields()) if (!Modifier.isStatic(field.getModifiers())) {
            field.setAccessible(true);
            field.set(screen, field.get(base));
        }
        Gui.set(screen, "lastScreen", screens.parent);
        Gui.set(screen, "level", mc.level);
        Gui.set(screen, "layout", new HeaderAndFooterLayout(screen));
        var buttons = Fonts.field(WorldOptionsScreen.class, "difficultyButtons");
        var create = buttons.getType().getDeclaredMethod("create", Minecraft.class, Level.class, WorldOptionsScreen.class);
        create.setAccessible(true);
        buttons.set(screen, create.invoke(null, mc, mc.level, screen));
        screens.setScreen(screen);
        // 이번 모듈에서 제외한 제한 설정으로 넘어가는 단추만 끈다.
        var group = (ContainerEventHandler)screen.children().stream().filter(ContainerEventHandler.class::isInstance).findFirst().orElseThrow();
        var restrictions = (Button)group.children().getLast();
        if (!key(restrictions.getMessage()).equals("restrictions_screen.button")) throw new AssertionError(restrictions);
        restrictions.active = false;
    }
    static List<Button> footer() {
        return screens.current.children().stream().filter(Button.class::isInstance).map(Button.class::cast).toList();
    }
    static int focus() {
        var s = screens.current;
        if (s == screens.parent) return -1;
        var f = s.getFocused();
        if (f == null) return 0;
        if (f instanceof EditBox) return 1;
        if (f instanceof ContainerEventHandler list) {
            if (list.getFocused() == null) return 0;
            return (s instanceof InWorldGameRulesScreen ? 4 : 1) + list.children().indexOf(list.getFocused());
        }
        int i = footer().indexOf(f);
        if (i < 0) throw new AssertionError(f);
        return (s instanceof WorldOptionsScreen ? 6 : s instanceof InWorldGameRulesScreen ? 2 : 1) + i;
    }
    static String values(String... pairs) {
        var values = new LinkedHashMap<ResourceKey<GameRule<?>>, String>();
        if (pairs.length == 0) for (var r : sortedRules())
            values.put(BuiltInRegistries.GAME_RULE.getResourceKey(r).orElseThrow(), r.defaultValue().toString());
        for (int i = 0; i < pairs.length; i += 2)
            values.put(ResourceKey.create(Registries.GAME_RULE, Identifier.parse(pairs[i])), pairs[i+1]);
        var buf = new FriendlyByteBuf(Unpooled.buffer());
        ClientboundGameRuleValuesPacket.STREAM_CODEC.encode(buf, new ClientboundGameRuleValuesPacket(values));
        return "g" + Menus.bytes(buf);
    }
    static String difficulty(Difficulty level, boolean locked) {
        var buf = Unpooled.buffer();
        ClientboundChangeDifficultyPacket.STREAM_CODEC.encode(buf, new ClientboundChangeDifficultyPacket(level, locked));
        return "d" + Menus.bytes(buf);
    }
    static String type(String value) {
        var result = new StringBuilder();
        value.codePoints().forEach(cp -> result.append(",c").append(cp));
        return result.toString();
    }
    static String[] names = ("normal operator locked hardcore denied moderator category cycle shift arrows wheel apply cancel lock unlock popup " +
        "lockyes lockno lockesc changed serverlock grant revoke pending full page1 page2 page3 page4 page5 page6 page7 page8 page9 end " +
        "hover search empty local tab down navigate toggle invalid valid zero overflow bool integer multi discard keep discardyes discardno " +
        "rulesrevoke unchanged duplicate malformed pendingsearch restrict rulesgrant keylock keyyes keyno keyescape keyrules keyconfirm " +
        "keydiscard keykeep keysearch poploss poplossback afterchange draft peaceful negative underflow lockoff lockhard hardcoreopen " +
        "tabcancel tablist tabrow reversetab tofooter tosearch toend tonext returnfocus categorysearch descriptsearch blockedquery pendingdone lockonly").split(" ");
    static long time;
    static void now(long millis) { Util.setTimeSource(TimeSource.constant((time = millis) * 1000000L)); }
    static void frame(BufferedWriter out, Minecraft mc, String name, int width, int height, int scale) throws Exception {
        int op = switch (name) {
            case "denied", "grant", "operator" -> 0;
            case "moderator", "rulesgrant" -> 1;
            case "locked" -> 3;
            case "hardcore" -> 4;
            default -> 2;
        };
        boolean hardcore = name.startsWith("hardcore") || name.equals("lockhard"), locked = name.equals("locked") || name.equals("lockoff");
        var level = hardcore ? Difficulty.HARD : Difficulty.NORMAL;
        now(3750);
        Menus.events.clear();
        start(mc, op, hardcore, level, locked);
        int mid = screens.w / 2, mx = 0, my = 0;
        String diff = (mid - 80) + ":72", lock = "m" + (mid-14) + ":72", rules = (mid+80) + ":72";
        String cycle = "m" + diff, enter = "m" + rules, popup = cycle + "," + lock + ",b0";
        String tab = "k43:9:0", down = "k81:1073741905:0", esc = "k41:27:0", all = "k4:97:64";
        String up = "k82:1073741906:0", accept = "k40:13:0", prev = "k43:9:1";
        String allRules = values(), full = enter + "," + allRules;
        String shortList = enter + "," + values("max_snow_accumulation_height","3","spread_vines","true","random_tick_speed","11","other:test","no");
        String edit = shortList + ",p0:0,m" + (mid+86) + ":74," + all;
        String toggle = ",m" + (mid+86) + ":122", changed = shortList + ",p0:0" + toggle;
        String discard = changed + ",b1";
        String tabs = "," + tab;
        String keyLock = tab + tabs.repeat(2) + "," + accept + tabs.repeat(2) + "," + accept;
        String keyRules = tab + tabs.repeat(3) + "," + accept;
        String keyConfirm = shortList + ",p0:0" + ("," + down).repeat(4) + "," + accept + "," + esc;
        String signed = enter + "," + values("fire_spread_radius_around_player","14") + ",p0:0,m" + (mid+86) + ":74," + all;
        String script = switch (name) {
            case "normal" -> "-";
            case "operator", "locked", "hardcore" -> {
                mx = mid-80; my = 72;
                yield "p" + diff;
            }
            case "denied", "moderator" -> {
                mx = mid+80; my = 72;
                yield enter + ",p" + rules;
            }
            case "category" -> tab;
            case "cycle" -> cycle;
            case "shift" -> tab + "," + tab + ",k40:13:1";
            case "arrows" -> tab + "," + down + ",k79:1073741903:0";
            case "wheel" -> "w1:" + diff;
            case "apply" -> cycle + ",b0";
            case "cancel" -> cycle + ",b1";
            case "lock" -> lock;
            case "unlock" -> lock + "," + lock;
            case "popup" -> popup;
            case "lockyes" -> popup + ",b0";
            case "lockno" -> popup + ",b1";
            case "lockesc" -> popup + "," + esc;
            case "changed" -> cycle + "," + difficulty(Difficulty.EASY, false);
            case "serverlock" -> difficulty(Difficulty.HARD, true);
            case "grant" -> "o2";
            case "revoke" -> cycle + ",o1";
            case "pending" -> enter;
            case "full" -> full;
            case "end" -> full + ",w-200:" + mid + ":80";
            case "hover" -> { mx = mid-50; my = 74; yield shortList; }
            case "search" -> full + type("SPAwN");
            case "empty" -> full + type("no_such_rule");
            case "local" -> full + type(sortedRules().getFirst().category().label().getString());
            case "tab" -> full + "," + tab;
            case "down" -> full + "," + down;
            case "navigate" -> full + ("," + down).repeat(19);
            case "toggle" -> changed;
            case "invalid" -> edit + type("9") + ",b0";
            case "valid" -> edit + type("9") + "," + all + type("8");
            case "zero" -> edit + type("0");
            case "overflow" -> shortList + ",p0:0,m" + (mid+86) + ":98," + all + type("2147483648");
            case "bool" -> changed + ",b0";
            case "integer" -> edit + type("06") + ",b0";
            case "multi" -> edit + type("5") + toggle + ",b0";
            case "discard" -> discard;
            case "keep" -> changed + "," + esc + "," + esc;
            case "discardyes" -> discard + ",b0";
            case "discardno" -> discard + ",b1";
            case "rulesrevoke" -> changed + ",o0";
            case "unchanged" -> shortList + ",b0";
            case "duplicate" -> shortList + "," + allRules;
            case "malformed" -> enter + "," + values("other:unknown","false","max_snow_accumulation_height","8x","advance_time","no");
            case "pendingsearch" -> enter + type("chat") + "," + allRules;
            case "restrict" -> "m" + (mid-80) + ":96";
            case "rulesgrant" -> "o3," + enter;
            case "keylock" -> keyLock;
            case "keyyes" -> keyLock + "," + accept;
            case "keyno" -> keyLock + tabs + "," + accept;
            case "keyescape" -> keyLock + "," + esc;
            case "keyrules" -> keyRules;
            case "keyconfirm" -> keyConfirm;
            case "keydiscard" -> keyConfirm + "," + accept;
            case "keykeep" -> keyConfirm + tabs + "," + accept;
            case "keysearch" -> keyRules + "," + allRules + type("tIcK_s") + ",k42:8:0";
            case "poploss" -> popup + ",o0";
            case "poplossback" -> popup + ",o0,b1";
            case "afterchange" -> cycle + "," + difficulty(Difficulty.EASY, false) + ",b0";
            case "draft" -> cycle + "," + changed + ",b0";
            case "peaceful" -> cycle + "," + cycle;
            case "negative" -> signed + type("-1") + ",b0";
            case "underflow" -> signed + type("-2") + ",b0";
            case "lockoff", "lockhard" -> lock + "," + cycle + ",b0";
            case "hardcoreopen" -> shortList;
            case "tabcancel" -> full + tabs.repeat(2);
            case "tablist" -> full + tabs.repeat(3);
            case "tabrow" -> full + tabs.repeat(4);
            case "reversetab" -> full + "," + prev;
            case "tofooter" -> shortList + ",p0:0" + ("," + down).repeat(5);
            case "tosearch" -> full + ",p0:0," + down + "," + up;
            case "toend" -> full + tabs + "," + up;
            case "tonext" -> tab + tabs + ",k79:1073741903:0,k79:1073741903:0";
            case "returnfocus" -> keyRules + "," + esc;
            case "categorysearch" -> full + type(sortedRules().getLast().category().label().getString());
            case "descriptsearch" -> {
                var description = Component.translatable("gamerule.minecraft.fire_spread_radius_around_player.description").getString();
                yield full + type(description.substring(0, Math.min(description.length(), 12)));
            }
            case "blockedquery" -> edit + type("9") + ",m" + mid + ":24" + type("snow");
            case "pendingdone" -> enter + ",b0";
            case "lockonly" -> lock + ",b0,b0";
            default -> full + ",w-" + (14 * Integer.parseInt(name.substring(4))) + ":" + mid + ":80";
        };
        var trace = new StringJoiner(",");
        for (String step : script.split(",")) {
            Screen s = screens.current;
            if (step.startsWith("b")) {
                var b = footer().get(Integer.parseInt(step.substring(1)));
                step = "m" + (b.getX() + b.getWidth()/2) + ":" + (b.getY() + b.getHeight()/2);
            }
            trace.add(step);
            char action = step.charAt(0);
            if (action == '-') continue;
            if (action == 'g' || action == 'd') {
                var buf = new FriendlyByteBuf(Unpooled.wrappedBuffer(Gui.HEX.parseHex(step.substring(1))));
                try {
                    if (action == 'g') ClientboundGameRuleValuesPacket.STREAM_CODEC.decode(buf).handle(Menus.connection);
                    else ClientboundChangeDifficultyPacket.STREAM_CODEC.decode(buf).handle(Menus.connection);
                    if (buf.isReadable()) throw new AssertionError(step);
                } finally { buf.release(); }
                continue;
            }
            var a = Arrays.stream(step.substring(1).split(":")).mapToInt(Integer::parseInt).toArray();
            switch (action) {
                case 'o' -> mc.player.setPermissions(permission(a[0]));
                case 'p' -> {
                    render(mc, a[0], a[1]);
                    now(time + 1);
                }
                case 'm' -> {
                    Gui.input(InputType.MOUSE);
                    var e = new MouseButtonEvent(a[0], a[1], new MouseButtonInfo(1,0));
                    s.mouseClicked(e, false);
                    s.mouseReleased(e);
                }
                case 'k' -> Gui.key(s, new KeyEvent(a[0], a[1], a[2], false));
                case 'c' -> s.charTyped(new CharacterEvent(a[0]));
                case 'w' -> { Gui.input(InputType.MOUSE); s.mouseScrolled(a[1], a[2], 0, a[0]); }
                default -> throw new AssertionError(step);
            }
        }
        int focus = focus();
        var output = new StringBuilder("F\t" + name + "\t" + width + "\t" + height + "\t" + scale + "\t" + trace
            + "\t" + op + "\t" + (hardcore ? 1 : 0) + "\t" + level.getId() + "\t" + (locked ? 1 : 0)
            + "\t" + mx + "\t" + my + "\t" + focus + "\n");
        for (var e : Menus.events) output.append("A\t").append(e).append('\n');
        if (focus != -1) {
            var state = render(mc, mx, my);
            var keys = new TreeMap<String,Integer>();
            Gui.extractElements(output, state);
            Gui.extractDraws(output, keys, state, scale);
            for (var e : keys.entrySet()) out.write("T\t" + e.getKey() + "\t" + e.getValue() + "\n");
        }
        out.append(output).append("Z\n");
        Gui.frames++;
    }
    static GuiRenderState render(Minecraft mc, int mx, int my) throws Exception {
        var state = new GuiRenderState();
        Gui.draw(mc, screens.current, new GuiGraphicsExtractor(mc, state, mx, my), .25f);
        return state;
    }
    static void warmRules(BufferedWriter out, Minecraft mc) throws Exception {
        // GameRuleMap은 객체 해시 순서로 글자를 굽는다. 두 쪽의 글자판 배치만 먼저 고정한다.
        var chars = new StringBuilder("0123456789_-+");
        for (var r : sortedRules()) {
            chars.append(r.id()).append(r.category().label().getString()).append(Component.translatable(r.getDescriptionId()).getString());
            String desc = r.getDescriptionId() + ".description";
            if (Language.getInstance().has(desc)) chars.append(Component.translatable(desc).getString());
        }
        int[] points = chars.codePoints().distinct().sorted().toArray();
        var s = new String(points, 0, points.length);
        mc.font.width(Component.literal(s));
        out.write("W\t" + Gui.HEX.formatHex(s.getBytes(java.nio.charset.StandardCharsets.UTF_8)) + "\n");
    }
    static void validation(BufferedWriter out) throws Exception {
        for (var r : sortedRules()) {
            var tests = new LinkedHashSet<>(List.of("", "-", "0", "1", "-0", "06", "+1", " 1", "1 ", "1x", "1.0",
                "2147483647", "2147483648", "-2147483649", "true", "false", "True", "'false'", "\"true\"", "false "));
            var arg = integer(r);
            if (arg != null) {
                for (long bound : new long[]{arg.getMinimum(), arg.getMaximum()})
                    for (int step = -1; step <= 1; ++step) tests.add(Long.toString(bound + step));
            }
            out.write("R\t" + r.id() + "\t" + key(r.category().label()) + "\t" + r.defaultValue());
            for (var test : tests) out.write("\t" + test + "=" + r.deserialize(test).result().map(Object::toString).orElse("!"));
            out.write("\n");
        }
    }
    static void pack(BufferedWriter out, List<Path> paths, int id) throws Exception {
        var stack = new ArrayList<>(Fonts.openPack("vanilla", paths.getFirst()));
        stack.addAll(Fonts.openPack("lang", Path.of("build/fonts/assets")));
        if (id != 0) stack.addAll(Fonts.openPack("extra", paths.get(id)));
        try (var resources = new Gui.GuiResources(stack)) {
            Fonts.loadFonts(resources, false, false);
            var mc = Minecraft.getInstance();
            prepare(mc);
            var p = new SpriteLoader(Sheets.GUI_SHEET, 16384).loadAndStitch(resources, AtlasIds.GUI, 0, Runnable::run, Set.of(GuiMetadataSection.TYPE)).join();
            p.readyForUpload().join();
            try (var light = new UiLightmap(); var textures = new TextureManager(resources); var atlases = new AtlasManager(textures, 0)) {
                Gui.set(mc.gameRenderer, "uiLightmap", light);
                Gui.set(mc, "atlasManager", atlases);
                Gui.set(mc, "textureManager", textures);
                var atlas = atlases.getAtlasOrThrow(AtlasIds.GUI);
                Gui.set(atlas, "texturesByName", p.regions());
                Gui.set(atlas, "missingSprite", p.regions().get(MissingTextureAtlasSprite.getLocation()));
                Fonts.texture(textures, atlas, Gui.texture("minecraft:gui"));
                out.write("P\t" + id + "\n");
                for (var lang : List.of("en_us", "ko_kr")) {
                    Language.inject(ClientLanguage.loadFrom(resources, List.of("en_us", lang).stream().distinct().toList(), false));
                    out.write("L\t" + lang + "\n");
                    warmRules(out, mc);
                    for (int[] size : new int[][]{{853,479,1},{1280,720,2},{1367,769,3},{1920,1080,4}}) {
                        var window = mc.getWindow();
                        Gui.set(window, "framebufferWidth", size[0]);
                        Gui.set(window, "framebufferHeight", size[1]);
                        window.setGuiScale(size[2]);
                        var ws = mc.gameRenderer.gameRenderState().windowRenderState;
                        ws.guiScale = size[2];
                        ws.width = size[0];
                        ws.height = size[1];
                        screens.w = window.getGuiScaledWidth();
                        screens.h = window.getGuiScaledHeight();
                        for (var name : names) try { frame(out, mc, name, size[0], size[1], size[2]); }
                        catch (Throwable e) { throw new AssertionError(lang + " " + size[2] + " " + name, e); }
                        out.flush();
                    }
                }
            } finally {
                for (var sprite : p.regions().values()) sprite.contents().close();
                Fonts.fonts.close();
            }
        }
    }
    static void run(String[] args) throws Exception {
        var lookup = net.minecraft.data.registries.VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(lookup).forEach(net.minecraft.core.component.DataComponentInitializers.PendingComponents::apply);
        com.mojang.blaze3d.systems.RenderSystem.initRenderThread();
        Fonts.installDevice();
        net.minecraft.client.core.registries.BuiltInClientRegistries.bootStrap();
        var paths = Files.readAllLines(Path.of(args[0])).stream().filter(s -> !s.isBlank()).map(s -> Path.of(s.split("\t")[1])).toList();
        if (!Files.exists(Path.of("build/fonts/assets/assets/minecraft/lang/ko_kr.json"))) throw new IllegalStateException("build/fonts/assets");
        var clock = (TimeSource.NanoTimeSource)Fonts.field(Util.class, "timeSource").get(null);
        var path = Path.of(args[1]);
        Files.createDirectories(path.toAbsolutePath().getParent());
        try (var out = Files.newBufferedWriter(path)) {
            validation(out);
            int n = args.length > 2 && args[2].equals("--all") ? paths.size() : 1;
            for (int i = 0; i < n; ++i) pack(out, paths, i);
            out.write("END\t" + Gui.frames + "\n");
        } finally { Util.setTimeSource(clock); }
        System.out.printf("%d frames, %d elements, %d draws%n", Gui.frames, Gui.elements, Gui.draws);
    }
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        if (args[0].equals("--tables")) tables(); else run(args);
        System.exit(0);
    }
}
